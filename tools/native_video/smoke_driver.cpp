#include "../../runtime/src/native_video/h264_decoder.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

using psprecomp::native_video::DecodeEvent;
using psprecomp::native_video::DecodeState;
using psprecomp::native_video::DecodedFrame;
using psprecomp::native_video::H264Decoder;

struct Stats final {
  std::uint64_t records{};
  std::uint64_t payload_bytes{};
  std::uint64_t source_timestamped_records{};
  std::int64_t source_first_pts{std::numeric_limits<std::int64_t>::max()};
  std::int64_t source_last_pts{std::numeric_limits<std::int64_t>::min()};
  std::uint64_t frames{};
  std::uint64_t nonzero_frames{};
  int width{};
  int height{};
  std::uint64_t first_hash{};
  std::uint64_t middle_hash{};
  std::uint64_t late_hash{};
  std::uint64_t frame_hash{1469598103934665603ULL};
  std::optional<std::int64_t> decoded_first_pts;
  std::optional<std::int64_t> decoded_last_pts;
  std::unordered_set<std::uint64_t> distinct_hashes;
};

[[nodiscard]] std::uint64_t read_le64(const std::uint8_t* bytes) {
  std::uint64_t value{};
  for (unsigned index = 0U; index < 8U; ++index) {
    value |= static_cast<std::uint64_t>(bytes[index]) << (index * 8U);
  }
  return value;
}

[[nodiscard]] std::uint32_t read_le32(const std::uint8_t* bytes) {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8U) |
         (static_cast<std::uint32_t>(bytes[2]) << 16U) |
         (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

[[nodiscard]] std::string hex(const std::uint64_t value) {
  std::ostringstream output;
  output << "0x" << std::hex << value;
  return output.str();
}

[[nodiscard]] std::string json_string(const std::string& value) {
  std::string escaped;
  escaped.reserve(value.size());
  for (const auto character : value) {
    if (character == '\\' || character == '"') escaped.push_back('\\');
    if (character == '\n') {
      escaped += "\\n";
    } else if (character == '\r') {
      escaped += "\\r";
    } else if (character == '\t') {
      escaped += "\\t";
    } else {
      escaped.push_back(character);
    }
  }
  return escaped;
}

[[nodiscard]] std::uint64_t hash_plane(const std::vector<std::uint8_t>& plane) {
  std::uint64_t hash = 1469598103934665603ULL;
  for (const auto byte : plane) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  }
  return hash;
}

[[nodiscard]] std::uint64_t frame_signature(const DecodedFrame& frame) {
  const auto y = hash_plane(frame.y);
  const auto u = hash_plane(frame.u);
  const auto v = hash_plane(frame.v);
  std::uint64_t signature = y;
  signature ^= u + 0x9e3779b97f4a7c15ULL + (signature << 6U) +
               (signature >> 2U);
  signature ^= v + 0x9e3779b97f4a7c15ULL + (signature << 6U) +
               (signature >> 2U);
  return signature;
}

[[nodiscard]] bool nonzero(const std::vector<std::uint8_t>& plane) {
  return std::any_of(plane.begin(), plane.end(), [](const auto byte) {
    return byte != 0U;
  });
}

bool write_ppm(const DecodedFrame& frame, const std::filesystem::path& path) {
  std::ofstream output(path, std::ios::binary);
  if (!output) return false;
  output << "P6\n" << frame.width << ' ' << frame.height << "\n255\n";
  const int chroma_width = (frame.width + 1) / 2;
  for (int y = 0; y < frame.height; ++y) {
    for (int x = 0; x < frame.width; ++x) {
      const int luma = frame.y[static_cast<std::size_t>(y) * frame.width + x];
      const int chroma = static_cast<std::size_t>(y / 2) * chroma_width + x / 2;
      const int u = frame.u[chroma];
      const int v = frame.v[chroma];
      const int red = std::clamp(luma + ((1436 * (v - 128)) >> 10), 0, 255);
      const int green = std::clamp(
          luma - ((352 * (u - 128) + 731 * (v - 128)) >> 10), 0, 255);
      const int blue = std::clamp(luma + ((1815 * (u - 128)) >> 10), 0, 255);
      output.put(static_cast<char>(red));
      output.put(static_cast<char>(green));
      output.put(static_cast<char>(blue));
    }
  }
  return output.good();
}

