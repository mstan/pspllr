#include "display_import_service.hpp"

namespace psprecomp::runtime {
namespace {

bool valid_output_pointer(memory::MachineMemory& memory,
                          const cpu::CpuState& state,
                          const std::uint32_t address) noexcept {
  if (address == 0U) return false;
  cpu::MemoryFault fault;
  std::uint32_t ignored{};
  return memory.cpu_read(state, memory::CpuReadKind::Data, address, 4U,
                         ignored, fault);
}

bool write_output(memory::MachineMemory& memory, const cpu::CpuState& state,
                  const std::uint32_t address,
                  const std::uint32_t value) noexcept {
  cpu::MemoryFault fault;
  return memory.cpu_write(state, address, value, 4U, fault);
}

DisplayImportServiceResult fail(cpu::CpuState& state,
                                const DisplayImportServiceStatus status,
                                const std::uint32_t return_value) noexcept {
  state.write_gpr(2U, return_value);
  return {status, return_value};
}

std::uint32_t set_framebuf_error(
    const display::DisplayControllerStatus status) noexcept {
  switch (status) {
    case display::DisplayControllerStatus::Ok:
      return kSceDisplayOk;
    case display::DisplayControllerStatus::UnsupportedSetBufferSync:
    case display::DisplayControllerStatus::UnsupportedPixelFormat:
      return kSceDisplayErrorInvalidSync;
    case display::DisplayControllerStatus::UnsupportedFramebufferAddress:
    case display::DisplayControllerStatus::FramebufferOutOfRange:
    case display::DisplayControllerStatus::FramebufferExtentOverflow:
    case display::DisplayControllerStatus::NullFramebuffer:
      return kSceDisplayErrorInvalidAddress;
    case display::DisplayControllerStatus::InvalidStride:
    case display::DisplayControllerStatus::InvalidVisibleArea:
      return kSceDisplayErrorInvalidSize;
    default:
      return kSceDisplayErrorInvalidAddress;
  }
}

DisplayImportServiceResult service_set_framebuf(
    cpu::CpuState& state, memory::MachineMemory& memory,
    RuntimeDisplaySurface& display) noexcept {
  const auto sync = state.read_gpr(7U);
  if (sync != 0U && sync != 1U) {
    return fail(state, DisplayImportServiceStatus::InvalidSync,
                kSceDisplayErrorInvalidSync);
  }

  display::GuestFramebufferConfiguration request;
  request.framebuffer_address = state.read_gpr(4U);
  request.stride_pixels = state.read_gpr(5U);
  request.pixel_format =
      static_cast<display::PixelFormat>(state.read_gpr(6U));
  if (sync == 0U && request.framebuffer_address != 0U &&
      request.pixel_format != display::PixelFormat::Abgr8888) {
    const auto immediate = display.guest_framebuffer_state(
        display::DisplaySetBufferSync::Immediate);
    if (immediate.status != display::DisplayControllerStatus::Ok ||
        !immediate.state.has_value() || immediate.state->display_off ||
        immediate.state->pixel_format != request.pixel_format) {
      return fail(state,
                  DisplayImportServiceStatus::InvalidFramebufferRequest,
                  kSceDisplayErrorInvalidSync);
    }
  }
  const auto set_status = display.set_guest_framebuffer(
      memory, request,
      sync == 0U ? display::DisplaySetBufferSync::Immediate
                 : display::DisplaySetBufferSync::NextFrame);
  if (set_status != display::DisplayControllerStatus::Ok) {
    return fail(state, DisplayImportServiceStatus::InvalidFramebufferRequest,
                set_framebuf_error(set_status));
  }

  state.write_gpr(2U, kSceDisplayOk);
  return {DisplayImportServiceStatus::Handled, kSceDisplayOk};
}

DisplayImportServiceResult service_set_mode(
    cpu::CpuState& state, RuntimeDisplaySurface& display) noexcept {
  const auto status = display.set_display_mode(
      state.read_gpr(4U), state.read_gpr(5U), state.read_gpr(6U));
  if (status != display::DisplayControllerStatus::Ok) {
    return fail(state, DisplayImportServiceStatus::InvalidDisplayMode,
                kSceDisplayErrorInvalidSize);
  }
  state.write_gpr(2U, kSceDisplayOk);
  return {DisplayImportServiceStatus::Handled, kSceDisplayOk};
}

DisplayImportServiceResult service_get_mode(
    cpu::CpuState& state, memory::MachineMemory& memory,
    RuntimeDisplaySurface& display) noexcept {
  const auto mode_pointer = state.read_gpr(4U);
  const auto width_pointer = state.read_gpr(5U);
  const auto height_pointer = state.read_gpr(6U);
  if (!valid_output_pointer(memory, state, mode_pointer) ||
      !valid_output_pointer(memory, state, width_pointer) ||
      !valid_output_pointer(memory, state, height_pointer)) {
    return fail(state, DisplayImportServiceStatus::InvalidOutputPointer,
                kSceDisplayErrorInvalidAddress);
  }

  const auto value = display.display_mode_state();
  if (!write_output(memory, state, mode_pointer, value.mode) ||
      !write_output(memory, state, width_pointer, value.width) ||
      !write_output(memory, state, height_pointer, value.height)) {
    return fail(state, DisplayImportServiceStatus::InvalidOutputPointer,
                kSceDisplayErrorInvalidAddress);
  }
  state.write_gpr(2U, kSceDisplayOk);
  return {DisplayImportServiceStatus::Handled, kSceDisplayOk};
}

DisplayImportServiceResult service_wait_vblank_start(
    cpu::CpuState& state, memory::MachineMemory& memory,
    RuntimeDisplaySurface& display) noexcept {
  const auto status = display.present_frame_boundary(memory);
  if (status != display::DisplayControllerStatus::Ok &&
      status != display::DisplayControllerStatus::NoPendingFramebuffer) {
    return fail(state, DisplayImportServiceStatus::InvalidFramebufferRequest,
                set_framebuf_error(status));
  }
  state.write_gpr(2U, kSceDisplayOk);
  return {DisplayImportServiceStatus::Handled, kSceDisplayOk};
}

}  // namespace

bool display_import_supported(const DisplayImportCall& call) noexcept {
  return call.library == "sceDisplay" &&
         (call.nid == kSceDisplaySetModeNid ||
          call.nid == kSceDisplayGetModeNid ||
          call.nid == kSceDisplayGetVcountNid ||
          call.nid == kSceDisplaySetFrameBufNid ||
          call.nid == kSceDisplayGetFrameBufNid ||
          call.nid == kSceDisplayWaitVblankStartNid);
}

DisplayImportServiceResult service_display_import(
    const DisplayImportCall& call, cpu::CpuState& state,
    memory::MachineMemory& memory, RuntimeDisplaySurface& display) noexcept {
  if (!display_import_supported(call)) {
    return fail(state, DisplayImportServiceStatus::UnsupportedImport,
                kSceDisplayErrorUnsupportedImport);
  }
  if (call.nid == kSceDisplaySetFrameBufNid) {
    return service_set_framebuf(state, memory, display);
  }
  if (call.nid == kSceDisplaySetModeNid) {
    return service_set_mode(state, display);
  }
  if (call.nid == kSceDisplayGetModeNid) {
    return service_get_mode(state, memory, display);
  }
  if (call.nid == kSceDisplayWaitVblankStartNid) {
    return service_wait_vblank_start(state, memory, display);
  }
  if (call.nid == kSceDisplayGetVcountNid) {
    const auto vcount = display.next_vcount();
    state.write_gpr(2U, vcount);
    return {DisplayImportServiceStatus::Handled, vcount};
  }

  const auto sync = state.read_gpr(7U);
  if (sync != 0U && sync != 1U) {
    return fail(state, DisplayImportServiceStatus::InvalidSync,
                kSceDisplayErrorInvalidSync);
  }
  const auto query_sync = sync == 0U ? display::DisplaySetBufferSync::Immediate
                                    : display::DisplaySetBufferSync::NextFrame;
  const auto framebuffer = display.guest_framebuffer_state(query_sync);
  if (framebuffer.status != display::DisplayControllerStatus::Ok ||
      !framebuffer.state.has_value()) {
    return fail(state, DisplayImportServiceStatus::NoFramebufferState,
                kSceDisplayErrorInvalidAddress);
  }

  const auto top_address_pointer = state.read_gpr(4U);
  const auto stride_pointer = state.read_gpr(5U);
  const auto pixel_format_pointer = state.read_gpr(6U);
  if (!valid_output_pointer(memory, state, top_address_pointer) ||
      !valid_output_pointer(memory, state, stride_pointer) ||
      !valid_output_pointer(memory, state, pixel_format_pointer)) {
    return fail(state, DisplayImportServiceStatus::InvalidOutputPointer,
                kSceDisplayErrorInvalidAddress);
  }

  const auto& value = *framebuffer.state;
  if (!write_output(memory, state, top_address_pointer,
                    value.framebuffer_address) ||
      !write_output(memory, state, stride_pointer, value.stride_pixels) ||
      !write_output(memory, state, pixel_format_pointer,
                    static_cast<std::uint32_t>(value.pixel_format))) {
    return fail(state, DisplayImportServiceStatus::InvalidOutputPointer,
                kSceDisplayErrorInvalidAddress);
  }

  state.write_gpr(2U, kSceDisplayOk);
  return {DisplayImportServiceStatus::Handled, kSceDisplayOk};
}

}  // namespace psprecomp::runtime
