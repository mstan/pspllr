#include "compiled_runtime.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>

namespace pcpu = psprecomp::cpu;
namespace pallegrex = psprecomp::allegrex;

static_assert(noexcept(psprecomp_compiled_enter(nullptr, nullptr, nullptr)));
static_assert(
    noexcept(psprecomp_compiled_begin_instruction(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_read_gpr(nullptr, 0U, nullptr, nullptr)));
static_assert(
    noexcept(psprecomp_compiled_write_gpr(nullptr, 0U, 0U, nullptr)));
static_assert(
    noexcept(psprecomp_compiled_store(nullptr, 0U, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_load_word_and_retire(nullptr, 0U, nullptr)));
static_assert(noexcept(psprecomp_compiled_retire_linear(nullptr, nullptr)));
static_assert(noexcept(psprecomp_compiled_retire_delayed_transfer(
    nullptr, 0U, nullptr)));
static_assert(noexcept(psprecomp_compiled_leave(nullptr, nullptr)));

extern "C" std::uint32_t psprecomp_compiled_runtime_c_header_version(void);

namespace {

class TestMemory final : public pcpu::Memory {
 public:
  pcpu::MemoryCapabilityStatus begin_dispatch(
      const void* owner, const std::uint64_t invocation_generation,
      const pcpu::CpuState& state,
      pcpu::MemoryDispatchToken& token) noexcept override {
    ++dispatch_begin_count;
    if (!dispatch_enabled) return pcpu::MemoryCapabilityStatus::Unsupported;
    if (malformed_dispatch_begin) {
      return static_cast<pcpu::MemoryCapabilityStatus>(255U);
    }
    if (reject_dispatch_begin || owner == nullptr || capability_owner != nullptr ||
        invocation_generation == 0U) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    capability_owner = owner;
    capability_generation = invocation_generation;
    capability_core = state.core;
    capability_privilege = state.effective_privilege();
    if (!capability_privilege.has_value()) {
      capability_owner = nullptr;
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    token_words(token) = {kDispatchMagic,
                          reinterpret_cast<std::uintptr_t>(owner),
                          invocation_generation,
                          static_cast<std::uint64_t>(state.core),
                          static_cast<std::uint64_t>(*capability_privilege),
                          0U,
                          0U,
                          0U};
    return pcpu::MemoryCapabilityStatus::Success;
  }

  bool dispatch_active(const void* owner,
                       const pcpu::MemoryDispatchToken& token,
                       const pcpu::CpuState& state) const noexcept override {
    const auto privilege = state.effective_privilege();
    const auto& encoded = token_words(token);
    return dispatch_enabled && capability_owner == owner &&
           privilege.has_value() && state.core == capability_core &&
           *privilege == *capability_privilege &&
           encoded[0] == kDispatchMagic &&
           encoded[1] == reinterpret_cast<std::uintptr_t>(owner) &&
           encoded[2] == capability_generation;
  }

  pcpu::MemoryCapabilityStatus release_dispatch(
      const void* owner,
      const pcpu::MemoryDispatchToken& token) noexcept override {
    ++dispatch_release_count;
    if (reject_dispatch_release) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    pcpu::CpuState identity(capability_core);
    if (capability_privilege.has_value()) {
      identity.set_base_privilege(*capability_privilege);
    }
    if (!dispatch_active(owner, token, identity)) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    capability_owner = nullptr;
    capability_generation = 0U;
    capability_privilege.reset();
    lease_outstanding = false;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus acquire_cached_store_lease(
      const pcpu::MemoryDispatchToken& token, const pcpu::CpuState& state,
      const std::uint32_t address, const std::uint32_t size,
      pcpu::CachedStoreLease& lease) noexcept override {
    ++lease_acquire_count;
    if (!dispatch_enabled) return pcpu::MemoryCapabilityStatus::Unsupported;
    if (malformed_lease_acquire) {
      return static_cast<pcpu::MemoryCapabilityStatus>(255U);
    }
    if (!dispatch_active(capability_owner, token, state) ||
        reject_lease_acquire || lease_outstanding) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    if (!lease_hit) return pcpu::MemoryCapabilityStatus::Unsupported;
    lease_words(lease) = {kLeaseMagic, address, size, capability_generation,
                          0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    lease_address = address;
    lease_size = size;
    lease_outstanding = true;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus commit_cached_store_lease(
      const pcpu::MemoryDispatchToken& token,
      const pcpu::CachedStoreLease& lease,
      const std::uint32_t value) noexcept override {
    ++lease_commit_count;
    const auto& dispatch = token_words(token);
    const auto& encoded = lease_words(lease);
    if (!dispatch_enabled || capability_owner == nullptr ||
        reject_lease_commit || !lease_outstanding ||
        dispatch[0] != kDispatchMagic || encoded[0] != kLeaseMagic ||
        encoded[1] != lease_address || encoded[2] != lease_size ||
        encoded[3] != capability_generation) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    words[lease_address] = value;
    last_store_size = lease_size;
    lease_outstanding = false;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus dispatch_barrier(
      pcpu::MemoryBarrierReason) noexcept override {
    ++dispatch_barrier_count;
    if (!dispatch_enabled) return pcpu::MemoryCapabilityStatus::Success;
    capability_owner = nullptr;
    capability_generation = 0U;
    capability_privilege.reset();
    lease_outstanding = false;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  std::optional<std::uint32_t> cached_main_ram_span_offset(
      const pcpu::CpuState&, const std::uint32_t address,
      const std::uint32_t size) const override {
    ++classification_count;
    if (throw_on_classification ||
        (throw_on_classification_call != 0U &&
         classification_count == throw_on_classification_call)) {
      throw std::runtime_error("throwing classification fixture");
    }
    if (state_to_mutate != nullptr && mutate_privilege_on_classification) {
      state_to_mutate->cop0.status |= 1U << 1U;
    }
    if (!classification_enabled) return std::nullopt;
    const auto offset = address - classification_guest_base;
    if (classification_change_after_first && classification_count > 1U) {
      return offset + size;
    }
    return offset;
  }

  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    ++fetch_count;
    if (throw_on_fetch) throw std::runtime_error("throwing fetch fixture");
    const auto found = words.find(address);
    if (found == words.end()) {
      fault = {pcpu::MemoryFaultKind::BusError, address, "missing word"};
      return false;
    }
    value = found->second;
    return true;
  }

  bool load(const pcpu::CpuState&, const std::uint32_t address,
            const std::uint32_t size, std::uint32_t& value,
            pcpu::MemoryFault& fault) override {
    ++load_count;
    if (size != 4U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address, "bad size"};
      return false;
    }
    const auto found = words.find(address);
    if (found == words.end()) {
      fault = {pcpu::MemoryFaultKind::BusError, address, "missing word"};
      return false;
    }
    value = found->second;
    return true;
  }

  bool store(const pcpu::CpuState&, const std::uint32_t address,
             const std::uint32_t value, const std::uint32_t size,
             pcpu::MemoryFault& fault) override {
    ++store_count;
    if (throw_on_store) throw std::runtime_error("throwing store fixture");
    if (reject_stores || (address & (size - 1U)) != 0U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "rejected store"};
      return false;
    }
    words[address] = value;
    last_store_size = size;
    return true;
  }

  bool load_u32x4(const pcpu::CpuState&, std::uint32_t,
                  std::array<std::uint32_t, 4>&,
                  pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, 0U, "unused quad load"};
    return false;
  }

  bool store_u32x4(const pcpu::CpuState&, std::uint32_t,
                   const std::array<std::uint32_t, 4>&,
                   pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, 0U, "unused quad store"};
    return false;
  }

  std::unordered_map<std::uint32_t, std::uint32_t> words;
  bool reject_stores{};
  bool throw_on_fetch{};
  bool throw_on_store{};
  bool throw_on_classification{};
  bool classification_enabled{};
  bool classification_change_after_first{};
  std::uint32_t throw_on_classification_call{};
  bool mutate_privilege_on_classification{};
  pcpu::CpuState* state_to_mutate{};
  std::uint32_t classification_guest_base{};
  mutable std::uint32_t classification_count{};
  std::uint32_t fetch_count{};
  std::uint32_t load_count{};
  std::uint32_t store_count{};
  std::uint32_t last_store_size{};
  static constexpr std::uint64_t kDispatchMagic = UINT64_C(0x4453505445535431);
  static constexpr std::uint64_t kLeaseMagic = UINT64_C(0x4c53455445535431);
  bool dispatch_enabled{};
  bool reject_dispatch_begin{};
  bool reject_dispatch_release{};
  bool reject_lease_acquire{};
  bool reject_lease_commit{};
  bool malformed_dispatch_begin{};
  bool malformed_lease_acquire{};
  bool lease_hit{};
  bool lease_outstanding{};
  const void* capability_owner{};
  std::uint64_t capability_generation{};
  pcpu::CoreId capability_core{pcpu::CoreId::Main};
  std::optional<pcpu::PrivilegeMode> capability_privilege;
  std::uint32_t lease_address{};
  std::uint32_t lease_size{};
  std::uint32_t dispatch_begin_count{};
  std::uint32_t dispatch_release_count{};
  std::uint32_t dispatch_barrier_count{};
  std::uint32_t lease_acquire_count{};
  std::uint32_t lease_commit_count{};
};

[[noreturn]] void fail(const std::string& message) {
  std::cerr << "compiled runtime test failure: " << message << '\n';
  std::exit(1);
}

void check(const bool condition, const std::string& message) {
  if (!condition) fail(message);
}

pcpu::CpuState state_at(const std::uint32_t pc) {
  pcpu::CpuState state(pcpu::CoreId::Main, pc);
  state.provenance.module = "fixture.prx";
  state.provenance.segment = "text";
  state.provenance.edge = "entry";
  state.provenance.post_relocation_digest = "sha256:fixture";
  state.provenance.last_executable_writer = "loadcore";
  state.provenance.instruction_visibility_epoch = 17U;
  return state;
}

PspCompiledBlockV1 block_for(const pcpu::CpuState& state) {
  return {PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,
          static_cast<std::uint32_t>(sizeof(PspCompiledBlockV1)),
          state.pc,
          state.next_pc,
          state.delay_slot_owner_pc,
          static_cast<std::uint32_t>(
              state.core == pcpu::CoreId::Main
                  ? PSPRECOMP_COMPILED_PROFILE_MAIN
                  : PSPRECOMP_COMPILED_PROFILE_MEDIA_ENGINE),
          state.in_delay_slot ? 1U : 0U,
          0U,
          state.provenance.instruction_visibility_epoch,
          state.provenance.module.c_str(),
          state.provenance.segment.c_str(),
          state.provenance.edge.c_str(),
          state.provenance.post_relocation_digest.c_str(),
          state.provenance.last_executable_writer.c_str()};
}

void expect_reason(const PspCompiledExitV1& output,
                   const PspCompiledExitReason reason,
                   const std::string& label) {
  check(output.abi_version == PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION &&
            output.struct_size == sizeof(PspCompiledExitV1) &&
            output.reason == static_cast<std::uint32_t>(reason),
        label);
}

bool same_architectural_state(const pcpu::CpuState& left,
                              const pcpu::CpuState& right) {
  const auto same_prefix = [](const pcpu::VfpuState::Prefix& first,
                              const pcpu::VfpuState::Prefix& second) {
    return first.raw == second.raw && first.valid == second.valid &&
           first.pending == second.pending;
  };
  return left.core == right.core && left.gpr == right.gpr &&
         left.hi == right.hi && left.lo == right.lo &&
         left.pc == right.pc && left.next_pc == right.next_pc &&
         left.in_delay_slot == right.in_delay_slot &&
         left.delay_slot_owner_pc == right.delay_slot_owner_pc &&
         left.ll_valid == right.ll_valid &&
         left.ll_address == right.ll_address &&
         left.cop0.status == right.cop0.status &&
         left.cop0.cause == right.cop0.cause &&
         left.cop0.epc == right.cop0.epc &&
         left.cop0.error_epc == right.cop0.error_epc &&
         left.cop0.bad_virtual_address == right.cop0.bad_virtual_address &&
         left.cop0.exception_base == right.cop0.exception_base &&
         left.cop0.sccode == right.cop0.sccode &&
         left.cop1.fpr == right.cop1.fpr &&
         left.cop1.fcr31 == right.cop1.fcr31 &&
         left.vfpu.vpr == right.vfpu.vpr &&
         left.vfpu.valid == right.vfpu.valid &&
         same_prefix(left.vfpu.source_prefix, right.vfpu.source_prefix) &&
         same_prefix(left.vfpu.target_prefix, right.vfpu.target_prefix) &&
         same_prefix(left.vfpu.destination_prefix,
                     right.vfpu.destination_prefix) &&
         left.pending_exception == right.pending_exception &&
         left.retired_cycles == right.retired_cycles &&
         left.next_event_deadline == right.next_event_deadline &&
         left.runnable == right.runnable &&
         left.fault.kind == right.fault.kind &&
         left.fault.pc == right.fault.pc &&
         left.fault.address == right.fault.address &&
         left.fault.raw_word == right.fault.raw_word &&
         left.fault.message == right.fault.message &&
         left.provenance.module == right.provenance.module &&
         left.provenance.segment == right.provenance.segment &&
         left.provenance.edge == right.provenance.edge &&
         left.provenance.post_relocation_digest ==
             right.provenance.post_relocation_digest &&
         left.provenance.last_executable_writer ==
             right.provenance.last_executable_writer &&
         left.provenance.instruction_visibility_epoch ==
             right.provenance.instruction_visibility_epoch;
}

void rejection_tests() {
  pcpu::InstructionTiming timing;
  TestMemory memory;
  memory.words[0x1000U] = 0x24020007U;  // addiu v0, zero, 7
  auto state = state_at(0x1000U);
  PspCompiledRuntime runtime(state, memory, timing, 1U);
  PspCompiledExitV1 output{};

  auto block = block_for(state);
  block.abi_version = 2U;
  check(psprecomp_compiled_enter(&runtime, &block, &output) == 0,
        "wrong ABI accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_ABI_MISMATCH,
                "wrong ABI exit");

  block = block_for(state);
  ++block.entry_pc;
  check(psprecomp_compiled_enter(&runtime, &block, &output) == 0,
        "wrong entry accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_ENTRY_MISMATCH,
                "wrong entry exit");

  auto unaligned_state = state_at(0x1001U);
  TestMemory unaligned_memory;
  PspCompiledRuntime unaligned_runtime(unaligned_state, unaligned_memory,
                                       timing, 1U);
  block = block_for(unaligned_state);
  check(psprecomp_compiled_enter(&unaligned_runtime, &block, &output) == 0,
        "unaligned architectural PC accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "unaligned PC exit");

  auto incoherent_state = state_at(0x1004U);
  incoherent_state.next_pc = 0x1100U;
  incoherent_state.in_delay_slot = true;
  incoherent_state.delay_slot_owner_pc = 0x0ff0U;
  TestMemory incoherent_memory;
  PspCompiledRuntime incoherent_runtime(incoherent_state, incoherent_memory,
                                        timing, 1U);
  block = block_for(incoherent_state);
  check(psprecomp_compiled_enter(&incoherent_runtime, &block, &output) == 0,
        "incoherent delay owner accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "incoherent delay owner exit");

  block = block_for(state);
  block.entry_in_delay_slot = 1U;
  check(psprecomp_compiled_enter(&runtime, &block, &output) == 0,
        "wrong delay state accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH,
                "wrong delay exit");

  block = block_for(state);
  block.profile = PSPRECOMP_COMPILED_PROFILE_MEDIA_ENGINE;
  check(psprecomp_compiled_enter(&runtime, &block, &output) == 0,
        "wrong profile accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                "wrong profile exit");

  block = block_for(state);
  block.instruction_visibility_epoch = 18U;
  check(psprecomp_compiled_enter(&runtime, &block, &output) == 0,
        "wrong provenance accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH,
                "wrong provenance exit");

  block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
        "valid entry rejected");
  check(psprecomp_compiled_begin_instruction(&runtime, state.pc,
                                             0x24020008U, &output) == 0,
        "wrong content accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                "wrong content exit");
  check(output.raw_word == 0x24020007U &&
            output.expected_word == 0x24020008U && state.pc == 0x1000U &&
            state.retired_cycles == 0U && state.read_gpr(2U) == 0U,
        "content guard changed architectural state");

  auto zero_state = state_at(0x1000U);
  TestMemory zero_memory;
  zero_memory.words = memory.words;
  PspCompiledRuntime zero_runtime(zero_state, zero_memory, timing, 0U);
  block = block_for(zero_state);
  check(psprecomp_compiled_enter(&zero_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &zero_runtime, zero_state.pc, 0x24020007U, &output) == 0,
        "zero budget accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET,
                "zero budget exit");
  check(zero_memory.fetch_count == 0U,
        "zero budget fetched instruction content");

  auto cycle_state = state_at(0x1000U);
  cycle_state.retired_cycles = std::numeric_limits<std::uint64_t>::max();
  TestMemory cycle_memory;
  cycle_memory.words = memory.words;
  PspCompiledRuntime cycle_runtime(cycle_state, cycle_memory, timing, 1U);
  block = block_for(cycle_state);
  check(psprecomp_compiled_enter(&cycle_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &cycle_runtime, cycle_state.pc, 0x24020007U, &output) == 0,
        "exhausted cycle counter accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_CYCLE_EXHAUSTED,
                "cycle exhaustion exit");
  check(cycle_memory.fetch_count == 0U,
        "cycle exhaustion fetched instruction content");

  auto event_state = state_at(0x1000U);
  event_state.retired_cycles = 9U;
  event_state.next_event_deadline = 9U;
  TestMemory event_memory;
  event_memory.words = memory.words;
  PspCompiledRuntime event_runtime(event_state, event_memory, timing, 1U);
  block = block_for(event_state);
  check(psprecomp_compiled_enter(&event_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &event_runtime, event_state.pc, 0x24020007U, &output) == 0,
        "due event boundary accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY,
                "event boundary exit");
  check(event_memory.fetch_count == 0U,
        "due event fetched instruction content");

  auto nested_state = state_at(0x1004U);
  nested_state.next_pc = 0x1100U;
  nested_state.in_delay_slot = true;
  nested_state.delay_slot_owner_pc = 0x1000U;
  TestMemory nested_memory;
  nested_memory.words[0x1004U] = 0x1021003fU;
  PspCompiledRuntime nested_runtime(nested_state, nested_memory, timing, 1U);
  block = block_for(nested_state);
  check(psprecomp_compiled_enter(&nested_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &nested_runtime, nested_state.pc, 0x1021003fU, &output) == 0,
        "control transfer in delay slot accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT,
                "control-in-delay exit");
  check(nested_state.pc == 0x1004U && nested_state.next_pc == 0x1100U &&
            nested_state.in_delay_slot &&
            nested_state.delay_slot_owner_pc == 0x1000U &&
            nested_state.retired_cycles == 0U,
        "control-in-delay rejection changed state");

  auto eret_state = state_at(0x1004U);
  eret_state.next_pc = 0x1101U;
  eret_state.in_delay_slot = true;
  eret_state.delay_slot_owner_pc = 0x1000U;
  TestMemory eret_memory;
  eret_memory.words[0x1004U] = 0x42000018U;
  PspCompiledRuntime eret_runtime(eret_state, eret_memory, timing, 1U);
  block = block_for(eret_state);
  check(psprecomp_compiled_enter(&eret_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &eret_runtime, eret_state.pc, 0x42000018U, &output) == 0,
        "exception return was treated as a delayed branch");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                "exception-return classification exit");

  auto shape_state = state_at(0x1000U);
  TestMemory shape_memory;
  shape_memory.words = memory.words;
  PspCompiledRuntime shape_runtime(shape_state, shape_memory, timing, 1U);
  block = block_for(shape_state);
  check(psprecomp_compiled_enter(&shape_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &shape_runtime, shape_state.pc, 0x24020007U, &output) != 0 &&
            psprecomp_compiled_retire_delayed_transfer(
                &shape_runtime, 0x1100U, &output) == 0,
        "linear instruction retired as delayed transfer");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                "retirement-shape exit");
  check(shape_state.pc == 0x1000U && shape_state.retired_cycles == 0U,
        "retirement-shape rejection changed state");
}

void likely_controls_fail_closed() {
  constexpr std::uint32_t kBranchLikely =
      0x50220001U;  // beql at, v0, +1
  constexpr std::uint32_t kCallLikely =
      0x04130001U;  // bgezall zero, +1
  constexpr std::uint32_t kBranch = 0x10210001U;  // beq at, at, +1
  constexpr std::uint32_t kCall = 0x04110001U;    // bgezal zero, +1
  pcpu::InstructionTiming timing;

  const auto reject_likely = [&](const std::uint32_t word,
                                 const pallegrex::ControlFlow control,
                                 const std::string& label) {
    const auto decoded = pallegrex::decode_main(word);
    check(decoded.status == pallegrex::DecodeStatus::kDecoded &&
              decoded.instruction != nullptr &&
              decoded.instruction->control == control,
          label + " fixture does not decode as the intended likely control");
    TestMemory memory;
    memory.words[0x6000U] = word;
    auto state = state_at(0x6000U);
    state.write_gpr(1U, 0x11111111U);
    state.write_gpr(2U, 0x22222222U);
    state.hi = 0x33333333U;
    state.lo = 0x44444444U;
    state.ll_valid = true;
    state.ll_address = 0x55555554U;
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    PspCompiledExitV1 output{};
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, state.pc, word, &output) == 0,
          label + " was admitted without an annul-delay ABI");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  label + " rejection reason");
    check(output.expected_word == word && output.pc == before.pc &&
              output.next_pc == before.next_pc && memory.fetch_count == 1U &&
              same_architectural_state(state, before),
          label + " rejection did not fetch exactly once before decode");
  };

  reject_likely(kBranchLikely, pallegrex::ControlFlow::kBranchLikely,
                "branch-likely");
  reject_likely(kCallLikely, pallegrex::ControlFlow::kCallLikely,
                "call-likely");

  TestMemory branch_memory;
  branch_memory.words[0x6000U] = kBranch;
  auto branch_state = state_at(0x6000U);
  branch_state.write_gpr(1U, 1U);
  PspCompiledRuntime branch_runtime(branch_state, branch_memory, timing, 1U);
  PspCompiledExitV1 output{};
  auto block = block_for(branch_state);
  check(psprecomp_compiled_enter(&branch_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &branch_runtime, branch_state.pc, kBranch, &output) != 0 &&
            psprecomp_compiled_retire_delayed_transfer(
                &branch_runtime, 0x6008U, &output) != 0 &&
            psprecomp_compiled_leave(&branch_runtime, &output) != 0,
        "ordinary branch stopped working while likely controls were gated");
  check(branch_state.pc == 0x6004U &&
            branch_state.next_pc == 0x6008U &&
            branch_state.in_delay_slot &&
            branch_state.delay_slot_owner_pc == 0x6000U &&
            branch_state.retired_cycles == 1U &&
            branch_memory.fetch_count == 1U,
        "ordinary branch did not preserve delayed-control semantics");

  TestMemory call_memory;
  call_memory.words[0x7000U] = kCall;
  auto call_state = state_at(0x7000U);
  PspCompiledRuntime call_runtime(call_state, call_memory, timing, 1U);
  block = block_for(call_state);
  check(psprecomp_compiled_enter(&call_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &call_runtime, call_state.pc, kCall, &output) != 0 &&
            psprecomp_compiled_write_gpr(&call_runtime, 31U, 0x7008U,
                                         &output) != 0 &&
            psprecomp_compiled_retire_delayed_transfer(
                &call_runtime, 0x7008U, &output) != 0 &&
            psprecomp_compiled_leave(&call_runtime, &output) != 0,
        "ordinary call stopped working while likely controls were gated");
  check(call_state.pc == 0x7004U && call_state.next_pc == 0x7008U &&
            call_state.in_delay_slot &&
            call_state.delay_slot_owner_pc == 0x7000U &&
            call_state.read_gpr(31U) == 0x7008U &&
            call_state.retired_cycles == 1U && call_memory.fetch_count == 1U,
        "ordinary call did not preserve delayed-control semantics");
}

void fetch_precedes_decode_and_gate() {
  constexpr std::uint32_t kAddiu = 0x24020007U;
  constexpr std::uint32_t kUnknown = 0xffffffffU;
  constexpr std::uint32_t kMetadataOnly = 0x01095020U;
  pcpu::InstructionTiming timing;

  const auto reject_equal_after_fetch = [&](const std::uint32_t word,
                                            const std::string& label) {
    auto state = state_at(0x6400U);
    const auto before = state;
    TestMemory memory;
    memory.words[state.pc] = word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    PspCompiledExitV1 output{};
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, state.pc, word, &output) == 0,
          label + " was admitted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  label + " exit");
    check(memory.fetch_count == 1U && output.raw_word == word &&
              output.expected_word == word &&
              same_architectural_state(state, before),
          label + " did not reject after one authoritative fetch");
  };

  reject_equal_after_fetch(kUnknown, "unknown instruction");
  reject_equal_after_fetch(kMetadataOnly, "metadata-only instruction");

  auto mismatch_state = state_at(0x6500U);
  const auto mismatch_before = mismatch_state;
  TestMemory mismatch_memory;
  mismatch_memory.words[mismatch_state.pc] = kAddiu;
  PspCompiledRuntime mismatch_runtime(mismatch_state, mismatch_memory, timing,
                                      1U);
  PspCompiledExitV1 output{};
  auto block = block_for(mismatch_state);
  check(psprecomp_compiled_enter(&mismatch_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &mismatch_runtime, mismatch_state.pc, kUnknown, &output) == 0,
        "unknown expected word outranked live content mismatch");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                "decode-after-mismatch exit");
  check(mismatch_memory.fetch_count == 1U && output.raw_word == kAddiu &&
            output.expected_word == kUnknown &&
            same_architectural_state(mismatch_state, mismatch_before),
        "content mismatch did not precede expected-word decode");

  auto fault_state = state_at(0x6600U);
  const auto fault_before = fault_state;
  TestMemory fault_memory;
  PspCompiledRuntime fault_runtime(fault_state, fault_memory, timing, 1U);
  block = block_for(fault_state);
  check(psprecomp_compiled_enter(&fault_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &fault_runtime, fault_state.pc, kUnknown, &output) == 0,
        "unknown expected word outranked instruction fetch fault");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT,
                "fetch-before-decode fault exit");
  check(fault_memory.fetch_count == 1U && output.raw_word == 0U &&
            output.address == fault_state.pc &&
            output.expected_word == kUnknown &&
            same_architectural_state(fault_state, fault_before),
        "fetch fault did not precede expected-word decode");

  auto throwing_state = state_at(0x6700U);
  const auto throwing_before = throwing_state;
  TestMemory throwing_memory;
  throwing_memory.throw_on_fetch = true;
  PspCompiledRuntime throwing_runtime(throwing_state, throwing_memory, timing,
                                      1U);
  block = block_for(throwing_state);
  check(psprecomp_compiled_enter(&throwing_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &throwing_runtime, throwing_state.pc, kUnknown, &output) == 0,
        "unknown expected word outranked throwing instruction fetch");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
                "throwing fetch-before-decode exit");
  check(throwing_memory.fetch_count == 1U &&
            same_architectural_state(throwing_state, throwing_before),
        "throwing fetch-before-decode changed architectural state");
}

