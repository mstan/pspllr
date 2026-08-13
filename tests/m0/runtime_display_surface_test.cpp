#include "cpu_state.hpp"
#include "display_debug_presenter.hpp"
#include "display_surface.hpp"
#include "machine_memory.hpp"
#include "profile.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace pcpu = psprecomp::cpu;
namespace pdisplay = psprecomp::display;
namespace pmem = psprecomp::memory;
namespace pruntime = psprecomp::runtime;

constexpr std::size_t kStridePixels = 512U;
constexpr std::size_t kBytesPerPixel = 4U;
constexpr std::size_t kPpmHeaderBytes = 15U;
constexpr std::size_t kBmpHeaderBytes = 54U;
constexpr std::uint32_t kFramebufferOffset = 0x1000U;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

std::uint16_t read_u16_le(const std::vector<std::uint8_t>& bytes,
                          const std::size_t offset) {
  return static_cast<std::uint16_t>(bytes.at(offset)) |
         (static_cast<std::uint16_t>(bytes.at(offset + 1U)) << 8U);
}

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& bytes,
                          const std::size_t offset) {
  return static_cast<std::uint32_t>(bytes.at(offset)) |
         (static_cast<std::uint32_t>(bytes.at(offset + 1U)) << 8U) |
         (static_cast<std::uint32_t>(bytes.at(offset + 2U)) << 16U) |
         (static_cast<std::uint32_t>(bytes.at(offset + 3U)) << 24U);
}

void expect_guest_state(const pdisplay::GuestFramebufferStateResult& result,
                        const std::uint32_t address,
                        const std::uint32_t stride_pixels,
                        const pdisplay::PixelFormat pixel_format,
                        const bool display_off,
                        const char* const message) {
  check(result.status == pdisplay::DisplayControllerStatus::Ok &&
            result.state.has_value(),
        message);
  check(result.state->display_off == display_off &&
            result.state->framebuffer_address == address &&
            result.state->stride_pixels == stride_pixels &&
            result.state->pixel_format == pixel_format,
        message);
}

pdisplay::GuestFramebufferConfiguration framebuffer_request(
    const std::uint32_t address) {
  pdisplay::GuestFramebufferConfiguration request;
  request.framebuffer_address = address;
  request.stride_pixels = static_cast<std::uint32_t>(kStridePixels);
  return request;
}

std::vector<std::uint8_t> patterned_vram() {
  std::vector<std::uint8_t> bytes(pmem::kVramSizeBytes, 0U);
  for (std::size_t y = 0U; y < pdisplay::kPspVisibleHeight; ++y) {
    for (std::size_t x = 0U; x < pdisplay::kPspVisibleWidth; ++x) {
      const auto pixel = (y * kStridePixels + x) * kBytesPerPixel;
      bytes[pixel] = static_cast<std::uint8_t>((x + y) & 0xffU);
      bytes[pixel + 1U] = static_cast<std::uint8_t>((3U * x + y) & 0xffU);
      bytes[pixel + 2U] = static_cast<std::uint8_t>((x + 5U * y) & 0xffU);
      bytes[pixel + 3U] = 0xffU;
    }
  }
  return bytes;
}

void seed_vram(pmem::MachineMemory& memory) {
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(pmem::kVramPhysicalBase, patterned_vram(), fault),
        "test could not seed physical VRAM: " + fault.message);
}

