#include "controller.hpp"
#include "cpu_state.hpp"
#include "machine_memory.hpp"
#include "profile.hpp"
#include "scanout.hpp"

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

constexpr std::size_t kStridePixels = 512U;
constexpr std::size_t kBytesPerPixel = 4U;
constexpr std::size_t kPpmHeaderBytes = 15U;
constexpr std::uint32_t kCachedVramAddress = pmem::kVramPhysicalBase;
constexpr std::uint32_t kFramebufferOffset = 0x1000U;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

pdisplay::FramebufferDescriptor psp_framebuffer_descriptor() {
  pdisplay::FramebufferDescriptor descriptor;
  descriptor.stride_pixels = static_cast<std::uint32_t>(kStridePixels);
  return descriptor;
}

pdisplay::GuestFramebufferConfiguration psp_guest_framebuffer_configuration(
    const std::uint32_t address) {
  pdisplay::GuestFramebufferConfiguration configuration;
  configuration.framebuffer_address = address;
  configuration.stride_pixels = static_cast<std::uint32_t>(kStridePixels);
  return configuration;
}

pdisplay::ByteView physical_vram_view(const pmem::MachineMemory& memory) {
  const auto& vram = memory.physical_vram();
  return {vram.data(), vram.size()};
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

void test_display_mode_state_matches_setmode_evidence() {
  pdisplay::DisplayController controller;
  auto mode = controller.display_mode_state();
  check(mode.mode == 0U && mode.width == pdisplay::kPspVisibleWidth &&
            mode.height == pdisplay::kPspVisibleHeight,
        "default display mode did not match PSP LCD mode");

  check(controller.set_display_mode(0U, pdisplay::kPspVisibleWidth,
                                    pdisplay::kPspVisibleHeight) ==
            pdisplay::DisplayControllerStatus::Ok,
        "normal PSP display mode was rejected");
  mode = controller.display_mode_state();
  check(mode.mode == 0U && mode.width == pdisplay::kPspVisibleWidth &&
            mode.height == pdisplay::kPspVisibleHeight,
        "normal PSP display mode was not recorded");
  check(controller.set_display_mode(0U, pdisplay::kPspVisibleWidth,
                                    pdisplay::kPspVisibleHeight) ==
            pdisplay::DisplayControllerStatus::Ok,
        "repeated normal PSP display mode was rejected");

  const auto expect_preserved =
      [&](const pdisplay::DisplayControllerStatus status,
          const std::uint32_t requested_mode, const std::uint32_t width,
          const std::uint32_t height, const char* const message) {
        check(controller.set_display_mode(requested_mode, width, height) ==
                  status,
              message);
        const auto after = controller.display_mode_state();
        check(after.mode == mode.mode && after.width == mode.width &&
                  after.height == mode.height,
              "invalid display mode request changed current mode state");
      };

  expect_preserved(pdisplay::DisplayControllerStatus::InvalidVisibleArea, 0U,
                   0U, 0U, "zero display dimensions were accepted");
  expect_preserved(pdisplay::DisplayControllerStatus::InvalidVisibleArea, 0U,
                   512U, pdisplay::kPspVisibleHeight,
                   "512-wide display mode was accepted");
  expect_preserved(pdisplay::DisplayControllerStatus::InvalidVisibleArea, 0U,
                   720U, 480U, "component-sized display mode was accepted");
  expect_preserved(pdisplay::DisplayControllerStatus::InvalidVisibleArea, 0U,
                   pdisplay::kPspVisibleWidth - 1U,
                   pdisplay::kPspVisibleHeight,
                   "small display mode was accepted");
  expect_preserved(pdisplay::DisplayControllerStatus::UnsupportedDisplayMode,
                   1U, pdisplay::kPspVisibleWidth,
                   pdisplay::kPspVisibleHeight,
                   "nonzero display mode was accepted");
  expect_preserved(pdisplay::DisplayControllerStatus::UnsupportedDisplayMode,
                   static_cast<std::uint32_t>(-1),
                   pdisplay::kPspVisibleWidth, pdisplay::kPspVisibleHeight,
                   "negative display mode value was accepted");
}

void test_guest_framebuffer_configuration_accepts_linear_aliases() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  const auto vram = patterned_vram();
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(pmem::kVramPhysicalBase, vram, fault),
        "test could not seed physical VRAM: " + fault.message);

  for (const auto address :
       {pmem::kVramPhysicalBase + kFramebufferOffset,
        (pmem::kVramPhysicalBase + kFramebufferOffset) | 0x40000000U,
        pmem::kVramLinearMirrorPhysicalBase + kFramebufferOffset,
        (pmem::kVramLinearMirrorPhysicalBase + kFramebufferOffset) |
            0x40000000U}) {
    pdisplay::DisplayController controller;
    const auto configuration = psp_guest_framebuffer_configuration(address);
    check(controller.configure_guest_framebuffer(configuration) ==
              pdisplay::DisplayControllerStatus::Ok,
          "linear guest framebuffer alias was rejected");
    check(controller.configured_framebuffer().has_value() &&
              controller.configured_framebuffer()->offset_bytes ==
                  kFramebufferOffset,
          "linear guest framebuffer alias mapped to the wrong VRAM offset");
    check(controller.latch_configured_framebuffer(physical_vram_view(memory)) ==
              pdisplay::DisplayControllerStatus::Ok,
          "linear guest framebuffer alias did not latch");

    auto expected = psp_framebuffer_descriptor();
    expected.offset_bytes = kFramebufferOffset;
    const auto actual = controller.scanout_latched_ppm(physical_vram_view(memory));
    check(actual.status == pdisplay::DisplayControllerStatus::Ok &&
              actual.ppm ==
                  pdisplay::encode_binary_ppm(physical_vram_view(memory),
                                              expected),
          "guest framebuffer request did not match manual descriptor scanout");
  }
}

