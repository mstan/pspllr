#include "h264_decoder.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <sstream>
#include <utility>

namespace psprecomp::native_video {
namespace {

[[nodiscard]] std::string av_error(const int value) {
  char buffer[AV_ERROR_MAX_STRING_SIZE]{};
  av_strerror(value, buffer, sizeof(buffer));
  return buffer;
}

[[nodiscard]] bool has_option(const std::string& configuration,
                              const std::string& option) {
  std::size_t offset = 0U;
  while (offset < configuration.size()) {
    while (offset < configuration.size() && configuration[offset] == ' ') ++offset;
    const auto end = configuration.find(' ', offset);
    const auto token = configuration.substr(
        offset, end == std::string::npos ? std::string::npos : end - offset);
    if (token == option) return true;
    if (end == std::string::npos) break;
    offset = end + 1U;
  }
  return false;
}

[[nodiscard]] std::optional<std::int64_t> frame_pts(const AVFrame* frame) {
  if (frame->best_effort_timestamp == AV_NOPTS_VALUE) return std::nullopt;
  return frame->best_effort_timestamp;
}

[[nodiscard]] std::optional<std::int64_t> parser_timestamp(
    const std::int64_t value) {
  if (value == AV_NOPTS_VALUE) return std::nullopt;
  return value;
}

[[nodiscard]] bool copy_plane(const AVFrame* frame, const int plane,
                              const int width, const int height,
                              std::vector<std::uint8_t>& destination,
                              std::string& error) {
  if (frame->data[plane] == nullptr || frame->linesize[plane] < width) {
    error = "decoder returned an invalid YUV420P plane";
    return false;
  }
  destination.resize(static_cast<std::size_t>(width) *
                     static_cast<std::size_t>(height));
  for (int row = 0; row < height; ++row) {
    std::memcpy(destination.data() + static_cast<std::size_t>(row) * width,
                frame->data[plane] + static_cast<std::ptrdiff_t>(row) *
                                         frame->linesize[plane],
                static_cast<std::size_t>(width));
  }
  return true;
}

}  // namespace

struct H264Decoder::Impl final {
  const AVCodec* codec{};
  AVCodecParserContext* parser{};
  AVCodecContext* context{};
  AVFrame* frame{};

