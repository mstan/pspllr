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
static_assert(noexcept(psprecomp_compiled_begin_instruction(nullptr, 0U, 0U,
                                                            nullptr)));
static_assert(noexcept(psprecomp_compiled_execute_bltzall(nullptr, 0U, 0U,
                                                          nullptr, nullptr)));
static_assert(noexcept(psprecomp_compiled_execute_bgezall(nullptr, 0U, 0U,
                                                          nullptr, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_lw(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_lwl(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_lwr(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_swl(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_swr(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_lb(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_lbu(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_lh(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_lhu(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_sb(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_sh(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_sw(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(
    psprecomp_compiled_execute_main_control(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(psprecomp_compiled_execute_main_likely_branch(
    nullptr, 0U, 0U, nullptr, nullptr)));
static_assert(noexcept(psprecomp_compiled_read_gpr(nullptr, 0U, nullptr,
                                                   nullptr)));
static_assert(noexcept(psprecomp_compiled_write_gpr(nullptr, 0U, 0U, nullptr)));
static_assert(noexcept(psprecomp_compiled_store(nullptr, 0U, 0U, 0U, nullptr)));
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
    capture_pending = false;
    captured_owner = nullptr;
    captured_ticket = nullptr;
    captured_state.reset();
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

  pcpu::MemoryCapabilityStatus acquire_cached_load_lease(
      const pcpu::MemoryDispatchToken& token, const pcpu::CpuState& state,
      std::uint32_t, std::uint32_t,
      pcpu::CachedLoadLease&) noexcept override {
    ++load_lease_acquire_count;
    if (!dispatch_enabled) return pcpu::MemoryCapabilityStatus::Unsupported;
    if (!dispatch_active(capability_owner, token, state) ||
        reject_load_lease_acquire) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    return pcpu::MemoryCapabilityStatus::Unsupported;
  }

  pcpu::MemoryCapabilityStatus dispatch_barrier(
      pcpu::MemoryBarrierReason) noexcept override {
    ++dispatch_barrier_count;
    // Modelling a refused barrier is what pins the barrier-before-retirement
    // ordering: the rejection must leave nothing retired.
    if (dispatch_barrier_rejects) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    if (!dispatch_enabled) return pcpu::MemoryCapabilityStatus::Success;
    capability_owner = nullptr;
    capability_generation = 0U;
    capability_privilege.reset();
    lease_outstanding = false;
    capture_pending = false;
    captured_owner = nullptr;
    captured_ticket = nullptr;
    captured_state.reset();
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus capture_compiled_fetch(
      const void* owner, const pcpu::MemoryDispatchToken& token,
      const pcpu::CpuState& state, const std::uint32_t address,
      pcpu::CapturedFetchTicket& ticket, bool& fetched, std::uint32_t& value,
      pcpu::MemoryFault& fault) override {
    if (!capture_enabled) return pcpu::MemoryCapabilityStatus::Unsupported;
    if (!dispatch_active(owner, token, state) || capture_pending ||
        address != state.pc) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    std::uint32_t local = 0U;
    pcpu::MemoryFault local_fault;
    const bool local_fetched =
        fetch_u32(state, address, local, local_fault);
    fetched = local_fetched;
    value = local;
    fault = local_fault;
    capture_pending = true;
    captured_owner = owner;
    captured_ticket = &ticket;
    captured_state = state;
    captured_address = address;
    captured_outcome = {local_fetched, local_fetched ? local : 0U,
                        local_fault.kind, local_fault.address};
    ++capture_count;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus accept_captured_fetch(
      const void* owner, const pcpu::MemoryDispatchToken& token,
      const pcpu::CapturedFetchTicket& ticket,
      const pcpu::CpuState& state, const std::uint32_t address,
      pcpu::CapturedFetchOutcome& outcome) noexcept override {
    if (!capture_pending || !dispatch_active(owner, token, state) ||
        owner != captured_owner || &ticket != captured_ticket ||
        !captured_state.has_value() ||
        !pcpu::same_cpu_state(state, *captured_state) ||
        address != captured_address) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    outcome = captured_outcome;
    capture_pending = false;
    captured_owner = nullptr;
    captured_ticket = nullptr;
    captured_state.reset();
    ++capture_accept_count;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus abandon_captured_fetch(
      const void* owner,
      const pcpu::CapturedFetchTicket& ticket) noexcept override {
    // Refusing the abandon is how a caller that releases the ticket under
    // still-valid authority is distinguished from one that lets a later
    // best-effort cleanup swallow the failure.
    if (capture_abandon_rejects) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    if (!capture_pending || owner != captured_owner ||
        &ticket != captured_ticket) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    capture_pending = false;
    captured_owner = nullptr;
    captured_ticket = nullptr;
    captured_state.reset();
    ++capture_abandon_count;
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
    if (size == 0U || size > 4U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address, "bad size"};
      return false;
    }
    const auto found = words.find(address);
    if (found == words.end()) {
      fault = {pcpu::MemoryFaultKind::BusError, address, "missing word"};
      return false;
    }
    value = found->second;
    if (size != 4U) {
      value &= (UINT32_C(1) << (size * 8U)) - UINT32_C(1);
    }
    last_load_address = address;
    last_load_size = size;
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
    last_store_address = address;
    last_store_value = value;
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
  std::uint32_t last_load_address{};
  std::uint32_t last_load_size{};
  std::uint32_t last_store_address{};
  std::uint32_t last_store_value{};
  std::uint32_t last_store_size{};
  static constexpr std::uint64_t kDispatchMagic = UINT64_C(0x4453505445535431);
  static constexpr std::uint64_t kLeaseMagic = UINT64_C(0x4c53455445535431);
  bool dispatch_enabled{};
  bool reject_dispatch_begin{};
  bool reject_dispatch_release{};
  bool reject_lease_acquire{};
  bool reject_lease_commit{};
  bool reject_load_lease_acquire{};
  bool malformed_dispatch_begin{};
  bool malformed_lease_acquire{};
  bool lease_hit{};
  std::uint32_t load_lease_acquire_count{};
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
  bool dispatch_barrier_rejects{};
  bool capture_abandon_rejects{};
  std::uint32_t lease_acquire_count{};
  std::uint32_t lease_commit_count{};
  bool capture_enabled{};
  bool capture_pending{};
  const void* captured_owner{};
  const pcpu::CapturedFetchTicket* captured_ticket{};
  std::optional<pcpu::CpuState> captured_state;
  std::uint32_t captured_address{};
  pcpu::CapturedFetchOutcome captured_outcome{};
  std::uint32_t capture_count{};
  std::uint32_t capture_accept_count{};
  std::uint32_t capture_abandon_count{};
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
         left.cp0_status_readback_hazard ==
             right.cp0_status_readback_hazard &&
         left.interrupt_control_valid == right.interrupt_control_valid &&
         left.interrupt_control_enabled == right.interrupt_control_enabled &&
         left.cop0.status == right.cop0.status &&
         left.cop0.cause == right.cop0.cause &&
         left.cop0.config == right.cop0.config &&
         left.cop0.config_valid == right.cop0.config_valid &&
         left.cop0.epc == right.cop0.epc &&
         left.cop0.error_epc == right.cop0.error_epc &&
         left.cop0.bad_virtual_address == right.cop0.bad_virtual_address &&
         left.cop0.exception_base == right.cop0.exception_base &&
         left.cop0.exception_base_valid == right.cop0.exception_base_valid &&
         left.cop0.exception_control_profile ==
             right.cop0.exception_control_profile &&
         left.cop0.sccode == right.cop0.sccode &&
         left.cop0.control9 == right.cop0.control9 &&
         left.cop0.control9_valid == right.cop0.control9_valid &&
         left.cop0.control18 == right.cop0.control18 &&
         left.cop0.control18_valid == right.cop0.control18_valid &&
         left.cop0.control25 == right.cop0.control25 &&
         left.cop0.control25_valid == right.cop0.control25_valid &&
         left.cop0.interrupt_context == right.cop0.interrupt_context &&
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
            psprecomp_compiled_begin_instruction(&shape_runtime, shape_state.pc,
                                                 0x24020007U, &output) != 0 &&
            psprecomp_compiled_retire_delayed_transfer(&shape_runtime, 0x1100U,
                                                       &output) == 0,
        "linear instruction retired as delayed transfer");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                "retirement-shape exit");
  check(shape_state.pc == 0x1000U && shape_state.retired_cycles == 0U,
        "retirement-shape rejection changed state");
}

void likely_controls_fail_closed() {
  constexpr std::uint32_t kBranchLikely = 0x50220001U;  // beql at, v0, +1
  constexpr std::uint32_t kCallLikely = 0x04130001U;    // bgezall zero, +1
  constexpr std::uint32_t kBltzall = 0x04120001U;       // bltzall zero, +1
  constexpr std::uint32_t kBranch = 0x10210001U;        // beq at, at, +1
  constexpr std::uint32_t kCall = 0x04110001U;          // bgezal zero, +1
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
              psprecomp_compiled_begin_instruction(&runtime, state.pc, word,
                                                   &output) == 0,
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
  reject_likely(kBltzall, pallegrex::ControlFlow::kCallLikely,
                "ordinary-begin BLTZALL");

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
            psprecomp_compiled_retire_delayed_transfer(&branch_runtime, 0x6008U,
                                                       &output) != 0 &&
            psprecomp_compiled_leave(&branch_runtime, &output) != 0,
        "ordinary branch stopped working while likely controls were gated");
  check(branch_state.pc == 0x6004U && branch_state.next_pc == 0x6008U &&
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
            psprecomp_compiled_begin_instruction(&call_runtime, call_state.pc,
                                                 kCall, &output) != 0 &&
            psprecomp_compiled_write_gpr(&call_runtime, 31U, 0x7008U,
                                         &output) != 0 &&
            psprecomp_compiled_retire_delayed_transfer(&call_runtime, 0x7008U,
                                                       &output) != 0 &&
            psprecomp_compiled_leave(&call_runtime, &output) != 0,
        "ordinary call stopped working while likely controls were gated");
  check(call_state.pc == 0x7004U && call_state.next_pc == 0x7008U &&
            call_state.in_delay_slot &&
            call_state.delay_slot_owner_pc == 0x7000U &&
            call_state.read_gpr(31U) == 0x7008U &&
            call_state.retired_cycles == 1U && call_memory.fetch_count == 1U,
        "ordinary call did not preserve delayed-control semantics");
}

void synchronization_requires_dedicated_compiled_abi() {
  constexpr std::uint32_t kSync = 0x0000000fU;
  pcpu::InstructionTiming timing;
  TestMemory memory;
  memory.words[0x6000U] = kSync;
  auto state = state_at(0x6000U);
  state.write_gpr(1U, 0x11111111U);
  state.hi = 0x22222222U;
  state.lo = 0x33333333U;
  state.ll_valid = true;
  state.ll_address = 0x44444444U;
  const auto before = state;
  PspCompiledRuntime runtime(state, memory, timing, 1U);
  PspCompiledExitV1 output{};
  const auto block = block_for(state);

  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(&runtime, state.pc, kSync,
                                                 &output) == 0,
        "SYNC was admitted without a compiled memory-barrier ABI");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                "compiled SYNC rejection reason");
  check(output.expected_word == kSync && output.raw_word == kSync &&
            output.pc == before.pc && output.next_pc == before.next_pc &&
            output.retired_instructions == 0U && memory.fetch_count == 1U &&
            memory.dispatch_barrier_count == 0U &&
            same_architectural_state(state, before),
        "compiled SYNC rejection changed state or dispatched a barrier");
}

void bltzall_atomic_execution_tests() {
  constexpr std::uint32_t kPc = 0x6000U;
  constexpr std::uint32_t kBltzall = 0x05120004U;       // bltzall t0, 0x6014
  constexpr std::uint32_t kBgezall = 0x05130004U;       // bgezall t0, 0x6014
  constexpr std::uint32_t kDelay = 0x241f0002U;         // addiu ra, zero, 2
  constexpr std::uint32_t kMutatedDelay = 0x241f0003U;  // addiu ra, zero, 3
  constexpr std::uint32_t kLinear = 0x24020007U;        // addiu v0, zero, 7
  constexpr std::uint32_t kLink = kPc + 8U;
  constexpr std::uint32_t kTarget = kPc + 4U + (4U << 2U);
  pcpu::InstructionTiming timing;
  PspCompiledExitV1 output{};

  {
    TestMemory memory;
    memory.words[kPc] = kBltzall;
    memory.words[kPc + 4U] = kDelay;
    auto state = state_at(kPc);
    state.write_gpr(8U, 0xffffffffU);
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(&runtime, kPc, kBltzall,
                                                 &delay_executes, &output) != 0,
          "taken BLTZALL was not executed");
    check(delay_executes == 1U && state.pc == kPc + 4U &&
              state.next_pc == kTarget && state.in_delay_slot &&
              state.delay_slot_owner_pc == kPc &&
              state.read_gpr(31U) == kLink && state.retired_cycles == 1U &&
              memory.fetch_count == 1U,
          "taken BLTZALL lost its link or delay frontier");
    check(psprecomp_compiled_begin_instruction(&runtime, kPc + 4U, kDelay,
                                               &output) != 0 &&
              psprecomp_compiled_write_gpr(&runtime, 31U, 2U, &output) != 0 &&
              psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "taken BLTZALL delay did not retire");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE,
                  "taken BLTZALL completion");
    check(state.pc == kTarget && state.next_pc == kTarget + 4U &&
              !state.in_delay_slot && state.delay_slot_owner_pc == 0U &&
              state.read_gpr(31U) == 2U && state.retired_cycles == 2U &&
              output.retired_instructions == 2U && memory.fetch_count == 2U,
          "taken BLTZALL delay did not overwrite its unconditional link");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kBltzall;
    memory.words[kPc + 4U] = kDelay;
    auto state = state_at(kPc);
    state.write_gpr(8U, 0xffffffffU);
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(
                  &runtime, kPc, kBltzall, &delay_executes, &output) != 0 &&
              psprecomp_compiled_begin_instruction(&runtime, kPc + 4U, kDelay,
                                                   &output) == 0,
          "one-budget BLTZALL did not stop before its taken delay");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET,
                  "one-budget BLTZALL delay exit");
    check(delay_executes == 1U && output.retired_instructions == 1U &&
              state.pc == kPc + 4U && state.next_pc == kTarget &&
              state.in_delay_slot && state.delay_slot_owner_pc == kPc &&
              state.read_gpr(31U) == kLink && state.retired_cycles == 1U &&
              memory.fetch_count == 1U,
          "one-budget BLTZALL fetched or crossed its taken delay");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kBltzall;
    memory.words[kPc + 4U] = kMutatedDelay;
    auto state = state_at(kPc);
    state.write_gpr(8U, 0U);
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(
                  &runtime, kPc, kBltzall, &delay_executes, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "untaken BLTZALL was not atomically annulled");
    check(delay_executes == 0U && state.pc == kPc + 8U &&
              state.next_pc == kPc + 12U && !state.in_delay_slot &&
              state.delay_slot_owner_pc == 0U && state.read_gpr(31U) == kLink &&
              state.retired_cycles == 1U && output.retired_instructions == 1U &&
              memory.fetch_count == 1U,
          "untaken BLTZALL fetched or retired its annulled delay");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kBltzall;
    memory.words[kPc + 4U] = kMutatedDelay;
    auto state = state_at(kPc);
    state.write_gpr(8U, 0x80000000U);
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(
                  &runtime, kPc, kBltzall, &delay_executes, &output) != 0 &&
              psprecomp_compiled_begin_instruction(&runtime, kPc + 4U, kDelay,
                                                   &output) == 0,
          "taken BLTZALL did not guard its live delay content");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                  "taken BLTZALL mutated-delay exit");
    check(delay_executes == 1U && output.raw_word == kMutatedDelay &&
              output.expected_word == kDelay &&
              output.retired_instructions == 1U && state.pc == kPc + 4U &&
              state.next_pc == kTarget && state.in_delay_slot &&
              state.delay_slot_owner_pc == kPc &&
              state.read_gpr(31U) == kLink && state.retired_cycles == 1U &&
              memory.fetch_count == 2U,
          "taken BLTZALL delay mismatch lost its precise branch frontier");
  }

  const auto reject_without_effect = [&](const std::uint32_t live_word,
                                         const std::uint32_t expected_word,
                                         const std::size_t budget,
                                         const PspCompiledExitReason reason,
                                         const std::string& label) {
    TestMemory memory;
    memory.words[kPc] = live_word;
    auto state = state_at(kPc);
    state.write_gpr(8U, 0xffffffffU);
    state.write_gpr(31U, 0x12345678U);
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, budget);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(&runtime, kPc, expected_word,
                                                 &delay_executes, &output) == 0,
          label + " was accepted");
    expect_reason(output, reason, label + " exit");
    check(delay_executes == 0xfeedfaceU &&
              same_architectural_state(state, before),
          label + " exposed a decision or architectural effect");
    return memory.fetch_count;
  };

  check(reject_without_effect(kBltzall, kBltzall, 0U,
                              PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET,
                              "zero-budget BLTZALL") == 0U,
        "zero-budget BLTZALL fetched content");
  check(reject_without_effect(kBltzall, kBgezall, 1U,
                              PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                              "BLTZALL content mismatch") == 1U,
        "BLTZALL content mismatch did not fetch once");
  check(reject_without_effect(kBgezall, kBgezall, 1U,
                              PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                              "non-BLTZALL likely helper call") == 1U,
        "non-BLTZALL helper rejection did not fetch once");
  check(reject_without_effect(kLinear, kLinear, 1U,
                              PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                              "linear BLTZALL helper call") == 1U,
        "linear helper rejection did not fetch once");

  {
    TestMemory memory;
    auto state = state_at(kPc);
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(&runtime, kPc, kBltzall,
                                                 &delay_executes, &output) == 0,
          "missing BLTZALL fetch was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT,
                  "missing BLTZALL fetch exit");
    check(delay_executes == 0xfeedfaceU && memory.fetch_count == 1U &&
              same_architectural_state(state, before),
          "BLTZALL fetch fault exposed an effect");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kBltzall;
    auto state = state_at(kPc);
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(&runtime, kPc, kBltzall,
                                                 nullptr, &output) == 0,
          "null BLTZALL decision storage was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "null BLTZALL decision exit");
    check(memory.fetch_count == 0U && same_architectural_state(state, before),
          "null BLTZALL decision storage fetched or changed state");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kBltzall;
    auto state = state_at(kPc);
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(&runtime, kPc + 4U, kBltzall,
                                                 &delay_executes, &output) == 0,
          "wrong-PC BLTZALL was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_ENTRY_MISMATCH,
                  "wrong-PC BLTZALL exit");
    check(delay_executes == 0xfeedfaceU && memory.fetch_count == 0U &&
              same_architectural_state(state, before),
          "wrong-PC BLTZALL fetched or changed state");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kLinear;
    auto state = state_at(kPc);
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(&runtime, kPc, kLinear,
                                                   &output) != 0 &&
              psprecomp_compiled_execute_bltzall(&runtime, kPc, kBltzall,
                                                 &delay_executes, &output) == 0,
          "BLTZALL helper accepted an active instruction");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "active-instruction BLTZALL exit");
    check(delay_executes == 0xfeedfaceU && memory.fetch_count == 1U &&
              same_architectural_state(state, before),
          "active-instruction BLTZALL exposed staged effects");
  }

  {
    TestMemory memory;
    memory.words[kPc + 4U] = kBltzall;
    auto state = state_at(kPc + 4U);
    state.next_pc = kTarget;
    state.in_delay_slot = true;
    state.delay_slot_owner_pc = kPc;
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(&runtime, kPc + 4U, kBltzall,
                                                 &delay_executes, &output) == 0,
          "BLTZALL in a delay slot was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT,
                  "BLTZALL-in-delay exit");
    check(delay_executes == 0xfeedfaceU && memory.fetch_count == 1U &&
              same_architectural_state(state, before),
          "BLTZALL-in-delay rejection exposed effects");
  }

  const auto reject_before_fetch = [&](const bool cycle_exhausted) {
    TestMemory memory;
    memory.words[kPc] = kBltzall;
    auto state = state_at(kPc);
    if (cycle_exhausted) {
      state.retired_cycles = std::numeric_limits<std::uint64_t>::max();
    } else {
      state.retired_cycles = 9U;
      state.next_event_deadline = 9U;
    }
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bltzall(&runtime, kPc, kBltzall,
                                                 &delay_executes, &output) == 0,
          "BLTZALL prefetch gate was accepted");
    expect_reason(output,
                  cycle_exhausted ? PSPRECOMP_COMPILED_EXIT_CYCLE_EXHAUSTED
                                  : PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY,
                  "BLTZALL prefetch gate exit");
    check(delay_executes == 0xfeedfaceU && memory.fetch_count == 0U &&
              same_architectural_state(state, before),
          "BLTZALL prefetch gate fetched or changed state");
  };
  reject_before_fetch(true);
  reject_before_fetch(false);
}

