#include "compiled_runtime.hpp"

#include "allegrex_isa.generated.h"
#include "fpu_math.hpp"

#include <array>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

namespace pcpu = psprecomp::cpu;
namespace pallegrex = psprecomp::allegrex;
namespace pfpu = psprecomp::cpu::fpu;

static_assert(std::is_standard_layout_v<PspCompiledBlockV1>);
static_assert(std::is_standard_layout_v<PspCompiledExitV1>);
static_assert(static_cast<std::uint32_t>(pcpu::MemoryFaultKind::AddressError) ==
              0U);
static_assert(static_cast<std::uint32_t>(pcpu::MemoryFaultKind::BusError) ==
              1U);

struct PspCompiledRuntime::Impl final {
  Impl(pcpu::CpuState& supplied_state, pcpu::Memory& supplied_memory,
       pcpu::InstructionTiming supplied_timing,
       const std::size_t supplied_budget)
      : state(supplied_state),
        memory(supplied_memory),
        timing(std::move(supplied_timing)),
        dispatch_core(supplied_state.core),
        invocation_core(supplied_state.core),
        remaining_budget(supplied_budget) {}

  ~Impl() {
    if (captured_fetch_pending) {
      static_cast<void>(memory.abandon_captured_fetch(this,
                                                      captured_fetch_ticket));
      captured_fetch_pending = false;
    }
    if (dispatch_claimed) {
      static_cast<void>(memory.release_dispatch(this, dispatch_token));
    }
  }

  pcpu::CpuState& state;
  pcpu::Memory& memory;
  pcpu::InstructionTiming timing;
  const pcpu::CoreId dispatch_core;
  pcpu::CoreId invocation_core;
  pcpu::PrivilegeMode invocation_privilege{pcpu::PrivilegeMode::Kernel};
  pcpu::ExecutionProvenance invocation_provenance;
  std::size_t remaining_budget{};
  std::uint64_t next_invocation_generation{1U};
  std::uint64_t invocation_generation{};
  std::uint64_t invocation_retired{};
  pcpu::MemoryDispatchToken dispatch_token;
  pcpu::CachedStoreLease store_lease;
  pcpu::CachedLoadLease load_lease;
  pcpu::CapturedFetchTicket captured_fetch_ticket;
  bool dispatch_claimed{};
  bool captured_fetch_pending{};
  std::uint32_t captured_fetch_address{};
  pcpu::CapturedFetchOutcome captured_fetch_outcome{};
  std::uint32_t captured_expected_word{};
  std::uint32_t captured_exit_reason{};
  std::uint32_t captured_exit_detail{};
  std::uint32_t captured_exit_address{};
  bool entered{};
  bool instruction_active{};
  std::uint32_t instruction_pc{};
  std::uint32_t old_next_pc{};
  std::uint32_t raw_word{};
  std::uint32_t instruction_cost{};
  const pallegrex::InstructionInfo* instruction{};
  std::array<std::uint32_t, 32> pending_gpr{};
  std::uint32_t pending_gpr_mask{};
  // COP1 destinations stage separately from GPRs because FPR 0 is an ordinary
  // architectural register: it has no hardwired-zero exemption, so the mask
  // covers all 32 indices rather than 31.
  std::array<std::uint32_t, 32> pending_fpr{};
  std::uint32_t pending_fpr_mask{};
  // Scalar-COP1 fcr31 effects (C.cond.S FCC0 writes and the CTC1-to-FCR31
  // masked overwrite) stage like HI/LO so retirement stays all-or-nothing: a
  // commit that fails after its faultable section must not leave a half-applied
  // instruction behind.
  std::uint32_t pending_fcr31{};
  bool pending_fcr31_valid{};
  // COP0 control-bank index 13 writes stage under the same discipline.
  std::uint32_t pending_cop0_control13{};
  bool pending_cop0_control13_valid{};
  std::uint32_t pending_hi{};
  std::uint32_t pending_lo{};
  bool pending_hi_valid{};
  bool pending_lo_valid{};
  bool pending_interrupt_control{};
  bool pending_interrupt_control_valid{};
  // HW-MTIC-STATUS-IE-001: under the latch profile a staged MTIC also writes
  // CP0 Status bit 0; it commits together with the latch mirror above.
  bool pending_status_ie{};
  bool pending_status_ie_valid{};
  bool pending_store{};
  bool store_leased{};
  std::uint32_t store_address{};
  std::uint32_t store_value{};
  std::uint32_t store_size{};
  bool store_classified{};
  std::uint32_t store_canonical_address{};
  std::uint64_t store_invocation_generation{};
  pcpu::CoreId store_core{pcpu::CoreId::Main};
  pcpu::PrivilegeMode store_privilege{pcpu::PrivilegeMode::Kernel};
  const pcpu::Memory* store_memory{};
};

