#include "controller.hpp"

#include <limits>
#include <stdexcept>

namespace psprecomp::display {
namespace {

constexpr std::size_t kAbgr8888BytesPerPixel = 4U;
constexpr std::size_t kRgb16BytesPerPixel = 2U;
constexpr std::uint32_t kVramMirrorStrideBytes = kPspDisplayVramSizeBytes;

bool checked_multiply(const std::size_t left, const std::size_t right,
                      std::size_t& result) noexcept {
  if (right != 0U && left > std::numeric_limits<std::size_t>::max() / right) {
    return false;
  }
  result = left * right;
  return true;
}

bool checked_add(const std::size_t left, const std::size_t right,
                 std::size_t& result) noexcept {
  if (left > std::numeric_limits<std::size_t>::max() - right) {
    return false;
  }
  result = left + right;
  return true;
}

DisplayControllerStatus descriptor_only_status(
    const FramebufferDescriptor& descriptor) noexcept {
  if (descriptor.visible_width != kPspVisibleWidth ||
      descriptor.visible_height != kPspVisibleHeight) {
    return DisplayControllerStatus::InvalidVisibleArea;
  }
  if (descriptor.stride_pixels < descriptor.visible_width) {
    return DisplayControllerStatus::InvalidStride;
  }
  switch (descriptor.pixel_format) {
    case PixelFormat::Rgb565:
    case PixelFormat::Rgb5551:
    case PixelFormat::Abgr8888:
      return DisplayControllerStatus::Ok;
    default:
      return DisplayControllerStatus::UnsupportedPixelFormat;
  }
}

std::optional<std::size_t> bytes_per_pixel(
    const PixelFormat pixel_format) noexcept {
  switch (pixel_format) {
    case PixelFormat::Rgb565:
    case PixelFormat::Rgb5551:
      return kRgb16BytesPerPixel;
    case PixelFormat::Abgr8888:
      return kAbgr8888BytesPerPixel;
    default:
      return std::nullopt;
  }
}

DisplayControllerStatus framebuffer_address_offset(
    const std::uint32_t address, std::size_t& offset) noexcept {
  const auto physical = address & kPspDisplayPhysicalAddressMask;
  if (physical >= kPspDisplayVramPhysicalBase &&
      physical < kPspDisplayVramPhysicalBase + kPspDisplayVramSizeBytes) {
    offset = physical - kPspDisplayVramPhysicalBase;
    return DisplayControllerStatus::Ok;
  }
  if (physical >= kPspDisplayVramLinearMirrorPhysicalBase &&
      physical <
          kPspDisplayVramLinearMirrorPhysicalBase + kPspDisplayVramSizeBytes) {
    offset = physical - kPspDisplayVramLinearMirrorPhysicalBase;
    return DisplayControllerStatus::Ok;
  }
  if (physical >= kPspDisplayVramPhysicalBase &&
      physical < kPspDisplayVramLinearMirrorPhysicalBase +
                     kPspDisplayVramSizeBytes + kVramMirrorStrideBytes) {
    return DisplayControllerStatus::UnsupportedFramebufferAddress;
  }
  return DisplayControllerStatus::UnsupportedFramebufferAddress;
}

std::optional<GuestFramebufferState> guest_state_from_descriptor(
    const FramebufferDescriptor& descriptor) noexcept {
  if (descriptor.offset_bytes >
      std::numeric_limits<std::uint32_t>::max() - kPspDisplayVramPhysicalBase) {
    return std::nullopt;
  }
  GuestFramebufferState state;
  state.framebuffer_address =
      kPspDisplayVramPhysicalBase +
      static_cast<std::uint32_t>(descriptor.offset_bytes);
  state.stride_pixels = descriptor.stride_pixels;
  state.pixel_format = descriptor.pixel_format;
  return state;
}

GuestFramebufferState guest_state_from_configuration(
    const GuestFramebufferConfiguration& configuration) noexcept {
  GuestFramebufferState state;
  state.display_off = configuration.framebuffer_address == 0U;
  state.framebuffer_address = configuration.framebuffer_address;
  state.stride_pixels = configuration.stride_pixels;
  state.pixel_format = configuration.pixel_format;
  return state;
}

}  // namespace

DisplayControllerStatus DisplayController::set_display_mode(
    const std::uint32_t mode, const std::uint32_t width,
    const std::uint32_t height) noexcept {
  if (mode != 0U) {
    return DisplayControllerStatus::UnsupportedDisplayMode;
  }
  if (width != kPspVisibleWidth || height != kPspVisibleHeight) {
    return DisplayControllerStatus::InvalidVisibleArea;
  }
  mode_ = DisplayModeState{mode, width, height};
  return DisplayControllerStatus::Ok;
}

DisplayControllerStatus guest_framebuffer_descriptor(
    const GuestFramebufferConfiguration& configuration,
    FramebufferDescriptor& descriptor) noexcept {
  FramebufferDescriptor candidate;
  candidate.visible_width = configuration.visible_width;
  candidate.visible_height = configuration.visible_height;
  candidate.stride_pixels = configuration.stride_pixels;
  candidate.pixel_format = configuration.pixel_format;

  std::size_t offset = 0U;
  const auto address_status =
      framebuffer_address_offset(configuration.framebuffer_address, offset);
  if (address_status != DisplayControllerStatus::Ok) {
    return address_status;
  }
  candidate.offset_bytes = offset;

  const auto descriptor_status = descriptor_only_status(candidate);
  if (descriptor_status != DisplayControllerStatus::Ok) {
    return descriptor_status;
  }

  descriptor = candidate;
  return DisplayControllerStatus::Ok;
}

DisplayControllerStatus validate_framebuffer_descriptor(
    const ByteView framebuffer,
    const FramebufferDescriptor& descriptor) noexcept {
  const auto descriptor_status = descriptor_only_status(descriptor);
  if (descriptor_status != DisplayControllerStatus::Ok) {
    return descriptor_status;
  }
  const auto pixel_bytes = bytes_per_pixel(descriptor.pixel_format);
  if (!pixel_bytes.has_value()) {
    return DisplayControllerStatus::UnsupportedPixelFormat;
  }
  if (framebuffer.data == nullptr && framebuffer.size != 0U) {
    return DisplayControllerStatus::NullFramebuffer;
  }

  std::size_t last_row{};
  if (!checked_multiply(
          static_cast<std::size_t>(descriptor.visible_height - 1U),
          static_cast<std::size_t>(descriptor.stride_pixels), last_row)) {
    return DisplayControllerStatus::FramebufferExtentOverflow;
  }
  std::size_t accessed_pixels{};
  if (!checked_add(last_row, static_cast<std::size_t>(descriptor.visible_width),
                   accessed_pixels)) {
    return DisplayControllerStatus::FramebufferExtentOverflow;
  }
  std::size_t accessed_bytes{};
  if (!checked_multiply(accessed_pixels, *pixel_bytes,
                        accessed_bytes)) {
    return DisplayControllerStatus::FramebufferExtentOverflow;
  }
  std::size_t required_size{};
  if (!checked_add(descriptor.offset_bytes, accessed_bytes, required_size)) {
    return DisplayControllerStatus::FramebufferExtentOverflow;
  }
  if (required_size > framebuffer.size) {
    return DisplayControllerStatus::FramebufferOutOfRange;
  }
  return DisplayControllerStatus::Ok;
}

DisplayControllerStatus DisplayController::configure_framebuffer(
    const FramebufferDescriptor& descriptor) noexcept {
  const auto status = descriptor_only_status(descriptor);
  if (status != DisplayControllerStatus::Ok) {
    return status;
  }
  configured_ = descriptor;
  configured_guest_ = guest_state_from_descriptor(descriptor);
  configured_display_off_ = false;
  pending_.reset();
  pending_guest_.reset();
  pending_display_off_ = false;
  return DisplayControllerStatus::Ok;
}

DisplayControllerStatus DisplayController::configure_guest_framebuffer(
    const GuestFramebufferConfiguration& configuration) noexcept {
  if (configuration.framebuffer_address == 0U) {
    configured_.reset();
    configured_guest_ = guest_state_from_configuration(configuration);
    configured_display_off_ = true;
    pending_.reset();
    pending_guest_.reset();
    pending_display_off_ = false;
    return DisplayControllerStatus::Ok;
  }
  FramebufferDescriptor descriptor;
  const auto status = guest_framebuffer_descriptor(configuration, descriptor);
  if (status != DisplayControllerStatus::Ok) {
    return status;
  }
  configured_ = descriptor;
  configured_guest_ = guest_state_from_configuration(configuration);
  configured_display_off_ = false;
  pending_.reset();
  pending_guest_.reset();
  pending_display_off_ = false;
  return DisplayControllerStatus::Ok;
}

DisplayControllerStatus DisplayController::set_guest_framebuffer(
    const GuestFramebufferConfiguration& configuration,
    const DisplaySetBufferSync sync, const ByteView framebuffer) noexcept {
  if (configuration.framebuffer_address == 0U) {
    switch (sync) {
      case DisplaySetBufferSync::Immediate:
        configured_.reset();
        latched_.reset();
        pending_.reset();
        configured_guest_ = guest_state_from_configuration(configuration);
        latched_guest_ = configured_guest_;
        pending_guest_.reset();
        configured_display_off_ = true;
        latched_display_off_ = true;
        pending_display_off_ = false;
        return DisplayControllerStatus::Ok;
      case DisplaySetBufferSync::NextFrame:
        configured_.reset();
        pending_.reset();
        configured_guest_ = guest_state_from_configuration(configuration);
        pending_guest_ = configured_guest_;
        configured_display_off_ = true;
        pending_display_off_ = true;
        return DisplayControllerStatus::Ok;
      default:
        return DisplayControllerStatus::UnsupportedSetBufferSync;
    }
  }

  FramebufferDescriptor descriptor;
  const auto descriptor_status =
      guest_framebuffer_descriptor(configuration, descriptor);
  if (descriptor_status != DisplayControllerStatus::Ok) {
    return descriptor_status;
  }
  const auto range_status = validate_framebuffer_descriptor(framebuffer, descriptor);
  if (range_status != DisplayControllerStatus::Ok) {
    return range_status;
  }

  switch (sync) {
    case DisplaySetBufferSync::Immediate:
      configured_ = descriptor;
      latched_ = descriptor;
      pending_.reset();
      configured_guest_ = guest_state_from_configuration(configuration);
      latched_guest_ = configured_guest_;
      pending_guest_.reset();
      configured_display_off_ = false;
      latched_display_off_ = false;
      pending_display_off_ = false;
      return DisplayControllerStatus::Ok;
    case DisplaySetBufferSync::NextFrame:
      configured_ = descriptor;
      pending_ = descriptor;
      configured_guest_ = guest_state_from_configuration(configuration);
      pending_guest_ = configured_guest_;
      configured_display_off_ = false;
      pending_display_off_ = false;
      return DisplayControllerStatus::Ok;
    default:
      return DisplayControllerStatus::UnsupportedSetBufferSync;
  }
}

DisplayControllerStatus DisplayController::latch_configured_framebuffer(
    const ByteView framebuffer) noexcept {
  if (!configured_.has_value() && !configured_display_off_) {
    return DisplayControllerStatus::NoConfiguredFramebuffer;
  }
  if (configured_display_off_) {
    latched_.reset();
    pending_.reset();
    latched_guest_ = configured_guest_;
    pending_guest_.reset();
    latched_display_off_ = true;
    pending_display_off_ = false;
    return DisplayControllerStatus::Ok;
  }
  const auto status =
      validate_framebuffer_descriptor(framebuffer, configured_.value());
  if (status != DisplayControllerStatus::Ok) {
    return status;
  }
  latched_ = configured_;
  latched_guest_ = configured_guest_;
  latched_display_off_ = false;
  pending_.reset();
  pending_guest_.reset();
  pending_display_off_ = false;
  return DisplayControllerStatus::Ok;
}

DisplayControllerStatus DisplayController::latch_pending_framebuffer(
    const ByteView framebuffer) noexcept {
  if (!pending_.has_value() && !pending_display_off_) {
    return DisplayControllerStatus::NoPendingFramebuffer;
  }
  if (pending_display_off_) {
    latched_.reset();
    pending_.reset();
    latched_guest_ = pending_guest_;
    pending_guest_.reset();
    latched_display_off_ = true;
    pending_display_off_ = false;
    return DisplayControllerStatus::Ok;
  }
  const auto status =
      validate_framebuffer_descriptor(framebuffer, pending_.value());
  if (status != DisplayControllerStatus::Ok) {
    return status;
  }
  latched_ = pending_;
  latched_guest_ = pending_guest_;
  latched_display_off_ = false;
  pending_.reset();
  pending_guest_.reset();
  pending_display_off_ = false;
  return DisplayControllerStatus::Ok;
}

GuestFramebufferStateResult DisplayController::guest_framebuffer_state(
    const DisplaySetBufferSync sync) const noexcept {
  GuestFramebufferStateResult result;
  switch (sync) {
    case DisplaySetBufferSync::Immediate:
      if (!latched_guest_.has_value()) {
        result.status = DisplayControllerStatus::NoLatchedFramebuffer;
        return result;
      }
      result.status = DisplayControllerStatus::Ok;
      result.state = latched_guest_;
      return result;
    case DisplaySetBufferSync::NextFrame:
      if (pending_guest_.has_value()) {
        result.status = DisplayControllerStatus::Ok;
        result.state = pending_guest_;
        return result;
      }
      if (!latched_guest_.has_value()) {
        result.status = DisplayControllerStatus::NoLatchedFramebuffer;
        return result;
      }
      result.status = DisplayControllerStatus::Ok;
      result.state = latched_guest_;
      return result;
    default:
      result.status = DisplayControllerStatus::UnsupportedSetBufferSync;
      return result;
  }
}

DisplayScanoutResult DisplayController::scanout_latched_ppm(
    const ByteView framebuffer) const {
  DisplayScanoutResult result;
  if (!latched_.has_value()) {
    if (latched_display_off_) {
      result.status = DisplayControllerStatus::DisplayOff;
      return result;
    }
    result.status = DisplayControllerStatus::NoLatchedFramebuffer;
    return result;
  }
  const auto status = validate_framebuffer_descriptor(framebuffer, latched_.value());
  if (status != DisplayControllerStatus::Ok) {
    result.status = status;
    return result;
  }
  try {
    result.ppm = encode_binary_ppm(framebuffer, latched_.value());
    result.status = DisplayControllerStatus::Ok;
  } catch (const std::overflow_error&) {
    result.status = DisplayControllerStatus::FramebufferExtentOverflow;
    result.ppm.clear();
  } catch (const std::out_of_range&) {
    result.status = DisplayControllerStatus::FramebufferOutOfRange;
    result.ppm.clear();
  } catch (const std::invalid_argument&) {
    result.status = DisplayControllerStatus::InvalidVisibleArea;
    result.ppm.clear();
  }
  return result;
}

DisplayRgbFrameResult DisplayController::scanout_latched_rgb(
    const ByteView framebuffer) const {
  DisplayRgbFrameResult result;
  if (!latched_.has_value()) {
    if (latched_display_off_) {
      result.status = DisplayControllerStatus::DisplayOff;
      return result;
    }
    result.status = DisplayControllerStatus::NoLatchedFramebuffer;
    return result;
  }
  const auto status = validate_framebuffer_descriptor(framebuffer, latched_.value());
  if (status != DisplayControllerStatus::Ok) {
    result.status = status;
    return result;
  }
  try {
    result.frame = scanout_rgb(framebuffer, latched_.value());
    result.status = DisplayControllerStatus::Ok;
  } catch (const std::overflow_error&) {
    result.status = DisplayControllerStatus::FramebufferExtentOverflow;
    result.frame = {};
  } catch (const std::out_of_range&) {
    result.status = DisplayControllerStatus::FramebufferOutOfRange;
    result.frame = {};
  } catch (const std::invalid_argument&) {
    result.status = DisplayControllerStatus::InvalidVisibleArea;
    result.frame = {};
  }
  return result;
}

}  // namespace psprecomp::display
