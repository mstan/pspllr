#include "cpu_state.hpp"

namespace psprecomp::cpu {

CpuState::CpuState(const CoreId core_id, const std::uint32_t entry,
                   const EntryContext entry_context)
    : core(core_id), pc(entry), next_pc(entry + 4U) {
  // The locked PSP hardware oracle is process entry, not CPU reset.
  if (core_id == CoreId::Main &&
      entry_context == EntryContext::PspProcess) {
    cop1.fcr31 = 0x00000e00U;
  }
}

allegrex::CpuProfile CpuState::profile() const noexcept {
  return core == CoreId::Main ? allegrex::CpuProfile::kMain
                              : allegrex::CpuProfile::kMediaEngine;
}

std::optional<PrivilegeMode> CpuState::effective_privilege() const noexcept {
  constexpr std::uint32_t kExceptionOrErrorLevel = 3U << 1U;
  constexpr std::uint32_t kKsuMask = 3U << 3U;
  if ((cop0.status & kExceptionOrErrorLevel) != 0U) {
    return PrivilegeMode::Kernel;
  }
  const auto ksu = (cop0.status & kKsuMask) >> 3U;
  if (ksu == 0U) return PrivilegeMode::Kernel;
  if (ksu == 2U) return PrivilegeMode::User;
  return std::nullopt;
}

void CpuState::set_base_privilege(const PrivilegeMode mode) noexcept {
  constexpr std::uint32_t kKsuMask = 3U << 3U;
  constexpr std::uint32_t kUserKsu = 2U << 3U;
  cop0.status &= ~kKsuMask;
  if (mode == PrivilegeMode::User) cop0.status |= kUserKsu;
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

std::uint32_t CpuState::read_vpr(const std::uint8_t index) const noexcept {
  return vfpu.vpr[index & 127U];
}

bool CpuState::vpr_is_valid(const std::uint8_t index) const noexcept {
  return vfpu.valid[index & 127U];
}

void CpuState::write_vpr(const std::uint8_t index,
                         const std::uint32_t value) noexcept {
  const auto scalar = static_cast<std::uint8_t>(index & 127U);
  vfpu.vpr[scalar] = value;
  vfpu.valid[scalar] = true;
}

}  // namespace psprecomp::cpu