void bgezall_atomic_execution_tests() {
  constexpr std::uint32_t kPc = 0x6200U;
  constexpr std::uint32_t kBgezall = 0x05130004U;
  constexpr std::uint32_t kBltzall = 0x05120004U;
  constexpr std::uint32_t kDelay = 0x241f0002U;
  constexpr std::uint32_t kTarget = kPc + 4U + (4U << 2U);
  constexpr std::uint32_t kLink = kPc + 8U;
  pcpu::InstructionTiming timing;
  PspCompiledExitV1 output{};

  {
    TestMemory memory;
    memory.words[kPc] = kBgezall;
    memory.words[kPc + 4U] = kDelay;
    auto state = state_at(kPc);
    state.write_gpr(8U, 0U);
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bgezall(
                  &runtime, kPc, kBgezall, &delay_executes, &output) != 0,
          "taken BGEZALL was not executed");
    check(delay_executes == 1U && state.pc == kPc + 4U &&
              state.next_pc == kTarget && state.in_delay_slot &&
              state.delay_slot_owner_pc == kPc &&
              state.read_gpr(31U) == kLink && state.retired_cycles == 1U,
          "taken BGEZALL lost its unconditional link or delay frontier");
    check(psprecomp_compiled_begin_instruction(&runtime, kPc + 4U, kDelay,
                                               &output) != 0 &&
              psprecomp_compiled_write_gpr(&runtime, 31U, 2U, &output) != 0 &&
              psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "taken BGEZALL delay did not retire");
    check(state.pc == kTarget && state.next_pc == kTarget + 4U &&
              !state.in_delay_slot && state.read_gpr(31U) == 2U &&
              state.retired_cycles == 2U &&
              output.retired_instructions == 2U && memory.fetch_count == 2U,
          "taken BGEZALL delay did not overwrite its unconditional link");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kBgezall;
    memory.words[kPc + 4U] = 0x241f0003U;
    auto state = state_at(kPc);
    state.write_gpr(8U, 0xffffffffU);
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bgezall(
                  &runtime, kPc, kBgezall, &delay_executes, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "untaken BGEZALL was not atomically annulled");
    check(delay_executes == 0U && state.pc == kPc + 8U &&
              state.next_pc == kPc + 12U && !state.in_delay_slot &&
              state.delay_slot_owner_pc == 0U &&
              state.read_gpr(31U) == kLink && state.retired_cycles == 1U &&
              output.retired_instructions == 1U && memory.fetch_count == 1U,
          "untaken BGEZALL fetched its annulled delay or lost its link");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kBltzall;
    auto state = state_at(kPc);
    state.write_gpr(8U, 0U);
    state.write_gpr(31U, 0x12345678U);
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bgezall(
                  &runtime, kPc, kBltzall, &delay_executes, &output) == 0,
          "BGEZALL helper admitted BLTZALL");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong-family BGEZALL helper exit");
    check(delay_executes == 0xfeedfaceU && memory.fetch_count == 1U &&
              same_architectural_state(state, before),
          "wrong-family BGEZALL helper exposed an effect");
  }

  {
    TestMemory memory;
    memory.words[kPc] = kBgezall ^ 1U;
    auto state = state_at(kPc);
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = 0xfeedfaceU;
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_bgezall(
                  &runtime, kPc, kBgezall, &delay_executes, &output) == 0,
          "mutated BGEZALL content was admitted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                  "mutated BGEZALL content exit");
    check(delay_executes == 0xfeedfaceU && memory.fetch_count == 1U &&
              same_architectural_state(state, before),
          "mutated BGEZALL content exposed an effect");
  }
}

void fetch_precedes_decode_and_gate() {
  constexpr std::uint32_t kAddiu = 0x24020007U;
  constexpr std::uint32_t kUnknown = 0xffffffffU;
  // CACHE has an interpreter-only pre-effect ordering boundary pending
  // HW-CACHE-001/-002. Compiled entry must deopt/replay it, not retire its
  // linear metadata row without the barrier.
  constexpr std::uint32_t kCacheRequiresReplay = 0xbc080000U;
  constexpr std::uint32_t kMfc0CountRequiresReplay = 0x40024800U;
  constexpr std::uint32_t kMtc0CountRequiresReplay = 0x40824800U;
  constexpr std::uint32_t kMtc0CompareRequiresReplay = 0x40825800U;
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
              psprecomp_compiled_begin_instruction(&runtime, state.pc, word,
                                                   &output) == 0,
          label + " was admitted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  label + " exit");
    check(memory.fetch_count == 1U && output.raw_word == word &&
              output.expected_word == word &&
              same_architectural_state(state, before),
          label + " did not reject after one authoritative fetch");
  };

  reject_equal_after_fetch(kUnknown, "unknown instruction");
  reject_equal_after_fetch(kCacheRequiresReplay,
                           "CACHE requiring interpreter replay");
  reject_equal_after_fetch(kMfc0CountRequiresReplay,
                           "mfc0_count requiring interpreter replay");
  reject_equal_after_fetch(kMtc0CountRequiresReplay,
                           "mtc0_count requiring interpreter replay");
  reject_equal_after_fetch(kMtc0CompareRequiresReplay,
                           "mtc0_compare requiring interpreter replay");
  reject_equal_after_fetch(0x4082c800U,
                           "mtc0_ebase requiring interpreter replay");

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

  // A capability may decline this optimization and preserve the generic
  // load; a claimed-but-rejected authority is instead terminal before a GPR
  // or generic-memory effect.
  auto rejected = state_at(0x6a80U);
  rejected.write_gpr(1U, UINT32_C(0x2000));
  const auto rejected_before = rejected;
  TestMemory rejected_memory;
  rejected_memory.dispatch_enabled = true;
  rejected_memory.reject_load_lease_acquire = true;
  rejected_memory.words[rejected.pc] = kLw;
  rejected_memory.words[UINT32_C(0x2004)] = kData;
  PspCompiledRuntime rejected_runtime(rejected, rejected_memory, timing, 1U);
  block = block_for(rejected);
  check(psprecomp_compiled_enter(&rejected_runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &rejected_runtime, rejected.pc, kLw, &output) != 0 &&
            psprecomp_compiled_load_word_and_retire(
                &rejected_runtime, UINT32_C(0x2004), &output) == 0,
        "rejected load authority reached a generic load");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH,
                "rejected cached-load authority exit");
  check(same_architectural_state(rejected, rejected_before) &&
            rejected_memory.load_count == 0U &&
            rejected_memory.load_lease_acquire_count == 1U,
        "rejected cached-load authority changed architectural state");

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

void exact_main_lw_sw_atomic_tests() {
  constexpr std::uint32_t kLwNegative =
      UINT32_C(0x8c22fffc);  // lw v0,-4(at)
  constexpr std::uint32_t kSwAlias =
      UINT32_C(0xac21fffc);  // sw at,-4(at)
  constexpr std::uint32_t kAddiu =
      UINT32_C(0x24020007);  // addiu v0,zero,7
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  {
    auto expected = state_at(UINT32_C(0x6d00));
    expected.write_gpr(1U, UINT32_C(0x2008));
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = kLwNegative;
    expected_memory.words[UINT32_C(0x2004)] = UINT32_C(0x89abcdef);
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "exact Main LW interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(UINT32_C(0x6d00));
    compiled.write_gpr(1U, UINT32_C(0x2008));
    TestMemory memory;
    memory.words[compiled.pc] = kLwNegative;
    memory.words[UINT32_C(0x2004)] = UINT32_C(0x89abcdef);
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lw(
                  &runtime, compiled.pc, kLwNegative, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main LW did not derive, load, and retire atomically");
    check(same_architectural_state(compiled, expected) &&
              memory.fetch_count == 1U && memory.load_count == 1U &&
              memory.store_count == 0U &&
              compiled.read_gpr(2U) == UINT32_C(0x89abcdef) &&
              output.retired_instructions == 1U,
          "exact Main LW diverged from interpreter or access counts");
  }

  {
    auto expected = state_at(UINT32_C(0x6e00));
    expected.write_gpr(1U, UINT32_C(0x3008));
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = kSwAlias;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "exact Main SW interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(UINT32_C(0x6e00));
    compiled.write_gpr(1U, UINT32_C(0x3008));
    TestMemory memory;
    memory.words[compiled.pc] = kSwAlias;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_sw(
                  &runtime, compiled.pc, kSwAlias, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main SW did not derive, store, and retire atomically");
    check(same_architectural_state(compiled, expected) &&
              memory.fetch_count == 1U && memory.load_count == 0U &&
              memory.store_count == 1U &&
              memory.words[UINT32_C(0x3004)] == UINT32_C(0x3008) &&
              memory.last_store_size == 4U &&
              output.retired_instructions == 1U,
          "exact Main SW lost rs==rt source-before-store semantics");
  }

  for (const bool lw_helper : {false, true}) {
    auto state = state_at(lw_helper ? UINT32_C(0x6f00)
                                    : UINT32_C(0x7000));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[state.pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "wrong-opcode exact memory setup did not enter");
    const auto accepted =
        lw_helper ? psprecomp_compiled_execute_main_lw(
                        &runtime, state.pc, kAddiu, &output)
                  : psprecomp_compiled_execute_main_sw(
                        &runtime, state.pc, kAddiu, &output);
    check(accepted == 0,
          "wrong opcode was accepted by an exact Main memory helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong exact Main memory opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U &&
              !memory.capture_pending && memory.load_count == 0U &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "wrong exact Main memory opcode retained staged or dispatch "
          "authority");
  }

  for (const bool lw_helper : {false, true}) {
    const auto pc =
        lw_helper ? UINT32_C(0x7040) : UINT32_C(0x7060);
    const auto expected_word = lw_helper ? kLwNegative : kSwAlias;
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "mutated exact memory setup did not enter");
    const auto accepted =
        lw_helper ? psprecomp_compiled_execute_main_lw(
                        &runtime, pc, expected_word, &output)
                  : psprecomp_compiled_execute_main_sw(
                        &runtime, pc, expected_word, &output);
    check(accepted == 0,
          "mutated exact Main memory instruction was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                  "mutated exact Main memory content exit");
    check(same_architectural_state(state, before) &&
              output.raw_word == kAddiu &&
              output.expected_word == expected_word &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U &&
              memory.capture_pending && memory.load_count == 0U &&
              memory.store_count == 0U &&
              !runtime.quiescent_for_handoff(),
          "mutated exact Main memory content lost replay authority or "
          "exposed effects");
  }

  for (const bool lw_helper : {false, true}) {
    constexpr std::uint32_t kSync = UINT32_C(0x0000000f);
    const auto pc =
        lw_helper ? UINT32_C(0x7070) : UINT32_C(0x7074);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kSync;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "gated exact memory setup did not enter");
    const auto accepted =
        lw_helper ? psprecomp_compiled_execute_main_lw(
                        &runtime, pc, kSync, &output)
                  : psprecomp_compiled_execute_main_sw(
                        &runtime, pc, kSync, &output);
    check(accepted == 0,
          "gated equal-word exact Main memory instruction was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "gated exact Main memory instruction exit");
    check(same_architectural_state(state, before) &&
              output.raw_word == kSync && output.expected_word == kSync &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U &&
              memory.capture_pending && memory.load_count == 0U &&
              memory.store_count == 0U &&
              !runtime.quiescent_for_handoff(),
          "gated exact Main memory instruction lost replay authority or "
          "exposed effects");
  }

  {
    auto state = state_at(UINT32_C(0x7080));
    state.write_gpr(2U, UINT32_C(0x11111111));
    const auto before = state;
    TestMemory memory;
    memory.words[state.pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, state.pc, kAddiu, &output) != 0 &&
              psprecomp_compiled_write_gpr(
                  &runtime, 2U, UINT32_C(0x22222222), &output) != 0 &&
              psprecomp_compiled_execute_main_sw(
                  &runtime, state.pc, kSwAlias, &output) == 0,
          "exact Main SW accepted an already-active instruction");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "active-instruction exact Main SW exit");
    check(same_architectural_state(state, before) &&
              state.read_gpr(2U) == UINT32_C(0x11111111) &&
              memory.fetch_count == 1U && memory.store_count == 0U &&
              runtime.quiescent_for_handoff(),
          "exact Main memory protocol rejection exposed staging or retained "
          "authority");
  }

  for (const bool lw_helper : {false, true}) {
    const auto pc =
        lw_helper ? UINT32_C(0x7100) : UINT32_C(0x7200);
    const auto word =
        lw_helper ? UINT32_C(0x8c220002)   // lw v0,2(at)
                  : UINT32_C(0xac220002);  // sw v0,2(at)
    auto state = state_at(pc);
    state.write_gpr(1U, UINT32_C(0x4000));
    state.write_gpr(2U, UINT32_C(0x11223344));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "captured misaligned exact memory setup did not enter");
    const auto accepted =
        lw_helper ? psprecomp_compiled_execute_main_lw(
                        &runtime, pc, word, &output)
                  : psprecomp_compiled_execute_main_sw(
                        &runtime, pc, word, &output);
    check(accepted == 0,
          "misaligned exact Main memory instruction was accepted");
    expect_reason(
        output,
        lw_helper ? PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT
                  : PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
        "captured misaligned exact Main memory exit");
    check(same_architectural_state(state, before) &&
              output.detail == static_cast<std::uint32_t>(
                                   pcpu::MemoryFaultKind::AddressError) &&
              output.address == UINT32_C(0x4002) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U &&
              memory.capture_pending && memory.load_count == 0U &&
              memory.store_count == 0U &&
              !runtime.quiescent_for_handoff(),
          "captured misaligned exact Main memory fault lost replay authority "
          "or exposed effects");
  }

  {
    constexpr std::uint32_t kMisalignedLh =
        UINT32_C(0x84220001);  // lh v0,1(at)
    auto state = state_at(UINT32_C(0x7220));
    state.write_gpr(1U, UINT32_C(0x4000));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[state.pc] = kMisalignedLh;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lh(
                  &runtime, state.pc, kMisalignedLh, &output) == 0,
          "misaligned exact Main LH was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  "captured misaligned exact Main LH exit");
    check(same_architectural_state(state, before) &&
              output.detail == static_cast<std::uint32_t>(
                                   pcpu::MemoryFaultKind::AddressError) &&
              output.address == UINT32_C(0x4001) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U &&
              memory.capture_pending && memory.load_count == 0U &&
              !runtime.quiescent_for_handoff(),
          "misaligned exact Main LH lost captured-fetch replay authority");
  }

  for (const bool lw_helper : {false, true}) {
    const auto pc =
        lw_helper ? UINT32_C(0x7240) : UINT32_C(0x7260);
    const auto word =
        lw_helper ? UINT32_C(0x8c220000)   // lw v0,0(at)
                  : UINT32_C(0xac220000);  // sw v0,0(at)
    auto state = state_at(pc);
    state.write_gpr(1U, UINT32_C(0x4000));
    state.write_gpr(2U, UINT32_C(0x11223344));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.reject_stores = !lw_helper;
    memory.words[pc] = word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "aligned exact memory fault setup did not enter");
    const auto accepted =
        lw_helper ? psprecomp_compiled_execute_main_lw(
                        &runtime, pc, word, &output)
                  : psprecomp_compiled_execute_main_sw(
                        &runtime, pc, word, &output);
    check(accepted == 0,
          "aligned faulting exact Main memory instruction was accepted");
    expect_reason(
        output,
        lw_helper ? PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT
                  : PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
        "aligned exact Main memory fault exit");
    check(same_architectural_state(state, before) &&
              output.address == UINT32_C(0x4000) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U &&
              !memory.capture_pending &&
              memory.load_count == (lw_helper ? 1U : 0U) &&
              memory.store_count == (lw_helper ? 0U : 1U) &&
              runtime.quiescent_for_handoff(),
          "aligned exact Main memory fault retained replay or exposed "
          "architectural effects");
  }

  {
    auto state = state_at(UINT32_C(0x7300));
    state.core = pcpu::CoreId::MediaEngine;
    const auto before = state;
    TestMemory memory;
    memory.words[state.pc] = kLwNegative;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lw(
                  &runtime, state.pc, kLwNegative, &output) == 0,
          "Media Engine entered the exact Main LW helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                  "exact Main LW profile exit");
    check(same_architectural_state(state, before) &&
              memory.fetch_count == 0U && memory.load_count == 0U &&
              runtime.quiescent_for_handoff(),
          "exact Main memory profile rejection reached memory or retained "
          "authority");
  }
}

