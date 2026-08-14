#include "display_import_service.hpp"
#include "profile.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

namespace pcpu = psprecomp::cpu;
namespace pdisplay = psprecomp::display;
namespace pmem = psprecomp::memory;
namespace pruntime = psprecomp::runtime;

constexpr std::uint32_t kTopAddressPointer = 0x08810000U;
constexpr std::uint32_t kStridePointer = 0x08810004U;
constexpr std::uint32_t kPixelFormatPointer = 0x08810008U;
constexpr std::uint32_t kFramebufferOffset = 0x1000U;
constexpr std::uint32_t kSentinel = 0xa5a5a5a5U;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

pmem::MachineMemory make_memory() {
  return pmem::MachineMemory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
}

pcpu::CpuState make_state(const std::uint32_t sync = 0U) {
  pcpu::CpuState state(pcpu::CoreId::Main, 0x08804000U,
                       pcpu::EntryContext::PspProcess);
  state.write_gpr(4U, kTopAddressPointer);
  state.write_gpr(5U, kStridePointer);
  state.write_gpr(6U, kPixelFormatPointer);
  state.write_gpr(7U, sync);
  return state;
}

pdisplay::GuestFramebufferConfiguration framebuffer_request(
    const std::uint32_t address) {
  pdisplay::GuestFramebufferConfiguration request;
  request.framebuffer_address = address;
  request.stride_pixels = 512U;
  return request;
}

void write_word(pmem::MachineMemory& memory, const pcpu::CpuState& state,
                const std::uint32_t address, const std::uint32_t value) {
  pcpu::MemoryFault fault;
  check(memory.cpu_write(state, address, value, 4U, fault),
        "test could not write guest output word: " + fault.message);
}

std::uint32_t read_word(pmem::MachineMemory& memory,
                        const pcpu::CpuState& state,
                        const std::uint32_t address) {
  pcpu::MemoryFault fault;
  std::uint32_t value{};
  check(memory.cpu_read(state, pmem::CpuReadKind::Data, address, 4U, value,
                        fault),
        "test could not read guest output word: " + fault.message);
  return value;
}

void seed_outputs(pmem::MachineMemory& memory, const pcpu::CpuState& state) {
  write_word(memory, state, kTopAddressPointer, kSentinel);
  write_word(memory, state, kStridePointer, kSentinel);
  write_word(memory, state, kPixelFormatPointer, kSentinel);
}

void expect_outputs(pmem::MachineMemory& memory, const pcpu::CpuState& state,
                    const std::uint32_t address,
                    const std::uint32_t stride,
                    const std::uint32_t pixel_format,
                    const char* const message) {
  check(read_word(memory, state, kTopAddressPointer) == address &&
            read_word(memory, state, kStridePointer) == stride &&
            read_word(memory, state, kPixelFormatPointer) == pixel_format,
        message);
}

pruntime::DisplayImportCall get_framebuf_call() {
  return {"sceDisplay", pruntime::kSceDisplayGetFrameBufNid};
}

pruntime::DisplayImportCall set_framebuf_call() {
  return {"sceDisplay", pruntime::kSceDisplaySetFrameBufNid};
}

pruntime::DisplayImportCall get_mode_call() {
  return {"sceDisplay", pruntime::kSceDisplayGetModeNid};
}

pruntime::DisplayImportCall set_mode_call() {
  return {"sceDisplay", pruntime::kSceDisplaySetModeNid};
}

pruntime::DisplayImportCall wait_vblank_start_call() {
  return {"sceDisplay", pruntime::kSceDisplayWaitVblankStartNid};
}

pruntime::DisplayImportCall get_vcount_call() {
  return {"sceDisplay", pruntime::kSceDisplayGetVcountNid};
}

void configure_set_framebuf_state(pcpu::CpuState& state,
                                  const std::uint32_t address,
                                  const std::uint32_t stride,
                                  const std::uint32_t pixel_format,
                                  const std::uint32_t sync) {
  state.write_gpr(4U, address);
  state.write_gpr(5U, stride);
  state.write_gpr(6U, pixel_format);
  state.write_gpr(7U, sync);
}

