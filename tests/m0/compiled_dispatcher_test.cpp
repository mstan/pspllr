#include "compiled_dispatcher.hpp"
#include "machine_memory.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;
namespace pmem = psprecomp::memory;

namespace {

constexpr std::uint32_t kEntry = UINT32_C(0x08001000);

void require(const bool condition, const char* const message) {
  if (!condition) {
    std::cerr << "compiled dispatcher test failed: " << message << '\n';
    std::exit(1);
  }
}

class TestMemory final : public pcpu::Memory {
 public:
  pcpu::MemoryCapabilityStatus begin_dispatch(
      const void* owner, std::uint64_t, const pcpu::CpuState&,
      pcpu::MemoryDispatchToken&) noexcept override {
    if (!dispatch_enabled) return pcpu::MemoryCapabilityStatus::Unsupported;
    active_owner = owner;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  bool dispatch_active(const void* owner, const pcpu::MemoryDispatchToken&,
                       const pcpu::CpuState&) const noexcept override {
    return dispatch_enabled && owner == active_owner;
  }

  pcpu::MemoryCapabilityStatus release_dispatch(
      const void* owner,
      const pcpu::MemoryDispatchToken&) noexcept override {
    ++release_attempts;
    if (!dispatch_enabled || owner != active_owner || reject_release) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    capture_pending = false;
    active_owner = nullptr;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus dispatch_barrier(
      const pcpu::MemoryBarrierReason reason) noexcept override {
    barrier_reasons.push_back(reason);
    capture_pending = false;
    active_owner = nullptr;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus capture_compiled_fetch(
      const void* owner, const pcpu::MemoryDispatchToken&,
      const pcpu::CpuState& state, const std::uint32_t address,
      pcpu::CapturedFetchTicket& ticket, bool& fetched, std::uint32_t& value,
      pcpu::MemoryFault& fault) override {
    if (!capture_enabled) return pcpu::MemoryCapabilityStatus::Unsupported;
    if (owner != active_owner || capture_pending || address != state.pc) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    std::uint32_t local{};
    pcpu::MemoryFault local_fault;
    const bool local_fetched = fetch_u32(state, address, local, local_fault);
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
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus accept_captured_fetch(
      const void* owner, const pcpu::MemoryDispatchToken&,
      const pcpu::CapturedFetchTicket& ticket, const pcpu::CpuState& state,
      const std::uint32_t address,
      pcpu::CapturedFetchOutcome& outcome) noexcept override {
    if (!capture_pending || owner != active_owner || owner != captured_owner ||
        &ticket != captured_ticket || address != captured_address ||
        !pcpu::same_cpu_state(state, captured_state)) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    const auto accepted = captured_outcome;
    capture_pending = false;
    active_owner = nullptr;
    outcome = accepted;
    if (corrupt_accepted_outcome) outcome.word ^= 1U;
    ++accepted_fetches;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus abandon_captured_fetch(
      const void* owner,
      const pcpu::CapturedFetchTicket& ticket) noexcept override {
    if (!capture_pending || owner != captured_owner ||
        &ticket != captured_ticket) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    capture_pending = false;
    ++abandoned_fetches;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    ++fetches;
    if (throw_on_fetch) throw std::runtime_error("captured fetch exception");
    if (reject_fetch) {
      fault = {fetch_fault_kind, fetch_fault_address == 0U ? address
                                                           : fetch_fault_address,
               "rejected fetch"};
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

  bool load(const pcpu::CpuState&, const std::uint32_t address,
            const std::uint32_t size, std::uint32_t& value,
            pcpu::MemoryFault& fault) override {
    ++loads;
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
    ++stores;
    if (throw_on_store) throw std::runtime_error("replay store exception");
    if (fail_first_store && stores == 1U) {
      fault = {pcpu::MemoryFaultKind::BusError, address,
               "first store rejected"};
      return false;
    }
    if (size != 4U || (address & 3U) != 0U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address, "bad store"};
      return false;
    }
    words[address] = value;
    return true;
  }

  bool load_u32x4(const pcpu::CpuState& state, const std::uint32_t address,
                  std::array<std::uint32_t, 4>& values,
                  pcpu::MemoryFault& fault) override {
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      if (!load(state, address + index * 4U, 4U, values[index], fault)) {
        return false;
      }
    }
    return true;
  }

  bool store_u32x4(const pcpu::CpuState& state,
                   const std::uint32_t address,
                   const std::array<std::uint32_t, 4>& values,
                   pcpu::MemoryFault& fault) override {
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      if (!store(state, address + index * 4U, values[index], 4U, fault)) {
        return false;
      }
    }
    return true;
  }

  std::unordered_map<std::uint32_t, std::uint32_t> words;
  std::size_t fetches{};
  std::size_t loads{};
  std::size_t stores{};
  const void* active_owner{};
  std::size_t release_attempts{};
  bool dispatch_enabled{};
  bool reject_release{};
  bool throw_on_store{};
  bool fail_first_store{};
  bool throw_on_fetch{};
  bool reject_fetch{};
  bool corrupt_accepted_outcome{};
  pcpu::MemoryFaultKind fetch_fault_kind{pcpu::MemoryFaultKind::BusError};
  std::uint32_t fetch_fault_address{};
  bool capture_enabled{};
  std::vector<pcpu::MemoryBarrierReason> barrier_reasons;
  bool capture_pending{};
  const void* captured_owner{};
  const pcpu::CapturedFetchTicket* captured_ticket{};
  pcpu::CpuState captured_state{pcpu::CoreId::Main};
  std::uint32_t captured_address{};
  pcpu::CapturedFetchOutcome captured_outcome{};
  std::size_t accepted_fetches{};
  std::size_t abandoned_fetches{};
};

pcpu::ExecutionProvenance provenance() {
  return {"dispatch-test", "text", "entry", "digest", "fixture", 7U};
}

PspCompiledBlockV1 block(const std::uint32_t pc = kEntry) {
  return {PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,
          sizeof(PspCompiledBlockV1),
          pc,
          pc + 4U,
          0U,
          PSPRECOMP_COMPILED_PROFILE_MAIN,
          0U,
          0U,
          7U,
          "dispatch-test",
          "text",
          "entry",
          "digest",
          "fixture"};
}

pdispatch::CompiledArtifactSpec artifact(
    const pdispatch::CompiledImplementationId id = 1U,
    const std::uint32_t entry_pc = kEntry) {
  return {"dispatch-test-artifact",
          pcpu::CoreId::Main,
          provenance(),
          {{entry_pc, entry_pc + 8U}},
          {{id, entry_pc, entry_pc + 4U, 0U, false}}};
}

pdispatch::CompiledArtifactSpec delay_artifact(
    const pdispatch::CompiledImplementationId id = 1U) {
  auto delayed = artifact(id);
  delayed.entries[0].next_pc = kEntry + 0x100U;
  delayed.entries[0].delay_slot_owner_pc = kEntry - 4U;
  delayed.entries[0].in_delay_slot = true;
  return delayed;
}

enum class AdapterMode {
  OneInstruction,
  EventAfterOne,
  ContentMismatch,
  MismatchAfterOne,
  FetchFaultAfterOne,
  MutatedMismatch,
  UnsupportedSyscall,
  ControlInDelaySlot,
  MutatedPostFetchReason,
  MutatedPostFetchDetail,
  MutatedPostFetchRaw,
  MutatedPostFetchExpected,
  FetchFaultInDelaySlot,
  MutatedFetchReason,
  MutatedFetchDetail,
  MutatedFetchAddress,
  MutatedFetchRaw,
  MutatedFetchExpected,
  UnsupportedLikely,
  UnsupportedUnknown,
  UnsupportedCache,
  UnsupportedCacheInDelaySlot,
  MisalignedStore,
  MisalignedStoreInDelaySlot,
  MismatchedStoreCall,
  MismatchedStoreSize,
  AlignedStoreFailure,
  MutatedStoreReason,
  MutatedStoreDetail,
  MutatedStoreAddress,
  MutatedStoreRaw,
  MutatedStoreExpected,
  MisalignedLoad,
  MisalignedLoadInDelaySlot,
  MismatchedLoadCall,
  AlignedLoadFailure,
  MutatedLoadReason,
  MutatedLoadDetail,
  MutatedLoadAddress,
  MutatedLoadRaw,
  MutatedLoadExpected,
  // A trapping SUB that overflows. The compiled tier declines rather than
  // entering the exception, so the dispatcher must replay it.
  ArithmeticOverflow,
  MutatedOverflowRaw,
  LyingActive,
  MalformedOutput,
  WrongConvention,
  FabricatedRetirement,
  ZeroProgressEvent,
  MutateMediaEngine,
};

class TestProgram final : public pdispatch::CompiledProgramAdapter {
 public:
  explicit TestProgram(const AdapterMode supplied_mode,
                       const pdispatch::CompiledImplementationId id = 1U,
                       const std::uint32_t entry_pc = kEntry)
      : mode(supplied_mode), descriptor(block(entry_pc)) {
    if (mode == AdapterMode::ControlInDelaySlot ||
        mode == AdapterMode::FetchFaultInDelaySlot ||
        mode == AdapterMode::MisalignedStoreInDelaySlot ||
        mode == AdapterMode::MisalignedLoadInDelaySlot ||
        mode == AdapterMode::UnsupportedCacheInDelaySlot) {
      descriptor.entry_next_pc = kEntry + 0x100U;
      descriptor.entry_in_delay_slot = 1U;
      descriptor.entry_delay_slot_owner_pc = kEntry - 4U;
    }
    spans[0] = {entry_pc, entry_pc + 8U};
    entries[0] = {id, 0U, &descriptor};
    artifacts[0] = {"dispatch-test-artifact",
                    PSPRECOMP_COMPILED_PROFILE_MAIN,
                    1U,
                    spans.data(),
                    1U,
                    0U,
                    entries.data()};
    program_manifest = {PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION,
                        sizeof(PspCompiledProgramManifestV1), 1U, 0U,
                        artifacts.data()};
  }

  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return &program_manifest;
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId id,
      PspCompiledRuntime& runtime, PspCompiledExitV1& output) noexcept override {
    ++calls;
    last_id = id;
    if (mode == AdapterMode::MalformedOutput) {
      output.reason = PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE;
      return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 1};
    }
    if (mode == AdapterMode::FabricatedRetirement ||
        mode == AdapterMode::ZeroProgressEvent) {
      output = {};
      output.abi_version = PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION;
      output.struct_size = sizeof(output);
      output.reason = mode == AdapterMode::FabricatedRetirement
                          ? PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE
                          : PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY;
      output.pc = kEntry;
      output.next_pc = kEntry + 4U;
      output.retired_instructions =
          mode == AdapterMode::FabricatedRetirement ? 1U : 0U;
      return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED,
              mode == AdapterMode::FabricatedRetirement ? 1 : 0};
    }
    if (psprecomp_compiled_enter(&runtime, &descriptor, &output) == 0) {
      return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
    }
    if (mode == AdapterMode::LyingActive) {
      output = {};
      output.abi_version = PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION;
      output.struct_size = sizeof(output);
      output.reason = PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE;
      output.pc = kEntry;
      output.next_pc = kEntry + 4U;
      output.retired_instructions = 1U;
      return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 1};
    }
    std::uint32_t expected = 0U;
    if (mode == AdapterMode::ContentMismatch ||
        mode == AdapterMode::MutatedMismatch) {
      expected = UINT32_C(0x24010001);
    } else if (mode == AdapterMode::UnsupportedSyscall ||
               mode == AdapterMode::MutatedPostFetchReason ||
               mode == AdapterMode::MutatedPostFetchDetail ||
               mode == AdapterMode::MutatedPostFetchRaw ||
               mode == AdapterMode::MutatedPostFetchExpected) {
      expected = UINT32_C(0x0000000c);
    } else if (mode == AdapterMode::ControlInDelaySlot) {
      expected = UINT32_C(0x03e00008);
    } else if (mode == AdapterMode::UnsupportedLikely) {
      expected = UINT32_C(0x50000000);  // beql zero,zero,0
    } else if (mode == AdapterMode::UnsupportedUnknown) {
      expected = UINT32_C(0xffffffff);
    } else if (mode == AdapterMode::UnsupportedCache ||
               mode == AdapterMode::UnsupportedCacheInDelaySlot) {
      expected = UINT32_C(0xbc080000);
    } else if (mode == AdapterMode::MisalignedStore ||
               mode == AdapterMode::MisalignedStoreInDelaySlot ||
               mode == AdapterMode::MismatchedStoreCall ||
               mode == AdapterMode::MismatchedStoreSize ||
               mode == AdapterMode::AlignedStoreFailure ||
               mode == AdapterMode::MutatedStoreReason ||
               mode == AdapterMode::MutatedStoreDetail ||
               mode == AdapterMode::MutatedStoreAddress ||
               mode == AdapterMode::MutatedStoreRaw ||
               mode == AdapterMode::MutatedStoreExpected) {
      expected = UINT32_C(0xac220001);  // sw v0,1(at)
    } else if (mode == AdapterMode::MisalignedLoad ||
               mode == AdapterMode::MisalignedLoadInDelaySlot ||
               mode == AdapterMode::MismatchedLoadCall ||
               mode == AdapterMode::AlignedLoadFailure ||
               mode == AdapterMode::MutatedLoadReason ||
               mode == AdapterMode::MutatedLoadDetail ||
               mode == AdapterMode::MutatedLoadAddress ||
               mode == AdapterMode::MutatedLoadRaw ||
               mode == AdapterMode::MutatedLoadExpected) {
      expected = UINT32_C(0x8c220001);  // lw v0,1(at)
    } else if (mode == AdapterMode::ArithmeticOverflow ||
               mode == AdapterMode::MutatedOverflowRaw) {
      expected = UINT32_C(0x00851022);  // sub v0,a0,a1
    }
    if (mode == AdapterMode::AlignedStoreFailure) {
      expected = UINT32_C(0xac220000);  // sw v0,0(at)
    }
    if (mode == AdapterMode::AlignedLoadFailure) {
      expected = UINT32_C(0x8c220000);  // lw v0,0(at)
    }
    // The trapping-arithmetic operation owns a whole instruction, beginning it
    // itself, so it runs instead of the generic begin below rather than after
    // it the way the fine-grained load and store helpers do.
    if (mode == AdapterMode::ArithmeticOverflow ||
        mode == AdapterMode::MutatedOverflowRaw) {
      if (psprecomp_compiled_execute_main_trapping_arith(
              &runtime, descriptor.entry_pc, expected, &output) == 0) {
        require(output.reason ==
                    PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW,
                "the overflowing SUB declined for the wrong reason");
        if (mode == AdapterMode::MutatedOverflowRaw) {
          output.raw_word ^= 1U;
        }
        return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
      }
      require(false, "overflowing generated SUB did not decline");
    }
    if (psprecomp_compiled_begin_instruction(&runtime, descriptor.entry_pc,
                                              expected,
                                              &output) == 0) {
      if (mode == AdapterMode::MutatedMismatch &&
          output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH) {
        output.raw_word ^= 1U;
      }
      if (mode == AdapterMode::MutatedPostFetchReason) {
        output.reason = PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT;
      } else if (mode == AdapterMode::MutatedPostFetchDetail) {
        output.detail = 1U;
      } else if (mode == AdapterMode::MutatedPostFetchRaw) {
        output.raw_word ^= 1U;
      } else if (mode == AdapterMode::MutatedPostFetchExpected) {
        output.expected_word ^= 1U;
      } else if (mode == AdapterMode::MutatedFetchReason) {
        output.reason = PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH;
      } else if (mode == AdapterMode::MutatedFetchDetail) {
        output.detail ^= 1U;
      } else if (mode == AdapterMode::MutatedFetchAddress) {
        output.address ^= 4U;
      } else if (mode == AdapterMode::MutatedFetchRaw) {
        output.raw_word ^= 1U;
      } else if (mode == AdapterMode::MutatedFetchExpected) {
        output.expected_word ^= 1U;
      }
      return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
    }
    if (mode == AdapterMode::MisalignedStore ||
        mode == AdapterMode::MisalignedStoreInDelaySlot ||
        mode == AdapterMode::MismatchedStoreCall ||
        mode == AdapterMode::MismatchedStoreSize ||
        mode == AdapterMode::MutatedStoreReason ||
        mode == AdapterMode::MutatedStoreDetail ||
        mode == AdapterMode::MutatedStoreAddress ||
        mode == AdapterMode::MutatedStoreRaw ||
        mode == AdapterMode::MutatedStoreExpected) {
      if (psprecomp_compiled_write_gpr(
              &runtime, 7U, UINT32_C(0x77777777), &output) == 0) {
        return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
      }
      const auto store_address =
          mode == AdapterMode::MismatchedStoreCall
              ? UINT32_C(0x2005)
              : UINT32_C(0x2001);
      const auto store_size =
          mode == AdapterMode::MismatchedStoreSize ? 2U : 4U;
      if (psprecomp_compiled_store(
              &runtime, store_address, 0U, store_size, &output) == 0) {
        if (mode == AdapterMode::MutatedStoreReason) {
          output.reason = PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH;
        } else if (mode == AdapterMode::MutatedStoreDetail) {
          output.detail = static_cast<std::uint32_t>(
              pcpu::MemoryFaultKind::BusError);
        } else if (mode == AdapterMode::MutatedStoreAddress) {
          output.address ^= 4U;
        } else if (mode == AdapterMode::MutatedStoreRaw) {
          output.raw_word ^= 1U;
        } else if (mode == AdapterMode::MutatedStoreExpected) {
          output.expected_word ^= 1U;
        }
        return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
      }
      require(false, "misaligned generated store did not exit");
    }
    if (mode == AdapterMode::MisalignedLoad ||
        mode == AdapterMode::MisalignedLoadInDelaySlot ||
        mode == AdapterMode::MismatchedLoadCall ||
        mode == AdapterMode::AlignedLoadFailure ||
        mode == AdapterMode::MutatedLoadReason ||
        mode == AdapterMode::MutatedLoadDetail ||
        mode == AdapterMode::MutatedLoadAddress ||
        mode == AdapterMode::MutatedLoadRaw ||
        mode == AdapterMode::MutatedLoadExpected) {
      const auto load_address =
          mode == AdapterMode::MismatchedLoadCall
              ? UINT32_C(0x2005)
              : mode == AdapterMode::AlignedLoadFailure
                    ? UINT32_C(0x2000)
                    : UINT32_C(0x2001);
      if (psprecomp_compiled_load_word_and_retire(
              &runtime, load_address, &output) == 0) {
        if (mode == AdapterMode::MutatedLoadReason) {
          output.reason = PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH;
        } else if (mode == AdapterMode::MutatedLoadDetail) {
          output.detail = static_cast<std::uint32_t>(
              pcpu::MemoryFaultKind::BusError);
        } else if (mode == AdapterMode::MutatedLoadAddress) {
          output.address ^= 4U;
        } else if (mode == AdapterMode::MutatedLoadRaw) {
          output.raw_word ^= 1U;
        } else if (mode == AdapterMode::MutatedLoadExpected) {
          output.expected_word ^= 1U;
        }
        return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
      }
      require(false, "faulting generated load did not exit");
    }
    if (mode == AdapterMode::AlignedStoreFailure) {
      if (psprecomp_compiled_store(
              &runtime, UINT32_C(0x2000), UINT32_C(0x12345678), 4U,
              &output) == 0) {
        return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
      }
      if (psprecomp_compiled_retire_linear(&runtime, &output) == 0) {
        return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
      }
      require(false, "rejected aligned generated store retired");
    }
    if (psprecomp_compiled_retire_linear(&runtime, &output) == 0) {
      return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
    }
    if (mode == AdapterMode::EventAfterOne) {
      if (psprecomp_compiled_begin_instruction(
              &runtime, kEntry + 4U, UINT32_C(0), &output) == 0) {
        return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
      }
      require(false, "event boundary was not observed by generated code");
    }
    if (mode == AdapterMode::MismatchAfterOne ||
        mode == AdapterMode::FetchFaultAfterOne) {
      if (psprecomp_compiled_begin_instruction(
              &runtime, kEntry + 4U, UINT32_C(0x24010001), &output) == 0) {
        return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
      }
      require(false, "second-instruction content mismatch was not observed");
    }
    const auto result = psprecomp_compiled_leave(&runtime, &output);
    if (mode == AdapterMode::MutateMediaEngine &&
        media_engine_to_mutate != nullptr) {
      media_engine_to_mutate->gpr[3] = 99U;
    }
    return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED,
            mode == AdapterMode::WrongConvention ? 0 : result};
  }