void exact_main_lwl_atomic_tests() {
  constexpr std::uint32_t kLwlBase = UINT32_C(0x88220000);
  constexpr std::uint32_t kLwlNegative = UINT32_C(0x8822ffff);
  constexpr std::uint32_t kLwlAlias = UINT32_C(0x88210001);
  constexpr std::uint32_t kLwlZero = UINT32_C(0x88200002);
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  constexpr std::uint32_t kDataAddress = UINT32_C(0x2000);
  constexpr std::uint32_t kData = UINT32_C(0xaabbccdd);
  constexpr std::uint32_t kOldValue = UINT32_C(0x11223344);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  struct MergeCase final {
    std::uint32_t byte_offset;
    std::uint32_t expected_value;
  };
  const std::array<MergeCase, 4U> merge_cases{{
      {0U, UINT32_C(0xdd223344)},
      {1U, UINT32_C(0xccdd3344)},
      {2U, UINT32_C(0xbbccdd44)},
      {3U, kData},
  }};
  for (const auto& test : merge_cases) {
    const auto pc = UINT32_C(0x7400) + test.byte_offset * 4U;
    const auto word = kLwlBase | test.byte_offset;
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[pc] = word;
    expected_memory.words[kDataAddress] = kData;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "LWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[pc] = word;
    memory.words[kDataAddress] = kData;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main LWL did not derive, load, and retire atomically");
    check(same_architectural_state(compiled, expected) &&
              compiled.read_gpr(2U) == test.expected_value &&
              memory.fetch_count == 1U && memory.load_count == 1U &&
              memory.last_load_address == kDataAddress &&
              memory.last_load_size == test.byte_offset + 1U &&
              output.retired_instructions == 1U,
          "exact Main LWL merge or access size diverged from interpreter");
  }

  {
    const auto pc = UINT32_C(0x7420);
    auto expected = state_at(pc);
    expected.write_gpr(1U, 0U);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[pc] = kLwlNegative;
    expected_memory.words[UINT32_C(0xfffffffc)] = kData;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "wrapping LWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, 0U);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[pc] = kLwlNegative;
    memory.words[UINT32_C(0xfffffffc)] = kData;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, kLwlNegative, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "negative-displacement LWL was not executed");
    check(same_architectural_state(compiled, expected) &&
              memory.last_load_address == UINT32_C(0xfffffffc) &&
              memory.last_load_size == 4U,
          "negative-displacement LWL did not wrap its effective address");
  }

  {
    const auto pc = UINT32_C(0x7430);
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[pc] = kLwlAlias;
    expected_memory.words[kDataAddress] = kData;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "rs==rt LWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[pc] = kLwlAlias;
    memory.words[kDataAddress] = kData;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, kLwlAlias, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "rs==rt LWL was not executed");
    check(same_architectural_state(compiled, expected) &&
              memory.last_load_address == kDataAddress &&
              memory.last_load_size == 2U,
          "rs==rt LWL did not capture its source before its destination");
  }

  {
    const auto pc = UINT32_C(0x7440);
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[pc] = kLwlZero;
    expected_memory.words[kDataAddress] = kData;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "zero-destination LWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[pc] = kLwlZero;
    memory.words[kDataAddress] = kData;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, kLwlZero, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "zero-destination LWL was not executed");
    check(same_architectural_state(compiled, expected) &&
              compiled.read_gpr(0U) == 0U && memory.load_count == 1U &&
              memory.last_load_size == 3U,
          "zero-destination LWL skipped its authoritative data access");
  }

  {
    const auto pc = UINT32_C(0x7450);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kLwlBase | 1U;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, kLwlBase | 1U, &output) == 0,
          "faulting LWL was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  "faulting LWL exit");
    check(same_architectural_state(state, before) &&
              output.detail == static_cast<std::uint32_t>(
                                   pcpu::MemoryFaultKind::BusError) &&
              output.address == kDataAddress && memory.load_count == 1U &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U &&
              !memory.capture_pending && runtime.quiescent_for_handoff(),
          "bus-faulted LWL partially committed or retained dispatch state");
  }

  {
    const auto pc = UINT32_C(0x7460);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, kLwlBase, &output) == 0,
          "changed live LWL word was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                  "changed LWL word exit");
    check(same_architectural_state(state, before) &&
              output.raw_word == kAddiu && output.expected_word == kLwlBase &&
              memory.capture_count == 1U && memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U && memory.capture_pending &&
              memory.load_count == 0U && !runtime.quiescent_for_handoff(),
          "changed LWL word lost captured-fetch replay or exposed effects");
  }

  {
    const auto pc = UINT32_C(0x7470);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, kAddiu, &output) == 0,
          "wrong opcode was accepted by the LWL helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong LWL helper opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U && memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U && !memory.capture_pending &&
              memory.load_count == 0U && runtime.quiescent_for_handoff(),
          "wrong LWL helper opcode retained replay or staged effects");
  }

  {
    const auto pc = UINT32_C(0x7480);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kLwlBase;
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, pc, kLwlBase, &output) != 0 &&
              psprecomp_compiled_write_gpr(
                  &runtime, 2U, UINT32_C(0xdeadbeef), &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, kLwlBase, &output) == 0,
          "LWL helper accepted an active instruction");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "active-instruction LWL exit");
    check(same_architectural_state(state, before) && memory.fetch_count == 1U &&
              memory.load_count == 0U && runtime.quiescent_for_handoff(),
          "active-instruction LWL exposed staged architectural state");
  }

  {
    const auto pc = UINT32_C(0x7490);
    auto state = state_at(pc);
    state.core = pcpu::CoreId::MediaEngine;
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kLwlBase;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwl(
                  &runtime, pc, kLwlBase, &output) == 0,
          "Media Engine entered the exact Main LWL helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                  "exact Main LWL profile exit");
    check(same_architectural_state(state, before) && memory.fetch_count == 0U &&
              memory.load_count == 0U && runtime.quiescent_for_handoff(),
          "LWL profile rejection reached memory or retained authority");
  }
}

void exact_main_lwr_atomic_tests() {
  constexpr std::uint32_t kLwrBase = UINT32_C(0x98220000);
  constexpr std::uint32_t kLwrNegative = UINT32_C(0x9822ffff);
  constexpr std::uint32_t kLwrAlias = UINT32_C(0x98210001);
  constexpr std::uint32_t kLwrZero = UINT32_C(0x98200002);
  constexpr std::uint32_t kLwlBase = UINT32_C(0x88220000);
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  constexpr std::uint32_t kDataAddress = UINT32_C(0x2000);
  constexpr std::uint32_t kData = UINT32_C(0xaabbccdd);
  constexpr std::uint32_t kOldValue = UINT32_C(0x11223344);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  // TestMemory::load is keyed on an exact address and simply masks the
  // stored word to the low `size` bytes; it does not model byte-addressed
  // memory. LWL always accesses a word-aligned address, so a single seed
  // at the aligned address was enough. LWR's access address is unaligned,
  // so each unaligned address the test touches must be seeded with the
  // value real little-endian memory would return starting there. With
  // kData == 0xaabbccdd at kDataAddress (bytes dd, cc, bb, aa at offsets
  // 0..3), the real little-endian read starting at kDataAddress + n is
  // exactly `kData >> (n * 8)`, so that shift is used below to keep the
  // fake memory faithful at every unaligned address it seeds.

  struct MergeCase final {
    std::uint32_t byte_offset;
    std::uint32_t expected_value;
  };
  const std::array<MergeCase, 4U> merge_cases{{
      {0U, kData},
      {1U, UINT32_C(0x11aabbcc)},
      {2U, UINT32_C(0x1122aabb)},
      {3U, UINT32_C(0x112233aa)},
  }};
  for (const auto& test : merge_cases) {
    const auto pc = UINT32_C(0x7500) + test.byte_offset * 4U;
    const auto word = kLwrBase | test.byte_offset;
    const auto unaligned_address = kDataAddress + test.byte_offset;
    const auto seed = kData >> (test.byte_offset * 8U);
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[pc] = word;
    expected_memory.words[unaligned_address] = seed;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "LWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);
    check(expected.read_gpr(2U) == test.expected_value,
          "LWR interpreter reference merged an unexpected value");

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[pc] = word;
    memory.words[unaligned_address] = seed;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main LWR did not derive, load, and retire atomically");
    check(same_architectural_state(compiled, expected) &&
              compiled.read_gpr(2U) == test.expected_value &&
              memory.fetch_count == 1U && memory.load_count == 1U &&
              memory.last_load_address == unaligned_address &&
              memory.last_load_size == 4U - test.byte_offset &&
              output.retired_instructions == 1U,
          "exact Main LWR merge or access size diverged from interpreter");
  }

  {
    // Negative displacement wraps the effective address to 0xffffffff,
    // whose low two bits select byte_offset 3 and thus size 1.
    const auto pc = UINT32_C(0x7520);
    constexpr auto kWrapAddress = UINT32_C(0xffffffff);
    constexpr auto kWrapSeed = UINT32_C(0x000000c7);
    auto expected = state_at(pc);
    expected.write_gpr(1U, 0U);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[pc] = kLwrNegative;
    expected_memory.words[kWrapAddress] = kWrapSeed;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "wrapping LWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, 0U);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[pc] = kLwrNegative;
    memory.words[kWrapAddress] = kWrapSeed;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kLwrNegative, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "negative-displacement LWR was not executed");
    check(same_architectural_state(compiled, expected) &&
              memory.last_load_address == kWrapAddress &&
              memory.last_load_size == 1U,
          "negative-displacement LWR did not use its unaligned address");
  }

  {
    // rs == rt: the effective address must be derived from the
    // pre-instruction base value before the destination is overwritten.
    const auto pc = UINT32_C(0x7530);
    const auto unaligned_address = kDataAddress + 1U;
    const auto seed = kData >> 8U;
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[pc] = kLwrAlias;
    expected_memory.words[unaligned_address] = seed;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "rs==rt LWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[pc] = kLwrAlias;
    memory.words[unaligned_address] = seed;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kLwrAlias, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "rs==rt LWR was not executed");
    check(same_architectural_state(compiled, expected) &&
              memory.last_load_address == unaligned_address &&
              memory.last_load_size == 3U,
          "rs==rt LWR did not capture its source before its destination");
  }

  {
    // rt == zero must still perform the authoritative load and retire,
    // without changing GPR zero.
    const auto pc = UINT32_C(0x7540);
    const auto unaligned_address = kDataAddress + 2U;
    const auto seed = kData >> 16U;
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[pc] = kLwrZero;
    expected_memory.words[unaligned_address] = seed;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "zero-destination LWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[pc] = kLwrZero;
    memory.words[unaligned_address] = seed;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kLwrZero, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "zero-destination LWR was not executed");
    check(same_architectural_state(compiled, expected) &&
              compiled.read_gpr(0U) == 0U && memory.load_count == 1U &&
              memory.last_load_size == 2U,
          "zero-destination LWR skipped its authoritative data access");
  }

  {
    const auto pc = UINT32_C(0x7550);
    const auto unaligned_address = kDataAddress + 1U;
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kLwrBase | 1U;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kLwrBase | 1U, &output) == 0,
          "faulting LWR was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT,
                  "faulting LWR exit");
    check(same_architectural_state(state, before) &&
              output.detail == static_cast<std::uint32_t>(
                                   pcpu::MemoryFaultKind::BusError) &&
              output.address == unaligned_address && memory.load_count == 1U &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U &&
              !memory.capture_pending && runtime.quiescent_for_handoff(),
          "bus-faulted LWR partially committed or retained dispatch state");
  }

  {
    const auto pc = UINT32_C(0x7560);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kLwrBase, &output) == 0,
          "changed live LWR word was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                  "changed LWR word exit");
    check(same_architectural_state(state, before) &&
              output.raw_word == kAddiu && output.expected_word == kLwrBase &&
              memory.capture_count == 1U && memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U && memory.capture_pending &&
              memory.load_count == 0U && !runtime.quiescent_for_handoff(),
          "changed LWR word lost captured-fetch replay or exposed effects");
  }

  {
    const auto pc = UINT32_C(0x7570);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kAddiu, &output) == 0,
          "wrong opcode was accepted by the LWR helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong LWR helper opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U && memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U && !memory.capture_pending &&
              memory.load_count == 0U && runtime.quiescent_for_handoff(),
          "wrong LWR helper opcode retained replay or staged effects");
  }

  {
    // The LWL and LWR helpers must not accept each other's opcode, so a
    // canonical LWL word driven through the LWR helper is rejected too.
    const auto pc = UINT32_C(0x7580);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kLwlBase;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kLwlBase, &output) == 0,
          "LWL opcode was accepted by the LWR helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "LWL-through-LWR helper opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U && memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U && !memory.capture_pending &&
              memory.load_count == 0U && runtime.quiescent_for_handoff(),
          "LWL-through-LWR helper opcode retained replay or staged effects");
  }

  {
    const auto pc = UINT32_C(0x7590);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kLwrBase;
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, pc, kLwrBase, &output) != 0 &&
              psprecomp_compiled_write_gpr(
                  &runtime, 2U, UINT32_C(0xdeadbeef), &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kLwrBase, &output) == 0,
          "LWR helper accepted an active instruction");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "active-instruction LWR exit");
    check(same_architectural_state(state, before) && memory.fetch_count == 1U &&
              memory.load_count == 0U && runtime.quiescent_for_handoff(),
          "active-instruction LWR exposed staged architectural state");
  }

  {
    const auto pc = UINT32_C(0x75a0);
    auto state = state_at(pc);
    state.core = pcpu::CoreId::MediaEngine;
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kLwrBase;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwr(
                  &runtime, pc, kLwrBase, &output) == 0,
          "Media Engine entered the exact Main LWR helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                  "exact Main LWR profile exit");
    check(same_architectural_state(state, before) && memory.fetch_count == 0U &&
              memory.load_count == 0U && runtime.quiescent_for_handoff(),
          "LWR profile rejection reached memory or retained authority");
  }
}

void exact_main_swl_swr_atomic_tests() {
  constexpr std::uint32_t kSwlBase = UINT32_C(0xa8220000);
  constexpr std::uint32_t kSwrBase = UINT32_C(0xb8220000);
  constexpr std::uint32_t kSwlNegative = UINT32_C(0xa822ffff);
  constexpr std::uint32_t kSwrNegative = UINT32_C(0xb822ffff);
  constexpr std::uint32_t kSwlAlias = UINT32_C(0xa8210001);
  constexpr std::uint32_t kSwrAlias = UINT32_C(0xb8210001);
  constexpr std::uint32_t kSwlZero = UINT32_C(0xa8200002);
  constexpr std::uint32_t kSwrZero = UINT32_C(0xb8200002);
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  constexpr std::uint32_t kSw = UINT32_C(0xac620000);  // sw v0, 0(v1)
  constexpr std::uint32_t kDataAddress = UINT32_C(0x2000);
  constexpr std::uint32_t kOldValue = UINT32_C(0x11223344);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  // 1a. All four SWL byte offsets. The access address is always the
  // containing word (address & ~3), the size is byte_offset + 1, and the
  // stored value is the source shifted right by (3 - byte_offset) * 8,
  // unmasked. Expected values are hand-derived from kOldValue's bytes so
  // this does not simply re-run production's own shift formula.
  struct SwlCase final {
    std::uint32_t byte_offset;
    std::uint32_t expected_value;
  };
  const std::array<SwlCase, 4U> swl_cases{{
      {0U, UINT32_C(0x00000011)},
      {1U, UINT32_C(0x00001122)},
      {2U, UINT32_C(0x00112233)},
      {3U, kOldValue},
  }};
  for (const auto& test : swl_cases) {
    const auto pc = UINT32_C(0x7600) + test.byte_offset * 4U;
    const auto word = kSwlBase | test.byte_offset;
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[pc] = word;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "SWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);
    check(expected_memory.last_store_address == kDataAddress &&
              expected_memory.last_store_size == test.byte_offset + 1U &&
              expected_memory.last_store_value == test.expected_value,
          "SWL interpreter reference stored an unexpected access");

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[pc] = word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main SWL did not derive, store, and retire atomically");
    check(same_architectural_state(compiled, expected) &&
              memory.fetch_count == 1U && memory.store_count == 1U &&
              memory.last_store_address == kDataAddress &&
              memory.last_store_size == test.byte_offset + 1U &&
              memory.last_store_value == test.expected_value &&
              output.retired_instructions == 1U,
          "exact Main SWL access or value diverged from interpreter");
  }

  // 1b. All four SWR byte offsets. The access address is the unaligned
  // address itself, the size is 4 - byte_offset, and the stored value is
  // the full, unshifted source (SWR's shift is always 0).
  const std::array<std::uint32_t, 4U> swr_offsets{{0U, 1U, 2U, 3U}};
  for (const auto byte_offset : swr_offsets) {
    const auto pc = UINT32_C(0x7620) + byte_offset * 4U;
    const auto word = kSwrBase | byte_offset;
    const auto access_address = kDataAddress + byte_offset;
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[pc] = word;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "SWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);
    check(expected_memory.last_store_address == access_address &&
              expected_memory.last_store_size == 4U - byte_offset &&
              expected_memory.last_store_value == kOldValue,
          "SWR interpreter reference stored an unexpected access");

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[pc] = word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main SWR did not derive, store, and retire atomically");
    check(same_architectural_state(compiled, expected) &&
              memory.fetch_count == 1U && memory.store_count == 1U &&
              memory.last_store_address == access_address &&
              memory.last_store_size == 4U - byte_offset &&
              memory.last_store_value == kOldValue &&
              output.retired_instructions == 1U,
          "exact Main SWR access or value diverged from interpreter");
  }

  {
    // 2a. Negative-displacement SWL wraps its effective address; byte
    // offset 3 selects size 4 and no shift, so the unmasked source is
    // stored whole at the word containing 0xffffffff.
    const auto pc = UINT32_C(0x7640);
    auto expected = state_at(pc);
    expected.write_gpr(1U, 0U);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[pc] = kSwlNegative;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "wrapping SWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, 0U);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[pc] = kSwlNegative;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kSwlNegative, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "negative-displacement SWL was not executed");
    check(same_architectural_state(compiled, expected) &&
              memory.last_store_address == UINT32_C(0xfffffffc) &&
              memory.last_store_size == 4U &&
              memory.last_store_value == kOldValue,
          "negative-displacement SWL did not wrap its effective address");
  }

  {
    // 2b. Negative-displacement SWR: byte offset 3 selects size 1 at the
    // unaligned wrapped address itself.
    const auto pc = UINT32_C(0x7650);
    auto expected = state_at(pc);
    expected.write_gpr(1U, 0U);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[pc] = kSwrNegative;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "wrapping SWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, 0U);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[pc] = kSwrNegative;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kSwrNegative, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "negative-displacement SWR was not executed");
    check(same_architectural_state(compiled, expected) &&
              memory.last_store_address == UINT32_C(0xffffffff) &&
              memory.last_store_size == 1U &&
              memory.last_store_value == kOldValue,
          "negative-displacement SWR did not use its unaligned address");
  }

  {
    // 3a. rs == rt SWL. A store has no write-back, so this proves the
    // helper reads the shared base/source register exactly once and
    // derives both the address and the value from that one value.
    const auto pc = UINT32_C(0x7660);
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[pc] = kSwlAlias;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "rs==rt SWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[pc] = kSwlAlias;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kSwlAlias, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "rs==rt SWL was not executed");
    check(same_architectural_state(compiled, expected) &&
              memory.last_store_address == kDataAddress &&
              memory.last_store_size == 2U &&
              memory.last_store_value == (kDataAddress >> 16U),
          "rs==rt SWL did not use its pre-instruction source value");
  }

  {
    // 3b. rs == rt SWR.
    const auto pc = UINT32_C(0x7670);
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[pc] = kSwrAlias;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "rs==rt SWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[pc] = kSwrAlias;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kSwrAlias, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "rs==rt SWR was not executed");
    check(same_architectural_state(compiled, expected) &&
              memory.last_store_address == kDataAddress + 1U &&
              memory.last_store_size == 3U &&
              memory.last_store_value == kDataAddress,
          "rs==rt SWR did not use its pre-instruction source value");
  }

  {
    // 4a. rt == zero SWL: GPR zero reads as 0, so the stored value must be
    // 0 >> shift == 0, but the store must still occur at the derived
    // address and size.
    const auto pc = UINT32_C(0x7680);
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[pc] = kSwlZero;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "rt==zero SWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[pc] = kSwlZero;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kSwlZero, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "rt==zero SWL was not executed");
    check(same_architectural_state(compiled, expected) &&
              compiled.read_gpr(0U) == 0U && memory.store_count == 1U &&
              memory.last_store_address == kDataAddress &&
              memory.last_store_size == 3U && memory.last_store_value == 0U,
          "rt==zero SWL skipped its authoritative store or stored garbage");
  }

  {
    // 4b. rt == zero SWR.
    const auto pc = UINT32_C(0x7690);
    auto expected = state_at(pc);
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[pc] = kSwrZero;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "rt==zero SWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[pc] = kSwrZero;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kSwrZero, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "rt==zero SWR was not executed");
    check(same_architectural_state(compiled, expected) &&
              compiled.read_gpr(0U) == 0U && memory.store_count == 1U &&
              memory.last_store_address == kDataAddress + 2U &&
              memory.last_store_size == 2U && memory.last_store_value == 0U,
          "rt==zero SWR skipped its authoritative store or stored garbage");
  }

  {
    // 5a. Store-fault atomicity for SWL: Memory rejects the store, so no
    // architectural state may change and the captured fetch must be
    // abandoned with dispatch released.
    const auto pc = UINT32_C(0x76a0);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.reject_stores = true;
    memory.words[pc] = kSwlBase | 1U;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kSwlBase | 1U, &output) == 0,
          "faulting SWL was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                  "faulting SWL exit");
    check(same_architectural_state(state, before) &&
              output.detail == static_cast<std::uint32_t>(
                                   pcpu::MemoryFaultKind::AddressError) &&
              output.address == kDataAddress && memory.store_count == 1U &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U &&
              !memory.capture_pending && runtime.quiescent_for_handoff(),
          "faulted SWL partially committed or retained dispatch state");
  }

  {
    // 5b. Store-fault atomicity for SWR.
    const auto pc = UINT32_C(0x76b0);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.reject_stores = true;
    memory.words[pc] = kSwrBase | 1U;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kSwrBase | 1U, &output) == 0,
          "faulting SWR was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                  "faulting SWR exit");
    check(same_architectural_state(state, before) &&
              output.detail == static_cast<std::uint32_t>(
                                   pcpu::MemoryFaultKind::AddressError) &&
              output.address == kDataAddress + 1U &&
              memory.store_count == 1U && memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U &&
              !memory.capture_pending && runtime.quiescent_for_handoff(),
          "faulted SWR partially committed or retained dispatch state");
  }

  {
    // 6a. Content mismatch for SWL: the captured fetch replay must be
    // preserved and no store performed.
    const auto pc = UINT32_C(0x76c0);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kSwlBase, &output) == 0,
          "changed live SWL word was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                  "changed SWL word exit");
    check(same_architectural_state(state, before) &&
              output.raw_word == kAddiu && output.expected_word == kSwlBase &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U && memory.capture_pending &&
              memory.store_count == 0U && !runtime.quiescent_for_handoff(),
          "changed SWL word lost captured-fetch replay or exposed effects");
  }

  {
    // 6b. Content mismatch for SWR.
    const auto pc = UINT32_C(0x76d0);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kSwrBase, &output) == 0,
          "changed live SWR word was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                  "changed SWR word exit");
    check(same_architectural_state(state, before) &&
              output.raw_word == kAddiu && output.expected_word == kSwrBase &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U && memory.capture_pending &&
              memory.store_count == 0U && !runtime.quiescent_for_handoff(),
          "changed SWR word lost captured-fetch replay or exposed effects");
  }

  {
    // 7a. Wrong opcode: the SWL helper must reject a non-SWL instruction.
    const auto pc = UINT32_C(0x76e0);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kAddiu, &output) == 0,
          "wrong opcode was accepted by the SWL helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong SWL helper opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U && !memory.capture_pending &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "wrong SWL helper opcode retained replay or staged effects");
  }

  {
    // 7b. Wrong opcode: the SWR helper must reject a non-SWR instruction.
    const auto pc = UINT32_C(0x76f0);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kAddiu, &output) == 0,
          "wrong opcode was accepted by the SWR helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong SWR helper opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U && !memory.capture_pending &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "wrong SWR helper opcode retained replay or staged effects");
  }

  {
    // 7c. The SWL and SWR helpers must not accept each other's opcode: a
    // canonical SWR word driven through the SWL helper is rejected too.
    const auto pc = UINT32_C(0x7700);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kSwrBase;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kSwrBase, &output) == 0,
          "SWR opcode was accepted by the SWL helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "SWR-through-SWL helper opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U && !memory.capture_pending &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "SWR-through-SWL helper opcode retained replay or staged effects");
  }

  {
    // 7d. Symmetric case: a canonical SWL word driven through the SWR
    // helper is rejected too.
    const auto pc = UINT32_C(0x7710);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kSwlBase;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kSwlBase, &output) == 0,
          "SWL opcode was accepted by the SWR helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "SWL-through-SWR helper opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U && !memory.capture_pending &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "SWL-through-SWR helper opcode retained replay or staged effects");
  }

  {
    // 8a. Active-instruction misuse for SWL.
    const auto pc = UINT32_C(0x7720);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kSwlBase;
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, pc, kSwlBase, &output) != 0 &&
              psprecomp_compiled_write_gpr(
                  &runtime, 2U, UINT32_C(0xdeadbeef), &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kSwlBase, &output) == 0,
          "SWL helper accepted an active instruction");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "active-instruction SWL exit");
    check(same_architectural_state(state, before) && memory.fetch_count == 1U &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "active-instruction SWL exposed staged architectural state");
  }

  {
    // 8b. Active-instruction misuse for SWR.
    const auto pc = UINT32_C(0x7730);
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_gpr(2U, kOldValue);
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kSwrBase;
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, pc, kSwrBase, &output) != 0 &&
              psprecomp_compiled_write_gpr(
                  &runtime, 2U, UINT32_C(0xdeadbeef), &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kSwrBase, &output) == 0,
          "SWR helper accepted an active instruction");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "active-instruction SWR exit");
    check(same_architectural_state(state, before) && memory.fetch_count == 1U &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "active-instruction SWR exposed staged architectural state");
  }

  {
    // 8c. Media Engine must not enter the exact Main SWL helper.
    const auto pc = UINT32_C(0x7740);
    auto state = state_at(pc);
    state.core = pcpu::CoreId::MediaEngine;
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kSwlBase;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swl(
                  &runtime, pc, kSwlBase, &output) == 0,
          "Media Engine entered the exact Main SWL helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                  "exact Main SWL profile exit");
    check(same_architectural_state(state, before) && memory.fetch_count == 0U &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "SWL profile rejection reached memory or retained authority");
  }

  {
    // 8d. Media Engine must not enter the exact Main SWR helper.
    const auto pc = UINT32_C(0x7750);
    auto state = state_at(pc);
    state.core = pcpu::CoreId::MediaEngine;
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kSwrBase;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swr(
                  &runtime, pc, kSwrBase, &output) == 0,
          "Media Engine entered the exact Main SWR helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                  "exact Main SWR profile exit");
    check(same_architectural_state(state, before) && memory.fetch_count == 0U &&
              memory.store_count == 0U && runtime.quiescent_for_handoff(),
          "SWR profile rejection reached memory or retained authority");
  }

  {
    // 9a. Regression guard: a genuinely misaligned SW must still produce
    // the architectural store address error through
    // psprecomp_compiled_store, unaffected by the ExactPartial contract
    // added for SWL/SWR.
    const auto pc = UINT32_C(0x7760);
    auto state = state_at(pc);
    const auto before_gpr = state.gpr;
    TestMemory memory;
    memory.words[pc] = kSw;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(&runtime, pc, kSw,
                                                   &output) != 0 &&
              psprecomp_compiled_store(&runtime, UINT32_C(0x8001),
                                       UINT32_C(0xabcdef01), 4U,
                                       &output) == 0,
          "misaligned aligned-scalar store reached Memory");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                  "misaligned aligned-scalar store exit");
    check(state.pc == pc && state.retired_cycles == 0U &&
              state.gpr == before_gpr && memory.store_count == 0U,
          "misaligned aligned-scalar store exposed partial effects");
  }

  {
    // 9b. Regression guard: width 3 through the public aligned-scalar
    // entry point psprecomp_compiled_store must still be rejected
    // PROTOCOL_VIOLATION; only the ExactPartial contract used internally
    // by SWL/SWR admits that width.
    const auto pc = UINT32_C(0x7770);
    auto state = state_at(pc);
    const auto before_gpr = state.gpr;
    TestMemory memory;
    memory.words[pc] = kSw;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(&runtime, pc, kSw,
                                                   &output) != 0 &&
              psprecomp_compiled_store(&runtime, UINT32_C(0x8000), 1U, 3U,
                                       &output) == 0,
          "aligned-scalar entry point accepted width 3");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "aligned-scalar width-3 exit");
    check(state.pc == pc && state.retired_cycles == 0U &&
              state.gpr == before_gpr && memory.store_count == 0U,
          "aligned-scalar width-3 rejection changed state");
  }
}

