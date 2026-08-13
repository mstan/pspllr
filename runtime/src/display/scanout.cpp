#include "scanout.hpp"

#include <iterator>
#include <limits>
#include <stdexcept>

namespace psprecomp::display {
namespace {

constexpr std::size_t kAbgr8888BytesPerPixel = 4U;
constexpr std::size_t kRgb16BytesPerPixel = 2U;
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

std::size_t bytes_per_pixel(const PixelFormat pixel_format) {
  switch (pixel_format) {
    case PixelFormat::Rgb565:
    case PixelFormat::Rgb5551:
      return kRgb16BytesPerPixel;
    case PixelFormat::Abgr8888:
      return kAbgr8888BytesPerPixel;
    default:
      throw std::invalid_argument("unsupported PSP framebuffer pixel format");
  }
}

std::uint8_t expand_5_to_8(const std::uint16_t value) noexcept {
  return static_cast<std::uint8_t>((value << 3U) | (value >> 2U));
}

std::uint8_t expand_6_to_8(const std::uint16_t value) noexcept {
  return static_cast<std::uint8_t>((value << 2U) | (value >> 4U));
}

}  // namespace

RgbFrame scanout_rgb(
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
  const auto pixel_bytes = bytes_per_pixel(descriptor.pixel_format);

  const auto last_row = checked_multiply(
      static_cast<std::size_t>(descriptor.visible_height - 1U),
      static_cast<std::size_t>(descriptor.stride_pixels));
  const auto accessed_pixels = checked_add(
      last_row, static_cast<std::size_t>(descriptor.visible_width));
  const auto accessed_bytes =
      checked_multiply(accessed_pixels, pixel_bytes);
  const auto required_size =
      checked_add(descriptor.offset_bytes, accessed_bytes);
  if (required_size > framebuffer.size) {
    throw std::out_of_range("framebuffer does not contain the visible scanout");
  }

  constexpr std::size_t output_pixel_bytes =
      static_cast<std::size_t>(kPspVisibleWidth) *
      static_cast<std::size_t>(kPspVisibleHeight) * 3U;
  RgbFrame frame;
  frame.width = descriptor.visible_width;
  frame.height = descriptor.visible_height;
  frame.bytes.reserve(output_pixel_bytes);

  for (std::uint32_t y = 0U; y < descriptor.visible_height; ++y) {
    const auto row_pixel = static_cast<std::size_t>(y) *
                           static_cast<std::size_t>(descriptor.stride_pixels);
    const auto row_byte = descriptor.offset_bytes +
                          row_pixel * pixel_bytes;
    for (std::uint32_t x = 0U; x < descriptor.visible_width; ++x) {
      const auto pixel_byte = row_byte + static_cast<std::size_t>(x) * pixel_bytes;
      switch (descriptor.pixel_format) {
        case PixelFormat::Rgb565: {
          const auto value =
              static_cast<std::uint16_t>(framebuffer.data[pixel_byte]) |
              static_cast<std::uint16_t>(framebuffer.data[pixel_byte + 1U] << 8U);
          frame.bytes.push_back(expand_5_to_8((value >> 11U) & 0x1fU));
          frame.bytes.push_back(expand_6_to_8((value >> 5U) & 0x3fU));
          frame.bytes.push_back(expand_5_to_8(value & 0x1fU));
          break;
        }
        case PixelFormat::Rgb5551: {
          const auto value =
              static_cast<std::uint16_t>(framebuffer.data[pixel_byte]) |
              static_cast<std::uint16_t>(framebuffer.data[pixel_byte + 1U] << 8U);
          frame.bytes.push_back(expand_5_to_8((value >> 10U) & 0x1fU));
          frame.bytes.push_back(expand_5_to_8((value >> 5U) & 0x1fU));
          frame.bytes.push_back(expand_5_to_8(value & 0x1fU));
          break;
        }
        case PixelFormat::Abgr8888:
          frame.bytes.push_back(framebuffer.data[pixel_byte]);
          frame.bytes.push_back(framebuffer.data[pixel_byte + 1U]);
          frame.bytes.push_back(framebuffer.data[pixel_byte + 2U]);
          break;
        default:
          throw std::invalid_argument("unsupported PSP framebuffer pixel format");
      }
    }
  }
  return frame;
}

std::vector<std::uint8_t> encode_binary_ppm(
    const ByteView framebuffer, const FramebufferDescriptor& descriptor) {
  const auto frame = scanout_rgb(framebuffer, descriptor);
  std::vector<std::uint8_t> output;
  output.reserve(sizeof(kPpmHeader) + frame.bytes.size());
  output.insert(output.end(), std::begin(kPpmHeader), std::end(kPpmHeader));
  output.insert(output.end(), frame.bytes.begin(), frame.bytes.end());
  return output;
}

}  // namespace psprecomp::display