void consume(const DecodeEvent& event, Stats& stats,
             const std::filesystem::path& ppm_dir) {
  if (event.state == DecodeState::Error) {
    throw std::runtime_error(event.error.empty() ? "decoder error" : event.error);
  }
  for (const auto& frame : event.frames) {
    ++stats.frames;
    if (stats.frames == 1U) {
      stats.width = frame.width;
      stats.height = frame.height;
      if (!ppm_dir.empty() && !write_ppm(frame, ppm_dir / "first.ppm")) {
        throw std::runtime_error("cannot write first PPM");
      }
      stats.first_hash = frame_signature(frame);
    }
    if (frame.pts) {
      if (!stats.decoded_first_pts || *frame.pts < *stats.decoded_first_pts) {
        stats.decoded_first_pts = frame.pts;
      }
      if (!stats.decoded_last_pts || *frame.pts > *stats.decoded_last_pts) {
        stats.decoded_last_pts = frame.pts;
      }
    }
    if (stats.frames == 3300U) {
      stats.middle_hash = frame_signature(frame);
      if (!ppm_dir.empty() && !write_ppm(frame, ppm_dir / "middle.ppm")) {
        throw std::runtime_error("cannot write middle PPM");
      }
    }
    if (stats.frames == 6400U) {
      stats.late_hash = frame_signature(frame);
      if (!ppm_dir.empty() && !write_ppm(frame, ppm_dir / "late.ppm")) {
        throw std::runtime_error("cannot write late PPM");
      }
    }
    const auto signature = frame_signature(frame);
    stats.distinct_hashes.insert(signature);
    stats.frame_hash ^= signature + 0x9e3779b97f4a7c15ULL +
                        (stats.frame_hash << 6U) + (stats.frame_hash >> 2U);
    if (nonzero(frame.y) || nonzero(frame.u) || nonzero(frame.v)) {
      ++stats.nonzero_frames;
    }
  }
}

void write_report(const std::filesystem::path& path, const H264Decoder& decoder,
                  const Stats& stats, const std::string& status,
                  const std::string& error) {
  const auto info = H264Decoder::build_info();
  std::ofstream output(path);
  if (!output) throw std::runtime_error("cannot write decoder report");
  output << "{\n"
         << "  \"schema\": \"psprecomp.native-video.h264-smoke.v1\",\n"
         << "  \"status\": \"" << status << "\",\n"
         << "  \"error\": \"" << json_string(error) << "\",\n"
         << "  \"codec\": \"h264\",\n"
         << "  \"avcodec_version\": " << info.avcodec_version << ",\n"
         << "  \"avutil_version\": " << info.avutil_version << ",\n"
         << "  \"avcodec_license\": \"" << json_string(info.avcodec_license)
         << "\",\n"
         << "  \"avutil_license\": \"" << json_string(info.avutil_license)
         << "\",\n"
         << "  \"lgpl_only\": "
         << (H264Decoder::license_is_lgpl_only(info) ? "true" : "false") << ",\n"
         << "  \"avcodec_configuration\": \""
         << json_string(info.avcodec_configuration)
         << "\",\n"
         << "  \"records\": " << stats.records << ",\n"
         << "  \"payload_bytes\": " << stats.payload_bytes << ",\n"
         << "  \"source_timestamped_records\": "
         << stats.source_timestamped_records << ",\n"
         << "  \"source_first_pts_90k\": "
         << (stats.source_first_pts == std::numeric_limits<std::int64_t>::max()
                 ? -1
                 : stats.source_first_pts)
         << ",\n"
         << "  \"source_last_pts_90k\": "
         << (stats.source_last_pts == std::numeric_limits<std::int64_t>::min()
                 ? -1
                 : stats.source_last_pts)
         << ",\n"
         << "  \"frames\": " << stats.frames << ",\n"
         << "  \"nonzero_frames\": " << stats.nonzero_frames << ",\n"
         << "  \"width\": " << stats.width << ",\n"
         << "  \"height\": " << stats.height << ",\n"
         << "  \"distinct_frame_hashes\": " << stats.distinct_hashes.size()
         << ",\n"
         << "  \"first_frame_hash\": \"" << hex(stats.first_hash) << "\",\n"
         << "  \"middle_frame_hash\": \"" << hex(stats.middle_hash) << "\",\n"
         << "  \"late_frame_hash\": \"" << hex(stats.late_hash) << "\",\n"
         << "  \"frame_hash_fnv_mix\": \"" << hex(stats.frame_hash) << "\",\n"
         << "  \"decoded_first_frame_pts_90k\": "
         << (stats.decoded_first_pts ? *stats.decoded_first_pts : -1) << ",\n"
         << "  \"decoded_last_frame_pts_90k\": "
         << (stats.decoded_last_pts ? *stats.decoded_last_pts : -1) << "\n"
         << "}\n";
  (void)decoder;
}

