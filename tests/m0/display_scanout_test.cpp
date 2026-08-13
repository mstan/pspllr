#include "scanout.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace pdisplay = psprecomp::display;

constexpr std::size_t kStridePixels = 512U;
constexpr std::size_t kOffsetBytes = 13U;
constexpr std::size_t kBytesPerPixel = 4U;
constexpr std::array<std::uint8_t, 15U> kExpectedHeader = {
    'P', '6', '\n', '4', '8', '0', ' ', '2', '7', '2', '\n', '2', '5', '5', '\n'};

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

template <typename Exception, typename Callable>
void check_throws(Callable&& callable, const std::string& message) {
  try {
    callable();
  } catch (const Exception&) {
    return;
  } catch (...) {
    throw std::runtime_error(message + " (wrong exception type)");
  }
  throw std::runtime_error(message + " (no exception)");
}

std::uint64_t fnv1a64(const std::vector<std::uint8_t>& bytes) {
  std::uint64_t hash = UINT64_C(14695981039346656037);
  for (const auto byte : bytes) {
    hash ^= static_cast<std::uint64_t>(byte);
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

std::vector<std::uint8_t> patterned_framebuffer() {
  const auto size = kOffsetBytes +
                    kStridePixels * pdisplay::kPspVisibleHeight *
                        kBytesPerPixel;
  std::vector<std::uint8_t> bytes(size, 0xcdU);
  for (std::size_t y = 0U; y < pdisplay::kPspVisibleHeight; ++y) {
    for (std::size_t x = 0U; x < pdisplay::kPspVisibleWidth; ++x) {
      const auto pixel = kOffsetBytes + (y * kStridePixels + x) * 4U;
      bytes[pixel] = static_cast<std::uint8_t>((x + 3U * y) & 0xffU);
      bytes[pixel + 1U] =
          static_cast<std::uint8_t>((5U * x + y) & 0xffU);
      bytes[pixel + 2U] =
          static_cast<std::uint8_t>((7U * x + 11U * y) & 0xffU);
      bytes[pixel + 3U] =
          static_cast<std::uint8_t>((13U * x + 17U * y) & 0xffU);
    }
  }
  return bytes;
}

pdisplay::FramebufferDescriptor descriptor() {
  pdisplay::FramebufferDescriptor value;
  value.offset_bytes = kOffsetBytes;
  value.stride_pixels = static_cast<std::uint32_t>(kStridePixels);
  return value;
}

void test_exact_ppm_and_determinism() {
  const auto framebuffer = patterned_framebuffer();
  const auto view = pdisplay::ByteView{framebuffer.data(), framebuffer.size()};
  const auto first_rgb = pdisplay::scanout_rgb(view, descriptor());
  const auto second_rgb = pdisplay::scanout_rgb(view, descriptor());
  const auto first = pdisplay::encode_binary_ppm(view, descriptor());
  const auto second = pdisplay::encode_binary_ppm(view, descriptor());
  constexpr std::size_t pixel_bytes =
      static_cast<std::size_t>(pdisplay::kPspVisibleWidth) *
      static_cast<std::size_t>(pdisplay::kPspVisibleHeight) * 3U;
  check(first_rgb.width == pdisplay::kPspVisibleWidth &&
            first_rgb.height == pdisplay::kPspVisibleHeight &&
            first_rgb.bytes.size() == pixel_bytes,
        "raw RGB scanout has the wrong visible frame geometry");
  check(first_rgb.bytes == second_rgb.bytes,
        "identical raw RGB scanouts are not byte deterministic");
  check(first.size() == kExpectedHeader.size() + pixel_bytes,
        "binary PPM has the wrong exact size");
  check(std::equal(kExpectedHeader.begin(), kExpectedHeader.end(),
                   first.begin()),
        "binary PPM header differs");
  check(std::equal(first_rgb.bytes.begin(), first_rgb.bytes.end(),
                   first.begin() + static_cast<std::ptrdiff_t>(kExpectedHeader.size())),
        "binary PPM payload differs from raw RGB scanout");

  std::size_t output = 0U;
  for (std::size_t y = 0U; y < pdisplay::kPspVisibleHeight; ++y) {
    for (std::size_t x = 0U; x < pdisplay::kPspVisibleWidth; ++x) {
      const auto source = kOffsetBytes + (y * kStridePixels + x) * 4U;
      check(first_rgb.bytes[output] == framebuffer[source] &&
                first_rgb.bytes[output + 1U] == framebuffer[source + 1U] &&
                first_rgb.bytes[output + 2U] == framebuffer[source + 2U],
            "RGB output differs from the visible ABGR8888 pixel bytes");
      output += 3U;
    }
  }
  check(output == first_rgb.bytes.size(), "exact RGB verification missed bytes");
  check(first == second, "identical scanouts are not byte deterministic");
  check(fnv1a64(first) == UINT64_C(0x6e0d7f8b5515feae),
        "binary PPM deterministic fixture hash changed");
}

void test_rgb565_scanout() {
  std::vector<std::uint8_t> framebuffer(
      kOffsetBytes +
          static_cast<std::size_t>(pdisplay::kPspVisibleHeight) *
              kStridePixels * 2U,
      0U);
  const auto write_565 = [&](const std::size_t x, const std::uint16_t value) {
    const auto pixel = kOffsetBytes + x * 2U;
    framebuffer[pixel] = static_cast<std::uint8_t>(value & 0xffU);
    framebuffer[pixel + 1U] = static_cast<std::uint8_t>(value >> 8U);
  };
  write_565(0U, 0xf800U);
  write_565(1U, 0x07e0U);
  write_565(2U, 0x001fU);
  write_565(3U, 0xffffU);

  auto rgb565 = descriptor();
  rgb565.pixel_format = pdisplay::PixelFormat::Rgb565;
  const auto frame =
      pdisplay::scanout_rgb({framebuffer.data(), framebuffer.size()}, rgb565);
  check(frame.bytes[0U] == 0xffU && frame.bytes[1U] == 0U &&
            frame.bytes[2U] == 0U,
        "RGB565 red pixel decoded incorrectly");
  check(frame.bytes[3U] == 0U && frame.bytes[4U] == 0xffU &&
            frame.bytes[5U] == 0U,
        "RGB565 green pixel decoded incorrectly");
  check(frame.bytes[6U] == 0U && frame.bytes[7U] == 0U &&
            frame.bytes[8U] == 0xffU,
        "RGB565 blue pixel decoded incorrectly");
  check(frame.bytes[9U] == 0xffU && frame.bytes[10U] == 0xffU &&
            frame.bytes[11U] == 0xffU,
        "RGB565 white pixel decoded incorrectly");
}

void test_rgb5551_scanout() {
  std::vector<std::uint8_t> framebuffer(
      kOffsetBytes +
          static_cast<std::size_t>(pdisplay::kPspVisibleHeight) *
              kStridePixels * 2U,
      0U);
  const auto write_5551 = [&](const std::size_t x, const std::uint16_t value) {
    const auto pixel = kOffsetBytes + x * 2U;
    framebuffer[pixel] = static_cast<std::uint8_t>(value & 0xffU);
    framebuffer[pixel + 1U] = static_cast<std::uint8_t>(value >> 8U);
  };
  write_5551(0U, 0x7c00U);
  write_5551(1U, 0x03e0U);
  write_5551(2U, 0x001fU);
  write_5551(3U, 0xffffU);

  auto rgb5551 = descriptor();
  rgb5551.pixel_format = pdisplay::PixelFormat::Rgb5551;
  const auto frame =
      pdisplay::scanout_rgb({framebuffer.data(), framebuffer.size()}, rgb5551);
  check(frame.bytes[0U] == 0xffU && frame.bytes[1U] == 0U &&
            frame.bytes[2U] == 0U,
        "RGB5551 red pixel decoded incorrectly");
  check(frame.bytes[3U] == 0U && frame.bytes[4U] == 0xffU &&
            frame.bytes[5U] == 0U,
        "RGB5551 green pixel decoded incorrectly");
  check(frame.bytes[6U] == 0U && frame.bytes[7U] == 0U &&
            frame.bytes[8U] == 0xffU,
        "RGB5551 blue pixel decoded incorrectly");
  check(frame.bytes[9U] == 0xffU && frame.bytes[10U] == 0xffU &&
            frame.bytes[11U] == 0xffU,
        "RGB5551 white pixel decoded incorrectly");
}

void test_rejections() {
  auto framebuffer = patterned_framebuffer();
  const auto view = pdisplay::ByteView{framebuffer.data(), framebuffer.size()};

  auto invalid = descriptor();
  invalid.visible_width = 479U;
  check_throws<std::invalid_argument>(
      [&] { (void)pdisplay::scanout_rgb(view, invalid); },
      "non-PSP visible width was accepted");
  invalid = descriptor();
  invalid.visible_height = 271U;
  check_throws<std::invalid_argument>(
      [&] { (void)pdisplay::scanout_rgb(view, invalid); },
      "non-PSP visible height was accepted");
  invalid = descriptor();
  invalid.stride_pixels = 479U;
  check_throws<std::invalid_argument>(
      [&] { (void)pdisplay::scanout_rgb(view, invalid); },
      "short framebuffer stride was accepted");
  for (const auto unsupported : {2U, 0xffU}) {
    invalid = descriptor();
    invalid.pixel_format =
        static_cast<pdisplay::PixelFormat>(unsupported);
    check_throws<std::invalid_argument>(
        [&] { (void)pdisplay::scanout_rgb(view, invalid); },
        "unsupported PSP framebuffer format was accepted");
  }
  check_throws<std::invalid_argument>(
      [&] {
        (void)pdisplay::scanout_rgb(
            pdisplay::ByteView{nullptr, 1U}, descriptor());
      },
      "non-empty null framebuffer was accepted");
  check_throws<std::out_of_range>(
      [&] {
        constexpr std::size_t required_size =
            kOffsetBytes +
            ((pdisplay::kPspVisibleHeight - 1U) * kStridePixels +
             pdisplay::kPspVisibleWidth) *
                kBytesPerPixel;
        (void)pdisplay::scanout_rgb(
            pdisplay::ByteView{framebuffer.data(), required_size - 1U},
            descriptor());
      },
      "truncated framebuffer was accepted");

  invalid = descriptor();
  invalid.offset_bytes = std::numeric_limits<std::size_t>::max();
  check_throws<std::overflow_error>(
      [&] { (void)pdisplay::scanout_rgb(view, invalid); },
      "overflowing framebuffer offset was accepted");
}

}  // namespace

int main() {
  try {
    test_exact_ppm_and_determinism();
    test_rgb565_scanout();
    test_rgb5551_scanout();
    test_rejections();
    std::cout << "display scanout tests passed\n";
    return 0;
  } catch (const std::exception& exception) {
    std::cerr << "display scanout test failed: " << exception.what() << '\n';
    return 1;
  }
}