void test_display_mode_imports() {
  check(pruntime::display_import_supported(set_framebuf_call()) &&
            pruntime::display_import_supported(get_framebuf_call()) &&
            pruntime::display_import_supported(set_mode_call()) &&
            pruntime::display_import_supported(get_mode_call()) &&
            pruntime::display_import_supported(get_vcount_call()) &&
            pruntime::display_import_supported(wait_vblank_start_call()) &&
            !pruntime::display_import_supported({"ThreadManForUser",
                                                 pruntime::kSceDisplayGetFrameBufNid}),
        "display import support predicate drifted");

  auto memory = make_memory();
  pruntime::RuntimeDisplaySurface display;

  auto set_mode = make_state();
  set_mode.write_gpr(4U, 0U);
  set_mode.write_gpr(5U, pdisplay::kPspVisibleWidth);
  set_mode.write_gpr(6U, pdisplay::kPspVisibleHeight);
  const auto set_result = pruntime::service_display_import(
      set_mode_call(), set_mode, memory, display);
  auto mode = display.display_mode_state();
  check(set_result.status == pruntime::DisplayImportServiceStatus::Handled &&
            set_mode.read_gpr(2U) == pruntime::kSceDisplayOk &&
            mode.mode == 0U && mode.width == pdisplay::kPspVisibleWidth &&
            mode.height == pdisplay::kPspVisibleHeight,
        "sceDisplaySetMode did not update runtime display mode");

  auto get_mode = make_state();
  seed_outputs(memory, get_mode);
  const auto get_result = pruntime::service_display_import(
      get_mode_call(), get_mode, memory, display);
  check(get_result.status == pruntime::DisplayImportServiceStatus::Handled &&
            get_mode.read_gpr(2U) == pruntime::kSceDisplayOk,
        "sceDisplayGetMode failed");
  expect_outputs(memory, get_mode, 0U, pdisplay::kPspVisibleWidth,
                 pdisplay::kPspVisibleHeight,
                 "sceDisplayGetMode did not write mode outputs");

  auto invalid_mode = make_state();
  invalid_mode.write_gpr(4U, 1U);
  invalid_mode.write_gpr(5U, pdisplay::kPspVisibleWidth);
  invalid_mode.write_gpr(6U, pdisplay::kPspVisibleHeight);
  const auto invalid_result = pruntime::service_display_import(
      set_mode_call(), invalid_mode, memory, display);
  mode = display.display_mode_state();
  check(invalid_result.status ==
            pruntime::DisplayImportServiceStatus::InvalidDisplayMode &&
            invalid_mode.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize &&
            mode.mode == 0U && mode.width == pdisplay::kPspVisibleWidth &&
            mode.height == pdisplay::kPspVisibleHeight,
        "invalid sceDisplaySetMode was accepted or changed state");

  auto first_vcount = make_state();
  const auto first_vcount_result = pruntime::service_display_import(
      get_vcount_call(), first_vcount, memory, display);
  auto second_vcount = make_state();
  const auto second_vcount_result = pruntime::service_display_import(
      get_vcount_call(), second_vcount, memory, display);
  check(first_vcount_result.status ==
            pruntime::DisplayImportServiceStatus::Handled &&
            second_vcount_result.status ==
                pruntime::DisplayImportServiceStatus::Handled &&
            first_vcount.read_gpr(2U) == 0U &&
            second_vcount.read_gpr(2U) == 1U,
        "sceDisplayGetVcount did not report monotonic progress");

  auto bad_pointer = make_state();
  seed_outputs(memory, bad_pointer);
  bad_pointer.write_gpr(6U, 0x00100000U);
  const auto bad_pointer_result = pruntime::service_display_import(
      get_mode_call(), bad_pointer, memory, display);
  check(bad_pointer_result.status ==
            pruntime::DisplayImportServiceStatus::InvalidOutputPointer &&
            bad_pointer.read_gpr(2U) ==
                pruntime::kSceDisplayErrorInvalidAddress,
        "sceDisplayGetMode accepted an invalid output pointer");
  bad_pointer.write_gpr(6U, kPixelFormatPointer);
  expect_outputs(memory, bad_pointer, kSentinel, kSentinel, kSentinel,
                 "invalid GetMode output pointer changed outputs");
}

