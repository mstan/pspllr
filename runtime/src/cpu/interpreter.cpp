#include "interpreter.hpp"

#include "fpu_math.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace psprecomp::cpu {
namespace {

bool scalar_cop1_computation(const allegrex::InstructionId id) noexcept {
  using I = allegrex::InstructionId;
  switch (id) {
    case I::kAbss: case I::kNegs:
    case I::kCfs: case I::kCuns: case I::kCeqs: case I::kCueqs:
    case I::kColts: case I::kCults: case I::kColes: case I::kCules:
    case I::kCsfs: case I::kCngles: case I::kCseqs: case I::kCngls:
    case I::kClts: case I::kCnges: case I::kCles: case I::kCngts:
    case I::kTruncws: case I::kCeilws: case I::kFloorws: case I::kCvtws:
    case I::kCvtsw:
    case I::kAdds: case I::kSubs: case I::kMuls: case I::kDivs:
    case I::kSqrts:
      return true;
    default:
      return false;
  }
}

std::uint32_t branch_target(const std::uint32_t next_pc,
                            const std::int32_t immediate) {
  return next_pc + static_cast<std::uint32_t>(immediate) * 4U;
}

void linear_advance(CpuState& state, const std::uint32_t old_next_pc) {
  state.pc = old_next_pc;
  state.next_pc = old_next_pc + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
}

void delayed_transfer(CpuState& state, const std::uint32_t current_pc,
                      const std::uint32_t old_next_pc,
                      const std::uint32_t after_delay_pc) {
  state.pc = old_next_pc;
  state.next_pc = after_delay_pc;
  state.in_delay_slot = true;
  state.delay_slot_owner_pc = current_pc;
}

void annul_delay_slot(CpuState& state, const std::uint32_t old_next_pc) {
  state.pc = old_next_pc + 4U;
  state.next_pc = old_next_pc + 8U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
}

std::int64_t signed_gpr(const std::uint32_t value) noexcept {
  return value < 0x80000000U
             ? static_cast<std::int64_t>(value)
             : static_cast<std::int64_t>(value) - 0x100000000LL;
}

std::uint64_t hilo_value(const CpuState& state) noexcept {
  return (static_cast<std::uint64_t>(state.hi) << 32U) | state.lo;
}

void write_hilo(CpuState& state, const std::uint64_t value) noexcept {
  state.hi = static_cast<std::uint32_t>(value >> 32U);
  state.lo = static_cast<std::uint32_t>(value);
}

std::uint64_t signed_product(const std::uint32_t left,
                             const std::uint32_t right) noexcept {
  const auto product = signed_gpr(left) * signed_gpr(right);
  return static_cast<std::uint64_t>(product);
}

bool signed_add_overflows(const std::uint32_t left,
                          const std::uint32_t right,
                          const std::uint32_t result) noexcept {
  return ((~(left ^ right) & (left ^ result)) & 0x80000000U) != 0U;
}

bool signed_subtract_overflows(const std::uint32_t left,
                               const std::uint32_t right,
                               const std::uint32_t result) noexcept {
  return (((left ^ right) & (left ^ result)) & 0x80000000U) != 0U;
}

std::uint32_t low_byte_mask(const std::uint32_t byte_count) noexcept {
  return byte_count == 4U ? 0xffffffffU
                          : (1U << (byte_count * 8U)) - 1U;
}

std::uint32_t reverse_bits(std::uint32_t value) noexcept {
  std::uint32_t result = 0U;
  for (std::uint32_t index = 0U; index < 32U; ++index) {
    result = (result << 1U) | (value & 1U);
    value >>= 1U;
  }
  return result;
}

std::uint32_t shift_right_arithmetic(const std::uint32_t value,
                                     const std::uint32_t amount) noexcept {
  const auto shift = amount & 31U;
  if (shift == 0U) return value;
  const auto logical = value >> shift;
  return (value & 0x80000000U) == 0U
             ? logical
             : logical | (0xffffffffU << (32U - shift));
}

std::uint32_t rotate_right(const std::uint32_t value,
                           const std::uint32_t amount) noexcept {
  const auto shift = amount & 31U;
  return shift == 0U ? value
                     : (value >> shift) | (value << (32U - shift));
}

std::uint32_t leading_bits(std::uint32_t value,
                           const bool count_ones) noexcept {
  if (count_ones) value = ~value;
  std::uint32_t count = 0U;
  while (count < 32U && (value & (0x80000000U >> count)) == 0U) ++count;
  return count;
}

std::array<std::uint8_t, 4> vfpu_quad_lanes(const std::uint8_t vector) {
  const auto matrix = static_cast<std::uint8_t>((vector >> 2U) & 7U);
  const auto row_or_column = static_cast<std::uint8_t>(vector & 3U);
  const bool transposed = (vector & 0x20U) != 0U;
  std::array<std::uint8_t, 4> lanes{};
  for (std::uint8_t component = 0U; component < 4U; ++component) {
    lanes[component] = static_cast<std::uint8_t>(
        matrix * 4U +
        (transposed ? component + row_or_column * 32U
                    : row_or_column + component * 32U));
  }
  return lanes;
}

StepResult fault(CpuState& state, const FaultKind kind,
                 const std::uint32_t raw_word, const std::uint32_t address,
                 const std::string& message,
                 const allegrex::Diagnostic& diagnostic = {}) {
  state.fault = {kind, state.pc, address, raw_word, diagnostic, message};
  state.runnable = false;
  return {StepStatus::Faulted, raw_word, nullptr};
}

[[nodiscard]] bool exception_control_profile_enabled(
    const CpuState& state) noexcept {
  return state.cop0.exception_control_profile ==
         Cop0ExceptionControlProfile::ExceptionManInit;
}

[[nodiscard]] bool interrupt_control_profile_enabled(
    const CpuState& state) noexcept {
  return state.cop0.interrupt_control_profile ==
         Cop0InterruptControlProfile::InterruptManInit;
}

[[nodiscard]] bool status_im_profile_enabled(const CpuState& state) noexcept {
  return state.cop0.status_profile == Cop0StatusProfile::InterruptManImInit;
}

// Group B: the 01g ExceptionMan/InterruptMan interrupt dispatch path.
[[nodiscard]] bool interrupt_dispatch_profile_enabled(
    const CpuState& state) noexcept {
  return state.cop0.interrupt_dispatch_profile ==
             Cop0InterruptDispatchProfile::InterruptMan01g ||
         state.cop0.interrupt_dispatch_profile ==
             Cop0InterruptDispatchProfile::InterruptMan01gSoftwareCauseRmw;
}

// Control indices the dispatch profile treats as firmware-owned context
// storage: excep.S:40-58 writes 4, 5, 3, 2, 0 on every exception entry and
// intrExcepHandler (start.S:34-120, :719-780) reads them back, saves and
// restores 23, and writes the interrupt context frame pointer to 8.
[[nodiscard]] bool dispatch_context_control_index(
    const std::uint8_t control_index) noexcept {
  return control_index == 0U || control_index == 2U || control_index == 3U ||
         control_index == 4U || control_index == 5U || control_index == 23U;
}

// HW-MTIC-STATUS-IE-001: the MFIC/MTIC latch is CP0 Status bit 0.
[[nodiscard]] bool interrupt_latch_profile_enabled(
    const CpuState& state) noexcept {
  return state.cop0.interrupt_latch_profile ==
         Cop0InterruptLatchProfile::StatusIeIsLatch;
}

// Under the latch profile the separate latch fields are a mirror of Status
// bit 0. Every write path that changes either keeps them equal through this
// helper, so a disagreement can only mean the model was bypassed.
void mirror_interrupt_latch_from_status(CpuState& state) noexcept {
  state.interrupt_control_valid = true;
  state.interrupt_control_enabled = (state.cop0.status & 1U) != 0U;
}

[[nodiscard]] bool interrupt_latch_mirror_consistent(
    const CpuState& state) noexcept {
  return !state.interrupt_control_valid ||
         state.interrupt_control_enabled == ((state.cop0.status & 1U) != 0U);
}

[[nodiscard]] bool count_compare_profile_enabled(
    const CpuState& state) noexcept {
  return cop0_count_compare_profile_enabled(state.cop0);
}

[[nodiscard]] std::uint32_t count_delta_to_compare(
    const std::uint32_t current, const std::uint32_t compare) noexcept {
  return compare - current;
}

[[nodiscard]] std::optional<std::uint64_t> checked_mul_u64(
    const std::uint64_t left, const std::uint64_t right) noexcept {
  if (left != 0U && right > std::numeric_limits<std::uint64_t>::max() / left) {
    return std::nullopt;
  }
  return left * right;
}

[[nodiscard]] std::optional<std::uint64_t> count_deadline_active_cycle(
    const CountClock& clock, const CpuState& state, const std::uint32_t count,
    const std::uint32_t compare) noexcept {
  const auto& profile = clock.profile();
  if (!profile.has_value() || profile->ticks_per_cycle_numerator == 0U ||
      profile->ticks_per_cycle_denominator == 0U) {
    return std::nullopt;
  }
  const auto delta_ticks = count_delta_to_compare(count, compare);
  if (delta_ticks == 0U) return std::nullopt;
  const auto numerator = profile->ticks_per_cycle_numerator;
  const auto denominator = profile->ticks_per_cycle_denominator;
  if (state.cop0.count_epoch_phase_numerator >= denominator) {
    return std::nullopt;
  }
  if (!state.count_active_cycles_valid ||
      state.count_active_cycles < state.cop0.count_epoch_active_cycle) {
    return std::nullopt;
  }
  const auto phase_delta =
      state.count_active_cycles - state.cop0.count_epoch_active_cycle;
  const auto phase_remainder =
      static_cast<std::uint32_t>(phase_delta % denominator);
  const auto current_phase_product =
      static_cast<std::uint64_t>(phase_remainder) * numerator +
      state.cop0.count_epoch_phase_numerator;
  const auto current_phase =
      static_cast<std::uint32_t>(current_phase_product % denominator);
  const auto required_scaled = checked_mul_u64(delta_ticks, denominator);
  if (!required_scaled.has_value()) return std::nullopt;
  if (*required_scaled <= current_phase) {
    return std::nullopt;
  }
  const auto remaining = *required_scaled - current_phase;
  const auto cycles = remaining / numerator +
                      (remaining % numerator == 0U ? 0U : 1U);
  if (cycles > std::numeric_limits<std::uint64_t>::max() -
                   state.count_active_cycles) {
    return std::nullopt;
  }
  return state.count_active_cycles + cycles;
}

[[nodiscard]] bool aligned_word_pointer(const std::uint32_t value) noexcept {
  return value != 0U && (value & 3U) == 0U;
}

StepResult fault_exception_control_profile(
    CpuState& state, const std::uint32_t raw_word,
    const allegrex::Diagnostic& diagnostic, const char* const message) {
  return fault(state, FaultKind::UnimplementedInstruction, raw_word, state.pc,
               message, diagnostic);
}

[[nodiscard]] StepResult reject_exception_control_guard(
    CpuState& state, const std::uint32_t raw_word,
    const allegrex::Diagnostic& diagnostic, const bool writing) {
  if (!exception_control_profile_enabled(state)) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        writing ? "ExceptionMan COP0 init writes require the explicit profile"
                : "ExceptionMan COP0 init reads require the explicit profile");
  }
  if (state.core != CoreId::Main) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "ExceptionMan COP0 init profile is qualified only for the Main core");
  }
  if (state.effective_privilege() != PrivilegeMode::Kernel) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "ExceptionMan COP0 init profile requires effective kernel privilege");
  }
  if (state.ll_valid) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "ExceptionMan COP0 init profile is not qualified with a live LL reservation");
  }
  constexpr std::uint32_t kExceptionOrErrorLevel = (1U << 1U) | (1U << 2U);
  if (writing &&
      (state.pending_exception ||
       (state.cop0.status & kExceptionOrErrorLevel) != 0U)) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "ExceptionMan COP0 init writes are not qualified while an exception is pending or EXL/ERL is set");
  }
  return {StepStatus::Retired, raw_word, nullptr};
}

[[nodiscard]] StepResult reject_interruptman_control_guard(
    CpuState& state, const std::uint32_t raw_word,
    const allegrex::Diagnostic& diagnostic, const bool writing) {
  if (!interrupt_control_profile_enabled(state)) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        writing ? "InterruptMan COP0 init writes require the explicit profile"
                : "InterruptMan COP0 init reads require the explicit profile");
  }
  if (state.core != CoreId::Main) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "InterruptMan COP0 init profile is qualified only for the Main core");
  }
  if (state.effective_privilege() != PrivilegeMode::Kernel) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "InterruptMan COP0 init profile requires effective kernel privilege");
  }
  if (state.ll_valid) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "InterruptMan COP0 init profile is not qualified with a live LL reservation");
  }
  constexpr std::uint32_t kExceptionOrErrorLevel = (1U << 1U) | (1U << 2U);
  if (writing &&
      (state.pending_exception ||
       (state.cop0.status & kExceptionOrErrorLevel) != 0U)) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "InterruptMan COP0 init writes are not qualified while an exception is pending or EXL/ERL is set");
  }
  if (!state.interrupt_control_valid || state.interrupt_control_enabled) {
    return fault_exception_control_profile(
        state, raw_word, diagnostic,
        "InterruptMan COP0 init profile requires an explicit disabled interrupt latch");
  }
  return {StepStatus::Retired, raw_word, nullptr};
}

StepResult enter_exception(CpuState& state, const ExceptionCode code,
                           const std::uint32_t raw_word,
                           const allegrex::InstructionInfo* instruction,
                           const std::uint8_t coprocessor = 0xffU) {
  constexpr std::uint32_t kExceptionLevel = 1U << 1U;
  constexpr std::uint32_t kBootExceptionVectors = 1U << 22U;
  constexpr std::uint32_t kCauseCodeMask = 0x1fU << 2U;
  constexpr std::uint32_t kBranchDelay = 1U << 31U;
  constexpr std::uint32_t kCoprocessorErrorMask = 3U << 28U;
  const bool boot_vectors =
      (state.cop0.status & kBootExceptionVectors) != 0U;
  if (!boot_vectors && exception_control_profile_enabled(state) &&
      !state.cop0.exception_base_valid) {
    return fault(state, FaultKind::InvalidCpuState, raw_word, state.pc,
                 "ExceptionMan COP0 init profile requires a valid data register 25 exception entry before non-BEV exception entry");
  }
  const bool already_in_exception = (state.cop0.status & kExceptionLevel) != 0U;
  state.cop0.cause &= ~kCauseCodeMask;
  state.cop0.cause |= static_cast<std::uint32_t>(code) << 2U;
  if (coprocessor != 0xffU) {
    state.cop0.cause &= ~kCoprocessorErrorMask;
    state.cop0.cause |=
        (static_cast<std::uint32_t>(coprocessor) & 3U) << 28U;
  }
  if (!already_in_exception) {
    state.cop0.cause &= ~kBranchDelay;
    state.cop0.epc =
        state.in_delay_slot ? state.delay_slot_owner_pc : state.pc;
    if (state.in_delay_slot) state.cop0.cause |= kBranchDelay;
  }
  state.cop0.status |= kExceptionLevel;
  state.pending_exception = true;
  // Allegrex EBase is the direct handler address. With BEV set, the PSP
  // pre-IPL exception vector is 0xBFC00200.
  const auto vector = boot_vectors ? 0xbfc00200U : state.cop0.exception_base;
  state.pc = vector;
  state.next_pc = vector + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
  state.fault = {};
  return {StepStatus::ExceptionEntered, raw_word, instruction};
}