  AdapterMode mode;
  PspCompiledBlockV1 descriptor;
  std::array<PspCompiledGuestSpanV1, 1> spans{};
  std::array<PspCompiledManifestEntryV1, 1> entries{};
  std::array<PspCompiledArtifactManifestV1, 1> artifacts{};
  PspCompiledProgramManifestV1 program_manifest{};
  std::size_t calls{};
  pdispatch::CompiledImplementationId last_id{};
  pcpu::CpuState* media_engine_to_mutate{};
};

class TwoBlockProgram final : public pdispatch::CompiledProgramAdapter {
 public:
  TwoBlockProgram() {
    descriptors[0] = block(kEntry);
    descriptors[0].edge = "root-edge";
    descriptors[1] = block(kEntry + 4U);
    descriptors[1].edge = "child-edge";
    spans[0] = {kEntry, kEntry + 4U};
    spans[1] = {kEntry + 4U, kEntry + 8U};
    entries[0] = {701U, 0U, &descriptors[0]};
    entries[1] = {702U, 0U, &descriptors[1]};
    artifacts[0] = {
        "two-block-root", PSPRECOMP_COMPILED_PROFILE_MAIN,
        1U, &spans[0], 1U, 0U, &entries[0]};
    artifacts[1] = {
        "two-block-child", PSPRECOMP_COMPILED_PROFILE_MAIN,
        1U, &spans[1], 1U, 0U, &entries[1]};
    program_manifest = {
        PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION,
        sizeof(PspCompiledProgramManifestV1), 2U, 0U,
        artifacts.data()};
  }

  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return &program_manifest;
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId id,
      PspCompiledRuntime& runtime,
      PspCompiledExitV1& output) noexcept override {
    const PspCompiledBlockV1* descriptor = nullptr;
    if (id == 701U) {
      descriptor = &descriptors[0];
    } else if (id == 702U) {
      descriptor = &descriptors[1];
    } else {
      return {PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID, 0};
    }
    ids.push_back(id);
    if (psprecomp_compiled_enter(&runtime, descriptor, &output) == 0 ||
        psprecomp_compiled_begin_instruction(
            &runtime, descriptor->entry_pc, 0U, &output) == 0 ||
        psprecomp_compiled_retire_linear(&runtime, &output) == 0) {
      return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
    }
    return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED,
            psprecomp_compiled_leave(&runtime, &output)};
  }

  std::array<PspCompiledBlockV1, 2U> descriptors{};
  std::array<PspCompiledGuestSpanV1, 2U> spans{};
  std::array<PspCompiledManifestEntryV1, 2U> entries{};
  std::array<PspCompiledArtifactManifestV1, 2U> artifacts{};
  PspCompiledProgramManifestV1 program_manifest{};
  std::vector<pdispatch::CompiledImplementationId> ids;
};

class TestHooks final : public pcpu::SchedulerHooks {
 public:
  bool before_barrier(pcpu::BarrierReason, pcpu::CoreId, pcpu::CoreId,
                      std::uint64_t) noexcept override {
    return accept_barriers;
  }

  void deliver_event(const pcpu::ScheduledEvent&, pcpu::CpuState& main,
                     pcpu::CpuState& media_engine) noexcept override {
    ++events;
    delivered_main_gpr2 = main.read_gpr(2U);
    delivered_main_pc = main.pc;
    delivered_main_cause = main.cop0.cause;
    delivered_main_epc = main.cop0.epc;
    delivered_main_bad_virtual_address = main.cop0.bad_virtual_address;
    if (raise_main_interrupt) main.cop0.cause |= UINT32_C(1) << 10U;
    if (wake_media_engine) media_engine.runnable = true;
  }

  std::size_t events{};
  std::uint32_t delivered_main_gpr2{};
  std::uint32_t delivered_main_pc{};
  std::uint32_t delivered_main_cause{};
  std::uint32_t delivered_main_epc{};
  std::uint32_t delivered_main_bad_virtual_address{};
  bool wake_media_engine{};
  bool raise_main_interrupt{};
  bool accept_barriers{true};
};

