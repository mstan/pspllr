#include "display_debug_presenter.hpp"

#include <cstdint>
#include <vector>

namespace psprecomp::runtime {
namespace {

constexpr std::size_t kBmpFileHeaderBytes = 14U;
constexpr std::size_t kBmpInfoHeaderBytes = 40U;
constexpr std::size_t kBmpHeaderBytes =
    kBmpFileHeaderBytes + kBmpInfoHeaderBytes;

void append_u16(std::vector<std::uint8_t>& bytes, const std::uint16_t value) {
  bytes.push_back(static_cast<std::uint8_t>(value & 0xffU));
  bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
}

void append_u32(std::vector<std::uint8_t>& bytes, const std::uint32_t value) {
  bytes.push_back(static_cast<std::uint8_t>(value & 0xffU));
  bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
  bytes.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xffU));
  bytes.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xffU));
}

void append_i32(std::vector<std::uint8_t>& bytes, const std::int32_t value) {
  append_u32(bytes, static_cast<std::uint32_t>(value));
}

std::size_t bmp_row_stride(const std::uint32_t width) {
  const auto unpadded = static_cast<std::size_t>(width) * 3U;
  return (unpadded + 3U) & ~std::size_t{3U};
}

std::vector<std::uint8_t> encode_top_down_bmp(
    const display::RgbFrame& frame) {
  const auto row_stride = bmp_row_stride(frame.width);
  const auto image_bytes = row_stride * static_cast<std::size_t>(frame.height);
  const auto file_bytes = kBmpHeaderBytes + image_bytes;
  std::vector<std::uint8_t> bytes;
  bytes.reserve(file_bytes);

  bytes.push_back('B');
  bytes.push_back('M');
  append_u32(bytes, static_cast<std::uint32_t>(file_bytes));
  append_u16(bytes, 0U);
  append_u16(bytes, 0U);
  append_u32(bytes, static_cast<std::uint32_t>(kBmpHeaderBytes));
  append_u32(bytes, static_cast<std::uint32_t>(kBmpInfoHeaderBytes));
  append_i32(bytes, static_cast<std::int32_t>(frame.width));
  append_i32(bytes, -static_cast<std::int32_t>(frame.height));
  append_u16(bytes, 1U);
  append_u16(bytes, 24U);
  append_u32(bytes, 0U);
  append_u32(bytes, static_cast<std::uint32_t>(image_bytes));
  append_i32(bytes, 2835);
  append_i32(bytes, 2835);
  append_u32(bytes, 0U);
  append_u32(bytes, 0U);

  for (std::uint32_t y = 0U; y < frame.height; ++y) {
    const auto row_start = bytes.size();
    for (std::uint32_t x = 0U; x < frame.width; ++x) {
      const auto source =
          (static_cast<std::size_t>(y) * frame.width + x) * 3U;
      bytes.push_back(frame.bytes[source + 2U]);
      bytes.push_back(frame.bytes[source + 1U]);
      bytes.push_back(frame.bytes[source]);
    }
    while (bytes.size() - row_start < row_stride) {
      bytes.push_back(0U);
    }
  }

  return bytes;
}

}  // namespace

RuntimeDisplayDebugFrame present_latched_bmp(
    const RuntimeDisplaySurface& surface, const memory::MachineMemory& memory) {
  const auto scanout = surface.scanout_latched_rgb(memory);
  RuntimeDisplayDebugFrame result;
  result.status = scanout.status;
  if (scanout.status != display::DisplayControllerStatus::Ok) {
    return result;
  }

  result.width = scanout.frame.width;
  result.height = scanout.frame.height;
  result.bmp = encode_top_down_bmp(scanout.frame);
  return result;
}

}  // namespace psprecomp::runtime