namespace {

void initialize_exit(PspCompiledExitV1& output) noexcept {
  output = {};
  output.abi_version = PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION;
  output.struct_size = static_cast<std::uint32_t>(sizeof(output));
}

int bare_failure(PspCompiledExitV1* output,
                 const PspCompiledExitReason reason) noexcept {
  if (output != nullptr) {
    initialize_exit(*output);
    output->reason = static_cast<std::uint32_t>(reason);
  }
  return 0;
}

void discard_instruction(PspCompiledRuntime::Impl& runtime) noexcept {
  runtime.instruction_active = false;
  runtime.instruction_pc = 0U;
  runtime.old_next_pc = 0U;
  runtime.raw_word = 0U;
  runtime.instruction_cost = 0U;
  runtime.instruction = nullptr;
  runtime.pending_gpr_mask = 0U;
  runtime.pending_fpr_mask = 0U;
  runtime.pending_fcr31 = 0U;
  runtime.pending_fcr31_valid = false;
  runtime.pending_cop0_control13 = 0U;
  runtime.pending_cop0_control13_valid = false;
  runtime.pending_hi = 0U;
  runtime.pending_lo = 0U;
  runtime.pending_hi_valid = false;
  runtime.pending_lo_valid = false;
  runtime.pending_interrupt_control = false;
  runtime.pending_interrupt_control_valid = false;
  runtime.pending_status_ie = false;
  runtime.pending_status_ie_valid = false;
  runtime.pending_store = false;
  runtime.store_leased = false;
  runtime.store_address = 0U;
  runtime.store_value = 0U;
  runtime.store_size = 0U;
  runtime.store_classified = false;
  runtime.store_canonical_address = 0U;
  runtime.store_invocation_generation = 0U;
  runtime.store_core = pcpu::CoreId::Main;
  runtime.store_privilege = pcpu::PrivilegeMode::Kernel;
  runtime.store_memory = nullptr;
}

void clear_captured_fetch(PspCompiledRuntime::Impl& runtime) noexcept {
  runtime.captured_fetch_pending = false;
  runtime.captured_fetch_address = 0U;
  runtime.captured_fetch_outcome = {};
  runtime.captured_expected_word = 0U;
  runtime.captured_exit_reason = 0U;
  runtime.captured_exit_detail = 0U;
  runtime.captured_exit_address = 0U;
}

bool abandon_captured_fetch(PspCompiledRuntime::Impl& runtime) noexcept {
  if (!runtime.captured_fetch_pending) return true;
  if (runtime.memory.abandon_captured_fetch(
          &runtime, runtime.captured_fetch_ticket) !=
      pcpu::MemoryCapabilityStatus::Success) {
    return false;
  }
  clear_captured_fetch(runtime);
  return true;
}

pcpu::MemoryCapabilityStatus release_dispatch(
    PspCompiledRuntime::Impl& runtime) noexcept {
  if (runtime.captured_fetch_pending) {
    static_cast<void>(runtime.memory.abandon_captured_fetch(
        &runtime, runtime.captured_fetch_ticket));
    clear_captured_fetch(runtime);
  }
  if (!runtime.dispatch_claimed) {
    return pcpu::MemoryCapabilityStatus::Unsupported;
  }
  const auto status = runtime.memory.release_dispatch(
      &runtime, runtime.dispatch_token);
  if (status == pcpu::MemoryCapabilityStatus::Success ||
      !runtime.memory.dispatch_active(&runtime, runtime.dispatch_token,
                                      runtime.state)) {
    runtime.dispatch_claimed = false;
  }
  return status;
}

int captured_fetch_exit(PspCompiledRuntime::Impl& runtime,
                        PspCompiledExitV1& output,
                        const PspCompiledExitReason reason,
                        const std::uint32_t detail,
                        const std::uint32_t address,
                        const std::uint32_t expected_word) noexcept {
  runtime.captured_exit_reason = static_cast<std::uint32_t>(reason);
  runtime.captured_exit_detail = detail;
  runtime.captured_exit_address = address;
  initialize_exit(output);
  output.reason = static_cast<std::uint32_t>(reason);
  output.detail = detail;
  output.pc = runtime.state.pc;
  output.next_pc = runtime.state.next_pc;
  output.address = address;
  output.raw_word = runtime.raw_word;
  output.expected_word = expected_word;
  output.retired_instructions = runtime.invocation_retired;
  output.retired_cycles = runtime.state.retired_cycles;
  discard_instruction(runtime);
  runtime.entered = false;
  return 0;
}

int fail(PspCompiledRuntime::Impl& runtime, PspCompiledExitV1& output,
         const PspCompiledExitReason reason, const std::uint32_t detail = 0U,
         const std::uint32_t address = 0U,
         const std::uint32_t expected_word = 0U) noexcept {
  initialize_exit(output);
  output.reason = static_cast<std::uint32_t>(reason);
  output.detail = detail;
  output.pc = runtime.state.pc;
  output.next_pc = runtime.state.next_pc;
  output.address = address;
  output.raw_word = runtime.raw_word;
  output.expected_word = expected_word;
  output.retired_instructions = runtime.invocation_retired;
  output.retired_cycles = runtime.state.retired_cycles;
  discard_instruction(runtime);
  static_cast<void>(release_dispatch(runtime));
  runtime.entered = false;
  runtime.invocation_generation = 0U;
  return 0;
}

int reject_nested_enter(PspCompiledRuntime::Impl& runtime,
                        PspCompiledExitV1& output) noexcept {
  initialize_exit(output);
  output.reason = PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION;
  output.pc = runtime.state.pc;
  output.next_pc = runtime.state.next_pc;
  output.raw_word = runtime.raw_word;
  output.retired_instructions = runtime.invocation_retired;
  output.retired_cycles = runtime.state.retired_cycles;
  return 0;
}

int host_exception(PspCompiledRuntime::Impl* runtime,
                   PspCompiledExitV1* output) noexcept {
  if (runtime == nullptr || output == nullptr) {
    return bare_failure(output, PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION);
  }
  return fail(*runtime, *output, PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION);
}

bool equal_string(const char* expected, const std::string& actual) noexcept {
  return expected != nullptr && actual == expected;
}

bool provenance_matches(const PspCompiledBlockV1& block,
                        const pcpu::ExecutionProvenance& actual) noexcept {
  return block.instruction_visibility_epoch ==
             actual.instruction_visibility_epoch &&
         equal_string(block.module, actual.module) &&
         equal_string(block.segment, actual.segment) &&
         equal_string(block.edge, actual.edge) &&
         equal_string(block.post_relocation_digest,
                      actual.post_relocation_digest) &&
         equal_string(block.last_executable_writer,
                      actual.last_executable_writer);
}

std::uint32_t profile_value(const pcpu::CpuState& state) noexcept {
  return state.core == pcpu::CoreId::Main
             ? PSPRECOMP_COMPILED_PROFILE_MAIN
             : PSPRECOMP_COMPILED_PROFILE_MEDIA_ENGINE;
}

pallegrex::DecodeContext decode_context(const pcpu::CpuState& state) {
  return {state.pc,
          state.provenance.module,
          state.provenance.segment,
          state.provenance.edge,
          state.provenance.post_relocation_digest,
          state.provenance.last_executable_writer,
          state.provenance.instruction_visibility_epoch};
}

bool is_delayed_control(const pallegrex::ControlFlow control) noexcept {
  switch (control) {
    case pallegrex::ControlFlow::kBranch:
    case pallegrex::ControlFlow::kCall:
    case pallegrex::ControlFlow::kJump:
    case pallegrex::ControlFlow::kJumpRegister:
    case pallegrex::ControlFlow::kCallRegister:
      return true;
    case pallegrex::ControlFlow::kLinear:
    case pallegrex::ControlFlow::kBranchLikely:
    case pallegrex::ControlFlow::kCallLikely:
    case pallegrex::ControlFlow::kException:
    case pallegrex::ControlFlow::kExceptionReturn:
      return false;
  }
  return false;
}

bool requires_delay_annul(const pallegrex::ControlFlow control) noexcept {
  return control == pallegrex::ControlFlow::kBranchLikely ||
         control == pallegrex::ControlFlow::kCallLikely;
}

bool is_indirect_delayed_control(
    const pallegrex::ControlFlow control) noexcept {
  return control == pallegrex::ControlFlow::kJumpRegister ||
         control == pallegrex::ControlFlow::kCallRegister;
}

bool coherent_control_frontier(const pcpu::CpuState& state) noexcept {
  if ((state.pc & 3U) != 0U) return false;
  if (!state.in_delay_slot) {
    return state.next_pc == state.pc + 4U &&
           state.delay_slot_owner_pc == 0U;
  }
  return (state.delay_slot_owner_pc & 3U) == 0U &&
         state.pc == state.delay_slot_owner_pc + 4U;
}

bool ready(PspCompiledRuntime* runtime, PspCompiledExitV1* output) noexcept {
  return runtime != nullptr && runtime->valid() && output != nullptr;
}

std::optional<pcpu::PrivilegeMode> current_dispatch_privilege(
    const PspCompiledRuntime::Impl& runtime) noexcept {
  if ((runtime.state.core != pcpu::CoreId::Main &&
       runtime.state.core != pcpu::CoreId::MediaEngine) ||
      runtime.state.core != runtime.dispatch_core) {
    return std::nullopt;
  }
  return runtime.state.effective_privilege();
}

bool same_provenance(const pcpu::ExecutionProvenance& left,
                     const pcpu::ExecutionProvenance& right) noexcept {
  return left.module == right.module && left.segment == right.segment &&
         left.edge == right.edge &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch;
}

bool active_dispatch_identity_matches(
    const PspCompiledRuntime::Impl& runtime) noexcept {
  const auto privilege = current_dispatch_privilege(runtime);
  return runtime.entered && runtime.invocation_generation != 0U &&
         privilege.has_value() &&
         runtime.state.core == runtime.invocation_core &&
         *privilege == runtime.invocation_privilege &&
         same_provenance(runtime.state.provenance,
                         runtime.invocation_provenance);
}

bool active_memory_dispatch_matches(
    const PspCompiledRuntime::Impl& runtime) noexcept {
  return !runtime.dispatch_claimed ||
         runtime.memory.dispatch_active(&runtime, runtime.dispatch_token,
                                        runtime.state);
}

int require_dispatch_identity(PspCompiledRuntime::Impl& runtime,
                              PspCompiledExitV1& output) noexcept {
  if (!active_dispatch_identity_matches(runtime)) {
    return fail(runtime, output,
                PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
  }
  if (!active_memory_dispatch_matches(runtime)) {
    return fail(runtime, output,
                PSPRECOMP_COMPILED_EXIT_RUNTIME_BARRIER);
  }
  return 1;
}

int require_active(PspCompiledRuntime::Impl& runtime,
                   PspCompiledExitV1& output) noexcept {
  if (!runtime.entered || !runtime.instruction_active) {
    return fail(runtime, output,
                PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
  }
  return require_dispatch_identity(runtime, output);
}

bool captured_misaligned_sw_matches(
    const PspCompiledRuntime::Impl& runtime, const std::uint32_t address,
    const std::uint32_t size) noexcept {
  if (!runtime.captured_fetch_pending || runtime.instruction == nullptr ||
      runtime.instruction->id != pallegrex::InstructionId::kSw ||
      size != 4U) {
    return false;
  }
  const auto base_index =
      static_cast<std::uint8_t>((runtime.raw_word >> 21U) & 31U);
  const auto displacement =
      static_cast<std::uint32_t>(static_cast<std::int32_t>(
          static_cast<std::int16_t>(runtime.raw_word & UINT32_C(0xffff))));
  const auto expected_address =
      runtime.state.read_gpr(base_index) + displacement;
  return address == expected_address && (address & 3U) != 0U;
}

enum class RetirementShape {
  Linear,
  DelayedTransfer,
  LikelyControlTaken,
  LikelyControlAnnulled,
};

int commit_instruction(PspCompiledRuntime::Impl& runtime,
                       PspCompiledExitV1& output, const RetirementShape shape,
                       const std::uint32_t destination) {
  if (require_active(runtime, output) == 0) return 0;
  const bool instruction_is_delayed =
      is_delayed_control(runtime.instruction->control);
  const bool likely_control =
      requires_delay_annul(runtime.instruction->control);
  const bool valid_shape =
      (shape == RetirementShape::Linear && !instruction_is_delayed &&
       !likely_control) ||
      (shape == RetirementShape::DelayedTransfer && instruction_is_delayed) ||
      ((shape == RetirementShape::LikelyControlTaken ||
        shape == RetirementShape::LikelyControlAnnulled) &&
       likely_control);
  if (!valid_shape) {
    return fail(runtime, output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
  }
  const bool delayed = shape == RetirementShape::DelayedTransfer ||
                       shape == RetirementShape::LikelyControlTaken;
  if (delayed && (destination & 3U) != 0U &&
      !is_indirect_delayed_control(runtime.instruction->control)) {
    return fail(runtime, output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION, 0U,
                destination);
  }
  if (!abandon_captured_fetch(runtime)) {
    return fail(runtime, output,
                PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
  }
  if (runtime.pending_store) {
    if (runtime.store_leased) {
      const auto status = runtime.memory.commit_cached_store_lease(
          runtime.dispatch_token, runtime.store_lease, runtime.store_value);
      if (status != pcpu::MemoryCapabilityStatus::Success) {
        return fail(runtime, output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH, 0U,
                    runtime.store_address);
      }
    } else if (runtime.store_classified) {
      const auto privilege = current_dispatch_privilege(runtime);
      if (!privilege.has_value() ||
          runtime.store_invocation_generation !=
              runtime.invocation_generation ||
          runtime.store_core != runtime.state.core ||
          runtime.store_privilege != *privilege ||
          runtime.store_memory != &runtime.memory) {
        return fail(runtime, output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
      }
      const auto canonical = runtime.memory.cached_main_ram_span_offset(
          runtime.state, runtime.store_address, runtime.store_size);
      if (!active_dispatch_identity_matches(runtime)) {
        return fail(runtime, output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
      }
      if (!canonical.has_value() ||
          *canonical != runtime.store_canonical_address) {
        return fail(runtime, output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH, 0U,
                    runtime.store_address);
      }
    }
    if (!runtime.store_leased) {
      // Faultable effects precede all architectural commits. Memory::store is
      // the authoritative generic path and must reject without a partial
      // store.
      pcpu::MemoryFault memory_fault;
      if (!runtime.memory.store(runtime.state, runtime.store_address,
                                runtime.store_value, runtime.store_size,
                                memory_fault)) {
        return fail(runtime, output, PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                    static_cast<std::uint32_t>(memory_fault.kind),
                    memory_fault.address);
      }
    }
  }
  for (std::uint32_t index = 1U; index < 32U; ++index) {
    if ((runtime.pending_gpr_mask & (UINT32_C(1) << index)) != 0U) {
      runtime.state.write_gpr(static_cast<std::uint8_t>(index),
                              runtime.pending_gpr[index]);
    }
  }
  // FPR 0 is a real destination, so this loop starts at zero rather than
  // skipping index 0 the way the GPR loop above must.
  for (std::uint32_t index = 0U; index < 32U; ++index) {
    if ((runtime.pending_fpr_mask & (UINT32_C(1) << index)) != 0U) {
      runtime.state.write_fpr(static_cast<std::uint8_t>(index),
                              runtime.pending_fpr[index]);
    }
  }
  if (runtime.pending_hi_valid) runtime.state.hi = runtime.pending_hi;
  if (runtime.pending_lo_valid) runtime.state.lo = runtime.pending_lo;
  if (runtime.pending_interrupt_control_valid) {
    runtime.state.interrupt_control_valid = true;
    runtime.state.interrupt_control_enabled =
        runtime.pending_interrupt_control;
  }
  if (runtime.pending_status_ie_valid) {
    runtime.state.cop0.status =
        (runtime.state.cop0.status & ~1U) |
        (runtime.pending_status_ie ? 1U : 0U);
  }
  if (runtime.pending_fcr31_valid) {
    runtime.state.cop1.fcr31 = runtime.pending_fcr31;
  }
  if (runtime.pending_cop0_control13_valid) {
    runtime.state.cop0.interrupt_context = runtime.pending_cop0_control13;
  }
  if (delayed) {
    runtime.state.pc = runtime.old_next_pc;
    runtime.state.next_pc = destination;
    runtime.state.in_delay_slot = true;
    runtime.state.delay_slot_owner_pc = runtime.instruction_pc;
  } else if (shape == RetirementShape::LikelyControlAnnulled) {
    runtime.state.pc = runtime.old_next_pc + 4U;
    runtime.state.next_pc = runtime.old_next_pc + 8U;
    runtime.state.in_delay_slot = false;
    runtime.state.delay_slot_owner_pc = 0U;
  } else {
    runtime.state.pc = runtime.old_next_pc;
    runtime.state.next_pc = runtime.old_next_pc + 4U;
    runtime.state.in_delay_slot = false;
    runtime.state.delay_slot_owner_pc = 0U;
  }
  runtime.state.fault = {};
  runtime.state.retired_cycles += runtime.instruction_cost;
  ++runtime.invocation_retired;
  --runtime.remaining_budget;
  discard_instruction(runtime);
  initialize_exit(output);
  return 1;
}

// Signed overflow predicates, transcribed from the interpreter's
// signed_add_overflows and signed_subtract_overflows. The predicate necessarily
// exists on both sides of the boundary: the compiled operation must decide
// whether to decline, and the replay attestation must re-derive that same
// decision independently rather than trust the exit record. Only the predicate
// is duplicated; the architectural exception entry itself still lives solely in
// the interpreter.
bool signed_add_overflows(const std::uint32_t left, const std::uint32_t right,
                          const std::uint32_t result) noexcept {
  return ((~(left ^ right) & (left ^ result)) & UINT32_C(0x80000000)) != 0U;
}

bool signed_subtract_overflows(const std::uint32_t left,
                               const std::uint32_t right,
                               const std::uint32_t result) noexcept {
  return (((left ^ right) & (left ^ result)) & UINT32_C(0x80000000)) != 0U;
}

// True only when `word` decodes to a trapping ADD or SUB that genuinely
// overflows against `state`'s current register file. Used both to decide the
// decline and, at replay time, to attest it.
bool trapping_arith_overflows(const pcpu::CpuState& state,
                              const std::uint32_t word) {
  const auto decoded =
      pallegrex::decode(word, state.profile(), decode_context(state));
  if (decoded.status != pallegrex::DecodeStatus::kDecoded ||
      decoded.instruction == nullptr) {
    return false;
  }
  const bool subtract =
      decoded.instruction->id == pallegrex::InstructionId::kSub;
  const bool immediate =
      decoded.instruction->id == pallegrex::InstructionId::kAddi;
  if (!subtract && !immediate &&
      decoded.instruction->id != pallegrex::InstructionId::kAdd) {
    return false;
  }
  const auto left =
      state.read_gpr(static_cast<std::uint8_t>((word >> 21U) & 31U));
  const auto right =
      immediate
          ? static_cast<std::uint32_t>(static_cast<std::int32_t>(
                static_cast<std::int16_t>(word & UINT32_C(0xffff))))
          : state.read_gpr(static_cast<std::uint8_t>((word >> 16U) & 31U));
  const auto result = subtract ? left - right : left + right;
  return subtract ? signed_subtract_overflows(left, right, result)
                  : signed_add_overflows(left, right, result);
}

}  // namespace

PspCompiledRuntime::PspCompiledRuntime(pcpu::CpuState& state,
                                       pcpu::Memory& memory,
                                       pcpu::InstructionTiming timing,
                                       const std::size_t instruction_budget)
    : impl_(std::make_unique<Impl>(state, memory, std::move(timing),
                                   instruction_budget)) {}

PspCompiledRuntime::~PspCompiledRuntime() = default;
PspCompiledRuntime::PspCompiledRuntime(PspCompiledRuntime&&) noexcept = default;
PspCompiledRuntime& PspCompiledRuntime::operator=(
    PspCompiledRuntime&&) noexcept = default;

bool PspCompiledRuntime::valid() const noexcept { return impl_ != nullptr; }

bool PspCompiledRuntime::quiescent_for_handoff() const noexcept {
  if (impl_ == nullptr) return false;
  const auto& impl = *impl_;
  return !impl.entered && !impl.instruction_active &&
         !impl.dispatch_claimed && impl.invocation_generation == 0U &&
         !impl.captured_fetch_pending &&
         impl.pending_gpr_mask == 0U && impl.pending_fpr_mask == 0U &&
         !impl.pending_fcr31_valid && !impl.pending_cop0_control13_valid &&
         !impl.pending_hi_valid && !impl.pending_lo_valid &&
         !impl.pending_interrupt_control_valid &&
         !impl.pending_status_ie_valid && !impl.pending_store &&
         !impl.store_leased;
}

bool PspCompiledRuntime::consume_captured_fetch_exit(
    const PspCompiledExitV1& captured_exit,
    const pcpu::Interpreter& interpreter,
    pcpu::StepResult& output) {
  if (impl_ == nullptr) return false;
  auto& impl = *impl_;
  const bool content_mismatch =
      captured_exit.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH;
  const bool equal_word_exit =
      captured_exit.reason ==
          PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION ||
      captured_exit.reason ==
          PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT;
  const bool fetch_fault =
      captured_exit.reason == PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT;
  const bool data_store_fault =
      captured_exit.reason == PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT;
  const bool data_load_fault =
      captured_exit.reason == PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT;
  const bool arithmetic_overflow =
      captured_exit.reason == PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW;
  const auto attested_detail = impl.captured_exit_detail;
  const auto attested_address = impl.captured_exit_address;
  const auto attested_raw_word =
      impl.captured_fetch_outcome.fetched
          ? impl.captured_fetch_outcome.word
          : 0U;
  if (!impl.captured_fetch_pending || impl.entered ||
      impl.instruction_active || !impl.dispatch_claimed ||
      impl.invocation_generation == 0U ||
      impl.captured_fetch_address != impl.state.pc ||
      captured_exit.abi_version != PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION ||
      captured_exit.struct_size != sizeof(PspCompiledExitV1) ||
      captured_exit.reason != impl.captured_exit_reason ||
      captured_exit.detail != attested_detail ||
      captured_exit.pc != impl.state.pc ||
      captured_exit.next_pc != impl.state.next_pc ||
      captured_exit.address != attested_address ||
      captured_exit.raw_word != attested_raw_word ||
      captured_exit.expected_word != impl.captured_expected_word ||
      captured_exit.retired_instructions != impl.invocation_retired ||
      captured_exit.retired_cycles != impl.state.retired_cycles ||
      captured_exit.reserved != 0U ||
      (!content_mismatch && !equal_word_exit && !fetch_fault &&
       !data_store_fault && !data_load_fault && !arithmetic_overflow) ||
      (fetch_fault == impl.captured_fetch_outcome.fetched) ||
      (!fetch_fault &&
       ((captured_exit.raw_word != captured_exit.expected_word) !=
        content_mismatch)) ||
      ((data_store_fault || data_load_fault) &&
       (captured_exit.detail != static_cast<std::uint32_t>(
                                      pcpu::MemoryFaultKind::AddressError) ||
        (captured_exit.address & 3U) == 0U)) ||
      // Arithmetic-overflow attestation. The memory faults above are pinned by
      // a fault kind and a misaligned address; a trapping ALU overflow has
      // neither, so those fields must be exactly zero and the claim is instead
      // re-derived from first principles: the live word must decode to a
      // trapping ADD or SUB, and that instruction must genuinely overflow when
      // recomputed against the current register file. A compiled defect that
      // declined a non-overflowing ADD or SUB cannot smuggle it into the
      // interpreter, because the replay simply refuses.
      (arithmetic_overflow &&
       (captured_exit.detail != 0U || captured_exit.address != 0U ||
        !trapping_arith_overflows(impl.state, captured_exit.raw_word)))) {
    return false;
  }
  pcpu::CapturedFetchOutcome accepted_outcome{};
  const auto status = impl.memory.accept_captured_fetch(
      &impl, impl.dispatch_token, impl.captured_fetch_ticket, impl.state,
      impl.captured_fetch_address, accepted_outcome);
  if (status != pcpu::MemoryCapabilityStatus::Success ||
      accepted_outcome.fetched != impl.captured_fetch_outcome.fetched ||
      accepted_outcome.word != impl.captured_fetch_outcome.word ||
      accepted_outcome.fault_kind != impl.captured_fetch_outcome.fault_kind ||
      accepted_outcome.fault_address !=
          impl.captured_fetch_outcome.fault_address) {
    return false;
  }
  clear_captured_fetch(impl);
  impl.dispatch_claimed = false;
  impl.invocation_generation = 0U;
  output = accepted_outcome.fetched
               ? interpreter.execute_fetched(impl.state, impl.memory,
                                             accepted_outcome.word)
               : interpreter.execute_fetch_failure(
                     impl.state, accepted_outcome.fault_kind);
  return true;
}

extern "C" int psprecomp_compiled_enter(PspCompiledRuntime* runtime,
                                         const PspCompiledBlockV1* block,
                                         PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output) || block == nullptr) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (impl.entered) return reject_nested_enter(impl, *output);
    discard_instruction(impl);
    impl.invocation_retired = 0U;
    if (block->abi_version != PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION ||
        block->struct_size != sizeof(PspCompiledBlockV1) ||
        block->reserved != 0U) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_ABI_MISMATCH);
    }
    if (block->entry_pc != impl.state.pc) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_ENTRY_MISMATCH);
    }
    if (!coherent_control_frontier(impl.state)) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
    }
    if (block->entry_in_delay_slot > 1U ||
        block->entry_next_pc != impl.state.next_pc ||
        (block->entry_in_delay_slot != 0U) != impl.state.in_delay_slot ||
        block->entry_delay_slot_owner_pc != impl.state.delay_slot_owner_pc) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH);
    }
    const auto privilege = current_dispatch_privilege(impl);
    if (!privilege.has_value()) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
    }
    if (block->profile != profile_value(impl.state)) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (!provenance_matches(*block, impl.state.provenance)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH);
    }
    if (!impl.state.runnable || impl.state.gpr[0] != 0U ||
        impl.state.count_active_cycles_valid ||
        impl.state.cop0.exception_control_profile !=
            pcpu::Cop0ExceptionControlProfile::Unsupported ||
        impl.state.cop0.interrupt_control_profile !=
            pcpu::Cop0InterruptControlProfile::Unsupported ||
        impl.state.cop0.status_profile != pcpu::Cop0StatusProfile::Unsupported ||
        impl.next_invocation_generation == 0U ||
        impl.next_invocation_generation ==
            std::numeric_limits<std::uint64_t>::max()) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
    }
    impl.invocation_core = impl.state.core;
    impl.invocation_privilege = *privilege;
    impl.invocation_provenance = impl.state.provenance;
    impl.invocation_generation = impl.next_invocation_generation++;
    const auto dispatch_status = impl.memory.begin_dispatch(
        &impl, impl.invocation_generation, impl.state,
        impl.dispatch_token);
    switch (dispatch_status) {
      case pcpu::MemoryCapabilityStatus::Unsupported:
        impl.dispatch_claimed = false;
        break;
      case pcpu::MemoryCapabilityStatus::Rejected:
        return fail(impl, *output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
      case pcpu::MemoryCapabilityStatus::Success:
        impl.dispatch_claimed = true;
        break;
      default:
        return fail(impl, *output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    impl.entered = true;
    initialize_exit(*output);
    return 1;
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

namespace {

enum class ExactLikelyControl {
  None,
  Bltzall,
  Bgezall,
  MainLikelyBranch,
};

// Which dedicated compiled ABI the caller implements. SYNC is refused by the
// generic begin path because retiring it requires a barrier-aware epilogue:
// its barrier surrenders the dispatch authority the ordinary block exit still
// demands. Only the dedicated barrier operation may begin one, and it says so
// explicitly rather than the gate having to infer intent.
enum class DedicatedAbi {
  None,
  Barrier,
  // SYSCALL and BREAK. Their control class is kException, which the generic
  // control gate below refuses because an exception-class instruction must not
  // retire through an ordinary linear or delayed-transfer path. Only the
  // dedicated exception operation, which performs the architectural entry
  // itself, may begin one.
  Exception,
};

int begin_instruction_impl(PspCompiledRuntime::Impl& impl,
                           const std::uint32_t pc,
                           const std::uint32_t expected_word,
                           const ExactLikelyControl exact_likely_control,
                           PspCompiledExitV1& output,
                           const DedicatedAbi dedicated_abi =
                               DedicatedAbi::None) {
  if (!impl.entered || impl.instruction_active) {
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
  }
  if (require_dispatch_identity(impl, output) == 0) return 0;
  if (pc != impl.state.pc) {
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_ENTRY_MISMATCH);
  }
  if (impl.remaining_budget == 0U) {
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET);
  }
  if (impl.state.retired_cycles == std::numeric_limits<std::uint64_t>::max()) {
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_CYCLE_EXHAUSTED);
  }
  if (impl.state.next_event_deadline <= impl.state.retired_cycles) {
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY);
  }
  pcpu::MemoryFault memory_fault;
  std::uint32_t fetched_word = 0U;
  bool fetched = false;
  bool captured = false;
  bool capture_handled = false;
  if (impl.dispatch_claimed) {
    const auto capture_status = impl.memory.capture_compiled_fetch(
        &impl, impl.dispatch_token, impl.state, pc, impl.captured_fetch_ticket,
        fetched, fetched_word, memory_fault);
    switch (capture_status) {
      case pcpu::MemoryCapabilityStatus::Unsupported:
        break;
      case pcpu::MemoryCapabilityStatus::Rejected:
        return fail(impl, output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
      case pcpu::MemoryCapabilityStatus::Success:
        capture_handled = true;
        captured = true;
        impl.captured_fetch_pending = true;
        impl.captured_fetch_address = pc;
        impl.captured_fetch_outcome = {fetched, fetched ? fetched_word : 0U,
                                       memory_fault.kind, memory_fault.address};
        impl.captured_expected_word = expected_word;
        impl.captured_exit_reason = 0U;
        impl.captured_exit_detail = 0U;
        impl.captured_exit_address = 0U;
        break;
      default:
        return fail(impl, output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
  }
  if (!capture_handled) {
    fetched = impl.memory.fetch_u32(impl.state, pc, fetched_word, memory_fault);
  }
  if (!fetched) {
    impl.raw_word = 0U;
    if (captured) {
      impl.captured_exit_reason =
          PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT;
      return captured_fetch_exit(
          impl, output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT,
          static_cast<std::uint32_t>(memory_fault.kind), memory_fault.address,
          expected_word);
    }
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT,
                static_cast<std::uint32_t>(memory_fault.kind),
                memory_fault.address, expected_word);
  }
  impl.raw_word = fetched_word;
  const auto retain_captured_exit = [&](const PspCompiledExitReason reason) {
    return captured_fetch_exit(impl, output, reason, 0U, pc, expected_word);
  };
  if (fetched_word != expected_word) {
    if (captured) {
      return retain_captured_exit(PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH);
    }
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH, 0U, pc,
                expected_word);
  }
  const auto decoded = pallegrex::decode(fetched_word, impl.state.profile(),
                                         decode_context(impl.state));
  pallegrex::Diagnostic diagnostic;
  const bool decoded_bltzall =
      decoded.instruction != nullptr &&
      decoded.instruction->id == pallegrex::InstructionId::kBltzall;
  const bool decoded_bgezall =
      decoded.instruction != nullptr &&
      decoded.instruction->id == pallegrex::InstructionId::kBgezall;
  const bool exact_likely_control_matches =
      exact_likely_control == ExactLikelyControl::None ||
      (exact_likely_control == ExactLikelyControl::Bltzall &&
       decoded_bltzall) ||
      (exact_likely_control == ExactLikelyControl::Bgezall &&
       decoded_bgezall) ||
      exact_likely_control == ExactLikelyControl::MainLikelyBranch;
  const bool requires_dedicated_compiled_abi =
      decoded.instruction != nullptr &&
      decoded.instruction->id == pallegrex::InstructionId::kSync &&
      dedicated_abi != DedicatedAbi::Barrier;
  // CACHE first surrenders ordering authority in the interpreter, which may
  // execute selectors admitted by the configured hardware evidence profile.
  // Never admit it into a generic compiled instruction transaction;
  // that transaction would otherwise retire the decoded linear row without
  // running the required barrier. Returning unsupported is the deterministic,
  // pre-effect deopt/replay handoff to the authoritative interpreter.
  const bool requires_interpreter_replay =
      decoded.instruction != nullptr &&
      (decoded.instruction->id == pallegrex::InstructionId::kCache ||
       decoded.instruction->id == pallegrex::InstructionId::kMfc0Count ||
       decoded.instruction->id == pallegrex::InstructionId::kMtc0Count ||
       decoded.instruction->id == pallegrex::InstructionId::kMtc0Compare ||
       decoded.instruction->id == pallegrex::InstructionId::kMtc0Ebase);
  if (decoded.status != pallegrex::DecodeStatus::kDecoded ||
      decoded.instruction == nullptr ||
      !pallegrex::execution_gate(decoded, diagnostic) ||
      requires_dedicated_compiled_abi ||
      requires_interpreter_replay ||
      !exact_likely_control_matches ||
      (exact_likely_control == ExactLikelyControl::None &&
       requires_delay_annul(decoded.instruction->control))) {
    if (captured) {
      return retain_captured_exit(
          PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION);
    }
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                0U, pc, expected_word);
  }
  const auto cost = impl.timing.cost(decoded.instruction);
  if (cost == 0U || impl.state.retired_cycles >
                        std::numeric_limits<std::uint64_t>::max() - cost) {
    if (captured && !abandon_captured_fetch(impl)) {
      return fail(impl, output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_CYCLE_EXHAUSTED);
  }
  const auto control = decoded.instruction->control;
  // An exception-class instruction is admitted only for the dedicated exception
  // operation, which enters the guest exception itself instead of retiring
  // through a linear or delayed-transfer shape. Without this the operation is
  // unreachable: every SYSCALL and BREAK it is emitted for would be refused
  // here as an unsupported control class.
  const bool dedicated_exception =
      dedicated_abi == DedicatedAbi::Exception &&
      control == pallegrex::ControlFlow::kException;
  if (exact_likely_control == ExactLikelyControl::None &&
      control != pallegrex::ControlFlow::kLinear &&
      !is_delayed_control(control) && !dedicated_exception) {
    if (captured) {
      return retain_captured_exit(
          PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION);
    }
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                0U, pc, expected_word);
  }
  if (impl.state.in_delay_slot &&
      (is_delayed_control(control) ||
       exact_likely_control != ExactLikelyControl::None)) {
    if (captured) {
      return retain_captured_exit(
          PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT);
    }
    return fail(impl, output, PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT, 0U,
                pc, expected_word);
  }
  impl.instruction_active = true;
  impl.instruction_pc = impl.state.pc;
  impl.old_next_pc = impl.state.next_pc;
  impl.instruction_cost = cost;
  impl.instruction = decoded.instruction;
  impl.pending_gpr_mask = 0U;
  impl.pending_hi_valid = false;
  impl.pending_lo_valid = false;
  impl.pending_interrupt_control_valid = false;
  impl.pending_status_ie_valid = false;
  impl.pending_store = false;
  initialize_exit(output);
  return 1;
}

}  // namespace