class StopAtPcBoundary final : public pcpu::InstructionBoundary {
 public:
  explicit StopAtPcBoundary(const std::uint32_t pc) : pc_(pc) {}

  bool stop_before(const pcpu::CoreId core,
                   const pcpu::CpuState& state) noexcept override {
    ++calls;
    return core == pcpu::CoreId::Main && state.pc == pc_;
  }

  std::size_t calls{};

 private:
  std::uint32_t pc_{};
};

struct Fixture final {
  explicit Fixture(const AdapterMode mode,
                   const pdispatch::CompiledImplementationId id = 1U)
      : main(pcpu::CoreId::Main, kEntry),
        media_engine(pcpu::CoreId::MediaEngine),
        registry({mode == AdapterMode::ControlInDelaySlot ||
                           mode == AdapterMode::FetchFaultInDelaySlot ||
                           mode == AdapterMode::MisalignedStoreInDelaySlot ||
                           mode == AdapterMode::MisalignedLoadInDelaySlot ||
                           mode == AdapterMode::UnsupportedCacheInDelaySlot
                       ? delay_artifact()
                       : artifact()}),
        program(mode, id),
        dispatcher(registry, program) {
    main.provenance = provenance();
    if (mode == AdapterMode::MisalignedStore ||
        mode == AdapterMode::MisalignedStoreInDelaySlot ||
        mode == AdapterMode::MismatchedStoreCall ||
        mode == AdapterMode::MismatchedStoreSize ||
        mode == AdapterMode::MutatedStoreReason ||
        mode == AdapterMode::MutatedStoreDetail ||
        mode == AdapterMode::MutatedStoreAddress ||
        mode == AdapterMode::MutatedStoreRaw ||
        mode == AdapterMode::MutatedStoreExpected) {
      main.write_gpr(1U, UINT32_C(0x2000));
    }
    if (mode == AdapterMode::MisalignedLoad ||
        mode == AdapterMode::MisalignedLoadInDelaySlot ||
        mode == AdapterMode::MismatchedLoadCall ||
        mode == AdapterMode::AlignedLoadFailure ||
        mode == AdapterMode::MutatedLoadReason ||
        mode == AdapterMode::MutatedLoadDetail ||
        mode == AdapterMode::MutatedLoadAddress ||
        mode == AdapterMode::MutatedLoadRaw ||
        mode == AdapterMode::MutatedLoadExpected) {
      main.write_gpr(1U, UINT32_C(0x2000));
    }
    if (mode == AdapterMode::ArithmeticOverflow ||
        mode == AdapterMode::MutatedOverflowRaw) {
      // INT_MIN - 1 overflows.
      main.write_gpr(4U, UINT32_C(0x80000000));
      main.write_gpr(5U, UINT32_C(1));
    }
    if (mode == AdapterMode::ControlInDelaySlot ||
        mode == AdapterMode::FetchFaultInDelaySlot ||
        mode == AdapterMode::MisalignedStoreInDelaySlot ||
        mode == AdapterMode::MisalignedLoadInDelaySlot ||
        mode == AdapterMode::UnsupportedCacheInDelaySlot) {
      main.next_pc = kEntry + 0x100U;
      main.in_delay_slot = true;
      main.delay_slot_owner_pc = kEntry - 4U;
    }
    media_engine.runnable = false;
    memory.words[kEntry] = 0U;
    memory.words[kEntry + 4U] = 0U;
    memory.words[kEntry + 8U] = 0U;
    if (mode == AdapterMode::ArithmeticOverflow ||
        mode == AdapterMode::MutatedOverflowRaw) {
      // The captured fetch must return the real instruction, because the replay
      // re-executes exactly the word that was fetched.
      memory.words[kEntry] = UINT32_C(0x00851022);  // sub v0,a0,a1
    }
  }

  pcpu::CpuState main;
  pcpu::CpuState media_engine;
  TestMemory memory;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  pcpu::CooperativeScheduler scheduler;
  pdispatch::CompiledBlockRegistry registry;
  TestProgram program;
  pdispatch::SingleMainCompiledDispatcher dispatcher;
};

void test_arithmetic_overflow_replays_into_the_interpreter() {
  // The compiled tier computes the overflow but declines to enter the guest
  // exception, so the dispatcher must replay the retained fetch and let the
  // interpreter perform the architectural entry. This is the end-to-end proof
  // that exception entry stays in exactly one place.
  {
    Fixture fixture(AdapterMode::ArithmeticOverflow);
    // Both flags are required. The fetch is only captured while dispatch is
    // claimed, so without dispatch_enabled the capture is skipped silently and
    // the decline degrades to an ordinary terminal exit with nothing to replay.
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;

    // Reference: the same instruction stepped directly by the interpreter.
    pcpu::CpuState reference(pcpu::CoreId::Main, kEntry);
    reference.provenance = provenance();
    reference.write_gpr(4U, UINT32_C(0x80000000));
    reference.write_gpr(5U, UINT32_C(1));
    TestMemory reference_memory;
    reference_memory.words[kEntry] = UINT32_C(0x00851022);
    const auto reference_step =
        fixture.interpreter.step(reference, reference_memory);
    require(reference_step.status == pcpu::StepStatus::ExceptionEntered,
            "overflow reference did not enter the exception");
    // The dispatcher, not the interpreter, accounts the replayed instruction's
    // cost, so the reference has to do the same to be comparable.
    reference.retired_cycles += fixture.timing.cost(reference_step.instruction);

    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(fixture.memory.capture_pending ||
                result.reason !=
                    pdispatch::CompiledDispatchStopReason::CompiledExit,
            "the overflow declined without ever capturing the fetch");
    require(result.reason != pdispatch::CompiledDispatchStopReason::CompiledExit,
            "the overflow replay was refused by the attestation");
    require(result.reason !=
                pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation,
            "the overflow replay tripped a protocol violation");
    require(result.instructions == 1U,
            "the replayed overflow was not accounted as one instruction");
    require(pcpu::same_cpu_state(fixture.main, reference),
            "the replayed overflow diverged from a direct interpreter step");
    // The interpreter, not the compiled tier, wrote the exception state.
    require(fixture.main.cop0.epc == kEntry,
            "the overflow replay did not record the faulting pc in EPC");
    require(fixture.main.pending_exception,
            "the overflow replay did not leave a pending exception");
  }

  // A tampered exit record is refused by the attestation and never replays.
  {
    Fixture fixture(AdapterMode::MutatedOverflowRaw);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    const auto before = fixture.main;
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    // Tampering is escalated rather than merely declined: the refused replay
    // leaves the captured fetch outstanding, so the runtime is not quiescent
    // and the dispatcher reports a protocol violation instead of an ordinary
    // terminal exit.
    require(result.reason ==
                pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation,
            "a tampered overflow exit was replayed instead of refused");
    require(result.instructions == 0U,
            "a refused overflow replay still counted an instruction");
    require(pcpu::same_cpu_state(fixture.main, before),
            "a refused overflow replay still changed architectural state");
  }
}

void test_compiled_then_exact_interpreter_miss() {
  Fixture fixture(AdapterMode::OneInstruction);
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 2U, fixture.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget,
          "mixed compiled/interpreter run did not exhaust its budget");
  require(result.instructions == 2U && fixture.main.pc == kEntry + 8U,
          "mixed run did not retire exactly two instructions");
  require(fixture.program.calls == 1U && fixture.program.last_id == 1U,
          "registry ID was not invoked exactly once");
  require(fixture.memory.fetches == 2U,
          "compiled hit and exact one-instruction miss fetched incorrectly");
}

void test_exact_successor_binding_redispatches_distinct_provenance() {
  auto root_provenance = provenance();
  root_provenance.edge = "root-edge";
  auto child_provenance = provenance();
  child_provenance.edge = "child-edge";
  const std::vector<pdispatch::CompiledArtifactSpec> specs{
      {"two-block-root",
       pcpu::CoreId::Main,
       root_provenance,
       {{kEntry, kEntry + 4U}},
       {{701U, kEntry, kEntry + 4U, 0U, false}}},
      {"two-block-child",
       pcpu::CoreId::Main,
       child_provenance,
       {{kEntry + 4U, kEntry + 8U}},
       {{702U, kEntry + 4U, kEntry + 8U, 0U, false}}},
  };
  pdispatch::CompiledBlockRegistry registry(specs);
  pdispatch::CompiledSuccessorBindings successors(
      registry, {{701U, 702U}});
  TwoBlockProgram program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(
      registry, program, &successors);
  pcpu::CpuState main(pcpu::CoreId::Main, kEntry);
  main.provenance = root_provenance;
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  TestMemory memory;
  memory.words[kEntry] = 0U;
  memory.words[kEntry + 4U] = 0U;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  pcpu::CooperativeScheduler scheduler;
  const auto result = dispatcher.run(
      main, media_engine, memory, interpreter, scheduler, 2U, timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 2U &&
              result.successor_bindings == 1U &&
              program.ids ==
                  std::vector<pdispatch::CompiledImplementationId>{
                      701U, 702U} &&
              main.pc == kEntry + 8U &&
              main.provenance.edge == "child-edge",
          "exact successor did not bind and redispatch the child artifact");

  TwoBlockProgram fallback_program;
  pdispatch::SingleMainCompiledDispatcher fallback_dispatcher(
      registry, fallback_program);
  pcpu::CpuState fallback_main(pcpu::CoreId::Main, kEntry);
  fallback_main.provenance = root_provenance;
  pcpu::CpuState fallback_media(pcpu::CoreId::MediaEngine);
  fallback_media.runnable = false;
  TestMemory fallback_memory;
  fallback_memory.words[kEntry] = 0U;
  fallback_memory.words[kEntry + 4U] = 0U;
  pcpu::CooperativeScheduler fallback_scheduler;
  const auto fallback = fallback_dispatcher.run(
      fallback_main, fallback_media, fallback_memory, interpreter,
      fallback_scheduler, 2U, timing);
  require(fallback.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              fallback.instructions == 2U &&
              fallback.successor_bindings == 0U &&
              fallback_program.ids ==
                  std::vector<pdispatch::CompiledImplementationId>{701U} &&
              fallback_main.provenance.edge == "root-edge",
          "missing successor binding did not fall back without mutation");
}

void test_instruction_boundary_precedes_selection_and_fetch() {
  {
    Fixture fixture(AdapterMode::OneInstruction);
    StopAtPcBoundary boundary(kEntry);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 0U, fixture.timing, nullptr,
        &boundary);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                boundary.calls == 0U && fixture.program.calls == 0U &&
                fixture.memory.fetches == 0U,
            "zero budget did not precede compiled instruction boundary");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    StopAtPcBoundary boundary(kEntry);
    TestHooks hooks;
    fixture.scheduler.schedule(0U, pcpu::CoreId::Main, 41U);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing, &hooks,
        &boundary);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
                result.scheduler_reason ==
                    pcpu::StopReason::InstructionBoundary &&
                result.instructions == 0U && result.events == 1U &&
                hooks.events == 1U && boundary.calls == 1U &&
                fixture.program.calls == 0U && fixture.memory.fetches == 0U &&
                fixture.main.pc == kEntry,
            "compiled boundary did not follow event pumping or stop pre-fetch");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    StopAtPcBoundary boundary(kEntry + 4U);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 2U, fixture.timing, nullptr,
        &boundary);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
                result.instructions == 1U && boundary.calls == 2U &&
                fixture.program.calls == 1U && fixture.memory.fetches == 1U &&
                fixture.main.pc == kEntry + 4U,
            "compiled block completion crossed its instruction boundary");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    StopAtPcBoundary boundary(kEntry + 4U);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing, nullptr,
        &boundary);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                result.instructions == 1U && boundary.calls == 1U &&
                fixture.main.pc == kEntry + 4U,
            "exact final budget did not precede the landed boundary");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    fixture.main.pc = kEntry + 4U;
    fixture.main.next_pc = kEntry + 8U;
    StopAtPcBoundary boundary(kEntry + 4U);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing, nullptr,
        &boundary);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
                result.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                boundary.calls == 1U && fixture.program.calls == 0U &&
                fixture.memory.fetches == 0U,
            "registry-miss boundary was selected or fetched before handoff");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    StopAtPcBoundary boundary(kEntry);
    TestHooks hooks;
    hooks.accept_barriers = false;
    fixture.scheduler.schedule(0U, pcpu::CoreId::Main, 42U);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing, &hooks,
        &boundary);
    require(result.reason == pdispatch::CompiledDispatchStopReason::SchedulerBarrierRejected &&
                boundary.calls == 0U && fixture.program.calls == 0U &&
                fixture.memory.fetches == 0U,
            "rejected scheduler barrier reached the instruction boundary");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    constexpr std::uint32_t kHandler = kEntry + 0x100U;
    constexpr std::uint32_t kIp2 = UINT32_C(1) << 10U;
    fixture.main.cop0.status = UINT32_C(1) | kIp2;
    fixture.main.cop0.exception_base = kHandler;
    fixture.main.interrupt_control_valid = true;
    fixture.main.interrupt_control_enabled = true;
    StopAtPcBoundary boundary(kHandler);
    TestHooks hooks;
    hooks.raise_main_interrupt = true;
    fixture.scheduler.schedule(0U, pcpu::CoreId::Main, 43U);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing, &hooks,
        &boundary);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
                result.events == 1U && result.interrupts == 1U &&
                boundary.calls == 1U && fixture.main.pc == kHandler &&
                fixture.program.calls == 0U && fixture.memory.fetches == 0U,
            "interrupt admission did not precede the instruction boundary");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    StopAtPcBoundary boundary(kEntry);
    TestHooks hooks;
    hooks.wake_media_engine = true;
    fixture.scheduler.schedule(0U, pcpu::CoreId::MediaEngine, 44U);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing, &hooks,
        &boundary);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InvalidTopology &&
                result.events == 1U && boundary.calls == 0U &&
                fixture.program.calls == 0U,
            "event-driven topology change reached the instruction boundary");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    fixture.media_engine.runnable = true;
    StopAtPcBoundary boundary(kEntry);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing, nullptr,
        &boundary);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InvalidTopology &&
                boundary.calls == 0U,
            "invalid topology reached the instruction boundary");
  }
  {
    Fixture fixture(AdapterMode::OneInstruction);
    fixture.main.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InvalidTopology &&
                fixture.program.calls == 0U && fixture.memory.fetches == 0U,
            "Count/Compare profile reached compiled dispatch");
  }
}

