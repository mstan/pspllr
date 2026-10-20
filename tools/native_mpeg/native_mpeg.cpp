#include "native_mpeg.hpp"

#include "h264_decoder.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>

namespace psp_native_mpeg {
namespace {

[[nodiscard]] std::size_t find_start_code(
    const std::vector<std::uint8_t>& data, const std::size_t from) noexcept {
  if (data.size() < 3U) return std::numeric_limits<std::size_t>::max();
  for (std::size_t index = from; index + 3U <= data.size(); ++index) {
    if (data[index] == 0U && data[index + 1U] == 0U &&
        data[index + 2U] == 1U) {
      return index;
    }
  }
  return std::numeric_limits<std::size_t>::max();
}

[[nodiscard]] std::uint16_t be16(const std::uint8_t* bytes) noexcept {
  return static_cast<std::uint16_t>(
      (static_cast<std::uint16_t>(bytes[0]) << 8U) | bytes[1]);
}

[[nodiscard]] std::int64_t parse_timestamp(const std::uint8_t* bytes) noexcept {
  return (static_cast<std::int64_t>((bytes[0] >> 1U) & 0x07U) << 30U) |
         (static_cast<std::int64_t>(bytes[1]) << 22U) |
         (static_cast<std::int64_t>((bytes[2] >> 1U) & 0x7FU) << 15U) |
         (static_cast<std::int64_t>(bytes[3]) << 7U) |
         static_cast<std::int64_t>((bytes[4] >> 1U) & 0x7FU);
}

[[nodiscard]] bool is_video_stream(const std::uint8_t stream_id) noexcept {
  return stream_id >= 0xE0U && stream_id <= 0xEFU;
}

[[nodiscard]] std::size_t non_pes_size(
    const std::vector<std::uint8_t>& data, const std::size_t start) noexcept {
  const std::uint8_t id = data[start + 3U];
  if (id == 0xBAU) {
    if (data.size() < start + 14U) return 0U;
    return 14U + (data[start + 13U] & 0x07U);
  }
  if (id == 0xB9U) return 4U;
  if (data.size() < start + 6U) return 0U;
  return 6U + be16(data.data() + start + 4U);
}

// A VCL NAL begins a new picture when first_mb_in_slice is zero.  This is a
// deliberately small Exp-Golomb reader: only the first ue(v) is needed, and
// emulation-prevention bytes are ignored while counting the prefix.
[[nodiscard]] bool vcl_starts_picture(const std::uint8_t* nal,
                                      const std::size_t size) noexcept {
  if (size < 2U) return false;
  std::vector<std::uint8_t> rbsp;
  rbsp.reserve(size - 1U);
  for (std::size_t index = 1U; index < size; ++index) {
    if (index >= 3U && nal[index - 2U] == 0U && nal[index - 1U] == 0U &&
        nal[index] == 3U) {
      continue;
    }
    rbsp.push_back(nal[index]);
  }
  std::uint32_t zeroes = 0U;
  for (const std::uint8_t byte : rbsp) {
    for (int bit = 7; bit >= 0; --bit) {
      const bool one = ((byte >> bit) & 1U) != 0U;
      if (one) return zeroes == 0U;
      ++zeroes;
      if (zeroes > 31U) return false;
    }
  }
  return false;
}

[[nodiscard]] std::uint8_t nal_type(const std::uint8_t* nal,
                                    const std::size_t size) noexcept {
  if (size == 0U) return 0U;
  const std::size_t start = nal[0] == 0U ? 3U : 0U;
  return start < size ? static_cast<std::uint8_t>(nal[start] & 0x1FU) : 0U;
}

[[nodiscard]] std::uint8_t clamp_byte(const int value) noexcept {
  return static_cast<std::uint8_t>(std::clamp(value, 0, 255));
}

DecodedFrame copy_yuv_frame(
    const psprecomp::native_video::DecodedFrame& source) {
  DecodedFrame output;
  output.width = static_cast<std::uint32_t>(source.width);
  output.height = static_cast<std::uint32_t>(source.height);
  output.pts_90khz = source.pts.value_or(-1);
  output.dts_90khz = -1;
  output.rgba.resize(static_cast<std::size_t>(source.width) *
                     static_cast<std::size_t>(source.height) * 4U);
  const int chroma_width = (source.width + 1) / 2;
  for (int y = 0; y < source.height; ++y) {
    for (int x = 0; x < source.width; ++x) {
      const int luma = source.y[static_cast<std::size_t>(y) * source.width + x];
      const int u = source.u[static_cast<std::size_t>(y / 2) * chroma_width + x / 2];
      const int v = source.v[static_cast<std::size_t>(y / 2) * chroma_width + x / 2];
      const std::size_t at =
          (static_cast<std::size_t>(y) * source.width + x) * 4U;
      // The qualified PSP movie path is the limited-range BT.601 AVC class:
      // Y is nominally [16,235], chroma is centered at 128.  Keep this
      // conversion local to the adapter; it is not a general CSC claim.
      const int c = luma - 16;
      const int d = u - 128;
      const int e = v - 128;
      output.rgba[at] = clamp_byte((298 * c + 409 * e + 128) >> 8);
      output.rgba[at + 1U] =
          clamp_byte((298 * c - 100 * d - 208 * e + 128) >> 8);
      output.rgba[at + 2U] = clamp_byte((298 * c + 516 * d + 128) >> 8);
      output.rgba[at + 3U] = 0xFFU;
    }
  }
  return output;
}

}  // namespace

ParseResult PesVideoParser::append(std::span<const std::uint8_t> bytes) {
  if (!bytes.empty()) input_.insert(input_.end(), bytes.begin(), bytes.end());
  bool queued = false;
  bool malformed = false;
  for (;;) {
    const std::size_t start = find_start_code(input_, 0U);
    if (start == std::numeric_limits<std::size_t>::max()) {
      if (input_.size() > 2U) input_.erase(input_.begin(), input_.end() - 2);
      break;
    }
    if (start != 0U) input_.erase(input_.begin(), input_.begin() + start);
    if (input_.size() < 4U) break;

    const std::uint8_t stream_id = input_[3U];
    std::size_t record_size = 0U;
    if (is_video_stream(stream_id)) {
      if (input_.size() < 6U) break;
      const std::size_t packet_length = be16(input_.data() + 4U);
      if (packet_length == 0U) {
        const std::size_t next = find_start_code(input_, 4U);
        if (next == std::numeric_limits<std::size_t>::max()) break;
        record_size = next;
      } else {
        record_size = 6U + packet_length;
        if (input_.size() < record_size) break;
      }
      if (record_size < 9U) {
        malformed = true;
        input_.erase(input_.begin(),
                     input_.begin() + std::min(record_size, input_.size()));
        continue;
      }
      const std::uint8_t header_length = input_[8U];
      const std::size_t payload = 9U + header_length;
      if (payload > record_size) {
        malformed = true;
        input_.erase(input_.begin());
        continue;
      }
      const std::uint8_t flags = input_[7U];
      AccessUnit unit;
      unit.stream_id = stream_id;
      if ((flags & 0xC0U) == 0x80U || (flags & 0xC0U) == 0xC0U) {
        if (header_length < 5U || 14U > record_size) {
          malformed = true;
          input_.erase(input_.begin());
          continue;
        }
        unit.pts_90khz = parse_timestamp(input_.data() + 9U);
        if ((flags & 0xC0U) == 0xC0U) {
          if (header_length < 10U || 19U > record_size) {
            malformed = true;
            input_.erase(input_.begin());
            continue;
          }
          unit.dts_90khz = parse_timestamp(input_.data() + 14U);
        }
      }
      if (payload < record_size) {
        unit.elementary_stream.assign(input_.begin() + payload,
                                      input_.begin() + record_size);
      }
      input_.erase(input_.begin(), input_.begin() + record_size);
      if (!unit.elementary_stream.empty()) {
        append_video_payload(unit);
        queued = queued || !units_.empty();
      }
      continue;
    }

    record_size = non_pes_size(input_, 0U);
    if (record_size == 0U || input_.size() < record_size) break;
    input_.erase(input_.begin(), input_.begin() + record_size);
  }
  if (malformed) return ParseResult::malformed;
  return queued ? ParseResult::appended_unit : ParseResult::no_complete_unit;
}

void PesVideoParser::append_video_payload(const AccessUnit& packet) {
  if (video_input_.empty()) {
    video_input_pts_ = packet.pts_90khz;
    video_input_dts_ = packet.dts_90khz;
    video_input_stream_ = packet.stream_id;
  }
  video_input_.insert(video_input_.end(), packet.elementary_stream.begin(),
                     packet.elementary_stream.end());
  for (;;) {
    const std::size_t start = find_start_code(video_input_, 0U);
    if (start == std::numeric_limits<std::size_t>::max()) {
      if (video_input_.size() > 2U) video_input_.erase(video_input_.begin(),
                                                        video_input_.end() - 2);
      return;
    }
    if (start != 0U) video_input_.erase(video_input_.begin(), video_input_.begin() + start);
    const std::size_t next = find_start_code(video_input_, 3U);
    if (next == std::numeric_limits<std::size_t>::max()) return;
    append_nal(video_input_.data(), next, video_input_pts_, video_input_dts_,
               video_input_stream_);
    video_input_.erase(video_input_.begin(), video_input_.begin() + next);
    if (video_input_.empty()) {
      video_input_pts_ = -1;
      video_input_dts_ = -1;
    } else if (packet.pts_90khz >= 0) {
      // A PES can complete one NAL and begin the next AU.  Its timestamp
      // belongs to that next AU, while an incomplete NAL keeps the previous
      // packet's timestamp until its start code is seen.
      video_input_pts_ = packet.pts_90khz;
      video_input_dts_ = packet.dts_90khz;
      video_input_stream_ = packet.stream_id;
    }
  }
}

void PesVideoParser::append_nal(const std::uint8_t* nal, const std::size_t size,
                                const std::int64_t pts, const std::int64_t dts,
                                const std::uint8_t stream_id) {
  if (size < 4U) return;
  const std::uint8_t type = nal_type(nal, size);
  const bool vcl = type == 1U || type == 5U;
  const bool starts_picture = vcl_starts_picture(nal + 3U, size - 3U);
  if ((type == 9U && pending_has_vcl_) ||
      (vcl && starts_picture && pending_has_vcl_)) {
    if (pending_.has_value() && !pending_->elementary_stream.empty()) {
      units_.push_back(std::move(*pending_));
    }
    pending_.reset();
    pending_has_vcl_ = false;
  }
  if (!pending_.has_value()) {
    pending_ = AccessUnit{};
    pending_->pts_90khz = pts;
    pending_->dts_90khz = dts;
    pending_->stream_id = stream_id;
    pending_->sequence = next_sequence_++;
  }
  pending_->elementary_stream.insert(pending_->elementary_stream.end(), nal,
                                     nal + size);
  pending_has_vcl_ = pending_has_vcl_ || vcl;
}

void PesVideoParser::flush_pending() {
  if (!video_input_.empty()) {
    for (;;) {
      const std::size_t start = find_start_code(video_input_, 0U);
      if (start == std::numeric_limits<std::size_t>::max()) break;
      if (start != 0U) {
        video_input_.erase(video_input_.begin(), video_input_.begin() + start);
      }
      const std::size_t next = find_start_code(video_input_, 3U);
      if (next == std::numeric_limits<std::size_t>::max()) {
        append_nal(video_input_.data(), video_input_.size(), video_input_pts_,
                   video_input_dts_, video_input_stream_);
        break;
      }
      append_nal(video_input_.data(), next, video_input_pts_, video_input_dts_,
                 video_input_stream_);
      video_input_.erase(video_input_.begin(), video_input_.begin() + next);
    }
    video_input_.clear();
    video_input_pts_ = -1;
    video_input_dts_ = -1;
  }
  if (pending_.has_value() && pending_has_vcl_ &&
      !pending_->elementary_stream.empty()) {
    units_.push_back(std::move(*pending_));
    pending_.reset();
    pending_has_vcl_ = false;
  }
}

AccessUnit PesVideoParser::pop() {
  if (units_.empty()) return {};
  AccessUnit result = std::move(units_.front());
  units_.pop_front();
  return result;
}

void PesVideoParser::clear() noexcept {
  input_.clear();
  video_input_.clear();
  units_.clear();
  pending_.reset();
  pending_has_vcl_ = false;
  video_input_pts_ = -1;
  video_input_dts_ = -1;
  next_sequence_ = 0U;
}

struct AvcDecoder::Impl final {
  std::unique_ptr<psprecomp::native_video::H264Decoder> decoder;
  std::deque<DecodedFrame> frames;