void load_word_and_retire_tests() {
  constexpr std::uint32_t kLw = UINT32_C(0x8c220004);  // lw v0,4(at)
  constexpr std::uint32_t kData = UINT32_C(0x12345678);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  auto expected = state_at(0x6a00U);
  expected.write_gpr(1U, UINT32_C(0x2000));
  TestMemory expected_memory;
  expected_memory.words[expected.pc] = kLw;
  expected_memory.words[UINT32_C(0x2004)] = kData;
  const auto expected_step = interpreter.step(expected, expected_memory);
  check(expected_step.status == pcpu::StepStatus::Retired,
        "LW interpreter reference did not retire");
  expected.retired_cycles += timing.cost(expected_step.instruction);

  auto compiled = state_at(0x6a00U);
  compiled.write_gpr(1U, UINT32_C(0x2000));
  TestMemory compiled_memory;
  compiled_memory.words[compiled.pc] = kLw;
  compiled_memory.words[UINT32_C(0x2004)] = kData;
  PspCompiledRuntime runtime(compiled, compiled_memory, timing, 1U);
  PspCompiledExitV1 output{};
  auto block = block_for(compiled);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &runtime, compiled.pc, kLw, &output) != 0 &&
            psprecomp_compiled_load_word_and_retire(
                &runtime, UINT32_C(0x2004), &output) != 0 &&
            psprecomp_compiled_leave(&runtime, &output) != 0,
        "compiled LW did not load and retire");
  check(same_architectural_state(compiled, expected) &&
            compiled_memory.fetch_count == 1U &&
            compiled_memory.load_count == 1U &&
            compiled.read_gpr(2U) == kData,
        "compiled LW diverged from interpreter state or access count");

  auto wrong = state_at(0x6b00U);
  wrong.write_gpr(1U, UINT32_C(0x2000));
  const auto wrong_before = wrong;
  TestMemory wrong_memory;
  wrong_memory.words[wrong.pc] = kLw;
  wrong_memory.words[UINT32_C(0x2004)] = kData;
  PspCompiledRuntime wrong_runtime(wrong, wrong_memory, timing, 1U);
  block = block_for(wrong);
  check(psprecomp_compiled_enter(&wrong_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &wrong_runtime, wrong.pc, kLw, &output) != 0 &&
            psprecomp_compiled_load_word_and_retire(
                &wrong_runtime, UINT32_C(0x2008), &output) == 0,
        "wrong generated LW address was accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                "wrong generated LW address exit");
  check(same_architectural_state(wrong, wrong_before) &&
            wrong_memory.load_count == 0U,
        "wrong generated LW address reached data memory");

  auto faulted = state_at(0x6c00U);
  faulted.write_gpr(1U, UINT32_C(0x2000));
  const auto faulted_before = faulted;
  TestMemory faulted_memory;
  faulted_memory.words[faulted.pc] = kLw;
  PspCompiledRuntime faulted_runtime(faulted, faulted_memory, timing, 1U);
  block = block_for(faulted);
  check(psprecomp_compiled_enter(&faulted_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &faulted_runtime, faulted.pc, kLw, &output) != 0 &&
            psprecomp_compiled_load_word_and_retire(
                &faulted_runtime, UINT32_C(0x2004), &output) == 0,
        "missing compiled LW data did not fault");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                "compiled LW data fault exit");
  check(same_architectural_state(faulted, faulted_before) &&
            faulted_memory.load_count == 1U &&
            output.detail == static_cast<std::uint32_t>(
                                 pcpu::MemoryFaultKind::BusError) &&
            output.address == UINT32_C(0x2004),
        "compiled LW data fault changed architecture or lost detail");
}