void test_event_exit_is_pumped_then_redispatched() {
  Fixture fixture(AdapterMode::EventAfterOne);
  TestHooks hooks;
  fixture.scheduler.schedule(1U, pcpu::CoreId::Main, 9U);
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 2U, fixture.timing, &hooks);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget,
          "event continuation did not reach the budget");
  require(result.instructions == 2U && result.events == 1U &&
              hooks.events == 1U,
          "compiled event boundary was not serviced exactly once");
  require(fixture.program.calls == 1U && fixture.main.pc == kEntry + 8U,
          "event boundary was not resumed at the authoritative frontier");
}

void test_post_fetch_exit_is_terminal_and_unreplayed() {
  Fixture fixture(AdapterMode::ContentMismatch);
  fixture.memory.dispatch_enabled = true;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledExit,
          "post-fetch content mismatch was not terminal");
  require(result.compiled_exit.reason ==
              PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
          "terminal compiled reason was not preserved");
  require(result.instructions == 0U && fixture.main.pc == kEntry &&
              fixture.memory.fetches == 1U &&
              fixture.memory.release_attempts == 1U &&
              fixture.memory.active_owner == nullptr,
          "post-fetch exit was incorrectly interpreter-replayed");
}

void test_captured_content_mismatch_replays_actual_word_before_event() {
  Fixture fixture(AdapterMode::ContentMismatch);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0x2402002a);  // addiu v0,zero,42
  TestHooks hooks;
  fixture.scheduler.schedule(1U, pcpu::CoreId::Main, 21U);
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing, &hooks);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 1U && result.events == 1U &&
              fixture.main.read_gpr(2U) == 42U &&
              fixture.main.pc == kEntry + 4U &&
              fixture.main.retired_cycles == 1U &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U &&
              hooks.delivered_main_gpr2 == 42U,
          "captured mismatch did not execute one actual word before event delivery");
}

void test_captured_content_mismatch_fault_is_reported_as_cpu_fault() {
  Fixture fixture(AdapterMode::ContentMismatch);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0xffffffff);
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CpuFault &&
              result.scheduler_reason == pcpu::StopReason::CpuFault &&
              result.instructions == 0U && fixture.main.pc == kEntry &&
              fixture.main.retired_cycles == 0U &&
              fixture.main.fault.kind == pcpu::FaultKind::UnknownInstruction &&
              fixture.main.fault.raw_word == UINT32_C(0xffffffff) &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U,
          "captured unknown word did not preserve interpreter fault semantics");
}

void test_captured_equal_word_syscall_matches_interpreter_before_event() {
  Fixture fixture(AdapterMode::UnsupportedSyscall);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0x0000000c);
  auto expected = fixture.main;
  TestMemory expected_memory;
  expected_memory.words[kEntry] = UINT32_C(0x0000000c);
  const auto expected_step = fixture.interpreter.step(expected, expected_memory);
  require(expected_step.status == pcpu::StepStatus::ExceptionEntered,
          "syscall parity setup did not enter an exception");
  expected.retired_cycles += fixture.timing.cost(expected_step.instruction);

  TestHooks hooks;
  fixture.scheduler.schedule(1U, pcpu::CoreId::Main, 22U);
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing, &hooks);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 1U && result.events == 1U &&
              hooks.events == 1U &&
              pcpu::same_cpu_state(fixture.main, expected) &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U,
          "captured equal-word syscall diverged from interpreter exception state");
}

void test_captured_equal_word_control_in_delay_slot_matches_fault() {
  Fixture fixture(AdapterMode::ControlInDelaySlot);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0x03e00008);
  fixture.main.write_gpr(31U, UINT32_C(0x08002000));
  auto expected = fixture.main;
  TestMemory expected_memory;
  expected_memory.words[kEntry] = UINT32_C(0x03e00008);
  const auto expected_step = fixture.interpreter.step(expected, expected_memory);
  require(expected_step.status == pcpu::StepStatus::Faulted,
          "delay-slot control parity setup did not fault");

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CpuFault &&
              result.scheduler_reason == pcpu::StopReason::CpuFault &&
              result.instructions == 0U &&
              fixture.main.retired_cycles == 0U &&
              fixture.main.fault.kind ==
                  pcpu::FaultKind::ControlTransferInDelaySlot &&
              pcpu::same_cpu_state(fixture.main, expected) &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U,
          "captured delay-slot control did not preserve exact fault semantics");
}

void test_captured_fetch_fault_kinds_match_interpreter() {
  for (const auto kind : {pcpu::MemoryFaultKind::AddressError,
                          pcpu::MemoryFaultKind::BusError}) {
    Fixture fixture(AdapterMode::OneInstruction);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.reject_fetch = true;
    fixture.memory.fetch_fault_kind = kind;
    fixture.memory.fetch_fault_address = kEntry + 0x44U;

    auto expected = fixture.main;
    TestMemory expected_memory;
    expected_memory.reject_fetch = true;
    expected_memory.fetch_fault_kind = kind;
    expected_memory.fetch_fault_address = kEntry + 0x44U;
    const auto expected_step =
        fixture.interpreter.step(expected, expected_memory);
    require(expected_step.status == pcpu::StepStatus::ExceptionEntered,
            "fetch-fault parity setup did not enter an exception");
    expected.retired_cycles += fixture.timing.cost(expected_step.instruction);

    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                result.instructions == 1U && result.cycle == 1U &&
                pcpu::same_cpu_state(fixture.main, expected) &&
                result.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT &&
                result.compiled_exit.detail ==
                    static_cast<std::uint32_t>(kind) &&
                result.compiled_exit.address == kEntry + 0x44U &&
                result.compiled_exit.raw_word == 0U &&
                result.compiled_exit.expected_word == 0U &&
                fixture.memory.fetches == 1U &&
                fixture.memory.accepted_fetches == 1U &&
                !fixture.memory.capture_pending &&
                fixture.memory.active_owner == nullptr,
            "captured fetch fault diverged from interpreter exception state");
  }
}

void test_captured_fetch_fault_in_delay_slot_preserves_bd_epc() {
  Fixture fixture(AdapterMode::FetchFaultInDelaySlot);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.reject_fetch = true;
  fixture.memory.fetch_fault_kind = pcpu::MemoryFaultKind::BusError;

  auto expected = fixture.main;
  TestMemory expected_memory;
  expected_memory.reject_fetch = true;
  expected_memory.fetch_fault_kind = pcpu::MemoryFaultKind::BusError;
  const auto expected_step = fixture.interpreter.step(expected, expected_memory);
  require(expected_step.status == pcpu::StepStatus::ExceptionEntered,
          "delay-slot fetch-fault setup did not enter an exception");
  expected.retired_cycles += fixture.timing.cost(expected_step.instruction);

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 1U &&
              pcpu::same_cpu_state(fixture.main, expected) &&
              (fixture.main.cop0.cause & UINT32_C(0x80000000)) != 0U &&
              fixture.main.cop0.epc == kEntry - 4U &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U,
          "captured delay-slot fetch fault lost BD/EPC semantics");
}

void test_captured_fetch_fault_retires_before_due_event() {
  Fixture fixture(AdapterMode::OneInstruction);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.reject_fetch = true;
  fixture.memory.fetch_fault_kind = pcpu::MemoryFaultKind::BusError;
  TestHooks hooks;
  fixture.scheduler.schedule(1U, pcpu::CoreId::Main, 29U);

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing, &hooks);
  require(result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 1U && result.events == 1U &&
              hooks.events == 1U && hooks.delivered_main_pc == fixture.main.pc &&
              hooks.delivered_main_cause == fixture.main.cop0.cause &&
              hooks.delivered_main_epc == fixture.main.cop0.epc &&
              hooks.delivered_main_bad_virtual_address == kEntry &&
              fixture.main.retired_cycles == 1U &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U,
          "captured fetch fault did not retire before cycle-one event delivery");
}

void test_captured_fetch_fault_preserves_compiled_prefix() {
  Fixture fixture(AdapterMode::FetchFaultAfterOne);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  // Permit the first compiled NOP fetch and reject only the second frontier.
  fixture.memory.words.erase(kEntry + 4U);

  auto expected = fixture.main;
  TestMemory expected_memory;
  expected_memory.words[kEntry] = 0U;
  const auto first = fixture.interpreter.step(expected, expected_memory);
  require(first.status == pcpu::StepStatus::Retired,
          "fetch-fault prefix setup did not retire its first instruction");
  expected.retired_cycles += fixture.timing.cost(first.instruction);
  const auto second = fixture.interpreter.step(expected, expected_memory);
  require(second.status == pcpu::StepStatus::ExceptionEntered,
          "fetch-fault prefix setup did not enter its second exception");
  expected.retired_cycles += fixture.timing.cost(second.instruction);

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 2U, fixture.timing);
  require(result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 2U && result.cycle == 2U &&
              pcpu::same_cpu_state(fixture.main, expected) &&
              result.compiled_exit.retired_instructions == 1U &&
              result.compiled_exit.retired_cycles == 1U &&
              fixture.memory.fetches == 2U &&
              fixture.memory.abandoned_fetches == 1U &&
              fixture.memory.accepted_fetches == 1U,
          "captured fetch fault lost its compiled retired prefix");
}

void test_captured_fetch_fault_attestation_mutations_are_rejected() {
  for (const auto mode : {AdapterMode::MutatedFetchReason,
                          AdapterMode::MutatedFetchDetail,
                          AdapterMode::MutatedFetchAddress,
                          AdapterMode::MutatedFetchRaw,
                          AdapterMode::MutatedFetchExpected}) {
    Fixture fixture(mode);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.reject_fetch = true;
    fixture.memory.fetch_fault_kind = pcpu::MemoryFaultKind::BusError;
    const auto before = fixture.main;

    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation &&
                result.instructions == 0U &&
                pcpu::same_cpu_state(fixture.main, before) &&
                fixture.memory.fetches == 1U &&
                fixture.memory.accepted_fetches == 0U &&
                fixture.memory.abandoned_fetches == 1U &&
                !fixture.memory.capture_pending &&
                fixture.memory.active_owner == nullptr,
            "mutated captured fetch fault reached replay or leaked authority");
  }
}