  Impl() : decoder(std::make_unique<psprecomp::native_video::H264Decoder>()) {}
};

AvcDecoder::AvcDecoder() : impl_(new Impl) {}
AvcDecoder::~AvcDecoder() { delete impl_; }

bool AvcDecoder::available() const noexcept {
  return impl_ != nullptr && impl_->decoder != nullptr &&
         !impl_->decoder->failed();
}

DecodeResult AvcDecoder::submit(const AccessUnit& unit) {
  if (!available() || unit.elementary_stream.empty()) {
    return DecodeResult::unavailable;
  }
  const auto pts = unit.pts_90khz < 0
                       ? std::optional<std::int64_t>{}
                       : std::optional<std::int64_t>{unit.pts_90khz};
  const auto event = impl_->decoder->push(unit.elementary_stream.data(),
                                           unit.elementary_stream.size(), pts);
  if (event.state == psprecomp::native_video::DecodeState::Error) {
    return DecodeResult::malformed;
  }
  for (const auto& frame : event.frames) impl_->frames.push_back(copy_yuv_frame(frame));
  return impl_->frames.empty() ? DecodeResult::need_more_input
                               : DecodeResult::frame_ready;
}

DecodeResult AvcDecoder::pop_frame(DecodedFrame& frame) {
  if (impl_ == nullptr || impl_->frames.empty()) return DecodeResult::need_more_input;
  frame = std::move(impl_->frames.front());
  impl_->frames.pop_front();
  return DecodeResult::frame_ready;
}

DecodeResult AvcDecoder::flush() {
  if (!available()) return DecodeResult::unavailable;
  const auto event = impl_->decoder->finish();
  if (event.state == psprecomp::native_video::DecodeState::Error) {
    return DecodeResult::malformed;
  }
  for (const auto& frame : event.frames) impl_->frames.push_back(copy_yuv_frame(frame));
  return impl_->frames.empty() ? DecodeResult::need_more_input
                               : DecodeResult::frame_ready;
}

void AvcDecoder::reset() {
  if (impl_ == nullptr) return;
  impl_->frames.clear();
  impl_->decoder = std::make_unique<psprecomp::native_video::H264Decoder>();
}

std::uint32_t pack_pixel(const PixelFormat format, const std::uint8_t r,
                         const std::uint8_t g, const std::uint8_t b) {
  switch (format) {
    case PixelFormat::rgb5650:
      return static_cast<std::uint32_t>(r >> 3U) |
             (static_cast<std::uint32_t>(g >> 2U) << 5U) |
             (static_cast<std::uint32_t>(b >> 3U) << 11U);
    case PixelFormat::rgb5551:
      return static_cast<std::uint32_t>(r >> 3U) |
             (static_cast<std::uint32_t>(g >> 3U) << 5U) |
             (static_cast<std::uint32_t>(b >> 3U) << 10U) | 0x8000U;
    case PixelFormat::rgba4444:
      return static_cast<std::uint32_t>(r >> 4U) |
             (static_cast<std::uint32_t>(g >> 4U) << 4U) |
             (static_cast<std::uint32_t>(b >> 4U) << 8U) | 0xF000U;
    case PixelFormat::default_8888:
    default:
      return static_cast<std::uint32_t>(r) |
             (static_cast<std::uint32_t>(g) << 8U) |
             (static_cast<std::uint32_t>(b) << 16U) | 0xFF000000U;
  }
}

}  // namespace psp_native_mpeg
