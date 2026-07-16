#include "scanout.hpp"

#include <iterator>
#include <limits>
#include <stdexcept>

namespace psprecomp::display {
namespace {

constexpr std::size_t kAbgr8888BytesPerPixel = 4U;
constexpr std::uint8_t kPpmHeader[] = {
    'P', '6', '\n', '4', '8', '0', ' ', '2', '7', '2', '\n', '2', '5', '5', '\n'};

std::size_t checked_multiply(const std::size_t left,
                             const std::size_t right) {
  if (right != 0U && left > std::numeric_limits<std::size_t>::max() / right) {
    throw std::overflow_error("framebuffer extent overflows size_t");
  }
  return left * right;
}

std::size_t checked_add(const std::size_t left, const std::size_t right) {
  if (left > std::numeric_limits<std::size_t>::max() - right) {
    throw std::overflow_error("framebuffer extent overflows size_t");
  }
  return left + right;
}

}  // namespace

std::vector<std::uint8_t> encode_binary_ppm(
    const ByteView framebuffer, const FramebufferDescriptor& descriptor) {
  if (framebuffer.data == nullptr && framebuffer.size != 0U) {
    throw std::invalid_argument("non-empty framebuffer has a null data pointer");
  }
  if (descriptor.visible_width != kPspVisibleWidth ||
      descriptor.visible_height != kPspVisibleHeight) {
    throw std::invalid_argument("scanout requires the PSP 480x272 visible area");
  }
  if (descriptor.stride_pixels < descriptor.visible_width) {
    throw std::invalid_argument("framebuffer stride is smaller than visible width");
  }
  if (descriptor.pixel_format != PixelFormat::Abgr8888) {
    throw std::invalid_argument("unsupported PSP framebuffer pixel format");
  }

  const auto last_row = checked_multiply(
      static_cast<std::size_t>(descriptor.visible_height - 1U),
      static_cast<std::size_t>(descriptor.stride_pixels));
  const auto accessed_pixels = checked_add(
      last_row, static_cast<std::size_t>(descriptor.visible_width));
  const auto accessed_bytes =
      checked_multiply(accessed_pixels, kAbgr8888BytesPerPixel);
  const auto required_size =
      checked_add(descriptor.offset_bytes, accessed_bytes);
  if (required_size > framebuffer.size) {
    throw std::out_of_range("framebuffer does not contain the visible scanout");
  }

  constexpr std::size_t output_pixel_bytes =
      static_cast<std::size_t>(kPspVisibleWidth) *
      static_cast<std::size_t>(kPspVisibleHeight) * 3U;
  std::vector<std::uint8_t> output;
  output.reserve(sizeof(kPpmHeader) + output_pixel_bytes);
  output.insert(output.end(), std::begin(kPpmHeader), std::end(kPpmHeader));

  for (std::uint32_t y = 0U; y < descriptor.visible_height; ++y) {
    const auto row_pixel = static_cast<std::size_t>(y) *
                           static_cast<std::size_t>(descriptor.stride_pixels);
    const auto row_byte = descriptor.offset_bytes +
                          row_pixel * kAbgr8888BytesPerPixel;
    for (std::uint32_t x = 0U; x < descriptor.visible_width; ++x) {
      const auto pixel_byte = row_byte +
                              static_cast<std::size_t>(x) *
                                  kAbgr8888BytesPerPixel;
      output.push_back(framebuffer.data[pixel_byte]);
      output.push_back(framebuffer.data[pixel_byte + 1U]);
      output.push_back(framebuffer.data[pixel_byte + 2U]);
    }
  }
  return output;
}

}  // namespace psprecomp::display