void test_display_mode_state_forwards_through_runtime_surface() {
  pruntime::RuntimeDisplaySurface surface;
  auto mode = surface.display_mode_state();
  check(mode.mode == 0U && mode.width == pdisplay::kPspVisibleWidth &&
            mode.height == pdisplay::kPspVisibleHeight,
        "runtime display default mode did not match PSP LCD mode");
  check(surface.set_display_mode(0U, pdisplay::kPspVisibleWidth,
                                 pdisplay::kPspVisibleHeight) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display rejected normal PSP mode");
  mode = surface.display_mode_state();
  check(mode.mode == 0U && mode.width == pdisplay::kPspVisibleWidth &&
            mode.height == pdisplay::kPspVisibleHeight,
        "runtime display did not retain normal PSP mode");
  check(surface.set_display_mode(1U, pdisplay::kPspVisibleWidth,
                                 pdisplay::kPspVisibleHeight) ==
            pdisplay::DisplayControllerStatus::UnsupportedDisplayMode,
        "runtime display accepted unsupported mode");
  const auto after_bad_mode = surface.display_mode_state();
  check(after_bad_mode.mode == mode.mode && after_bad_mode.width == mode.width &&
            after_bad_mode.height == mode.height,
        "runtime display mode rejection changed state");
  check(surface.set_display_mode(0U, 512U, pdisplay::kPspVisibleHeight) ==
            pdisplay::DisplayControllerStatus::InvalidVisibleArea,
        "runtime display accepted unsupported dimensions");
  const auto after_bad_area = surface.display_mode_state();
  check(after_bad_area.mode == mode.mode && after_bad_area.width == mode.width &&
            after_bad_area.height == mode.height,
        "runtime display dimension rejection changed state");
}

void test_guest_framebuffer_query_state_forwards_through_runtime_surface() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  seed_vram(memory);
  pruntime::RuntimeDisplaySurface surface;

  const auto first = framebuffer_request(pmem::kVramPhysicalBase);
  check(surface.set_guest_framebuffer(
            memory, first, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime query baseline set failed");
  expect_guest_state(
      surface.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      pmem::kVramPhysicalBase, static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "runtime immediate query did not report visible state");

  const auto second =
      framebuffer_request(pmem::kVramPhysicalBase + kFramebufferOffset);
  check(surface.set_guest_framebuffer(
            memory, second, pdisplay::DisplaySetBufferSync::NextFrame) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime query pending set failed");
  expect_guest_state(
      surface.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      pmem::kVramPhysicalBase, static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "runtime pending set changed immediate query state");
  expect_guest_state(
      surface.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::NextFrame),
      pmem::kVramPhysicalBase + kFramebufferOffset,
      static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "runtime next-frame query did not report pending state");

  check(surface.present_frame_boundary(memory) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime query pending state did not present");
  expect_guest_state(
      surface.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      pmem::kVramPhysicalBase + kFramebufferOffset,
      static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "runtime immediate query did not promote pending state");
}

void test_immediate_and_pending_visibility() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  seed_vram(memory);
  pruntime::RuntimeDisplaySurface surface;
  check(surface.scanout_latched_ppm(memory).status ==
            pdisplay::DisplayControllerStatus::NoLatchedFramebuffer,
        "unconfigured runtime display produced a frame");

  const auto first = framebuffer_request(pmem::kVramPhysicalBase);
  check(surface.set_guest_framebuffer(
            memory, first, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display immediate framebuffer set failed");
  const auto immediate = surface.scanout_latched_ppm(memory);
  const auto immediate_rgb = surface.scanout_latched_rgb(memory);
  check(immediate.status == pdisplay::DisplayControllerStatus::Ok &&
            immediate_rgb.status == pdisplay::DisplayControllerStatus::Ok &&
            immediate_rgb.frame.width == pdisplay::kPspVisibleWidth &&
            immediate_rgb.frame.height == pdisplay::kPspVisibleHeight &&
            immediate_rgb.frame.bytes.size() ==
                pdisplay::kPspVisibleWidth * pdisplay::kPspVisibleHeight * 3U &&
            immediate.ppm.size() == kPpmHeaderBytes +
                                    pdisplay::kPspVisibleWidth *
                                        pdisplay::kPspVisibleHeight * 3U &&
            std::equal(immediate_rgb.frame.bytes.begin(),
                       immediate_rgb.frame.bytes.end(),
                       immediate.ppm.begin() +
                           static_cast<std::ptrdiff_t>(kPpmHeaderBytes)) &&
            immediate.ppm[kPpmHeaderBytes] == 0U &&
            immediate.ppm[kPpmHeaderBytes + 1U] == 0U &&
            immediate.ppm[kPpmHeaderBytes + 2U] == 0U,
        "runtime display immediate framebuffer did not scan out");

  const auto second =
      framebuffer_request(pmem::kVramPhysicalBase + kFramebufferOffset);
  check(surface.set_guest_framebuffer(
            memory, second, pdisplay::DisplaySetBufferSync::NextFrame) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display next-frame framebuffer set failed");
  check(surface.controller().pending_framebuffer().has_value() &&
            surface.controller().latched_framebuffer().has_value() &&
            surface.controller().latched_framebuffer()->offset_bytes == 0U,
        "runtime display pending set changed visible state early");
  const auto before_present = surface.scanout_latched_ppm(memory);
  check(before_present.status == pdisplay::DisplayControllerStatus::Ok &&
            before_present.ppm == immediate.ppm,
        "runtime display pending framebuffer appeared before present");

  check(surface.present_frame_boundary(memory) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display explicit present boundary did not latch");
  const auto after_present = surface.scanout_latched_ppm(memory);
  constexpr auto kSourcePixel = kFramebufferOffset / kBytesPerPixel;
  constexpr auto kSourceY = kSourcePixel / kStridePixels;
  constexpr auto kSourceX = kSourcePixel % kStridePixels;
  constexpr auto kPpmPixel =
      kPpmHeaderBytes +
      (kSourceY * pdisplay::kPspVisibleWidth + kSourceX) * 3U;
  check(after_present.status == pdisplay::DisplayControllerStatus::Ok &&
            !surface.controller().pending_framebuffer().has_value() &&
            after_present.ppm != immediate.ppm &&
            after_present.ppm[kPpmHeaderBytes] == immediate.ppm[kPpmPixel] &&
            after_present.ppm[kPpmHeaderBytes + 1U] ==
                immediate.ppm[kPpmPixel + 1U] &&
            after_present.ppm[kPpmHeaderBytes + 2U] ==
                immediate.ppm[kPpmPixel + 2U],
        "runtime display present did not expose the pending VRAM offset");
}

void test_fail_closed_requests_preserve_visible_frame() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  seed_vram(memory);
  pruntime::RuntimeDisplaySurface surface;
  const auto good = framebuffer_request(pmem::kVramPhysicalBase);
  check(surface.set_guest_framebuffer(
            memory, good, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display baseline set failed");
  const auto baseline = surface.scanout_latched_ppm(memory);
  check(baseline.status == pdisplay::DisplayControllerStatus::Ok,
        "runtime display baseline scanout failed");

  auto invalid = framebuffer_request(pmem::kMainRamPhysicalBase);
  check(surface.set_guest_framebuffer(
            memory, invalid, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::UnsupportedFramebufferAddress,
        "runtime display accepted non-VRAM framebuffer");
  check(surface.scanout_latched_ppm(memory).ppm == baseline.ppm,
        "runtime display non-VRAM rejection changed visible frame");

  invalid = framebuffer_request(pmem::kVramPhysicalBase +
                                pmem::kVramSizeBytes - 4U);
  check(surface.set_guest_framebuffer(
            memory, invalid, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::FramebufferOutOfRange,
        "runtime display accepted out-of-range framebuffer extent");
  check(surface.scanout_latched_ppm(memory).ppm == baseline.ppm,
        "runtime display out-of-range rejection changed visible frame");
}

void test_display_off_requests_suppress_runtime_scanout() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  seed_vram(memory);
  pruntime::RuntimeDisplaySurface surface;
  const auto on = framebuffer_request(pmem::kVramPhysicalBase);
  check(surface.set_guest_framebuffer(
            memory, on, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display-on setup failed");
  const auto visible = surface.scanout_latched_rgb(memory);
  check(visible.status == pdisplay::DisplayControllerStatus::Ok,
        "runtime display-on setup did not scan out");

  auto off = framebuffer_request(0U);
  off.stride_pixels = 0U;
  off.pixel_format = static_cast<pdisplay::PixelFormat>(0U);
  check(surface.set_guest_framebuffer(
            memory, off, pdisplay::DisplaySetBufferSync::NextFrame) ==
            pdisplay::DisplayControllerStatus::Ok &&
            surface.controller().pending_display_off(),
        "runtime next-frame display-off request was rejected");
  check(surface.scanout_latched_rgb(memory).status ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime next-frame display-off applied before present");
  check(surface.present_frame_boundary(memory) ==
            pdisplay::DisplayControllerStatus::Ok &&
            surface.scanout_latched_ppm(memory).status ==
                pdisplay::DisplayControllerStatus::DisplayOff,
        "runtime next-frame display-off did not suppress scanout at present");

  check(surface.set_guest_framebuffer(
            memory, on, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display-on restore after off failed");
  check(surface.set_guest_framebuffer(
            memory, off, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok &&
            surface.scanout_latched_rgb(memory).status ==
                pdisplay::DisplayControllerStatus::DisplayOff,
        "runtime immediate display-off did not suppress scanout");
}

void test_dirty_cpu_vram_is_not_display_visible_until_drain() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  pcpu::CpuState main(pcpu::CoreId::Main, 0x08800000U,
                      pcpu::EntryContext::PspProcess);
  pcpu::MemoryFault fault;
  check(memory.cpu_write(main, pmem::kVramPhysicalBase, 0x00563412U, 4U, fault),
        "test could not dirty cached VRAM: " + fault.message);

  pruntime::RuntimeDisplaySurface surface;
  check(surface.set_guest_framebuffer(
            memory, framebuffer_request(pmem::kVramPhysicalBase),
            pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display could not latch dirty-cache VRAM test");
  const auto before = surface.scanout_latched_ppm(memory);
  check(before.status == pdisplay::DisplayControllerStatus::Ok &&
            before.ppm[kPpmHeaderBytes] == 0U &&
            before.ppm[kPpmHeaderBytes + 1U] == 0U &&
            before.ppm[kPpmHeaderBytes + 2U] == 0U,
        "runtime display observed a private dirty CPU D-cache line");

  static_cast<void>(memory.drain_and_snapshot());
  const auto after = surface.scanout_latched_ppm(memory);
  check(after.status == pdisplay::DisplayControllerStatus::Ok &&
            after.ppm[kPpmHeaderBytes] == 0x12U &&
            after.ppm[kPpmHeaderBytes + 1U] == 0x34U &&
            after.ppm[kPpmHeaderBytes + 2U] == 0x56U,
        "runtime display did not observe VRAM after explicit drain");
}

void test_debug_presenter_exports_directly_viewable_bmp() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  seed_vram(memory);
  pruntime::RuntimeDisplaySurface surface;
  check(pruntime::present_latched_bmp(surface, memory).status ==
            pdisplay::DisplayControllerStatus::NoLatchedFramebuffer,
        "debug presenter accepted an unlatched surface");

  check(surface.set_guest_framebuffer(
            memory, framebuffer_request(pmem::kVramPhysicalBase),
            pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "runtime display could not latch debug presenter frame");
  const auto presented = pruntime::present_latched_bmp(surface, memory);
  const auto rgb = surface.scanout_latched_rgb(memory);
  constexpr auto kBmpBytes =
      kBmpHeaderBytes +
      pdisplay::kPspVisibleWidth * pdisplay::kPspVisibleHeight * 3U;
  constexpr auto kLastPixel =
      kBmpHeaderBytes +
      (pdisplay::kPspVisibleHeight - 1U) * pdisplay::kPspVisibleWidth * 3U +
      (pdisplay::kPspVisibleWidth - 1U) * 3U;
  check(presented.status == pdisplay::DisplayControllerStatus::Ok &&
            rgb.status == pdisplay::DisplayControllerStatus::Ok &&
            presented.width == pdisplay::kPspVisibleWidth &&
            presented.height == pdisplay::kPspVisibleHeight &&
            presented.bmp.size() == kBmpBytes &&
            presented.bmp[0] == 'B' && presented.bmp[1] == 'M' &&
            read_u32_le(presented.bmp, 2U) == kBmpBytes &&
            read_u32_le(presented.bmp, 10U) == kBmpHeaderBytes &&
            read_u32_le(presented.bmp, 14U) == 40U &&
            read_u32_le(presented.bmp, 18U) == pdisplay::kPspVisibleWidth &&
            static_cast<std::int32_t>(read_u32_le(presented.bmp, 22U)) ==
                -static_cast<std::int32_t>(pdisplay::kPspVisibleHeight) &&
            read_u16_le(presented.bmp, 26U) == 1U &&
            read_u16_le(presented.bmp, 28U) == 24U &&
            read_u32_le(presented.bmp, 30U) == 0U &&
            read_u32_le(presented.bmp, 34U) == kBmpBytes - kBmpHeaderBytes &&
            presented.bmp[kBmpHeaderBytes] == 0U &&
            presented.bmp[kBmpHeaderBytes + 1U] == 0U &&
            presented.bmp[kBmpHeaderBytes + 2U] == 0U &&
            presented.bmp[kLastPixel] == 0x2aU &&
            presented.bmp[kLastPixel + 1U] == 0xacU &&
            presented.bmp[kLastPixel + 2U] == 0xeeU,
        "debug presenter BMP bytes drifted");
  for (std::size_t pixel = 0U;
       pixel < static_cast<std::size_t>(pdisplay::kPspVisibleWidth) *
                   pdisplay::kPspVisibleHeight;
       ++pixel) {
    const auto offset = kBmpHeaderBytes + pixel * 3U;
    const auto source = pixel * 3U;
    check(presented.bmp[offset] == rgb.frame.bytes[source + 2U] &&
              presented.bmp[offset + 1U] == rgb.frame.bytes[source + 1U] &&
              presented.bmp[offset + 2U] == rgb.frame.bytes[source],
          "debug presenter BMP did not exactly encode scanout RGB pixels");
  }
}

}  // namespace

int main() {
  try {
    test_display_mode_state_forwards_through_runtime_surface();
    test_guest_framebuffer_query_state_forwards_through_runtime_surface();
    test_immediate_and_pending_visibility();
    test_fail_closed_requests_preserve_visible_frame();
    test_display_off_requests_suppress_runtime_scanout();
    test_dirty_cpu_vram_is_not_display_visible_until_drain();
    test_debug_presenter_exports_directly_viewable_bmp();
    std::cout << "runtime display surface tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& error) {
    std::cerr << "runtime display surface test failed: " << error.what()
              << '\n';
    return EXIT_FAILURE;
  }
}