void test_captured_fetch_fault_accept_mismatch_is_protocol_error() {
  Fixture fixture(AdapterMode::OneInstruction);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.reject_fetch = true;
  fixture.memory.corrupt_accepted_outcome = true;
  const auto before = fixture.main;

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason ==
                  pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation &&
              result.instructions == 0U &&
              pcpu::same_cpu_state(fixture.main, before) &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U &&
              !fixture.memory.capture_pending &&
              fixture.memory.active_owner == nullptr,
          "mismatched accepted fetch-fault outcome reached replay");
}

void test_fetch_fault_without_capture_stays_terminal() {
  Fixture fixture(AdapterMode::OneInstruction);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.reject_fetch = true;
  const auto before = fixture.main;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CompiledExit &&
              result.instructions == 0U &&
              pcpu::same_cpu_state(fixture.main, before) &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.release_attempts == 1U &&
              fixture.memory.active_owner == nullptr,
          "capture-unsupported fetch fault lost legacy terminal behavior");
}

void test_equal_word_capture_unsupported_and_likely_replays() {
  for (const auto mode : {AdapterMode::UnsupportedSyscall,
                          AdapterMode::ControlInDelaySlot}) {
    Fixture fixture(mode);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.words[kEntry] =
        mode == AdapterMode::UnsupportedSyscall ? UINT32_C(0x0000000c)
                                                : UINT32_C(0x03e00008);
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason == pdispatch::CompiledDispatchStopReason::CompiledExit &&
                result.instructions == 0U && fixture.memory.fetches == 1U &&
                fixture.memory.accepted_fetches == 0U &&
                fixture.memory.release_attempts == 1U,
            "capture-Unsupported equal-word exit lost legacy terminal behavior");
  }

  Fixture likely(AdapterMode::UnsupportedLikely);
  likely.memory.dispatch_enabled = true;
  likely.memory.capture_enabled = true;
  likely.memory.words[kEntry] = UINT32_C(0x50000000);
  const auto result = likely.dispatcher.run(
      likely.main, likely.media_engine, likely.memory,
      likely.interpreter, likely.scheduler, 1U, likely.timing);
  require(result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 1U && likely.memory.fetches == 1U &&
              likely.memory.accepted_fetches == 1U &&
              !likely.memory.capture_pending &&
              likely.memory.active_owner == nullptr &&
              likely.main.pc == kEntry + 4U &&
              likely.main.next_pc == kEntry + 4U &&
              likely.main.in_delay_slot &&
              likely.main.delay_slot_owner_pc == kEntry,
          "captured branch-likely did not replay after fetch-before-decode");
}

void test_captured_cache_replays_pre_effect_ordering() {
  constexpr std::uint32_t kCache = UINT32_C(0xbc080000);
  Fixture fixture(AdapterMode::UnsupportedCache);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = kCache;

  auto expected = fixture.main;
  TestMemory expected_memory;
  expected_memory.words[kEntry] = kCache;
  const auto expected_step = fixture.interpreter.step(expected, expected_memory);
  require(expected_step.status == pcpu::StepStatus::Faulted &&
              expected.fault.kind == pcpu::FaultKind::UnimplementedInstruction,
          "direct CACHE ordering oracle did not fail closed");

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CpuFault &&
              result.instructions == 0U &&
              result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION &&
              result.compiled_exit.raw_word == kCache &&
              result.compiled_exit.expected_word == kCache &&
              pcpu::same_cpu_state(fixture.main, expected) &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U &&
              fixture.memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation} &&
              fixture.memory.active_owner == nullptr,
          "compiled CACHE did not deopt/replay exactly once before effects");
}

void test_captured_cache_in_delay_slot_replays_coherent_frontier() {
  constexpr std::uint32_t kCache = UINT32_C(0xbc080000);
  Fixture fixture(AdapterMode::UnsupportedCacheInDelaySlot);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = kCache;

  auto expected = fixture.main;
  TestMemory expected_memory;
  expected_memory.words[kEntry] = kCache;
  const auto expected_step = fixture.interpreter.step(expected, expected_memory);
  require(expected_step.status == pcpu::StepStatus::Faulted &&
              expected.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              expected.pc == kEntry && expected.next_pc == kEntry + 0x100U &&
              expected.in_delay_slot &&
              expected.delay_slot_owner_pc == kEntry - 4U &&
              expected_memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation},
          "direct delay-slot CACHE oracle did not preserve its frontier");

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CpuFault &&
              result.instructions == 0U && fixture.program.calls == 1U &&
              result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION &&
              result.compiled_exit.raw_word == kCache &&
              result.compiled_exit.expected_word == kCache &&
              pcpu::same_cpu_state(fixture.main, expected) &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 1U &&
              fixture.memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation} &&
              !fixture.memory.capture_pending &&
              fixture.memory.active_owner == nullptr,
          "captured delay-slot CACHE did not replay exactly once pre-effect");
}

void test_captured_fetch_and_content_precede_expected_decode() {
  {
    Fixture fixture(AdapterMode::UnsupportedUnknown);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.words[kEntry] = UINT32_C(0xffffffff);
    auto expected = fixture.main;
    TestMemory expected_memory;
    expected_memory.words[kEntry] = UINT32_C(0xffffffff);
    const auto expected_step =
        fixture.interpreter.step(expected, expected_memory);
    require(expected_step.status == pcpu::StepStatus::Faulted,
            "equal unknown oracle did not fault");

    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason == pdispatch::CompiledDispatchStopReason::CpuFault &&
                result.instructions == 0U &&
                result.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION &&
                result.compiled_exit.raw_word == UINT32_C(0xffffffff) &&
                result.compiled_exit.expected_word == UINT32_C(0xffffffff) &&
                pcpu::same_cpu_state(fixture.main, expected) &&
                fixture.memory.fetches == 1U &&
                fixture.memory.accepted_fetches == 1U &&
                !fixture.memory.capture_pending &&
                fixture.memory.active_owner == nullptr,
            "equal unknown word was not fetched then replayed exactly");
  }

  {
    constexpr std::uint32_t kActualAddiu = UINT32_C(0x24020007);
    Fixture fixture(AdapterMode::UnsupportedUnknown);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.words[kEntry] = kActualAddiu;
    auto expected = fixture.main;
    TestMemory expected_memory;
    expected_memory.words[kEntry] = kActualAddiu;
    const auto expected_step =
        fixture.interpreter.step(expected, expected_memory);
    require(expected_step.status == pcpu::StepStatus::Retired,
            "mismatch oracle did not retire actual instruction");
    expected.retired_cycles += fixture.timing.cost(expected_step.instruction);

    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                result.instructions == 1U &&
                result.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                result.compiled_exit.raw_word == kActualAddiu &&
                result.compiled_exit.expected_word == UINT32_C(0xffffffff) &&
                pcpu::same_cpu_state(fixture.main, expected) &&
                fixture.memory.fetches == 1U &&
                fixture.memory.accepted_fetches == 1U,
            "live mismatch did not outrank expected-word decode");
  }

  {
    Fixture fixture(AdapterMode::UnsupportedUnknown);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.reject_fetch = true;
    fixture.memory.fetch_fault_kind = pcpu::MemoryFaultKind::BusError;
    auto expected = fixture.main;
    TestMemory expected_memory;
    expected_memory.reject_fetch = true;
    expected_memory.fetch_fault_kind = pcpu::MemoryFaultKind::BusError;
    const auto expected_step =
        fixture.interpreter.step(expected, expected_memory);
    require(expected_step.status == pcpu::StepStatus::ExceptionEntered,
            "fetch-fault oracle did not enter an exception");
    expected.retired_cycles += fixture.timing.cost(expected_step.instruction);

    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                result.instructions == 1U &&
                result.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT &&
                result.compiled_exit.raw_word == 0U &&
                result.compiled_exit.expected_word == UINT32_C(0xffffffff) &&
                pcpu::same_cpu_state(fixture.main, expected) &&
                fixture.memory.fetches == 1U &&
                fixture.memory.accepted_fetches == 1U,
            "fetch fault did not outrank expected-word decode");
  }
}

void test_captured_misaligned_sw_matches_interpreter() {
  constexpr std::uint32_t kMisalignedSw = UINT32_C(0xac220001);
  for (const auto mode : {AdapterMode::MisalignedStore,
                          AdapterMode::MisalignedStoreInDelaySlot}) {
    Fixture fixture(mode);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.words[kEntry] = kMisalignedSw;

    auto expected = fixture.main;
    TestMemory expected_memory;
    expected_memory.words[kEntry] = kMisalignedSw;
    const auto expected_step =
        fixture.interpreter.step(expected, expected_memory);
    require(expected_step.status == pcpu::StepStatus::ExceptionEntered,
            "misaligned SW oracle did not enter an exception");
    expected.retired_cycles += fixture.timing.cost(expected_step.instruction);

    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    const bool delay = mode == AdapterMode::MisalignedStoreInDelaySlot;
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                result.instructions == 1U && result.cycle == 1U &&
                result.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT &&
                result.compiled_exit.detail == static_cast<std::uint32_t>(
                                                   pcpu::MemoryFaultKind::AddressError) &&
                result.compiled_exit.address == UINT32_C(0x2001) &&
                result.compiled_exit.raw_word == kMisalignedSw &&
                result.compiled_exit.expected_word == kMisalignedSw &&
                pcpu::same_cpu_state(fixture.main, expected) &&
                fixture.main.read_gpr(7U) == 0U &&
                fixture.memory.fetches == 1U && fixture.memory.stores == 0U &&
                expected_memory.stores == 0U &&
                fixture.memory.accepted_fetches == 1U &&
                !fixture.memory.capture_pending &&
                fixture.memory.active_owner == nullptr &&
                (!delay ||
                 ((fixture.main.cop0.cause & UINT32_C(0x80000000)) != 0U &&
                  fixture.main.cop0.epc == kEntry - 4U)),
            "captured misaligned SW diverged from interpreter exception state");
  }
}

void test_captured_misaligned_sw_retires_before_due_event() {
  Fixture fixture(AdapterMode::MisalignedStore);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0xac220001);
  TestHooks hooks;
  fixture.scheduler.schedule(1U, pcpu::CoreId::Main, 41U);
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing, &hooks);
  require(result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 1U && result.events == 1U &&
              hooks.events == 1U &&
              hooks.delivered_main_pc == fixture.main.pc &&
              hooks.delivered_main_cause == fixture.main.cop0.cause &&
              hooks.delivered_main_epc == fixture.main.cop0.epc &&
              hooks.delivered_main_bad_virtual_address == UINT32_C(0x2001) &&
              fixture.main.retired_cycles == 1U &&
              fixture.memory.fetches == 1U && fixture.memory.stores == 0U &&
              fixture.memory.accepted_fetches == 1U,
          "captured misaligned SW did not fault before cycle-one event delivery");
}

void test_captured_misaligned_lw_matches_interpreter() {
  constexpr std::uint32_t kMisalignedLw = UINT32_C(0x8c220001);
  for (const auto mode : {AdapterMode::MisalignedLoad,
                          AdapterMode::MisalignedLoadInDelaySlot}) {
    Fixture fixture(mode);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.words[kEntry] = kMisalignedLw;
    fixture.main.write_gpr(2U, UINT32_C(0x22222222));

    auto expected = fixture.main;
    TestMemory expected_memory;
    expected_memory.words[kEntry] = kMisalignedLw;
    const auto expected_step =
        fixture.interpreter.step(expected, expected_memory);
    require(expected_step.status == pcpu::StepStatus::ExceptionEntered,
            "misaligned LW oracle did not enter an exception");
    expected.retired_cycles += fixture.timing.cost(expected_step.instruction);

    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    const bool delay = mode == AdapterMode::MisalignedLoadInDelaySlot;
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                result.instructions == 1U && result.cycle == 1U &&
                result.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT &&
                result.compiled_exit.detail == static_cast<std::uint32_t>(
                                                   pcpu::MemoryFaultKind::AddressError) &&
                result.compiled_exit.address == UINT32_C(0x2001) &&
                result.compiled_exit.raw_word == kMisalignedLw &&
                result.compiled_exit.expected_word == kMisalignedLw &&
                pcpu::same_cpu_state(fixture.main, expected) &&
                fixture.main.read_gpr(2U) == UINT32_C(0x22222222) &&
                fixture.memory.fetches == 1U && fixture.memory.loads == 0U &&
                expected_memory.loads == 0U &&
                fixture.memory.accepted_fetches == 1U &&
                !fixture.memory.capture_pending &&
                fixture.memory.active_owner == nullptr &&
                (!delay ||
                 ((fixture.main.cop0.cause & UINT32_C(0x80000000)) != 0U &&
                  fixture.main.cop0.epc == kEntry - 4U)),
            "captured misaligned LW diverged from interpreter exception state");
  }
}