extern "C" int psprecomp_compiled_begin_instruction(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    return begin_instruction_impl(*runtime->impl_, pc, expected_word,
                                  ExactLikelyControl::None, *output);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_bltzall(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, std::uint32_t* delay_executes,
    PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (delay_executes == nullptr) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::Bltzall, *output) == 0) {
      return 0;
    }

    const auto source_index =
        static_cast<std::uint8_t>((impl.raw_word >> 21U) & 31U);
    const auto source = impl.state.read_gpr(source_index);
    const bool taken = (source & UINT32_C(0x80000000)) != 0U;
    const auto displacement =
        static_cast<std::uint32_t>(static_cast<std::int32_t>(
            static_cast<std::int16_t>(impl.raw_word & UINT32_C(0xffff))))
        << 2U;
    const auto destination = impl.old_next_pc + displacement;
    impl.pending_gpr[31U] = impl.old_next_pc + 4U;
    impl.pending_gpr_mask |= UINT32_C(1) << 31U;

    const auto shape = taken ? RetirementShape::LikelyControlTaken
                             : RetirementShape::LikelyControlAnnulled;
    if (commit_instruction(impl, *output, shape, destination) == 0) {
      return 0;
    }
    *delay_executes = taken ? 1U : 0U;
    return 1;
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_bgezall(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, std::uint32_t* delay_executes,
    PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (delay_executes == nullptr) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::Bgezall, *output) == 0) {
      return 0;
    }

    const auto source_index =
        static_cast<std::uint8_t>((impl.raw_word >> 21U) & 31U);
    const auto source = impl.state.read_gpr(source_index);
    const bool taken = (source & UINT32_C(0x80000000)) == 0U;
    const auto displacement =
        static_cast<std::uint32_t>(static_cast<std::int32_t>(
            static_cast<std::int16_t>(impl.raw_word & UINT32_C(0xffff))))
        << 2U;
    const auto destination = impl.old_next_pc + displacement;
    impl.pending_gpr[31U] = impl.old_next_pc + 4U;
    impl.pending_gpr_mask |= UINT32_C(1) << 31U;

    const auto shape = taken ? RetirementShape::LikelyControlTaken
                             : RetirementShape::LikelyControlAnnulled;
    if (commit_instruction(impl, *output, shape, destination) == 0) {
      return 0;
    }
    *delay_executes = taken ? 1U : 0U;
    return 1;
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