void test_guest_framebuffer_query_state_matches_setframebuf_evidence() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  const auto vram = patterned_vram();
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(pmem::kVramPhysicalBase, vram, fault),
        "test could not seed physical VRAM: " + fault.message);
  const auto view = physical_vram_view(memory);

  pdisplay::DisplayController controller;
  check(controller.guest_framebuffer_state(
              pdisplay::DisplaySetBufferSync::Immediate)
            .status == pdisplay::DisplayControllerStatus::NoLatchedFramebuffer,
        "unlatched immediate query produced a guest framebuffer state");

  const auto first = psp_guest_framebuffer_configuration(pmem::kVramPhysicalBase);
  check(controller.set_guest_framebuffer(
            first, pdisplay::DisplaySetBufferSync::Immediate, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "query baseline immediate framebuffer set failed");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      pmem::kVramPhysicalBase, static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "immediate query did not report the visible framebuffer");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::NextFrame),
      pmem::kVramPhysicalBase, static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "next-frame query did not fall back to the visible framebuffer");

  const auto second = psp_guest_framebuffer_configuration(
      pmem::kVramPhysicalBase + kFramebufferOffset);
  check(controller.set_guest_framebuffer(
            second, pdisplay::DisplaySetBufferSync::NextFrame, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "query next-frame framebuffer set failed");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      pmem::kVramPhysicalBase, static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "pending query state changed the immediate visible framebuffer");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::NextFrame),
      pmem::kVramPhysicalBase + kFramebufferOffset,
      static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "next-frame query did not report the pending framebuffer");

  check(controller.latch_pending_framebuffer(view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "query pending framebuffer did not latch");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      pmem::kVramPhysicalBase + kFramebufferOffset,
      static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "immediate query did not promote pending state at the boundary");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::NextFrame),
      pmem::kVramPhysicalBase + kFramebufferOffset,
      static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "next-frame query did not fall back after pending state latched");

  const auto uncached = psp_guest_framebuffer_configuration(
      (pmem::kVramPhysicalBase + kFramebufferOffset) | 0x40000000U);
  check(controller.set_guest_framebuffer(
            uncached, pdisplay::DisplaySetBufferSync::Immediate, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "uncached alias framebuffer set failed");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      (pmem::kVramPhysicalBase + kFramebufferOffset) | 0x40000000U,
      static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "immediate query did not preserve the uncached guest address alias");

  const auto invalid = psp_guest_framebuffer_configuration(
      pmem::kMainRamPhysicalBase);
  check(controller.set_guest_framebuffer(
            invalid, pdisplay::DisplaySetBufferSync::Immediate, view) ==
            pdisplay::DisplayControllerStatus::UnsupportedFramebufferAddress,
        "invalid query-state framebuffer set was accepted");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      (pmem::kVramPhysicalBase + kFramebufferOffset) | 0x40000000U,
      static_cast<std::uint32_t>(kStridePixels),
      pdisplay::PixelFormat::Abgr8888, false,
      "invalid framebuffer request changed the immediate query state");

  auto off = psp_guest_framebuffer_configuration(0U);
  off.stride_pixels = 0U;
  off.pixel_format = static_cast<pdisplay::PixelFormat>(0U);
  check(controller.set_guest_framebuffer(
            off, pdisplay::DisplaySetBufferSync::NextFrame, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "query next-frame display-off set failed");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::NextFrame),
      0U, 0U, static_cast<pdisplay::PixelFormat>(0U), true,
      "next-frame query did not report pending display-off state");
  check(controller.latch_pending_framebuffer(view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "query display-off state did not latch");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::Immediate),
      0U, 0U, static_cast<pdisplay::PixelFormat>(0U), true,
      "immediate query did not report latched display-off state");

  check(controller.guest_framebuffer_state(
              static_cast<pdisplay::DisplaySetBufferSync>(2U))
            .status ==
            pdisplay::DisplayControllerStatus::UnsupportedSetBufferSync,
        "unsupported query sync mode was accepted");
}