void exact_main_cop1_memory_atomic_tests() {
  // lwc1 $f2, 0(at) / swc1 $f3, 0(at) / lwc1 $f0, 0(at) / lwc1 $f2, 2(at)
  constexpr std::uint32_t kLwc1 = UINT32_C(0xc4220000);
  constexpr std::uint32_t kSwc1 = UINT32_C(0xe4230000);
  constexpr std::uint32_t kLwc1Fpr0 = UINT32_C(0xc4200000);
  constexpr std::uint32_t kLwc1Misaligned = UINT32_C(0xc4220002);
  constexpr std::uint32_t kSwc1Misaligned = UINT32_C(0xe4230002);
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  constexpr std::uint32_t kCoprocessor1Usable = UINT32_C(1) << 29U;
  constexpr std::uint32_t kDataAddress = UINT32_C(0x2000);
  // A signaling-NaN payload with the sign bit set. Any host floating-point
  // round trip would quiet or renormalize this; an uninterpreted 32-bit copy
  // preserves it exactly.
  constexpr std::uint32_t kNanPayload = UINT32_C(0xff800001);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  // 1. LWC1 transfers the raw word into the destination FPR and matches the
  // interpreter exactly, including the NaN payload.
  {
    auto expected = state_at(UINT32_C(0x9100));
    expected.cop0.status |= kCoprocessor1Usable;
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = kLwc1;
    expected_memory.words[kDataAddress] = kNanPayload;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "exact Main LWC1 interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);
    check(expected.read_fpr(2U) == kNanPayload,
          "LWC1 interpreter reference did not preserve the raw payload");

    auto compiled = state_at(UINT32_C(0x9100));
    compiled.cop0.status |= kCoprocessor1Usable;
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[compiled.pc] = kLwc1;
    memory.words[kDataAddress] = kNanPayload;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwc1(
                  &runtime, compiled.pc, kLwc1, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main LWC1 did not derive, load, and retire atomically");
    check(same_architectural_state(compiled, expected) &&
              compiled.read_fpr(2U) == kNanPayload &&
              memory.fetch_count == 1U && memory.load_count == 1U &&
              memory.store_count == 0U && output.retired_instructions == 1U,
          "exact Main LWC1 diverged from interpreter or access counts");
  }

  // 2. FPR 0 is an ordinary destination. A commit loop copied from the GPR
  // path would skip index 0 and silently drop this transfer.
  {
    auto expected = state_at(UINT32_C(0x9200));
    expected.cop0.status |= kCoprocessor1Usable;
    expected.write_gpr(1U, kDataAddress);
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = kLwc1Fpr0;
    expected_memory.words[kDataAddress] = kNanPayload;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired &&
              expected.read_fpr(0U) == kNanPayload,
          "LWC1 FPR-zero interpreter reference did not write index 0");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(UINT32_C(0x9200));
    compiled.cop0.status |= kCoprocessor1Usable;
    compiled.write_gpr(1U, kDataAddress);
    TestMemory memory;
    memory.words[compiled.pc] = kLwc1Fpr0;
    memory.words[kDataAddress] = kNanPayload;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_lwc1(
                  &runtime, compiled.pc, kLwc1Fpr0, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main LWC1 into FPR 0 did not retire");
    check(same_architectural_state(compiled, expected) &&
              compiled.read_fpr(0U) == kNanPayload,
          "exact Main LWC1 treated FPR 0 as a hardwired-zero register");
  }

  // 3. SWC1 stores the raw source FPR as one naturally aligned scalar word.
  {
    auto expected = state_at(UINT32_C(0x9300));
    expected.cop0.status |= kCoprocessor1Usable;
    expected.write_gpr(1U, kDataAddress);
    expected.write_fpr(3U, kNanPayload);
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = kSwc1;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "exact Main SWC1 interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(UINT32_C(0x9300));
    compiled.cop0.status |= kCoprocessor1Usable;
    compiled.write_gpr(1U, kDataAddress);
    compiled.write_fpr(3U, kNanPayload);
    TestMemory memory;
    memory.words[compiled.pc] = kSwc1;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_swc1(
                  &runtime, compiled.pc, kSwc1, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main SWC1 did not derive, store, and retire atomically");
    check(same_architectural_state(compiled, expected) &&
              memory.words[kDataAddress] == kNanPayload &&
              memory.last_store_size == 4U && memory.store_count == 1U &&
              memory.load_count == 0U && output.retired_instructions == 1U,
          "exact Main SWC1 diverged from interpreter or store contract");
  }

  // 4. Status.CU1 clear is a distinct terminal exit carrying the coprocessor
  // number, taken before any address or transfer effect.
  for (const bool load : {true, false}) {
    const auto pc = load ? UINT32_C(0x9400) : UINT32_C(0x9500);
    const auto word = load ? kLwc1 : kSwc1;
    auto state = state_at(pc);
    state.write_gpr(1U, kDataAddress);
    state.write_fpr(3U, kNanPayload);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = word;
    memory.words[kDataAddress] = UINT32_C(0x5a5a5a5a);
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "COP1-disabled setup did not enter");
    const auto accepted =
        load ? psprecomp_compiled_execute_main_lwc1(&runtime, pc, word,
                                                    &output)
             : psprecomp_compiled_execute_main_swc1(&runtime, pc, word,
                                                    &output);
    check(accepted == 0, "disabled COP1 was accepted by an exact helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE,
                  std::string("disabled COP1 exit reason for ") +
                      (load ? "LWC1" : "SWC1") + ": got reason " +
                      std::to_string(output.reason) + " detail " +
                      std::to_string(output.detail));
    check(output.detail == 1U,
          "disabled COP1 exit did not report coprocessor 1 as Cause.CE");
    check(same_architectural_state(state, before) &&
              memory.load_count == 0U && memory.store_count == 0U &&
              memory.words[kDataAddress] == UINT32_C(0x5a5a5a5a) &&
              !memory.capture_pending && runtime.quiescent_for_handoff(),
          "disabled COP1 rejection left an effect or staged authority");
  }

  // 5. A misaligned effective address faults before the transfer and leaves
  // the FPR and memory unchanged.
  for (const bool load : {true, false}) {
    const auto pc = load ? UINT32_C(0x9600) : UINT32_C(0x9700);
    const auto word = load ? kLwc1Misaligned : kSwc1Misaligned;
    auto state = state_at(pc);
    state.cop0.status |= kCoprocessor1Usable;
    state.write_gpr(1U, kDataAddress);
    state.write_fpr(2U, UINT32_C(0xdeadbeef));
    state.write_fpr(3U, kNanPayload);
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = word;
    memory.words[kDataAddress] = UINT32_C(0x5a5a5a5a);
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "misaligned COP1 setup did not enter");
    const auto accepted =
        load ? psprecomp_compiled_execute_main_lwc1(&runtime, pc, word,
                                                    &output)
             : psprecomp_compiled_execute_main_swc1(&runtime, pc, word,
                                                    &output);
    check(accepted == 0, "misaligned COP1 access was accepted");
    expect_reason(output,
                  load ? PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT
                       : PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                  "misaligned COP1 access exit reason");
    check(same_architectural_state(state, before) &&
              memory.load_count == 0U && memory.store_count == 0U &&
              memory.words[kDataAddress] == UINT32_C(0x5a5a5a5a),
          "misaligned COP1 access changed the FPR or memory");
  }

  // 6. Invoking a COP1 helper for another opcode stays a protocol rejection,
  // distinct from the coprocessor-unusable exit above.
  for (const bool load : {true, false}) {
    const auto pc = load ? UINT32_C(0x9800) : UINT32_C(0x9900);
    auto state = state_at(pc);
    state.cop0.status |= kCoprocessor1Usable;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "wrong-opcode COP1 setup did not enter");
    const auto accepted =
        load ? psprecomp_compiled_execute_main_lwc1(&runtime, pc, kAddiu,
                                                    &output)
             : psprecomp_compiled_execute_main_swc1(&runtime, pc, kAddiu,
                                                    &output);
    check(accepted == 0, "wrong opcode was accepted by a COP1 helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong COP1 opcode exit");
    check(same_architectural_state(state, before) &&
              runtime.quiescent_for_handoff(),
          "wrong COP1 opcode retained staged or dispatch authority");
  }
}

