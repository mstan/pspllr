#pragma once

#include "controller.hpp"
#include "machine_memory.hpp"

namespace psprecomp::runtime {

class RuntimeDisplaySurface final {
 public:
  [[nodiscard]] display::DisplayControllerStatus set_display_mode(
      std::uint32_t mode, std::uint32_t width,
      std::uint32_t height) noexcept;
  [[nodiscard]] display::DisplayControllerStatus set_guest_framebuffer(
      memory::MachineMemory& memory,
      const display::GuestFramebufferConfiguration& configuration,
      display::DisplaySetBufferSync sync) noexcept;
  [[nodiscard]] display::DisplayControllerStatus present_frame_boundary(
      memory::MachineMemory& memory) noexcept;
  [[nodiscard]] display::DisplayScanoutResult scanout_latched_ppm(
      const memory::MachineMemory& memory) const;
  [[nodiscard]] display::DisplayRgbFrameResult scanout_latched_rgb(
      const memory::MachineMemory& memory) const;
  [[nodiscard]] display::GuestFramebufferStateResult guest_framebuffer_state(
      display::DisplaySetBufferSync sync) const noexcept;
  [[nodiscard]] display::DisplayModeState display_mode_state() const noexcept;
  [[nodiscard]] std::uint32_t next_vcount() noexcept;

  [[nodiscard]] const display::DisplayController& controller() const noexcept {
    return controller_;
  }

 private:
  display::DisplayController controller_;
  std::uint32_t vcount_{};
};

}  // namespace psprecomp::runtime
