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
  const auto first = pdisplay::encode_binary_ppm(view, descriptor());
  const auto second = pdisplay::encode_binary_ppm(view, descriptor());
  constexpr std::size_t pixel_bytes =
      static_cast<std::size_t>(pdisplay::kPspVisibleWidth) *
      static_cast<std::size_t>(pdisplay::kPspVisibleHeight) * 3U;
  check(first.size() == kExpectedHeader.size() + pixel_bytes,
        "binary PPM has the wrong exact size");
  check(std::equal(kExpectedHeader.begin(), kExpectedHeader.end(),
                   first.begin()),
        "binary PPM header differs");

  std::size_t output = kExpectedHeader.size();
  for (std::size_t y = 0U; y < pdisplay::kPspVisibleHeight; ++y) {
    for (std::size_t x = 0U; x < pdisplay::kPspVisibleWidth; ++x) {
      const auto source = kOffsetBytes + (y * kStridePixels + x) * 4U;
      check(first[output] == framebuffer[source] &&
                first[output + 1U] == framebuffer[source + 1U] &&
                first[output + 2U] == framebuffer[source + 2U],
            "RGB output differs from the visible ABGR8888 pixel bytes");
      output += 3U;
    }
  }
  check(output == first.size(), "exact output verification missed bytes");
  check(first == second, "identical scanouts are not byte deterministic");
  check(fnv1a64(first) == UINT64_C(0x6e0d7f8b5515feae),
        "binary PPM deterministic fixture hash changed");
}

void test_rejections() {
  auto framebuffer = patterned_framebuffer();
  const auto view = pdisplay::ByteView{framebuffer.data(), framebuffer.size()};

  auto invalid = descriptor();
  invalid.visible_width = 479U;
  check_throws<std::invalid_argument>(
      [&] { (void)pdisplay::encode_binary_ppm(view, invalid); },
      "non-PSP visible width was accepted");
  invalid = descriptor();
  invalid.visible_height = 271U;
  check_throws<std::invalid_argument>(
      [&] { (void)pdisplay::encode_binary_ppm(view, invalid); },
      "non-PSP visible height was accepted");
  invalid = descriptor();
  invalid.stride_pixels = 479U;
  check_throws<std::invalid_argument>(
      [&] { (void)pdisplay::encode_binary_ppm(view, invalid); },
      "short framebuffer stride was accepted");
  for (const auto unsupported : {0U, 1U, 2U, 0xffU}) {
    invalid = descriptor();
    invalid.pixel_format =
        static_cast<pdisplay::PixelFormat>(unsupported);
    check_throws<std::invalid_argument>(
        [&] { (void)pdisplay::encode_binary_ppm(view, invalid); },
        "unsupported PSP framebuffer format was accepted");
  }
  check_throws<std::invalid_argument>(
      [&] {
        (void)pdisplay::encode_binary_ppm(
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
        (void)pdisplay::encode_binary_ppm(
            pdisplay::ByteView{framebuffer.data(), required_size - 1U},
            descriptor());
      },
      "truncated framebuffer was accepted");

  invalid = descriptor();
  invalid.offset_bytes = std::numeric_limits<std::size_t>::max();
  check_throws<std::overflow_error>(
      [&] { (void)pdisplay::encode_binary_ppm(view, invalid); },
      "overflowing framebuffer offset was accepted");
}

}  // namespace

int main() {
  try {
    test_exact_ppm_and_determinism();
    test_rejections();
    std::cout << "display scanout tests passed\n";
    return 0;
  } catch (const std::exception& exception) {
    std::cerr << "display scanout test failed: " << exception.what() << '\n';
    return 1;
  }
}