void exact_main_cop1_transport_atomic_tests() {
  // Encodings derive from the pinned ISA base words: MFC1 0x44000000,
  // MTC1 0x44800000, CFC1 0x44400000, CTC1 0x44C00000 with the FCR number in
  // the fs field, and MOV.S 0x46000006. rt occupies bits 20:16, fs bits 15:11,
  // fd bits 10:6.
  constexpr std::uint32_t kMfc1 = UINT32_C(0x44021800);      // mfc1 v0,$f3
  constexpr std::uint32_t kMfc1ToZero = UINT32_C(0x44001800);  // mfc1 zero,$f3
  constexpr std::uint32_t kMtc1 = UINT32_C(0x44822800);       // mtc1 v0,$f5
  constexpr std::uint32_t kMtc1ToFpr0 = UINT32_C(0x44820000);  // mtc1 v0,$f0
  constexpr std::uint32_t kMovS = UINT32_C(0x46001906);       // mov.s $f4,$f3
  constexpr std::uint32_t kCfc1Fcr31 = UINT32_C(0x4442f800);  // cfc1 v0,$31
  constexpr std::uint32_t kCfc1Fcr0 = UINT32_C(0x44420000);   // cfc1 v0,$0
  constexpr std::uint32_t kCfc1Fcr25 = UINT32_C(0x4442c800);  // cfc1 v0,$25
  constexpr std::uint32_t kCtc1Fcr0 = UINT32_C(0x44c20000);   // ctc1 v0,$0
  // Scalar-COP1 encodings: rt occupies bits 20:16 (ft for three-operand
  // rows), fs bits 15:11, fd bits 10:6, funct in bits 5:0 of the COP1 fmt
  // word; CVT.S.W carries fmt=W (20) instead of fmt=S (16).
  constexpr std::uint32_t kAbsS = UINT32_C(0x46001905);       // abs.s $f4,$f3
  constexpr std::uint32_t kNegS = UINT32_C(0x46001907);       // neg.s $f4,$f3
  constexpr std::uint32_t kSqrtS = UINT32_C(0x46001904);      // sqrt.s $f4,$f3
  constexpr std::uint32_t kAddS = UINT32_C(0x46051980);       // add.s $f6,$f3,$f5
  constexpr std::uint32_t kSubS = UINT32_C(0x46051981);       // sub.s $f6,$f3,$f5
  constexpr std::uint32_t kMulS = UINT32_C(0x46051982);       // mul.s $f6,$f3,$f5
  constexpr std::uint32_t kDivS = UINT32_C(0x46051983);       // div.s $f6,$f3,$f5
  constexpr std::uint32_t kCEqS = UINT32_C(0x46051832);       // c.eq.s $f3,$f5
  constexpr std::uint32_t kCLtS = UINT32_C(0x4605183c);       // c.lt.s $f3,$f5
  constexpr std::uint32_t kCLeS = UINT32_C(0x4605183e);       // c.le.s $f3,$f5
  constexpr std::uint32_t kCNgtS = UINT32_C(0x4605183f);      // c.ngt.s $f3,$f5
  constexpr std::uint32_t kTruncWS = UINT32_C(0x4600198d);    // trunc.w.s $f6,$f3
  constexpr std::uint32_t kCvtWS = UINT32_C(0x460019a4);      // cvt.w.s $f6,$f3
  constexpr std::uint32_t kCvtSW = UINT32_C(0x468019a0);      // cvt.s.w $f6,$f3
  constexpr std::uint32_t kCtc1Fcr31 = UINT32_C(0x44c2f800);  // ctc1 v0,$31
  // CTC1 to FCR31 is now interpreter-executable (gated fail-closed only on a
  // write that would enable a floating-point exception), so it no longer
  // demonstrates "the shared execution gate refuses a recognition-only row
  // before this helper's membership list is consulted" -- it now reaches
  // this helper's own admitted-list rejection instead (case 4 below uses a
  // genuinely still-recognition-only COP0 control write, CTC0, for that
  // property).
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  constexpr std::uint32_t kCoprocessor1Usable = UINT32_C(1) << 29U;
  constexpr std::uint32_t kNanPayload = UINT32_C(0xff800001);
  constexpr std::uint32_t kFcr31Value = UINT32_C(0x0100000c);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  // 1. Every admitted transport row matches the interpreter exactly, including
  // raw NaN payloads, which no host floating-point round trip would survive.
  struct TransportCase final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* name;
  };
  const TransportCase cases[] = {
      {UINT32_C(0xa100), kMfc1, "MFC1"},
      {UINT32_C(0xa200), kMfc1ToZero, "MFC1 to GPR 0"},
      {UINT32_C(0xa300), kMtc1, "MTC1"},
      {UINT32_C(0xa400), kMtc1ToFpr0, "MTC1 to FPR 0"},
      {UINT32_C(0xa500), kMovS, "MOV.S"},
      {UINT32_C(0xa600), kCfc1Fcr31, "CFC1 FCR31"},
      {UINT32_C(0xa700), kCfc1Fcr0, "CFC1 FCR0"},
      {UINT32_C(0xa800), kCfc1Fcr25, "CFC1 FCR25"},
      {UINT32_C(0xa900), kCtc1Fcr0, "CTC1 FCR0"},
  };
  for (const auto& entry : cases) {
    const auto seed = [&](pcpu::CpuState& state) {
      state.cop0.status |= kCoprocessor1Usable;
      state.write_gpr(2U, UINT32_C(0x13572468));
      state.write_fpr(3U, kNanPayload);
      state.write_fpr(5U, UINT32_C(0xcafebabe));
      state.cop1.fcr31 = kFcr31Value;
    };

    auto expected = state_at(entry.pc);
    seed(expected);
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = entry.word;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          std::string("COP1 transport interpreter reference did not retire: ") +
              entry.name);
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(entry.pc);
    seed(compiled);
    TestMemory memory;
    memory.words[compiled.pc] = entry.word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop1_transport(
                  &runtime, compiled.pc, entry.word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          std::string("exact Main COP1 transport did not retire: ") +
              entry.name);
    check(same_architectural_state(compiled, expected),
          std::string("exact Main COP1 transport diverged from the "
                      "interpreter: ") +
              entry.name);
    check(memory.fetch_count == 1U && memory.load_count == 0U &&
              memory.store_count == 0U && output.retired_instructions == 1U,
          std::string("COP1 transport touched memory or miscounted: ") +
              entry.name);
  }

  // 1b. Every admitted scalar-COP1 row also matches the interpreter exactly.
  // The seed keeps every operand class corpus-represented (no NaN, no zero
  // divisor, a nonpositive-free sqrt source, and a CTC1 value with clear
  // exception enables) so both engines retire; the declining classes have
  // their own case group below. The destination FPRs are prefilled with
  // garbage so a skipped or misindexed staging cannot pass by luck, and the
  // compare rows start from FCC0 clear so both set and clear outcomes are
  // observable across the predicate mix.
  struct ScalarCase final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* name;
  };
  const ScalarCase scalar_cases[] = {
      {UINT32_C(0xb100), kAbsS, "ABS.S"},
      {UINT32_C(0xb200), kNegS, "NEG.S"},
      {UINT32_C(0xb300), kSqrtS, "SQRT.S"},
      {UINT32_C(0xb400), kAddS, "ADD.S"},
      {UINT32_C(0xb500), kSubS, "SUB.S"},
      {UINT32_C(0xb600), kMulS, "MUL.S"},
      {UINT32_C(0xb700), kDivS, "DIV.S"},
      {UINT32_C(0xb800), kCEqS, "C.EQ.S"},
      {UINT32_C(0xb900), kCLtS, "C.LT.S"},
      {UINT32_C(0xba00), kCLeS, "C.LE.S"},
      {UINT32_C(0xbb00), kCNgtS, "C.NGT.S"},
      {UINT32_C(0xbc00), kTruncWS, "TRUNC.W.S"},
      {UINT32_C(0xbd00), kCvtWS, "CVT.W.S"},
      {UINT32_C(0xbe00), kCvtSW, "CVT.S.W"},
      {UINT32_C(0xbf00), kCtc1Fcr31, "CTC1 FCR31"},
  };
  for (const auto& entry : scalar_cases) {
    const auto seed = [&](pcpu::CpuState& state) {
      state.cop0.status |= kCoprocessor1Usable;
      state.write_gpr(2U, UINT32_C(0x0100000c));
      state.write_fpr(3U, UINT32_C(0x3f800000));
      state.write_fpr(4U, UINT32_C(0xdeadbeef));
      state.write_fpr(5U, UINT32_C(0x40000000));
      state.write_fpr(6U, UINT32_C(0xdeadbeef));
      state.cop1.fcr31 = kFcr31Value;
    };

    auto expected = state_at(entry.pc);
    seed(expected);
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = entry.word;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          std::string("scalar COP1 interpreter reference did not retire: ") +
              entry.name);
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(entry.pc);
    seed(compiled);
    TestMemory memory;
    memory.words[compiled.pc] = entry.word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop1_transport(
                  &runtime, compiled.pc, entry.word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          std::string("exact Main scalar COP1 transport did not retire: ") +
              entry.name);
    check(same_architectural_state(compiled, expected),
          std::string("exact Main scalar COP1 transport diverged from the "
                      "interpreter: ") +
              entry.name);
    check(memory.fetch_count == 1U && memory.load_count == 0U &&
              memory.store_count == 0U && output.retired_instructions == 1U,
          std::string("scalar COP1 transport touched memory or miscounted: ") +
              entry.name);
  }

  // 1c. A corpus-unrepresented operand class declines exactly like the
  // trapping-ADD/SUB overflow decline: nothing staged, architectural state
  // unmodified, captured fetch retained so the dispatcher replays the equal
  // word through the interpreter and its identical fail-closed fault.
  struct DeclineCase final {
    std::uint32_t pc;
    std::uint32_t word;
    bool nan_source;
    bool zero_source;
    bool zero_divisor;
    bool arm_enables;
    const char* name;
  };
  const DeclineCase decline_cases[] = {
      {UINT32_C(0xc100), kAbsS, true, false, false, false, "ABS.S NaN operand"},
      {UINT32_C(0xc200), kNegS, true, false, false, false, "NEG.S NaN operand"},
      {UINT32_C(0xc300), kAddS, true, false, false, false, "ADD.S NaN gate"},
      {UINT32_C(0xc400), kMulS, true, false, false, false, "MUL.S NaN gate"},
      {UINT32_C(0xc500), kDivS, false, false, true, false,
       "DIV.S zero-divisor gate"},
      {UINT32_C(0xc600), kSqrtS, false, true, false, false,
       "SQRT.S +0.0 gate"},
      {UINT32_C(0xc700), kCtc1Fcr31, false, false, false, true,
       "CTC1 FCR31 enable-arm gate"},
  };
  for (const auto& entry : decline_cases) {
    const auto pc = entry.pc;
    auto state = state_at(pc);
    state.cop0.status |= kCoprocessor1Usable;
    if (entry.arm_enables) {
      state.write_gpr(2U, UINT32_C(0x13572468));
      state.cop1.fcr31 = kFcr31Value;
    } else {
      state.write_gpr(2U, UINT32_C(0x0100000c));
      state.cop1.fcr31 = kFcr31Value;
      state.write_fpr(5U, entry.zero_divisor ? UINT32_C(0)
                                             : UINT32_C(0x40000000));
      state.write_fpr(3U, entry.nan_source      ? kNanPayload
                          : entry.zero_source   ? UINT32_C(0)
                                                : UINT32_C(0x3f800000));
    }
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = entry.word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          std::string("decline setup did not enter: ") + entry.name);
    check(psprecomp_compiled_execute_main_cop1_transport(
              &runtime, pc, entry.word, &output) == 0,
          std::string("corpus-unrepresented scalar COP1 operand was executed "
                      "instead of declined: ") +
              entry.name);
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  std::string("scalar COP1 decline exit reason for ") +
                      entry.name);
    check(same_architectural_state(state, before),
          std::string("declined scalar COP1 row left an effect: ") +
              entry.name);
    check(memory.capture_pending,
          std::string("declined scalar COP1 row did not retain the captured "
                      "fetch for replay: ") +
              entry.name);
  }

  // 1d. The fcr31 effects stage like HI/LO instead of writing live state, so
  // a commit that fails in its faultable section -- here a refused
  // captured-fetch release, the first failure commit_instruction can hit --
  // leaves fcr31 exactly as it found it and retires nothing. Both write
  // shapes are pinned: the compare's single-FCC0 read-modify-write and the
  // CTC1 masked full-register overwrite.
  for (const auto& entry :
       {ScalarCase{UINT32_C(0xd100), kCEqS, "C.EQ.S"},
        ScalarCase{UINT32_C(0xd200), kCtc1Fcr31, "CTC1 FCR31"}}) {
    const auto pc = entry.pc;
    auto state = state_at(pc);
    state.cop0.status |= kCoprocessor1Usable;
    state.write_gpr(2U, UINT32_C(0x0100000c));
    state.write_fpr(3U, UINT32_C(0x3f800000));
    state.write_fpr(5U, UINT32_C(0x40000000));
    state.cop1.fcr31 = kFcr31Value;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.capture_abandon_rejects = true;
    memory.words[pc] = entry.word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          std::string("staged-fcr31 commit-failure setup did not enter: ") +
              entry.name);
    check(psprecomp_compiled_execute_main_cop1_transport(
              &runtime, pc, entry.word, &output) == 0,
          std::string("a refused captured-fetch release was accepted by a "
                      "scalar COP1 row: ") +
              entry.name);
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED,
                  std::string("staged-fcr31 commit-failure exit reason for ") +
                      entry.name);
    check(same_architectural_state(state, before) &&
              output.retired_instructions == 0U,
          std::string("a failed scalar COP1 commit left an effect or retired: ") +
              entry.name);
  }

  // 2. The register-file asymmetry both directions: GPR 0 stays hardwired
  // while FPR 0 is an ordinary destination. A commit loop that treated the two
  // files alike would pass one of these and fail the other.
  {
    auto state = state_at(UINT32_C(0xaa00));
    state.cop0.status |= kCoprocessor1Usable;
    state.write_fpr(3U, kNanPayload);
    TestMemory memory;
    memory.words[state.pc] = kMfc1ToZero;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop1_transport(
                  &runtime, state.pc, kMfc1ToZero, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "MFC1 into GPR 0 did not retire");
    check(state.read_gpr(0U) == 0U,
          "MFC1 wrote the hardwired-zero register");
  }
  {
    auto state = state_at(UINT32_C(0xab00));
    state.cop0.status |= kCoprocessor1Usable;
    state.write_gpr(2U, kNanPayload);
    TestMemory memory;
    memory.words[state.pc] = kMtc1ToFpr0;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop1_transport(
                  &runtime, state.pc, kMtc1ToFpr0, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "MTC1 into FPR 0 did not retire");
    check(state.read_fpr(0U) == kNanPayload,
          "MTC1 treated FPR 0 as a hardwired-zero register");
  }

  // 3. Status.CU1 clear is the same distinct terminal exit the COP1 memory
  // rows take, and it precedes every register effect.
  for (const auto& entry : cases) {
    const auto pc = entry.pc + UINT32_C(0x1000);
    auto state = state_at(pc);
    state.write_gpr(2U, UINT32_C(0x13572468));
    state.write_fpr(3U, kNanPayload);
    state.cop1.fcr31 = kFcr31Value;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = entry.word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "COP1-disabled transport setup did not enter");
    check(psprecomp_compiled_execute_main_cop1_transport(&runtime, pc,
                                                         entry.word,
                                                         &output) == 0,
          std::string("disabled COP1 transport was accepted: ") + entry.name);
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE,
                  std::string("disabled COP1 transport exit reason for ") +
                      entry.name + ": got reason " +
                      std::to_string(output.reason));
    check(output.detail == 1U,
          "disabled COP1 transport did not report coprocessor 1 as Cause.CE");
    check(same_architectural_state(state, before) && !memory.capture_pending &&
              runtime.quiescent_for_handoff(),
          std::string("disabled COP1 transport left an effect or staged "
                      "authority: ") +
              entry.name);
  }

  // 4. A genuinely still-recognition-only row (MTC0 to Cause: pending-bit
  // write semantics remain hardware-queued) proves the
  // shared execution gate refuses it before this helper's membership list is
  // ever consulted, and the captured fetch is retained so the interpreter can
  // replay the instruction precisely. That gate keys on ExecutionReadiness,
  // so the guarantee holds for every recognition-only row regardless of what
  // any helper admits: admitting one by widening a membership list alone is
  // structurally impossible. Status is now an interpreter-only bounded reboot
  // tranche, so MTC0-to-Cause stands in for broader CP0 writes.
  {
    constexpr auto pc = UINT32_C(0xac00);
    constexpr std::uint32_t kMtc0Cause = UINT32_C(0x40846800);  // mtc0 a0,Cause
    auto state = state_at(pc);
    state.cop0.status |= kCoprocessor1Usable;
    state.write_gpr(2U, UINT32_C(0x13572468));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kMtc0Cause;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "recognition-only MTC0 setup did not enter");
    check(psprecomp_compiled_execute_main_cop1_transport(
              &runtime, pc, kMtc0Cause, &output) == 0,
          "recognition-only MTC0 was accepted by the COP1 transport helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "recognition-only MTC0 exit reason");
    check(same_architectural_state(state, before),
          "refused MTC0 changed architectural state");
    check(memory.capture_pending,
          "refused MTC0 did not retain the captured fetch for replay");
  }

  // 4b. CTC1 to FCR31 is now one of this helper's admitted rows, so its
  // former "executable but emitter-inadmissible" rejection case no longer
  // exists: its retiring write-mask path is pinned by the 1b differential
  // (CTC1 FCR31 entry) and its enable-arm decline by the 1c table (CTC1 FCR31
  // enable-arm gate entry).

  // 5. A word that clears the execution gate but is not one of this helper's
  // rows is a generated-code protocol failure rather than a fallback request,
  // so it relinquishes the captured fetch and all staged authority. Neither
  // rejection is confused with the coprocessor-unusable exit above.
  {
    constexpr auto pc = UINT32_C(0xad00);
    auto state = state_at(pc);
    state.cop0.status |= kCoprocessor1Usable;
    state.write_gpr(2U, UINT32_C(0x13572468));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "wrong-opcode COP1 transport setup did not enter");
    check(psprecomp_compiled_execute_main_cop1_transport(&runtime, pc, kAddiu,
                                                         &output) == 0,
          "a wrong opcode was accepted by the COP1 transport helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong-opcode COP1 transport exit reason");
    check(same_architectural_state(state, before) &&
              runtime.quiescent_for_handoff(),
          "wrong-opcode COP1 transport retained staged or dispatch authority");
  }
}

void exact_main_hilo_atomic_tests() {
  // The scalar HI/LO family had no executable coverage: its only reference in
  // the whole test tree was a string literal asserting the emitted C contained
  // the call. Twelve rows run through here, including the divide forms whose
  // by-zero and overflow results are PSP-specific and hardware-pinned by
  // HW-CPU-001, so a differential against the interpreter is meaningful.
  // All are SPECIAL-format; funct values come from the ISA rows.
  struct Row final {
    std::uint32_t word;
    const char* name;
  };
  const Row rows[] = {
      {UINT32_C(0x00001010), "mfhi v0"},   {UINT32_C(0x00800011), "mthi a0"},
      {UINT32_C(0x00001012), "mflo v0"},   {UINT32_C(0x00800013), "mtlo a0"},
      {UINT32_C(0x00850018), "mult"},      {UINT32_C(0x00850019), "multu"},
      {UINT32_C(0x0085001a), "div"},       {UINT32_C(0x0085001b), "divu"},
      {UINT32_C(0x0085001c), "madd"},      {UINT32_C(0x0085001d), "maddu"},
      {UINT32_C(0x0085002e), "msub"},      {UINT32_C(0x0085002f), "msubu"},
  };
  // Operand pairs chosen to cover the quirks, not just the ordinary path: the
  // two divide-by-zero forms and the INT_MIN / -1 signed overflow case all have
  // defined, non-trapping PSP results that a naive host division would get
  // wrong or fault on.
  struct Operands final {
    std::uint32_t left;
    std::uint32_t right;
    const char* name;
  };
  const Operands operands[] = {
      {UINT32_C(7), UINT32_C(3), "ordinary"},
      {UINT32_C(0xfffffff9), UINT32_C(3), "negative dividend"},
      {UINT32_C(100), UINT32_C(0), "divide by zero"},
      {UINT32_C(0xffffffff), UINT32_C(0), "negative divide by zero"},
      {UINT32_C(0x80000000), UINT32_C(0xffffffff), "INT_MIN over -1"},
      {UINT32_C(0x7fffffff), UINT32_C(0x7fffffff), "large positive product"},
  };
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};
  std::uint32_t pc = UINT32_C(0xf000);

  for (const auto& row : rows) {
    for (const auto& ops : operands) {
      pc += 0x10U;
      const auto seed = [&ops](pcpu::CpuState& state) {
        state.write_gpr(4U, ops.left);
        state.write_gpr(5U, ops.right);
        // Pre-seeded HI/LO so the MF/MT rows and the accumulating MADD/MSUB
        // forms all have something observable to move or fold into.
        state.hi = UINT32_C(0x0badc0de);
        state.lo = UINT32_C(0x0000f00d);
      };
      const std::string label =
          std::string(row.name) + " / " + ops.name;

      auto expected = state_at(pc);
      seed(expected);
      TestMemory expected_memory;
      expected_memory.words[pc] = row.word;
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            "HI/LO reference did not retire: " + label);
      expected.retired_cycles += timing.cost(step.instruction);

      auto compiled = state_at(pc);
      seed(compiled);
      TestMemory memory;
      memory.words[pc] = row.word;
      PspCompiledRuntime runtime(compiled, memory, timing, 1U);
      const auto block = block_for(compiled);
      check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                psprecomp_compiled_execute_main_hilo(&runtime, pc, row.word,
                                                     &output) != 0 &&
                psprecomp_compiled_leave(&runtime, &output) != 0,
            "exact Main HI/LO did not retire: " + label);
      check(same_architectural_state(compiled, expected),
            "exact Main HI/LO diverged from the interpreter: " + label);
      check(memory.load_count == 0U && memory.store_count == 0U &&
                output.retired_instructions == 1U,
            "exact Main HI/LO touched memory or miscounted: " + label);
    }
  }

  // A word outside the family is a protocol rejection.
  {
    constexpr auto reject_pc = UINT32_C(0xf900);
    constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
    auto state = state_at(reject_pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[reject_pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "wrong-opcode HI/LO setup did not enter");
    check(psprecomp_compiled_execute_main_hilo(&runtime, reject_pc, kAddiu,
                                               &output) == 0,
          "a wrong opcode was accepted by the HI/LO operation");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong-opcode HI/LO exit reason");
    check(same_architectural_state(state, before) &&
              runtime.quiescent_for_handoff(),
          "wrong-opcode HI/LO retained staged or dispatch authority");
  }
}

void exact_main_exception_atomic_tests() {
  // This operation enters the guest exception itself rather than declining, so
  // it writes COP0 Cause, EPC and Status and jumps to the vector. Until now it
  // had no executable coverage at all: the only references were emitter tests
  // asserting the generated *text* contains the call. Everything below runs it.
  constexpr std::uint32_t kSyscall = UINT32_C(0x0000000c);
  constexpr std::uint32_t kBreak = UINT32_C(0x000001cd);
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  // 1. Standalone SYSCALL and BREAK match the interpreter exactly, including
  // the vector taken and every COP0 field written on the way there.
  for (const bool syscall : {true, false}) {
    const auto pc = syscall ? UINT32_C(0xe100) : UINT32_C(0xe200);
    const auto word = syscall ? kSyscall : kBreak;

    auto expected = state_at(pc);
    TestMemory expected_memory;
    expected_memory.words[pc] = word;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::ExceptionEntered,
          "exception reference did not enter the exception");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(pc);
    TestMemory memory;
    memory.words[pc] = word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "exception setup did not enter");
    const auto executed = psprecomp_compiled_execute_main_exception(
        &runtime, pc, word, &output);
    check(executed != 0,
          std::string("exception operation did not retire: reason ") +
              std::to_string(output.reason));
    const auto left = psprecomp_compiled_leave(&runtime, &output);
    check(left != 0, std::string("leave after exception failed: reason ") +
                         std::to_string(output.reason));
    check(same_architectural_state(compiled, expected),
          "exact Main exception terminal diverged from the interpreter");
    check(compiled.pending_exception,
          "exact Main exception terminal left no pending exception");
  }

  // 2. In a delay slot the faulting pc reported through EPC is the *owning
  // branch*, not the delay slot itself, and Cause.BD records that. This is the
  // property any future admission of an exception row into a delay slot would
  // rest on, so it is pinned here independently of that decision.
  {
    constexpr auto owner_pc = UINT32_C(0xe300);
    constexpr auto pc = owner_pc + 4U;
    constexpr std::uint32_t kBranchDelay = UINT32_C(1) << 31U;

    auto expected = state_at(pc);
    expected.in_delay_slot = true;
    expected.delay_slot_owner_pc = owner_pc;
    TestMemory expected_memory;
    expected_memory.words[pc] = kBreak;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::ExceptionEntered,
          "delay-slot exception reference did not enter the exception");
    expected.retired_cycles += timing.cost(step.instruction);
    check(expected.cop0.epc == owner_pc &&
              (expected.cop0.cause & kBranchDelay) != 0U,
          "interpreter did not report the owning branch in EPC with Cause.BD");

    auto compiled = state_at(pc);
    compiled.in_delay_slot = true;
    compiled.delay_slot_owner_pc = owner_pc;
    TestMemory memory;
    memory.words[pc] = kBreak;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_exception(
                  &runtime, pc, kBreak, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main exception in a delay slot did not retire");
    check(compiled.cop0.epc == owner_pc &&
              (compiled.cop0.cause & kBranchDelay) != 0U,
          "compiled delay-slot exception lost the owning branch or Cause.BD");
    check(same_architectural_state(compiled, expected),
          "compiled delay-slot exception diverged from the interpreter");
    check(!compiled.in_delay_slot && compiled.delay_slot_owner_pc == 0U,
          "delay-slot bookkeeping survived exception entry");
  }

  // 3. A word that is neither SYSCALL nor BREAK is a protocol rejection.
  {
    constexpr auto pc = UINT32_C(0xe400);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "wrong-opcode exception setup did not enter");
    check(psprecomp_compiled_execute_main_exception(&runtime, pc, kAddiu,
                                                    &output) == 0,
          "a wrong opcode was accepted by the exception operation");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong-opcode exception exit reason");
    check(same_architectural_state(state, before) &&
              runtime.quiescent_for_handoff(),
          "wrong-opcode exception retained staged or dispatch authority");
  }
}

