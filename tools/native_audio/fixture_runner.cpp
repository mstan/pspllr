#include "native_audio.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t kPsmfPayloadOffset = 0x800U;
constexpr std::size_t kFrameStride = 752U;
constexpr std::size_t kHeaderBytes = 8U;
constexpr std::size_t kExpectedFrames = 1292U;

struct ParseResult final {
  std::vector<std::uint8_t> stream_zero;
  std::size_t private_packets{};
  std::size_t stream_zero_packets{};
};

std::vector<std::uint8_t> read_file(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("cannot open PMF: " + path);
  input.seekg(0, std::ios::end);
  const std::streamoff size = input.tellg();
  if (size < 0) throw std::runtime_error("cannot size PMF: " + path);
  input.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
  input.read(reinterpret_cast<char*>(data.data()), size);
  if (!input) throw std::runtime_error("short PMF read: " + path);
  return data;
}

std::uint16_t be16(const std::vector<std::uint8_t>& data,
                  const std::size_t offset) {
  if (offset + 1U >= data.size()) throw std::runtime_error("short big-endian field");
  return static_cast<std::uint16_t>(
      (static_cast<std::uint16_t>(data[offset]) << 8U) | data[offset + 1U]);
}

std::size_t find_private_pes(const std::vector<std::uint8_t>& data,
                             const std::size_t from) {
  constexpr std::array<std::uint8_t, 4> start{0U, 0U, 1U, 0xbdU};
  const auto begin = data.begin() + static_cast<std::ptrdiff_t>(from);
  const auto found = std::search(begin, data.end(), start.begin(), start.end());
  if (found == data.end()) return std::numeric_limits<std::size_t>::max();
  return static_cast<std::size_t>(found - data.begin());
}

ParseResult extract_stream_zero(const std::vector<std::uint8_t>& data) {
  if (data.size() < kPsmfPayloadOffset ||
      std::memcmp(data.data(), "PSMF0014", 8U) != 0) {
    throw std::runtime_error("input is not PSMF0014");
  }
  ParseResult result;
  for (std::size_t at = kPsmfPayloadOffset;;) {
    const std::size_t packet = find_private_pes(data, at);
    if (packet == std::numeric_limits<std::size_t>::max()) break;
    if (packet + 9U > data.size()) throw std::runtime_error("truncated PES header");
    const std::size_t packet_length = be16(data, packet + 4U);
    if (packet_length == 0U) {
      throw std::runtime_error("unbounded private PES is outside the qualified fixture class");
    }
    const std::size_t end = packet + 6U + packet_length;
    if (end > data.size() || packet + 9U > end || data[packet + 8U] > packet_length) {
      throw std::runtime_error("truncated private-stream PES");
    }
    const std::size_t payload = packet + 9U + data[packet + 8U];
    if (payload >= end) throw std::runtime_error("private PES has no selector");
    ++result.private_packets;
    if (data[payload] == 0U) {
      if (payload + 4U > end) throw std::runtime_error("stream-zero PES has no four-byte prefix");
      result.stream_zero.insert(result.stream_zero.end(), data.begin() +
                                    static_cast<std::ptrdiff_t>(payload + 4U),
                                data.begin() + static_cast<std::ptrdiff_t>(end));
      ++result.stream_zero_packets;
    }
    at = packet + 4U;
  }
  if (result.stream_zero_packets == 0U) {
    throw std::runtime_error("no stream-zero PES records");
  }
  return result;
}

std::uint64_t fnv1a(const std::vector<std::int16_t>& samples) {
  std::uint64_t hash = 1469598103934665603ull;
  for (const std::int16_t sample : samples) {
    const auto bits = static_cast<std::uint16_t>(sample);
    hash ^= static_cast<std::uint8_t>(bits & 0xffU);
    hash *= 1099511628211ull;
    hash ^= static_cast<std::uint8_t>(bits >> 8U);
    hash *= 1099511628211ull;
  }
  return hash;
}