void malformed_read_is_terminal() {
  constexpr std::uint32_t kAddiu = 0x24020007U;
  TestMemory memory;
  memory.words[0x6800U] = kAddiu;
  auto state = state_at(0x6800U);
  state.write_gpr(2U, 0x11111111U);
  const auto before = state;
  PspCompiledRuntime runtime(state, memory, pcpu::InstructionTiming{}, 1U);
  PspCompiledExitV1 output{};
  const auto block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &runtime, state.pc, kAddiu, &output) != 0 &&
            psprecomp_compiled_write_gpr(
                &runtime, 2U, 0x22222222U, &output) != 0 &&
            psprecomp_compiled_read_gpr(
                &runtime, 2U, nullptr, &output) == 0,
        "null read destination did not terminate the active invocation");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                "null read destination exit");
  check(memory.fetch_count == 1U && same_architectural_state(state, before) &&
            state.read_gpr(2U) == 0x11111111U,
        "null read destination exposed staged architectural effects");
}

void nested_enter_preserves_active_invocation() {
  constexpr std::uint32_t kAddiu = 0x24020007U;
  pcpu::InstructionTiming timing;
  TestMemory memory;
  memory.words[0x1800U] = kAddiu;
  memory.words[0x1804U] = kAddiu;
  auto state = state_at(0x1800U);
  PspCompiledRuntime runtime(state, memory, timing, 2U);
  PspCompiledExitV1 output{};
  auto block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, 0x1800U, kAddiu,
                                                 &output) != 0 &&
            psprecomp_compiled_write_gpr(&runtime, 2U, 7U, &output) != 0 &&
            psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, 0x1804U, kAddiu,
                                                 &output) != 0 &&
            psprecomp_compiled_write_gpr(&runtime, 3U, 9U, &output) != 0,
        "nested-enter preservation setup");

  const auto nested_block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &nested_block, &output) == 0,
        "nested enter accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                "nested enter exit");
  check(output.retired_instructions == 1U && state.read_gpr(2U) == 7U &&
            state.read_gpr(3U) == 0U,
        "nested enter discarded invocation accounting or exposed staging");

  std::uint32_t staged = 0U;
  check(psprecomp_compiled_read_gpr(&runtime, 3U, &staged, &output) != 0 &&
            staged == 9U &&
            psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
            psprecomp_compiled_leave(&runtime, &output) != 0,
        "nested enter destroyed the active staged instruction");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE,
                "nested enter eventual completion");
  check(output.retired_instructions == 2U && state.pc == 0x1808U &&
            state.read_gpr(3U) == 9U,
        "nested enter reset invocation count or staged state");
}

