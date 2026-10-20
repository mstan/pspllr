#include "audio_pes.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

bool check(const bool condition, const std::string& message) {
  if (!condition) std::cerr << "audio PES test failure: " << message << "\n";
  return condition;
}

std::vector<std::uint8_t> read_file(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  input.seekg(0, std::ios::end);
  const auto size = input.tellg();
  if (size < 0) return {};
  input.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
  input.read(reinterpret_cast<char*>(data.data()),
             static_cast<std::streamsize>(data.size()));
  if (!input) return {};
  return data;
}

std::vector<std::uint8_t> synthetic_pes() {
  std::vector<std::uint8_t> packet;
  packet.reserve(6U + 3U + 4U + psp_native_mpeg::kAtracAccessUnitBytes);
  packet.insert(packet.end(), {0U, 0U, 1U, 0xbdU, 0U, 0U});
  packet.insert(packet.end(), {0x80U, 0U, 0U, 0U, 0U, 0U, 0U});
  constexpr std::array<std::uint8_t, 8> header{
      0x0fU, 0xd0U, 0x28U, 0x5cU, 0U, 0U, 0U, 0U};
  packet.insert(packet.end(), header.begin(), header.end());
  packet.insert(packet.end(), psp_native_mpeg::kAtracCodedBytes, 0x5aU);
  const auto packet_length = packet.size() - 6U;
  packet[4] = static_cast<std::uint8_t>(packet_length >> 8U);
  packet[5] = static_cast<std::uint8_t>(packet_length & 0xffU);
  return packet;
}

std::vector<std::uint8_t> synthetic_pts_pes(const bool malformed_marker) {
  std::vector<std::uint8_t> packet;
  packet.reserve(6U + 3U + 5U + 4U + psp_native_mpeg::kAtracAccessUnitBytes);
  packet.insert(packet.end(), {0U, 0U, 1U, 0xbdU, 0U, 0U});
  packet.insert(packet.end(), {0x80U, 0x80U, 0x05U});
  packet.insert(packet.end(), {0x21U, 0U, 1U, 0U, 1U});
  if (malformed_marker) packet[9U] = 0x20U;
  packet.insert(packet.end(), {0U, 0U, 0U, 0U});
  constexpr std::array<std::uint8_t, 8> header{
      0x0fU, 0xd0U, 0x28U, 0x5cU, 0U, 0U, 0U, 0U};
  packet.insert(packet.end(), header.begin(), header.end());
  packet.insert(packet.end(), psp_native_mpeg::kAtracCodedBytes, 0x5aU);
  const auto packet_length = packet.size() - 6U;
  packet[4] = static_cast<std::uint8_t>(packet_length >> 8U);
  packet[5] = static_cast<std::uint8_t>(packet_length & 0xffU);
  return packet;
}

std::vector<std::uint8_t> synthetic_nonprivate_with_embedded_private_start() {
  const std::vector<std::uint8_t> body{
      0x7eU, 0x00U, 0x00U, 0x01U, 0xbdU, 0x42U, 0x13U, 0x00U, 0xffU};
  std::vector<std::uint8_t> packet{0U, 0U, 1U, 0xbeU, 0U, 0U};
  packet[4] = static_cast<std::uint8_t>(body.size() >> 8U);
  packet[5] = static_cast<std::uint8_t>(body.size() & 0xffU);
  packet.insert(packet.end(), body.begin(), body.end());
  return packet;
}

bool test_one_byte_split() {
  psp_native_mpeg::AtracPrivatePesParser parser;
  if (!check(parser.append(nullptr, 0U).status ==
                 psp_native_mpeg::AudioPesStatus::no_complete_unit,
             "empty null append was rejected")) return false;
  const auto packet = synthetic_pes();
  for (const auto byte : packet) {
    const auto result = parser.append(&byte, 1U);
    if (!check(result.status != psp_native_mpeg::AudioPesStatus::malformed &&
                   result.status != psp_native_mpeg::AudioPesStatus::limit_exceeded,
               "one-byte synthetic split was rejected")) {
      return false;
    }
  }
  if (!check(parser.finish().status == psp_native_mpeg::AudioPesStatus::finished,
             "synthetic finish did not prove zero residual")) return false;
  const auto unit = parser.pop();
  if (!check(unit.has_value(), "synthetic AU was not queued")) return false;
  if (!check(unit->header.size() == psp_native_mpeg::kAtracHeaderBytes &&
                 unit->coded.size() == psp_native_mpeg::kAtracCodedBytes &&
                 unit->codec_params == psp_native_mpeg::kAtracCodecParams &&
                 !unit->pts_90khz.has_value(),
             "synthetic AU shape or unknown PTS changed")) return false;
  return check(!parser.pop().has_value(), "synthetic parser queued extra data");
}

bool test_ordered_nonprivate_skip() {
  psp_native_mpeg::AtracPrivatePesParser parser;
  const auto nonprivate = synthetic_nonprivate_with_embedded_private_start();
  const auto private_packet = synthetic_pes();
  const std::array<std::uint8_t, 4> end_code{0U, 0U, 1U, 0xb9U};
  std::vector<std::uint8_t> stream(end_code.begin(), end_code.end());
  stream.insert(stream.end(), nonprivate.begin(), nonprivate.end());
  stream.insert(stream.end(), private_packet.begin(), private_packet.end());
  const auto result = parser.append(stream.data(), stream.size());
  if (!check(result.status == psp_native_mpeg::AudioPesStatus::appended_unit,
             "embedded non-private start disturbed packet ordering")) return false;
  if (!check(parser.finish().status == psp_native_mpeg::AudioPesStatus::finished,
             "ordered non-private skip left residual input")) return false;
  const auto unit = parser.pop();
  return check(unit.has_value() && !parser.pop().has_value(),
               "ordered skip did not yield exactly one private AU");
}