void write_wav(const std::string& path, const std::vector<std::int16_t>& pcm,
               const std::uint32_t sample_rate, const std::uint16_t channels) {
  const auto bytes = static_cast<std::uint32_t>(pcm.size() * sizeof(std::int16_t));
  const auto riff_size = 36U + bytes;
  const auto align = static_cast<std::uint16_t>(channels * sizeof(std::int16_t));
  const auto rate = sample_rate * align;
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  if (!output) throw std::runtime_error("cannot create WAV: " + path);
  const auto put16 = [&output](const std::uint16_t value) {
    output.put(static_cast<char>(value & 0xffU));
    output.put(static_cast<char>(value >> 8U));
  };
  const auto put32 = [&output](const std::uint32_t value) {
    for (int byte = 0; byte < 4; ++byte) {
      output.put(static_cast<char>(value >> (8 * byte)));
    }
  };
  output.write("RIFF", 4); put32(riff_size); output.write("WAVEfmt ", 8);
  put32(16); put16(1); put16(channels); put32(sample_rate); put32(rate);
  put16(align); put16(16); output.write("data", 4); put32(bytes);
  output.write(reinterpret_cast<const char*>(pcm.data()),
               static_cast<std::streamsize>(bytes));
  if (!output) throw std::runtime_error("short WAV write");
}

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc != 3) {
      throw std::runtime_error(
          "usage: psprecomp_native_audio_fixture <input.pmf> <output.wav>");
    }
    const auto input = read_file(argv[1]);
    const auto parsed = extract_stream_zero(input);
    if (parsed.stream_zero.size() % kFrameStride != 0U) {
      throw std::runtime_error("stream-zero concatenation is not frame aligned");
    }
    const std::size_t frame_count = parsed.stream_zero.size() / kFrameStride;
    if (frame_count != kExpectedFrames) {
      throw std::runtime_error("fixture frame count changed: expected 1292");
    }

    psp_native_audio::CodecParameters parameters;
    psp_native_audio::Error parameter_error;
    if (!psp_native_audio::validate_qualified_parameters(
            psp_native_audio::kQualifiedCodecParams,
            psp_native_audio::kQualifiedSampleRateHz,
            psp_native_audio::kQualifiedChannels, parameters,
            parameter_error)) {
      throw std::runtime_error(parameter_error.message);
    }
    auto initialized = psp_native_audio::Atrac3PlusDecoder::create(parameters);
    if (!initialized.ok()) throw std::runtime_error(initialized.error.message);
    auto decoder = std::move(initialized.decoder);

    std::vector<std::int16_t> pcm;
    pcm.reserve(frame_count * psp_native_audio::kSamplesPerChannel *
                parameters.channels);
    std::unordered_set<std::uint64_t> frame_hashes;
    std::size_t nonzero = 0U;
    std::size_t saturated = 0U;
    float min_float = std::numeric_limits<float>::infinity();
    float max_float = -std::numeric_limits<float>::infinity();
    for (std::size_t frame = 0; frame < frame_count; ++frame) {
      const std::size_t at = frame * kFrameStride;
      const auto* header = parsed.stream_zero.data() + at;
      constexpr std::array<std::uint8_t, 8> expected_header{
          0x0fU, 0xd0U, 0x28U, 0x5cU, 0U, 0U, 0U, 0U};
      if (std::memcmp(header, expected_header.data(), expected_header.size()) != 0) {
        throw std::runtime_error("unexpected access-unit header at frame " +
                                 std::to_string(frame));
      }
      const auto codec_params = static_cast<std::uint16_t>(
          (static_cast<std::uint16_t>(header[2]) << 8U) | header[3]);
      const auto coded_bytes =
          (static_cast<std::size_t>(codec_params & 0x03ffU) * 8U) + 8U;
      if (codec_params != parameters.codec_params ||
          coded_bytes != parameters.coded_bytes ||
          kHeaderBytes + coded_bytes != kFrameStride) {
        throw std::runtime_error("header-derived coded length mismatch at frame " +
                                 std::to_string(frame));
      }
      const auto decoded = decoder->submit(header + kHeaderBytes, coded_bytes);
      if (!decoded.ok()) throw std::runtime_error(decoded.error.message);
      const auto& audio = *decoded.frame;
      frame_hashes.insert(fnv1a(audio.interleaved));
      nonzero += audio.nonzero_samples;
      saturated += audio.saturated_samples;
      min_float = std::min(min_float, audio.min_float);
      max_float = std::max(max_float, audio.max_float);
      pcm.insert(pcm.end(), audio.interleaved.begin(), audio.interleaved.end());
    }
    if (nonzero == 0U || frame_hashes.size() != frame_count) {
      throw std::runtime_error("decoded PCM did not prove nonzero distinct frames");
    }
    write_wav(argv[2], pcm, parameters.sample_rate_hz, parameters.channels);
    std::cout << "{\"private_pes_packets\":" << parsed.private_packets
              << ",\"stream_zero_pes\":" << parsed.stream_zero_packets
              << ",\"concatenated_bytes\":" << parsed.stream_zero.size()
              << ",\"access_units\":" << frame_count
              << ",\"codec_params\":\"0x" << std::hex
              << parameters.codec_params << "\",\"coded_bytes\":" << std::dec
              << parameters.coded_bytes
              << ",\"channels\":" << static_cast<unsigned>(parameters.channels)
              << ",\"sample_rate_hz\":" << parameters.sample_rate_hz
              << ",\"samples_per_frame\":"
              << psp_native_audio::kSamplesPerChannel
              << ",\"pcm_samples_per_channel\":"
              << (pcm.size() / parameters.channels)
              << ",\"nonzero_samples\":" << nonzero
              << ",\"saturated_samples\":" << saturated
              << ",\"distinct_frame_hashes\":" << frame_hashes.size()
              << ",\"pcm_fnv1a\":\"0x" << std::hex << fnv1a(pcm)
              << std::dec << "\",\"min_float\":" << std::setprecision(9)
              << min_float << ",\"max_float\":" << max_float << "}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "psprecomp_native_audio_fixture error: " << error.what() << "\n";
    return 2;
  }
}