void test_guest_framebuffer_configuration_rejections_are_fail_closed() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  const auto vram = patterned_vram();
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(pmem::kVramPhysicalBase, vram, fault),
        "test could not seed physical VRAM: " + fault.message);

  pdisplay::DisplayController controller;
  const auto baseline_configuration =
      psp_guest_framebuffer_configuration(pmem::kVramPhysicalBase);
  check(controller.configure_guest_framebuffer(baseline_configuration) ==
            pdisplay::DisplayControllerStatus::Ok &&
            controller.latch_configured_framebuffer(physical_vram_view(memory)) ==
                pdisplay::DisplayControllerStatus::Ok,
        "valid guest framebuffer baseline failed");
  const auto baseline_configured = controller.configured_framebuffer();
  const auto baseline_latched = controller.latched_framebuffer();
  check(baseline_configured.has_value() && baseline_latched.has_value(),
        "valid guest framebuffer baseline left no descriptor");

  const auto expect_config_rejection =
      [&](const pdisplay::GuestFramebufferConfiguration configuration,
          const pdisplay::DisplayControllerStatus status,
          const char* const message) {
        check(controller.configure_guest_framebuffer(configuration) == status,
              message);
        check(controller.configured_framebuffer().has_value() &&
                  controller.latched_framebuffer().has_value() &&
                  controller.configured_framebuffer()->offset_bytes ==
                      baseline_configured->offset_bytes &&
                  controller.latched_framebuffer()->offset_bytes ==
                      baseline_latched->offset_bytes,
              "guest framebuffer rejection changed display state");
      };

  expect_config_rejection(
      psp_guest_framebuffer_configuration(pmem::kMainRamPhysicalBase),
      pdisplay::DisplayControllerStatus::UnsupportedFramebufferAddress,
      "main RAM framebuffer address was accepted");
  expect_config_rejection(
      psp_guest_framebuffer_configuration(pmem::kVramPhysicalBase +
                                          pmem::kVramSizeBytes),
      pdisplay::DisplayControllerStatus::UnsupportedFramebufferAddress,
      "swizzled VRAM mirror framebuffer address was accepted");
  expect_config_rejection(
      psp_guest_framebuffer_configuration(pmem::kVramLinearMirrorPhysicalBase +
                                          pmem::kVramSizeBytes),
      pdisplay::DisplayControllerStatus::UnsupportedFramebufferAddress,
      "second swizzled VRAM mirror framebuffer address was accepted");

  auto bad_stride = baseline_configuration;
  bad_stride.stride_pixels = pdisplay::kPspVisibleWidth - 1U;
  expect_config_rejection(bad_stride,
                          pdisplay::DisplayControllerStatus::InvalidStride,
                          "short guest framebuffer stride was accepted");

  auto bad_format = baseline_configuration;
  bad_format.pixel_format = static_cast<pdisplay::PixelFormat>(2U);
  expect_config_rejection(
      bad_format, pdisplay::DisplayControllerStatus::UnsupportedPixelFormat,
      "unsupported guest framebuffer format was accepted");

  auto out_of_range = baseline_configuration;
  out_of_range.framebuffer_address =
      pmem::kVramPhysicalBase + pmem::kVramSizeBytes - 4U;
  check(controller.configure_guest_framebuffer(out_of_range) ==
            pdisplay::DisplayControllerStatus::Ok,
        "VRAM-top framebuffer address should be latch-time range checked");
  check(controller.latch_configured_framebuffer(physical_vram_view(memory)) ==
            pdisplay::DisplayControllerStatus::FramebufferOutOfRange,
        "out-of-range guest framebuffer extent latched");
  check(controller.latched_framebuffer().has_value() &&
            controller.latched_framebuffer()->offset_bytes ==
                baseline_latched->offset_bytes,
        "out-of-range guest framebuffer latch changed previous latched state");
}