void test_misaligned_lw_requires_exact_generated_address() {
  constexpr std::uint32_t kMisalignedLw = UINT32_C(0x8c220001);
  Fixture fixture(AdapterMode::MismatchedLoadCall);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = kMisalignedLw;
  const auto before = fixture.main;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory,
      fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
  require(result.reason ==
                  pdispatch::CompiledDispatchStopReason::CompiledExit &&
              result.instructions == 0U &&
              result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION &&
              pcpu::same_cpu_state(fixture.main, before) &&
              fixture.memory.fetches == 1U && fixture.memory.loads == 0U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.abandoned_fetches == 1U &&
              !fixture.memory.capture_pending &&
              fixture.memory.active_owner == nullptr,
          "mismatched generated load address reached memory or captured replay");
}

void test_captured_load_fault_attestation_mutations_are_rejected() {
  constexpr std::uint32_t kMisalignedLw = UINT32_C(0x8c220001);
  for (const auto mode : {AdapterMode::MutatedLoadReason,
                          AdapterMode::MutatedLoadDetail,
                          AdapterMode::MutatedLoadAddress,
                          AdapterMode::MutatedLoadRaw,
                          AdapterMode::MutatedLoadExpected}) {
    Fixture fixture(mode);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.words[kEntry] = kMisalignedLw;
    const auto before = fixture.main;
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation &&
                result.instructions == 0U &&
                pcpu::same_cpu_state(fixture.main, before) &&
                fixture.memory.fetches == 1U && fixture.memory.loads == 0U &&
                fixture.memory.accepted_fetches == 0U &&
                fixture.memory.abandoned_fetches == 1U &&
                !fixture.memory.capture_pending &&
                fixture.memory.active_owner == nullptr,
            "mutated load-fault attestation reached replay or leaked authority");
  }
}

void test_misaligned_lw_without_capture_stays_terminal() {
  Fixture fixture(AdapterMode::MisalignedLoad);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0x8c220001);
  fixture.main.write_gpr(2U, UINT32_C(0x22222222));
  const auto before = fixture.main;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CompiledExit &&
              result.instructions == 0U &&
              result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT &&
              pcpu::same_cpu_state(fixture.main, before) &&
              fixture.memory.fetches == 1U && fixture.memory.loads == 0U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.release_attempts == 1U &&
              fixture.memory.active_owner == nullptr,
          "capture-unsupported misaligned LW lost terminal behavior");
}

void test_aligned_load_failure_is_never_retried() {
  Fixture fixture(AdapterMode::AlignedLoadFailure);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0x8c220000);
  fixture.main.write_gpr(1U, UINT32_C(0x2000));
  fixture.main.write_gpr(2U, UINT32_C(0x22222222));
  const auto before = fixture.main;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CompiledExit &&
              result.instructions == 0U &&
              result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT &&
              result.compiled_exit.detail == static_cast<std::uint32_t>(
                                                 pcpu::MemoryFaultKind::BusError) &&
              result.compiled_exit.address == UINT32_C(0x2000) &&
              pcpu::same_cpu_state(fixture.main, before) &&
              fixture.memory.fetches == 1U && fixture.memory.loads == 1U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.abandoned_fetches == 1U &&
              !fixture.memory.capture_pending &&
              fixture.memory.active_owner == nullptr,
          "aligned load failure was replayed or attempted twice");
}

void test_misaligned_sw_requires_exact_generated_semantics() {
  constexpr std::uint32_t kMisalignedSw = UINT32_C(0xac220001);
  for (const auto mode : {AdapterMode::MismatchedStoreCall,
                          AdapterMode::MismatchedStoreSize}) {
    Fixture fixture(mode);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.words[kEntry] = kMisalignedSw;
    const auto before = fixture.main;
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::CompiledExit &&
                result.instructions == 0U &&
                result.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT &&
                pcpu::same_cpu_state(fixture.main, before) &&
                fixture.memory.fetches == 1U && fixture.memory.stores == 0U &&
                fixture.memory.accepted_fetches == 0U &&
                fixture.memory.abandoned_fetches == 1U &&
                !fixture.memory.capture_pending &&
                fixture.memory.active_owner == nullptr,
            "mismatched generated store call reached captured replay");
  }
}

void test_captured_store_fault_attestation_mutations_are_rejected() {
  constexpr std::uint32_t kMisalignedSw = UINT32_C(0xac220001);
  for (const auto mode : {AdapterMode::MutatedStoreReason,
                          AdapterMode::MutatedStoreDetail,
                          AdapterMode::MutatedStoreAddress,
                          AdapterMode::MutatedStoreRaw,
                          AdapterMode::MutatedStoreExpected}) {
    Fixture fixture(mode);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.words[kEntry] = kMisalignedSw;
    const auto before = fixture.main;
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation &&
                result.instructions == 0U &&
                pcpu::same_cpu_state(fixture.main, before) &&
                fixture.memory.fetches == 1U && fixture.memory.stores == 0U &&
                fixture.memory.accepted_fetches == 0U &&
                fixture.memory.abandoned_fetches == 1U &&
                !fixture.memory.capture_pending &&
                fixture.memory.active_owner == nullptr,
            "mutated store-fault attestation reached replay or leaked authority");
  }
}

void test_misaligned_sw_without_capture_stays_terminal() {
  Fixture fixture(AdapterMode::MisalignedStore);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0xac220001);
  const auto before = fixture.main;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CompiledExit &&
              result.instructions == 0U &&
              pcpu::same_cpu_state(fixture.main, before) &&
              fixture.memory.fetches == 1U && fixture.memory.stores == 0U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.release_attempts == 1U &&
              fixture.memory.active_owner == nullptr,
          "capture-unsupported misaligned SW lost terminal behavior");
}

void test_aligned_store_failure_is_never_retried() {
  Fixture fixture(AdapterMode::AlignedStoreFailure);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.fail_first_store = true;
  fixture.memory.words[kEntry] = UINT32_C(0xac220000);
  fixture.main.write_gpr(1U, UINT32_C(0x2000));
  fixture.main.write_gpr(2U, UINT32_C(0x12345678));
  const auto before = fixture.main;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CompiledExit &&
              result.instructions == 0U &&
              result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT &&
              result.compiled_exit.detail == static_cast<std::uint32_t>(
                                                 pcpu::MemoryFaultKind::BusError) &&
              pcpu::same_cpu_state(fixture.main, before) &&
              fixture.memory.stores == 1U &&
              fixture.memory.words.find(UINT32_C(0x2000)) ==
                  fixture.memory.words.end() &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.abandoned_fetches == 1U &&
              !fixture.memory.capture_pending &&
              fixture.memory.active_owner == nullptr,
          "aligned store failure was replayed or attempted twice");
}

void test_machine_memory_captured_misaligned_sw_matches_interpreter() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t kMisalignedSw = UINT32_C(0xac220001);
  require(interpreted_memory.device_write(kEntry, kMisalignedSw, 4U, fault) &&
              compiled_memory.device_write(kEntry, kMisalignedSw, 4U, fault),
          "MachineMemory misaligned-SW setup failed");

  pcpu::CpuState interpreted(pcpu::CoreId::Main, kEntry);
  pcpu::CpuState interpreted_me(pcpu::CoreId::MediaEngine);
  interpreted.provenance = provenance();
  interpreted.write_gpr(1U, UINT32_C(0x2000));
  interpreted_me.runnable = false;
  auto compiled = interpreted;
  auto compiled_me = interpreted_me;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  pcpu::CooperativeScheduler interpreted_scheduler;
  const auto interpreted_result = interpreted_scheduler.run(
      interpreted, interpreted_me, interpreted_memory, interpreter, 1U,
      timing);

  pdispatch::CompiledBlockRegistry registry({artifact()});
  TestProgram program(AdapterMode::MisalignedStore);
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  pcpu::CooperativeScheduler compiled_scheduler;
  const auto compiled_result = dispatcher.run(
      compiled, compiled_me, compiled_memory, interpreter, compiled_scheduler,
      1U, timing);
  require(interpreted_result.reason == pcpu::StopReason::InstructionBudget &&
              compiled_result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              compiled_result.instructions == 1U &&
              pcpu::same_cpu_state(compiled, interpreted) &&
              pcpu::same_cpu_state(compiled_me, interpreted_me) &&
              compiled_memory.cosim_checkpoint() ==
                  interpreted_memory.cosim_checkpoint(),
          "MachineMemory captured misaligned SW diverged from interpreter");
}

void test_captured_equal_word_attestation_mutations_are_rejected() {
  for (const auto mode : {AdapterMode::MutatedPostFetchReason,
                          AdapterMode::MutatedPostFetchDetail,
                          AdapterMode::MutatedPostFetchRaw,
                          AdapterMode::MutatedPostFetchExpected}) {
    Fixture fixture(mode);
    fixture.memory.dispatch_enabled = true;
    fixture.memory.capture_enabled = true;
    fixture.memory.words[kEntry] = UINT32_C(0x0000000c);
    const auto before = fixture.main;
    const auto result = fixture.dispatcher.run(
        fixture.main, fixture.media_engine, fixture.memory,
        fixture.interpreter, fixture.scheduler, 1U, fixture.timing);
    require(result.reason ==
                    pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation &&
                result.instructions == 0U &&
                pcpu::same_cpu_state(fixture.main, before) &&
                fixture.memory.fetches == 1U &&
                fixture.memory.accepted_fetches == 0U &&
                fixture.memory.abandoned_fetches == 1U &&
                fixture.memory.active_owner == nullptr,
            "mutated equal-word post-fetch attestation reached replay or leaked authority");
  }
}

void test_captured_equal_match_is_abandoned_then_compiled() {
  Fixture fixture(AdapterMode::OneInstruction);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 1U && fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.abandoned_fetches == 1U &&
              fixture.memory.active_owner == nullptr,
          "ordinary captured match was not abandoned before compiled retirement");
}

void test_captured_replay_host_exception_is_terminal() {
  Fixture fixture(AdapterMode::MismatchAfterOne);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.throw_on_store = true;
  fixture.memory.words[kEntry + 4U] = UINT32_C(0xac220000);  // sw v0,0(at)
  fixture.main.write_gpr(1U, UINT32_C(0x2000));
  fixture.main.write_gpr(2U, UINT32_C(0x78563412));
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 2U, fixture.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::HostException &&
              result.instructions == 1U && result.cycle == 1U &&
              fixture.main.pc == kEntry + 4U &&
              fixture.main.next_pc == kEntry + 8U &&
              fixture.main.retired_cycles == 1U &&
              fixture.main.read_gpr(1U) == UINT32_C(0x2000) &&
              fixture.main.read_gpr(2U) == UINT32_C(0x78563412) &&
              fixture.memory.words.find(UINT32_C(0x2000)) ==
                  fixture.memory.words.end() &&
              fixture.memory.fetches == 2U &&
              fixture.memory.accepted_fetches == 1U &&
              !fixture.memory.capture_pending &&
              fixture.memory.active_owner == nullptr,
          "throwing captured replay escaped or retained memory authority");
}

void test_throwing_captured_fetch_is_terminal_and_releases_dispatch() {
  Fixture fixture(AdapterMode::OneInstruction);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.throw_on_fetch = true;
  const auto before = fixture.main;

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CompiledExit &&
              result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION &&
              result.instructions == 0U && result.cycle == 0U &&
              pcpu::same_cpu_state(fixture.main, before) &&
              fixture.main.retired_cycles == 0U &&
              fixture.memory.fetches == 1U &&
              !fixture.memory.capture_pending &&
              fixture.memory.release_attempts == 1U &&
              fixture.memory.active_owner == nullptr,
          "throwing captured fetch escaped, changed state, or leaked dispatch");
}

void test_mutated_mismatch_attestation_is_rejected_and_abandoned() {
  Fixture fixture(AdapterMode::MutatedMismatch);
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.memory.words[kEntry] = UINT32_C(0x2402002a);
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation &&
              result.instructions == 0U && fixture.main.pc == kEntry &&
              fixture.main.read_gpr(2U) == 0U &&
              fixture.memory.fetches == 1U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.abandoned_fetches == 1U,
          "mutated mismatch attestation reached replay or retained its ticket");
}