void exact_linear_and_store_tests() {
  constexpr std::uint32_t kAddiu = 0x24020007U;
  constexpr std::uint32_t kStore = 0xac620000U;  // sw v0, 0(v1)
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  TestMemory expected_memory;
  expected_memory.words[0x2000U] = kAddiu;
  expected_memory.words[0x2004U] = kStore;
  auto expected = state_at(0x2000U);
  expected.write_gpr(3U, 0x3000U);

  TestMemory compiled_memory;
  compiled_memory.words = expected_memory.words;
  auto compiled = expected;
  PspCompiledRuntime runtime(compiled, compiled_memory, timing, 2U);
  PspCompiledExitV1 output{};
  auto block = block_for(compiled);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
        "linear block entry");
  check(psprecomp_compiled_begin_instruction(&runtime, 0x2000U, kAddiu,
                                             &output) != 0 &&
            psprecomp_compiled_write_gpr(&runtime, 2U, 7U, &output) != 0 &&
            psprecomp_compiled_retire_linear(&runtime, &output) != 0,
        "compiled addiu");
  std::uint32_t base = 0U;
  std::uint32_t value = 0U;
  check(psprecomp_compiled_begin_instruction(&runtime, 0x2004U, kStore,
                                             &output) != 0 &&
            psprecomp_compiled_read_gpr(&runtime, 3U, &base, &output) != 0 &&
            psprecomp_compiled_read_gpr(&runtime, 2U, &value, &output) != 0 &&
            psprecomp_compiled_store(&runtime, base, value, 4U, &output) != 0 &&
            psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
            psprecomp_compiled_leave(&runtime, &output) != 0,
        "compiled store");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE,
                "block completion exit");

  for (std::uint32_t count = 0U; count < 2U; ++count) {
    const auto result = interpreter.step(expected, expected_memory);
    check(result.status == pcpu::StepStatus::Retired,
          "interpreter reference step");
    expected.retired_cycles += timing.cost(result.instruction);
  }
  check(compiled.pc == expected.pc && compiled.next_pc == expected.next_pc &&
            compiled.in_delay_slot == expected.in_delay_slot &&
            compiled.delay_slot_owner_pc == expected.delay_slot_owner_pc &&
            compiled.retired_cycles == expected.retired_cycles &&
            compiled.gpr == expected.gpr &&
            compiled_memory.words[0x3000U] ==
                expected_memory.words[0x3000U] &&
            compiled_memory.last_store_size == 4U &&
            output.retired_instructions == 2U,
        "compiled linear/store state differs from interpreter");
}