void test_guest_framebuffer_off_requests() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  const auto vram = patterned_vram();
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(pmem::kVramPhysicalBase, vram, fault),
        "test could not seed physical VRAM: " + fault.message);
  const auto view = physical_vram_view(memory);

  pdisplay::DisplayController controller;
  const auto on = psp_guest_framebuffer_configuration(pmem::kVramPhysicalBase);
  check(controller.set_guest_framebuffer(
            on, pdisplay::DisplaySetBufferSync::Immediate, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "display-on setup failed");

  auto off = psp_guest_framebuffer_configuration(0U);
  off.stride_pixels = 0U;
  off.pixel_format = static_cast<pdisplay::PixelFormat>(0U);
  check(controller.configure_guest_framebuffer(off) ==
            pdisplay::DisplayControllerStatus::Ok &&
            controller.configured_display_off(),
        "guest display-off configuration was rejected");
  check(controller.latch_configured_framebuffer(view) ==
            pdisplay::DisplayControllerStatus::Ok &&
            controller.latched_display_off() &&
            controller.scanout_latched_ppm(view).status ==
                pdisplay::DisplayControllerStatus::DisplayOff,
        "guest display-off configuration did not latch as off");

  check(controller.set_guest_framebuffer(
            on, pdisplay::DisplaySetBufferSync::Immediate, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "display-on restore failed");
  const auto visible = controller.scanout_latched_ppm(view);
  check(visible.status == pdisplay::DisplayControllerStatus::Ok,
        "display-on restore did not scan out");

  check(controller.set_guest_framebuffer(
            off, pdisplay::DisplaySetBufferSync::NextFrame, view) ==
            pdisplay::DisplayControllerStatus::Ok &&
            controller.pending_display_off(),
        "next-frame display-off request was rejected");
  check(controller.scanout_latched_ppm(view).status ==
            pdisplay::DisplayControllerStatus::Ok,
        "next-frame display-off changed visible state before boundary");
  check(controller.latch_pending_framebuffer(view) ==
            pdisplay::DisplayControllerStatus::Ok &&
            controller.scanout_latched_rgb(view).status ==
                pdisplay::DisplayControllerStatus::DisplayOff,
        "next-frame display-off did not apply at the explicit boundary");
}

void test_guest_set_buffer_sync_modes() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  const auto vram = patterned_vram();
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(pmem::kVramPhysicalBase, vram, fault),
        "test could not seed physical VRAM: " + fault.message);
  const auto view = physical_vram_view(memory);

  pdisplay::DisplayController controller;
  const auto first = psp_guest_framebuffer_configuration(pmem::kVramPhysicalBase);
  check(controller.set_guest_framebuffer(
            first, pdisplay::DisplaySetBufferSync::Immediate, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "immediate guest framebuffer set was rejected");
  check(controller.latched_framebuffer().has_value() &&
            controller.latched_framebuffer()->offset_bytes == 0U &&
            !controller.pending_framebuffer().has_value(),
        "immediate guest framebuffer did not latch atomically");
  const auto immediate_scanout = controller.scanout_latched_ppm(view);
  check(immediate_scanout.status == pdisplay::DisplayControllerStatus::Ok &&
            immediate_scanout.ppm[kPpmHeaderBytes] == 0U &&
            immediate_scanout.ppm[kPpmHeaderBytes + 1U] == 0U &&
            immediate_scanout.ppm[kPpmHeaderBytes + 2U] == 0U,
        "immediate guest framebuffer did not become visible");

  const auto second = psp_guest_framebuffer_configuration(
      pmem::kVramPhysicalBase + kFramebufferOffset);
  check(controller.set_guest_framebuffer(
            second, pdisplay::DisplaySetBufferSync::NextFrame, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "next-frame guest framebuffer set was rejected");
  check(controller.configured_framebuffer().has_value() &&
            controller.pending_framebuffer().has_value() &&
            controller.pending_framebuffer()->offset_bytes == kFramebufferOffset &&
            controller.latched_framebuffer().has_value() &&
            controller.latched_framebuffer()->offset_bytes == 0U,
        "next-frame guest framebuffer changed visible state before boundary");
  const auto before_boundary = controller.scanout_latched_ppm(view);
  check(before_boundary.status == pdisplay::DisplayControllerStatus::Ok &&
            before_boundary.ppm == immediate_scanout.ppm,
        "next-frame guest framebuffer appeared before the frame boundary");

  check(controller.latch_pending_framebuffer(view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "pending guest framebuffer did not latch at the explicit boundary");
  auto expected = psp_framebuffer_descriptor();
  expected.offset_bytes = kFramebufferOffset;
  const auto after_boundary = controller.scanout_latched_ppm(view);
  check(after_boundary.status == pdisplay::DisplayControllerStatus::Ok &&
            after_boundary.ppm == pdisplay::encode_binary_ppm(view, expected) &&
            !controller.pending_framebuffer().has_value(),
        "frame boundary did not expose the pending guest framebuffer");

  auto rgb565 = psp_guest_framebuffer_configuration(pmem::kVramPhysicalBase);
  rgb565.pixel_format = pdisplay::PixelFormat::Rgb565;
  check(controller.set_guest_framebuffer(
            rgb565, pdisplay::DisplaySetBufferSync::NextFrame, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "next-frame RGB565 guest framebuffer was rejected");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::NextFrame),
      pmem::kVramPhysicalBase, 512U, pdisplay::PixelFormat::Rgb565, false,
      "next-frame RGB565 query did not report pending format 0");
  check(controller.latch_pending_framebuffer(view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "pending RGB565 guest framebuffer did not latch");
  check(controller.scanout_latched_rgb(view).status ==
            pdisplay::DisplayControllerStatus::Ok,
        "latched RGB565 guest framebuffer did not scan out");

  auto rgb5551 = psp_guest_framebuffer_configuration(pmem::kVramPhysicalBase);
  rgb5551.pixel_format = pdisplay::PixelFormat::Rgb5551;
  check(controller.set_guest_framebuffer(
            rgb5551, pdisplay::DisplaySetBufferSync::NextFrame, view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "next-frame RGB5551 guest framebuffer was rejected");
  expect_guest_state(
      controller.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::NextFrame),
      pmem::kVramPhysicalBase, 512U, pdisplay::PixelFormat::Rgb5551, false,
      "next-frame RGB5551 query did not report pending format 1");
  check(controller.latch_pending_framebuffer(view) ==
            pdisplay::DisplayControllerStatus::Ok,
        "pending RGB5551 guest framebuffer did not latch");
  check(controller.scanout_latched_rgb(view).status ==
            pdisplay::DisplayControllerStatus::Ok,
        "latched RGB5551 guest framebuffer did not scan out");

  auto invalid = psp_guest_framebuffer_configuration(
      pmem::kVramPhysicalBase + pmem::kVramSizeBytes);
  check(controller.set_guest_framebuffer(
            invalid, pdisplay::DisplaySetBufferSync::Immediate, view) ==
            pdisplay::DisplayControllerStatus::UnsupportedFramebufferAddress,
        "swizzled immediate guest framebuffer was accepted");
  check(controller.latched_framebuffer().has_value() &&
            controller.latched_framebuffer()->offset_bytes == 0U,
        "invalid immediate guest framebuffer changed visible state");

  check(controller.set_guest_framebuffer(
            second, static_cast<pdisplay::DisplaySetBufferSync>(2U), view) ==
            pdisplay::DisplayControllerStatus::UnsupportedSetBufferSync,
        "unsupported guest set-buffer sync mode was accepted");
  check(controller.latched_framebuffer().has_value() &&
            controller.latched_framebuffer()->offset_bytes == 0U,
        "unsupported guest set-buffer sync mode changed visible state");

  check(controller.latch_pending_framebuffer(view) ==
            pdisplay::DisplayControllerStatus::NoPendingFramebuffer,
        "empty pending framebuffer latch did not fail closed");
}

void test_latched_scanout_matches_existing_encoder() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  const auto vram = patterned_vram();
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(pmem::kVramPhysicalBase, vram, fault),
        "test could not seed physical VRAM: " + fault.message);

  pdisplay::DisplayController controller;
  const auto descriptor = psp_framebuffer_descriptor();
  check(controller.scanout_latched_ppm(physical_vram_view(memory)).status ==
            pdisplay::DisplayControllerStatus::NoLatchedFramebuffer,
        "unlatched display produced a frame");
  check(controller.configure_framebuffer(descriptor) ==
            pdisplay::DisplayControllerStatus::Ok,
        "valid display descriptor was rejected");
  check(controller.latch_configured_framebuffer(physical_vram_view(memory)) ==
            pdisplay::DisplayControllerStatus::Ok,
        "valid display descriptor did not latch");

  const auto expected =
      pdisplay::encode_binary_ppm(physical_vram_view(memory), descriptor);
  const auto actual = controller.scanout_latched_ppm(physical_vram_view(memory));
  check(actual.status == pdisplay::DisplayControllerStatus::Ok &&
            actual.ppm == expected,
        "latched display scanout differs from the existing PPM encoder oracle");
}

