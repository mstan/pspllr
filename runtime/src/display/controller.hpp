#pragma once

#include "scanout.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace psprecomp::display {

enum class DisplayControllerStatus : std::uint8_t {
  Ok,
  NoConfiguredFramebuffer,
  NoLatchedFramebuffer,
  DisplayOff,
  InvalidVisibleArea,
  InvalidStride,
  UnsupportedPixelFormat,
  UnsupportedFramebufferAddress,
  UnsupportedSetBufferSync,
  UnsupportedDisplayMode,
  NoPendingFramebuffer,
  FramebufferOutOfRange,
  FramebufferExtentOverflow,
  NullFramebuffer,
};

constexpr std::uint32_t kPspDisplayPhysicalAddressMask = 0x1fffffffU;
constexpr std::uint32_t kPspDisplayVramPhysicalBase = 0x04000000U;
constexpr std::uint32_t kPspDisplayVramSizeBytes = 2U * 1024U * 1024U;
constexpr std::uint32_t kPspDisplayVramLinearMirrorPhysicalBase = 0x04400000U;

struct GuestFramebufferConfiguration final {
  std::uint32_t framebuffer_address{kPspDisplayVramPhysicalBase};
  std::uint32_t visible_width{kPspVisibleWidth};
  std::uint32_t visible_height{kPspVisibleHeight};
  std::uint32_t stride_pixels{kPspVisibleWidth};
  PixelFormat pixel_format{PixelFormat::Abgr8888};
};

struct DisplayModeState final {
  std::uint32_t mode{};
  std::uint32_t width{kPspVisibleWidth};
  std::uint32_t height{kPspVisibleHeight};
};

struct GuestFramebufferState final {
  bool display_off{};
  std::uint32_t framebuffer_address{kPspDisplayVramPhysicalBase};
  std::uint32_t stride_pixels{kPspVisibleWidth};
  PixelFormat pixel_format{PixelFormat::Abgr8888};
};

enum class DisplaySetBufferSync : std::uint8_t {
  Immediate = 0U,
  NextFrame = 1U,
};

struct DisplayScanoutResult final {
  DisplayControllerStatus status{DisplayControllerStatus::NoLatchedFramebuffer};
  std::vector<std::uint8_t> ppm;
};

struct DisplayRgbFrameResult final {
  DisplayControllerStatus status{DisplayControllerStatus::NoLatchedFramebuffer};
  RgbFrame frame;
};

struct GuestFramebufferStateResult final {
  DisplayControllerStatus status{DisplayControllerStatus::NoLatchedFramebuffer};
  std::optional<GuestFramebufferState> state;
};

class DisplayController final {
 public:
  [[nodiscard]] DisplayControllerStatus set_display_mode(
      std::uint32_t mode, std::uint32_t width,
      std::uint32_t height) noexcept;
  [[nodiscard]] DisplayControllerStatus configure_framebuffer(
      const FramebufferDescriptor& descriptor) noexcept;
  [[nodiscard]] DisplayControllerStatus configure_guest_framebuffer(
      const GuestFramebufferConfiguration& configuration) noexcept;
  [[nodiscard]] DisplayControllerStatus set_guest_framebuffer(
      const GuestFramebufferConfiguration& configuration,
      DisplaySetBufferSync sync, ByteView framebuffer) noexcept;
  [[nodiscard]] DisplayControllerStatus latch_configured_framebuffer(
      ByteView framebuffer) noexcept;
  [[nodiscard]] DisplayControllerStatus latch_pending_framebuffer(
      ByteView framebuffer) noexcept;
  [[nodiscard]] DisplayScanoutResult scanout_latched_ppm(
      ByteView framebuffer) const;
  [[nodiscard]] DisplayRgbFrameResult scanout_latched_rgb(
      ByteView framebuffer) const;
  [[nodiscard]] GuestFramebufferStateResult guest_framebuffer_state(
      DisplaySetBufferSync sync) const noexcept;

  [[nodiscard]] DisplayModeState display_mode_state() const noexcept {
    return mode_;
  }

  [[nodiscard]] const std::optional<FramebufferDescriptor>&
  configured_framebuffer() const noexcept {
    return configured_;
  }

  [[nodiscard]] const std::optional<FramebufferDescriptor>&
  latched_framebuffer() const noexcept {
    return latched_;
  }

  [[nodiscard]] const std::optional<FramebufferDescriptor>&
  pending_framebuffer() const noexcept {
    return pending_;
  }

  [[nodiscard]] bool configured_display_off() const noexcept {
    return configured_display_off_;
  }

  [[nodiscard]] bool latched_display_off() const noexcept {
    return latched_display_off_;
  }

  [[nodiscard]] bool pending_display_off() const noexcept {
    return pending_display_off_;
  }

 private:
  DisplayModeState mode_;
  std::optional<FramebufferDescriptor> configured_;
  std::optional<FramebufferDescriptor> latched_;
  std::optional<FramebufferDescriptor> pending_;
  std::optional<GuestFramebufferState> configured_guest_;
  std::optional<GuestFramebufferState> latched_guest_;
  std::optional<GuestFramebufferState> pending_guest_;
  bool configured_display_off_{};
  bool latched_display_off_{};
  bool pending_display_off_{};
};

[[nodiscard]] DisplayControllerStatus validate_framebuffer_descriptor(
    ByteView framebuffer, const FramebufferDescriptor& descriptor) noexcept;
[[nodiscard]] DisplayControllerStatus guest_framebuffer_descriptor(
    const GuestFramebufferConfiguration& configuration,
    FramebufferDescriptor& descriptor) noexcept;

}  // namespace psprecomp::display