void store_fault_is_atomic() {
  constexpr std::uint32_t kStore = 0xac620000U;
  pcpu::InstructionTiming timing;
  TestMemory memory;
  memory.words[0x4000U] = kStore;
  auto state = state_at(0x4000U);
  state.write_gpr(2U, 0x11111111U);
  const auto before_gpr = state.gpr;
  PspCompiledRuntime runtime(state, memory, timing, 1U);
  PspCompiledExitV1 output{};
  auto block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, state.pc, kStore,
                                                 &output) != 0 &&
            psprecomp_compiled_write_gpr(&runtime, 2U, 0x22222222U,
                                         &output) != 0 &&
            psprecomp_compiled_store(&runtime, 0x4001U, 0xabcdef01U, 4U,
                                     &output) == 0,
        "misaligned store preflight path");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                "store fault exit");
  check(state.pc == 0x4000U && state.next_pc == 0x4004U &&
            state.retired_cycles == 0U && state.gpr == before_gpr &&
            memory.words.find(0x4001U) == memory.words.end() &&
            memory.store_count == 0U,
        "misaligned store reached Memory or exposed partial effects");

  TestMemory rejected_memory;
  rejected_memory.words[0x4000U] = kStore;
  rejected_memory.reject_stores = true;
  auto rejected_state = state_at(0x4000U);
  PspCompiledRuntime rejected_runtime(rejected_state, rejected_memory, timing,
                                      1U);
  block = block_for(rejected_state);
  check(psprecomp_compiled_enter(&rejected_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &rejected_runtime, rejected_state.pc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&rejected_runtime, 0x5000U, 1U, 4U,
                                     &output) != 0 &&
            psprecomp_compiled_retire_linear(&rejected_runtime, &output) == 0,
        "authoritative Memory rejection path");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                "Memory rejection exit");
  check(rejected_memory.store_count == 1U &&
            rejected_state.pc == 0x4000U &&
            rejected_state.retired_cycles == 0U,
        "Memory rejection changed architectural state");

  TestMemory size_memory;
  size_memory.words[0x4000U] = kStore;
  auto size_state = state_at(0x4000U);
  PspCompiledRuntime size_runtime(size_state, size_memory, timing, 1U);
  block = block_for(size_state);
  check(psprecomp_compiled_enter(&size_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &size_runtime, size_state.pc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&size_runtime, 0x5000U, 1U, 3U,
                                     &output) == 0,
        "invalid scalar store size reached Memory");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                "invalid scalar size exit");
  check(size_memory.store_count == 0U && size_state.pc == 0x4000U &&
            size_state.retired_cycles == 0U,
        "invalid scalar store size changed state");
}

void throwing_memory_is_contained() {
  constexpr std::uint32_t kStore = 0xac620000U;
  pcpu::InstructionTiming timing;
  TestMemory memory;
  memory.words[0x4800U] = kStore;
  memory.throw_on_store = true;
  auto state = state_at(0x4800U);
  const auto before_gpr = state.gpr;
  PspCompiledRuntime runtime(state, memory, timing, 1U);
  PspCompiledExitV1 output{};
  auto block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, state.pc, kStore,
                                                 &output) != 0 &&
            psprecomp_compiled_write_gpr(&runtime, 2U, 0x12345678U,
                                         &output) != 0 &&
            psprecomp_compiled_store(&runtime, 0x5000U, 0xabcdef01U, 4U,
                                     &output) != 0 &&
            psprecomp_compiled_retire_linear(&runtime, &output) == 0,
        "throwing Memory escaped the C ABI");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
                "throwing Memory exit");
  check(state.pc == 0x4800U && state.next_pc == 0x4804U &&
            state.retired_cycles == 0U && state.gpr == before_gpr &&
            memory.store_count == 1U &&
            memory.words.find(0x5000U) == memory.words.end(),
        "throwing Memory exposed staged architectural effects");

  TestMemory fetch_memory;
  fetch_memory.throw_on_fetch = true;
  auto fetch_state = state_at(0x4900U);
  PspCompiledRuntime fetch_runtime(fetch_state, fetch_memory, timing, 1U);
  block = block_for(fetch_state);
  check(psprecomp_compiled_enter(&fetch_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &fetch_runtime, fetch_state.pc, 0x24020007U, &output) == 0,
        "throwing fetch escaped the C ABI");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
                "throwing fetch exit");
  check(fetch_state.pc == 0x4900U && fetch_state.retired_cycles == 0U &&
            fetch_memory.fetch_count == 1U,
        "throwing fetch changed architectural state");
}

