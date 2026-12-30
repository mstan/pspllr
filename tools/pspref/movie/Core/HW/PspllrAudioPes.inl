#include "Core/HW/PspllrAudioPes.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <utility>

namespace psp_native_mpeg {
namespace {

constexpr std::array<std::uint8_t, 3> kMpegStart{0U, 0U, 1U};
constexpr std::array<std::uint8_t, 8> kAtracHeader{
    0x0fU, 0xd0U, 0x28U, 0x5cU, 0U, 0U, 0U, 0U};

std::uint16_t read_be16(const std::vector<std::uint8_t>& data,
                        const std::size_t offset) noexcept {
  return static_cast<std::uint16_t>(
      (static_cast<std::uint16_t>(data[offset]) << 8U) |
      data[offset + 1U]);
}

std::uint32_t read_be24(const std::vector<std::uint8_t>& data,
                        const std::size_t offset) noexcept {
  return (static_cast<std::uint32_t>(data[offset]) << 16U) |
         (static_cast<std::uint32_t>(data[offset + 1U]) << 8U) |
         data[offset + 2U];
}

std::uint32_t read_be32(const std::vector<std::uint8_t>& data,
                        const std::size_t offset) noexcept {
  return (static_cast<std::uint32_t>(data[offset]) << 24U) |
         (static_cast<std::uint32_t>(data[offset + 1U]) << 16U) |
         (static_cast<std::uint32_t>(data[offset + 2U]) << 8U) |
         data[offset + 3U];
}

bool parse_pts(const std::vector<std::uint8_t>& data, const std::size_t offset,
               const bool has_dts, std::int64_t& output) noexcept {
  const std::uint8_t expected_type = has_dts ? 0x30U : 0x20U;
  if ((data[offset] & 0xf0U) != expected_type ||
      (data[offset] & 0x01U) == 0U ||
      (data[offset + 2U] & 0x01U) == 0U ||
      (data[offset + 4U] & 0x01U) == 0U) {
    return false;
  }
  output = (static_cast<std::int64_t>((data[offset] >> 1U) & 0x07U) << 30U) |
         (static_cast<std::int64_t>(data[offset + 1U]) << 22U) |
         (static_cast<std::int64_t>((data[offset + 2U] >> 1U) & 0x7fU)
          << 15U) |
         (static_cast<std::int64_t>(data[offset + 3U]) << 7U) |
         static_cast<std::int64_t>((data[offset + 4U] >> 1U) & 0x7fU);
  return true;
}

std::size_t find_mpeg_start(const std::vector<std::uint8_t>& data) {
  constexpr std::array<std::uint8_t, 3> start{0U, 0U, 1U};
  if (data.size() < start.size()) {
    return std::numeric_limits<std::size_t>::max();
  }
  const auto found = std::search(data.begin(), data.end(), start.begin(),
                                 start.end());
  if (found == data.end()) return std::numeric_limits<std::size_t>::max();
  return static_cast<std::size_t>(found - data.begin());
}

}  // namespace

AtracPrivatePesParser::AtracPrivatePesParser(AudioPesLimits limits)
    : limits_(limits) {}

AudioPesResult AtracPrivatePesParser::result(
    const AudioPesStatus status) const {
  return AudioPesResult{status, error_};
}

AudioPesResult AtracPrivatePesParser::fail(const AudioPesStatus status,
                                           std::string message) {
  failed_ = true;
  error_ = std::move(message);
  return result(status);
}

AudioPesResult AtracPrivatePesParser::append(const std::uint8_t* bytes,
                                             const std::size_t size) {
  if (failed_) return result(AudioPesStatus::malformed);
  if (finished_) return fail(AudioPesStatus::malformed,
                             "audio PES append after finish");
  if (bytes == nullptr && size != 0U) {
    return fail(AudioPesStatus::malformed, "null audio PES input");
  }
  if (size > limits_.max_input_bytes || input_.size() >
                                            limits_.max_input_bytes - size) {
    return fail(AudioPesStatus::limit_exceeded,
                "audio PES input buffer limit exceeded");
  }
  if (size != 0U) input_.insert(input_.end(), bytes, bytes + size);
  return process_input();
}

AudioPesResult AtracPrivatePesParser::process_input() {
  bool appended = false;
  for (;;) {
    if (!initial_source_decided_) {
      if (input_.empty()) {
        return result(appended ? AudioPesStatus::appended_unit
                               : AudioPesStatus::no_complete_unit);
      }
      constexpr std::array<std::uint8_t, 4> psmf_magic{
          'P', 'S', 'M', 'F'};
      if (input_[0U] == psmf_magic[0U]) {
        if (input_.size() < psmf_magic.size()) {
          return result(appended ? AudioPesStatus::appended_unit
                                 : AudioPesStatus::no_complete_unit);
        }
        if (!std::equal(psmf_magic.begin(), psmf_magic.end(), input_.begin())) {
          initial_source_decided_ = true;
        } else {
          constexpr std::array<std::uint8_t, 4> psmf_version{
              '0', '0', '1', '4'};
          if (input_.size() < 12U) {
            return result(appended ? AudioPesStatus::appended_unit
                                   : AudioPesStatus::no_complete_unit);
          }
          if (!std::equal(psmf_version.begin(), psmf_version.end(),
                          input_.begin() + 4) ||
              read_be32(input_, 8U) != 0x800U) {
            return fail(AudioPesStatus::malformed,
                        "unsupported PSMF version or data offset");
          }
          if (input_.size() < 0x800U) {
            return result(appended ? AudioPesStatus::appended_unit
                                   : AudioPesStatus::no_complete_unit);
          }
          drop_input(0x800);
          initial_source_decided_ = true;
        }
      } else {
        initial_source_decided_ = true;
      }
    }
    const std::size_t packet = find_mpeg_start(input_);
    if (packet == std::numeric_limits<std::size_t>::max()) {
      // PSMF headers precede the first private PES and are deliberately
      // ignored.  After audio has started, consume the known MPEG trailer
      // packets (the fixture ends in a bounded 0xbe padding PES) so finish()
      // can distinguish valid padding from a truncated private PES.
      if (input_.size() > kMpegStart.size() - 1U) {
        drop_input(input_.size()-(kMpegStart.size()-1U));
      }
      return result(appended ? AudioPesStatus::appended_unit
                             : AudioPesStatus::no_complete_unit);
    }
    if (packet != 0U) drop_input(packet);
    if (input_.size() < 4U) {
      return result(appended ? AudioPesStatus::appended_unit
                             : AudioPesStatus::no_complete_unit);
    }
    const std::uint8_t stream_id = input_[3U];
    if (stream_id != 0xbdU) {
      std::size_t nonprivate_size = 0U;
      if (stream_id == 0xb9U) {
        nonprivate_size = 4U;
      } else if (stream_id == 0xbaU) {
        if (input_.size() < 14U) {
          return result(appended ? AudioPesStatus::appended_unit
                                 : AudioPesStatus::no_complete_unit);
        }
        nonprivate_size = 14U + (input_[13U] & 0x07U);
      } else {
        if (input_.size() < 6U) {
          return result(appended ? AudioPesStatus::appended_unit
                                 : AudioPesStatus::no_complete_unit);
        }
        const std::size_t nonprivate_length = read_be16(input_, 4U);
        if (nonprivate_length == 0U) {
          return fail(AudioPesStatus::malformed,
                      "unbounded non-private MPEG packet is unsupported");
        }
        nonprivate_size = 6U + nonprivate_length;
      }
      if (nonprivate_size > limits_.max_input_bytes) {
        return fail(AudioPesStatus::limit_exceeded,
                    "non-private MPEG packet exceeds input buffer limit");
      }
      if (input_.size() < nonprivate_size) {
        return result(appended ? AudioPesStatus::appended_unit
                               : AudioPesStatus::no_complete_unit);
      }
      drop_input(nonprivate_size);
      continue;
    }
    if (input_.size() < 6U) {
      return result(appended ? AudioPesStatus::appended_unit
                             : AudioPesStatus::no_complete_unit);
    }
    const std::size_t packet_length = read_be16(input_, 4U);
    if (packet_length == 0U) {
      return fail(AudioPesStatus::malformed,
                  "unbounded private PES is unsupported");
    }
    const std::size_t packet_size = 6U + packet_length;
    if (packet_size > limits_.max_input_bytes) {
      return fail(AudioPesStatus::limit_exceeded,
                  "private PES exceeds input buffer limit");
    }
    if (input_.size() < packet_size) {
      return result(appended ? AudioPesStatus::appended_unit
                             : AudioPesStatus::no_complete_unit);
    }
    const auto handled = process_private_pes(packet_size);
    if (handled.status == AudioPesStatus::malformed ||
        handled.status == AudioPesStatus::limit_exceeded) {
      return handled;
    }
    appended = appended || handled.status == AudioPesStatus::appended_unit;
    drop_input(packet_size);
  }
}

AudioPesResult AtracPrivatePesParser::process_private_pes(
    const std::size_t packet_size) {
  if (packet_size < 9U || input_[3U] != 0xbdU) {
    return fail(AudioPesStatus::malformed, "invalid private PES header");
  }
  if ((input_[6U] & 0xc0U) != 0x80U) {
    return fail(AudioPesStatus::malformed,
                "private PES is missing the MPEG-2 header marker");
  }
  const std::size_t header_length = input_[8U];
  const std::size_t payload = 9U + header_length;
  if (payload > packet_size) {
    return fail(AudioPesStatus::malformed,
                "private PES optional header exceeds packet");
  }
  std::optional<std::int64_t> pts;
  const std::uint8_t flags = input_[7U];
  const std::uint8_t pts_type = flags & 0xc0U;
  if (pts_type == 0x40U) {
    return fail(AudioPesStatus::malformed,
                "private PES has an invalid PTS/DTS flag type");
  }
  if (pts_type == 0x80U || pts_type == 0xc0U) {
    const std::size_t required_header = pts_type == 0xc0U ? 10U : 5U;
    if (header_length < required_header ||
        9U + required_header > packet_size) {
      return fail(AudioPesStatus::malformed, "private PES has truncated PTS");
    }
    std::int64_t parsed_pts = 0;
    if (!parse_pts(input_, 9U, pts_type == 0xc0U, parsed_pts)) {
      return fail(AudioPesStatus::malformed,
                  "private PES has malformed PTS marker bits or type");
    }
    pts = parsed_pts;
  } else if (pts_type != 0U) {
    return fail(AudioPesStatus::malformed,
                "private PES has unsupported PTS/DTS flag type");
  }
  if (payload >= packet_size) {
    return fail(AudioPesStatus::malformed, "private PES has no selector");
  }
  if (input_[payload] != 0U) return result(AudioPesStatus::no_complete_unit);
  if (payload + 4U > packet_size) {
    return fail(AudioPesStatus::malformed,
                "stream-zero PES has no four-byte private prefix");
  }
  const std::size_t payload_bytes = packet_size - (payload + 4U);
  const std::uint32_t first_au_offset = read_be24(input_, payload + 1U);
  const std::uint64_t packet_start = stream_bytes_seen_;
  const std::uint64_t expected_boundary =
      packet_start == 0U
          ? 0U
          : ((packet_start + kAtracAccessUnitBytes - 1U) /
             kAtracAccessUnitBytes) * kAtracAccessUnitBytes;
  // The reached MMX final private PES has prefix0000ffff, no PTS and76
  // continuation bytes: it finishes an AU exactly at packet end and starts none.
  // Admit the no-new-AU marker only when framing proves there is no new start.
  const bool no_new_au = first_au_offset == 0xffffU;
  if (no_new_au ? (pts.has_value() || payload_bytes > expected_boundary - packet_start)
                : (first_au_offset != expected_boundary - packet_start ||
                   static_cast<std::uint64_t>(first_au_offset) > payload_bytes)) {
    return fail(AudioPesStatus::malformed,
                "private prefix does not identify the next 752-byte AU boundary");
  }
  if (pts.has_value()) {
    const std::uint64_t pts_offset = packet_start + first_au_offset;
    if (pts_by_offset_.size() >= limits_.max_queued_units ||
        !pts_by_offset_.emplace(pts_offset, *pts).second) {
      return fail(AudioPesStatus::limit_exceeded,
                  "audio PTS association limit exceeded or duplicated");
    }
  }
  const auto handled = process_audio_bytes(
      input_.data() + payload + 4U, payload_bytes, first_au_offset, pts,
      input_origin_+payload+4U);
  if (handled.status == AudioPesStatus::malformed ||
      handled.status == AudioPesStatus::limit_exceeded) {
    return handled;
  }
  stream_bytes_seen_ += payload_bytes;
  return handled.status == AudioPesStatus::appended_unit
             ? handled
             : result(AudioPesStatus::no_complete_unit);
}

AudioPesResult AtracPrivatePesParser::process_audio_bytes(
    const std::uint8_t* bytes, const std::size_t size,
    const std::uint32_t /*first_au_offset*/,
    const std::optional<std::int64_t> /*pts*/, const std::uint64_t source_begin) {
  if (size > limits_.max_partial_bytes || audio_buffer_.size() >
                                             limits_.max_partial_bytes - size) {
    return fail(AudioPesStatus::limit_exceeded,
                "partial ATRAC audio buffer limit exceeded");
  }
  audio_sources_.Append(size,source_begin);
  audio_buffer_.insert(audio_buffer_.end(), bytes, bytes + size);
  bool appended = false;
  while (audio_buffer_.size() >= kAtracAccessUnitBytes) {
    if (units_.size() >= limits_.max_queued_units) {
      return fail(AudioPesStatus::limit_exceeded,
                  "queued ATRAC access-unit limit exceeded");
    }
    if (std::memcmp(audio_buffer_.data(), kAtracHeader.data(),
                    kAtracHeader.size()) != 0) {
      return fail(AudioPesStatus::malformed,
                  "unexpected ATRAC access-unit header");
    }
    const auto codec_params = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(audio_buffer_[2U]) << 8U) |
        audio_buffer_[3U]);
    const auto coded_bytes =
        (static_cast<std::size_t>(codec_params & 0x03ffU) * 8U) + 8U;
    if (codec_params != kAtracCodecParams ||
        coded_bytes != kAtracCodedBytes ||
        kAtracHeaderBytes + coded_bytes != kAtracAccessUnitBytes) {
      return fail(AudioPesStatus::malformed,
                  "unsupported ATRAC codec parameters or AU length");
    }
    AtracAccessUnit unit;
    unit.source=audio_sources_.Slice(0,kAtracAccessUnitBytes);
    unit.header.assign(audio_buffer_.begin(),
                       audio_buffer_.begin() + kAtracHeaderBytes);
    unit.coded.assign(audio_buffer_.begin() + kAtracHeaderBytes,
                      audio_buffer_.begin() + kAtracAccessUnitBytes);
    unit.codec_params = codec_params;
    unit.sequence = next_sequence_++;
    const auto pts = pts_by_offset_.find(audio_buffer_offset_);
    if (pts != pts_by_offset_.end()) {
      unit.pts_90khz = pts->second;
      pts_by_offset_.erase(pts);
    }
    units_.push_back(std::move(unit));
    audio_buffer_.erase(audio_buffer_.begin(),
                        audio_buffer_.begin() + kAtracAccessUnitBytes);
    audio_sources_.Drop(kAtracAccessUnitBytes);
    audio_buffer_offset_ += kAtracAccessUnitBytes;
    appended = true;
  }
  return result(appended ? AudioPesStatus::appended_unit
                         : AudioPesStatus::no_complete_unit);
}