  ~Impl() {
    av_parser_close(parser);
    avcodec_free_context(&context);
    av_frame_free(&frame);
  }
};

enum class ReceiveResult : std::uint8_t {
  NeedInput,
  End,
  Error,
};

H264Decoder::H264Decoder() : impl_(new Impl) {
  if (!license_is_lgpl_only(build_info())) {
    fail("FFmpeg build is not qualified for the LGPL-only decoder interface");
    return;
  }
  impl_->codec = avcodec_find_decoder(AV_CODEC_ID_H264);
  if (impl_->codec == nullptr) {
    fail("H.264 decoder is unavailable");
    return;
  }
  impl_->parser = av_parser_init(AV_CODEC_ID_H264);
  impl_->context = avcodec_alloc_context3(impl_->codec);
  impl_->frame = av_frame_alloc();
  if (impl_->parser == nullptr || impl_->context == nullptr ||
      impl_->frame == nullptr) {
    fail("H.264 decoder allocation failed");
    return;
  }
  impl_->context->thread_count = 1;
  impl_->context->thread_type = FF_THREAD_SLICE;
  impl_->context->time_base = AVRational{1, 90000};
  const int result = avcodec_open2(impl_->context, impl_->codec, nullptr);
  if (result < 0) fail("avcodec_open2 failed: " + av_error(result));
}

H264Decoder::~H264Decoder() { delete impl_; }

DecodeEvent H264Decoder::fail(std::string message) {
  failed_ = true;
  error_ = std::move(message);
  return DecodeEvent{DecodeState::Error, {}, error_};
}

DecodeEvent H264Decoder::event_from_frames(
    std::vector<DecodedFrame> frames) const {
  if (!frames.empty()) return DecodeEvent{DecodeState::FrameReady,
                                          std::move(frames), {}};
  if (finished_) return DecodeEvent{DecodeState::End, {}, {}};
  return DecodeEvent{DecodeState::NeedInput, {}, {}};
}

DecoderBuildInfo H264Decoder::build_info() {
  return {avcodec_version(), avutil_version(), avcodec_configuration(),
          avcodec_license(), avutil_configuration(), avutil_license()};
}

bool H264Decoder::license_is_lgpl_only(const DecoderBuildInfo& info) {
  // FFmpeg's exact runtime license string is stronger evidence than a broad
  // substring search: "LGPL" necessarily contains the letters "GPL".
  const bool exact_lgpl = info.avcodec_license == "LGPL version 2.1 or later" &&
                          info.avutil_license == "LGPL version 2.1 or later";
  const auto safe_configuration = [](const std::string& configuration) {
    return has_option(configuration, "--disable-gpl") &&
           has_option(configuration, "--disable-version3") &&
           has_option(configuration, "--disable-nonfree") &&
           !has_option(configuration, "--enable-gpl") &&
           !has_option(configuration, "--enable-gplv3") &&
           !has_option(configuration, "--enable-version3") &&
           !has_option(configuration, "--enable-nonfree");
  };
  return exact_lgpl && safe_configuration(info.avcodec_configuration) &&
         safe_configuration(info.avutil_configuration);
}

DecodeEvent H264Decoder::push(const std::uint8_t* data, const std::size_t size,
                              const std::optional<std::int64_t> pts) {
  if (failed_) return {DecodeState::Error, {}, error_};
  if (finished_) return fail("input submitted after decoder finish");
  if (size == 0U) return {DecodeState::NeedInput, {}, {}};
  if (data == nullptr) return fail("null input buffer");
  if (size > 32U * 1024U * 1024U ||
      size > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return fail("input chunk exceeds FFmpeg parser size");
  }

  std::vector<std::uint8_t> padded(size + AV_INPUT_BUFFER_PADDING_SIZE, 0U);
  std::memcpy(padded.data(), data, size);
  auto* input = padded.data();
  int remaining = static_cast<int>(size);
  std::vector<DecodedFrame> frames;
  const auto receive = [&]() -> bool {
    for (;;) {
      const int result = avcodec_receive_frame(impl_->context, impl_->frame);
      if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) return true;
      if (result < 0) {
        fail("avcodec_receive_frame failed: " + av_error(result));
        return false;
      }
      if (impl_->frame->format != AV_PIX_FMT_YUV420P ||
          impl_->frame->width <= 0 || impl_->frame->height <= 0) {
        fail("decoder produced a non-YUV420P frame");
        return false;
      }
      DecodedFrame output;
      output.width = impl_->frame->width;
      output.height = impl_->frame->height;
      output.pts = frame_pts(impl_->frame);
      const int chroma_width = (output.width + 1) / 2;
      const int chroma_height = (output.height + 1) / 2;
      std::string copy_error;
      if (!copy_plane(impl_->frame, 0, output.width, output.height, output.y,
                      copy_error) ||
          !copy_plane(impl_->frame, 1, chroma_width, chroma_height, output.u,
                      copy_error) ||
          !copy_plane(impl_->frame, 2, chroma_width, chroma_height, output.v,
                      copy_error)) {
        fail(std::move(copy_error));
        return false;
      }
      frames.push_back(std::move(output));
      av_frame_unref(impl_->frame);
    }
  };
  const auto send = [&](std::uint8_t* packet_data, const int packet_size,
                        const std::optional<std::int64_t> packet_pts,
                        const std::optional<std::int64_t> packet_dts) -> bool {
    AVPacket packet{};
    packet.data = packet_data;
    packet.size = packet_size;
    packet.pts = packet_pts.value_or(AV_NOPTS_VALUE);
    packet.dts = packet_dts.value_or(AV_NOPTS_VALUE);
    for (unsigned attempt = 0U; attempt < 16U; ++attempt) {
      const int result = avcodec_send_packet(impl_->context, &packet);
      if (result == 0) return receive();
      if (result != AVERROR(EAGAIN)) {
        fail("avcodec_send_packet failed: " + av_error(result));
        return false;
      }
      // EAGAIN requires draining before retrying the same packet. The packet
      // remains live in the padded input vector until this call returns.
      if (!receive()) return false;
    }
    fail("decoder remained full while retrying a packet");
    return false;
  };

  const auto parser_pts = pts.value_or(AV_NOPTS_VALUE);
  unsigned no_progress = 0U;
  while (remaining > 0) {
    std::uint8_t* parsed = nullptr;
    int parsed_size = 0;
    const int consumed = av_parser_parse2(
        impl_->parser, impl_->context, &parsed, &parsed_size, input, remaining,
        parser_pts, parser_pts, 0);
    if (consumed < 0 || consumed > remaining) {
      return fail("av_parser_parse2 failed: " + av_error(consumed));
    }
    const auto packet_pts = parser_timestamp(impl_->parser->pts);
    const auto packet_dts = parser_timestamp(impl_->parser->dts);
    if (parsed_size > 0 && !send(parsed, parsed_size, packet_pts, packet_dts)) {
      return {DecodeState::Error, {}, error_};
    }
    if (consumed == 0) {
      if (parsed_size == 0) {
        return fail("H.264 parser made no progress with input remaining");
      }
      if (++no_progress > 16U) return fail("H.264 parser made no progress");
    } else {
      no_progress = 0U;
      input += consumed;
      remaining -= consumed;
    }
  }
  return event_from_frames(std::move(frames));
}