void exact_main_trapping_arith_atomic_tests() {
  constexpr std::uint32_t kSub = UINT32_C(0x00851022);        // sub v0,a0,a1
  constexpr std::uint32_t kAdd = UINT32_C(0x00851020);        // add v0,a0,a1
  constexpr std::uint32_t kSubToZero = UINT32_C(0x00850022);  // sub zero,a0,a1
  // Trapping immediate form: addi v0,a0,-1 and its overflow twin.
  constexpr std::uint32_t kAddi = UINT32_C(0x2082ffff);
  constexpr std::uint32_t kAddiOverflow = UINT32_C(0x20827fff);  // +0x7fff
  // Non-trapping and therefore not this operation's row: it is inlined.
  constexpr std::uint32_t kAddu = UINT32_C(0x00851021);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  // 1. The ordinary non-overflowing path retires like any linear operation.
  for (const bool subtract : {true, false}) {
    const auto pc = subtract ? UINT32_C(0xd100) : UINT32_C(0xd200);
    const auto word = subtract ? kSub : kAdd;
    const auto seed = [](pcpu::CpuState& state) {
      state.write_gpr(4U, UINT32_C(100));
      state.write_gpr(5U, UINT32_C(40));
    };

    auto expected = state_at(pc);
    seed(expected);
    TestMemory expected_memory;
    expected_memory.words[pc] = word;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "trapping-arith reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(pc);
    seed(compiled);
    TestMemory memory;
    memory.words[pc] = word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_trapping_arith(
                  &runtime, pc, word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "non-overflowing trapping arithmetic did not retire");
    check(same_architectural_state(compiled, expected),
          "non-overflowing trapping arithmetic diverged from the interpreter");
  }

  // 2. Overflow declines with the captured fetch retained and no effect at all.
  // detail and address are zero: an ALU overflow has neither a fault kind nor a
  // faulting address, unlike the memory faults that share the replay path.
  for (const bool subtract : {true, false}) {
    const auto pc = subtract ? UINT32_C(0xd300) : UINT32_C(0xd400);
    const auto word = subtract ? kSub : kAdd;
    auto state = state_at(pc);
    // INT_MIN - 1 and INT_MAX + 1 respectively.
    state.write_gpr(4U, subtract ? UINT32_C(0x80000000) : UINT32_C(0x7fffffff));
    state.write_gpr(5U, UINT32_C(1));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "overflow setup did not enter");
    const auto declined = psprecomp_compiled_execute_main_trapping_arith(
        &runtime, pc, word, &output);
    check(declined == 0, "an overflowing trapping instruction was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW,
                  std::string("overflow exit reason: got ") +
                      std::to_string(output.reason));
    check(output.detail == 0U && output.address == 0U,
          "overflow exit invented a fault kind or faulting address");
    check(output.retired_instructions == 0U &&
              same_architectural_state(state, before),
          "a declined overflow retired or changed architectural state");
    check(memory.capture_pending,
          "a declined overflow did not retain the captured fetch for replay");
  }

  // 2b. The trapping immediate form shares the guarded operation and its
  // decline contract: a non-overflowing ADDI retires like any linear row and
  // an overflowing one declines with the captured fetch retained, deriving
  // the immediate operand from the live word rather than a GPR.
  {
    const auto pc = UINT32_C(0xd450);
    auto expected = state_at(pc);
    expected.write_gpr(4U, UINT32_C(100));
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = kAddi;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "ADDI reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(pc);
    compiled.write_gpr(4U, UINT32_C(100));
    TestMemory memory;
    memory.words[compiled.pc] = kAddi;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_trapping_arith(
                  &runtime, compiled.pc, kAddi, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "non-overflowing ADDI did not retire");
    check(same_architectural_state(compiled, expected),
          "non-overflowing ADDI diverged from the interpreter");
  }
  {
    constexpr auto pc = UINT32_C(0xd460);
    auto state = state_at(pc);
    state.write_gpr(4U, UINT32_C(0x7fffffff));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiOverflow;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "ADDI overflow setup did not enter");
    check(psprecomp_compiled_execute_main_trapping_arith(
              &runtime, pc, kAddiOverflow, &output) == 0,
          "an overflowing ADDI was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW,
                  "ADDI overflow exit reason");
    check(output.detail == 0U && output.address == 0U &&
              output.retired_instructions == 0U &&
              same_architectural_state(state, before),
          "a declined ADDI overflow retired or changed state");
    check(memory.capture_pending,
          "a declined ADDI overflow lost the captured fetch for replay");
  }

  // The replay itself is deliberately not reachable from here:
  // consume_captured_fetch_exit is private to the hardened dispatcher, so the
  // end-to-end proof that the interpreter performs the exception entry lives in
  // the dispatcher test rather than being unlocked by weakening that boundary.

  // 3. With no captured fetch there is nothing to replay through, so the same
  // overflow is a plain terminal exit that still retires nothing.
  {
    constexpr auto pc = UINT32_C(0xd700);
    auto state = state_at(pc);
    state.write_gpr(4U, UINT32_C(0x80000000));
    state.write_gpr(5U, UINT32_C(1));
    const auto before = state;
    TestMemory memory;
    memory.words[pc] = kSub;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "uncaptured-overflow setup did not enter");
    check(psprecomp_compiled_execute_main_trapping_arith(&runtime, pc, kSub,
                                                         &output) == 0,
          "an uncaptured overflow was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW,
                  "uncaptured overflow exit reason");
    check(output.retired_instructions == 0U &&
              same_architectural_state(state, before),
          "an uncaptured overflow retired or changed state");
  }

  // 4. GPR 0 stays hardwired zero, and ADDU is not this operation's row: it
  // cannot trap, so generated code inlines it instead.
  {
    constexpr auto pc = UINT32_C(0xd800);
    auto state = state_at(pc);
    state.write_gpr(4U, UINT32_C(100));
    state.write_gpr(5U, UINT32_C(40));
    TestMemory memory;
    memory.words[pc] = kSubToZero;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_trapping_arith(
                  &runtime, pc, kSubToZero, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "SUB into GPR 0 did not retire");
    check(state.read_gpr(0U) == 0U,
          "SUB wrote the hardwired-zero register");
  }
  {
    constexpr auto pc = UINT32_C(0xd900);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "ADDU rejection setup did not enter");
    check(psprecomp_compiled_execute_main_trapping_arith(&runtime, pc, kAddu,
                                                         &output) == 0,
          "the non-trapping ADDU was accepted by the trapping operation");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "ADDU-to-trapping-operation exit reason");
    check(same_architectural_state(state, before),
          "a rejected ADDU changed architectural state");
  }
}

void exact_main_cop0_read_atomic_tests() {
  // Real firmware words where the corpus has them, constructed from the pinned
  // ISA bases otherwise. rt occupies bits 20:16.
  constexpr std::uint32_t kMfc0Status = UINT32_C(0x40026000);   // mfc0 v0,Status
  constexpr std::uint32_t kMfc0Cause = UINT32_C(0x40026800);    // mfc0 v0,Cause
  constexpr std::uint32_t kMfc0Epc = UINT32_C(0x40067000);      // mfc0 a2,EPC
  constexpr std::uint32_t kMfc0Ebase = UINT32_C(0x4002c800);    // mfc0 v0,EBase
  constexpr std::uint32_t kMfc0ErrorEpc = UINT32_C(0x4002f000);
  constexpr std::uint32_t kMfc0Cpuid = UINT32_C(0x4003b000);   // mfc0 v0,$22
  constexpr std::uint32_t kMfc0StatusToZero = UINT32_C(0x40006000);
  // Executable in the ISA but deliberately outside this operation.
  constexpr std::uint32_t kMtc0Epc = UINT32_C(0x40827000);
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  constexpr std::uint32_t kCoprocessor0Usable = UINT32_C(1) << 28U;
  constexpr std::uint32_t kUserKsu = UINT32_C(2) << 3U;
  constexpr std::uint32_t kIndeterminateKsu = UINT32_C(1) << 3U;
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  const auto seed_cop0 = [](pcpu::CpuState& state) {
    state.cop0.cause = UINT32_C(0x00000c00);
    state.cop0.epc = UINT32_C(0x08801234);
    state.cop0.exception_base = UINT32_C(0x88000000);
    state.cop0.error_epc = UINT32_C(0x0880abcd);
  };

  // 1. Every admitted control read matches the interpreter exactly, in kernel
  // mode where CU0 does not gate the access.
  const std::uint32_t words[] = {kMfc0Status, kMfc0Cause, kMfc0Epc,
                                 kMfc0Ebase, kMfc0ErrorEpc, kMfc0Cpuid};
  std::uint32_t pc = UINT32_C(0xc100);
  for (const auto word : words) {
    pc += UINT32_C(0x100);
    auto expected = state_at(pc);
    seed_cop0(expected);
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = word;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "COP0 control read reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(pc);
    seed_cop0(compiled);
    TestMemory memory;
    memory.words[compiled.pc] = word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop0_read(
                  &runtime, compiled.pc, word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main COP0 control read did not retire");
    check(same_architectural_state(compiled, expected) &&
              memory.load_count == 0U && memory.store_count == 0U &&
              output.retired_instructions == 1U,
          "exact Main COP0 control read diverged from the interpreter");
  }

  // 1b. A Status read after a changing MTC0 Status remains interpreter-owned
  // until HW-CP0-001 qualifies the Allegrex hazard clear path. The compiled
  // helper must decline and retain captured replay rather than reading the
  // raw field directly.
  {
    constexpr auto hazard_pc = UINT32_C(0xc780);
    auto state = state_at(hazard_pc);
    seed_cop0(state);
    state.cp0_status_readback_hazard = true;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[hazard_pc] = kMfc0Status;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "hazard-marked COP0 read setup did not enter");
    check(psprecomp_compiled_execute_main_cop0_read(
              &runtime, hazard_pc, kMfc0Status, &output) == 0,
          "hazard-marked MFC0 Status was accepted by compiled code");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "hazard-marked MFC0 Status exit reason");
    check(same_architectural_state(state, before) && memory.capture_pending &&
              state.read_gpr(2U) == 0U,
          "hazard-marked MFC0 Status changed state or lost replay authority");
  }

  // 2. CU0 gates User execution only. The same read succeeds in kernel mode
  // with CU0 clear and is refused in User mode with CU0 clear, so a helper that
  // tested only the bit or only the privilege would fail one of these.
  {
    constexpr auto user_pc = UINT32_C(0xc800);
    auto state = state_at(user_pc);
    seed_cop0(state);
    state.cop0.status |= kUserKsu;
    state.cop0.status &= ~kCoprocessor0Usable;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[user_pc] = kMfc0Status;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "User COP0 read setup did not enter");
    const auto refused = psprecomp_compiled_execute_main_cop0_read(
        &runtime, user_pc, kMfc0Status, &output);
    check(refused == 0, "a User COP0 read with CU0 clear was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE,
                  std::string("User COP0 read exit reason: got ") +
                      std::to_string(output.reason));
    check(output.detail == 0U,
          "refused COP0 read did not report coprocessor 0 as Cause.CE");
    check(same_architectural_state(state, before) &&
              runtime.quiescent_for_handoff(),
          "refused COP0 read left an effect or staged authority");
  }
  {
    // Same User mode, CU0 now set: the access is allowed.
    constexpr auto user_pc = UINT32_C(0xc900);
    auto expected = state_at(user_pc);
    seed_cop0(expected);
    expected.cop0.status |= kUserKsu | kCoprocessor0Usable;
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = kMfc0Status;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "User COP0 read with CU0 set did not retire in the interpreter");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(user_pc);
    seed_cop0(compiled);
    compiled.cop0.status |= kUserKsu | kCoprocessor0Usable;
    TestMemory memory;
    memory.words[compiled.pc] = kMfc0Status;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop0_read(
                  &runtime, compiled.pc, kMfc0Status, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "a User COP0 read with CU0 set was refused");
    check(same_architectural_state(compiled, expected),
          "User COP0 read with CU0 set diverged from the interpreter");
  }

  // 3. An indeterminate privilege is never guessed in either direction. KSU 1
  // is neither Kernel nor User, and the guarantee is stronger than this
  // operation refusing it: the compiled tier will not even enter a block in
  // that state, so no COP0 read can begin under it. The operation's own
  // privilege check is therefore defense in depth behind this, not the only
  // barrier.
  {
    constexpr auto pc_unknown = UINT32_C(0xca00);
    auto state = state_at(pc_unknown);
    seed_cop0(state);
    state.cop0.status |= kIndeterminateKsu;
    state.cop0.status &= ~kCoprocessor0Usable;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc_unknown] = kMfc0Status;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    const auto entered =
        psprecomp_compiled_enter(&runtime, &block, &output);
    check(entered == 0,
          std::string("a block was entered under indeterminate privilege: "
                      "reason ") +
              std::to_string(output.reason));
    check(same_architectural_state(state, before),
          "a refused entry under indeterminate privilege changed state");
  }

  // 4. GPR 0 stays hardwired zero.
  {
    constexpr auto zero_pc = UINT32_C(0xcb00);
    auto state = state_at(zero_pc);
    seed_cop0(state);
    TestMemory memory;
    memory.words[zero_pc] = kMfc0StatusToZero;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop0_read(
                  &runtime, zero_pc, kMfc0StatusToZero, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "COP0 read into GPR 0 did not retire");
    check(state.read_gpr(0U) == 0U,
          "COP0 read wrote the hardwired-zero register");
  }

  // 5. MTC0 to EPC is executable in the ISA but is not this operation's row, so
  // it stays a protocol rejection rather than being silently treated as a read.
  // A wrong opcode is rejected the same way.
  for (const auto word : {kMtc0Epc, kAddiu}) {
    const auto reject_pc =
        word == kMtc0Epc ? UINT32_C(0xcc00) : UINT32_C(0xcd00);
    auto state = state_at(reject_pc);
    seed_cop0(state);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[reject_pc] = word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "inadmissible COP0 setup did not enter");
    check(psprecomp_compiled_execute_main_cop0_read(&runtime, reject_pc, word,
                                                    &output) == 0,
          "an inadmissible word was accepted by the COP0 read operation");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  std::string("inadmissible COP0 exit reason: got ") +
                      std::to_string(output.reason));
    check(same_architectural_state(state, before),
          "an inadmissible COP0 word changed architectural state");
  }
}

void exact_main_cop0_control_atomic_tests() {
  // COP0 control-bank accesses, executable only for control index 13
  // (uOFW's COP0_CTRL_IS_INTERRUPT). rt occupies bits 20:16, the control
  // index bits 15:11.
  constexpr std::uint32_t kCfc0Ctrl13 = UINT32_C(0x40426800);  // cfc0 v0,$13
  constexpr std::uint32_t kCtc0Ctrl13 = UINT32_C(0x40c26800);  // ctc0 v0,$13
  constexpr std::uint32_t kCfc0Ctrl12 = UINT32_C(0x40426000);  // cfc0 v0,$12
  constexpr std::uint32_t kMfc0Status = UINT32_C(0x40026000);
  constexpr std::uint32_t kCoprocessor0Usable = UINT32_C(1) << 28U;
  constexpr std::uint32_t kUserKsu = UINT32_C(2) << 3U;
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  const auto seed_latch = [](pcpu::CpuState& state,
                             const std::uint32_t value) {
    state.cop0.interrupt_context = value;
  };

  // 1. Both directions match the interpreter exactly for control index 13,
  // including the read observing a nonzero kernel-maintained counter and the
  // write storing the full uninterpreted 32-bit word.
  for (const bool write : {false, true}) {
    const auto pc = write ? UINT32_C(0xd200) : UINT32_C(0xd100);
    const auto word = write ? kCtc0Ctrl13 : kCfc0Ctrl13;
    const auto seed = [&](pcpu::CpuState& state) {
      seed_latch(state, UINT32_C(0x00000002));
      state.write_gpr(2U, write ? UINT32_C(0x13572468) : 0U);
    };
    auto expected = state_at(pc);
    seed(expected);
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = word;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "COP0 control-bank reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(pc);
    seed(compiled);
    TestMemory memory;
    memory.words[compiled.pc] = word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop0_control(
                  &runtime, compiled.pc, word, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "exact Main COP0 control-bank access did not retire");
    check(same_architectural_state(compiled, expected) &&
              memory.load_count == 0U && memory.store_count == 0U &&
              output.retired_instructions == 1U &&
              runtime.quiescent_for_handoff(),
          "exact Main COP0 control-bank access diverged from interpreter");
  }

  // 2. A control index other than 13 declines with the captured fetch
  // retained so the dispatcher replays it onto the interpreter's identical
  // fail-closed fault. Nothing is staged and no architectural effect lands.
  {
    constexpr auto pc = UINT32_C(0xd300);
    auto state = state_at(pc);
    seed_latch(state, UINT32_C(7));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kCfc0Ctrl12;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "non-13 control-index setup did not enter");
    check(psprecomp_compiled_execute_main_cop0_control(
              &runtime, pc, kCfc0Ctrl12, &output) == 0,
          "an unmodeled control index was executed");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "unmodeled control-index exit reason");
    check(same_architectural_state(state, before),
          "unmodeled control index left an effect");
    check(memory.capture_pending,
          "unmodeled control index did not retain the captured fetch");
  }

  // 3. The CTC0 latch write stages like HI/LO: a commit that fails in its
  // faultable section leaves the latch exactly as it found it.
  {
    constexpr auto pc = UINT32_C(0xd400);
    auto state = state_at(pc);
    seed_latch(state, UINT32_C(1));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.capture_abandon_rejects = true;
    memory.words[pc] = kCtc0Ctrl13;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "staged control-write setup did not enter");
    check(psprecomp_compiled_execute_main_cop0_control(
              &runtime, pc, kCtc0Ctrl13, &output) == 0,
          "a refused captured-fetch release was accepted by a control write");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED,
                  "staged control-write commit-failure exit reason");
    check(same_architectural_state(state, before) &&
              output.retired_instructions == 0U,
          "a failed control-bank commit left an effect or retired");
  }

  // 4. CU0 gates User execution exactly like the COP0 state reads: refused
  // with CU0 clear in User mode, allowed once CU0 is set.
  {
    constexpr auto user_pc = UINT32_C(0xd500);
    auto state = state_at(user_pc);
    seed_latch(state, UINT32_C(3));
    state.cop0.status |= kUserKsu;
    state.cop0.status &= ~kCoprocessor0Usable;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[user_pc] = kCfc0Ctrl13;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "User control-bank setup did not enter");
    check(psprecomp_compiled_execute_main_cop0_control(
              &runtime, user_pc, kCfc0Ctrl13, &output) == 0,
          "a User control-bank access with CU0 clear was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE,
                  "User control-bank exit reason");
    check(output.detail == 0U &&
              same_architectural_state(state, before) &&
              runtime.quiescent_for_handoff(),
          "refused User control-bank access left an effect or authority");
  }
  {
    constexpr auto user_pc = UINT32_C(0xd600);
    auto expected = state_at(user_pc);
    seed_latch(expected, UINT32_C(3));
    expected.cop0.status |= kUserKsu | kCoprocessor0Usable;
    TestMemory expected_memory;
    expected_memory.words[expected.pc] = kCfc0Ctrl13;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "User control read with CU0 set did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(user_pc);
    seed_latch(compiled, UINT32_C(3));
    compiled.cop0.status |= kUserKsu | kCoprocessor0Usable;
    TestMemory memory;
    memory.words[compiled.pc] = kCfc0Ctrl13;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_cop0_control(
                  &runtime, compiled.pc, kCfc0Ctrl13, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "a User control read with CU0 set was refused");
    check(same_architectural_state(compiled, expected),
          "User control read with CU0 set diverged from interpreter");
  }

  // 5. Invoking this helper for another executable opcode stays a protocol
  // rejection that relinquishes the captured fetch.
  {
    constexpr auto pc = UINT32_C(0xd700);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kMfc0Status;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "wrong-opcode control-bank setup did not enter");
    check(psprecomp_compiled_execute_main_cop0_control(
              &runtime, pc, kMfc0Status, &output) == 0,
          "a wrong opcode was accepted by the control-bank helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong control-bank opcode exit reason");
    check(same_architectural_state(state, before) &&
              runtime.quiescent_for_handoff(),
          "wrong control-bank opcode retained staged or dispatch authority");
  }
}