void test_rejections_preserve_latched_state() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  const auto vram = patterned_vram();
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(pmem::kVramPhysicalBase, vram, fault),
        "test could not seed physical VRAM: " + fault.message);

  pdisplay::DisplayController controller;
  const auto good = psp_framebuffer_descriptor();
  check(controller.configure_framebuffer(good) ==
            pdisplay::DisplayControllerStatus::Ok &&
            controller.latch_configured_framebuffer(physical_vram_view(memory)) ==
                pdisplay::DisplayControllerStatus::Ok,
        "valid baseline latch failed");
  const auto baseline = controller.latched_framebuffer();
  check(baseline.has_value(), "valid baseline did not leave a latched descriptor");

  auto invalid = good;
  invalid.visible_width = pdisplay::kPspVisibleWidth - 1U;
  check(controller.configure_framebuffer(invalid) ==
            pdisplay::DisplayControllerStatus::InvalidVisibleArea,
        "invalid visible width was accepted");
  invalid = good;
  invalid.stride_pixels = pdisplay::kPspVisibleWidth - 1U;
  check(controller.configure_framebuffer(invalid) ==
            pdisplay::DisplayControllerStatus::InvalidStride,
        "short stride was accepted");
  invalid = good;
  invalid.pixel_format = static_cast<pdisplay::PixelFormat>(2U);
  check(controller.configure_framebuffer(invalid) ==
            pdisplay::DisplayControllerStatus::UnsupportedPixelFormat,
        "unsupported pixel format was accepted");
  check(controller.latched_framebuffer().has_value() &&
            controller.latched_framebuffer()->stride_pixels ==
                baseline->stride_pixels,
        "invalid configuration changed the latched descriptor");

  invalid = good;
  invalid.offset_bytes = pmem::kVramSizeBytes;
  check(controller.configure_framebuffer(invalid) ==
            pdisplay::DisplayControllerStatus::Ok,
        "range is a latch-time property, not a configuration property");
  check(controller.latch_configured_framebuffer(physical_vram_view(memory)) ==
            pdisplay::DisplayControllerStatus::FramebufferOutOfRange,
        "out-of-range framebuffer latched");
  check(controller.latched_framebuffer().has_value() &&
            controller.latched_framebuffer()->offset_bytes ==
                baseline->offset_bytes,
        "failed latch changed the previous latched descriptor");

  check(controller.scanout_latched_ppm({nullptr, 1U}).status ==
            pdisplay::DisplayControllerStatus::NullFramebuffer,
        "non-empty null framebuffer was accepted");
}

