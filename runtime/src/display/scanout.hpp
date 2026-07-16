#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace psprecomp::display {

constexpr std::uint32_t kPspVisibleWidth = 480U;
constexpr std::uint32_t kPspVisibleHeight = 272U;

enum class PixelFormat : std::uint8_t {
  Abgr8888 = 3U,
};

struct FramebufferDescriptor final {
  std::size_t offset_bytes{};
  std::uint32_t visible_width{kPspVisibleWidth};
  std::uint32_t visible_height{kPspVisibleHeight};
  std::uint32_t stride_pixels{kPspVisibleWidth};
  PixelFormat pixel_format{PixelFormat::Abgr8888};
};

struct ByteView final {
  const std::uint8_t* data{};
  std::size_t size{};
};

// Encodes the visible PSP framebuffer as a binary PPM (P6) byte stream. For
// ABGR8888, PSP little-endian memory contains R, G, B, A bytes in that order.
// Alpha and stride padding are intentionally omitted from the PPM output.
std::vector<std::uint8_t> encode_binary_ppm(
    ByteView framebuffer, const FramebufferDescriptor& descriptor);

}  // namespace psprecomp::display