void exact_main_barrier_atomic_tests() {
  // The only SYNC word the firmware corpus roots on.
  constexpr std::uint32_t kSync = UINT32_C(0x0000000f);
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  // 1. SYNC retires linearly and closes the block itself. With dispatch
  // machinery live the barrier revokes this block's own authority, which is
  // precisely why the operation cannot defer its close to
  // psprecomp_compiled_leave.
  for (const bool dispatch : {true, false}) {
    const auto pc = dispatch ? UINT32_C(0xb100) : UINT32_C(0xb200);
    auto expected = state_at(pc);
    TestMemory expected_memory;
    expected_memory.dispatch_enabled = dispatch;
    expected_memory.words[pc] = kSync;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "exact Main SYNC interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = state_at(pc);
    TestMemory memory;
    memory.dispatch_enabled = dispatch;
    memory.capture_enabled = dispatch;
    memory.words[pc] = kSync;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "exact Main SYNC setup did not enter");
    // Sequenced into a local before the message is built: argument evaluation
    // order is unspecified, so folding the call into check()'s condition while
    // reading output.reason in its message can report the pre-call exit.
    const auto barrier_result =
        psprecomp_compiled_execute_main_barrier(&runtime, pc, kSync, &output);
    check(barrier_result != 0,
          std::string("exact Main SYNC barrier did not retire and close the "
                      "block: reason ") +
              std::to_string(output.reason) + " with dispatch " +
              std::to_string(static_cast<int>(dispatch)));
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE,
                  "exact Main SYNC exit reason");
    check(memory.dispatch_barrier_count == 1U,
          "exact Main SYNC did not fire exactly one memory-ordering barrier");
    check(same_architectural_state(compiled, expected),
          "exact Main SYNC diverged from the interpreter");
    // SYNC is architecturally linear, so the block resumes at the fallthrough.
    check(output.pc == pc + 4U && output.next_pc == pc + 8U,
          "exact Main SYNC did not report the pc+4 fallthrough resume point");
    check(output.retired_instructions == 1U && memory.load_count == 0U &&
              memory.store_count == 0U,
          "exact Main SYNC retired the wrong count or touched memory");
    // The block is closed by this operation alone: no leave call follows it,
    // so all authority must already be surrendered.
    check(runtime.quiescent_for_handoff(),
          "exact Main SYNC left staged or dispatch authority behind");
  }

  // 2. A wrong opcode handed to the barrier operation stays a protocol
  // rejection, and no barrier is fired for it.
  {
    constexpr auto pc = UINT32_C(0xb300);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kAddiu;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "wrong-opcode barrier setup did not enter");
    check(psprecomp_compiled_execute_main_barrier(&runtime, pc, kAddiu,
                                                  &output) == 0,
          "a wrong opcode was accepted by the barrier operation");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong-opcode barrier exit reason");
    check(memory.dispatch_barrier_count == 0U,
          "a rejected barrier operation still fired a memory-ordering barrier");
    check(same_architectural_state(state, before) &&
              runtime.quiescent_for_handoff(),
          "wrong-opcode barrier retained staged or dispatch authority");
  }

  // 3. A barrier the memory model refuses retires nothing, matching the
  // interpreter, which faults without advancing. This is what pins the barrier
  // ahead of retirement rather than after it.
  {
    constexpr auto pc = UINT32_C(0xb500);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.dispatch_barrier_rejects = true;
    memory.words[pc] = kSync;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "rejected-barrier setup did not enter");
    const auto rejected =
        psprecomp_compiled_execute_main_barrier(&runtime, pc, kSync, &output);
    check(rejected == 0,
          "a refused memory-ordering barrier was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED,
                  std::string("refused barrier exit reason: got ") +
                      std::to_string(output.reason));
    check(memory.dispatch_barrier_count == 1U,
          "the refused barrier was not attempted exactly once");
    check(same_architectural_state(state, before) &&
              output.retired_instructions == 0U,
          "a refused memory-ordering barrier still retired the SYNC");
    check(runtime.quiescent_for_handoff(),
          "a refused barrier retained staged or dispatch authority");
  }

  // 4. The captured fetch is released while the block still holds valid
  // authority, ahead of the barrier, and a refused release is reported rather
  // than swallowed. Deferring the release to the epilogue's best-effort cleanup
  // would lose this rejection, because that path ignores its result.
  {
    constexpr auto pc = UINT32_C(0xb600);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.capture_abandon_rejects = true;
    memory.words[pc] = kSync;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "refused-abandon setup did not enter");
    const auto refused =
        psprecomp_compiled_execute_main_barrier(&runtime, pc, kSync, &output);
    check(refused == 0,
          "a refused captured-fetch release was accepted by the barrier");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED,
                  std::string("refused-abandon exit reason: got ") +
                      std::to_string(output.reason));
    check(memory.dispatch_barrier_count == 0U,
          "the barrier fired despite a refused captured-fetch release");
    check(same_architectural_state(state, before) &&
              output.retired_instructions == 0U,
          "a refused captured-fetch release still retired the SYNC");
  }

  // 5. SYNC remains refused through every path other than the dedicated
  // barrier operation. Without this the dedicated-ABI gate could be widened by
  // accident and a SYNC would retire without its barrier-aware epilogue.
  {
    constexpr auto pc = UINT32_C(0xb400);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kSync;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    const auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "generic-path SYNC setup did not enter");
    check(psprecomp_compiled_begin_instruction(&runtime, pc, kSync,
                                               &output) == 0,
          "the generic begin path accepted a SYNC");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "generic-path SYNC exit reason");
    check(memory.dispatch_barrier_count == 0U,
          "a refused generic-path SYNC still fired a barrier");
    check(same_architectural_state(state, before),
          "a refused generic-path SYNC changed architectural state");
  }
}

void exact_main_control_atomic_tests() {
  constexpr std::uint32_t kAddiu =
      UINT32_C(0x24020009);  // addiu v0,zero,9
  constexpr std::uint32_t kJTarget = UINT32_C(0x8abcdef0);
  constexpr std::uint32_t kJ =
      UINT32_C(0x08000000) | ((kJTarget >> 2U) & UINT32_C(0x03ffffff));
  constexpr std::uint32_t kJal =
      UINT32_C(0x0c000000) | ((kJTarget >> 2U) & UINT32_C(0x03ffffff));
  constexpr std::uint32_t kJr = UINT32_C(0x00200008);       // jr at
  constexpr std::uint32_t kJalrAlias = UINT32_C(0x00200809);  // jalr at,at
  constexpr std::uint32_t kBeq = UINT32_C(0x1022fffe);
  constexpr std::uint32_t kBne = UINT32_C(0x1422fffe);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  const auto compare_one_control =
      [&](const std::uint32_t pc, const std::uint32_t word,
          const std::uint32_t left, const std::uint32_t right,
          const std::string& label) {
        auto expected = state_at(pc);
        expected.write_gpr(1U, left);
        expected.write_gpr(2U, right);
        TestMemory expected_memory;
        expected_memory.words[pc] = word;
        const auto step = interpreter.step(expected, expected_memory);
        check(step.status == pcpu::StepStatus::Retired,
              label + " interpreter reference did not retire");
        expected.retired_cycles += timing.cost(step.instruction);

        auto compiled = state_at(pc);
        compiled.write_gpr(1U, left);
        compiled.write_gpr(2U, right);
        TestMemory memory;
        memory.words[pc] = word;
        PspCompiledRuntime runtime(compiled, memory, timing, 1U);
        auto block = block_for(compiled);
        check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                  psprecomp_compiled_execute_main_control(
                      &runtime, pc, word, &output) != 0 &&
                  psprecomp_compiled_leave(&runtime, &output) != 0,
              label + " exact Main control did not retire");
        check(same_architectural_state(compiled, expected) &&
                  compiled.in_delay_slot &&
                  compiled.delay_slot_owner_pc == pc &&
                  memory.fetch_count == 1U && memory.load_count == 0U &&
                  memory.store_count == 0U &&
                  output.retired_instructions == 1U &&
                  runtime.quiescent_for_handoff(),
              label + " exact Main control diverged from interpreter");
      };

  compare_one_control(UINT32_C(0x81234000), kJ, 3U, 4U, "J");
  compare_one_control(UINT32_C(0x81235000), kJal, 3U, 4U, "JAL");
  compare_one_control(UINT32_C(0x7800), kBeq, 7U, 7U, "taken BEQ");
  compare_one_control(UINT32_C(0x7810), kBeq, 7U, 8U, "untaken BEQ");
  compare_one_control(UINT32_C(0x7820), kBne, 7U, 8U, "taken BNE");
  compare_one_control(UINT32_C(0x7830), kBne, 7U, 7U, "untaken BNE");

  // The COP1 branch forms share the guarded control operation but derive
  // their condition from FCC0 instead of the GPR file; Status.CU1 gates them.
  constexpr std::uint32_t kBc1f = UINT32_C(0x45000002);  // bc1f +2
  constexpr std::uint32_t kBc1t = UINT32_C(0x45010003);  // bc1t +3
  const auto compare_fpu_control =
      [&](const std::uint32_t pc, const std::uint32_t word,
          const bool fcc0_set, const std::string& label) {
        const auto seed = [&](pcpu::CpuState& state) {
          state.cop0.status |= UINT32_C(1) << 29U;
          if (fcc0_set) {
            state.cop1.fcr31 |= UINT32_C(0x00800000);
          }
        };
        auto expected = state_at(pc);
        seed(expected);
        TestMemory expected_memory;
        expected_memory.words[pc] = word;
        const auto step = interpreter.step(expected, expected_memory);
        check(step.status == pcpu::StepStatus::Retired,
              label + " interpreter reference did not retire");
        expected.retired_cycles += timing.cost(step.instruction);

        auto compiled = state_at(pc);
        seed(compiled);
        TestMemory memory;
        memory.words[pc] = word;
        PspCompiledRuntime runtime(compiled, memory, timing, 1U);
        auto block = block_for(compiled);
        check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                  psprecomp_compiled_execute_main_control(
                      &runtime, pc, word, &output) != 0 &&
                  psprecomp_compiled_leave(&runtime, &output) != 0,
              label + " exact Main COP1 control did not retire");
        check(same_architectural_state(compiled, expected) &&
                  compiled.in_delay_slot &&
                  compiled.delay_slot_owner_pc == pc &&
                  memory.fetch_count == 1U && memory.load_count == 0U &&
                  memory.store_count == 0U &&
                  output.retired_instructions == 1U &&
                  runtime.quiescent_for_handoff(),
              label + " exact Main COP1 control diverged from interpreter");
      };

  compare_fpu_control(UINT32_C(0x81340010), kBc1f, false, "taken BC1F");
  compare_fpu_control(UINT32_C(0x81340020), kBc1f, true, "untaken BC1F");
  compare_fpu_control(UINT32_C(0x81340030), kBc1t, true, "taken BC1T");
  compare_fpu_control(UINT32_C(0x81340040), kBc1t, false, "untaken BC1T");

  {
    // A disabled COP1 declines the COP1 branch before any condition read or
    // control effect, leaving the guest CoprocessorUnusable entry to the
    // interpreter at the same unadvanced pc.
    constexpr auto pc = UINT32_C(0x81340050);
    auto state = state_at(pc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[pc] = kBc1t;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "disabled-COP1 BC1 setup did not enter");
    check(psprecomp_compiled_execute_main_control(&runtime, pc, kBc1t,
                                                  &output) == 0,
          "a disabled COP1 accepted a BC1 branch");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE,
                  "disabled-COP1 BC1 exit reason");
    check(output.detail == 1U,
          "disabled-COP1 BC1 did not report coprocessor 1 as Cause.CE");
    check(same_architectural_state(state, before) &&
              !memory.capture_pending && runtime.quiescent_for_handoff(),
          "disabled-COP1 BC1 left an effect or staged authority");
  }

  {
    // A BREAK in the architectural delay slot composes the two pinned
    // operations: the control call exposes the delay frontier, then the
    // exception call enters with EPC at the owning branch and Cause.BD set.
    constexpr auto pc = UINT32_C(0x81340060);
    constexpr std::uint32_t kBeqTaken = UINT32_C(0x10220002);
    constexpr std::uint32_t kBreakWord = UINT32_C(0x000001cd);
    auto expected = state_at(pc);
    expected.write_gpr(1U, 9U);
    expected.write_gpr(2U, 9U);
    TestMemory expected_memory;
    expected_memory.words[pc] = kBeqTaken;
    expected_memory.words[pc + 4U] = kBreakWord;
    const auto branch_step = interpreter.step(expected, expected_memory);
    check(branch_step.status == pcpu::StepStatus::Retired,
          "delay-BREAK branch reference did not retire");
    expected.retired_cycles += timing.cost(branch_step.instruction);
    const auto break_step = interpreter.step(expected, expected_memory);
    check(break_step.status == pcpu::StepStatus::ExceptionEntered,
          "delay-BREAK reference did not enter the exception");
    expected.retired_cycles += timing.cost(break_step.instruction);
    check(expected.cop0.epc == pc &&
              (expected.cop0.cause & UINT32_C(1) << 31U) != 0U,
          "interpreter delay-BREAK reference lost EPC or Cause.BD");

    auto compiled = state_at(pc);
    compiled.write_gpr(1U, 9U);
    compiled.write_gpr(2U, 9U);
    TestMemory memory;
    memory.words[pc] = kBeqTaken;
    memory.words[pc + 4U] = kBreakWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    const auto block = block_for(compiled);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, pc, kBeqTaken, &output) != 0,
          "delay-BREAK composed control call did not retire");
    check(psprecomp_compiled_execute_main_exception(
              &runtime, pc + 4U, kBreakWord, &output) != 0 &&
              psprecomp_compiled_leave(&runtime, &output) != 0,
          "delay-BREAK composed exception call did not retire");
    check(same_architectural_state(compiled, expected) &&
              output.retired_instructions == 2U &&
              compiled.cop0.epc == pc,
          "composed delay-BREAK diverged from the interpreter");
  }

  const auto compare_unaligned_indirect =
      [&](const std::uint32_t pc, const std::uint32_t word,
          const std::uint32_t old_source, const std::string& label) {
        auto expected = state_at(pc);
        expected.write_gpr(1U, old_source);
        TestMemory expected_memory;
        expected_memory.words[pc] = word;
        expected_memory.words[pc + 4U] = kAddiu;
        for (std::uint32_t count = 0U; count < 2U; ++count) {
          const auto step = interpreter.step(expected, expected_memory);
          check(step.status == pcpu::StepStatus::Retired,
                label + " interpreter reference did not retire");
          expected.retired_cycles += timing.cost(step.instruction);
        }

        auto compiled = state_at(pc);
        compiled.write_gpr(1U, old_source);
        TestMemory memory;
        memory.words[pc] = word;
        memory.words[pc + 4U] = kAddiu;
        PspCompiledRuntime runtime(compiled, memory, timing, 2U);
        auto block = block_for(compiled);
        check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                  psprecomp_compiled_execute_main_control(
                      &runtime, pc, word, &output) != 0,
              label + " exact Main indirect control did not retire");
        check(compiled.pc == pc + 4U && compiled.next_pc == old_source &&
                  compiled.in_delay_slot &&
                  compiled.fault.kind == pcpu::FaultKind::None,
              label + " rejected its unaligned target before the delay");
        check(psprecomp_compiled_begin_instruction(
                  &runtime, pc + 4U, kAddiu, &output) != 0 &&
                  psprecomp_compiled_write_gpr(
                      &runtime, 2U, 9U, &output) != 0 &&
                  psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
                  psprecomp_compiled_leave(&runtime, &output) != 0,
              label + " delay did not retire before the unaligned target");
        check(same_architectural_state(compiled, expected) &&
                  compiled.pc == old_source && !compiled.in_delay_slot &&
                  memory.fetch_count == 2U &&
                  output.retired_instructions == 2U &&
                  runtime.quiescent_for_handoff(),
              label + " source/link/delay ordering diverged from interpreter");
      };

  compare_unaligned_indirect(UINT32_C(0x7a00), kJr,
                             UINT32_C(0x8201), "JR");
  compare_unaligned_indirect(UINT32_C(0x7b00), kJalrAlias,
                             UINT32_C(0x8301), "aliasing JALR");

  for (const auto word : {UINT32_C(0x24020007)}) {
    auto state = state_at(UINT32_C(0x7c00) + (word & 4U));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[state.pc] = word;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, state.pc, word, &output) == 0,
          "wrong opcode was accepted by exact Main control");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                  "wrong exact Main control opcode exit");
    check(same_architectural_state(state, before) &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 1U &&
              memory.dispatch_release_count == 1U &&
              !memory.capture_pending && memory.fetch_count == 1U &&
              memory.load_count == 0U && memory.store_count == 0U &&
              runtime.quiescent_for_handoff(),
          "wrong exact Main control opcode retained replay or staged state");
  }

  {
    auto state = state_at(UINT32_C(0x7d00));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[state.pc] = kJ ^ 1U;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, state.pc, kJ, &output) == 0,
          "mutated exact Main control content was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                  "mutated exact Main control content exit");
    check(same_architectural_state(state, before) &&
              output.raw_word == (kJ ^ 1U) &&
              output.expected_word == kJ && memory.capture_pending &&
              memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U &&
              !runtime.quiescent_for_handoff(),
          "mutated exact Main control lost captured replay authority");
  }

  {
    auto state = state_at(UINT32_C(0x7d40));
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, state.pc, kJ, &output) == 0,
          "captured exact Main control fetch fault was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT,
                  "captured exact Main control fetch exit");
    check(same_architectural_state(state, before) &&
              output.raw_word == 0U && output.expected_word == kJ &&
              memory.capture_pending && memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              memory.dispatch_release_count == 0U &&
              !runtime.quiescent_for_handoff(),
          "exact Main control fetch fault lost captured replay authority");
  }

  for (const bool event_boundary : {false, true}) {
    auto state = state_at(event_boundary ? UINT32_C(0x7e10)
                                         : UINT32_C(0x7e00));
    if (event_boundary) {
      state.retired_cycles = 9U;
      state.next_event_deadline = 9U;
    }
    const auto before = state;
    TestMemory memory;
    memory.words[state.pc] = kJ;
    PspCompiledRuntime runtime(state, memory, timing,
                               event_boundary ? 1U : 0U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, state.pc, kJ, &output) == 0,
          "exact Main control prefetch boundary was accepted");
    expect_reason(output,
                  event_boundary
                      ? PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY
                      : PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET,
                  "exact Main control prefetch boundary exit");
    check(same_architectural_state(state, before) &&
              memory.fetch_count == 0U &&
              runtime.quiescent_for_handoff(),
          "exact Main control prefetch boundary fetched or retained state");
  }

  {
    constexpr std::uint32_t kOwner = UINT32_C(0x7f00);
    auto state = state_at(kOwner + 4U);
    state.next_pc = UINT32_C(0x9000);
    state.in_delay_slot = true;
    state.delay_slot_owner_pc = kOwner;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[state.pc] = kJ;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, state.pc, kJ, &output) == 0,
          "exact Main control was accepted in a delay slot");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT,
                  "exact Main control delay-context exit");
    check(same_architectural_state(state, before) &&
              memory.capture_pending && memory.capture_count == 1U &&
              memory.capture_abandon_count == 0U &&
              !runtime.quiescent_for_handoff(),
          "exact Main control delay rejection lost replay authority");
  }

  {
    auto state = state_at(UINT32_C(0x7f40));
    state.write_gpr(2U, UINT32_C(0x11111111));
    const auto before = state;
    TestMemory memory;
    memory.words[state.pc] = UINT32_C(0x24020007);
    PspCompiledRuntime runtime(state, memory, timing, 2U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, state.pc, UINT32_C(0x24020007), &output) != 0 &&
              psprecomp_compiled_write_gpr(
                  &runtime, 2U, UINT32_C(0x22222222), &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, state.pc, kJ, &output) == 0,
          "exact Main control accepted an active instruction");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "active-instruction exact Main control exit");
    check(same_architectural_state(state, before) &&
              state.read_gpr(2U) == UINT32_C(0x11111111) &&
              memory.fetch_count == 1U &&
              runtime.quiescent_for_handoff(),
          "exact Main control protocol rejection exposed staging");
  }

  {
    auto state = state_at(UINT32_C(0x7f80));
    const auto before = state;
    TestMemory memory;
    memory.words[state.pc] = kJ;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, state.pc + 4U, kJ, &output) == 0,
          "wrong-PC exact Main control was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_ENTRY_MISMATCH,
                  "wrong-PC exact Main control exit");
    check(same_architectural_state(state, before) &&
              memory.fetch_count == 0U &&
              runtime.quiescent_for_handoff(),
          "wrong-PC exact Main control fetched or retained state");
  }

  {
    auto state = state_at(UINT32_C(0x7fc0));
    state.core = pcpu::CoreId::MediaEngine;
    const auto before = state;
    TestMemory memory;
    memory.words[state.pc] = kJ;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_control(
                  &runtime, state.pc, kJ, &output) == 0,
          "Media Engine entered the exact Main control helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                  "exact Main control profile exit");
    check(same_architectural_state(state, before) &&
              memory.fetch_count == 0U &&
              runtime.quiescent_for_handoff(),
          "exact Main control profile rejection fetched or retained state");
  }
}