namespace {

int reject_exact_opcode(PspCompiledRuntime::Impl& impl,
                        PspCompiledExitV1& output,
                        const std::uint32_t pc,
                        const std::uint32_t expected_word) noexcept {
  // Unlike an ordinary begin-instruction rejection, invoking an exact
  // operation for another opcode is an ABI protocol failure by generated code,
  // not an interpreter-fallback request. Relinquish any captured fetch and all
  // staged authority before returning the terminal rejection.
  if (!abandon_captured_fetch(impl)) {
    return fail(impl, output,
                PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
  }
  return fail(impl, output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
              0U, pc, expected_word);
}

// Which store-width contract a staged store is held to. AlignedScalar is the
// architectural SB/SH/SW contract: exactly 1, 2, or 4 bytes, naturally
// aligned, raising the misaligned-store address error otherwise.
// ExactPartial additionally admits the 3-byte width and imposes no natural
// alignment, because the SWL/SWR transfer width is derived from the effective
// address and a partial transfer has no natural alignment to violate.
enum class StoreWidthContract { AlignedScalar, ExactPartial };

// Not noexcept: the memory classification and lease callbacks may throw, and
// the extern "C" entry points below own the single catch that converts a host
// exception into a structured exit. Marking these helpers noexcept would
// terminate instead of unwinding to that handler.
int stage_exact_store(PspCompiledRuntime::Impl& impl, std::uint32_t address,
                      std::uint32_t value, std::uint32_t size,
                      StoreWidthContract contract,
                      PspCompiledExitV1* output);

std::uint32_t exact_memory_address(
    const PspCompiledRuntime::Impl& impl) noexcept {
  const auto base_index =
      static_cast<std::uint8_t>((impl.raw_word >> 21U) & 31U);
  const auto displacement = static_cast<std::uint32_t>(
      static_cast<std::int32_t>(
          static_cast<std::int16_t>(impl.raw_word & UINT32_C(0xffff))));
  return impl.state.read_gpr(base_index) + displacement;
}

// Status.CU1 is architectural bit 29. It is checked before any transfer or
// address effect, matching the interpreter's COP1 memory path exactly. The
// compiled tier does not enter the guest CoprocessorUnusable exception
// itself: SYSCALL and BREAK have dedicated exception bindings, COP1 does not,
// so a disabled COP1 exits terminally before any effect and the dispatcher
// replays the instruction in the interpreter, which owns that entry path.
// Inventing an exception entry here would be inventing behavior.
bool cop1_usable(const PspCompiledRuntime::Impl& impl) noexcept {
  constexpr std::uint32_t kCoprocessor1Usable = UINT32_C(1) << 29U;
  return (impl.state.cop0.status & kCoprocessor1Usable) != 0U;
}

// Status.CU0 is architectural bit 28. Unlike CU1 it only gates User execution:
// kernel code reaches the COP0 control bank regardless, which is why the
// interpreter tests privilege first and consults this bit only for User.
bool cop0_usable(const PspCompiledRuntime::Impl& impl) noexcept {
  constexpr std::uint32_t kCoprocessor0Usable = UINT32_C(1) << 28U;
  return (impl.state.cop0.status & kCoprocessor0Usable) != 0U;
}

int reject_coprocessor_unusable(PspCompiledRuntime::Impl& impl,
                                PspCompiledExitV1& output,
                                const std::uint32_t pc,
                                const std::uint32_t expected_word,
                                const std::uint32_t coprocessor) noexcept {
  // Relinquish the captured fetch and all staged authority before returning,
  // so the interpreter replays the instruction from unmodified state.
  if (!abandon_captured_fetch(impl)) {
    return fail(impl, output,
                PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
  }
  return fail(impl, output, PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE,
              coprocessor, pc, expected_word);
}

}  // namespace

extern "C" int psprecomp_compiled_execute_main_lw(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLw) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    return psprecomp_compiled_load_word_and_retire(
        runtime, exact_memory_address(impl), output);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_lwl(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLwl) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    const auto destination =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    const auto byte_offset = address & 3U;
    const auto access_address = address & ~UINT32_C(3);
    const auto size = byte_offset + 1U;
    const auto old_value = impl.state.read_gpr(destination);
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    pcpu::MemoryFault memory_fault;
    std::uint32_t loaded = 0U;
    if (!impl.memory.load(impl.state, access_address, size, loaded,
                          memory_fault)) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(memory_fault.kind),
                  memory_fault.address);
    }
    if (require_active(impl, *output) == 0) return 0;
    if (destination != 0U) {
      const auto shift = (3U - byte_offset) * 8U;
      const auto mask =
          size == 4U ? UINT32_MAX
                     : ((UINT32_C(1) << (size * 8U)) - 1U) << shift;
      impl.pending_gpr[destination] =
          (old_value & ~mask) | ((loaded << shift) & mask);
      impl.pending_gpr_mask |= UINT32_C(1) << destination;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_lwr(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLwr) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    const auto destination =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    // LWR reads the source base before staging the destination, so a
    // rs == rt instruction still uses the pre-instruction base value.
    const auto address = exact_memory_address(impl);
    const auto byte_offset = address & 3U;
    // Unlike LWL, the LWR access begins at the unaligned effective address
    // and runs to the end of the containing word.
    const auto access_address = address;
    const auto size = 4U - byte_offset;
    const auto old_value = impl.state.read_gpr(destination);
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    pcpu::MemoryFault memory_fault;
    std::uint32_t loaded = 0U;
    if (!impl.memory.load(impl.state, access_address, size, loaded,
                          memory_fault)) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(memory_fault.kind),
                  memory_fault.address);
    }
    if (require_active(impl, *output) == 0) return 0;
    if (destination != 0U) {
      // LWR merges into the low bytes of the destination, so the shift is
      // always zero and the mask covers exactly the transferred bytes.
      const auto mask =
          size == 4U ? UINT32_MAX : (UINT32_C(1) << (size * 8U)) - 1U;
      impl.pending_gpr[destination] = (old_value & ~mask) | (loaded & mask);
      impl.pending_gpr_mask |= UINT32_C(1) << destination;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_lbu(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLbu) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    const auto destination =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    pcpu::MemoryFault memory_fault;
    std::uint32_t value = 0U;
    if (!impl.memory.load(impl.state, address, 1U, value, memory_fault)) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(memory_fault.kind),
                  memory_fault.address);
    }
    if (require_active(impl, *output) == 0) return 0;
    if (destination != 0U) {
      impl.pending_gpr[destination] = value & UINT32_C(0xff);
      impl.pending_gpr_mask |= UINT32_C(1) << destination;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_lb(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLb) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    const auto destination =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    pcpu::MemoryFault memory_fault;
    std::uint32_t value = 0U;
    if (!impl.memory.load(impl.state, address, 1U, value, memory_fault)) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(memory_fault.kind),
                  memory_fault.address);
    }
    if (require_active(impl, *output) == 0) return 0;
    value &= UINT32_C(0xff);
    if ((value & UINT32_C(0x80)) != 0U) {
      value |= UINT32_C(0xffffff00);
    }
    if (destination != 0U) {
      impl.pending_gpr[destination] = value;
      impl.pending_gpr_mask |= UINT32_C(1) << destination;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_lh(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLh) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    const auto destination =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    if ((address & 1U) != 0U) {
      if (impl.captured_fetch_pending) {
        return captured_fetch_exit(
            impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
            static_cast<std::uint32_t>(
                pcpu::MemoryFaultKind::AddressError),
            address, impl.captured_expected_word);
      }
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(
                      pcpu::MemoryFaultKind::AddressError),
                  address);
    }
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    pcpu::MemoryFault memory_fault;
    std::uint32_t value = 0U;
    if (!impl.memory.load(impl.state, address, 2U, value, memory_fault)) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(memory_fault.kind),
                  memory_fault.address);
    }
    if (require_active(impl, *output) == 0) return 0;
    if (destination != 0U) {
      const auto low = value & UINT32_C(0xffff);
      impl.pending_gpr[destination] =
          (low ^ UINT32_C(0x8000)) - UINT32_C(0x8000);
      impl.pending_gpr_mask |= UINT32_C(1) << destination;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_lhu(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLhu) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    const auto destination =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    if ((address & 1U) != 0U) {
      if (impl.captured_fetch_pending) {
        return captured_fetch_exit(
            impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
            static_cast<std::uint32_t>(
                pcpu::MemoryFaultKind::AddressError),
            address, impl.captured_expected_word);
      }
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(
                      pcpu::MemoryFaultKind::AddressError),
                  address);
    }
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    pcpu::MemoryFault memory_fault;
    std::uint32_t value = 0U;
    if (!impl.memory.load(impl.state, address, 2U, value, memory_fault)) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(memory_fault.kind),
                  memory_fault.address);
    }
    if (require_active(impl, *output) == 0) return 0;
    if (destination != 0U) {
      impl.pending_gpr[destination] = value & UINT32_C(0xffff);
      impl.pending_gpr_mask |= UINT32_C(1) << destination;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_sw(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kSw) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    const auto source_index =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    const auto value = impl.state.read_gpr(source_index);
    if (psprecomp_compiled_store(runtime, address, value, 4U, output) == 0) {
      return 0;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_lwc1(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLwc1) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_fpr_mask != 0U ||
        impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    // CU1 precedes the effective address, so a disabled COP1 leaves the
    // destination FPR and the address computation entirely unobserved.
    if (!cop1_usable(impl)) {
      return reject_coprocessor_unusable(impl, *output, pc, expected_word, 1U);
    }
    const auto destination =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    // The aligned COP1 transfer reuses the scalar word fault path, and an
    // address error leaves the destination FPR unchanged.
    if ((address & 3U) != 0U) {
      if (impl.captured_fetch_pending) {
        return captured_fetch_exit(
            impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
            static_cast<std::uint32_t>(pcpu::MemoryFaultKind::AddressError),
            address, impl.captured_expected_word);
      }
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(
                      pcpu::MemoryFaultKind::AddressError),
                  address);
    }
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    std::uint32_t value = 0U;
    bool leased = false;
    if (impl.dispatch_claimed) {
      const auto lease_status = impl.memory.acquire_cached_load_lease(
          impl.dispatch_token, impl.state, address, 4U, impl.load_lease);
      switch (lease_status) {
        case pcpu::MemoryCapabilityStatus::Unsupported:
          break;
        case pcpu::MemoryCapabilityStatus::Rejected:
          return fail(impl, *output,
                      PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                      0U, address);
        case pcpu::MemoryCapabilityStatus::Success:
          leased = true;
          break;
        default:
          return fail(impl, *output,
                      PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                      0U, address);
      }
    }
    if (leased) {
      const auto read_status = impl.memory.read_cached_load_lease(
          impl.dispatch_token, impl.load_lease, value);
      if (read_status != pcpu::MemoryCapabilityStatus::Success) {
        return fail(impl, *output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                    0U, address);
      }
    } else {
      pcpu::MemoryFault memory_fault;
      if (!impl.memory.load(impl.state, address, 4U, value, memory_fault)) {
        return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                    static_cast<std::uint32_t>(memory_fault.kind),
                    memory_fault.address);
      }
    }
    if (require_active(impl, *output) == 0) return 0;
    // The loaded word is stored uninterpreted: no host floating-point
    // conversion, so signed zero and NaN payloads survive exactly.
    impl.pending_fpr[destination] = value;
    impl.pending_fpr_mask |= UINT32_C(1) << destination;
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_swc1(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kSwc1) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    // CU1 precedes the effective address and the source read alike.
    if (!cop1_usable(impl)) {
      return reject_coprocessor_unusable(impl, *output, pc, expected_word, 1U);
    }
    const auto source_index =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    // SWC1 is a naturally aligned scalar word store, so it is held to the
    // architectural AlignedScalar contract rather than the SWL/SWR partial
    // one: a misaligned effective address is an address error, not a
    // narrowed transfer.
    const auto value = impl.state.read_fpr(source_index);
    if (psprecomp_compiled_store(runtime, address, value, 4U, output) == 0) {
      return 0;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_cop1_transport(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }

    using Id = pallegrex::InstructionId;
    const auto id = impl.instruction->id;
    const bool admitted =
        id == Id::kMfc1 || id == Id::kMtc1 || id == Id::kMovs ||
        id == Id::kCfc1Fcr0 || id == Id::kCfc1Fcr25 ||
        id == Id::kCfc1Fcr26 || id == Id::kCfc1Fcr27 ||
        id == Id::kCfc1Fcr28 || id == Id::kCfc1Fcr31 ||
        id == Id::kCtc1Fcr0 ||
        // The executable scalar-COP1 rows share this guarded call: every
        // operand derives from the validated live word and CpuState, so no
        // FPR or FCR value crosses the compiled boundary and no ABI
        // extension is needed, exactly like the transports above.
        id == Id::kAbss || id == Id::kNegs ||
        id == Id::kCfs || id == Id::kCuns || id == Id::kCeqs ||
        id == Id::kCueqs || id == Id::kColts || id == Id::kCults ||
        id == Id::kColes || id == Id::kCules || id == Id::kCsfs ||
        id == Id::kCngles || id == Id::kCseqs || id == Id::kCngls ||
        id == Id::kClts || id == Id::kCnges || id == Id::kCles ||
        id == Id::kCngts ||
        id == Id::kTruncws || id == Id::kCeilws ||
        id == Id::kFloorws || id == Id::kCvtws || id == Id::kCvtsw ||
        id == Id::kAdds || id == Id::kSubs || id == Id::kMuls ||
        id == Id::kDivs || id == Id::kSqrts || id == Id::kCtc1Fcr31;
    if (!admitted) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_fpr_mask != 0U ||
        impl.pending_store || impl.pending_fcr31_valid ||
        impl.pending_hi_valid || impl.pending_lo_valid ||
        impl.pending_interrupt_control_valid ||
        impl.pending_status_ie_valid) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    // CU1 gates every admitted row and is checked before any register is read
    // or staged, so a disabled COP1 leaves the whole instruction unobserved.
    if (!cop1_usable(impl)) {
      return reject_coprocessor_unusable(impl, *output, pc, expected_word, 1U);
    }

    // No admitted row touches memory, so the captured fetch stays held until
    // commit_instruction relinquishes it, exactly as for the HI/LO rows.
    const auto rt = static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto fs = static_cast<std::uint8_t>((impl.raw_word >> 11U) & 31U);
    const auto fd = static_cast<std::uint8_t>((impl.raw_word >> 6U) & 31U);
    const auto ft = rt;
    // GPR 0 is hardwired zero and is never staged. FPR 0 has no such
    // exemption, so the FPR stores below stage index 0 like any other.
    // The index-0 guard here is defense in depth rather than the sole
    // enforcement: the shared GPR commit loop already starts at index 1, so a
    // staged GPR 0 could not reach the register file either way. It is kept
    // because the exact LW path states the same contract at its own staging
    // site, and stating it locally is what makes the GPR/FPR asymmetry legible.
    const auto stage_gpr = [&impl](const std::uint8_t index,
                                   const std::uint32_t value) noexcept {
      if (index == 0U) return;
      impl.pending_gpr[index] = value;
      impl.pending_gpr_mask |= UINT32_C(1) << index;
    };
    const auto stage_fpr = [&impl](const std::uint8_t index,
                                   const std::uint32_t value) noexcept {
      impl.pending_fpr[index] = value;
      impl.pending_fpr_mask |= UINT32_C(1) << index;
    };
    // A corpus-unrepresented operand class is an interpreter-fallback request,
    // not a generated-code defect: nothing has been staged, so the state is
    // exactly what the interpreter needs to re-execute from. Declining with
    // the captured fetch retained lets the dispatcher replay the equal word
    // and take the identical fail-closed fault, the same contract as the
    // trapping-ADD/SUB overflow decline.
    const auto decline_unsupported = [&impl, &output]()
                                         -> int {
      if (impl.captured_fetch_pending) {
        return captured_fetch_exit(
            impl, *output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
            0U, 0U, impl.captured_expected_word);
      }
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION);
    };
    switch (id) {
      case Id::kMfc1:
        stage_gpr(rt, impl.state.read_fpr(fs));
        break;
      case Id::kMtc1:
        impl.pending_fpr[fs] = impl.state.read_gpr(rt);
        impl.pending_fpr_mask |= UINT32_C(1) << fs;
        break;
      case Id::kMovs:
        impl.pending_fpr[fd] = impl.state.read_fpr(fs);
        impl.pending_fpr_mask |= UINT32_C(1) << fd;
        break;
      case Id::kCfc1Fcr0:
        // The pinned FCR0 implementation and revision word, transcribed from
        // the interpreter rather than recomputed here.
        stage_gpr(rt, UINT32_C(0x00003351));
        break;
      case Id::kCfc1Fcr31:
        stage_gpr(rt, impl.state.cop1.fcr31);
        break;
      case Id::kCfc1Fcr25:
      case Id::kCfc1Fcr26:
      case Id::kCfc1Fcr27:
      case Id::kCfc1Fcr28:
        // These four control reads yield zero in the pinned specification
        // these rows were transcribed from.
        stage_gpr(rt, 0U);
        break;
      case Id::kCtc1Fcr0:
        // A write to the read-only implementation register retires with no
        // architectural effect.
        break;
      case Id::kAbss:
      case Id::kNegs: {
        // Pure sign-bit bit-ops; NaN is corpus-unrepresented for unary ops
        // (HW-FPU-002) and declines rather than guessing an encoding.
        const auto operand = impl.state.read_fpr(fs);
        if (pfpu::is_nan_word(operand)) {
          return decline_unsupported();
        }
        stage_fpr(fd, id == Id::kAbss ? pfpu::abs_s(operand)
                                      : pfpu::neg_s(operand));
        break;
      }
      case Id::kCfs:
      case Id::kCuns:
      case Id::kCeqs:
      case Id::kCueqs:
      case Id::kColts:
      case Id::kCults:
      case Id::kColes:
      case Id::kCules:
      case Id::kCsfs:
      case Id::kCngles:
      case Id::kCseqs:
      case Id::kCngls:
      case Id::kClts:
      case Id::kCnges:
      case Id::kCles:
      case Id::kCngts: {
        // All 16 C.cond.S predicates write only FCC0 (fcr31 bit 23) from the
        // same transcribed predicate table the interpreter uses; flag/cause
        // semantics stay open under HW-FPU-001 and no row gates on NaN. The
        // write stages like HI/LO so retirement stays all-or-nothing.
        const auto left = impl.state.read_fpr(fs);
        const auto right = impl.state.read_fpr(ft);
        const auto ordering = pfpu::compare_s(left, right);
        const bool less = ordering == pfpu::CompareResult::kLess;
        const bool equal = ordering == pfpu::CompareResult::kEqual;
        const bool unordered = ordering == pfpu::CompareResult::kUnordered;
        bool condition = false;
        switch (id) {
          case Id::kCfs:
          case Id::kCsfs:
            condition = false;
            break;
          case Id::kCuns:
          case Id::kCngles:
            condition = unordered;
            break;
          case Id::kCeqs:
          case Id::kCseqs:
            condition = equal;
            break;
          case Id::kCueqs:
          case Id::kCngls:
            condition = equal || unordered;
            break;
          case Id::kColts:
          case Id::kClts:
            condition = less;
            break;
          case Id::kCults:
          case Id::kCnges:
            condition = less || unordered;
            break;
          case Id::kColes:
          case Id::kCles:
            condition = less || equal;
            break;
          case Id::kCules:
          case Id::kCngts:
          default:
            condition = less || equal || unordered;
            break;
        }
        constexpr std::uint32_t kFcc0Bit = 1U << 23U;
        impl.pending_fcr31 =
            condition ? (impl.state.cop1.fcr31 | kFcc0Bit)
                      : (impl.state.cop1.fcr31 & ~kFcc0Bit);
        impl.pending_fcr31_valid = true;
        break;
      }
      case Id::kTruncws:
      case Id::kCeilws:
      case Id::kFloorws:
      case Id::kCvtws: {
        // Bit-exact W.S conversion with the fixed rounding rule for
        // TRUNC/CEIL/FLOOR and the live fcr31 rounding field for CVT.W.S.
        const auto operand = impl.state.read_fpr(fs);
        pfpu::RoundingMode rounding_mode;
        switch (id) {
          case Id::kTruncws:
            rounding_mode = pfpu::RoundingMode::kRoundToZero;
            break;
          case Id::kCeilws:
            rounding_mode = pfpu::RoundingMode::kRoundUp;
            break;
          case Id::kFloorws:
            rounding_mode = pfpu::RoundingMode::kRoundDown;
            break;
          default:
            rounding_mode =
                pfpu::rounding_mode_from_fcr31(impl.state.cop1.fcr31);
            break;
        }
        stage_fpr(fd, pfpu::convert_s_to_w(operand, rounding_mode));
        break;
      }
      case Id::kCvtsw: {
        // CVT.S.W reads the live rounding field per the MIPS IV CVT.fmt
        // specification; every int32 magnitude is representable, so there is
        // no saturation or NaN case to gate.
        const auto operand = impl.state.read_fpr(fs);
        stage_fpr(fd, pfpu::convert_w_to_s(
                          operand,
                          pfpu::rounding_mode_from_fcr31(impl.state.cop1.fcr31)));
        break;
      }
      case Id::kAdds:
      case Id::kSubs:
      case Id::kMuls:
      case Id::kDivs: {
        // Row operand order is (FT, FS, FD): fd = fs OP ft, matching the
        // interpreter's transcription of fpu.c's operand binding. NaN
        // operands and the other per-op corpus-unrepresented classes gate
        // before any staging (HW-FPU-002), as does an overflow-producing
        // result value (HW-FPU-003).
        const auto left = impl.state.read_fpr(fs);
        const auto right = impl.state.read_fpr(ft);
        bool gated = false;
        switch (id) {
          case Id::kAdds:
            gated = pfpu::gate_add(left, right);
            break;
          case Id::kSubs:
            gated = pfpu::gate_sub(left, right);
            break;
          case Id::kMuls:
            gated = pfpu::gate_mul(left, right);
            break;
          default:
            gated = pfpu::gate_div(left, right);
            break;
        }
        if (gated) {
          return decline_unsupported();
        }
        // RM-aware per the same fcr31 bits 1..0 mechanism the interpreter
        // applies; none of the four writes fcr31.
        const auto rounding_mode =
            pfpu::rounding_mode_from_fcr31(impl.state.cop1.fcr31);
        const auto flush_subnormal =
            pfpu::flush_to_zero_from_fcr31(impl.state.cop1.fcr31);
        pfpu::ArithResult result{};
        switch (id) {
          case Id::kAdds:
            result = pfpu::add_s(left, right, rounding_mode, flush_subnormal);
            break;
          case Id::kSubs:
            result = pfpu::sub_s(left, right, rounding_mode, flush_subnormal);
            break;
          case Id::kMuls:
            result = pfpu::mul_s(left, right, rounding_mode, flush_subnormal);
            break;
          default:
            result = pfpu::div_s(left, right, rounding_mode, flush_subnormal);
            break;
        }
        if (result.overflow) {
          return decline_unsupported();
        }
        stage_fpr(fd, result.word);
        break;
      }
      case Id::kSqrts: {
        // Row operand order is (FS, FD). NaN, negative, and zero operands are
        // corpus-unrepresented (HW-FPU-002); +infinity is covered.
        const auto operand = impl.state.read_fpr(fs);
        if (pfpu::gate_sqrt(operand)) {
          return decline_unsupported();
        }
        const auto result = pfpu::sqrt_s(
            operand, pfpu::rounding_mode_from_fcr31(impl.state.cop1.fcr31),
            pfpu::flush_to_zero_from_fcr31(impl.state.cop1.fcr31));
        if (result.overflow) {
          return decline_unsupported();
        }
        stage_fpr(fd, result.word);
        break;
      }
      case Id::kCtc1Fcr31: {
        // The corpus-proven write mask executes as a full-register
        // overwrite; a write that would leave an exception-enable bit
        // nonzero declines (HW-FPU-001): no measured row ever arms an enable
        // and then triggers the corresponding floating-point exception. The
        // write stages like HI/LO so retirement stays all-or-nothing.
        const auto written = impl.state.read_gpr(rt);
        if ((written & pfpu::kFcr31EnableFieldMask) != 0U) {
          return decline_unsupported();
        }
        impl.pending_fcr31 = written & pfpu::kFcr31ProvenWritableMask;
        impl.pending_fcr31_valid = true;
        break;
      }
      default:
        return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_sb(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kSb) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    const auto source_index =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    const auto value =
        impl.state.read_gpr(source_index) & UINT32_C(0xff);
    if (psprecomp_compiled_store(runtime, address, value, 1U, output) == 0) {
      return 0;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_sh(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kSh) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    const auto source_index =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto address = exact_memory_address(impl);
    const auto value =
        impl.state.read_gpr(source_index) & UINT32_C(0xffff);
    if (psprecomp_compiled_store(runtime, address, value, 2U, output) == 0) {
      return 0;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

namespace {

// Shared exact lowering for the two partial-word stores. Both derive every
// operand from the validated live word and CPU state; the caller supplies
// only which opcode it is willing to accept. SWL aligns the access down to
// the containing word, transfers byte_offset + 1 bytes, and supplies the
// high bytes of rt; SWR accesses the unaligned effective address itself,
// transfers 4 - byte_offset bytes, and supplies the low bytes. This matches
// the interpreter's shared kSwl/kSwr case exactly, including passing the
// shifted source through unmasked and letting the memory width discard the
// bytes above it.
int execute_main_partial_store(PspCompiledRuntime::Impl& impl,
                               const std::uint32_t pc,
                               const std::uint32_t expected_word,
                               const bool left,
                               PspCompiledExitV1* const output) {
  if (!impl.entered || impl.instruction_active) {
    return begin_instruction_impl(impl, pc, expected_word,
                                  ExactLikelyControl::None, *output);
  }
  if (require_dispatch_identity(impl, *output) == 0) return 0;
  if (impl.state.core != pcpu::CoreId::Main) {
    return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
  }
  if (begin_instruction_impl(impl, pc, expected_word,
                             ExactLikelyControl::None, *output) == 0) {
    return 0;
  }
  const auto required = left ? pallegrex::InstructionId::kSwl
                             : pallegrex::InstructionId::kSwr;
  if (impl.instruction == nullptr || impl.instruction->id != required) {
    return reject_exact_opcode(impl, *output, pc, expected_word);
  }
  if (impl.pending_gpr_mask != 0U || impl.pending_store) {
    return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
  }
  const auto source_index =
      static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
  // The source is read before any transfer is staged, so rs == rt uses the
  // pre-instruction source value.
  const auto address = exact_memory_address(impl);
  const auto byte_offset = address & 3U;
  const auto size = left ? byte_offset + 1U : 4U - byte_offset;
  const auto access_address = left ? address & ~UINT32_C(3) : address;
  const auto shift = left ? (3U - byte_offset) * 8U : 0U;
  const auto value = impl.state.read_gpr(source_index) >> shift;
  if (stage_exact_store(impl, access_address, value, size,
                        StoreWidthContract::ExactPartial, output) == 0) {
    return 0;
  }
  return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
}

}  // namespace

extern "C" int psprecomp_compiled_execute_main_swl(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    return execute_main_partial_store(*runtime->impl_, pc, expected_word,
                                      true, output);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_swr(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    return execute_main_partial_store(*runtime->impl_, pc, expected_word,
                                      false, output);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_hilo(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }

    using Id = pallegrex::InstructionId;
    const auto id = impl.instruction->id;
    const bool admitted =
        id == Id::kMfhi || id == Id::kMthi ||
        id == Id::kMflo || id == Id::kMtlo ||
        id == Id::kMult || id == Id::kMultu ||
        id == Id::kMadd || id == Id::kMaddu ||
        id == Id::kMsub || id == Id::kMsubu ||
        id == Id::kDiv || id == Id::kDivu;
    if (!admitted) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }

    const auto rs =
        static_cast<std::uint8_t>((impl.raw_word >> 21U) & 31U);
    const auto rt =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto rd =
        static_cast<std::uint8_t>((impl.raw_word >> 11U) & 31U);
    const auto left = impl.state.read_gpr(rs);
    const auto right = impl.state.read_gpr(rt);
    if (id == Id::kMfhi || id == Id::kMflo) {
      if (rd != 0U) {
        impl.pending_gpr[rd] =
            id == Id::kMfhi ? impl.state.hi : impl.state.lo;
        impl.pending_gpr_mask |= UINT32_C(1) << rd;
      }
    } else if (id == Id::kMthi) {
      impl.pending_hi = left;
      impl.pending_hi_valid = true;
    } else if (id == Id::kMtlo) {
      impl.pending_lo = left;
      impl.pending_lo_valid = true;
    } else {
      std::uint32_t hi = 0U;
      std::uint32_t lo = 0U;
      if (id == Id::kDivu) {
        hi = right == 0U ? left : left % right;
        lo = right == 0U
                 ? (left <= UINT32_C(0xffff) ? UINT32_C(0xffff)
                                             : UINT32_C(0xffffffff))
                 : left / right;
      } else if (id == Id::kDiv) {
        const auto signed_left =
            static_cast<std::int64_t>(static_cast<std::int32_t>(left));
        const auto signed_right =
            static_cast<std::int64_t>(static_cast<std::int32_t>(right));
        if (right == 0U) {
          hi = left;
          lo = signed_left < 0 ? 1U : UINT32_C(0xffffffff);
        } else if (left == UINT32_C(0x80000000) &&
                   right == UINT32_C(0xffffffff)) {
          // Stated rather than relied upon. Both operands are widened to
          // int64_t above, so the general path below already computes
          // INT_MIN / -1 as +2^31 without overflow or undefined behaviour and
          // truncates to the same answer; mutation testing confirms removing
          // this arm changes nothing. It is kept because the architectural
          // result is a defined special case worth naming at the site, not
          // because the arithmetic needs rescuing.
          hi = 0U;
          lo = UINT32_C(0x80000000);
        } else {
          hi = static_cast<std::uint32_t>(signed_left % signed_right);
          lo = static_cast<std::uint32_t>(signed_left / signed_right);
        }
      } else {
        const bool signed_operation =
            id == Id::kMult || id == Id::kMadd || id == Id::kMsub;
        const auto product =
            signed_operation
                ? static_cast<std::uint64_t>(
                      static_cast<std::int64_t>(
                          static_cast<std::int32_t>(left)) *
                      static_cast<std::int64_t>(
                          static_cast<std::int32_t>(right)))
                : static_cast<std::uint64_t>(left) * right;
        std::uint64_t result = product;
        if (id == Id::kMadd || id == Id::kMaddu ||
            id == Id::kMsub || id == Id::kMsubu) {
          const auto prior =
              (static_cast<std::uint64_t>(impl.state.hi) << 32U) |
              impl.state.lo;
          result = (id == Id::kMsub || id == Id::kMsubu)
                       ? prior - product
                       : prior + product;
        }
        hi = static_cast<std::uint32_t>(result >> 32U);
        lo = static_cast<std::uint32_t>(result);
      }
      impl.pending_hi = hi;
      impl.pending_lo = lo;
      impl.pending_hi_valid = true;
      impl.pending_lo_valid = true;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_interrupt_control(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        (impl.instruction->id != pallegrex::InstructionId::kMfic &&
         impl.instruction->id != pallegrex::InstructionId::kMtic)) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.invocation_privilege != pcpu::PrivilegeMode::Kernel) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION);
    }
    const auto gpr =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    // HW-MTIC-STATUS-IE-001: under the latch profile the latch is CP0 Status
    // bit 0 and the separate latch fields are its mirror. The same rules as
    // the interpreter apply: a mirror that disagrees with Status is a model
    // inconsistency, mfic reads Status bit 0 without the MFC0 readback hazard,
    // and mtic stages a Status bit-0 write alongside the mirror.
    const bool latch_is_status_ie =
        impl.state.cop0.interrupt_latch_profile ==
        pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
    const bool status_ie = (impl.state.cop0.status & 1U) != 0U;
    if (latch_is_status_ie && impl.state.interrupt_control_valid &&
        impl.state.interrupt_control_enabled != status_ie) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
    }
    if (impl.instruction->id == pallegrex::InstructionId::kMfic) {
      if (!latch_is_status_ie && !impl.state.interrupt_control_valid) {
        return fail(impl, *output,
                    PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION);
      }
      if (gpr != 0U) {
        impl.pending_gpr[gpr] =
            latch_is_status_ie
                ? (status_ie ? 1U : 0U)
                : (impl.state.interrupt_control_enabled ? 1U : 0U);
        impl.pending_gpr_mask |= UINT32_C(1) << gpr;
      }
    } else {
      const auto value = impl.state.read_gpr(gpr);
      if (value > 1U) {
        return fail(impl, *output,
                    PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION);
      }
      impl.pending_interrupt_control = value != 0U;
      impl.pending_interrupt_control_valid = true;
      if (latch_is_status_ie) {
        impl.pending_status_ie = value != 0U;
        impl.pending_status_ie_valid = true;
      }
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_trapping_arith(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    using Id = pallegrex::InstructionId;
    if (impl.instruction == nullptr ||
        (impl.instruction->id != Id::kAdd &&
         impl.instruction->id != Id::kSub &&
         impl.instruction->id != Id::kAddi)) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_fpr_mask != 0U ||
        impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }

    const bool subtract = impl.instruction->id == Id::kSub;
    const bool immediate = impl.instruction->id == Id::kAddi;
    const auto rs = static_cast<std::uint8_t>((impl.raw_word >> 21U) & 31U);
    const auto rt = static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto rd = static_cast<std::uint8_t>((impl.raw_word >> 11U) & 31U);
    const auto destination = immediate ? rt : rd;
    const auto left = impl.state.read_gpr(rs);
    const auto right =
        immediate
            ? static_cast<std::uint32_t>(static_cast<std::int32_t>(
                  static_cast<std::int16_t>(impl.raw_word &
                                            UINT32_C(0xffff))))
            : impl.state.read_gpr(rt);
    const auto result = subtract ? left - right : left + right;
    const bool overflow = subtract
                              ? signed_subtract_overflows(left, right, result)
                              : signed_add_overflows(left, right, result);
    if (overflow) {
      // Nothing has been staged, so state is still exactly what the interpreter
      // needs to re-execute from. Retain the captured fetch and let it perform
      // the architectural entry; the compiled tier does not transcribe COP0
      // exception sequencing a second time. Detail and address are zero because
      // a trapping ALU overflow has neither a fault kind nor an address.
      if (impl.captured_fetch_pending) {
        return captured_fetch_exit(impl, *output,
                                   PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW,
                                   0U, 0U, impl.captured_expected_word);
      }
      // Without a captured fetch there is nothing to replay through, so this is
      // an ordinary terminal exit that retires nothing.
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW);
    }
    // GPR 0 stays hardwired zero; the shared commit loop also skips index 0.
    if (destination != 0U) {
      impl.pending_gpr[destination] = result;
      impl.pending_gpr_mask |= UINT32_C(1) << destination;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_cop0_read(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }

    using Id = pallegrex::InstructionId;
    const auto id = impl.instruction->id;
    const bool admitted =
        id == Id::kMfc0Status || id == Id::kMfc0Cause ||
        id == Id::kMfc0Epc || id == Id::kMfc0Ebase ||
        id == Id::kMfc0ErrorEpc || id == Id::kMfc0Cpuid;
    if (!admitted) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_fpr_mask != 0U ||
        impl.pending_store || impl.pending_cop0_control13_valid) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    // CU0 gates User execution only, so privilege is decided before the bit is
    // consulted. An indeterminate privilege is not an architectural state the
    // compiled tier may guess at: it declines and lets the interpreter, which
    // owns the full privilege model, resolve the instruction.
    const auto privilege = current_dispatch_privilege(impl);
    if (!privilege.has_value()) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
    }
    if (*privilege == pcpu::PrivilegeMode::User && !cop0_usable(impl)) {
      return reject_coprocessor_unusable(impl, *output, pc, expected_word, 0U);
    }
    if (id == Id::kMfc0Status && impl.state.cp0_status_readback_hazard) {
      // Interpreter owns the HW-CP0-001 hazard qualification. Retain captured
      // replay when present so the identical fail-closed Status read fault is
      // produced in one place.
      if (impl.captured_fetch_pending) {
        return captured_fetch_exit(
            impl, *output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
            0U, 0U, impl.captured_expected_word);
      }
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION);
    }

    const auto rt = static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    std::uint32_t value = 0U;
    switch (id) {
      case Id::kMfc0Status:
        value = impl.state.cop0.status;
        break;
      case Id::kMfc0Cause:
        value = impl.state.cop0.cause;
        break;
      case Id::kMfc0Epc:
        value = impl.state.cop0.epc;
        break;
      case Id::kMfc0Ebase:
        value = impl.state.cop0.exception_base;
        break;
      case Id::kMfc0ErrorEpc:
        value = impl.state.cop0.error_epc;
        break;
      case Id::kMfc0Cpuid:
        // CPU ID (uOFW common.S: 0 = Main, 1 = ME), derived from the
        // dispatch core rather than stored state.
        value = impl.state.core == pcpu::CoreId::MediaEngine ? 1U : 0U;
        break;
      default:
        return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    // GPR 0 stays hardwired zero; the shared commit loop also skips index 0.
    if (rt != 0U) {
      impl.pending_gpr[rt] = value;
      impl.pending_gpr_mask |= UINT32_C(1) << rt;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_cop0_control(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        (impl.instruction->id != pallegrex::InstructionId::kCfc0 &&
         impl.instruction->id != pallegrex::InstructionId::kCtc0)) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_fpr_mask != 0U ||
        impl.pending_store || impl.pending_fcr31_valid ||
        impl.pending_cop0_control13_valid) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    // CU0 gates User execution only, decided before the bit is consulted,
    // exactly like the COP0 state-read operation.
    const auto privilege = current_dispatch_privilege(impl);
    if (!privilege.has_value()) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE);
    }
    if (*privilege == pcpu::PrivilegeMode::User && !cop0_usable(impl)) {
      return reject_coprocessor_unusable(impl, *output, pc, expected_word, 0U);
    }

    const auto rt = static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto control_index =
        static_cast<std::uint8_t>((impl.raw_word >> 11U) & 31U);
    if (control_index != 13U) {
      // The emitter only admits control index 13, so reaching this guard with
      // another index is a generated-code defect; the captured fetch is
      // retained anyway so the replay path stays replay-safe and the
      // interpreter takes its identical fail-closed fault.
      if (impl.captured_fetch_pending) {
        return captured_fetch_exit(
            impl, *output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
            0U, 0U, impl.captured_expected_word);
      }
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION);
    }
    if (impl.instruction->id == pallegrex::InstructionId::kCfc0) {
      // GPR 0 stays hardwired zero; the shared commit loop also skips it.
      if (rt != 0U) {
        impl.pending_gpr[rt] = impl.state.cop0.interrupt_context;
        impl.pending_gpr_mask |= UINT32_C(1) << rt;
      }
    } else {
      // The latch write stages like HI/LO so retirement stays all-or-nothing.
      impl.pending_cop0_control13 = impl.state.read_gpr(rt);
      impl.pending_cop0_control13_valid = true;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_barrier(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output,
                                    DedicatedAbi::Barrier);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output,
                               DedicatedAbi::Barrier) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kSync) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (impl.pending_gpr_mask != 0U || impl.pending_fpr_mask != 0U ||
        impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    // The captured fetch is relinquished before the barrier fires, because the
    // barrier revokes the dispatch authority the fetch ticket is held under and
    // abandoning it afterwards would be rejected.
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    // The barrier precedes retirement so that a rejected barrier retires
    // nothing, matching the interpreter, which faults without advancing.
    if (impl.memory.dispatch_barrier(
            pcpu::MemoryBarrierReason::Synchronization) !=
        pcpu::MemoryCapabilityStatus::Success) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }

    // Retirement is performed inline rather than through commit_instruction,
    // for the same reason the exception terminal does its own: that path begins
    // with require_active, which revalidates the dispatch authority the barrier
    // just revoked and would reject this retirement as a runtime barrier. SYNC
    // has no register or memory effect, so this is the plain linear advance
    // commit_instruction would have applied, and the barrier is a host-side
    // coherence action rather than guest state, so nothing guest-visible
    // happens between the two.
    impl.state.pc = impl.old_next_pc;
    impl.state.next_pc = impl.old_next_pc + 4U;
    impl.state.in_delay_slot = false;
    impl.state.delay_slot_owner_pc = 0U;
    impl.state.fault = {};
    impl.state.retired_cycles += impl.instruction_cost;
    ++impl.invocation_retired;
    --impl.remaining_budget;
    discard_instruction(impl);

    // This operation is the block epilogue. psprecomp_compiled_leave cannot be
    // used here because it requires the dispatch authority the barrier above
    // deliberately surrendered, so the close is performed directly.
    initialize_exit(*output);
    output->reason = PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE;
    output->pc = impl.state.pc;
    output->next_pc = impl.state.next_pc;
    output->retired_instructions = impl.invocation_retired;
    output->retired_cycles = impl.state.retired_cycles;
    if (impl.dispatch_claimed) {
      // A non-Success status is expected: the barrier already revoked this
      // token. It is only tolerated when the release actually cleared the
      // claim, which release_dispatch does when the memory side agrees the
      // dispatch is no longer active. Anything else is a real failure and must
      // not be masked by the barrier.
      static_cast<void>(release_dispatch(impl));
      if (impl.dispatch_claimed) {
        return fail(impl, *output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
      }
    }
    impl.entered = false;
    impl.invocation_generation = 0U;
    return 1;
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_exception(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output,
                                    DedicatedAbi::Exception);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output,
                               DedicatedAbi::Exception) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        (impl.instruction->id != pallegrex::InstructionId::kSyscall &&
         impl.instruction->id != pallegrex::InstructionId::kBreak)) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }

    constexpr std::uint32_t kExceptionLevel = UINT32_C(1) << 1U;
    constexpr std::uint32_t kCauseCodeMask = UINT32_C(0x1f) << 2U;
    constexpr std::uint32_t kBranchDelay = UINT32_C(1) << 31U;
    constexpr std::uint32_t kBootExceptionVectors = UINT32_C(1) << 22U;
    const bool syscall =
        impl.instruction->id == pallegrex::InstructionId::kSyscall;
    if (syscall) {
      impl.state.cop0.sccode =
          ((impl.raw_word >> 6U) & UINT32_C(0x000fffff)) << 2U;
    }
    const bool already_in_exception =
        (impl.state.cop0.status & kExceptionLevel) != 0U;
    impl.state.cop0.cause &= ~kCauseCodeMask;
    impl.state.cop0.cause |=
        static_cast<std::uint32_t>(
            syscall ? pcpu::ExceptionCode::Syscall
                    : pcpu::ExceptionCode::Breakpoint)
        << 2U;
    if (!already_in_exception) {
      impl.state.cop0.cause &= ~kBranchDelay;
      impl.state.cop0.epc =
          impl.state.in_delay_slot ? impl.state.delay_slot_owner_pc
                                   : impl.state.pc;
      if (impl.state.in_delay_slot) {
        impl.state.cop0.cause |= kBranchDelay;
      }
    }
    impl.state.cop0.status |= kExceptionLevel;
    impl.state.pending_exception = true;
    const auto vector =
        (impl.state.cop0.status & kBootExceptionVectors) != 0U
            ? UINT32_C(0xbfc00200)
            : impl.state.cop0.exception_base;
    impl.state.pc = vector;
    impl.state.next_pc = vector + 4U;
    impl.state.in_delay_slot = false;
    impl.state.delay_slot_owner_pc = 0U;
    impl.state.fault = {};
    impl.state.retired_cycles += impl.instruction_cost;
    ++impl.invocation_retired;
    --impl.remaining_budget;
    discard_instruction(impl);
    initialize_exit(*output);
    return 1;
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_likely_branch(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, std::uint32_t* delay_executes,
    PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (delay_executes == nullptr) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::MainLikelyBranch,
                                    *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::MainLikelyBranch,
                               *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr ||
        (impl.instruction->id != pallegrex::InstructionId::kBeql &&
         impl.instruction->id != pallegrex::InstructionId::kBnel &&
         impl.instruction->id != pallegrex::InstructionId::kBgtzl &&
         impl.instruction->id != pallegrex::InstructionId::kBlezl &&
         impl.instruction->id != pallegrex::InstructionId::kBltzl &&
         impl.instruction->id != pallegrex::InstructionId::kBgezl &&
         impl.instruction->id != pallegrex::InstructionId::kBltzall &&
         impl.instruction->id != pallegrex::InstructionId::kBgezall &&
         impl.instruction->id != pallegrex::InstructionId::kBc1fl &&
         impl.instruction->id != pallegrex::InstructionId::kBc1tl)) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }

    const auto source_index =
        static_cast<std::uint8_t>((impl.raw_word >> 21U) & 31U);
    bool taken = false;
    const bool link =
        impl.instruction->id == pallegrex::InstructionId::kBltzall ||
        impl.instruction->id == pallegrex::InstructionId::kBgezall;
    if (impl.instruction->id == pallegrex::InstructionId::kBc1fl ||
        impl.instruction->id == pallegrex::InstructionId::kBc1tl) {
      // CU1 gates the COP1 branches before any condition read, exactly like
      // the non-likely control operation; tf selects FCC0-set or FCC0-clear
      // as the taken polarity.
      if (!cop1_usable(impl)) {
        return reject_coprocessor_unusable(impl, *output, pc, expected_word,
                                           1U);
      }
      const bool condition =
          (impl.state.cop1.fcr31 & UINT32_C(0x00800000)) != 0U;
      taken = impl.instruction->id == pallegrex::InstructionId::kBc1tl
                  ? condition
                  : !condition;
    } else if (impl.instruction->id == pallegrex::InstructionId::kBeql ||
               impl.instruction->id == pallegrex::InstructionId::kBnel) {
      const auto target_index =
          static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
      const bool equal = impl.state.read_gpr(source_index) ==
                         impl.state.read_gpr(target_index);
      taken =
          impl.instruction->id == pallegrex::InstructionId::kBeql
              ? equal
              : !equal;
    } else {
      const auto source = impl.state.read_gpr(source_index);
      const bool nonnegative =
          (source & UINT32_C(0x80000000)) == 0U;
      if (impl.instruction->id == pallegrex::InstructionId::kBgtzl) {
        taken = nonnegative && source != 0U;
      } else if (impl.instruction->id ==
                     pallegrex::InstructionId::kBlezl) {
        taken = !nonnegative || source == 0U;
      } else if (impl.instruction->id ==
                     pallegrex::InstructionId::kBltzall) {
        taken = !nonnegative;
      } else if (impl.instruction->id ==
                     pallegrex::InstructionId::kBltzl) {
        taken = !nonnegative;
      } else {
        taken = nonnegative;
      }
    }
    if (link) {
      impl.pending_gpr[31U] = impl.old_next_pc + 4U;
      impl.pending_gpr_mask |= UINT32_C(1) << 31U;
    }
    const auto displacement =
        static_cast<std::uint32_t>(static_cast<std::int32_t>(
            static_cast<std::int16_t>(impl.raw_word & UINT32_C(0xffff))))
        << 2U;
    const auto destination = impl.old_next_pc + displacement;
    const auto shape = taken ? RetirementShape::LikelyControlTaken
                             : RetirementShape::LikelyControlAnnulled;
    if (commit_instruction(impl, *output, shape, destination) == 0) {
      return 0;
    }
    *delay_executes = taken ? 1U : 0U;
    return 1;
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_execute_main_control(
    PspCompiledRuntime* runtime, const std::uint32_t pc,
    const std::uint32_t expected_word, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return begin_instruction_impl(impl, pc, expected_word,
                                    ExactLikelyControl::None, *output);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (impl.state.core != pcpu::CoreId::Main) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH);
    }
    if (begin_instruction_impl(impl, pc, expected_word,
                               ExactLikelyControl::None, *output) == 0) {
      return 0;
    }
    if (impl.instruction == nullptr) {
      return reject_exact_opcode(impl, *output, pc, expected_word);
    }

    const auto source_index =
        static_cast<std::uint8_t>((impl.raw_word >> 21U) & 31U);
    const auto target_index =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    std::uint32_t destination = 0U;
    switch (impl.instruction->id) {
      case pallegrex::InstructionId::kJ:
        destination =
            (impl.old_next_pc & UINT32_C(0xf0000000)) |
            ((impl.raw_word & UINT32_C(0x03ffffff)) << 2U);
        break;
      case pallegrex::InstructionId::kJal:
        destination =
            (impl.old_next_pc & UINT32_C(0xf0000000)) |
            ((impl.raw_word & UINT32_C(0x03ffffff)) << 2U);
        impl.pending_gpr[31U] = impl.old_next_pc + 4U;
        impl.pending_gpr_mask |= UINT32_C(1) << 31U;
        break;
      case pallegrex::InstructionId::kJr:
        destination = impl.state.read_gpr(source_index);
        break;
      case pallegrex::InstructionId::kJalr: {
        // Capture the target before staging the decoded link so rs==rd reads
        // the old architectural source.
        destination = impl.state.read_gpr(source_index);
        const auto link_index =
            static_cast<std::uint8_t>((impl.raw_word >> 11U) & 31U);
        if (link_index != 0U) {
          impl.pending_gpr[link_index] = impl.old_next_pc + 4U;
          impl.pending_gpr_mask |= UINT32_C(1) << link_index;
        }
        break;
      }
      case pallegrex::InstructionId::kBeq:
      case pallegrex::InstructionId::kBne: {
        const auto left = impl.state.read_gpr(source_index);
        const auto right = impl.state.read_gpr(target_index);
        const bool equal = left == right;
        const bool taken =
            impl.instruction->id == pallegrex::InstructionId::kBeq
                ? equal
                : !equal;
        const auto displacement =
            static_cast<std::uint32_t>(static_cast<std::int32_t>(
                static_cast<std::int16_t>(
                    impl.raw_word & UINT32_C(0xffff))))
            << 2U;
        destination = taken ? impl.old_next_pc + displacement
                            : impl.old_next_pc + 4U;
        break;
      }
      case pallegrex::InstructionId::kBltz:
      case pallegrex::InstructionId::kBltzal: {
        const auto source = impl.state.read_gpr(source_index);
        const bool taken =
            (source & UINT32_C(0x80000000)) != 0U;
        const auto displacement =
            static_cast<std::uint32_t>(static_cast<std::int32_t>(
                static_cast<std::int16_t>(
                    impl.raw_word & UINT32_C(0xffff))))
            << 2U;
        destination = taken ? impl.old_next_pc + displacement
                            : impl.old_next_pc + 4U;
        if (impl.instruction->id == pallegrex::InstructionId::kBltzal) {
          impl.pending_gpr[31U] = impl.old_next_pc + 4U;
          impl.pending_gpr_mask |= UINT32_C(1) << 31U;
        }
        break;
      }
      case pallegrex::InstructionId::kBgez:
      case pallegrex::InstructionId::kBgezal:
      case pallegrex::InstructionId::kBgtz:
      case pallegrex::InstructionId::kBlez: {
        const auto source = impl.state.read_gpr(source_index);
        const bool nonnegative =
            (source & UINT32_C(0x80000000)) == 0U;
        bool taken = false;
        if (impl.instruction->id == pallegrex::InstructionId::kBgez ||
            impl.instruction->id == pallegrex::InstructionId::kBgezal) {
          taken = nonnegative;
        } else if (impl.instruction->id ==
                   pallegrex::InstructionId::kBgtz) {
          taken = nonnegative && source != 0U;
        } else {
          taken = !nonnegative || source == 0U;
        }
        const auto displacement =
            static_cast<std::uint32_t>(static_cast<std::int32_t>(
                static_cast<std::int16_t>(
                    impl.raw_word & UINT32_C(0xffff))))
            << 2U;
        destination = taken ? impl.old_next_pc + displacement
                            : impl.old_next_pc + 4U;
        if (impl.instruction->id == pallegrex::InstructionId::kBgezal) {
          impl.pending_gpr[31U] = impl.old_next_pc + 4U;
          impl.pending_gpr_mask |= UINT32_C(1) << 31U;
        }
        break;
      }
      case pallegrex::InstructionId::kBc1f:
      case pallegrex::InstructionId::kBc1t: {
        // CU1 gates every COP1 instruction including its branches, before any
        // condition read or control effect; the compiled tier declines to a
        // terminal coprocessor-unusable exit and leaves the guest exception
        // entry to the interpreter, exactly like the transport rows.
        if (!cop1_usable(impl)) {
          return reject_coprocessor_unusable(impl, *output, pc, expected_word,
                                             1U);
        }
        // The four forms test FCC0 (fcr31 bit 23); tf selects whether FCC0
        // set or clear takes the branch.
        const bool condition =
            (impl.state.cop1.fcr31 & UINT32_C(0x00800000)) != 0U;
        const bool taken =
            impl.instruction->id == pallegrex::InstructionId::kBc1t
                ? condition
                : !condition;
        const auto displacement =
            static_cast<std::uint32_t>(static_cast<std::int32_t>(
                static_cast<std::int16_t>(
                    impl.raw_word & UINT32_C(0xffff))))
            << 2U;
        destination = taken ? impl.old_next_pc + displacement
                            : impl.old_next_pc + 4U;
        break;
      }
      default:
        return reject_exact_opcode(impl, *output, pc, expected_word);
    }
    return commit_instruction(impl, *output, RetirementShape::DelayedTransfer,
                              destination);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_read_gpr(PspCompiledRuntime* runtime,
                                           const std::uint32_t index,
                                           std::uint32_t* value,
                                           PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (value == nullptr) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    if (require_active(impl, *output) == 0) return 0;
    if (index >= 32U) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  index);
    }
    if (index != 0U && (impl.pending_gpr_mask & (UINT32_C(1) << index)) != 0U) {
      *value = impl.pending_gpr[index];
    } else {
      *value = impl.state.read_gpr(static_cast<std::uint8_t>(index));
    }
    initialize_exit(*output);
    return 1;
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_write_gpr(
    PspCompiledRuntime* runtime, const std::uint32_t index,
    const std::uint32_t value, PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (require_active(impl, *output) == 0) return 0;
    if (index >= 32U) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION, index);
    }
    if (index != 0U) {
      impl.pending_gpr[index] = value;
      impl.pending_gpr_mask |= UINT32_C(1) << index;
    }
    initialize_exit(*output);
    return 1;
  } catch (...) {
    return host_exception(runtime != nullptr && runtime->valid()
                              ? runtime->impl_.get()
                              : nullptr,
                          output);
  }
}