void test_machine_memory_captured_replay_matches_interpreter() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t actual = UINT32_C(0xac220000);  // sw v0,0(at)
  constexpr std::uint32_t stored = UINT32_C(0x78563412);
  require(interpreted_memory.device_write(kEntry, actual, 4U, fault) &&
              compiled_memory.device_write(kEntry, actual, 4U, fault),
          "MachineMemory replay setup failed");

  pcpu::CpuState interpreted(pcpu::CoreId::Main, kEntry);
  pcpu::CpuState interpreted_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState compiled = interpreted;
  pcpu::CpuState compiled_me = interpreted_me;
  interpreted.provenance = provenance();
  compiled.provenance = provenance();
  interpreted.write_gpr(1U, pmem::kVramPhysicalBase | UINT32_C(0x40000000));
  interpreted.write_gpr(2U, stored);
  compiled.write_gpr(1U, pmem::kVramPhysicalBase | UINT32_C(0x40000000));
  compiled.write_gpr(2U, stored);
  interpreted_me.runnable = false;
  compiled_me.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  pcpu::CooperativeScheduler interpreted_scheduler;
  const auto interpreted_result = interpreted_scheduler.run(
      interpreted, interpreted_me, interpreted_memory, interpreter, 1U,
      timing);

  pdispatch::CompiledBlockRegistry registry({artifact()});
  TestProgram program(AdapterMode::ContentMismatch);
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  pcpu::CooperativeScheduler compiled_scheduler;
  const auto compiled_result = dispatcher.run(
      compiled, compiled_me, compiled_memory, interpreter, compiled_scheduler,
      1U, timing);
  require(interpreted_result.reason == pcpu::StopReason::InstructionBudget &&
              compiled_result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              compiled_result.instructions == 1U &&
              pcpu::same_cpu_state(compiled, interpreted) &&
              pcpu::same_cpu_state(compiled_me, interpreted_me) &&
              compiled_memory.physical_ram() ==
                  interpreted_memory.physical_ram() &&
              compiled_memory.physical_vram() ==
                  interpreted_memory.physical_vram() &&
              compiled_memory.physical_vram()[0] == 0x12U &&
              compiled_memory.physical_vram()[1] == 0x34U &&
              compiled_memory.physical_vram()[2] == 0x56U &&
              compiled_memory.physical_vram()[3] == 0x78U,
          "MachineMemory captured replay diverged from interpreter state or backing");
}

void test_machine_memory_captured_fetch_fault_matches_interpreter() {
  constexpr std::uint32_t fault_pc = UINT32_C(0x04200000);
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);

  pcpu::CpuState interpreted(pcpu::CoreId::Main, fault_pc);
  pcpu::CpuState interpreted_me(pcpu::CoreId::MediaEngine);
  interpreted.provenance = provenance();
  interpreted_me.runnable = false;
  auto compiled = interpreted;
  auto compiled_me = interpreted_me;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;

  pcpu::CooperativeScheduler interpreted_scheduler;
  const auto interpreted_result = interpreted_scheduler.run(
      interpreted, interpreted_me, interpreted_memory, interpreter, 1U,
      timing);

  pdispatch::CompiledBlockRegistry registry({artifact(1U, fault_pc)});
  TestProgram program(AdapterMode::OneInstruction, 1U, fault_pc);
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  pcpu::CooperativeScheduler compiled_scheduler;
  const auto compiled_result = dispatcher.run(
      compiled, compiled_me, compiled_memory, interpreter, compiled_scheduler,
      1U, timing);

  require(interpreted_result.reason == pcpu::StopReason::InstructionBudget &&
              interpreted_result.instructions == 1U &&
              interpreted_result.cycle == 1U &&
              compiled_result.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              compiled_result.instructions == 1U &&
              compiled_result.cycle == 1U &&
              compiled_result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT &&
              compiled_result.compiled_exit.detail ==
                  static_cast<std::uint32_t>(
                      pcpu::MemoryFaultKind::BusError) &&
              pcpu::same_cpu_state(compiled, interpreted) &&
              pcpu::same_cpu_state(compiled_me, interpreted_me) &&
              compiled_memory.physical_ram() ==
                  interpreted_memory.physical_ram() &&
              compiled_memory.physical_vram() ==
                  interpreted_memory.physical_vram(),
          "MachineMemory captured fetch fault diverged from interpreter state or backing");
}

void test_interpreter_miss_fault_keeps_fault_status() {
  Fixture fixture(AdapterMode::OneInstruction);
  fixture.main.pc = kEntry + 4U;
  fixture.main.next_pc = kEntry + 8U;
  fixture.memory.words[kEntry + 4U] = UINT32_C(0xffffffff);
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::CpuFault &&
              result.scheduler_reason == pcpu::StopReason::CpuFault &&
              result.selection_status ==
                  pdispatch::CompiledSelectionStatus::NoEntry &&
              result.instructions == 0U && fixture.memory.fetches == 1U &&
              fixture.program.calls == 0U,
          "interpreter miss fault was hidden by its halted topology");
}

void require_count_bound_preflight_refuses_without_effects(
    Fixture& fixture, const char* const message) {
  const auto main_before = fixture.main;
  const auto media_before = fixture.media_engine;
  const auto words_before = fixture.memory.words;
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.main.count_active_cycles_valid = true;
  fixture.main.count_active_cycles = 0x1234U;
  const auto expected_main = fixture.main;
  const auto expected_media = fixture.media_engine;

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::InvalidTopology,
          message);
  require(result.instructions == 0U && result.events == 0U &&
              result.interrupts == 0U && result.cycle == 0U,
          "Count-bound preflight advanced dispatcher summary state");
  require(result.selection_status == pdispatch::CompiledSelectionStatus::NoEntry &&
              result.implementation_id == 0U,
          "Count-bound preflight selected compiled code");
  require(fixture.program.calls == 0U && fixture.memory.fetches == 0U &&
              fixture.memory.loads == 0U && fixture.memory.stores == 0U &&
              fixture.memory.release_attempts == 0U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.abandoned_fetches == 0U &&
              fixture.memory.barrier_reasons.empty() &&
              fixture.memory.active_owner == nullptr &&
              !fixture.memory.capture_pending,
          "Count-bound preflight touched program or memory");
  require(pcpu::same_cpu_state(fixture.main, expected_main) &&
              pcpu::same_cpu_state(fixture.media_engine, expected_media) &&
              fixture.memory.words == words_before,
          "Count-bound preflight mutated CPU or backing memory");
  require(!pcpu::same_cpu_state(main_before, fixture.main) &&
              pcpu::same_cpu_state(media_before, fixture.media_engine),
          "Count-bound preflight test did not actually bind Count state");
}

void test_control_transport_profile_is_interpreter_only() {
  Fixture fixture(AdapterMode::OneInstruction);
  const pcpu::Interpreter transport(pcpu::ScalarCop1Profile::ControlTransport);
  fixture.scheduler.schedule(0U, pcpu::CoreId::Main, 10U);
  const auto main = fixture.main;
  const auto media = fixture.media_engine;
  const auto cycle = fixture.scheduler.cycle();
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory,
      transport, fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::InvalidTopology &&
              result.instructions == 0U && result.events == 0U &&
              fixture.program.calls == 0U && fixture.memory.fetches == 0U &&
              fixture.scheduler.cycle() == cycle &&
              pcpu::same_cpu_state(main, fixture.main) &&
              pcpu::same_cpu_state(media, fixture.media_engine),
          "compiled dispatcher bypassed distinct reference COP1 profile");
}

void test_count_bound_state_is_interpreter_only() {
  Fixture selected_entry(AdapterMode::OneInstruction);
  require_count_bound_preflight_refuses_without_effects(
      selected_entry, "Count-bound selected compiled entry was accepted");

  Fixture registry_miss(AdapterMode::OneInstruction);
  registry_miss.main.provenance.post_relocation_digest = "new-digest";
  require_count_bound_preflight_refuses_without_effects(
      registry_miss, "Count-bound registry miss fell through to scheduler");
}


void require_exception_control_profile_preflight_refuses_without_effects(
    Fixture& fixture, const char* const message) {
  const auto main_before = fixture.main;
  const auto media_before = fixture.media_engine;
  const auto words_before = fixture.memory.words;
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  fixture.main.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  fixture.main.cop0.control25_valid = true;
  const auto expected_main = fixture.main;
  const auto expected_media = fixture.media_engine;

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::InvalidTopology,
          message);
  require(result.instructions == 0U && result.events == 0U &&
              result.interrupts == 0U && result.cycle == 0U,
          "ExceptionMan profile preflight advanced dispatcher summary state");
  require(result.selection_status == pdispatch::CompiledSelectionStatus::NoEntry &&
              result.implementation_id == 0U,
          "ExceptionMan profile preflight selected compiled code");
  require(fixture.program.calls == 0U && fixture.memory.fetches == 0U &&
              fixture.memory.loads == 0U && fixture.memory.stores == 0U &&
              fixture.memory.release_attempts == 0U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.abandoned_fetches == 0U &&
              fixture.memory.barrier_reasons.empty() &&
              fixture.memory.active_owner == nullptr &&
              !fixture.memory.capture_pending,
          "ExceptionMan profile preflight touched program or memory");
  require(pcpu::same_cpu_state(fixture.main, expected_main) &&
              pcpu::same_cpu_state(fixture.media_engine, expected_media) &&
              fixture.memory.words == words_before,
          "ExceptionMan profile preflight mutated CPU or backing memory");
  require(!pcpu::same_cpu_state(main_before, fixture.main) &&
              pcpu::same_cpu_state(media_before, fixture.media_engine),
          "ExceptionMan profile preflight test did not actually bind profile state");
}

void test_exception_control_profile_state_is_interpreter_only() {
  Fixture selected_entry(AdapterMode::OneInstruction);
  require_exception_control_profile_preflight_refuses_without_effects(
      selected_entry, "ExceptionMan profile selected compiled entry was accepted");

  Fixture registry_miss(AdapterMode::OneInstruction);
  registry_miss.main.provenance.post_relocation_digest = "new-digest";
  require_exception_control_profile_preflight_refuses_without_effects(
      registry_miss, "ExceptionMan profile registry miss fell through to scheduler");
}

void require_interrupt_control_profile_preflight_refuses_without_effects(
    Fixture& fixture, const bool bind_media_engine, const char* const message) {
  const auto main_before = fixture.main;
  const auto media_before = fixture.media_engine;
  const auto words_before = fixture.memory.words;
  fixture.memory.dispatch_enabled = true;
  fixture.memory.capture_enabled = true;
  if (bind_media_engine) {
    fixture.media_engine.cop0.interrupt_control_profile =
        pcpu::Cop0InterruptControlProfile::InterruptManInit;
    fixture.media_engine.interrupt_control_valid = true;
  } else {
    fixture.main.cop0.interrupt_control_profile =
        pcpu::Cop0InterruptControlProfile::InterruptManInit;
    fixture.main.interrupt_control_valid = true;
  }
  const auto expected_main = fixture.main;
  const auto expected_media = fixture.media_engine;

  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason == pdispatch::CompiledDispatchStopReason::InvalidTopology,
          message);
  require(result.instructions == 0U && result.events == 0U &&
              result.interrupts == 0U && result.cycle == 0U,
          "InterruptMan profile preflight advanced dispatcher summary state");
  require(result.selection_status == pdispatch::CompiledSelectionStatus::NoEntry &&
              result.implementation_id == 0U,
          "InterruptMan profile preflight selected compiled code");
  require(fixture.program.calls == 0U && fixture.memory.fetches == 0U &&
              fixture.memory.loads == 0U && fixture.memory.stores == 0U &&
              fixture.memory.release_attempts == 0U &&
              fixture.memory.accepted_fetches == 0U &&
              fixture.memory.abandoned_fetches == 0U &&
              fixture.memory.barrier_reasons.empty() &&
              fixture.memory.active_owner == nullptr &&
              !fixture.memory.capture_pending,
          "InterruptMan profile preflight touched program or memory");
  require(pcpu::same_cpu_state(fixture.main, expected_main) &&
              pcpu::same_cpu_state(fixture.media_engine, expected_media) &&
              fixture.memory.words == words_before,
          "InterruptMan profile preflight mutated CPU or backing memory");
  require((!pcpu::same_cpu_state(main_before, fixture.main) ||
           !pcpu::same_cpu_state(media_before, fixture.media_engine)),
          "InterruptMan profile preflight test did not actually bind profile state");
}