void test_set_framebuf_immediate_and_pending_requests() {
  check(pruntime::display_import_supported(set_framebuf_call()) &&
            pruntime::display_import_supported(get_framebuf_call()) &&
            pruntime::display_import_supported(set_mode_call()) &&
            pruntime::display_import_supported(get_mode_call()) &&
            pruntime::display_import_supported(get_vcount_call()) &&
            pruntime::display_import_supported(wait_vblank_start_call()) &&
            !pruntime::display_import_supported({"ThreadManForUser",
                                                 pruntime::kSceDisplayGetFrameBufNid}),
        "display import support predicate drifted");

  auto memory = make_memory();
  pruntime::RuntimeDisplaySurface display;

  auto immediate = make_state();
  configure_set_framebuf_state(immediate, pmem::kVramPhysicalBase, 512U, 3U,
                               0U);
  const auto immediate_result = pruntime::service_display_import(
      set_framebuf_call(), immediate, memory, display);
  check(immediate_result.status ==
            pruntime::DisplayImportServiceStatus::Handled &&
            immediate.read_gpr(2U) == pruntime::kSceDisplayOk &&
            display.controller().latched_framebuffer().has_value() &&
            display.controller().latched_framebuffer()->offset_bytes == 0U,
        "sceDisplaySetFrameBuf immediate request did not latch");
  auto visible = make_state(0U);
  seed_outputs(memory, visible);
  check(pruntime::service_display_import(get_framebuf_call(), visible, memory,
                                         display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf after immediate set failed");
  expect_outputs(memory, visible, pmem::kVramPhysicalBase, 512U, 3U,
                 "immediate SetFrameBuf did not update query state");

  auto pending = make_state();
  configure_set_framebuf_state(
      pending, pmem::kVramPhysicalBase + kFramebufferOffset, 512U, 3U, 1U);
  const auto pending_result = pruntime::service_display_import(
      set_framebuf_call(), pending, memory, display);
  check(pending_result.status == pruntime::DisplayImportServiceStatus::Handled &&
            pending.read_gpr(2U) == pruntime::kSceDisplayOk &&
            display.controller().pending_framebuffer().has_value() &&
            display.controller().latched_framebuffer()->offset_bytes == 0U,
        "sceDisplaySetFrameBuf pending request changed visible state early");
  auto pending_query = make_state(1U);
  seed_outputs(memory, pending_query);
  check(pruntime::service_display_import(get_framebuf_call(), pending_query,
                                         memory, display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf pending query after SetFrameBuf failed");
  expect_outputs(memory, pending_query,
                 pmem::kVramPhysicalBase + kFramebufferOffset, 512U, 3U,
                 "pending SetFrameBuf did not update pending query state");
  auto wait_vblank = make_state();
  const auto wait_vblank_result = pruntime::service_display_import(
      wait_vblank_start_call(), wait_vblank, memory, display);
  check(wait_vblank_result.status ==
            pruntime::DisplayImportServiceStatus::Handled &&
            wait_vblank.read_gpr(2U) == pruntime::kSceDisplayOk &&
            !display.controller().pending_framebuffer().has_value() &&
            display.controller().latched_framebuffer().has_value() &&
            display.controller().latched_framebuffer()->offset_bytes ==
                kFramebufferOffset,
        "sceDisplayWaitVblankStart did not present pending framebuffer");
  auto post_wait_query = make_state(0U);
  seed_outputs(memory, post_wait_query);
  check(pruntime::service_display_import(get_framebuf_call(), post_wait_query,
                                         memory, display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf after WaitVblankStart failed");
  expect_outputs(memory, post_wait_query,
                 pmem::kVramPhysicalBase + kFramebufferOffset, 512U, 3U,
                 "WaitVblankStart did not promote pending query state");

  auto idle_wait = make_state();
  const auto idle_wait_result = pruntime::service_display_import(
      wait_vblank_start_call(), idle_wait, memory, display);
  check(idle_wait_result.status ==
            pruntime::DisplayImportServiceStatus::Handled &&
            idle_wait.read_gpr(2U) == pruntime::kSceDisplayOk,
        "sceDisplayWaitVblankStart without pending state failed");

  auto pending_565 = make_state();
  configure_set_framebuf_state(pending_565, pmem::kVramPhysicalBase, 512U, 0U,
                               1U);
  const auto pending_565_result = pruntime::service_display_import(
      set_framebuf_call(), pending_565, memory, display);
  check(pending_565_result.status ==
            pruntime::DisplayImportServiceStatus::Handled &&
            pending_565.read_gpr(2U) == pruntime::kSceDisplayOk,
        "sceDisplaySetFrameBuf pending RGB565 request was rejected");
  auto pending_565_query = make_state(1U);
  seed_outputs(memory, pending_565_query);
  check(pruntime::service_display_import(get_framebuf_call(), pending_565_query,
                                         memory, display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf pending RGB565 query failed");
  expect_outputs(memory, pending_565_query, pmem::kVramPhysicalBase, 512U, 0U,
                 "pending RGB565 SetFrameBuf did not update pending query state");

  check(display.present_frame_boundary(memory) ==
            pdisplay::DisplayControllerStatus::Ok,
        "pending SetFrameBuf did not present");
  auto after_present = make_state(0U);
  seed_outputs(memory, after_present);
  check(pruntime::service_display_import(get_framebuf_call(), after_present,
                                         memory, display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf after SetFrameBuf present failed");
  expect_outputs(memory, after_present,
                 pmem::kVramPhysicalBase, 512U, 0U,
                 "presented SetFrameBuf did not become visible query state");
}

void test_set_framebuf_preserves_alias_and_display_off() {
  auto memory = make_memory();
  pruntime::RuntimeDisplaySurface display;
  auto alias = make_state();
  const auto alias_address =
      (pmem::kVramPhysicalBase + kFramebufferOffset) | 0x40000000U;
  configure_set_framebuf_state(alias, alias_address, 512U, 3U, 0U);
  check(pruntime::service_display_import(set_framebuf_call(), alias, memory,
                                         display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplaySetFrameBuf alias request failed");
  auto alias_query = make_state(0U);
  seed_outputs(memory, alias_query);
  check(pruntime::service_display_import(get_framebuf_call(), alias_query,
                                         memory, display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf alias query after SetFrameBuf failed");
  expect_outputs(memory, alias_query, alias_address, 512U, 3U,
                 "SetFrameBuf did not preserve accepted guest alias");

  auto off = make_state();
  configure_set_framebuf_state(off, 0U, 0U, 0U, 0U);
  check(pruntime::service_display_import(set_framebuf_call(), off, memory,
                                         display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplaySetFrameBuf display-off request failed");
  auto off_query = make_state(0U);
  seed_outputs(memory, off_query);
  check(pruntime::service_display_import(get_framebuf_call(), off_query,
                                         memory, display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf display-off query after SetFrameBuf failed");
  expect_outputs(memory, off_query, 0U, 0U, 0U,
                 "SetFrameBuf display-off request did not update query state");
}

void test_set_framebuf_failures_preserve_state() {
  auto memory = make_memory();
  pruntime::RuntimeDisplaySurface display;
  auto baseline = make_state();
  configure_set_framebuf_state(baseline, pmem::kVramPhysicalBase, 512U, 3U,
                               0U);
  check(pruntime::service_display_import(set_framebuf_call(), baseline, memory,
                                         display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplaySetFrameBuf baseline setup failed");

  const auto expect_rejection =
      [&](const std::uint32_t address, const std::uint32_t stride,
          const std::uint32_t format, const std::uint32_t sync,
          const std::uint32_t expected_return,
          const char* const message) {
        auto state = make_state();
        configure_set_framebuf_state(state, address, stride, format, sync);
        const auto result = pruntime::service_display_import(
            set_framebuf_call(), state, memory, display);
        check(result.status ==
                  pruntime::DisplayImportServiceStatus::
                      InvalidFramebufferRequest ||
                  result.status == pruntime::DisplayImportServiceStatus::InvalidSync,
              message);
        check(state.read_gpr(2U) == expected_return, message);
        auto query = make_state(0U);
        seed_outputs(memory, query);
        check(pruntime::service_display_import(get_framebuf_call(), query,
                                               memory, display)
                  .status == pruntime::DisplayImportServiceStatus::Handled,
              "query after rejected SetFrameBuf failed");
        expect_outputs(memory, query, pmem::kVramPhysicalBase, 512U, 3U,
                       "rejected SetFrameBuf changed visible query state");
      };

  expect_rejection(pmem::kVramPhysicalBase, 512U, 3U, 2U,
                   pruntime::kSceDisplayErrorInvalidSync,
                   "invalid SetFrameBuf sync was accepted");
  expect_rejection(pmem::kMainRamPhysicalBase, 512U, 3U, 0U,
                   pruntime::kSceDisplayErrorInvalidAddress,
                   "non-VRAM SetFrameBuf address was accepted");
  expect_rejection(pmem::kVramPhysicalBase, pdisplay::kPspVisibleWidth - 1U,
                   3U, 0U, pruntime::kSceDisplayErrorInvalidSize,
                   "short SetFrameBuf stride was accepted");
  expect_rejection(pmem::kVramPhysicalBase, 512U, 0U, 0U,
                   pruntime::kSceDisplayErrorInvalidSync,
                   "unsupported SetFrameBuf format was accepted");
  expect_rejection(pmem::kVramPhysicalBase + pmem::kVramSizeBytes - 4U, 512U,
                   3U, 0U, pruntime::kSceDisplayErrorInvalidAddress,
                   "out-of-range SetFrameBuf extent was accepted");
}

void test_get_framebuf_reports_immediate_and_pending_state() {
  auto memory = make_memory();
  pruntime::RuntimeDisplaySurface display;
  const auto first = framebuffer_request(pmem::kVramPhysicalBase);
  check(display.set_guest_framebuffer(
            memory, first, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "test could not seed immediate display framebuffer");
  const auto second =
      framebuffer_request(pmem::kVramPhysicalBase + kFramebufferOffset);
  check(display.set_guest_framebuffer(
            memory, second, pdisplay::DisplaySetBufferSync::NextFrame) ==
            pdisplay::DisplayControllerStatus::Ok,
        "test could not seed pending display framebuffer");

  auto immediate = make_state(0U);
  seed_outputs(memory, immediate);
  const auto immediate_result = pruntime::service_display_import(
      get_framebuf_call(), immediate, memory, display);
  check(immediate_result.status ==
            pruntime::DisplayImportServiceStatus::Handled &&
            immediate.read_gpr(2U) == pruntime::kSceDisplayOk,
        "sceDisplayGetFrameBuf immediate query failed");
  expect_outputs(memory, immediate, pmem::kVramPhysicalBase, 512U, 3U,
                 "sceDisplayGetFrameBuf did not write immediate state");

  auto pending = make_state(1U);
  seed_outputs(memory, pending);
  const auto pending_result = pruntime::service_display_import(
      get_framebuf_call(), pending, memory, display);
  check(pending_result.status ==
            pruntime::DisplayImportServiceStatus::Handled &&
            pending.read_gpr(2U) == pruntime::kSceDisplayOk,
        "sceDisplayGetFrameBuf pending query failed");
  expect_outputs(memory, pending, pmem::kVramPhysicalBase + kFramebufferOffset,
                 512U, 3U,
                 "sceDisplayGetFrameBuf did not write pending state");
}

void test_get_framebuf_preserves_alias_and_reports_display_off() {
  auto memory = make_memory();
  pruntime::RuntimeDisplaySurface display;
  const auto uncached =
      framebuffer_request((pmem::kVramPhysicalBase + kFramebufferOffset) |
                          0x40000000U);
  check(display.set_guest_framebuffer(
            memory, uncached, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "test could not seed uncached alias framebuffer");

  auto alias_state = make_state(0U);
  seed_outputs(memory, alias_state);
  check(pruntime::service_display_import(get_framebuf_call(), alias_state,
                                         memory, display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf alias query failed");
  expect_outputs(memory, alias_state,
                 (pmem::kVramPhysicalBase + kFramebufferOffset) |
                     0x40000000U,
                 512U, 3U,
                 "sceDisplayGetFrameBuf did not preserve guest address alias");

  auto off = framebuffer_request(0U);
  off.stride_pixels = 0U;
  off.pixel_format = static_cast<pdisplay::PixelFormat>(0U);
  check(display.set_guest_framebuffer(
            memory, off, pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "test could not seed display-off framebuffer state");
  auto off_state = make_state(0U);
  seed_outputs(memory, off_state);
  check(pruntime::service_display_import(get_framebuf_call(), off_state,
                                         memory, display)
            .status == pruntime::DisplayImportServiceStatus::Handled,
        "sceDisplayGetFrameBuf display-off query failed");
  expect_outputs(memory, off_state, 0U, 0U, 0U,
                 "sceDisplayGetFrameBuf did not report display-off state");
}

void test_get_framebuf_failures_preserve_guest_outputs() {
  auto memory = make_memory();
  pruntime::RuntimeDisplaySurface display;
  check(display.set_guest_framebuffer(
            memory, framebuffer_request(pmem::kVramPhysicalBase),
            pdisplay::DisplaySetBufferSync::Immediate) ==
            pdisplay::DisplayControllerStatus::Ok,
        "test could not seed fail-closed framebuffer state");

  auto invalid_sync = make_state(2U);
  seed_outputs(memory, invalid_sync);
  const auto invalid_sync_result = pruntime::service_display_import(
      get_framebuf_call(), invalid_sync, memory, display);
  check(invalid_sync_result.status ==
            pruntime::DisplayImportServiceStatus::InvalidSync &&
            invalid_sync.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync,
        "sceDisplayGetFrameBuf accepted invalid sync");
  expect_outputs(memory, invalid_sync, kSentinel, kSentinel, kSentinel,
                 "invalid sync changed guest output pointers");

  auto unknown = make_state(0U);
  seed_outputs(memory, unknown);
  const auto unknown_result = pruntime::service_display_import(
      {"sceDisplay", 0x11111111U}, unknown, memory, display);
  check(unknown_result.status ==
            pruntime::DisplayImportServiceStatus::UnsupportedImport &&
            unknown.read_gpr(2U) ==
                pruntime::kSceDisplayErrorUnsupportedImport,
        "unknown display import was handled");
  expect_outputs(memory, unknown, kSentinel, kSentinel, kSentinel,
                 "unknown import changed guest output pointers");

  auto bad_pointer = make_state(0U);
  seed_outputs(memory, bad_pointer);
  bad_pointer.write_gpr(6U, 0x00100000U);
  const auto bad_pointer_result = pruntime::service_display_import(
      get_framebuf_call(), bad_pointer, memory, display);
  check(bad_pointer_result.status ==
            pruntime::DisplayImportServiceStatus::InvalidOutputPointer &&
            bad_pointer.read_gpr(2U) ==
                pruntime::kSceDisplayErrorInvalidAddress,
        "invalid output pointer was accepted");
  bad_pointer.write_gpr(6U, kPixelFormatPointer);
  expect_outputs(memory, bad_pointer, kSentinel, kSentinel, kSentinel,
                 "invalid output pointer changed guest outputs before failure");
}

}  // namespace

int main() {
  try {
    test_display_mode_imports();
    test_set_framebuf_immediate_and_pending_requests();
    test_set_framebuf_preserves_alias_and_display_off();
    test_set_framebuf_failures_preserve_state();
    test_get_framebuf_reports_immediate_and_pending_state();
    test_get_framebuf_preserves_alias_and_reports_display_off();
    test_get_framebuf_failures_preserve_guest_outputs();
    std::cout << "display import service tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& error) {
    std::cerr << "display import service test failed: " << error.what()
              << '\n';
    return EXIT_FAILURE;
  }
}