namespace {

int stage_exact_store(PspCompiledRuntime::Impl& impl,
                      const std::uint32_t address, const std::uint32_t value,
                      const std::uint32_t size,
                      const StoreWidthContract contract,
                      PspCompiledExitV1* const output) {
  if (require_active(impl, *output) == 0) return 0;
  // The scalar contract admits only the three architectural widths; the
  // exact-partial contract additionally admits the 3-byte width that SWL
  // and SWR derive, and imposes no natural alignment because a partial
  // unaligned transfer has none.
  const bool width_supported =
      contract == StoreWidthContract::AlignedScalar
          ? (size == 1U || size == 2U || size == 4U)
          : (size >= 1U && size <= 4U);
  if (impl.pending_store || !width_supported) {
    return fail(impl, *output,
                PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION, size, address);
  }
  if (contract == StoreWidthContract::AlignedScalar &&
      (address & (size - 1U)) != 0U) {
    if (captured_misaligned_sw_matches(impl, address, size)) {
      return captured_fetch_exit(
          impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
          static_cast<std::uint32_t>(
              pcpu::MemoryFaultKind::AddressError),
          address, impl.captured_expected_word);
    }
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                static_cast<std::uint32_t>(
                    pcpu::MemoryFaultKind::AddressError),
                address);
  }
  if (!abandon_captured_fetch(impl)) {
    return fail(impl, *output,
                PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
  }
  impl.pending_store = true;
  impl.store_address = address;
  impl.store_value = value;
  impl.store_size = size;
  if (impl.dispatch_claimed) {
    const auto lease_status = impl.memory.acquire_cached_store_lease(
        impl.dispatch_token, impl.state, address, size,
        impl.store_lease);
    switch (lease_status) {
      case pcpu::MemoryCapabilityStatus::Unsupported:
        impl.store_leased = false;
        break;
      case pcpu::MemoryCapabilityStatus::Rejected:
        return fail(
            impl, *output,
            PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH, 0U,
            address);
      case pcpu::MemoryCapabilityStatus::Success:
        impl.store_leased = true;
        break;
      default:
        return fail(
            impl, *output,
            PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH, 0U,
            address);
    }
  }
  if (!impl.store_leased) {
    const auto canonical = impl.memory.cached_main_ram_span_offset(
        impl.state, address, size);
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    if (canonical.has_value()) {
      impl.store_classified = true;
      impl.store_canonical_address = *canonical;
      impl.store_invocation_generation = impl.invocation_generation;
      impl.store_core = impl.state.core;
      impl.store_privilege = *current_dispatch_privilege(impl);
      impl.store_memory = &impl.memory;
    }
  }
  initialize_exit(*output);
  return 1;
}

}  // namespace