void authoritative_dispatch_classification_tests() {
  constexpr std::uint32_t kStore = 0xac620000U;
  constexpr std::uint32_t kPc = 0x4a00U;
  constexpr std::uint32_t kAddress = 0x08001200U;
  pcpu::InstructionTiming timing;
  PspCompiledExitV1 output{};

  TestMemory eligible_memory;
  eligible_memory.words[kPc] = kStore;
  eligible_memory.classification_enabled = true;
  eligible_memory.classification_guest_base = 0x08000000U;
  auto eligible_state = state_at(kPc);
  PspCompiledRuntime eligible_runtime(eligible_state, eligible_memory, timing,
                                      1U);
  auto block = block_for(eligible_state);
  check(psprecomp_compiled_enter(&eligible_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &eligible_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&eligible_runtime, kAddress,
                                     0x11223344U, 4U, &output) != 0 &&
            eligible_memory.store_count == 0U &&
            psprecomp_compiled_retire_linear(&eligible_runtime, &output) !=
                0 &&
            psprecomp_compiled_leave(&eligible_runtime, &output) != 0,
        "authoritative classified store path");
  check(eligible_memory.classification_count == 2U &&
            eligible_memory.store_count == 1U &&
            eligible_memory.words[kAddress] == 0x11223344U,
        "classified store did not revalidate then commit exactly once");

  TestMemory default_memory;
  default_memory.words[kPc] = kStore;
  auto default_state = state_at(kPc);
  PspCompiledRuntime default_runtime(default_state, default_memory, timing,
                                     1U);
  block = block_for(default_state);
  check(psprecomp_compiled_enter(&default_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &default_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&default_runtime, kAddress,
                                     0x55667788U, 4U, &output) != 0 &&
            psprecomp_compiled_retire_linear(&default_runtime, &output) !=
                0 &&
            default_memory.classification_count == 1U &&
            default_memory.store_count == 1U,
        "default-unavailable memory did not preserve the generic store path");

  TestMemory stale_memory;
  stale_memory.words[kPc] = kStore;
  stale_memory.classification_enabled = true;
  stale_memory.classification_change_after_first = true;
  stale_memory.classification_guest_base = 0x08000000U;
  auto stale_state = state_at(kPc);
  const auto stale_before = stale_state;
  PspCompiledRuntime stale_runtime(stale_state, stale_memory, timing, 1U);
  block = block_for(stale_state);
  check(psprecomp_compiled_enter(&stale_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &stale_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_write_gpr(&stale_runtime, 2U, 0xabcdef01U,
                                         &output) != 0 &&
            psprecomp_compiled_store(&stale_runtime, kAddress,
                                     0x99aabbccU, 4U, &output) != 0 &&
            psprecomp_compiled_retire_linear(&stale_runtime, &output) == 0,
        "changed cached-RAM proof was consumed");
  expect_reason(output,
                PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                "changed classification exit");
  check(stale_memory.classification_count == 2U &&
            stale_memory.store_count == 0U &&
            stale_memory.words.find(kAddress) == stale_memory.words.end() &&
            same_architectural_state(stale_state, stale_before),
        "changed classification exposed staged effects");

  TestMemory second_throw_memory;
  second_throw_memory.words[kPc] = kStore;
  second_throw_memory.classification_enabled = true;
  second_throw_memory.classification_guest_base = 0x08000000U;
  second_throw_memory.throw_on_classification_call = 2U;
  auto second_throw_state = state_at(kPc);
  const auto second_throw_before = second_throw_state;
  PspCompiledRuntime second_throw_runtime(
      second_throw_state, second_throw_memory, timing, 1U);
  block = block_for(second_throw_state);
  check(psprecomp_compiled_enter(&second_throw_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &second_throw_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_write_gpr(
                &second_throw_runtime, 2U, 0xabcdef01U, &output) != 0 &&
            psprecomp_compiled_store(&second_throw_runtime, kAddress,
                                     0xdeadbeefU, 4U, &output) != 0 &&
            psprecomp_compiled_retire_linear(&second_throw_runtime,
                                              &output) == 0,
        "throwing classification revalidation escaped the C ABI");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
                "throwing classification revalidation exit");
  check(second_throw_memory.classification_count == 2U &&
            second_throw_memory.store_count == 0U &&
            second_throw_memory.words.find(kAddress) ==
                second_throw_memory.words.end() &&
            same_architectural_state(second_throw_state,
                                     second_throw_before),
        "throwing classification revalidation exposed staged effects");

  TestMemory throwing_memory;
  throwing_memory.words[kPc] = kStore;
  throwing_memory.throw_on_classification = true;
  auto throwing_state = state_at(kPc);
  const auto throwing_before = throwing_state;
  PspCompiledRuntime throwing_runtime(throwing_state, throwing_memory, timing,
                                      1U);
  block = block_for(throwing_state);
  check(psprecomp_compiled_enter(&throwing_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &throwing_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&throwing_runtime, kAddress,
                                     0xdeadbeefU, 4U, &output) == 0,
        "throwing classifier escaped the C ABI");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
                "throwing classification exit");
  check(throwing_memory.classification_count == 1U &&
            throwing_memory.store_count == 0U &&
            same_architectural_state(throwing_state, throwing_before),
        "throwing classification changed architectural state");

  TestMemory reentrant_memory;
  reentrant_memory.words[kPc] = kStore;
  reentrant_memory.classification_enabled = true;
  reentrant_memory.classification_guest_base = 0x08000000U;
  auto reentrant_state = state_at(kPc);
  reentrant_state.set_base_privilege(pcpu::PrivilegeMode::User);
  reentrant_memory.state_to_mutate = &reentrant_state;
  reentrant_memory.mutate_privilege_on_classification = true;
  PspCompiledRuntime reentrant_runtime(reentrant_state, reentrant_memory,
                                       timing, 1U);
  block = block_for(reentrant_state);
  check(psprecomp_compiled_enter(&reentrant_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &reentrant_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&reentrant_runtime, kAddress,
                                     0xdeadbeefU, 4U, &output) == 0,
        "identity mutation inside classification was accepted");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "reentrant classification identity exit");
  check(reentrant_memory.classification_count == 1U &&
            reentrant_memory.store_count == 0U &&
            reentrant_memory.words.find(kAddress) ==
                reentrant_memory.words.end() &&
            reentrant_state.pc == kPc &&
            reentrant_state.retired_cycles == 0U,
        "reentrant classification exposed staged effects");

  TestMemory core_memory;
  core_memory.words[kPc] = kStore;
  auto core_state = state_at(kPc);
  PspCompiledRuntime core_runtime(core_state, core_memory, timing, 1U);
  core_state.core = pcpu::CoreId::MediaEngine;
  block = block_for(core_state);
  check(psprecomp_compiled_enter(&core_runtime, &block, &output) == 0,
        "mutated state core replaced dispatcher-owned core identity");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "dispatcher core mismatch exit");
  check(core_memory.fetch_count == 0U && core_memory.store_count == 0U &&
            core_memory.classification_count == 0U,
        "dispatcher core mismatch reached memory");

  TestMemory privilege_memory;
  privilege_memory.words[kPc] = kStore;
  auto privilege_state = state_at(kPc);
  privilege_state.set_base_privilege(pcpu::PrivilegeMode::User);
  PspCompiledRuntime privilege_runtime(privilege_state, privilege_memory,
                                       timing, 1U);
  block = block_for(privilege_state);
  check(psprecomp_compiled_enter(&privilege_runtime, &block, &output) != 0,
        "user invocation setup");
  privilege_state.cop0.status |= 1U << 1U;
  check(psprecomp_compiled_begin_instruction(
            &privilege_runtime, kPc, kStore, &output) == 0,
        "privilege drift remained inside an active invocation");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "privilege drift exit");
  check(privilege_memory.fetch_count == 0U &&
            privilege_memory.store_count == 0U &&
            privilege_memory.classification_count == 0U,
        "privilege drift reached memory");

  TestMemory provenance_memory;
  provenance_memory.words[kPc] = kStore;
  auto provenance_state = state_at(kPc);
  PspCompiledRuntime provenance_runtime(provenance_state, provenance_memory,
                                        timing, 1U);
  block = block_for(provenance_state);
  check(psprecomp_compiled_enter(&provenance_runtime, &block, &output) != 0,
        "provenance drift setup");
  ++provenance_state.provenance.instruction_visibility_epoch;
  check(psprecomp_compiled_begin_instruction(
            &provenance_runtime, kPc, kStore, &output) == 0,
        "provenance drift remained inside an active invocation");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "provenance drift exit");
  check(provenance_memory.fetch_count == 0U &&
            provenance_memory.store_count == 0U &&
            provenance_memory.classification_count == 0U,
        "provenance drift reached memory");

  for (const auto raw_ksu : {1U, 3U}) {
    TestMemory invalid_memory;
    auto invalid_state = state_at(kPc);
    invalid_state.cop0.status = raw_ksu << 3U;
    PspCompiledRuntime invalid_runtime(invalid_state, invalid_memory, timing,
                                       1U);
    block = block_for(invalid_state);
    check(psprecomp_compiled_enter(&invalid_runtime, &block, &output) == 0,
          "unsupported KSU entered compiled invocation");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                  "unsupported KSU exit");
    check(invalid_memory.fetch_count == 0U &&
              invalid_memory.classification_count == 0U,
          "unsupported KSU reached memory");
  }
  for (const auto raw_core : {2U, 255U}) {
    TestMemory invalid_memory;
    auto invalid_state = state_at(kPc);
    invalid_state.core = static_cast<pcpu::CoreId>(raw_core);
    PspCompiledRuntime invalid_runtime(invalid_state, invalid_memory, timing,
                                       1U);
    block = block_for(invalid_state);
    check(psprecomp_compiled_enter(&invalid_runtime, &block, &output) == 0,
          "unknown core entered compiled invocation");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                  "unknown core exit");
    check(invalid_memory.fetch_count == 0U &&
              invalid_memory.classification_count == 0U,
          "unknown core reached memory");
  }
}