DecodeEvent H264Decoder::finish() {
  if (failed_) return {DecodeState::Error, {}, error_};
  if (finished_) return event_from_frames({});
  std::vector<DecodedFrame> frames;
  const auto receive = [&]() -> ReceiveResult {
    for (;;) {
      const int result = avcodec_receive_frame(impl_->context, impl_->frame);
      if (result == AVERROR(EAGAIN)) return ReceiveResult::NeedInput;
      if (result == AVERROR_EOF) return ReceiveResult::End;
      if (result < 0) {
        fail("avcodec_receive_frame failed while finishing: " + av_error(result));
        return ReceiveResult::Error;
      }
      if (impl_->frame->format != AV_PIX_FMT_YUV420P ||
          impl_->frame->width <= 0 || impl_->frame->height <= 0) {
        fail("decoder produced a non-YUV420P frame while finishing");
        return ReceiveResult::Error;
      }
      DecodedFrame output;
      output.width = impl_->frame->width;
      output.height = impl_->frame->height;
      output.pts = frame_pts(impl_->frame);
      const int chroma_width = (output.width + 1) / 2;
      const int chroma_height = (output.height + 1) / 2;
      std::string copy_error;
      if (!copy_plane(impl_->frame, 0, output.width, output.height, output.y,
                      copy_error) ||
          !copy_plane(impl_->frame, 1, chroma_width, chroma_height, output.u,
                      copy_error) ||
          !copy_plane(impl_->frame, 2, chroma_width, chroma_height, output.v,
                      copy_error)) {
        fail(std::move(copy_error));
        return ReceiveResult::Error;
      }
      frames.push_back(std::move(output));
      av_frame_unref(impl_->frame);
    }
  };
  bool parser_drained = false;
  for (unsigned attempt = 0U; attempt < 16U; ++attempt) {
    std::uint8_t* parsed = nullptr;
    int parsed_size = 0;
    const int consumed = av_parser_parse2(
        impl_->parser, impl_->context, &parsed, &parsed_size, nullptr, 0,
        AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
    if (consumed < 0) {
      return fail("H.264 parser flush failed: " + av_error(consumed));
    }
    if (parsed_size == 0) {
      parser_drained = true;
      break;
    }
    AVPacket packet{};
    packet.data = parsed;
    packet.size = parsed_size;
    packet.pts = impl_->parser->pts;
    packet.dts = impl_->parser->dts;
    bool sent = false;
    for (unsigned send_attempt = 0U; send_attempt < 16U; ++send_attempt) {
      const int result = avcodec_send_packet(impl_->context, &packet);
      if (result == 0) {
        sent = true;
        break;
      }
      if (result != AVERROR(EAGAIN)) {
        return fail("H.264 parser flush packet failed: " + av_error(result));
      }
      const auto drained = receive();
      if (drained == ReceiveResult::Error) return {DecodeState::Error, {}, error_};
      if (drained == ReceiveResult::End) {
        return fail("decoder ended while flushing parser");
      }
    }
    if (!sent) return fail("decoder remained full while flushing parser");
    const auto drained = receive();
    if (drained == ReceiveResult::Error || drained == ReceiveResult::End) {
      return drained == ReceiveResult::Error
                 ? DecodeEvent{DecodeState::Error, {}, error_}
                 : fail("decoder ended while flushing parser");
    }
  }
  if (!parser_drained) return fail("H.264 parser flush did not complete");
  bool decoder_eof = false;
  for (unsigned flush_attempt = 0U; flush_attempt < 16U; ++flush_attempt) {
    const int result = avcodec_send_packet(impl_->context, nullptr);
    if (result == AVERROR_EOF) {
      decoder_eof = true;
      break;
    }
    if (result < 0 && result != AVERROR(EAGAIN)) {
      return fail("H.264 decoder EOF flush failed: " + av_error(result));
    }
    const auto drained = receive();
    if (drained == ReceiveResult::Error) return {DecodeState::Error, {}, error_};
    if (drained == ReceiveResult::End) {
      decoder_eof = true;
      break;
    }
    // EAGAIN from send or receive means the decoder must be drained and the
    // null packet retried; no EOF state is claimed until receive reports it.
  }
  if (!decoder_eof) return fail("H.264 decoder EOF flush did not reach EOF");
  finished_ = true;
  return event_from_frames(std::move(frames));
}

}  // namespace psprecomp::native_video