void test_interrupt_control_profile_state_is_interpreter_only() {
  Fixture selected_entry(AdapterMode::OneInstruction);
  require_interrupt_control_profile_preflight_refuses_without_effects(
      selected_entry, false,
      "Main InterruptMan profile selected compiled entry was accepted");

  Fixture registry_miss(AdapterMode::OneInstruction);
  registry_miss.main.provenance.post_relocation_digest = "new-digest";
  require_interrupt_control_profile_preflight_refuses_without_effects(
      registry_miss, false,
      "Main InterruptMan profile registry miss fell through to scheduler");

  Fixture media_selected_entry(AdapterMode::OneInstruction);
  require_interrupt_control_profile_preflight_refuses_without_effects(
      media_selected_entry, true,
      "ME InterruptMan profile selected compiled entry was accepted");

  Fixture media_registry_miss(AdapterMode::OneInstruction);
  media_registry_miss.main.provenance.post_relocation_digest = "new-digest";
  require_interrupt_control_profile_preflight_refuses_without_effects(
      media_registry_miss, true,
      "ME InterruptMan profile registry miss fell through to scheduler");
}

void test_invalid_registry_state_is_not_a_fallback() {
  Fixture fixture(AdapterMode::OneInstruction);
  fixture.main.gpr[0] = 1U;
  const auto result = fixture.dispatcher.run(
      fixture.main, fixture.media_engine, fixture.memory, fixture.interpreter,
      fixture.scheduler, 1U, fixture.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::RegistryRejected &&
              result.selection_status ==
                  pdispatch::CompiledSelectionStatus::InvalidCpuState,
          "invalid registry state fell through to the interpreter");
  require(fixture.memory.fetches == 0U && result.instructions == 0U,
          "invalid registry state produced an architectural effect");
}

void test_safe_registry_nonmatches_fallback_exactly_once() {
  Fixture provenance_miss(AdapterMode::OneInstruction);
  provenance_miss.main.provenance.post_relocation_digest = "new-digest";
  auto result = provenance_miss.dispatcher.run(
      provenance_miss.main, provenance_miss.media_engine,
      provenance_miss.memory, provenance_miss.interpreter,
      provenance_miss.scheduler, 1U, provenance_miss.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.selection_status ==
                  pdispatch::CompiledSelectionStatus::ProvenanceMismatch &&
              result.instructions == 1U && provenance_miss.memory.fetches == 1U &&
              provenance_miss.program.calls == 0U,
          "provenance miss did not take exactly one interpreter step");

  Fixture delay_miss(AdapterMode::OneInstruction);
  delay_miss.main.in_delay_slot = true;
  delay_miss.main.delay_slot_owner_pc = kEntry - 4U;
  delay_miss.main.next_pc = kEntry + 0x100U;
  result = delay_miss.dispatcher.run(
      delay_miss.main, delay_miss.media_engine, delay_miss.memory,
      delay_miss.interpreter, delay_miss.scheduler, 1U, delay_miss.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.selection_status ==
                  pdispatch::CompiledSelectionStatus::DelayFrontierMismatch &&
              result.instructions == 1U && delay_miss.memory.fetches == 1U &&
              delay_miss.program.calls == 0U,
          "delay-frontier miss did not take exactly one interpreter step");
}

void test_budget_boundaries_still_pump_scheduler() {
  Fixture compiled_budget_exit(AdapterMode::EventAfterOne);
  auto result = compiled_budget_exit.dispatcher.run(
      compiled_budget_exit.main, compiled_budget_exit.media_engine,
      compiled_budget_exit.memory, compiled_budget_exit.interpreter,
      compiled_budget_exit.scheduler, 1U, compiled_budget_exit.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
              result.instructions == 1U && compiled_budget_exit.program.calls == 1U,
          "compiled instruction-budget exit was not top-pumped and preserved");

  Fixture zero_budget(AdapterMode::OneInstruction);
  TestHooks zero_hooks;
  zero_budget.scheduler.schedule(0U, pcpu::CoreId::Main, 11U);
  result = zero_budget.dispatcher.run(
      zero_budget.main, zero_budget.media_engine, zero_budget.memory,
      zero_budget.interpreter, zero_budget.scheduler, 0U,
      zero_budget.timing, &zero_hooks);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 0U && result.events == 1U &&
              zero_hooks.events == 1U && zero_budget.program.calls == 0U,
          "budget-zero entry did not service the due scheduler boundary");

  Fixture final_cycle(AdapterMode::OneInstruction);
  TestHooks final_hooks;
  final_cycle.scheduler.schedule(1U, pcpu::CoreId::Main, 12U);
  result = final_cycle.dispatcher.run(
      final_cycle.main, final_cycle.media_engine, final_cycle.memory,
      final_cycle.interpreter, final_cycle.scheduler, 1U,
      final_cycle.timing, &final_hooks);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.instructions == 1U && result.events == 1U &&
              final_hooks.events == 1U,
          "event due at the final compiled cycle was skipped");
}

void test_program_binding_and_callable_lies_are_rejected() {
  Fixture bad_binding(AdapterMode::OneInstruction, 2U);
  auto result = bad_binding.dispatcher.run(
      bad_binding.main, bad_binding.media_engine, bad_binding.memory,
      bad_binding.interpreter, bad_binding.scheduler, 1U,
      bad_binding.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::ProgramBindingMismatch,
          "registry/program ID mismatch was accepted");

  Fixture active_lie(AdapterMode::LyingActive);
  result = active_lie.dispatcher.run(
      active_lie.main, active_lie.media_engine, active_lie.memory,
      active_lie.interpreter, active_lie.scheduler, 1U, active_lie.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation,
          "active compiled runtime was handed back to the scheduler");

  Fixture malformed(AdapterMode::MalformedOutput);
  result = malformed.dispatcher.run(
      malformed.main, malformed.media_engine, malformed.memory,
      malformed.interpreter, malformed.scheduler, 1U, malformed.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation,
          "malformed output ABI was accepted");

  Fixture wrong_convention(AdapterMode::WrongConvention);
  result = wrong_convention.dispatcher.run(
      wrong_convention.main, wrong_convention.media_engine,
      wrong_convention.memory, wrong_convention.interpreter,
      wrong_convention.scheduler, 1U, wrong_convention.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation,
          "callable bool/reason disagreement was accepted");

  Fixture fabricated(AdapterMode::FabricatedRetirement);
  result = fabricated.dispatcher.run(
      fabricated.main, fabricated.media_engine, fabricated.memory,
      fabricated.interpreter, fabricated.scheduler, 1U, fabricated.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation,
          "retirement without a live cycle advance was accepted");

  Fixture zero_event(AdapterMode::ZeroProgressEvent);
  result = zero_event.dispatcher.run(
      zero_event.main, zero_event.media_engine, zero_event.memory,
      zero_event.interpreter, zero_event.scheduler, 1U, zero_event.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation,
          "zero-progress compiled event exit was accepted");

  Fixture release_failure(AdapterMode::OneInstruction);
  release_failure.memory.dispatch_enabled = true;
  release_failure.memory.reject_release = true;
  result = release_failure.dispatcher.run(
      release_failure.main, release_failure.media_engine,
      release_failure.memory, release_failure.interpreter,
      release_failure.scheduler, 1U, release_failure.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation &&
              release_failure.memory.release_attempts >= 1U,
          "failed dispatch release was handed to the scheduler");

  Fixture media_mutation(AdapterMode::MutateMediaEngine);
  media_mutation.program.media_engine_to_mutate =
      &media_mutation.media_engine;
  result = media_mutation.dispatcher.run(
      media_mutation.main, media_mutation.media_engine,
      media_mutation.memory, media_mutation.interpreter,
      media_mutation.scheduler, 1U, media_mutation.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::CompiledProtocolViolation,
          "compiled adapter mutation of halted ME state was accepted");
}

void test_dual_runnable_and_event_core_handoff_are_rejected() {
  Fixture dual(AdapterMode::OneInstruction);
  dual.media_engine.runnable = true;
  auto result = dual.dispatcher.run(
      dual.main, dual.media_engine, dual.memory, dual.interpreter,
      dual.scheduler, 1U, dual.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InvalidTopology,
          "dual-runnable topology was accepted");

  Fixture halted(AdapterMode::OneInstruction);
  halted.main.runnable = false;
  result = halted.dispatcher.run(
      halted.main, halted.media_engine, halted.memory, halted.interpreter,
      halted.scheduler, 1U, halted.timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::NoRunnableCpu,
          "both-halted topology was not distinguished");

  Fixture handoff(AdapterMode::OneInstruction);
  TestHooks hooks;
  hooks.wake_media_engine = true;
  handoff.scheduler.schedule(0U, pcpu::CoreId::Main, 10U);
  result = handoff.dispatcher.run(
      handoff.main, handoff.media_engine, handoff.memory,
      handoff.interpreter, handoff.scheduler, 1U, handoff.timing, &hooks);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InvalidTopology &&
              result.events == 1U && handoff.program.calls == 0U,
          "event-driven core handoff reached compiled code");
}

}  // namespace

int main() {
  test_arithmetic_overflow_replays_into_the_interpreter();
  test_compiled_then_exact_interpreter_miss();
  test_exact_successor_binding_redispatches_distinct_provenance();
  test_instruction_boundary_precedes_selection_and_fetch();
  test_event_exit_is_pumped_then_redispatched();
  test_post_fetch_exit_is_terminal_and_unreplayed();
  test_captured_content_mismatch_replays_actual_word_before_event();
  test_captured_content_mismatch_fault_is_reported_as_cpu_fault();
  test_captured_equal_word_syscall_matches_interpreter_before_event();
  test_captured_equal_word_control_in_delay_slot_matches_fault();
  test_captured_fetch_fault_kinds_match_interpreter();
  test_captured_fetch_fault_in_delay_slot_preserves_bd_epc();
  test_captured_fetch_fault_retires_before_due_event();
  test_captured_fetch_fault_preserves_compiled_prefix();
  test_captured_fetch_fault_attestation_mutations_are_rejected();
  test_captured_fetch_fault_accept_mismatch_is_protocol_error();
  test_fetch_fault_without_capture_stays_terminal();
  test_equal_word_capture_unsupported_and_likely_replays();
  test_captured_cache_replays_pre_effect_ordering();
  test_captured_cache_in_delay_slot_replays_coherent_frontier();
  test_captured_fetch_and_content_precede_expected_decode();
  test_captured_misaligned_sw_matches_interpreter();
  test_captured_misaligned_sw_retires_before_due_event();
  test_captured_misaligned_lw_matches_interpreter();
  test_misaligned_lw_requires_exact_generated_address();
  test_captured_load_fault_attestation_mutations_are_rejected();
  test_misaligned_lw_without_capture_stays_terminal();
  test_aligned_load_failure_is_never_retried();
  test_misaligned_sw_requires_exact_generated_semantics();
  test_captured_store_fault_attestation_mutations_are_rejected();
  test_misaligned_sw_without_capture_stays_terminal();
  test_aligned_store_failure_is_never_retried();
  test_captured_equal_word_attestation_mutations_are_rejected();
  test_captured_equal_match_is_abandoned_then_compiled();
  test_captured_replay_host_exception_is_terminal();
  test_throwing_captured_fetch_is_terminal_and_releases_dispatch();
  test_mutated_mismatch_attestation_is_rejected_and_abandoned();
  test_machine_memory_captured_replay_matches_interpreter();
  test_machine_memory_captured_misaligned_sw_matches_interpreter();
  test_machine_memory_captured_fetch_fault_matches_interpreter();
  test_interpreter_miss_fault_keeps_fault_status();
  test_invalid_registry_state_is_not_a_fallback();
  test_count_bound_state_is_interpreter_only();
  test_control_transport_profile_is_interpreter_only();
  test_exception_control_profile_state_is_interpreter_only();
  test_interrupt_control_profile_state_is_interpreter_only();
  test_safe_registry_nonmatches_fallback_exactly_once();
  test_budget_boundaries_still_pump_scheduler();
  test_program_binding_and_callable_lies_are_rejected();
  test_dual_runnable_and_event_core_handoff_are_rejected();
  std::cout << "compiled dispatcher tests passed\n";
  return 0;
}
