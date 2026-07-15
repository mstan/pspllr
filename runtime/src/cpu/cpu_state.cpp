#include "cpu_state.hpp"

namespace psprecomp::cpu {

CpuState::CpuState(const CoreId core_id, const std::uint32_t entry)
    : core(core_id), pc(entry), next_pc(entry + 4U) {}

allegrex::CpuProfile CpuState::profile() const noexcept {
  return core == CoreId::Main ? allegrex::CpuProfile::kMain
                              : allegrex::CpuProfile::kMediaEngine;
}

std::uint32_t CpuState::read_gpr(const std::uint8_t index) const noexcept {
  return index == 0U ? 0U : gpr[index & 31U];
}

void CpuState::write_gpr(const std::uint8_t index,
                         const std::uint32_t value) noexcept {
  if (index != 0U) gpr[index & 31U] = value;
  gpr[0] = 0U;
}

std::uint32_t CpuState::read_fpr(const std::uint8_t index) const noexcept {
  return cop1.fpr[index & 31U];
}

void CpuState::write_fpr(const std::uint8_t index,
                         const std::uint32_t value) noexcept {
  cop1.fpr[index & 31U] = value;
}

}  // namespace psprecomp::cpu