extern "C" int psprecomp_compiled_store(
    PspCompiledRuntime* runtime, const std::uint32_t address,
    const std::uint32_t value, const std::uint32_t size,
    PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    return stage_exact_store(*runtime->impl_, address, value, size,
                             StoreWidthContract::AlignedScalar, output);
  } catch (...) {
    return host_exception(runtime != nullptr && runtime->valid()
                              ? runtime->impl_.get()
                              : nullptr,
                          output);
  }
}

extern "C" int psprecomp_compiled_load_word_and_retire(
    PspCompiledRuntime* runtime, const std::uint32_t address,
    PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (require_active(impl, *output) == 0) return 0;
    if (impl.instruction == nullptr ||
        impl.instruction->id != pallegrex::InstructionId::kLw ||
        impl.pending_gpr_mask != 0U || impl.pending_store) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION, 0U, address);
    }
    const auto base_index =
        static_cast<std::uint8_t>((impl.raw_word >> 21U) & 31U);
    const auto destination =
        static_cast<std::uint8_t>((impl.raw_word >> 16U) & 31U);
    const auto displacement = static_cast<std::uint32_t>(
        static_cast<std::int32_t>(
            static_cast<std::int16_t>(impl.raw_word & UINT32_C(0xffff))));
    if (address != impl.state.read_gpr(base_index) + displacement) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION, 0U, address);
    }
    if ((address & 3U) != 0U) {
      if (impl.captured_fetch_pending) {
        return captured_fetch_exit(
            impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
            static_cast<std::uint32_t>(
                pcpu::MemoryFaultKind::AddressError),
            address, impl.captured_expected_word);
      }
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  static_cast<std::uint32_t>(
                      pcpu::MemoryFaultKind::AddressError),
                  address);
    }
    if (!abandon_captured_fetch(impl)) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    std::uint32_t value = 0U;
    bool leased = false;
    if (impl.dispatch_claimed) {
      const auto lease_status = impl.memory.acquire_cached_load_lease(
          impl.dispatch_token, impl.state, address, 4U, impl.load_lease);
      switch (lease_status) {
        case pcpu::MemoryCapabilityStatus::Unsupported:
          break;
        case pcpu::MemoryCapabilityStatus::Rejected:
          return fail(impl, *output,
                      PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                      0U, address);
        case pcpu::MemoryCapabilityStatus::Success:
          leased = true;
          break;
        default:
          return fail(impl, *output,
                      PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                      0U, address);
      }
    }
    if (leased) {
      if (impl.memory.read_cached_load_lease(impl.dispatch_token,
                                              impl.load_lease, value) !=
          pcpu::MemoryCapabilityStatus::Success) {
        return fail(impl, *output,
                    PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                    0U, address);
      }
    } else {
      pcpu::MemoryFault memory_fault;
      if (!impl.memory.load(impl.state, address, 4U, value, memory_fault)) {
        return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                    static_cast<std::uint32_t>(memory_fault.kind),
                    memory_fault.address);
      }
    }
    if (require_active(impl, *output) == 0)
      return 0;
    if (destination != 0U) {
      impl.pending_gpr[destination] = value;
      impl.pending_gpr_mask |= UINT32_C(1) << destination;
    }
    return commit_instruction(impl, *output, RetirementShape::Linear, 0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int
psprecomp_compiled_retire_linear(PspCompiledRuntime *runtime,
                                 PspCompiledExitV1 *output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    return commit_instruction(*runtime->impl_, *output, RetirementShape::Linear,
                              0U);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_retire_delayed_transfer(
    PspCompiledRuntime* runtime, const std::uint32_t destination,
    PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    return commit_instruction(*runtime->impl_, *output,
                              RetirementShape::DelayedTransfer, destination);
  } catch (...) {
    return host_exception(
        runtime != nullptr && runtime->valid() ? runtime->impl_.get() : nullptr,
        output);
  }
}

extern "C" int psprecomp_compiled_leave(PspCompiledRuntime* runtime,
                                        PspCompiledExitV1* output) noexcept {
  try {
    if (!ready(runtime, output)) {
      return bare_failure(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    auto& impl = *runtime->impl_;
    if (!impl.entered || impl.instruction_active) {
      return fail(impl, *output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION);
    }
    if (require_dispatch_identity(impl, *output) == 0) return 0;
    initialize_exit(*output);
    output->reason = PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE;
    output->pc = impl.state.pc;
    output->next_pc = impl.state.next_pc;
    output->retired_instructions = impl.invocation_retired;
    output->retired_cycles = impl.state.retired_cycles;
    if (impl.dispatch_claimed &&
        release_dispatch(impl) != pcpu::MemoryCapabilityStatus::Success) {
      return fail(impl, *output,
                  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED);
    }
    impl.entered = false;
    impl.invocation_generation = 0U;
    return 1;
  } catch (...) {
    return host_exception(runtime != nullptr && runtime->valid()
                              ? runtime->impl_.get()
                              : nullptr,
                          output);
  }
}