bool test_malformed_headers() {
  {
    psp_native_mpeg::AtracPrivatePesParser parser;
    auto packet = synthetic_pes();
    packet[6U] = 0U;
    const auto result = parser.append(packet.data(), packet.size());
    if (!check(result.status == psp_native_mpeg::AudioPesStatus::malformed,
               "missing MPEG-2 PES marker was accepted")) return false;
  }
  {
    psp_native_mpeg::AtracPrivatePesParser parser;
    const auto packet = synthetic_pts_pes(true);
    const auto result = parser.append(packet.data(), packet.size());
    if (!check(result.status == psp_native_mpeg::AudioPesStatus::malformed,
               "malformed PTS marker was accepted")) return false;
  }
  {
    psp_native_mpeg::AtracPrivatePesParser parser;
    auto packet = synthetic_pes();
    packet[7U] = 0x40U;
    const auto result = parser.append(packet.data(), packet.size());
    return check(result.status == psp_native_mpeg::AudioPesStatus::malformed,
                 "invalid PTS/DTS flag type was accepted");
  }
}

bool test_psmf_header_validation() {
  {
    psp_native_mpeg::AtracPrivatePesParser parser;
    const std::array<std::uint8_t, 12> bad_version{
        'P', 'S', 'M', 'F', '0', '0', '1', '3', 0U, 0U, 8U, 0U};
    const auto result = parser.append(bad_version.data(), bad_version.size());
    if (!check(result.status == psp_native_mpeg::AudioPesStatus::malformed,
               "unsupported PSMF version was accepted")) return false;
  }
  {
    psp_native_mpeg::AtracPrivatePesParser parser;
    const std::array<std::uint8_t, 12> bad_offset{
        'P', 'S', 'M', 'F', '0', '0', '1', '4', 0U, 0U, 4U, 0U};
    const auto result = parser.append(bad_offset.data(), bad_offset.size());
    return check(result.status == psp_native_mpeg::AudioPesStatus::malformed,
                 "unsupported PSMF data offset was accepted");
  }
}

bool test_actual_fixture(const std::string& path) {
  const auto data = read_file(path);
  if (!check(!data.empty(), "actual PMF could not be read")) return false;
  psp_native_mpeg::AtracPrivatePesParser parser;
  if (!check(parser.append(nullptr, 0U).status ==
                 psp_native_mpeg::AudioPesStatus::no_complete_unit,
             "empty append changed PSMF source detection")) return false;
  constexpr std::array<std::size_t, 8> chunks{1U, 7U, 64U, 511U,
                                               1024U, 2048U, 13U, 307U};
  std::size_t offset = 0U;
  std::size_t chunk_index = 0U;
  while (offset < data.size()) {
    const std::size_t count =
        std::min(chunks[chunk_index % chunks.size()], data.size() - offset);
    const auto result = parser.append(data.data() + offset, count);
    if (!check(result.status != psp_native_mpeg::AudioPesStatus::malformed &&
                   result.status != psp_native_mpeg::AudioPesStatus::limit_exceeded,
               "actual PMF chunk was rejected: " + result.error)) return false;
    offset += count;
    ++chunk_index;
  }
  const auto finish_result = parser.finish();
  if (!check(finish_result.status == psp_native_mpeg::AudioPesStatus::finished,
             "actual PMF has trailing or partial data: " + parser.error() +
                 " pending=" + std::to_string(parser.pending_bytes()) +
                 " queued=" + std::to_string(parser.queued_units()))) {
    return false;
  }
  std::size_t count = 0U;
  std::size_t pts_count = 0U;
  while (const auto unit = parser.pop()) {
    if (!check(unit->header.size() == psp_native_mpeg::kAtracHeaderBytes &&
                   unit->coded.size() == psp_native_mpeg::kAtracCodedBytes &&
                   unit->codec_params == psp_native_mpeg::kAtracCodecParams &&
                   unit->sequence == count,
               "actual AU shape or sequence changed at " +
                   std::to_string(count))) return false;
    if (unit->pts_90khz.has_value()) ++pts_count;
    ++count;
  }
  if (!check(count == 1292U, "actual PMF did not yield 1292 AUs")) return false;
  if (!check(pts_count == 482U,
             "actual PMF PTS associations changed: " +
                 std::to_string(pts_count))) return false;
  return check(parser.pending_bytes() == 0U,
               "actual parser retained residual bytes");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 1 && argc != 2) {
    std::cerr << "usage: test_audio_pes [actual-opening.pmf|--synthetic-only]\n";
    return 2;
  }
  if (!test_one_byte_split()) return 1;
  if (!test_ordered_nonprivate_skip()) return 1;
  if (!test_malformed_headers()) return 1;
  if (!test_psmf_header_validation()) return 1;
  if (argc == 1 || std::string(argv[1]) != "--synthetic-only") {
    if (argc != 2 || !test_actual_fixture(argv[1])) return 1;
  }
  if (argc == 2 && std::string(argv[1]) == "--synthetic-only") {
    std::cout << "audio PES parser synthetic checks passed: ordered skip + "
                  "malformed-header guards\n";
  } else {
    std::cout << "audio PES parser checks passed: ordered skip + malformed-header "
                  "guards + 1292 actual AUs, "
                  "744 coded bytes each, 482 PTS associations, zero residual\n";
  }
  return 0;
}
