#include "display_surface.hpp"

namespace psprecomp::runtime {
namespace {

display::ByteView physical_vram_view(const memory::MachineMemory& memory) noexcept {
  const auto& vram = memory.physical_vram();
  return {vram.data(), vram.size()};
}

}  // namespace

display::DisplayControllerStatus RuntimeDisplaySurface::set_display_mode(
    const std::uint32_t mode, const std::uint32_t width,
    const std::uint32_t height) noexcept {
  return controller_.set_display_mode(mode, width, height);
}

display::DisplayControllerStatus RuntimeDisplaySurface::set_guest_framebuffer(
    memory::MachineMemory& memory,
    const display::GuestFramebufferConfiguration& configuration,
    const display::DisplaySetBufferSync sync) noexcept {
  return controller_.set_guest_framebuffer(configuration, sync,
                                           physical_vram_view(memory));
}

display::DisplayControllerStatus RuntimeDisplaySurface::present_frame_boundary(
    memory::MachineMemory& memory) noexcept {
  ++vcount_;
  return controller_.latch_pending_framebuffer(physical_vram_view(memory));
}

display::DisplayScanoutResult RuntimeDisplaySurface::scanout_latched_ppm(
    const memory::MachineMemory& memory) const {
  return controller_.scanout_latched_ppm(physical_vram_view(memory));
}

display::DisplayRgbFrameResult RuntimeDisplaySurface::scanout_latched_rgb(
    const memory::MachineMemory& memory) const {
  return controller_.scanout_latched_rgb(physical_vram_view(memory));
}

display::GuestFramebufferStateResult RuntimeDisplaySurface::guest_framebuffer_state(
    const display::DisplaySetBufferSync sync) const noexcept {
  return controller_.guest_framebuffer_state(sync);
}

display::DisplayModeState RuntimeDisplaySurface::display_mode_state() const noexcept {
  return controller_.display_mode_state();
}

std::uint32_t RuntimeDisplaySurface::next_vcount() noexcept {
  return vcount_++;
}

}  // namespace psprecomp::runtime