void exact_main_interrupt_control_atomic_tests() {
  constexpr std::uint32_t kMfic = UINT32_C(0x70020024);
  constexpr std::uint32_t kMtic = UINT32_C(0x70020026);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  const auto compare_one =
      [&](const std::uint32_t pc, const std::uint32_t word,
          const bool initial_enabled, const std::uint32_t gpr_value,
          const std::string& label) {
        auto expected = state_at(pc);
        expected.interrupt_control_valid = true;
        expected.interrupt_control_enabled = initial_enabled;
        expected.write_gpr(2U, gpr_value);
        TestMemory expected_memory;
        expected_memory.words[pc] = word;
        const auto step = interpreter.step(expected, expected_memory);
        check(step.status == pcpu::StepStatus::Retired,
              label + " interpreter reference did not retire");
        expected.retired_cycles += timing.cost(step.instruction);

        auto compiled = state_at(pc);
        compiled.interrupt_control_valid = true;
        compiled.interrupt_control_enabled = initial_enabled;
        compiled.write_gpr(2U, gpr_value);
        TestMemory memory;
        memory.words[pc] = word;
        PspCompiledRuntime runtime(compiled, memory, timing, 1U);
        auto block = block_for(compiled);
        check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                  psprecomp_compiled_execute_main_interrupt_control(
                      &runtime, pc, word, &output) != 0 &&
                  psprecomp_compiled_leave(&runtime, &output) != 0,
              label + " exact interrupt-control helper did not retire");
        check(same_architectural_state(compiled, expected) &&
                  memory.fetch_count == 1U && memory.load_count == 0U &&
                  memory.store_count == 0U &&
                  output.retired_instructions == 1U &&
                  runtime.quiescent_for_handoff(),
              label + " exact interrupt-control helper diverged");
      };

  compare_one(UINT32_C(0x8200), kMfic, false,
              UINT32_C(0xaaaaaaaa), "disabled MFIC");
  compare_one(UINT32_C(0x8210), kMfic, true,
              UINT32_C(0xaaaaaaaa), "enabled MFIC");
  compare_one(UINT32_C(0x8220), kMtic, true, 0U, "MTIC zero");
  compare_one(UINT32_C(0x8230), kMtic, false, 1U, "MTIC one");

  const auto expect_dynamic_rejection =
      [&](pcpu::CpuState state, const std::uint32_t word,
          const std::string& label) {
        const auto before = state;
        TestMemory memory;
        memory.words[state.pc] = word;
        PspCompiledRuntime runtime(state, memory, timing, 1U);
        auto block = block_for(state);
        check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                  psprecomp_compiled_execute_main_interrupt_control(
                      &runtime, state.pc, word, &output) == 0,
              label + " was accepted");
        expect_reason(output, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
                      label + " exit");
        check(same_architectural_state(state, before) &&
                  memory.fetch_count == 1U &&
                  runtime.quiescent_for_handoff(),
              label + " exposed effects or retained authority");
      };

  auto invalid_mfic = state_at(UINT32_C(0x8240));
  invalid_mfic.interrupt_control_enabled = true;
  invalid_mfic.write_gpr(2U, UINT32_C(0x12345678));
  expect_dynamic_rejection(invalid_mfic, kMfic,
                           "unseeded-reset MFIC");

  auto non_boolean_mtic = state_at(UINT32_C(0x8250));
  non_boolean_mtic.interrupt_control_valid = true;
  non_boolean_mtic.interrupt_control_enabled = true;
  non_boolean_mtic.write_gpr(2U, 2U);
  expect_dynamic_rejection(non_boolean_mtic, kMtic,
                           "non-boolean MTIC");

  auto user_mfic = state_at(UINT32_C(0x8260));
  user_mfic.interrupt_control_valid = true;
  user_mfic.interrupt_control_enabled = true;
  user_mfic.set_base_privilege(pcpu::PrivilegeMode::User);
  expect_dynamic_rejection(user_mfic, kMfic, "user-mode MFIC");

  {
    auto state = state_at(UINT32_C(0x8270));
    state.core = pcpu::CoreId::MediaEngine;
    const auto before = state;
    TestMemory memory;
    memory.words[state.pc] = kMfic;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_interrupt_control(
                  &runtime, state.pc, kMfic, &output) == 0,
          "Media Engine entered the exact Main interrupt-control helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                  "exact interrupt-control profile exit");
    check(same_architectural_state(state, before) &&
              memory.fetch_count == 0U &&
              runtime.quiescent_for_handoff(),
          "interrupt-control profile rejection fetched or retained state");
  }
}

void exact_main_likely_branch_atomic_tests() {
  constexpr std::uint32_t kPc = UINT32_C(0x8400);
  constexpr std::uint32_t kDelay =
      UINT32_C(0x24030009);  // addiu v1,zero,9
  constexpr std::uint32_t kBeql = UINT32_C(0x50220002);
  constexpr std::uint32_t kBnel = UINT32_C(0x5422fffe);
  constexpr std::uint32_t kBeq = UINT32_C(0x10220002);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  PspCompiledExitV1 output{};

  const auto compare_branch =
      [&](const std::uint32_t word, const std::uint32_t left,
          const std::uint32_t right, const bool expected_delay,
          const std::string& label) {
        auto expected = state_at(kPc);
        expected.write_gpr(1U, left);
        expected.write_gpr(2U, right);
        TestMemory expected_memory;
        expected_memory.words[kPc] = word;
        const auto step = interpreter.step(expected, expected_memory);
        check(step.status == pcpu::StepStatus::Retired,
              label + " interpreter reference did not retire");
        expected.retired_cycles += timing.cost(step.instruction);

        auto compiled = state_at(kPc);
        compiled.write_gpr(1U, left);
        compiled.write_gpr(2U, right);
        TestMemory memory;
        memory.words[kPc] = word;
        memory.words[kPc + 4U] = kDelay;
        PspCompiledRuntime runtime(compiled, memory, timing, 1U);
        auto block = block_for(compiled);
        std::uint32_t delay_executes = UINT32_C(0xfeedface);
        check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                  psprecomp_compiled_execute_main_likely_branch(
                      &runtime, kPc, word, &delay_executes, &output) != 0 &&
                  psprecomp_compiled_leave(&runtime, &output) != 0,
              label + " exact likely branch did not retire");
        check(delay_executes == (expected_delay ? 1U : 0U) &&
                  same_architectural_state(compiled, expected) &&
                  memory.fetch_count == 1U &&
                  output.retired_instructions == 1U &&
                  runtime.quiescent_for_handoff(),
              label + " exact likely branch diverged from interpreter");
        if (expected_delay) {
          check(compiled.pc == kPc + 4U && compiled.in_delay_slot &&
                    compiled.delay_slot_owner_pc == kPc,
                label + " did not expose the taken delay frontier");
        } else {
          check(compiled.pc == kPc + 8U &&
                    compiled.next_pc == kPc + 12U &&
                    !compiled.in_delay_slot &&
                    compiled.delay_slot_owner_pc == 0U,
                label + " did not atomically annul its delay");
        }
      };

  compare_branch(kBeql, 7U, 7U, true, "taken BEQL");
  compare_branch(kBeql, 7U, 8U, false, "annulled BEQL");
  compare_branch(kBnel, 7U, 8U, true, "taken BNEL");
  compare_branch(kBnel, 7U, 7U, false, "annulled BNEL");

  // The COP1 likely forms share the atomic taken/annul contract; their
  // condition is FCC0 with tf polarity, gated by Status.CU1.
  constexpr std::uint32_t kBc1fl = UINT32_C(0x45020002);  // bc1fl +2
  constexpr std::uint32_t kBc1tl = UINT32_C(0x45030007);  // bc1tl +7
  const auto compare_fpu_likely_branch =
      [&](const std::uint32_t word, const bool fcc0_set,
          const bool expected_delay, const std::string& label) {
        const auto seed = [&](pcpu::CpuState& state) {
          state.cop0.status |= UINT32_C(1) << 29U;
          if (fcc0_set) {
            state.cop1.fcr31 |= UINT32_C(0x00800000);
          }
        };
        auto expected = state_at(kPc);
        seed(expected);
        TestMemory expected_memory;
        expected_memory.words[kPc] = word;
        const auto step = interpreter.step(expected, expected_memory);
        check(step.status == pcpu::StepStatus::Retired,
              label + " interpreter reference did not retire");
        expected.retired_cycles += timing.cost(step.instruction);

        auto compiled = state_at(kPc);
        seed(compiled);
        TestMemory memory;
        memory.words[kPc] = word;
        memory.words[kPc + 4U] = kDelay;
        PspCompiledRuntime runtime(compiled, memory, timing, 1U);
        auto block = block_for(compiled);
        std::uint32_t delay_executes = UINT32_C(0xfeedface);
        check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                  psprecomp_compiled_execute_main_likely_branch(
                      &runtime, kPc, word, &delay_executes, &output) != 0 &&
                  psprecomp_compiled_leave(&runtime, &output) != 0,
              label + " exact COP1 likely branch did not retire");
        check(delay_executes == (expected_delay ? 1U : 0U) &&
                  same_architectural_state(compiled, expected) &&
                  output.retired_instructions == 1U &&
                  runtime.quiescent_for_handoff(),
              label + " exact COP1 likely branch diverged from interpreter");
      };

  compare_fpu_likely_branch(kBc1fl, false, true, "taken BC1FL");
  compare_fpu_likely_branch(kBc1fl, true, false, "annulled BC1FL");
  compare_fpu_likely_branch(kBc1tl, true, true, "taken BC1TL");
  compare_fpu_likely_branch(kBc1tl, false, false, "annulled BC1TL");

  {
    // A disabled COP1 declines before any decision or effect; the decision
    // output is left untouched because nothing retired.
    auto state = state_at(kPc);
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[kPc] = kBc1fl;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = UINT32_C(0xfeedface);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_likely_branch(
                  &runtime, kPc, kBc1fl, &delay_executes, &output) == 0,
          "a disabled COP1 accepted a BC1FL branch");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE,
                  "disabled-COP1 BC1FL exit reason");
    check(output.detail == 1U &&
              delay_executes == UINT32_C(0xfeedface) &&
              same_architectural_state(state, before),
          "disabled-COP1 BC1FL decided or took an effect");
  }

  {
    auto state = state_at(kPc);
    state.write_gpr(1U, 4U);
    state.write_gpr(2U, 4U);
    TestMemory memory;
    memory.words[kPc] = kBeql;
    memory.words[kPc + 4U] = kDelay;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = UINT32_C(0xfeedface);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_likely_branch(
                  &runtime, kPc, kBeql, &delay_executes, &output) != 0 &&
              psprecomp_compiled_begin_instruction(
                  &runtime, kPc + 4U, kDelay, &output) == 0,
          "one-budget taken BEQL crossed its delay frontier");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET,
                  "one-budget taken BEQL delay exit");
    check(delay_executes == 1U && output.retired_instructions == 1U &&
              state.pc == kPc + 4U && state.in_delay_slot &&
              memory.fetch_count == 1U,
          "one-budget taken BEQL fetched or retired its delay");
  }

  const auto reject_without_effect =
      [&](const std::uint32_t live_word, const std::uint32_t expected_word,
          const std::size_t budget, const PspCompiledExitReason reason,
          const std::string& label) {
        auto state = state_at(kPc);
        state.write_gpr(1U, 7U);
        state.write_gpr(2U, 7U);
        const auto before = state;
        TestMemory memory;
        memory.dispatch_enabled = true;
        memory.capture_enabled = true;
        memory.words[kPc] = live_word;
        PspCompiledRuntime runtime(state, memory, timing, budget);
        auto block = block_for(state);
        std::uint32_t delay_executes = UINT32_C(0xfeedface);
        check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
                  psprecomp_compiled_execute_main_likely_branch(
                      &runtime, kPc, expected_word, &delay_executes,
                      &output) == 0,
              label + " was accepted");
        expect_reason(output, reason, label + " exit");
        check(delay_executes == UINT32_C(0xfeedface) &&
                  same_architectural_state(state, before),
              label + " exposed a decision or architectural effect");
        return std::array<std::size_t, 3U>{
            memory.fetch_count, memory.capture_abandon_count,
            runtime.quiescent_for_handoff() ? 1U : 0U};
      };

  const auto zero_budget = reject_without_effect(
      kBeql, kBeql, 0U, PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET,
      "zero-budget BEQL");
  check(zero_budget == std::array<std::size_t, 3U>{0U, 0U, 1U},
        "zero-budget BEQL fetched or retained authority");
  for (const auto wrong : {kBeq}) {
    const auto rejected = reject_without_effect(
        wrong, wrong, 1U, PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION,
        "wrong likely-branch helper opcode");
    check(rejected == std::array<std::size_t, 3U>{1U, 1U, 1U},
          "wrong likely-branch helper opcode retained captured authority");
  }
  const auto mismatch = reject_without_effect(
      kBnel, kBeql, 1U, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
      "mutated BEQL");
  check(mismatch == std::array<std::size_t, 3U>{1U, 0U, 0U},
        "mutated BEQL lost precise captured-fetch authority");

  {
    auto state = state_at(kPc);
    const auto before = state;
    TestMemory memory;
    memory.words[kPc] = kBeql;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_likely_branch(
                  &runtime, kPc, kBeql, nullptr, &output) == 0,
          "null likely-branch decision output was accepted");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION,
                  "null likely-branch decision output");
    check(same_architectural_state(state, before) &&
              memory.fetch_count == 0U &&
              runtime.quiescent_for_handoff(),
          "null likely-branch output fetched or exposed state");
  }

  {
    constexpr std::uint32_t kOwner = kPc - 4U;
    auto state = state_at(kPc);
    state.next_pc = kPc + 0x100U;
    state.in_delay_slot = true;
    state.delay_slot_owner_pc = kOwner;
    const auto before = state;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[kPc] = kBeql;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = UINT32_C(0xfeedface);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_likely_branch(
                  &runtime, kPc, kBeql, &delay_executes, &output) == 0,
          "BEQL was accepted from a delay slot");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT,
                  "BEQL delay-context exit");
    check(delay_executes == UINT32_C(0xfeedface) &&
              same_architectural_state(state, before) &&
              memory.capture_pending && memory.capture_count == 1U,
          "BEQL delay-context rejection lost captured authority");
  }

  {
    auto state = state_at(kPc);
    state.core = pcpu::CoreId::MediaEngine;
    const auto before = state;
    TestMemory memory;
    memory.words[kPc] = kBeql;
    PspCompiledRuntime runtime(state, memory, timing, 1U);
    auto block = block_for(state);
    std::uint32_t delay_executes = UINT32_C(0xfeedface);
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
              psprecomp_compiled_execute_main_likely_branch(
                  &runtime, kPc, kBeql, &delay_executes, &output) == 0,
          "Media Engine entered Main likely-branch helper");
    expect_reason(output, PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH,
                  "Main likely-branch profile exit");
    check(delay_executes == UINT32_C(0xfeedface) &&
              same_architectural_state(state, before) &&
              memory.fetch_count == 0U &&
              runtime.quiescent_for_handoff(),
          "Main likely-branch profile rejection fetched or exposed state");
  }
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

  TestMemory active_clock_memory;
  active_clock_memory.words[kPc] = kStore;
  auto active_clock_state = state_at(kPc);
  active_clock_state.count_active_cycles_valid = true;
  active_clock_state.count_active_cycles = 4U;
  const auto active_clock_before = active_clock_state;
  PspCompiledRuntime active_clock_runtime(active_clock_state,
                                          active_clock_memory, timing, 1U);
  block = block_for(active_clock_state);
  check(psprecomp_compiled_enter(&active_clock_runtime, &block, &output) == 0,
        "active Count-bound state entered compiled runtime");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "active Count-bound compiled refusal");
  check(active_clock_memory.dispatch_begin_count == 0U &&
            active_clock_memory.fetch_count == 0U &&
            same_architectural_state(active_clock_state, active_clock_before),
        "active Count-bound compiled refusal reached memory or changed state");

  TestMemory exception_profile_memory;
  exception_profile_memory.words[kPc] = kStore;
  auto exception_profile_state = state_at(kPc);
  exception_profile_state.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  exception_profile_state.cop0.control25_valid = true;
  const auto exception_profile_before = exception_profile_state;
  PspCompiledRuntime exception_profile_runtime(
      exception_profile_state, exception_profile_memory, timing, 1U);
  block = block_for(exception_profile_state);
  check(psprecomp_compiled_enter(&exception_profile_runtime, &block, &output) == 0,
        "ExceptionMan profile state entered compiled runtime");
  expect_reason(output, PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                "ExceptionMan profile compiled refusal");
  check(exception_profile_memory.dispatch_begin_count == 0U &&
            exception_profile_memory.fetch_count == 0U &&
            same_architectural_state(exception_profile_state,
                                     exception_profile_before),
        "ExceptionMan profile compiled refusal reached memory or changed state");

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
  synchronization_requires_dedicated_compiled_abi();
  bltzall_atomic_execution_tests();
  bgezall_atomic_execution_tests();
  fetch_precedes_decode_and_gate();
  load_word_and_retire_tests();
  exact_main_lw_sw_atomic_tests();
  exact_main_lwl_atomic_tests();
  exact_main_lwr_atomic_tests();
  exact_main_swl_swr_atomic_tests();
  exact_main_cop1_memory_atomic_tests();
  exact_main_cop1_transport_atomic_tests();
  exact_main_hilo_atomic_tests();
  exact_main_exception_atomic_tests();
  exact_main_trapping_arith_atomic_tests();
  exact_main_cop0_read_atomic_tests();
  exact_main_cop0_control_atomic_tests();
  exact_main_barrier_atomic_tests();
  exact_main_control_atomic_tests();
  exact_main_interrupt_control_atomic_tests();
  exact_main_likely_branch_atomic_tests();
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