struct Args final {
  std::filesystem::path input;
  std::filesystem::path report;
  std::filesystem::path ppm_dir;
};

Args parse_args(const int argc, char** argv) {
  Args args;
  for (int index = 1; index < argc; ++index) {
    const std::string option = argv[index];
    if (option == "--input" && index + 1 < argc) args.input = argv[++index];
    else if (option == "--report" && index + 1 < argc) args.report = argv[++index];
    else if (option == "--ppm-dir" && index + 1 < argc) args.ppm_dir = argv[++index];
    else throw std::runtime_error("unknown or incomplete option: " + option);
  }
  if (args.input.empty() || args.report.empty()) {
    throw std::runtime_error("usage: smoke --input records.pesbin --report report.json [--ppm-dir dir]");
  }
  return args;
}

}  // namespace

int main(const int argc, char** argv) {
  Args args;
  try {
    args = parse_args(argc, argv);
    if (!args.ppm_dir.empty()) std::filesystem::create_directories(args.ppm_dir);
    H264Decoder decoder;
    Stats stats;
    std::ifstream input(args.input, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open PES record input");
    for (;;) {
      std::uint8_t header[12]{};
      input.read(reinterpret_cast<char*>(header), sizeof(header));
      const auto read = input.gcount();
      if (read == 0 && input.eof()) break;
      if (read != static_cast<std::streamsize>(sizeof(header))) {
        throw std::runtime_error("truncated PES record header");
      }
      const auto pts = read_le64(header);
      const auto size = read_le32(header + 8U);
      if (size == 0U || size > 32U * 1024U * 1024U) {
        throw std::runtime_error("invalid PES record size");
      }
      std::vector<std::uint8_t> payload(size);
      input.read(reinterpret_cast<char*>(payload.data()), size);
      if (input.gcount() != static_cast<std::streamsize>(size)) {
        throw std::runtime_error("truncated PES record payload");
      }
      ++stats.records;
      stats.payload_bytes += size;
      if (pts != 0U) {
        if (pts > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
          throw std::runtime_error("PES PTS exceeds signed decoder range");
        }
        ++stats.source_timestamped_records;
        stats.source_first_pts = std::min(stats.source_first_pts,
                                          static_cast<std::int64_t>(pts));
        stats.source_last_pts = std::max(stats.source_last_pts,
                                         static_cast<std::int64_t>(pts));
      }
      const auto event = decoder.push(payload.data(), payload.size(),
                                      pts == 0U ? std::nullopt
                                                : std::optional<std::int64_t>(static_cast<std::int64_t>(pts)));
      consume(event, stats, args.ppm_dir);
    }
    for (;;) {
      const auto event = decoder.finish();
      consume(event, stats, args.ppm_dir);
      if (event.state == DecodeState::End) break;
      if (event.state == DecodeState::NeedInput) {
        throw std::runtime_error("decoder finish returned NeedInput");
      }
    }
    if (stats.records == 0U) {
      throw std::runtime_error("decoder input contained no PES records");
    }
    if (stats.frames == 0U) {
      throw std::runtime_error("decoder accepted input but produced no frames");
    }
    write_report(args.report, decoder, stats, "success", "");
    return 0;
  } catch (const std::exception& error) {
    try {
      H264Decoder decoder;
      write_report(args.report, decoder, Stats{}, "error", error.what());
    } catch (...) {
      // Preserve the nonzero process result if even the structured error
      // receipt cannot be written.
    }
    return 3;
  }
}
