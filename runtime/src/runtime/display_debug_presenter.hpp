#pragma once

#include "display_surface.hpp"

#include <cstdint>
#include <vector>

namespace psprecomp::runtime {

struct RuntimeDisplayDebugFrame final {
  display::DisplayControllerStatus status{
      display::DisplayControllerStatus::NoLatchedFramebuffer};
  std::uint32_t width{};
  std::uint32_t height{};
  std::vector<std::uint8_t> bmp;
};

[[nodiscard]] RuntimeDisplayDebugFrame present_latched_bmp(
    const RuntimeDisplaySurface& surface, const memory::MachineMemory& memory);

}  // namespace psprecomp::runtime