StepResult address_exception(CpuState& state, const ExceptionCode code,
                             const std::uint32_t raw_word,
                             const std::uint32_t address,
                             const allegrex::InstructionInfo* instruction) {
  state.cop0.bad_virtual_address = address;
  return enter_exception(state, code, raw_word, instruction);
}

allegrex::DecodeContext decode_context(const CpuState& state) {
  return {state.pc,
          state.provenance.module,
          state.provenance.segment,
          state.provenance.edge,
          state.provenance.post_relocation_digest,
          state.provenance.last_executable_writer,
          state.provenance.instruction_visibility_epoch};
}

}  // namespace

bool Interpreter::supports(const allegrex::InstructionId id) const noexcept {
  switch (id) {
    case allegrex::InstructionId::kSll:
    case allegrex::InstructionId::kSrl:
    case allegrex::InstructionId::kRotr:
    case allegrex::InstructionId::kSra:
    case allegrex::InstructionId::kSllv:
    case allegrex::InstructionId::kSrlv:
    case allegrex::InstructionId::kRotrv:
    case allegrex::InstructionId::kSrav:
    case allegrex::InstructionId::kJr:
    case allegrex::InstructionId::kJalr:
    case allegrex::InstructionId::kMovz:
    case allegrex::InstructionId::kMovn:
    case allegrex::InstructionId::kSyscall:
    case allegrex::InstructionId::kBreak:
    case allegrex::InstructionId::kSync:
    case allegrex::InstructionId::kCache:
    case allegrex::InstructionId::kMfic:
    case allegrex::InstructionId::kMtic:
    case allegrex::InstructionId::kMfc0Status:
    case allegrex::InstructionId::kMfc0Cause:
    case allegrex::InstructionId::kMtc0Cause:
    case allegrex::InstructionId::kMfc0Config:
    case allegrex::InstructionId::kMfc0Register24:
    case allegrex::InstructionId::kMfc0Epc:
    case allegrex::InstructionId::kMfc0Ebase:
    case allegrex::InstructionId::kMfc0ErrorEpc:
    case allegrex::InstructionId::kMfc0Count:
    case allegrex::InstructionId::kMtc0Count:
    case allegrex::InstructionId::kMtc0Compare:
    case allegrex::InstructionId::kMfc0Cpuid:
    case allegrex::InstructionId::kCfc0:
    case allegrex::InstructionId::kCtc0:
    case allegrex::InstructionId::kMtc0Status:
    case allegrex::InstructionId::kMtc0TagLo:
    case allegrex::InstructionId::kMtc0TagHi:
    case allegrex::InstructionId::kMtc0Epc:
    case allegrex::InstructionId::kMtc0Ebase:
    case allegrex::InstructionId::kMtc0ErrorEpc:
    case allegrex::InstructionId::kEret:
    case allegrex::InstructionId::kClz:
    case allegrex::InstructionId::kClo:
    case allegrex::InstructionId::kMfhi:
    case allegrex::InstructionId::kMthi:
    case allegrex::InstructionId::kMflo:
    case allegrex::InstructionId::kMtlo:
    case allegrex::InstructionId::kMult:
    case allegrex::InstructionId::kMultu:
    case allegrex::InstructionId::kDiv:
    case allegrex::InstructionId::kDivu:
    case allegrex::InstructionId::kMadd:
    case allegrex::InstructionId::kMaddu:
    case allegrex::InstructionId::kMsub:
    case allegrex::InstructionId::kMsubu:
    case allegrex::InstructionId::kAdd:
    case allegrex::InstructionId::kAddu:
    case allegrex::InstructionId::kSub:
    case allegrex::InstructionId::kSubu:
    case allegrex::InstructionId::kAnd:
    case allegrex::InstructionId::kOr:
    case allegrex::InstructionId::kXor:
    case allegrex::InstructionId::kNor:
    case allegrex::InstructionId::kSlt:
    case allegrex::InstructionId::kSltu:
    case allegrex::InstructionId::kMax:
    case allegrex::InstructionId::kMin:
    case allegrex::InstructionId::kJ:
    case allegrex::InstructionId::kJal:
    case allegrex::InstructionId::kBeq:
    case allegrex::InstructionId::kBne:
    case allegrex::InstructionId::kBlez:
    case allegrex::InstructionId::kBgtz:
    case allegrex::InstructionId::kBeql:
    case allegrex::InstructionId::kBnel:
    case allegrex::InstructionId::kBlezl:
    case allegrex::InstructionId::kBgtzl:
    case allegrex::InstructionId::kBltz:
    case allegrex::InstructionId::kBgez:
    case allegrex::InstructionId::kBltzl:
    case allegrex::InstructionId::kBgezl:
    case allegrex::InstructionId::kBltzal:
    case allegrex::InstructionId::kBgezal:
    case allegrex::InstructionId::kBltzall:
    case allegrex::InstructionId::kBgezall:
    case allegrex::InstructionId::kAddi:
    case allegrex::InstructionId::kAddiu:
    case allegrex::InstructionId::kSlti:
    case allegrex::InstructionId::kSltiu:
    case allegrex::InstructionId::kAndi:
    case allegrex::InstructionId::kOri:
    case allegrex::InstructionId::kXori:
    case allegrex::InstructionId::kLui:
    case allegrex::InstructionId::kLb:
    case allegrex::InstructionId::kLh:
    case allegrex::InstructionId::kLwl:
    case allegrex::InstructionId::kLw:
    case allegrex::InstructionId::kLbu:
    case allegrex::InstructionId::kLhu:
    case allegrex::InstructionId::kLwr:
    case allegrex::InstructionId::kLl:
    case allegrex::InstructionId::kSc:
    case allegrex::InstructionId::kSb:
    case allegrex::InstructionId::kSh:
    case allegrex::InstructionId::kSwl:
    case allegrex::InstructionId::kSw:
    case allegrex::InstructionId::kSwr:
    case allegrex::InstructionId::kExt:
    case allegrex::InstructionId::kIns:
    case allegrex::InstructionId::kSeb:
    case allegrex::InstructionId::kSeh:
    case allegrex::InstructionId::kBitrev:
    case allegrex::InstructionId::kWsbh:
    case allegrex::InstructionId::kWsbw:
    case allegrex::InstructionId::kMfc1:
    case allegrex::InstructionId::kMtc1:
    case allegrex::InstructionId::kLwc1:
    case allegrex::InstructionId::kSwc1:
    case allegrex::InstructionId::kMovs:
    case allegrex::InstructionId::kAbss:
    case allegrex::InstructionId::kNegs:
    case allegrex::InstructionId::kAdds:
    case allegrex::InstructionId::kSubs:
    case allegrex::InstructionId::kMuls:
    case allegrex::InstructionId::kDivs:
    case allegrex::InstructionId::kSqrts:
    case allegrex::InstructionId::kCfs:
    case allegrex::InstructionId::kCuns:
    case allegrex::InstructionId::kCeqs:
    case allegrex::InstructionId::kCueqs:
    case allegrex::InstructionId::kColts:
    case allegrex::InstructionId::kCults:
    case allegrex::InstructionId::kColes:
    case allegrex::InstructionId::kCules:
    case allegrex::InstructionId::kCsfs:
    case allegrex::InstructionId::kCngles:
    case allegrex::InstructionId::kCseqs:
    case allegrex::InstructionId::kCngls:
    case allegrex::InstructionId::kClts:
    case allegrex::InstructionId::kCnges:
    case allegrex::InstructionId::kCles:
    case allegrex::InstructionId::kCngts:
    case allegrex::InstructionId::kTruncws:
    case allegrex::InstructionId::kCeilws:
    case allegrex::InstructionId::kFloorws:
    case allegrex::InstructionId::kCvtws:
    case allegrex::InstructionId::kCvtsw:
    case allegrex::InstructionId::kCfc1Fcr0:
    case allegrex::InstructionId::kCfc1Fcr25:
    case allegrex::InstructionId::kCfc1Fcr26:
    case allegrex::InstructionId::kCfc1Fcr27:
    case allegrex::InstructionId::kCfc1Fcr28:
    case allegrex::InstructionId::kCfc1Fcr31:
    case allegrex::InstructionId::kCtc1Fcr0:
    case allegrex::InstructionId::kCtc1Fcr31:
    case allegrex::InstructionId::kBc1f:
    case allegrex::InstructionId::kBc1t:
    case allegrex::InstructionId::kBc1fl:
    case allegrex::InstructionId::kBc1tl:
    case allegrex::InstructionId::kMfv:
    case allegrex::InstructionId::kMtv:
    case allegrex::InstructionId::kLvs:
    case allegrex::InstructionId::kSvs:
    case allegrex::InstructionId::kLvq:
    case allegrex::InstructionId::kSvq:
    case allegrex::InstructionId::kLvlq:
    case allegrex::InstructionId::kLvrq:
    case allegrex::InstructionId::kSvlq:
    case allegrex::InstructionId::kSvrq:
    case allegrex::InstructionId::kVpfxs:
    case allegrex::InstructionId::kVpfxt:
    case allegrex::InstructionId::kVpfxd:
      return true;
    default:
      return false;
  }
}

bool Interpreter::interrupt_requested(const CpuState& state) const noexcept {
  const auto known = interrupt_requested_known(state);
  return known.has_value() && *known;
}

std::optional<bool> Interpreter::interrupt_requested_known(
    const CpuState& state) const noexcept {
  constexpr std::uint32_t kInterruptEnable = 1U << 0U;
  const auto status = state.cop0.status;
  const bool main_interrupt_control_enabled =
      state.core != CoreId::Main ||
      (state.interrupt_control_valid && state.interrupt_control_enabled);
  if (!main_interrupt_control_enabled || (status & kInterruptEnable) == 0U) {
    return false;
  }
  const auto effective_cause = cop0_effective_cause(state.cop0);
  if (effective_cause.has_value()) {
    return (status & *effective_cause & kCop0CauseInterruptPendingMask) != 0U;
  }
  const auto known_non_timer_cause =
      state.cop0.cause & ~kCop0CauseTimerInterruptPending;
  if ((status & known_non_timer_cause & kCop0CauseInterruptPendingMask) !=
      0U) {
    return true;
  }
  if ((status & kCop0CauseTimerInterruptPending) != 0U) return std::nullopt;
  return false;
}

bool Interpreter::interrupt_eligible(const CpuState& state) const noexcept {
  const auto known = interrupt_eligible_known(state);
  return known.has_value() && *known;
}

std::optional<bool> Interpreter::interrupt_eligible_known(
    const CpuState& state) const noexcept {
  constexpr std::uint32_t kExceptionLevel = 1U << 1U;
  constexpr std::uint32_t kErrorLevel = 1U << 2U;
  if (!state.effective_privilege().has_value()) return false;
  const auto status = state.cop0.status;
  if ((status & (kExceptionLevel | kErrorLevel)) != 0U) return false;
  return interrupt_requested_known(state);
}

Interpreter::Interpreter(const ScalarCop1Profile profile)
    : scalar_cop1_profile_(profile) {
  if (profile != ScalarCop1Profile::CorpusPartial &&
      profile != ScalarCop1Profile::ControlTransport) {
    throw std::invalid_argument("unsupported scalar COP1 execution profile");
  }
}

StepResult Interpreter::admit_interrupt(CpuState& state) const {
  if (!state.runnable) {
    return {StepStatus::NoAction, 0U, nullptr};
  }
  const auto eligible = interrupt_eligible_known(state);
  if (!eligible.has_value()) {
    return fault(state, FaultKind::InvalidCpuState, 0U, state.pc,
                 "interrupt admission depends on unknown CP0 timer pending state");
  }
  if (!*eligible) return {StepStatus::NoAction, 0U, nullptr};
  auto result = enter_exception(state, ExceptionCode::Interrupt, 0U, nullptr);
  if (result.status == StepStatus::ExceptionEntered) {
    result.status = StepStatus::InterruptEntered;
  }
  return result;
}

StepResult Interpreter::step(
    CpuState& state, Memory& memory,
    const CountClockReadContext* count_clock) const {
  std::uint32_t word = 0U;
  MemoryFault memory_fault;
  if (!state.effective_privilege().has_value()) {
    return fault(state, FaultKind::InvalidCpuState, 0U, state.pc,
                 "Status.KSU has an unsupported privilege encoding");
  }
  if ((state.pc & 3U) != 0U) {
    return address_exception(state, ExceptionCode::AddressErrorLoad, 0U,
                             state.pc, nullptr);
  }
  if (!memory.fetch_u32(state, state.pc, word, memory_fault)) {
    return execute_fetch_failure(state, memory_fault.kind);
  }

  return execute_fetched(state, memory, word, count_clock);
}

StepResult Interpreter::execute_fetch_failure(
    CpuState& state, const MemoryFaultKind kind) const {
  const auto code = kind == MemoryFaultKind::BusError
                        ? ExceptionCode::InstructionBusError
                        : ExceptionCode::AddressErrorLoad;
  return address_exception(state, code, 0U, state.pc, nullptr);
}