void authoritative_memory_dispatch_tests() {
  constexpr std::uint32_t kStore = 0xac620000U;
  constexpr std::uint32_t kPc = 0x4c00U;
  constexpr std::uint32_t kAddress = 0x08001800U;
  constexpr std::uint32_t kValue = 0x89abcdefU;
  pcpu::InstructionTiming timing;
  PspCompiledExitV1 output{};

  TestMemory leased_memory;
  leased_memory.dispatch_enabled = true;
  leased_memory.lease_hit = true;
  leased_memory.words[kPc] = kStore;
  auto leased_state = state_at(kPc);
  PspCompiledRuntime leased_runtime(leased_state, leased_memory, timing, 1U);
  auto block = block_for(leased_state);
  check(psprecomp_compiled_enter(&leased_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &leased_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&leased_runtime, kAddress, kValue, 4U,
                                     &output) != 0 &&
            leased_memory.store_count == 0U &&
            leased_memory.lease_acquire_count == 1U &&
            psprecomp_compiled_retire_linear(&leased_runtime, &output) != 0 &&
            psprecomp_compiled_leave(&leased_runtime, &output) != 0,
        "runtime-owned cached-store lease path");
  check(leased_memory.words[kAddress] == kValue &&
            leased_memory.lease_commit_count == 1U &&
            leased_memory.store_count == 0U &&
            leased_memory.dispatch_release_count == 1U &&
            leased_memory.capability_owner == nullptr,
        "lease path bypassed, duplicated, or retained dispatch authority");

  TestMemory fallback_memory;
  fallback_memory.dispatch_enabled = true;
  fallback_memory.words[kPc] = kStore;
  auto fallback_state = state_at(kPc);
  PspCompiledRuntime fallback_runtime(fallback_state, fallback_memory, timing,
                                      1U);
  block = block_for(fallback_state);
  check(psprecomp_compiled_enter(&fallback_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &fallback_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&fallback_runtime, kAddress, kValue, 4U,
                                     &output) != 0 &&
            psprecomp_compiled_retire_linear(&fallback_runtime, &output) !=
                0 &&
            psprecomp_compiled_leave(&fallback_runtime, &output) != 0 &&
            fallback_memory.lease_acquire_count == 1U &&
            fallback_memory.lease_commit_count == 0U &&
            fallback_memory.store_count == 1U &&
            fallback_memory.words[kAddress] == kValue,
        "lease miss did not preserve authoritative generic fallback");

  TestMemory stale_memory;
  stale_memory.dispatch_enabled = true;
  stale_memory.lease_hit = true;
  stale_memory.reject_lease_commit = true;
  stale_memory.words[kPc] = kStore;
  auto stale_state = state_at(kPc);
  const auto stale_before = stale_state;
  PspCompiledRuntime stale_runtime(stale_state, stale_memory, timing, 1U);
  block = block_for(stale_state);
  check(psprecomp_compiled_enter(&stale_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &stale_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_write_gpr(&stale_runtime, 2U, kValue,
                                         &output) != 0 &&
            psprecomp_compiled_store(&stale_runtime, kAddress, kValue, 4U,
                                     &output) != 0 &&
            psprecomp_compiled_retire_linear(&stale_runtime, &output) == 0,
        "stale store lease was consumed");
  expect_reason(output,
                PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                "stale lease exit");
  check(same_architectural_state(stale_state, stale_before) &&
            stale_memory.words.find(kAddress) == stale_memory.words.end() &&
            stale_memory.store_count == 0U &&
            stale_memory.capability_owner == nullptr,
        "stale lease exposed staged CPU or memory effects");

  TestMemory barrier_memory;
  barrier_memory.dispatch_enabled = true;
  barrier_memory.lease_hit = true;
  barrier_memory.words[kPc] = kStore;
  auto barrier_state = state_at(kPc);
  const auto barrier_before = barrier_state;
  PspCompiledRuntime barrier_runtime(barrier_state, barrier_memory, timing,
                                     1U);
  block = block_for(barrier_state);
  check(psprecomp_compiled_enter(&barrier_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &barrier_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_write_gpr(&barrier_runtime, 2U, kValue,
                                         &output) != 0 &&
            psprecomp_compiled_store(&barrier_runtime, kAddress, kValue, 4U,
                                     &output) != 0 &&
            barrier_memory.dispatch_barrier(
                pcpu::MemoryBarrierReason::ScheduledEvent) ==
                pcpu::MemoryCapabilityStatus::Success &&
            psprecomp_compiled_retire_linear(&barrier_runtime, &output) == 0,
        "external barrier did not terminate the compiled invocation");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_RUNTIME_BARRIER,
                "external memory barrier exit");
  check(same_architectural_state(barrier_state, barrier_before) &&
            barrier_memory.words.find(kAddress) == barrier_memory.words.end() &&
            barrier_memory.lease_commit_count == 0U,
        "external barrier exposed staged effects");

  TestMemory busy_memory;
  busy_memory.dispatch_enabled = true;
  busy_memory.words[kPc] = kStore;
  auto first_state = state_at(kPc);
  auto second_state = state_at(kPc);
  PspCompiledRuntime first(first_state, busy_memory, timing, 1U);
  PspCompiledRuntime second(second_state, busy_memory, timing, 1U);
  auto first_block = block_for(first_state);
  auto second_block = block_for(second_state);
  check(psprecomp_compiled_enter(&first, &first_block, &output) != 0 &&
            psprecomp_compiled_enter(&second, &second_block, &output) == 0,
        "concurrent runtimes shared one dispatch authority");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED,
                "busy dispatch exit");
  check(busy_memory.capability_owner != nullptr &&
            psprecomp_compiled_leave(&first, &output) != 0,
        "busy rejection disturbed the existing dispatch owner");

  TestMemory lifetime_memory;
  lifetime_memory.dispatch_enabled = true;
  lifetime_memory.words[kPc] = kStore;
  auto lifetime_state = state_at(kPc);
  {
    PspCompiledRuntime scoped(lifetime_state, lifetime_memory, timing, 1U);
    block = block_for(lifetime_state);
    check(psprecomp_compiled_enter(&scoped, &block, &output) != 0,
          "destructor-release setup");
  }
  check(lifetime_memory.capability_owner == nullptr,
        "runtime destructor retained dispatch authority");
  PspCompiledRuntime replacement(lifetime_state, lifetime_memory, timing, 1U);
  block = block_for(lifetime_state);
  check(psprecomp_compiled_enter(&replacement, &block, &output) != 0 &&
            psprecomp_compiled_leave(&replacement, &output) != 0,
        "new runtime could not reuse memory after destructor release");

  TestMemory rejected_memory;
  rejected_memory.dispatch_enabled = true;
  rejected_memory.reject_dispatch_begin = true;
  auto rejected_state = state_at(kPc);
  PspCompiledRuntime rejected_runtime(rejected_state, rejected_memory, timing,
                                      1U);
  block = block_for(rejected_state);
  check(psprecomp_compiled_enter(&rejected_runtime, &block, &output) == 0,
        "rejected dispatch entered generated code");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED,
                "dispatch acquisition rejection exit");

  TestMemory malformed_begin_memory;
  malformed_begin_memory.dispatch_enabled = true;
  malformed_begin_memory.malformed_dispatch_begin = true;
  auto malformed_begin_state = state_at(kPc);
  PspCompiledRuntime malformed_begin_runtime(
      malformed_begin_state, malformed_begin_memory, timing, 1U);
  block = block_for(malformed_begin_state);
  check(psprecomp_compiled_enter(&malformed_begin_runtime, &block, &output) ==
            0,
        "malformed dispatch status entered generated code");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED,
                "malformed dispatch status exit");

  TestMemory malformed_lease_memory;
  malformed_lease_memory.dispatch_enabled = true;
  malformed_lease_memory.malformed_lease_acquire = true;
  malformed_lease_memory.words[kPc] = kStore;
  auto malformed_lease_state = state_at(kPc);
  const auto malformed_lease_before = malformed_lease_state;
  PspCompiledRuntime malformed_lease_runtime(
      malformed_lease_state, malformed_lease_memory, timing, 1U);
  block = block_for(malformed_lease_state);
  check(psprecomp_compiled_enter(&malformed_lease_runtime, &block, &output) !=
                0 &&
            psprecomp_compiled_begin_instruction(
                &malformed_lease_runtime, kPc, kStore, &output) != 0 &&
            psprecomp_compiled_store(&malformed_lease_runtime, kAddress,
                                     kValue, 4U, &output) == 0,
        "malformed lease status fell through to generic memory");
  expect_reason(output,
                PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                "malformed lease status exit");
  check(same_architectural_state(malformed_lease_state,
                                 malformed_lease_before) &&
            malformed_lease_memory.store_count == 0U,
        "malformed lease status exposed effects");

  TestMemory release_memory;
  release_memory.dispatch_enabled = true;
  release_memory.reject_dispatch_release = true;
  auto release_state = state_at(kPc);
  PspCompiledRuntime release_runtime(release_state, release_memory, timing,
                                     1U);
  block = block_for(release_state);
  check(psprecomp_compiled_enter(&release_runtime, &block, &output) != 0 &&
            psprecomp_compiled_leave(&release_runtime, &output) == 0,
        "rejected clean release was reported as block completion");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED,
                "clean release rejection exit");
  check(release_memory.capability_owner != nullptr &&
            release_memory.dispatch_release_count >= 2U,
        "release rejection was hidden or its owner silently discarded");
  check(release_memory.dispatch_barrier(
            pcpu::MemoryBarrierReason::Snapshot) ==
            pcpu::MemoryCapabilityStatus::Success,
        "release-rejection fixture cleanup");
}