void test_dirty_cpu_vram_is_invisible_until_drain() {
  pmem::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  pcpu::CpuState main(pcpu::CoreId::Main, 0x08800000U,
                      pcpu::EntryContext::PspProcess);
  pcpu::MemoryFault fault;
  check(memory.cpu_write(main, kCachedVramAddress, 0x00563412U, 4U, fault),
        "test could not dirty cached VRAM: " + fault.message);

  pdisplay::DisplayController controller;
  check(controller.configure_framebuffer(psp_framebuffer_descriptor()) ==
            pdisplay::DisplayControllerStatus::Ok &&
            controller.latch_configured_framebuffer(physical_vram_view(memory)) ==
                pdisplay::DisplayControllerStatus::Ok,
        "display controller could not latch physical VRAM");

  auto before = controller.scanout_latched_ppm(physical_vram_view(memory));
  check(before.status == pdisplay::DisplayControllerStatus::Ok &&
            before.ppm.size() > kPpmHeaderBytes + 2U &&
            before.ppm[kPpmHeaderBytes] == 0U &&
            before.ppm[kPpmHeaderBytes + 1U] == 0U &&
            before.ppm[kPpmHeaderBytes + 2U] == 0U,
        "dirty CPU D-cache write leaked into physical display scanout");

  static_cast<void>(memory.drain_and_snapshot());
  auto after = controller.scanout_latched_ppm(physical_vram_view(memory));
  check(after.status == pdisplay::DisplayControllerStatus::Ok &&
            after.ppm[kPpmHeaderBytes] == 0x12U &&
            after.ppm[kPpmHeaderBytes + 1U] == 0x34U &&
            after.ppm[kPpmHeaderBytes + 2U] == 0x56U,
        "drained CPU VRAM write did not become visible to display scanout");
}

}  // namespace

int main() {
  try {
    test_display_mode_state_matches_setmode_evidence();
    test_guest_framebuffer_configuration_accepts_linear_aliases();
    test_guest_framebuffer_query_state_matches_setframebuf_evidence();
    test_guest_framebuffer_configuration_rejections_are_fail_closed();
    test_guest_framebuffer_off_requests();
    test_guest_set_buffer_sync_modes();
    test_latched_scanout_matches_existing_encoder();
    test_rejections_preserve_latched_state();
    test_dirty_cpu_vram_is_invisible_until_drain();
    std::cout << "display controller tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "display controller test failed: " << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