StepResult Interpreter::execute_fetched(
    CpuState& state, Memory& memory, const std::uint32_t word,
    const CountClockReadContext* count_clock) const {
  MemoryFault memory_fault;
  const auto decoded =
      allegrex::decode(word, state.profile(), decode_context(state));
  if (decoded.status != allegrex::DecodeStatus::kDecoded ||
      decoded.instruction == nullptr) {
    const auto kind = decoded.status == allegrex::DecodeStatus::kProfileViolation
                          ? FaultKind::ProfileViolation
                          : FaultKind::UnknownInstruction;
    return fault(state, kind, word, state.pc,
                 decoded.diagnostic.message, decoded.diagnostic);
  }
  allegrex::Diagnostic gate_diagnostic;
  if (!allegrex::execution_gate(decoded, gate_diagnostic)) {
    return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                 gate_diagnostic.message, gate_diagnostic);
  }
  if (!supports(decoded.instruction->id)) {
    return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                 "execution gate authorized an instruction absent from the interpreter",
                 decoded.diagnostic);
  }
  const auto id = decoded.instruction->id;
  if (scalar_cop1_profile_ == ScalarCop1Profile::ControlTransport &&
      scalar_cop1_computation(id)) {
    constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
    if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
      return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                             word, decoded.instruction, 1U);
    }
    return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                 "scalar COP1 computation is outside the control-transport profile; "
                 "floating-point flags and exceptions remain unsupported",
                 decoded.diagnostic);
  }
  const bool delayed_control =
      decoded.instruction->control != allegrex::ControlFlow::kLinear &&
      decoded.instruction->control != allegrex::ControlFlow::kException;
  if (state.in_delay_slot && delayed_control) {
    return fault(state, FaultKind::ControlTransferInDelaySlot, word, state.pc,
                 "control transfer in an Allegrex delay slot is unsupported",
                 decoded.diagnostic);
  }

  const std::uint32_t current_pc = state.pc;
  const std::uint32_t old_next_pc = state.next_pc;
  switch (id) {
    case allegrex::InstructionId::kSyscall: {
      // Allegrex exposes CODE20 as a byte offset through CP0 SCCODE ($21).
      // The guest exception handler, rather than host HLE, owns dispatch.
      auto result = enter_exception(state, ExceptionCode::Syscall, word,
                                    decoded.instruction);
      if (result.status == StepStatus::ExceptionEntered) {
        state.cop0.sccode = decoded.operands[0].raw << 2U;
      }
      return result;
    }
    case allegrex::InstructionId::kBreak:
      // BREAK's CODE20 remains in the faulting instruction for the guest
      // handler to inspect; unlike SYSCALL, it does not write SCCODE.
      return enter_exception(state, ExceptionCode::Breakpoint, word,
                             decoded.instruction);
    case allegrex::InstructionId::kSync:
      if (memory.dispatch_barrier(MemoryBarrierReason::Synchronization) !=
          MemoryCapabilityStatus::Success) {
        return fault(state, FaultKind::MemoryBarrierRejected, word, state.pc,
                     "SYNC memory-ordering barrier was rejected",
                     decoded.diagnostic);
      }
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kCache: {
      // CACHE is an ordering boundary before any selector-specific effect.
      // Surrender runtime authority first so no compiled or scheduler effect
      // can observe a post-CACHE state that was never semantically admitted.
      const std::uint32_t selector = decoded.operands[1].raw;
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      if (memory.dispatch_barrier(MemoryBarrierReason::CacheOperation) !=
          MemoryCapabilityStatus::Success) {
        return fault(state, FaultKind::MemoryBarrierRejected, word, state.pc,
                     "CACHE ordering barrier was rejected", decoded.diagnostic);
      }
      const auto cache_status = memory.execute_cache_instruction(
          state, selector, address, memory_fault);
      if (cache_status == MemoryCapabilityStatus::Success) {
        linear_advance(state, old_next_pc);
        break;
      }
      if (cache_status == MemoryCapabilityStatus::Rejected) {
        const auto message = memory_fault.message.empty()
                                 ? "CACHE operation was rejected by memory"
                                 : memory_fault.message;
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     message, decoded.diagnostic);
      }
      return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                   "CACHE selector/geometry/cross-agent behavior is pending "
                   "HW-CACHE-001/HW-CACHE-002",
                   decoded.diagnostic);
    }
    case allegrex::InstructionId::kMfic:
    case allegrex::InstructionId::kMtic: {
      if (state.core != CoreId::Main) {
        return fault(
            state, FaultKind::UnimplementedInstruction, word, state.pc,
            "MFIC/MTIC Media Engine behavior is outside HW-IRQ-002",
            decoded.diagnostic);
      }
      if (state.effective_privilege() != PrivilegeMode::Kernel) {
        return fault(
            state, FaultKind::UnimplementedInstruction, word, state.pc,
            "MFIC/MTIC user-mode behavior is outside HW-IRQ-002",
            decoded.diagnostic);
      }
      const auto gpr =
          static_cast<std::uint8_t>(decoded.operands[0].raw);
      const bool latch_is_status_ie = interrupt_latch_profile_enabled(state);
      if (latch_is_status_ie && !interrupt_latch_mirror_consistent(state)) {
        return fault(
            state, FaultKind::InvalidCpuState, word, state.pc,
            "MFIC/MTIC under HW-MTIC-STATUS-IE-001 found the interrupt-control "
            "mirror disagreeing with CP0 Status bit 0",
            decoded.diagnostic);
      }
      if (id == allegrex::InstructionId::kMfic) {
        if (latch_is_status_ie) {
          // Measured: mfic reads Status bit 0, including at zero distance
          // after an MTC0 Status that changed it (HW-MTIC-STATUS-IE-001 Q2b,
          // Q2c). The MFC0 Status readback hazard therefore does not apply.
          state.write_gpr(gpr, state.cop0.status & 1U);
        } else {
          if (!state.interrupt_control_valid) {
            return fault(
                state, FaultKind::UnimplementedInstruction, word, state.pc,
                "MFIC interrupt-control reset value is not hardware-pinned",
                decoded.diagnostic);
          }
          state.write_gpr(
              gpr, state.interrupt_control_enabled ? 1U : 0U);
        }
      } else {
        const auto value = state.read_gpr(gpr);
        if (value > 1U) {
          return fault(
              state, FaultKind::UnimplementedInstruction, word, state.pc,
              "MTIC values outside the hardware-pinned 0/1 domain",
              decoded.diagnostic);
        }
        if (latch_is_status_ie) {
          // Measured: mtic writes Status bit 0 with rt & 1, visible to the
          // very next instruction (HW-MTIC-STATUS-IE-001 Q2a). Only bit 0
          // moves; the write leaves no CP0 readback hazard.
          state.cop0.status = (state.cop0.status & ~1U) | value;
          mirror_interrupt_latch_from_status(state);
        } else {
          state.interrupt_control_valid = true;
          state.interrupt_control_enabled = value != 0U;
        }
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMfc0Count: {
      if (state.core != CoreId::Main) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mfc0_count is currently admitted only for the Main core",
                     decoded.diagnostic);
      }
      if (state.effective_privilege() != PrivilegeMode::Kernel) {
        return fault(
            state, FaultKind::UnimplementedInstruction, word, state.pc,
            "mfc0_count requires effective kernel privilege",
            decoded.diagnostic);
      }
      if (count_clock == nullptr || count_clock->clock == nullptr ||
          !count_clock->clock->available()) {
        auto diagnostic = decoded.diagnostic;
        diagnostic.message =
            "instruction 'mfc0_count' is recognized but has no executable semantics";
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     diagnostic.message, diagnostic);
      }
      if (!state.count_active_cycles_valid) {
        return fault(
            state, FaultKind::InvalidCpuState, word, state.pc,
            "mfc0_count requires valid Main active-cycle state",
            decoded.diagnostic);
      }
      if (count_clock->active_cycle != state.count_active_cycles) {
        return fault(
            state, FaultKind::InvalidCpuState, word, state.pc,
            "mfc0_count Count context does not match active-cycle state",
            decoded.diagnostic);
      }
      CountClockRead read;
      if (count_compare_profile_enabled(state)) {
        if (!state.cop0.count_epoch_valid) {
          return fault(state, FaultKind::InvalidCpuState, word, state.pc,
                       "mfc0_count requires a valid mutable Count epoch",
                       decoded.diagnostic);
        }
        read = count_clock->clock->read_count32_from_epoch(
            state.core, state.cop0.count_epoch_value,
            state.cop0.count_epoch_active_cycle,
            state.cop0.count_epoch_phase_numerator,
            count_clock->active_cycle);
      } else {
        read = count_clock->clock->read_count32(state.core,
                                               count_clock->active_cycle);
      }
      if (!read.ok()) {
        const char* message = "mfc0_count Count clock read failed";
        if (read.status == CountClockReadStatus::BeforeEpoch) {
          message = "mfc0_count active cycle is before the Count clock seed epoch";
        } else if (read.status == CountClockReadStatus::UnsupportedCore) {
          message = "mfc0_count Count clock rejected the executing core";
        } else if (read.status == CountClockReadStatus::Unavailable) {
          message =
              "instruction 'mfc0_count' is recognized but has no executable semantics";
        }
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     message, decoded.diagnostic);
      }
      const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
      state.write_gpr(gpr, read.count);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMtc0Count: {
      if (!count_compare_profile_enabled(state)) {
        auto diagnostic = decoded.diagnostic;
        diagnostic.message =
            "instruction 'mtc0_count' is recognized but has no executable semantics";
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     diagnostic.message, diagnostic);
      }
      if (state.core != CoreId::Main) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_count is currently admitted only for the Main core",
                     decoded.diagnostic);
      }
      if (state.effective_privilege() != PrivilegeMode::Kernel) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_count requires effective kernel privilege",
                     decoded.diagnostic);
      }
      if (state.in_delay_slot || state.ll_valid || state.pending_exception) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_count is not qualified in delay slots, with live LL, or while an exception is pending",
                     decoded.diagnostic);
      }
      if (count_clock == nullptr || count_clock->clock == nullptr ||
          !count_clock->clock->available() || !state.count_active_cycles_valid ||
          count_clock->active_cycle != state.count_active_cycles) {
        return fault(state, FaultKind::InvalidCpuState, word, state.pc,
                     "mtc0_count requires a bound Count clock and matching valid active-cycle state",
                     decoded.diagnostic);
      }
      const auto phase =
          count_clock->clock->phase_numerator(state.core,
                                              count_clock->active_cycle);
      if (!phase.ok()) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_count cannot establish Count epoch from current clock phase",
                     decoded.diagnostic);
      }
      const auto requested =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw));
      if (state.cop0.compare_valid && !state.cop0.count_epoch_valid) {
        return fault(state, FaultKind::InvalidCpuState, word, state.pc,
                     "mtc0_count requires a valid Count epoch when Compare is valid",
                     decoded.diagnostic);
      }
      if (state.cop0.compare_valid && state.cop0.count_epoch_valid) {
        const auto old_read = count_clock->clock->read_count32_from_epoch(
            state.core, state.cop0.count_epoch_value,
            state.cop0.count_epoch_active_cycle,
            state.cop0.count_epoch_phase_numerator,
            count_clock->active_cycle);
        const auto compare_distance =
            old_read.ok()
                ? count_delta_to_compare(old_read.count, state.cop0.compare)
                : 0U;
        const auto write_travel =
            old_read.ok() ? count_delta_to_compare(old_read.count, requested)
                          : 0U;
        if (!old_read.ok() || compare_distance == 0U ||
            compare_distance <= write_travel) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "mtc0_count write crossing or equality with Compare is not hardware-qualified",
                       decoded.diagnostic);
        }
      }
      auto prospective = state;
      prospective.cop0.count_epoch_value = requested;
      prospective.cop0.count_epoch_active_cycle = count_clock->active_cycle;
      prospective.cop0.count_epoch_phase_numerator = phase.phase_numerator;
      prospective.cop0.count_epoch_valid = true;
      prospective.cop0.timer_deadline_valid = false;
      if (prospective.cop0.compare_valid &&
          prospective.cop0.timer_pending_valid &&
          !prospective.cop0.timer_pending) {
        const auto deadline = count_deadline_active_cycle(
            *count_clock->clock, prospective,
            prospective.cop0.count_epoch_value, prospective.cop0.compare);
        if (!deadline.has_value()) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "mtc0_count cannot schedule an ambiguous Compare deadline",
                       decoded.diagnostic);
        }
        prospective.cop0.timer_deadline_active_cycle = *deadline;
        prospective.cop0.timer_deadline_valid = true;
      }
      state.cop0 = prospective.cop0;
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMtc0Compare: {
      if (!count_compare_profile_enabled(state)) {
        auto diagnostic = decoded.diagnostic;
        diagnostic.message =
            "instruction 'mtc0_compare' is recognized but has no executable semantics";
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     diagnostic.message, diagnostic);
      }
      if (state.core != CoreId::Main) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_compare is currently admitted only for the Main core",
                     decoded.diagnostic);
      }
      if (state.effective_privilege() != PrivilegeMode::Kernel) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_compare requires effective kernel privilege",
                     decoded.diagnostic);
      }
      if (state.in_delay_slot || state.ll_valid || state.pending_exception) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_compare is not qualified in delay slots, with live LL, or while an exception is pending",
                     decoded.diagnostic);
      }
      if (count_clock == nullptr || count_clock->clock == nullptr ||
          !count_clock->clock->available() || !state.count_active_cycles_valid ||
          count_clock->active_cycle != state.count_active_cycles ||
          !state.cop0.count_epoch_valid) {
        return fault(state, FaultKind::InvalidCpuState, word, state.pc,
                     "mtc0_compare requires a bound Count clock, valid active-cycle state, and valid Count epoch",
                     decoded.diagnostic);
      }
      const auto current = count_clock->clock->read_count32_from_epoch(
          state.core, state.cop0.count_epoch_value,
          state.cop0.count_epoch_active_cycle,
          state.cop0.count_epoch_phase_numerator, count_clock->active_cycle);
      if (!current.ok()) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_compare cannot read current Count for deadline scheduling",
                     decoded.diagnostic);
      }
      const auto requested =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw));
      if (requested == current.count) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_compare equality with current Count is not hardware-qualified",
                     decoded.diagnostic);
      }
      const auto deadline = count_deadline_active_cycle(
          *count_clock->clock, state, current.count, requested);
      if (!deadline.has_value()) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "mtc0_compare cannot schedule an ambiguous timer deadline",
                     decoded.diagnostic);
      }
      state.cop0.compare = requested;
      state.cop0.compare_valid = true;
      state.cop0.timer_pending_valid = true;
      state.cop0.timer_pending = false;
      state.cop0.timer_deadline_active_cycle = *deadline;
      state.cop0.timer_deadline_valid = true;
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMtc0Cause: {
      // Original 6.61 ThreadMan at VA 0x10d0 reads Cause, ORs 0x200 and
      // writes it back with the latch suspended. InterruptMan start.S:154-162
      // acknowledges a software IP by an analogous read-modify-write. This
      // is an explicit source inference, not a generic PSP writable mask.
      constexpr std::uint32_t kSoftwarePendingMask = 0x00000300U;
      constexpr std::uint32_t kUnsupportedStatus = 0x0000001fU;
      if (state.cop0.interrupt_dispatch_profile !=
          Cop0InterruptDispatchProfile::InterruptMan01gSoftwareCauseRmw) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "MTC0 Cause requires the explicit source-backed software-IP RMW dispatch profile; HW-IRQ-001 remains open",
                     decoded.diagnostic);
      }
      if (state.core != CoreId::Main ||
          state.effective_privilege() != PrivilegeMode::Kernel ||
          !state.cop0.config_valid || state.cop0.config != 0x480U ||
          (state.cop0.status & kUnsupportedStatus) != 0U ||
          state.pending_exception || state.in_delay_slot || state.ll_valid ||
          state.cp0_status_readback_hazard ||
          !interrupt_latch_profile_enabled(state) ||
          !state.interrupt_control_valid || state.interrupt_control_enabled ||
          !interrupt_latch_mirror_consistent(state)) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "MTC0 Cause software-IP RMW requires Main kernel Config 0x480, a valid suspended Status.IE latch, and no exception, delay, LL or Status hazard",
                     decoded.diagnostic);
      }
      const auto effective_cause = cop0_effective_cause(state.cop0);
      if (!effective_cause.has_value()) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "MTC0 Cause software-IP RMW requires known effective timer pending state",
                     decoded.diagnostic);
      }
      const auto source = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto requested = state.read_gpr(source);
      if (((requested ^ *effective_cause) & ~kSoftwarePendingMask) != 0U) {
        return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                     "MTC0 Cause request changes bits outside software IP0/IP1; generic Cause write masks remain unqualified",
                     decoded.diagnostic);
      }
      // Timer pending and device-owned IPs remain in their authoritative
      // domains. In particular, never copy a synthesized timer IP7 into the
      // external Cause field, clear INTC IP2, or alter exception metadata.
      state.cop0.cause = (state.cop0.cause & ~kSoftwarePendingMask) |
                         (requested & kSoftwarePendingMask);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMfc0Status:
    case allegrex::InstructionId::kMfc0Cause:
    case allegrex::InstructionId::kMfc0Config:
    case allegrex::InstructionId::kMfc0Register24:
    case allegrex::InstructionId::kMfc0Epc:
    case allegrex::InstructionId::kMfc0Ebase:
    case allegrex::InstructionId::kMfc0ErrorEpc:
    case allegrex::InstructionId::kMtc0Status:
    case allegrex::InstructionId::kMtc0TagLo:
    case allegrex::InstructionId::kMtc0TagHi:
    case allegrex::InstructionId::kMtc0Epc:
    case allegrex::InstructionId::kMtc0Ebase:
    case allegrex::InstructionId::kMtc0ErrorEpc: {
      constexpr std::uint32_t kCoprocessor0Usable = 1U << 28U;
      constexpr std::uint32_t kExceptionLevel = 1U << 1U;
      constexpr std::uint32_t kErrorLevel = 1U << 2U;
      constexpr std::uint32_t kKsuMask = 3U << 3U;
      constexpr std::uint32_t kInterruptPendingMask = 0x0000ff00U;
      constexpr std::uint32_t kRebootStatusMask = 0xffbffff9U;
      if (id == allegrex::InstructionId::kMtc0Ebase ||
          (id == allegrex::InstructionId::kMfc0Ebase &&
           exception_control_profile_enabled(state))) {
        const auto guard = reject_exception_control_guard(
            state, word, decoded.diagnostic,
            id == allegrex::InstructionId::kMtc0Ebase);
        if (guard.status == StepStatus::Faulted) return guard;
      }
      if (state.effective_privilege() == PrivilegeMode::User &&
          (state.cop0.status & kCoprocessor0Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 0U);
      }
      const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
      if (id == allegrex::InstructionId::kMfc0Config) {
        const auto privilege = state.effective_privilege();
        if (state.core != CoreId::Main) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MFC0 Config is currently qualified only for the "
                       "Main core reviewed-profile seed; ME Config remains "
                       "open under HW-CP0-002",
                       decoded.diagnostic);
        }
        if (privilege != PrivilegeMode::Kernel) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MFC0 Config requires effective kernel privilege for "
                       "the reviewed-profile seed tranche; broader CP0 "
                       "privilege behavior remains open under HW-CP0-002",
                       decoded.diagnostic);
        }
        if (!state.cop0.config_valid) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MFC0 Config requires an explicit valid profile seed; "
                       "cold/reset Config is not claimed by HW-CP0-002",
                       decoded.diagnostic);
        }
        state.write_gpr(gpr, state.cop0.config);
        linear_advance(state, old_next_pc);
        break;
      }
      if (id == allegrex::InstructionId::kMfc0Register24) {
        const auto privilege = state.effective_privilege();
        if (state.core != CoreId::Main) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MFC0 CP0 register 24 is currently qualified only "
                       "for the Main core reviewed-profile seed; ME bank "
                       "state remains open under HW-CP0-RD24-20260906",
                       decoded.diagnostic);
        }
        if (privilege != PrivilegeMode::Kernel) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MFC0 CP0 register 24 requires effective kernel "
                       "privilege for the reviewed-profile seed tranche; "
                       "broader CP0 privilege behavior remains open under "
                       "HW-CP0-RD24-20260906",
                       decoded.diagnostic);
        }
        if (!state.cop0.register24_valid) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MFC0 CP0 register 24 requires an explicit valid "
                       "profile seed; cold/reset register 24 is not claimed "
                       "by HW-CP0-RD24-20260906",
                       decoded.diagnostic);
        }
        state.write_gpr(gpr, state.cop0.register24);
        linear_advance(state, old_next_pc);
        break;
      }
      if (id == allegrex::InstructionId::kMtc0Status) {
        const auto old_status = state.cop0.status;
        const auto requested = state.read_gpr(gpr);
        if (state.core != CoreId::Main) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 Status is currently qualified only for the Main "
                       "core reboot mask path; HW-CP0-001 keeps ME Status "
                       "writes open",
                       decoded.diagnostic);
        }
        if (state.effective_privilege() != PrivilegeMode::Kernel) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 Status requires effective kernel privilege for "
                       "the qualified reboot-mask and InterruptMan IM paths",
                       decoded.diagnostic);
        }
        if (state.in_delay_slot) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 Status in a delay slot is not hardware-qualified "
                       "under HW-CP0-001",
                       decoded.diagnostic);
        }
        if (state.cp0_status_readback_hazard) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 Status while a prior Status write still needs a "
                       "qualified CP0 hazard-clear path is not admitted under "
                       "HW-CP0-001",
                       decoded.diagnostic);
        }
        if (state.ll_valid) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 Status with a live LL reservation is not "
                       "hardware-qualified under HW-CP0-001",
                       decoded.diagnostic);
        }
        if ((old_status & kKsuMask) != 0U ||
            (requested & kKsuMask) != 0U) {
          const char* const message =
              status_im_profile_enabled(state)
                  ? "MTC0 Status qualified tranches require raw Status.KSU=0 "
                    "before and after the write; HW-CP0-001 and "
                    "HW-CP0-STATUS-IM-20260908 keep broader privilege "
                    "transitions open"
                  : "MTC0 Status reboot-mask tranche requires raw "
                    "Status.KSU=0 before and after the write; HW-CP0-001 "
                    "keeps broader privilege transitions open";
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc, message, decoded.diagnostic);
        }

        constexpr std::uint32_t kStatusImMask = 0x0000ff00U;
        constexpr std::uint32_t kStatusIm1 = 0x00000200U;
        constexpr std::uint32_t kStatusIm2 = 0x00000400U;
        constexpr std::uint32_t kStatusIm7 = 0x00008000U;
        const bool reboot_mask_write =
            requested == (old_status & kRebootStatusMask);
        // Group B interrupt-context Status forms (start.S:70-80, :751-754;
        // start.S:733-741 with intrExcepHandler2 at :719-725):
        //   entry:   Status := old | CU1        (0x20000000, before cfc1/ctc1)
        //   entry:   Status := old & 0x0FFFFFE0 (clear IE, EXL, ERL, KSU, CU)
        //   return:  Status := control2         (the word saved by excep.S,
        //                                        merged at start.S:751-754)
        // Bit 0 and the IM byte are measured immediately readable
        // (HW-MTIC-STATUS-IE-001, HW-CP0-STATUS-IM-20260908); the remaining
        // fields follow the same write path and are a stated inference, so
        // these forms raise no readback hazard.
        //   restore: Status := merge(control2, old) [| CU1] [| EXL]
        //            where merge keeps control2 everywhere except the IM byte
        //            and bit 19, which may come from either control2 or the
        //            current Status (the xor/ins/ins/xor idiom at
        //            start.S:400-405 and :751-754, then `| 0x20000000` at
        //            :408-409 and `ori 0x2` before the ERET at :455-456).
        constexpr std::uint32_t kStatusCu1 = 0x20000000U;
        constexpr std::uint32_t kInterruptContextClearMask = 0x0FFFFFE0U;
        constexpr std::uint32_t kStatusMergeMask = 0x0008FF00U;
        constexpr std::uint32_t kStatusExl = 0x00000002U;
        const bool dispatch_profile = interrupt_dispatch_profile_enabled(state);
        bool dispatch_restore = false;
        if (dispatch_profile && state.cop0.control2_valid) {
          constexpr std::uint32_t kFreeBits =
              kStatusMergeMask | kStatusCu1 | kStatusExl;
          const auto saved = state.cop0.control2;
          const bool base_matches =
              (requested & ~kFreeBits) == (saved & ~kFreeBits);
          const bool merge_matches =
              (requested & kStatusMergeMask) == (saved & kStatusMergeMask) ||
              (requested & kStatusMergeMask) == (old_status & kStatusMergeMask);
          const bool exl_matches =
              (requested & kStatusExl) == (saved & kStatusExl) ||
              (requested & kStatusExl) != 0U;
          dispatch_restore = base_matches && merge_matches && exl_matches;
        }
        const bool dispatch_write =
            dispatch_profile &&
            (requested == (old_status | kStatusCu1) ||
             requested == (old_status & kInterruptContextClearMask) ||
             dispatch_restore);
        const bool im_init_request =
            requested == ((old_status & ~kStatusImMask) | kStatusIm2);
        const auto im_or_bits = requested & ~old_status;
        const bool im_thread_enable_request =
            requested == (old_status | kStatusIm1) &&
            im_or_bits == kStatusIm1;
        const bool im_timer_enable_request =
            requested == (old_status | kStatusIm7) &&
            (old_status & kStatusIm2) != 0U;
        const bool im_enable_request =
            im_thread_enable_request || im_timer_enable_request;
        const bool status_noop_write = requested == old_status;
        const auto effective_cause = cop0_effective_cause(state.cop0);
        const bool pending_timer_status_im_form =
            !effective_cause.has_value() && status_im_profile_enabled(state) &&
            count_compare_profile_enabled(state) && state.interrupt_control_valid &&
            !state.interrupt_control_enabled &&
            (status_noop_write || im_init_request || im_thread_enable_request ||
             im_timer_enable_request);
        if (!dispatch_write && !effective_cause.has_value() &&
            !pending_timer_status_im_form) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 Status cannot prove absent Cause.IP bits because CP0 timer pending state is unknown",
                       decoded.diagnostic);
        }
        // The dispatch forms execute inside the interrupt handler with the
        // source still pending in Cause.IP2 until the handler acknowledges it
        // (memlmd_02.c:855-869), so the pending-IP rejection does not apply.
        if (!dispatch_write && effective_cause.has_value() &&
            (*effective_cause & kInterruptPendingMask) != 0U) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 Status with pending effective Cause.IP bits is not hardware-qualified under HW-CP0-001/HW-IRQ-002",
                       decoded.diagnostic);
        }

        bool im_profile_write = false;
        if (!reboot_mask_write && status_im_profile_enabled(state) &&
            (im_init_request || im_enable_request)) {
          if ((old_status & (kExceptionLevel | kErrorLevel)) != 0U ||
              (requested & (kExceptionLevel | kErrorLevel)) != 0U ||
              state.pending_exception) {
            return fault(state, FaultKind::UnimplementedInstruction, word,
                         state.pc,
                         "InterruptMan Status IM writes are not qualified "
                         "while an exception is pending or EXL/ERL is set",
                         decoded.diagnostic);
          }
          if (!state.interrupt_control_valid ||
              state.interrupt_control_enabled) {
            return fault(state, FaultKind::UnimplementedInstruction, word,
                         state.pc,
                         "InterruptMan Status IM profile requires an explicit "
                         "disabled interrupt latch",
                         decoded.diagnostic);
          }
          im_profile_write = true;
        }
        if (!reboot_mask_write && !im_profile_write && !dispatch_write) {
          const char* const message =
              status_im_profile_enabled(state)
                  ? "MTC0 Status request is outside the qualified reboot-mask "
                    "form Status := old & 0xffbffff9 or the opt-in "
                    "InterruptMan IM forms Status := (old & 0xffff00ff) | "
                    "0x400 / old | 0x200 / old | 0x8000; broader Status "
                    "writes remain open"
                  : "MTC0 Status request is outside the qualified reboot-mask "
                    "form Status := old & 0xffbffff9; HW-CP0-001 remains "
                    "open for broader writes";
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc, message, decoded.diagnostic);
        }
        state.cop0.status = requested;
        state.pending_exception =
            (requested & (kExceptionLevel | kErrorLevel)) != 0U;
        if (!im_profile_write && !dispatch_write) {
          state.cp0_status_readback_hazard =
              state.cp0_status_readback_hazard || requested != old_status;
        }
        if (interrupt_latch_profile_enabled(state)) {
          // HW-MTIC-STATUS-IE-001 Q2b/Q2c: an MTC0 Status that changes bit 0
          // is what mfic reads next. The admitted forms above never change
          // bit 0 in the canonical path, so this is the mirror staying exact.
          mirror_interrupt_latch_from_status(state);
        }
      } else if (id == allegrex::InstructionId::kMtc0TagLo ||
                 id == allegrex::InstructionId::kMtc0TagHi) {
        const auto requested = state.read_gpr(gpr);
        if (state.core != CoreId::Main) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 TagLo/TagHi zero writes are currently qualified "
                       "only for the Main core L1 I-cache zero-tag path",
                       decoded.diagnostic);
        }
        if (state.effective_privilege() != PrivilegeMode::Kernel) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 TagLo/TagHi zero writes require effective "
                       "kernel privilege for the L1 I-cache zero-tag path",
                       decoded.diagnostic);
        }
        if (requested != 0U) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MTC0 TagLo/TagHi currently admits only source GPR "
                       "value zero before the paired indexed CACHE1/CACHE3 "
                       "path",
                       decoded.diagnostic);
        }
        if (id == allegrex::InstructionId::kMtc0TagLo) {
          state.cop0.tag_lo = 0U;
          state.cop0.tag_lo_valid = true;
        } else {
          state.cop0.tag_hi = 0U;
          state.cop0.tag_hi_valid = true;
        }
      } else if (id == allegrex::InstructionId::kMtc0Epc) {
        state.cop0.epc = state.read_gpr(gpr);
      } else if (id == allegrex::InstructionId::kMtc0Ebase) {
        const auto requested = state.read_gpr(gpr);
        if (!aligned_word_pointer(requested)) {
          return fault_exception_control_profile(
              state, word, decoded.diagnostic,
              "MTC0 data register 25 admits only nonzero word-aligned ExceptionMan entry pointers");
        }
        state.cop0.exception_base = requested;
        state.cop0.exception_base_valid = true;
      } else if (id == allegrex::InstructionId::kMtc0ErrorEpc) {
        state.cop0.error_epc = state.read_gpr(gpr);
      } else {
        if (id == allegrex::InstructionId::kMfc0Status &&
            state.cp0_status_readback_hazard) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "MFC0 Status after MTC0 Status requires a qualified "
                       "CP0 hazard-clear path; HW-CP0-001 remains open",
                       decoded.diagnostic);
        }
        if (id == allegrex::InstructionId::kMfc0Ebase &&
            exception_control_profile_enabled(state)) {
          if (!state.cop0.exception_base_valid) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "MFC0 data register 25 requires a prior valid ExceptionMan entry write");
          }
        }
        std::uint32_t cause_value = 0U;
        if (id == allegrex::InstructionId::kMfc0Cause) {
          const auto effective_cause = cop0_effective_cause(state.cop0);
          if (!effective_cause.has_value()) {
            return fault(state, FaultKind::UnimplementedInstruction, word,
                         state.pc,
                         "MFC0 Cause cannot observe unknown CP0 timer pending state",
                         decoded.diagnostic);
          }
          cause_value = *effective_cause;
        }
        const std::uint32_t value =
            id == allegrex::InstructionId::kMfc0Status
                ? state.cop0.status
                : (id == allegrex::InstructionId::kMfc0Cause
                       ? cause_value
                       : (id == allegrex::InstructionId::kMfc0Epc
                              ? state.cop0.epc
                              : (id == allegrex::InstructionId::kMfc0Ebase
                                     ? state.cop0.exception_base
                                     : state.cop0.error_epc)));
        state.write_gpr(gpr, value);
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMfc0Cpuid: {
      // CP0 state register 22: CPU ID (uOFW common.S: 0 = Main, 1 = ME).
      // Read-only executable; the value derives from the executing profile.
      constexpr std::uint32_t kCoprocessor0Usable = 1U << 28U;
      if (state.effective_privilege() == PrivilegeMode::User &&
          (state.cop0.status & kCoprocessor0Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 0U);
      }
      const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
      state.write_gpr(gpr,
                      state.core == CoreId::MediaEngine ? 1U : 0U);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kCfc0:
    case allegrex::InstructionId::kCtc0: {
      // Control index 13 remains the firmware-owned interrupt-context latch.
      // The opt-in ExceptionMan COP0 init profile additionally admits only
      // the bounded startup writes to control index 8 and indices 9, 18, and zero control
      // index 25, plus CFC0 25 after the zero latch is valid. The separate
      // InterruptMan COP0 init profile admits firmware-owned control12 syscall-table
      // and control16 TCB pointer storage plus value-form startup writes to
      // control14/control15.
      // Reset values, write masks, hazards, and other control indices fail closed.
      constexpr std::uint32_t kCoprocessor0Usable = 1U << 28U;
      const auto control_index =
          static_cast<std::uint8_t>(decoded.operands[1].raw);
      const bool dispatch_read = id == allegrex::InstructionId::kCfc0;
      if (interrupt_dispatch_profile_enabled(state) &&
          (dispatch_context_control_index(control_index) ||
           control_index == 8U || (control_index == 14U && dispatch_read))) {
        // Exception-path context storage. These run with EXL set and possibly
        // with a live LL reservation held by the interrupted code, so neither
        // is a precondition; only the Main core in kernel mode is.
        if (state.core != CoreId::Main) {
          return fault_exception_control_profile(
              state, word, decoded.diagnostic,
              "interrupt dispatch context registers are qualified only for the Main core");
        }
        if (state.effective_privilege() != PrivilegeMode::Kernel) {
          return fault_exception_control_profile(
              state, word, decoded.diagnostic,
              "interrupt dispatch context registers require effective kernel privilege");
        }
        const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
        std::uint32_t* storage = nullptr;
        bool* valid = nullptr;
        switch (control_index) {
          case 0U: storage = &state.cop0.control0; valid = &state.cop0.control0_valid; break;
          case 2U: storage = &state.cop0.control2; valid = &state.cop0.control2_valid; break;
          case 3U: storage = &state.cop0.control3; valid = &state.cop0.control3_valid; break;
          case 4U: storage = &state.cop0.control4; valid = &state.cop0.control4_valid; break;
          case 5U: storage = &state.cop0.control5; valid = &state.cop0.control5_valid; break;
          case 8U: storage = &state.cop0.control8; valid = &state.cop0.control8_valid; break;
          case 14U: storage = &state.cop0.control14; valid = &state.cop0.control14_valid; break;
          default: storage = &state.cop0.control23; valid = &state.cop0.control23_valid; break;
        }
        if (dispatch_read) {
          if (!*valid) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CFC0 of an interrupt dispatch context register requires a prior guest write or explicit seed; reset values are not claimed");
          }
          state.write_gpr(gpr, *storage);
        } else {
          if (control_index == 8U && state.read_gpr(gpr) != 0U &&
              !aligned_word_pointer(state.read_gpr(gpr))) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CTC0 control 8 admits only the startup zero clear or a word-aligned interrupt context pointer");
          }
          *storage = state.read_gpr(gpr);
          *valid = true;
        }
        linear_advance(state, old_next_pc);
        break;
      }
      if ((control_index == 12U || control_index == 14U || control_index == 15U ||
           control_index == 16U) &&
          interrupt_control_profile_enabled(state)) {
        const auto guard = reject_interruptman_control_guard(
            state, word, decoded.diagnostic,
            id == allegrex::InstructionId::kCtc0);
        if (guard.status == StepStatus::Faulted) return guard;
        const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
        if (id == allegrex::InstructionId::kCfc0) {
          if (control_index != 12U && control_index != 16U) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CFC0 control 14/15 reads are not qualified by the InterruptMan init profile");
          }
          if (control_index == 12U && !state.cop0.control12_valid) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CFC0 control 12 requires a prior valid InterruptMan syscall-table write");
          }
          if (control_index == 16U && !state.cop0.control16_valid) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CFC0 control 16 requires a prior valid InterruptMan TCB write");
          }
          state.write_gpr(gpr, control_index == 12U ? state.cop0.control12
                                                     : state.cop0.control16);
          linear_advance(state, old_next_pc);
          break;
        }
        const auto requested = state.read_gpr(gpr);
        if (control_index == 12U) {
          state.cop0.control12 = requested;
          state.cop0.control12_valid = true;
        } else if (control_index == 16U) {
          if (!aligned_word_pointer(requested)) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CTC0 control 16 admits only nonzero word-aligned ThreadMan TCB pointers");
          }
          state.cop0.control16 = requested;
          state.cop0.control16_valid = true;
        } else if (control_index == 14U) {
          if (!aligned_word_pointer(requested)) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CTC0 control 14 admits only nonzero word-aligned InterruptMan kernel stack pointers");
          }
          state.cop0.control14 = requested;
          state.cop0.control14_valid = true;
        } else {
          if (requested != 0U) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CTC0 control 15 admits only the InterruptMan zero user-stack write");
          }
          state.cop0.control15 = 0U;
          state.cop0.control15_valid = true;
        }
        linear_advance(state, old_next_pc);
        break;
      }
      if (control_index != 13U && exception_control_profile_enabled(state)) {
        const auto guard = reject_exception_control_guard(
            state, word, decoded.diagnostic,
            id == allegrex::InstructionId::kCtc0);
        if (guard.status == StepStatus::Faulted) return guard;
      }
      if (state.effective_privilege() == PrivilegeMode::User &&
          (state.cop0.status & kCoprocessor0Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 0U);
      }
      const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
      if (control_index == 13U) {
        if (id == allegrex::InstructionId::kCfc0) {
          state.write_gpr(gpr, state.cop0.interrupt_context);
        } else {
          state.cop0.interrupt_context = state.read_gpr(gpr);
        }
        linear_advance(state, old_next_pc);
        break;
      }
      if (!exception_control_profile_enabled(state)) {
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     state.pc,
                     "COP0 control index outside the firmware-pinned "
                     "interrupt-context latch",
                     decoded.diagnostic);
      }
      if (id == allegrex::InstructionId::kCfc0) {
        if (control_index == 8U) {
          return fault_exception_control_profile(
              state, word, decoded.diagnostic,
              "CFC0 control 8 readback is not qualified by the ExceptionMan init profile");
        } else if (control_index == 25U) {
          if (!state.cop0.control25_valid || state.cop0.control25 != 0U) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CFC0 control 25 requires a prior valid ExceptionMan zero-profiler write");
          }
          state.write_gpr(gpr, 0U);
        } else if (control_index == 9U || control_index == 18U) {
          return fault_exception_control_profile(
              state, word, decoded.diagnostic,
              "CFC0 control 9/18 reads are not qualified by the ExceptionMan init profile");
        } else {
          return fault_exception_control_profile(
              state, word, decoded.diagnostic,
              "CFC0 control index is outside the ExceptionMan init profile");
        }
      } else {
        const auto requested = state.read_gpr(gpr);
        if (control_index == 8U) {
          if (requested != 0U) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CTC0 control 8 admits only the reached zero exception-table write");
          }
          state.cop0.control8 = 0U;
          state.cop0.control8_valid = true;
        } else if (control_index == 25U) {
          if (requested != 0U) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CTC0 control 25 admits only the ExceptionMan zero-profiler write");
          }
          state.cop0.control25 = 0U;
          state.cop0.control25_valid = true;
        } else if (control_index == 9U) {
          if (!aligned_word_pointer(requested)) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CTC0 control 9 admits only nonzero word-aligned NMI handler pointers");
          }
          state.cop0.control9 = requested;
          state.cop0.control9_valid = true;
        } else if (control_index == 18U) {
          if (requested != 0U && (requested & 3U) != 0U) {
            return fault_exception_control_profile(
                state, word, decoded.diagnostic,
                "CTC0 control 18 admits only zero or word-aligned NMI table pointers");
          }
          state.cop0.control18 = requested;
          state.cop0.control18_valid = true;
        } else {
          return fault_exception_control_profile(
              state, word, decoded.diagnostic,
              "CTC0 control index is outside the ExceptionMan init profile");
        }
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kEret: {
      constexpr std::uint32_t kCoprocessor0Usable = 1U << 28U;
      constexpr std::uint32_t kExceptionLevel = 1U << 1U;
      constexpr std::uint32_t kErrorLevel = 1U << 2U;
      constexpr std::uint32_t kKsuMask = 3U << 3U;
      if (state.effective_privilege() == PrivilegeMode::User &&
          (state.cop0.status & kCoprocessor0Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 0U);
      }
      const bool error_return = (state.cop0.status & kErrorLevel) != 0U;
      const auto target = error_return ? state.cop0.error_epc : state.cop0.epc;
      const auto new_status =
          state.cop0.status & ~(error_return ? kErrorLevel : kExceptionLevel);
      if ((new_status & (kExceptionLevel | kErrorLevel)) == 0U) {
        const auto ksu = (new_status & kKsuMask) >> 3U;
        if (ksu != 0U && ksu != 2U) {
          return fault(state, FaultKind::InvalidCpuState, word, state.pc,
                       "ERET would expose an unsupported Status.KSU encoding",
                       decoded.diagnostic);
        }
      }
      state.cop0.status = new_status;
      state.pc = target;
      state.next_pc = target + 4U;
      state.in_delay_slot = false;
      state.delay_slot_owner_pc = 0U;
      state.ll_valid = false;
      state.pending_exception =
          (new_status & (kExceptionLevel | kErrorLevel)) != 0U;
      break;
    }
    case allegrex::InstructionId::kMfc1:
    case allegrex::InstructionId::kMtc1: {
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto fpr = static_cast<std::uint8_t>(decoded.operands[1].raw);
      if (id == allegrex::InstructionId::kMfc1) {
        state.write_gpr(gpr, state.read_fpr(fpr));
      } else {
        state.write_fpr(fpr, state.read_gpr(gpr));
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMovs: {
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto source =
          static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto destination =
          static_cast<std::uint8_t>(decoded.operands[1].raw);
      state.write_fpr(destination, state.read_fpr(source));
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kAbss:
    case allegrex::InstructionId::kNegs: {
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto source =
          static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto destination =
          static_cast<std::uint8_t>(decoded.operands[1].raw);
      const auto operand = state.read_fpr(source);
      // HW-FPU-002 (SPECIFIED): pspautotests fpu.c's isOperandOkay skips NaN
      // for every unary op and its comment says NaN "just crash[es]" on
      // hardware, so ISA-level NaN behavior is corpus-unrepresented. Fail
      // closed rather than guess; infinities and signed zeros are
      // corpus-covered and execute below as pure bit ops.
      if (fpu::is_nan_word(operand)) {
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     state.pc,
                     "ABS.S/NEG.S NaN operand is corpus-unrepresented",
                     decoded.diagnostic);
      }
      const auto result = id == allegrex::InstructionId::kAbss
                              ? fpu::abs_s(operand)
                              : fpu::neg_s(operand);
      state.write_fpr(destination, result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kCfs:
    case allegrex::InstructionId::kCuns:
    case allegrex::InstructionId::kCeqs:
    case allegrex::InstructionId::kCueqs:
    case allegrex::InstructionId::kColts:
    case allegrex::InstructionId::kCults:
    case allegrex::InstructionId::kColes:
    case allegrex::InstructionId::kCules:
    case allegrex::InstructionId::kCsfs:
    case allegrex::InstructionId::kCngles:
    case allegrex::InstructionId::kCseqs:
    case allegrex::InstructionId::kCngls:
    case allegrex::InstructionId::kClts:
    case allegrex::InstructionId::kCnges:
    case allegrex::InstructionId::kCles:
    case allegrex::InstructionId::kCngts: {
      // C.cond.S: the second promoted scalar-COP1 slice. All 16 predicates
      // write only FCC0 (fcr31 bit 23), preserving every other fcr31 bit;
      // flag/cause/enable semantics stay open under HW-FPU-001. Unlike
      // ABS.S/NEG.S, NaN operands ARE corpus-represented for compares
      // (refs/pspautotests/tests/cpu/fpu/fpu.expected's testCompare exercises
      // NAN against every one of the 16 predicates), so there is no NaN
      // gate here.
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      // Row operand order is (FT, FS): operands[0] is FT (bits 20..16),
      // operands[1] is FS (bits 15..11). C.cond.S compares FS against FT.
      const auto ft = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto fs = static_cast<std::uint8_t>(decoded.operands[1].raw);
      const auto left = state.read_fpr(fs);
      const auto right = state.read_fpr(ft);
      const auto ordering = fpu::compare_s(left, right);
      const bool less = ordering == fpu::CompareResult::kLess;
      const bool equal = ordering == fpu::CompareResult::kEqual;
      const bool unordered = ordering == fpu::CompareResult::kUnordered;
      // MIPS-IV C.cond.S predicate encoding, transcribed and verified
      // against every row of fpu.expected's testCompare matrix (all 16
      // predicates over (0,0), (1,1), (1,2), (1,-2), (NAN,1), (inf,1),
      // (1,NAN), (1,inf)): funct bit 3 selects signaling-vs-quiet exception
      // behavior only (not implemented here, HW-FPU-001); bit 2 selects
      // `less`, bit 1 selects `equal`, bit 0 selects `unordered`.
      bool condition = false;
      switch (id) {
        case allegrex::InstructionId::kCfs:
        case allegrex::InstructionId::kCsfs:
          condition = false;
          break;
        case allegrex::InstructionId::kCuns:
        case allegrex::InstructionId::kCngles:
          condition = unordered;
          break;
        case allegrex::InstructionId::kCeqs:
        case allegrex::InstructionId::kCseqs:
          condition = equal;
          break;
        case allegrex::InstructionId::kCueqs:
        case allegrex::InstructionId::kCngls:
          condition = equal || unordered;
          break;
        case allegrex::InstructionId::kColts:
        case allegrex::InstructionId::kClts:
          condition = less;
          break;
        case allegrex::InstructionId::kCults:
        case allegrex::InstructionId::kCnges:
          condition = less || unordered;
          break;
        case allegrex::InstructionId::kColes:
        case allegrex::InstructionId::kCles:
          condition = less || equal;
          break;
        case allegrex::InstructionId::kCules:
        case allegrex::InstructionId::kCngts:
          condition = less || equal || unordered;
          break;
        default:
          break;
      }
      constexpr std::uint32_t kFcc0Bit = 1U << 23U;
      if (condition) {
        state.cop1.fcr31 |= kFcc0Bit;
      } else {
        state.cop1.fcr31 &= ~kFcc0Bit;
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kTruncws:
    case allegrex::InstructionId::kCeilws:
    case allegrex::InstructionId::kFloorws:
    case allegrex::InstructionId::kCvtws: {
      // TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S: the third promoted scalar-COP1
      // slice. All four convert a raw single word to a raw signed-32-bit
      // integer word (fpu_math.hpp's convert_s_to_w), never through a host
      // float/int cast. NaN results are corpus-proven (fpu.expected: NaN
      // saturates to 2147483647 for every one of these ops), so unlike
      // ABS.S/NEG.S there is no NaN gate. TRUNC/CEIL/FLOOR always apply
      // their fixed rounding rule regardless of FCR31; only CVT.W.S reads
      // the current rounding mode from fcr31 bits 1..0 (verified against
      // fpu.c's cvtws()/fpu.expected's rounding-mode rows). None of the four
      // write fcr31.
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto source = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto destination =
          static_cast<std::uint8_t>(decoded.operands[1].raw);
      const auto operand = state.read_fpr(source);
      fpu::RoundingMode rm;
      switch (id) {
        case allegrex::InstructionId::kTruncws:
          rm = fpu::RoundingMode::kRoundToZero;
          break;
        case allegrex::InstructionId::kCeilws:
          rm = fpu::RoundingMode::kRoundUp;
          break;
        case allegrex::InstructionId::kFloorws:
          rm = fpu::RoundingMode::kRoundDown;
          break;
        case allegrex::InstructionId::kCvtws:
        default:
          rm = fpu::rounding_mode_from_fcr31(state.cop1.fcr31);
          break;
      }
      const auto result = fpu::convert_s_to_w(operand, rm);
      state.write_fpr(destination, result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kCvtsw: {
      // CVT.S.W: the fifth row of the third promoted scalar-COP1 slice.
      // Converts a raw signed-32-bit integer word to a raw single word
      // (fpu_math.hpp's convert_w_to_s), applying the current fcr31
      // rounding mode per the MIPS IV CVT.fmt specification (not directly
      // corpus-exercised; see convert_w_to_s). Every int32 magnitude is
      // representable, so there is no saturation/NaN case. fcr31 is read,
      // never written.
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto source = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto destination =
          static_cast<std::uint8_t>(decoded.operands[1].raw);
      const auto operand = state.read_fpr(source);
      const auto rm = fpu::rounding_mode_from_fcr31(state.cop1.fcr31);
      const auto result = fpu::convert_w_to_s(operand, rm);
      state.write_fpr(destination, result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kAdds:
    case allegrex::InstructionId::kSubs:
    case allegrex::InstructionId::kMuls:
    case allegrex::InstructionId::kDivs: {
      // ADD.S/SUB.S/MUL.S/DIV.S: the fourth and final promoted scalar-COP1
      // slice (cop1_arith_v1). Row operand order is (FT, FS, FD): fpu.c's
      // inline asm ("add.s %0, %1, %2" : "=f"(result) : "f"(x), "f"(y)))
      // computes fd = fs OP ft with fs bound to the first printed operand
      // (x) and ft to the second (y) -- verified against fpu.expected's
      // asymmetric rows (e.g. div.s 1.0, 2.0 => 0.500000, never 2.0).
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto ft = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto fs = static_cast<std::uint8_t>(decoded.operands[1].raw);
      const auto fd = static_cast<std::uint8_t>(decoded.operands[2].raw);
      const auto left = state.read_fpr(fs);
      const auto right = state.read_fpr(ft);
      // Gate predicates transcribed from fpu.c's isOperandOkay/
      // areOperandsOkay: NaN operands, both-infinite for add/sub, 0*inf for
      // mul, divisor-zero or inf/inf for div are corpus-unrepresented and
      // fail closed rather than guess (HW-FPU-002/HW-FPU-003).
      bool gated = false;
      const char* gate_message = nullptr;
      switch (id) {
        case allegrex::InstructionId::kAdds:
          gated = fpu::gate_add(left, right);
          gate_message = "ADD.S NaN or both-infinite operand is corpus-unrepresented";
          break;
        case allegrex::InstructionId::kSubs:
          gated = fpu::gate_sub(left, right);
          gate_message = "SUB.S NaN or both-infinite operand is corpus-unrepresented";
          break;
        case allegrex::InstructionId::kMuls:
          gated = fpu::gate_mul(left, right);
          gate_message = "MUL.S NaN or zero-times-infinity operand is corpus-unrepresented";
          break;
        case allegrex::InstructionId::kDivs:
        default:
          gated = fpu::gate_div(left, right);
          gate_message = "DIV.S NaN, zero divisor, or infinity/infinity operand is corpus-unrepresented";
          break;
      }
      if (gated) {
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     state.pc, gate_message, decoded.diagnostic);
      }
      // RM-aware per the same fcr31 bits 1..0 mechanism CVT.W.S already
      // reads. The corpus proves RM-sensitivity for MUL.S only
      // (testRoundingMul); applying the identical mechanism to the other
      // three is a single-mechanism judgment call, not a per-op invention --
      // the alternative (hardcoding RN for the others) would contradict the
      // one proven mechanism without any corpus evidence either way. None of
      // the four writes fcr31.
      const auto rm = fpu::rounding_mode_from_fcr31(state.cop1.fcr31);
      const auto flush_subnormal =
          fpu::flush_to_zero_from_fcr31(state.cop1.fcr31);
      fpu::ArithResult result{};
      switch (id) {
        case allegrex::InstructionId::kAdds:
          result = fpu::add_s(left, right, rm, flush_subnormal);
          break;
        case allegrex::InstructionId::kSubs:
          result = fpu::sub_s(left, right, rm, flush_subnormal);
          break;
        case allegrex::InstructionId::kMuls:
          result = fpu::mul_s(left, right, rm, flush_subnormal);
          break;
        case allegrex::InstructionId::kDivs:
        default:
          result = fpu::div_s(left, right, rm, flush_subnormal);
          break;
      }
      if (result.overflow) {
        // HW-FPU-003 (SPECIFIED): the locked corpus's largest operand
        // magnitude (2e7) never drives an overflow-producing result value,
        // and fcr.c only ever records FLAG state, never the result. Fail
        // closed rather than fabricate an overflow encoding.
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     state.pc,
                     "scalar COP1 arithmetic overflow result value is corpus-unrepresented",
                     decoded.diagnostic);
      }
      state.write_fpr(fd, result.word);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSqrts: {
      // SQRT.S: the fifth row of the fourth promoted scalar-COP1 slice.
      // Row operand order is (FS, FD).
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto fs = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto fd = static_cast<std::uint8_t>(decoded.operands[1].raw);
      const auto operand = state.read_fpr(fs);
      // fpu.c's isOperandOkay skips sqrt for any a1 <= 0 (negative operands
      // AND +0.0); NaN is separately excluded for every op. +infinity is NOT
      // skipped and is corpus-covered (sqrt(inf) => inf).
      if (fpu::gate_sqrt(operand)) {
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     state.pc,
                     "SQRT.S NaN, negative, or zero operand is corpus-unrepresented",
                     decoded.diagnostic);
      }
      const auto rm = fpu::rounding_mode_from_fcr31(state.cop1.fcr31);
      const auto flush_subnormal =
          fpu::flush_to_zero_from_fcr31(state.cop1.fcr31);
      const auto result = fpu::sqrt_s(operand, rm, flush_subnormal);
      if (result.overflow) {
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     state.pc,
                     "SQRT.S overflow result value is corpus-unrepresented",
                     decoded.diagnostic);
      }
      state.write_fpr(fd, result.word);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kCfc1Fcr0:
    case allegrex::InstructionId::kCfc1Fcr25:
    case allegrex::InstructionId::kCfc1Fcr26:
    case allegrex::InstructionId::kCfc1Fcr27:
    case allegrex::InstructionId::kCfc1Fcr28:
    case allegrex::InstructionId::kCfc1Fcr31:
    case allegrex::InstructionId::kCtc1Fcr0: {
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
      if (id != allegrex::InstructionId::kCtc1Fcr0) {
        const std::uint32_t value =
            id == allegrex::InstructionId::kCfc1Fcr0
                ? 0x00003351U
                : (id == allegrex::InstructionId::kCfc1Fcr31
                       ? state.cop1.fcr31
                       : 0U);
        state.write_gpr(gpr, value);
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kCtc1Fcr31: {
      // CTC1-to-FCR31: the fifth promoted scalar-COP1 slice, and a PARTIAL
      // admission in the default CorpusPartial profile. The separate fixed
      // ControlTransport profile below admits cause-clear writes and rejects
      // all subsequent scalar computations. The corpus-proven mask (fpu_math.hpp's
      // kFcr31ProvenWritableMask, transcribed from fcr.expected's
      // updatefcr31 sequence) always executes as a full-register write --
      // every bit outside the mask reads back as zero, matching hardware.
      // A write that would leave any exception-ENABLE bit (bits 11..7)
      // nonzero fails closed instead: fcr.c never arms an enable and then
      // triggers the corresponding trap, so the write-before-floating-point-
      // exception path stays corpus-unrepresented (HW-FPU-001). Our
      // arithmetic ops never write cause/flag bits, so an enabled trap on
      // (e.g.) inexact would make real hardware jump to a handler while this
      // runtime simply returns a value -- invented behavior -- hence the
      // gate. Writes with zero enables execute; writes that would set one or
      // more enables fault rather than silently discard the requested trap
      // arming.
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto written = state.read_gpr(gpr);
      if (scalar_cop1_profile_ == ScalarCop1Profile::ControlTransport) {
        // fcr.expected proves full enable-field readback and subsequent
        // control transport. This profile admits only cause-clear writes;
        // it never runs scalar computation, so no armed exception is lost.
        // E (bit17) is explicitly unrepresented/dangerous in fcr.c.
        constexpr std::uint32_t kCauseAndUnimplemented = 0x0003f000U;
        if ((written & kCauseAndUnimplemented) != 0U) {
          return fault(state, FaultKind::UnimplementedInstruction, word,
                       state.pc,
                       "control-transport FCR31 write requires clear cause/E bits; "
                       "immediate floating-point exception behavior is unsupported",
                       decoded.diagnostic);
        }
      } else if ((written & fpu::kFcr31EnableFieldMask) != 0U) {
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     state.pc,
                     "CTC1 FCR31 write would enable a floating-point "
                     "exception, which is corpus-unrepresented",
                     decoded.diagnostic);
      }
      state.cop1.fcr31 = written & fpu::kFcr31ProvenWritableMask;
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMfv:
    case allegrex::InstructionId::kMtv: {
      constexpr std::uint32_t kCoprocessor2Usable = 1U << 30U;
      if ((state.cop0.status & kCoprocessor2Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 2U);
      }
      const auto gpr = static_cast<std::uint8_t>(decoded.operands[0].raw);
      const auto vpr = static_cast<std::uint8_t>(decoded.operands[1].raw);
      if (id == allegrex::InstructionId::kMfv) {
        if (!state.vpr_is_valid(vpr)) {
          return fault(state, FaultKind::UnpredictableInstruction, word,
                       state.pc, "fail-closed MFV read of undefined reset VPR",
                       decoded.diagnostic);
        }
        state.write_gpr(gpr, state.read_vpr(vpr));
      } else {
        state.write_vpr(vpr, state.read_gpr(gpr));
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kVpfxs:
    case allegrex::InstructionId::kVpfxt:
    case allegrex::InstructionId::kVpfxd: {
      constexpr std::uint32_t kCoprocessor2Usable = 1U << 30U;
      if ((state.cop0.status & kCoprocessor2Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 2U);
      }
      auto* prefix = id == allegrex::InstructionId::kVpfxs
                         ? &state.vfpu.source_prefix
                         : (id == allegrex::InstructionId::kVpfxt
                                ? &state.vfpu.target_prefix
                                : &state.vfpu.destination_prefix);
      prefix->raw = decoded.operands[0].raw;
      prefix->valid = true;
      prefix->pending = true;
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSll:
      state.write_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw),
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw))
              << decoded.operands[2].raw);
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kSrl:
    case allegrex::InstructionId::kRotr:
    case allegrex::InstructionId::kSra: {
      const auto value = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto amount = decoded.operands[2].raw;
      const auto result = id == allegrex::InstructionId::kSrl
                              ? value >> amount
                          : id == allegrex::InstructionId::kRotr
                              ? rotate_right(value, amount)
                              : shift_right_arithmetic(value, amount);
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                      result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSllv:
    case allegrex::InstructionId::kSrlv:
    case allegrex::InstructionId::kRotrv:
    case allegrex::InstructionId::kSrav: {
      const auto amount = state.read_gpr(
                              static_cast<std::uint8_t>(
                                  decoded.operands[0].raw)) &
                          31U;
      const auto value = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw));
      const auto result = id == allegrex::InstructionId::kSllv
                              ? value << amount
                          : id == allegrex::InstructionId::kSrlv
                              ? value >> amount
                          : id == allegrex::InstructionId::kRotrv
                              ? rotate_right(value, amount)
                              : shift_right_arithmetic(value, amount);
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[2].raw),
                      result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMovz:
    case allegrex::InstructionId::kMovn: {
      const auto source = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto condition = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw));
      const bool write = id == allegrex::InstructionId::kMovz
                             ? condition == 0U
                             : condition != 0U;
      if (write) {
        state.write_gpr(static_cast<std::uint8_t>(decoded.operands[2].raw),
                        source);
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kClz:
    case allegrex::InstructionId::kClo: {
      const auto value = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      state.write_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw),
          leading_bits(value, id == allegrex::InstructionId::kClo));
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMfhi:
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw),
                      state.hi);
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kMthi:
      state.hi = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kMflo:
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw),
                      state.lo);
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kMtlo:
      state.lo = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kMult:
    case allegrex::InstructionId::kMultu: {
      const auto left = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto right = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw));
      const auto product = id == allegrex::InstructionId::kMult
                               ? signed_product(left, right)
                               : static_cast<std::uint64_t>(left) * right;
      write_hilo(state, product);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kMadd:
    case allegrex::InstructionId::kMaddu:
    case allegrex::InstructionId::kMsub:
    case allegrex::InstructionId::kMsubu: {
      const auto left = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto right = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw));
      const bool signed_operation =
          id == allegrex::InstructionId::kMadd ||
          id == allegrex::InstructionId::kMsub;
      const auto product = signed_operation
                               ? signed_product(left, right)
                               : static_cast<std::uint64_t>(left) * right;
      const bool subtract = id == allegrex::InstructionId::kMsub ||
                            id == allegrex::InstructionId::kMsubu;
      write_hilo(state, subtract ? hilo_value(state) - product
                                 : hilo_value(state) + product);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kDiv:
    case allegrex::InstructionId::kDivu: {
      const auto numerator = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto denominator = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw));
      if (id == allegrex::InstructionId::kDivu) {
        state.hi = denominator == 0U ? numerator : numerator % denominator;
        state.lo = denominator == 0U
                       ? (numerator <= 0xffffU ? 0xffffU : 0xffffffffU)
                       : numerator / denominator;
      } else {
        const auto signed_numerator = signed_gpr(numerator);
        const auto signed_denominator = signed_gpr(denominator);
        if (denominator == 0U) {
          state.hi = numerator;
          state.lo = signed_numerator < 0 ? 1U : 0xffffffffU;
        } else if (numerator == 0x80000000U &&
                   denominator == 0xffffffffU) {
          // The host division would overflow. Use the separately captured
          // PSP HI/LO result without invoking host UB.
          state.hi = 0U;
          state.lo = 0x80000000U;
        } else {
          state.hi = static_cast<std::uint32_t>(signed_numerator %
                                                signed_denominator);
          state.lo = static_cast<std::uint32_t>(signed_numerator /
                                                signed_denominator);
        }
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kAdd:
    case allegrex::InstructionId::kAddu:
    case allegrex::InstructionId::kSub:
    case allegrex::InstructionId::kSubu: {
      const auto left = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto right = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw));
      const bool subtract = id == allegrex::InstructionId::kSub ||
                            id == allegrex::InstructionId::kSubu;
      const auto result = subtract ? left - right : left + right;
      const bool trapping = id == allegrex::InstructionId::kAdd ||
                            id == allegrex::InstructionId::kSub;
      const bool overflow =
          subtract ? signed_subtract_overflows(left, right, result)
                   : signed_add_overflows(left, right, result);
      if (trapping && overflow) {
        return enter_exception(state, ExceptionCode::ArithmeticOverflow,
                               word, decoded.instruction);
      }
      state.write_gpr(
          static_cast<std::uint8_t>(decoded.operands[2].raw), result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kAnd:
    case allegrex::InstructionId::kOr:
    case allegrex::InstructionId::kXor:
    case allegrex::InstructionId::kNor:
    case allegrex::InstructionId::kSlt:
    case allegrex::InstructionId::kSltu:
    case allegrex::InstructionId::kMax:
    case allegrex::InstructionId::kMin: {
      const auto left = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto right = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw));
      std::uint32_t result = 0U;
      switch (id) {
        case allegrex::InstructionId::kAnd:
          result = left & right;
          break;
        case allegrex::InstructionId::kOr:
          result = left | right;
          break;
        case allegrex::InstructionId::kXor:
          result = left ^ right;
          break;
        case allegrex::InstructionId::kNor:
          result = ~(left | right);
          break;
        case allegrex::InstructionId::kSlt:
          result = signed_gpr(left) < signed_gpr(right) ? 1U : 0U;
          break;
        case allegrex::InstructionId::kSltu:
          result = left < right ? 1U : 0U;
          break;
        case allegrex::InstructionId::kMax:
          result = signed_gpr(left) >= signed_gpr(right) ? left : right;
          break;
        case allegrex::InstructionId::kMin:
          result = signed_gpr(left) <= signed_gpr(right) ? left : right;
          break;
        default:
          break;
      }
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[2].raw),
                      result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kAddi:
    case allegrex::InstructionId::kAddiu: {
      const auto left = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto right =
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      const auto result = left + right;
      if (id == allegrex::InstructionId::kAddi &&
          signed_add_overflows(left, right, result)) {
        return enter_exception(state, ExceptionCode::ArithmeticOverflow,
                               word, decoded.instruction);
      }
      state.write_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw), result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSlti:
    case allegrex::InstructionId::kSltiu:
    case allegrex::InstructionId::kAndi:
    case allegrex::InstructionId::kOri:
    case allegrex::InstructionId::kXori: {
      const auto source = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      std::uint32_t result = 0U;
      if (id == allegrex::InstructionId::kSlti) {
        result = signed_gpr(source) < decoded.operands[2].signed_value ? 1U
                                                                      : 0U;
      } else if (id == allegrex::InstructionId::kSltiu) {
        result = source < static_cast<std::uint32_t>(
                              decoded.operands[2].signed_value)
                     ? 1U
                     : 0U;
      } else if (id == allegrex::InstructionId::kAndi) {
        result = source & decoded.operands[2].raw;
      } else if (id == allegrex::InstructionId::kOri) {
        result = source | decoded.operands[2].raw;
      } else {
        result = source ^ decoded.operands[2].raw;
      }
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                      result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kLui:
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw),
                      decoded.operands[1].raw << 16U);
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kExt: {
      const std::uint32_t size = decoded.operands[2].raw + 1U;
      const std::uint32_t lsb = decoded.operands[3].raw;
      if (lsb + size > 32U) {
        return fault(state, FaultKind::UnpredictableInstruction, word, state.pc,
                     "fail-closed EXT UNPREDICTABLE bitfield range",
                     decoded.diagnostic);
      }
      const auto source = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const std::uint32_t bit_mask =
          size == 32U ? 0xffffffffU : (1U << size) - 1U;
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                      (source >> lsb) & bit_mask);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kIns: {
      const std::uint32_t msb = decoded.operands[2].raw;
      const std::uint32_t lsb = decoded.operands[3].raw;
      if (msb < lsb) {
        return fault(state, FaultKind::UnpredictableInstruction, word, state.pc,
                     "fail-closed INS UNPREDICTABLE bitfield range",
                     decoded.diagnostic);
      }
      const std::uint32_t size = msb - lsb + 1U;
      const std::uint32_t low_mask =
          size == 32U ? 0xffffffffU : (1U << size) - 1U;
      const std::uint32_t mask = low_mask << lsb;
      const auto source = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      const auto destination =
          static_cast<std::uint8_t>(decoded.operands[1].raw);
      state.write_gpr(destination, (state.read_gpr(destination) & ~mask) |
                                       ((source << lsb) & mask));
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSeb:
    case allegrex::InstructionId::kSeh:
    case allegrex::InstructionId::kBitrev:
    case allegrex::InstructionId::kWsbh:
    case allegrex::InstructionId::kWsbw: {
      const auto source = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      std::uint32_t result = 0U;
      if (id == allegrex::InstructionId::kSeb) {
        result = (source & 0x80U) != 0U ? source | 0xffffff00U
                                       : source & 0xffU;
      } else if (id == allegrex::InstructionId::kSeh) {
        result = (source & 0x8000U) != 0U ? source | 0xffff0000U
                                         : source & 0xffffU;
      } else if (id == allegrex::InstructionId::kBitrev) {
        result = reverse_bits(source);
      } else if (id == allegrex::InstructionId::kWsbh) {
        result = ((source & 0xff00ff00U) >> 8U) |
                 ((source & 0x00ff00ffU) << 8U);
      } else {
        result = ((source & 0x000000ffU) << 24U) |
                 ((source & 0x0000ff00U) << 8U) |
                 ((source & 0x00ff0000U) >> 8U) |
                 ((source & 0xff000000U) >> 24U);
      }
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                      result);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kLb:
    case allegrex::InstructionId::kLh:
    case allegrex::InstructionId::kLw:
    case allegrex::InstructionId::kLbu:
    case allegrex::InstructionId::kLhu: {
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      std::uint32_t value = 0U;
      const bool halfword = id == allegrex::InstructionId::kLh ||
                            id == allegrex::InstructionId::kLhu;
      const bool word_load = id == allegrex::InstructionId::kLw;
      const std::uint32_t size = word_load ? 4U : (halfword ? 2U : 1U);
      if ((address & (size - 1U)) != 0U) {
        return address_exception(state, ExceptionCode::AddressErrorLoad, word,
                                 address, decoded.instruction);
      }
      if (!memory.load(state, address, size, value, memory_fault)) {
        if (memory_fault.kind == MemoryFaultKind::BusError) {
          return enter_exception(state, ExceptionCode::DataBusError, word,
                                 decoded.instruction);
        }
        return address_exception(state, ExceptionCode::AddressErrorLoad, word,
                                 address, decoded.instruction);
      }
      if (id == allegrex::InstructionId::kLb && (value & 0x80U) != 0U) {
        value |= 0xffffff00U;
      } else if (id == allegrex::InstructionId::kLh &&
                 (value & 0x8000U) != 0U) {
        value |= 0xffff0000U;
      }
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                      value);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kLwc1:
    case allegrex::InstructionId::kSwc1: {
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      if ((address & 3U) != 0U) {
        const auto code = id == allegrex::InstructionId::kLwc1
                              ? ExceptionCode::AddressErrorLoad
                              : ExceptionCode::AddressErrorStore;
        return address_exception(state, code, word, address,
                                 decoded.instruction);
      }
      const auto fpr = static_cast<std::uint8_t>(decoded.operands[1].raw);
      if (id == allegrex::InstructionId::kLwc1) {
        std::uint32_t value = 0U;
        if (!memory.load_u32(state, address, value, memory_fault)) {
          if (memory_fault.kind == MemoryFaultKind::BusError) {
            return enter_exception(state, ExceptionCode::DataBusError, word,
                                   decoded.instruction);
          }
          return address_exception(state, ExceptionCode::AddressErrorLoad,
                                   word, address, decoded.instruction);
        }
        state.write_fpr(fpr, value);
      } else if (!memory.store_u32(state, address, state.read_fpr(fpr),
                                   memory_fault)) {
        if (memory_fault.kind == MemoryFaultKind::BusError) {
          return enter_exception(state, ExceptionCode::DataBusError, word,
                                 decoded.instruction);
        }
        return address_exception(state, ExceptionCode::AddressErrorStore,
                                 word, address, decoded.instruction);
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kLvs:
    case allegrex::InstructionId::kSvs:
    case allegrex::InstructionId::kLvq:
    case allegrex::InstructionId::kSvq: {
      constexpr std::uint32_t kCoprocessor2Usable = 1U << 30U;
      if ((state.cop0.status & kCoprocessor2Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 2U);
      }
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value) * 4U;
      const bool load = id == allegrex::InstructionId::kLvs ||
                        id == allegrex::InstructionId::kLvq;
      const bool quad = id == allegrex::InstructionId::kLvq ||
                        id == allegrex::InstructionId::kSvq;
      const std::uint32_t alignment = quad ? 16U : 4U;
      if ((address & (alignment - 1U)) != 0U) {
        return address_exception(
            state, load ? ExceptionCode::AddressErrorLoad
                        : ExceptionCode::AddressErrorStore,
            word, address, decoded.instruction);
      }
      const auto vector = static_cast<std::uint8_t>(
          decoded.operands[1].raw | (decoded.operands[3].raw << 5U));
      if (!quad) {
        if (load) {
          std::uint32_t value = 0U;
          if (!memory.load_u32(state, address, value, memory_fault)) {
            if (memory_fault.kind == MemoryFaultKind::BusError) {
              return enter_exception(state, ExceptionCode::DataBusError,
                                     word, decoded.instruction);
            }
            return address_exception(state, ExceptionCode::AddressErrorLoad,
                                     word, address, decoded.instruction);
          }
          state.write_vpr(vector, value);
        } else {
          if (!state.vpr_is_valid(vector)) {
            return fault(state, FaultKind::UnpredictableInstruction, word,
                         state.pc,
                         "fail-closed SVS read of undefined reset VPR",
                         decoded.diagnostic);
          }
          if (!memory.store_u32(state, address, state.read_vpr(vector),
                                memory_fault)) {
            if (memory_fault.kind == MemoryFaultKind::BusError) {
              return enter_exception(state, ExceptionCode::DataBusError, word,
                                     decoded.instruction);
            }
            return address_exception(state, ExceptionCode::AddressErrorStore,
                                     word, address, decoded.instruction);
          }
        }
      } else {
        const auto lanes = vfpu_quad_lanes(vector);
        std::array<std::uint32_t, 4> values{};
        if (load) {
          if (!memory.load_u32x4(state, address, values, memory_fault)) {
            if (memory_fault.kind == MemoryFaultKind::BusError) {
              return enter_exception(state, ExceptionCode::DataBusError,
                                     word, decoded.instruction);
            }
            return address_exception(state, ExceptionCode::AddressErrorLoad,
                                     word, address, decoded.instruction);
          }
          for (std::uint8_t index = 0U; index < 4U; ++index) {
            state.write_vpr(lanes[index], values[index]);
          }
        } else {
          for (std::uint8_t index = 0U; index < 4U; ++index) {
            if (!state.vpr_is_valid(lanes[index])) {
              return fault(
                  state, FaultKind::UnpredictableInstruction, word, state.pc,
                  "fail-closed SVQ read of undefined reset VPR",
                  decoded.diagnostic);
            }
            values[index] = state.read_vpr(lanes[index]);
          }
          if (!memory.store_u32x4(state, address, values, memory_fault)) {
            if (memory_fault.kind == MemoryFaultKind::BusError) {
              return enter_exception(state, ExceptionCode::DataBusError,
                                     word, decoded.instruction);
            }
            return address_exception(state, ExceptionCode::AddressErrorStore,
                                     word, address, decoded.instruction);
          }
        }
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kLvlq:
    case allegrex::InstructionId::kLvrq:
    case allegrex::InstructionId::kSvlq:
    case allegrex::InstructionId::kSvrq: {
      constexpr std::uint32_t kCoprocessor2Usable = 1U << 30U;
      if ((state.cop0.status & kCoprocessor2Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 2U);
      }
      const std::uint32_t address =
          state.read_gpr(
              static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(
              decoded.operands[2].signed_value) *
              4U;
      if ((address & 3U) != 0U) {
        return fault(
            state, FaultKind::UnimplementedInstruction, word, state.pc,
            "partial-quad byte-misalignment behavior is outside the "
            "hardware-derived corpus evidence",
            decoded.diagnostic);
      }
      const auto vector = static_cast<std::uint8_t>(
          decoded.operands[1].raw |
          (decoded.operands[3].raw << 5U));
      const auto lanes = vfpu_quad_lanes(vector);
      const auto offset =
          static_cast<std::uint8_t>((address >> 2U) & 3U);
      const bool left =
          id == allegrex::InstructionId::kLvlq ||
          id == allegrex::InstructionId::kSvlq;
      const bool load =
          id == allegrex::InstructionId::kLvlq ||
          id == allegrex::InstructionId::kLvrq;
      std::array<std::uint8_t, 4> memory_lanes{};
      std::array<std::uint8_t, 4> vector_lanes{};
      const auto count = static_cast<std::uint8_t>(
          left ? offset + 1U : 4U - offset);
      std::uint8_t word_mask = 0U;
      for (std::uint8_t index = 0U; index < count; ++index) {
        const auto memory_lane = static_cast<std::uint8_t>(
            left ? offset - index : offset + index);
        const auto vector_lane = static_cast<std::uint8_t>(
            left ? 3U - index : index);
        memory_lanes[index] = memory_lane;
        vector_lanes[index] = vector_lane;
        word_mask = static_cast<std::uint8_t>(
            word_mask | (1U << memory_lane));
      }
      std::array<std::uint32_t, 4> values{};
      const auto aligned_address = address & ~UINT32_C(15);
      if (load) {
        if (!memory.load_u32x4_masked(
                state, aligned_address, word_mask, values,
                memory_fault)) {
          return fault(
              state, FaultKind::UnimplementedInstruction, word,
              state.pc,
              "partial-quad load fault/unsupported-memory commit "
              "behavior is outside the hardware-derived corpus evidence",
              decoded.diagnostic);
        }
        for (std::uint8_t index = 0U; index < count; ++index) {
          state.write_vpr(
              lanes[vector_lanes[index]],
              values[memory_lanes[index]]);
        }
      } else {
        for (std::uint8_t index = 0U; index < count; ++index) {
          const auto lane = lanes[vector_lanes[index]];
          if (!state.vpr_is_valid(lane)) {
            return fault(
                state, FaultKind::UnpredictableInstruction, word,
                state.pc,
                "fail-closed partial-quad store read of undefined "
                "reset VPR",
                decoded.diagnostic);
          }
          values[memory_lanes[index]] = state.read_vpr(lane);
        }
        if (!memory.store_u32x4_masked(
                state, aligned_address, word_mask, values,
                memory_fault)) {
          return fault(
              state, FaultKind::UnimplementedInstruction, word,
              state.pc,
              "partial-quad store fault/unsupported-memory commit "
              "behavior is outside the hardware-derived corpus evidence",
              decoded.diagnostic);
        }
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kLwl:
    case allegrex::InstructionId::kLwr: {
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      const std::uint32_t byte_offset = address & 3U;
      const bool left = id == allegrex::InstructionId::kLwl;
      const std::uint32_t size = left ? byte_offset + 1U : 4U - byte_offset;
      const std::uint32_t access_address = left ? address & ~3U : address;
      std::uint32_t loaded = 0U;
      if (!memory.load(state, access_address, size, loaded, memory_fault)) {
        if (memory_fault.kind == MemoryFaultKind::BusError) {
          return enter_exception(state, ExceptionCode::DataBusError, word,
                                 decoded.instruction);
        }
        return address_exception(state, ExceptionCode::AddressErrorLoad, word,
                                 address, decoded.instruction);
      }
      const auto destination =
          static_cast<std::uint8_t>(decoded.operands[1].raw);
      const auto old_value = state.read_gpr(destination);
      const std::uint32_t shift = left ? (3U - byte_offset) * 8U : 0U;
      const std::uint32_t mask = low_byte_mask(size) << shift;
      state.write_gpr(destination,
                      (old_value & ~mask) | ((loaded << shift) & mask));
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kLl: {
      // HW-CPU-002-LLSC-001 (RESOLVED): same-agent LL followed by SC to the
      // same word succeeded 96/96 with the shared word-alignment/fault
      // contract of LW. Cross-agent reservation invalidation is out of
      // scope (HW-CACHE-002) and not modeled here.
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      if ((address & 3U) != 0U) {
        return address_exception(state, ExceptionCode::AddressErrorLoad, word,
                                 address, decoded.instruction);
      }
      if (!memory.preflight_local_llsc(state, address, memory_fault)) {
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     address, memory_fault.message, decoded.diagnostic);
      }
      std::uint32_t value = 0U;
      if (!memory.load(state, address, 4U, value, memory_fault)) {
        if (memory_fault.kind == MemoryFaultKind::BusError) {
          return enter_exception(state, ExceptionCode::DataBusError, word,
                                 decoded.instruction);
        }
        return address_exception(state, ExceptionCode::AddressErrorLoad, word,
                                 address, decoded.instruction);
      }
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                      value);
      state.ll_valid = true;
      state.ll_address = address;
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSb:
    case allegrex::InstructionId::kSh:
    case allegrex::InstructionId::kSw: {
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      const bool halfword = id == allegrex::InstructionId::kSh;
      const bool word_store = id == allegrex::InstructionId::kSw;
      const std::uint32_t size = word_store ? 4U : (halfword ? 2U : 1U);
      if ((address & (size - 1U)) != 0U) {
        return address_exception(state, ExceptionCode::AddressErrorStore,
                                 word, address, decoded.instruction);
      }
      if (!memory.store(
              state, address,
              state.read_gpr(
                  static_cast<std::uint8_t>(decoded.operands[1].raw)),
              size, memory_fault)) {
        if (memory_fault.kind == MemoryFaultKind::BusError) {
          return enter_exception(state, ExceptionCode::DataBusError, word,
                                 decoded.instruction);
        }
        return address_exception(state, ExceptionCode::AddressErrorStore,
                                 word, address, decoded.instruction);
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSc: {
      // HW-CPU-002-LLSC-001 (RESOLVED): same-agent SC against a matching,
      // still-valid reservation succeeded 96/96 and wrote back 1; an
      // ordinary intervening same-agent store does not clear the
      // reservation (that clearing is only done here, by SC itself, and by
      // ERET). Cross-agent invalidation (HW-CACHE-002) is out of scope and
      // not modeled. The reservation is cleared once SC completes, whether
      // or not the store executed. Note the provenance split: the probe
      // measured only successful windows (SC=1, 96/96), so the success-case
      // clearing is hardware-backed, while clearing after a *failed* SC
      // follows the MIPS architectural definition of SC rather than a
      // measurement. Nothing observed contradicts it, but if a future probe
      // covers failing windows this is the line it settles.
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      if ((address & 3U) != 0U) {
        return address_exception(state, ExceptionCode::AddressErrorStore,
                                 word, address, decoded.instruction);
      }
      if (!memory.preflight_local_llsc(state, address, memory_fault)) {
        return fault(state, FaultKind::UnimplementedInstruction, word,
                     address, memory_fault.message, decoded.diagnostic);
      }
      const auto rt = static_cast<std::uint8_t>(decoded.operands[1].raw);
      if (state.ll_valid && state.ll_address == address) {
        if (!memory.store(state, address, state.read_gpr(rt), 4U,
                          memory_fault)) {
          if (memory_fault.kind == MemoryFaultKind::BusError) {
            return enter_exception(state, ExceptionCode::DataBusError, word,
                                   decoded.instruction);
          }
          return address_exception(state, ExceptionCode::AddressErrorStore,
                                   word, address, decoded.instruction);
        }
        state.write_gpr(rt, 1U);
      } else {
        state.write_gpr(rt, 0U);
      }
      state.ll_valid = false;
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSwl:
    case allegrex::InstructionId::kSwr: {
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      const std::uint32_t byte_offset = address & 3U;
      const bool left = id == allegrex::InstructionId::kSwl;
      const std::uint32_t size = left ? byte_offset + 1U : 4U - byte_offset;
      const std::uint32_t access_address = left ? address & ~3U : address;
      const std::uint32_t shift = left ? (3U - byte_offset) * 8U : 0U;
      const auto source = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw));
      if (!memory.store(state, access_address, source >> shift, size,
                        memory_fault)) {
        if (memory_fault.kind == MemoryFaultKind::BusError) {
          return enter_exception(state, ExceptionCode::DataBusError, word,
                                 decoded.instruction);
        }
        return address_exception(state, ExceptionCode::AddressErrorStore,
                                 word, address, decoded.instruction);
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kBc1f:
    case allegrex::InstructionId::kBc1t:
    case allegrex::InstructionId::kBc1fl:
    case allegrex::InstructionId::kBc1tl: {
      constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
      if ((state.cop0.status & kCoprocessor1Usable) == 0U) {
        return enter_exception(state, ExceptionCode::CoprocessorUnusable,
                               word, decoded.instruction, 1U);
      }
      const bool condition = (state.cop1.fcr31 & (1U << 23U)) != 0U;
      const bool branch_true = id == allegrex::InstructionId::kBc1t ||
                               id == allegrex::InstructionId::kBc1tl;
      const bool likely = id == allegrex::InstructionId::kBc1fl ||
                          id == allegrex::InstructionId::kBc1tl;
      const bool taken = branch_true ? condition : !condition;
      if (likely && !taken) {
        annul_delay_slot(state, old_next_pc);
        break;
      }
      const auto destination =
          taken ? branch_target(old_next_pc, decoded.operands[0].signed_value)
                : old_next_pc + 4U;
      delayed_transfer(state, current_pc, old_next_pc, destination);
      break;
    }
    case allegrex::InstructionId::kBeq:
    case allegrex::InstructionId::kBne:
    case allegrex::InstructionId::kBlez:
    case allegrex::InstructionId::kBgtz:
    case allegrex::InstructionId::kBeql:
    case allegrex::InstructionId::kBnel:
    case allegrex::InstructionId::kBlezl:
    case allegrex::InstructionId::kBgtzl:
    case allegrex::InstructionId::kBltz:
    case allegrex::InstructionId::kBgez:
    case allegrex::InstructionId::kBltzl:
    case allegrex::InstructionId::kBgezl:
    case allegrex::InstructionId::kBltzal:
    case allegrex::InstructionId::kBgezal:
    case allegrex::InstructionId::kBltzall:
    case allegrex::InstructionId::kBgezall: {
      bool taken = false;
      std::size_t immediate_index = 1U;
      const auto left_raw = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      switch (id) {
        case allegrex::InstructionId::kBeq:
        case allegrex::InstructionId::kBeql:
        case allegrex::InstructionId::kBne:
        case allegrex::InstructionId::kBnel: {
          immediate_index = 2U;
          const auto right_raw = state.read_gpr(
              static_cast<std::uint8_t>(decoded.operands[1].raw));
          const bool equal = left_raw == right_raw;
          taken = id == allegrex::InstructionId::kBeq ||
                          id == allegrex::InstructionId::kBeql
                      ? equal
                      : !equal;
          break;
        }
        case allegrex::InstructionId::kBlez:
        case allegrex::InstructionId::kBlezl:
          taken = signed_gpr(left_raw) <= 0;
          break;
        case allegrex::InstructionId::kBgtz:
        case allegrex::InstructionId::kBgtzl:
          taken = signed_gpr(left_raw) > 0;
          break;
        case allegrex::InstructionId::kBltz:
        case allegrex::InstructionId::kBltzl:
        case allegrex::InstructionId::kBltzal:
        case allegrex::InstructionId::kBltzall:
          taken = signed_gpr(left_raw) < 0;
          break;
        case allegrex::InstructionId::kBgez:
        case allegrex::InstructionId::kBgezl:
        case allegrex::InstructionId::kBgezal:
        case allegrex::InstructionId::kBgezall:
          taken = signed_gpr(left_raw) >= 0;
          break;
        default:
          break;
      }
      const bool likely = id == allegrex::InstructionId::kBeql ||
                          id == allegrex::InstructionId::kBnel ||
                          id == allegrex::InstructionId::kBlezl ||
                          id == allegrex::InstructionId::kBgtzl ||
                          id == allegrex::InstructionId::kBltzl ||
                          id == allegrex::InstructionId::kBgezl ||
                          id == allegrex::InstructionId::kBltzall ||
                          id == allegrex::InstructionId::kBgezall;
      const bool link = id == allegrex::InstructionId::kBltzal ||
                        id == allegrex::InstructionId::kBgezal ||
                        id == allegrex::InstructionId::kBltzall ||
                        id == allegrex::InstructionId::kBgezall;
      if (link) state.write_gpr(31U, old_next_pc + 4U);
      if (likely && !taken) {
        annul_delay_slot(state, old_next_pc);
        break;
      }
      const auto destination =
          taken ? branch_target(
                      old_next_pc,
                      decoded.operands[immediate_index].signed_value)
                : old_next_pc + 4U;
      delayed_transfer(state, current_pc, old_next_pc, destination);
      break;
    }
    case allegrex::InstructionId::kJ:
    case allegrex::InstructionId::kJal: {
      if (id == allegrex::InstructionId::kJal) {
        state.write_gpr(31U, old_next_pc + 4U);
      }
      const auto destination =
          (old_next_pc & 0xf0000000U) | (decoded.operands[0].raw << 2U);
      delayed_transfer(state, current_pc, old_next_pc, destination);
      break;
    }
    case allegrex::InstructionId::kJr:
    case allegrex::InstructionId::kJalr: {
      auto destination = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      if (id == allegrex::InstructionId::kJalr) {
        state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                        old_next_pc + 4U);
      }
      // InterruptMan stores each handler as `func | flags` in bits 1:0
      // (refs/uofw/src/kd/interruptman/interruptman.c:220-224) and its
      // dispatcher JALRs that word unmasked on every interrupt
      // (start.S:299-306), so the Allegrex must ignore the low two bits of a
      // register jump target; the recorded external reference emulator masks
      // them for the same reason. Admitted only under the dispatch profile;
      // outside it a misaligned target still raises the strict AdEL on fetch.
      // Whether the low bits survive into PC (EPC/link of a nested exception)
      // is unmeasured (HW-CPU-JR-LOWBITS-001); the aligned PC is the model.
      if (interrupt_dispatch_profile_enabled(state) &&
          state.core == CoreId::Main &&
          state.effective_privilege() == PrivilegeMode::Kernel) {
        destination &= ~3U;
      }
      delayed_transfer(state, current_pc, old_next_pc, destination);
      break;
    }
    default:
      return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                   "execution binding reached an unimplemented interpreter case",
                   decoded.diagnostic);
  }
  state.gpr[0] = 0U;
  state.fault = {};
  return {StepStatus::Retired, word, decoded.instruction};
}

}  // namespace psprecomp::cpu