void indirect_unaligned_target_is_deferred() {
  constexpr std::uint32_t kJr = 0x00200008U;   // jr at
  constexpr std::uint32_t kNop = 0x00000000U;
  pcpu::InstructionTiming timing;
  TestMemory memory;
  memory.words[0x5000U] = kJr;
  memory.words[0x5004U] = kNop;
  auto state = state_at(0x5000U);
  state.write_gpr(1U, 0x6001U);
  PspCompiledRuntime runtime(state, memory, timing, 2U);
  PspCompiledExitV1 output{};
  auto block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, 0x5000U, kJr,
                                                 &output) != 0 &&
            psprecomp_compiled_retire_delayed_transfer(
                &runtime, 0x6001U, &output) != 0 &&
            psprecomp_compiled_leave(&runtime, &output) != 0,
        "indirect unaligned target was rejected before its delay slot");
  check(state.pc == 0x5004U && state.next_pc == 0x6001U &&
            state.in_delay_slot && state.delay_slot_owner_pc == 0x5000U,
        "indirect target delay frontier was not preserved");

  block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, 0x5004U, kNop,
                                                 &output) != 0 &&
            psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
            psprecomp_compiled_leave(&runtime, &output) != 0,
        "delay slot before an unaligned indirect target did not retire");
  check(state.pc == 0x6001U && !state.in_delay_slot,
        "unaligned indirect target was not exposed after the delay slot");

  block = block_for(state);
  check(psprecomp_compiled_enter(&runtime, &block, &output) == 0,
        "unaligned target was accepted as a compiled block entry");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "deferred unaligned target exit");
}

void branch_delay_resumption_matches_interpreter() {
  constexpr std::uint32_t kBranch = 0x1021003fU;  // beq at 0x1000 -> 0x1100
  constexpr std::uint32_t kDelay = 0x24020009U;   // addiu v0, zero, 9
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  TestMemory expected_memory;
  expected_memory.words[0x1000U] = kBranch;
  expected_memory.words[0x1004U] = kDelay;
  auto expected = state_at(0x1000U);
  expected.write_gpr(1U, 4U);

  TestMemory compiled_memory;
  compiled_memory.words = expected_memory.words;
  auto compiled = expected;
  PspCompiledRuntime runtime(compiled, compiled_memory, timing, 2U);
  PspCompiledExitV1 output{};
  auto branch_block = block_for(compiled);
  check(psprecomp_compiled_enter(&runtime, &branch_block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, 0x1000U, kBranch,
                                                 &output) != 0 &&
            psprecomp_compiled_retire_delayed_transfer(
                &runtime, 0x1100U, &output) != 0 &&
            psprecomp_compiled_leave(&runtime, &output) != 0,
        "branch block");
  check(compiled.pc == 0x1004U && compiled.next_pc == 0x1100U &&
            compiled.in_delay_slot &&
            compiled.delay_slot_owner_pc == 0x1000U,
        "branch did not expose resumable delay state");

  auto delay_block = block_for(compiled);
  check(psprecomp_compiled_enter(&runtime, &delay_block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, 0x1004U, kDelay,
                                                 &output) != 0 &&
            psprecomp_compiled_write_gpr(&runtime, 2U, 9U, &output) != 0 &&
            psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
            psprecomp_compiled_leave(&runtime, &output) != 0,
        "delay-slot resumed block");

  for (std::uint32_t count = 0U; count < 2U; ++count) {
    const auto result = interpreter.step(expected, expected_memory);
    check(result.status == pcpu::StepStatus::Retired,
          "branch interpreter reference");
    expected.retired_cycles += timing.cost(result.instruction);
  }
  check(compiled.pc == expected.pc && compiled.next_pc == expected.next_pc &&
            compiled.in_delay_slot == expected.in_delay_slot &&
            compiled.delay_slot_owner_pc == expected.delay_slot_owner_pc &&
            compiled.retired_cycles == expected.retired_cycles &&
            compiled.gpr == expected.gpr && compiled.pc == 0x1100U,
        "branch/delay compiled state differs from interpreter");
}

}  // namespace

int main() {
  check(psprecomp_compiled_runtime_c_header_version() ==
            PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,
        "C header ABI version");
  rejection_tests();
  likely_controls_fail_closed();
  fetch_precedes_decode_and_gate();
  load_word_and_retire_tests();
  malformed_read_is_terminal();
  nested_enter_preserves_active_invocation();
  exact_linear_and_store_tests();
  store_fault_is_atomic();
  throwing_memory_is_contained();
  authoritative_dispatch_classification_tests();
  authoritative_memory_dispatch_tests();
  indirect_unaligned_target_is_deferred();
  branch_delay_resumption_matches_interpreter();
  return 0;
}
