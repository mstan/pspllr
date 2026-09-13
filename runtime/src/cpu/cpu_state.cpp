#include "cpu_state.hpp"

namespace psprecomp::cpu {
namespace {

bool same_provenance(const ExecutionProvenance& left,
                     const ExecutionProvenance& right) noexcept {
  return left.module == right.module && left.segment == right.segment &&
         left.edge == right.edge &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch;
}

bool same_diagnostic(const allegrex::Diagnostic& left,
                     const allegrex::Diagnostic& right) noexcept {
  return left.status == right.status && left.pc == right.pc &&
         left.raw_word == right.raw_word && left.profile == right.profile &&
         left.module == right.module && left.segment == right.segment &&
         left.edge_provenance == right.edge_provenance &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch &&
         left.message == right.message;
}

bool same_fault(const CpuFault& left, const CpuFault& right) noexcept {
  return left.kind == right.kind && left.pc == right.pc &&
         left.address == right.address && left.raw_word == right.raw_word &&
         same_diagnostic(left.decode, right.decode) &&
         left.message == right.message;
}

bool same_prefix(const VfpuState::Prefix& left,
                 const VfpuState::Prefix& right) noexcept {
  return left.raw == right.raw && left.valid == right.valid &&
         left.pending == right.pending;
}

}  // namespace

bool cop0_count_compare_profile_enabled(const Cop0State& cop0) noexcept {
  return cop0.count_compare_profile ==
         Cop0CountCompareProfile::InterruptManInit;
}

std::optional<std::uint32_t> cop0_effective_cause(
    const Cop0State& cop0) noexcept {
  if (!cop0_count_compare_profile_enabled(cop0)) {
    return cop0.cause;
  }
  if (!cop0.timer_pending_valid) {
    if ((cop0.cause & kCop0CauseTimerInterruptPending) != 0U) {
      return cop0.cause;
    }
    return std::nullopt;
  }
  auto cause = cop0.cause;
  if (cop0.timer_pending) cause |= kCop0CauseTimerInterruptPending;
  return cause;
}

CpuState::CpuState(const CoreId core_id, const std::uint32_t entry,
                   const EntryContext entry_context)
    : core(core_id), pc(entry), next_pc(entry + 4U) {
  // The locked PSP hardware oracle is process entry, not CPU reset.
  if (core_id == CoreId::Main &&
      entry_context == EntryContext::PspProcess) {
    cop1.fcr31 = 0x00000e00U;
    interrupt_control_valid = true;
    interrupt_control_enabled = true;
    // Status.CU1 (bit 29): the pspautotests fpu.prx corpus transcript
    // (refs/pspautotests/tests/cpu/fpu/fpu.prx, fpu.expected) is hardware
    // ground truth that test_main's very first instruction, an LWC1 at
    // module-relative 0xa24, executes and produces real FPU results on real
    // process entry -- not a CoprocessorUnusable exception. The kernel/crt0
    // that starts a real user PspProcess therefore arms CU1 before user main
    // ever runs; that arming is part of the documented process-entry
    // contract this constructor already establishes (fcr31, interrupt
    // control), not something the FPU test itself does. Reset entry
    // (EntryContext::Reset) is deliberately left with CU1 clear.
    constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
    cop0.status |= kCoprocessor1Usable;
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

bool same_cpu_state(const CpuState& left, const CpuState& right) noexcept {
  return left.core == right.core && left.gpr == right.gpr &&
         left.hi == right.hi && left.lo == right.lo &&
         left.pc == right.pc && left.next_pc == right.next_pc &&
         left.in_delay_slot == right.in_delay_slot &&
         left.delay_slot_owner_pc == right.delay_slot_owner_pc &&
         left.ll_valid == right.ll_valid &&
         left.ll_address == right.ll_address &&
         left.cp0_status_readback_hazard ==
             right.cp0_status_readback_hazard &&
         left.interrupt_control_valid == right.interrupt_control_valid &&
         left.interrupt_control_enabled == right.interrupt_control_enabled &&
         left.cop0.status == right.cop0.status &&
         left.cop0.cause == right.cop0.cause &&
         left.cop0.status_profile == right.cop0.status_profile &&
         left.cop0.interrupt_latch_profile ==
             right.cop0.interrupt_latch_profile &&
         left.cop0.config == right.cop0.config &&
         left.cop0.config_valid == right.cop0.config_valid &&
         left.cop0.register24 == right.cop0.register24 &&
         left.cop0.register24_valid == right.cop0.register24_valid &&
         left.cop0.epc == right.cop0.epc &&
         left.cop0.error_epc == right.cop0.error_epc &&
         left.cop0.tag_lo == right.cop0.tag_lo &&
         left.cop0.tag_lo_valid == right.cop0.tag_lo_valid &&
         left.cop0.tag_hi == right.cop0.tag_hi &&
         left.cop0.tag_hi_valid == right.cop0.tag_hi_valid &&
         left.cop0.bad_virtual_address == right.cop0.bad_virtual_address &&
         left.cop0.exception_base == right.cop0.exception_base &&
         left.cop0.exception_base_valid == right.cop0.exception_base_valid &&
         left.cop0.exception_control_profile ==
             right.cop0.exception_control_profile &&
         left.cop0.sccode == right.cop0.sccode &&
         left.cop0.control8 == right.cop0.control8 &&
         left.cop0.control8_valid == right.cop0.control8_valid &&
         left.cop0.control9 == right.cop0.control9 &&
         left.cop0.control9_valid == right.cop0.control9_valid &&
         left.cop0.control18 == right.cop0.control18 &&
         left.cop0.control18_valid == right.cop0.control18_valid &&
         left.cop0.control25 == right.cop0.control25 &&
         left.cop0.control25_valid == right.cop0.control25_valid &&
         left.cop0.interrupt_control_profile ==
             right.cop0.interrupt_control_profile &&
         left.cop0.control12 == right.cop0.control12 &&
         left.cop0.control12_valid == right.cop0.control12_valid &&
         left.cop0.control14 == right.cop0.control14 &&
         left.cop0.control14_valid == right.cop0.control14_valid &&
         left.cop0.control15 == right.cop0.control15 &&
         left.cop0.control15_valid == right.cop0.control15_valid &&
         left.cop0.control16 == right.cop0.control16 &&
         left.cop0.control16_valid == right.cop0.control16_valid &&
         left.cop0.interrupt_dispatch_profile ==
             right.cop0.interrupt_dispatch_profile &&
         left.cop0.control0 == right.cop0.control0 &&
         left.cop0.control0_valid == right.cop0.control0_valid &&
         left.cop0.control2 == right.cop0.control2 &&
         left.cop0.control2_valid == right.cop0.control2_valid &&
         left.cop0.control3 == right.cop0.control3 &&
         left.cop0.control3_valid == right.cop0.control3_valid &&
         left.cop0.control4 == right.cop0.control4 &&
         left.cop0.control4_valid == right.cop0.control4_valid &&
         left.cop0.control5 == right.cop0.control5 &&
         left.cop0.control5_valid == right.cop0.control5_valid &&
         left.cop0.control23 == right.cop0.control23 &&
         left.cop0.control23_valid == right.cop0.control23_valid &&
         left.cop0.interrupt_context == right.cop0.interrupt_context &&
         left.cop0.count_compare_profile ==
             right.cop0.count_compare_profile &&
         left.cop0.count_epoch_valid == right.cop0.count_epoch_valid &&
         left.cop0.count_epoch_value == right.cop0.count_epoch_value &&
         left.cop0.count_epoch_active_cycle ==
             right.cop0.count_epoch_active_cycle &&
         left.cop0.count_epoch_phase_numerator ==
             right.cop0.count_epoch_phase_numerator &&
         left.cop0.compare_valid == right.cop0.compare_valid &&
         left.cop0.compare == right.cop0.compare &&
         left.cop0.timer_pending_valid == right.cop0.timer_pending_valid &&
         left.cop0.timer_pending == right.cop0.timer_pending &&
         left.cop0.timer_deadline_valid ==
             right.cop0.timer_deadline_valid &&
         left.cop0.timer_deadline_active_cycle ==
             right.cop0.timer_deadline_active_cycle &&
         left.cop1.fpr == right.cop1.fpr &&
         left.cop1.fcr31 == right.cop1.fcr31 &&
         left.vfpu.vpr == right.vfpu.vpr &&
         left.vfpu.valid == right.vfpu.valid &&
         same_prefix(left.vfpu.source_prefix, right.vfpu.source_prefix) &&
         same_prefix(left.vfpu.target_prefix, right.vfpu.target_prefix) &&
         same_prefix(left.vfpu.destination_prefix,
                     right.vfpu.destination_prefix) &&
         left.pending_exception == right.pending_exception &&
         left.count_active_cycles_valid == right.count_active_cycles_valid &&
         left.count_active_cycles == right.count_active_cycles &&
         left.retired_cycles == right.retired_cycles &&
         left.next_event_deadline == right.next_event_deadline &&
         left.runnable == right.runnable &&
         same_fault(left.fault, right.fault) &&
         same_provenance(left.provenance, right.provenance);
}

}  // namespace psprecomp::cpu