AudioPesResult AtracPrivatePesParser::finish() {
  if (failed_) return result(AudioPesStatus::malformed);
  if (finished_) return result(AudioPesStatus::finished);
  const auto processed = process_input();
  if (processed.status == AudioPesStatus::malformed ||
      processed.status == AudioPesStatus::limit_exceeded) {
    return processed;
  }
  if (!input_.empty() || !audio_buffer_.empty() || !pts_by_offset_.empty()) {
    return fail(AudioPesStatus::malformed,
                "trailing PES, partial ATRAC AU, or unmatched PTS remains");
  }
  finished_ = true;
  return result(AudioPesStatus::finished);
}

std::size_t AtracPrivatePesParser::discard_partial() {
  const std::size_t bytes = pending_bytes();
  drop_input(input_.size());
  audio_buffer_offset_ += audio_buffer_.size();
  audio_buffer_.clear();
  audio_sources_.Clear();
  pts_by_offset_.clear();
  return bytes;
}

bool AtracPrivatePesParser::oldest_source(std::uint64_t &position) const {
 const std::uint64_t frontier=input_origin_+input_.size();position=frontier;
 if(!source_valid_ || !audio_sources_.Matches(audio_buffer_.size()) ||
    !audio_sources_.Slice(0,audio_buffer_.size()).Before(frontier)) return false;
 if(!input_.empty()) position=std::min(position,input_origin_);
 position=std::min(position,audio_sources_.Oldest(frontier));
 for(const auto &unit:units_) {
  if(!unit.source.Before(frontier) || unit.source.empty()) return false;
  position=std::min(position,unit.source.begin);
 }
 return true;
}

std::optional<AtracAccessUnit> AtracPrivatePesParser::pop() {
  if (units_.empty()) return std::nullopt;
  AtracAccessUnit unit = std::move(units_.front());
  units_.pop_front();
  return unit;
}

}  // namespace psp_native_mpeg
