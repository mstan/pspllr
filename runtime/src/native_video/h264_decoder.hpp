#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace psprecomp::native_video {

enum class DecodeState : std::uint8_t {
  NeedInput,
  FrameReady,
  End,
  Error,
};

struct DecodedFrame final {
  int width{};
  int height{};
  std::optional<std::int64_t> pts;
  std::vector<std::uint8_t> y;
  std::vector<std::uint8_t> u;
  std::vector<std::uint8_t> v;
};

struct DecodeEvent final {
  DecodeState state{DecodeState::NeedInput};
  std::vector<DecodedFrame> frames;
  std::string error;
};

struct DecoderBuildInfo final {
  unsigned avcodec_version{};
  unsigned avutil_version{};
  std::string avcodec_configuration;
  std::string avcodec_license;
  std::string avutil_configuration;
  std::string avutil_license;
};

class H264Decoder final {
 public:
  H264Decoder();
  ~H264Decoder();

  H264Decoder(const H264Decoder&) = delete;
  H264Decoder& operator=(const H264Decoder&) = delete;

  // Submit one bounded elementary-stream chunk. The bytes are copied only as
  // needed for FFmpeg's AV_INPUT_PADDING_SIZE parser requirement; returned
  // frames own all YUV data. A missing PTS remains unavailable downstream.
  [[nodiscard]] DecodeEvent push(const std::uint8_t* data, std::size_t size,
                                 std::optional<std::int64_t> pts = std::nullopt);

  // Flush the parser, then the decoder. Repeated calls return any remaining
  // frames and finally End; no End is reported before both drains complete.
  [[nodiscard]] DecodeEvent finish();

  [[nodiscard]] bool failed() const noexcept { return failed_; }
  [[nodiscard]] const std::string& error() const noexcept { return error_; }

  [[nodiscard]] static DecoderBuildInfo build_info();
  [[nodiscard]] static bool license_is_lgpl_only(
      const DecoderBuildInfo& info);

 private:
  struct Impl;
  Impl* impl_{};
  bool failed_{};
  bool finished_{};
  std::string error_;

  DecodeEvent fail(std::string message);
  [[nodiscard]] DecodeEvent event_from_frames(
      std::vector<DecodedFrame> frames) const;
};

}  // namespace psprecomp::native_video
