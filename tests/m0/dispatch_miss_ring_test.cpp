// Drives real dispatch misses through SingleMainCompiledDispatcher and
// asserts the D7/D12 dispatch-miss ring (dispatch_miss_ring.hpp) captured
// them: both miss sites (registry miss and compiled-tier decline, replayed
// and not-replayed), the recorded field contents, eviction at capacity, and
// the query()/dump_dispatch_misses_log() surfaces. This is deterministic --
// no timing, no threads, no arm-then-capture: the ring is read back exactly
// as it was written by the dispatcher calls above it.
#include "compiled_dispatcher.hpp"
#include "dispatch_miss_ring.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>

namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;

namespace {

constexpr std::uint32_t kEntry = UINT32_C(0x08001000);
constexpr std::uint32_t kNop = UINT32_C(0);  // sll zero,zero,0

void require(const bool condition, const char* const message) {
  if (!condition) {
    std::cerr << "dispatch miss ring test failed: " << message << '\n';
    std::exit(1);
  }
}

pcpu::ExecutionProvenance provenance() {
  return {"ring-test", "text", "entry", "digest", "fixture", 3U};
}

// A trimmed copy of compiled_dispatcher_test.cpp's TestMemory, limited to the
// dispatch/capture toggles this test exercises.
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
    if (!dispatch_enabled || owner != active_owner) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    capture_pending = false;
    active_owner = nullptr;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus dispatch_barrier(
      pcpu::MemoryBarrierReason) noexcept override {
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
    return pcpu::MemoryCapabilityStatus::Success;
  }

  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    ++fetches;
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

  bool store_u32x4(const pcpu::CpuState& state, const std::uint32_t address,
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
  const void* active_owner{};
  bool dispatch_enabled{};
  bool capture_enabled{};
  bool capture_pending{};
  const void* captured_owner{};
  const pcpu::CapturedFetchTicket* captured_ticket{};
  pcpu::CpuState captured_state{pcpu::CoreId::Main};
  std::uint32_t captured_address{};
  pcpu::CapturedFetchOutcome captured_outcome{};
};

pdispatch::CompiledArtifactSpec artifact() {
  return {"ring-test-artifact",
          pcpu::CoreId::Main,
          provenance(),
          {{kEntry, kEntry + 8U}},
          {{1U, kEntry, kEntry + 4U, 0U, false}}};
}

PspCompiledBlockV1 block() {
  return {PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,
          sizeof(PspCompiledBlockV1),
          kEntry,
          kEntry + 4U,
          0U,
          PSPRECOMP_COMPILED_PROFILE_MAIN,
          0U,
          0U,
          3U,
          "ring-test",
          "text",
          "entry",
          "digest",
          "fixture"};
}

// Declines its one live instruction with CONTENT_MISMATCH every time it is
// invoked, so every compiled entry becomes a CompiledDecline miss.
class ContentMismatchProgram final : public pdispatch::CompiledProgramAdapter {
 public:
  ContentMismatchProgram() : descriptor(block()) {
    spans[0] = {kEntry, kEntry + 8U};
    entries[0] = {1U, 0U, &descriptor};
    artifacts[0] = {"ring-test-artifact", PSPRECOMP_COMPILED_PROFILE_MAIN, 1U,
                    spans.data(), 1U, 0U, entries.data()};
    manifest_ = {PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION,
                sizeof(PspCompiledProgramManifestV1), 1U, 0U,
                artifacts.data()};
  }

  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return &manifest_;
  }

  pdispatch::CompiledInvocationResult invoke(
      pdispatch::CompiledImplementationId, PspCompiledRuntime& runtime,
      PspCompiledExitV1& output) noexcept override {
    ++calls;
    if (psprecomp_compiled_enter(&runtime, &descriptor, &output) == 0) {
      return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
    }
    // The live word is the real NOP; supplying a different expected_word
    // forces the exact CONTENT_MISMATCH decline path.
    psprecomp_compiled_begin_instruction(&runtime, kEntry,
                                        UINT32_C(0x24010001), &output);
    return {PSPRECOMP_COMPILED_INVOKE_DISPATCHED, 0};
  }

  PspCompiledBlockV1 descriptor;
  std::array<PspCompiledGuestSpanV1, 1> spans{};
  std::array<PspCompiledManifestEntryV1, 1> entries{};
  std::array<PspCompiledArtifactManifestV1, 1> artifacts{};
  PspCompiledProgramManifestV1 manifest_{};
  std::size_t calls{};
};

void test_registry_miss_is_recorded() {
  // main.pc sits outside the registry's only code span, so registry_.select
  // returns NoEntry and the dispatcher takes the exact one-instruction
  // interpreter-floor path, recording a RegistryMiss.
  constexpr std::uint32_t kOutsideEntry = kEntry + 0x40U;
  pdispatch::CompiledBlockRegistry registry({artifact()});
  ContentMismatchProgram program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);

  pcpu::CpuState main(pcpu::CoreId::Main, kOutsideEntry);
  main.provenance = provenance();
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  TestMemory memory;
  memory.words[kOutsideEntry] = kNop;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  pcpu::CooperativeScheduler scheduler;

  require(dispatcher.miss_ring().size() == 0U,
          "the ring was not empty before any run");
  const auto result = dispatcher.run(main, media_engine, memory, interpreter,
                                     scheduler, 1U, timing);
  require(result.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget,
          "the registry-miss interpreter step did not reach its budget");
  require(dispatcher.miss_ring().size() == 1U,
          "the registry miss was not recorded exactly once");
  const auto records = dispatcher.miss_ring().query_all();
  require(records.size() == 1U, "query_all returned the wrong record count");
  const auto& record = records[0];
  require(record.kind == pdispatch::DispatchMissKind::RegistryMiss,
          "the recorded kind was not RegistryMiss");
  require(record.pc == kOutsideEntry,
          "the recorded pc did not match the missed live pc");
  require(record.reason ==
              static_cast<std::uint32_t>(
                  pdispatch::CompiledSelectionStatus::NoEntry),
          "the recorded reason was not CompiledSelectionStatus::NoEntry");
  require(!record.replayed,
          "a registry miss must never report replayed == true");
  require(record.provenance.module == "ring-test",
          "the recorded provenance did not match the live CpuState");
  require(record.sequence == 0U, "the first record did not carry sequence 0");
}

void test_compiled_decline_records_replayed_and_not_replayed() {
  // Replayed == true: capture is supported, so the interpreter floor
  // consumes the retained fetch and completes the decline.
  {
    pdispatch::CompiledBlockRegistry registry({artifact()});
    ContentMismatchProgram program;
    pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
    pcpu::CpuState main(pcpu::CoreId::Main, kEntry);
    main.provenance = provenance();
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = true;
    memory.words[kEntry] = kNop;
    pcpu::Interpreter interpreter;
    pcpu::InstructionTiming timing;
    pcpu::CooperativeScheduler scheduler;

    const auto result = dispatcher.run(main, media_engine, memory,
                                       interpreter, scheduler, 1U, timing);
    require(result.reason ==
                pdispatch::CompiledDispatchStopReason::InstructionBudget,
            "the replayed content-mismatch decline did not reach its budget");
    require(dispatcher.miss_ring().size() == 1U,
            "the replayed decline was not recorded exactly once");
    const auto records = dispatcher.miss_ring().query_all();
    const auto& record = records[0];
    require(record.kind == pdispatch::DispatchMissKind::CompiledDecline,
            "the recorded kind was not CompiledDecline");
    require(record.reason ==
                static_cast<std::uint32_t>(
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH),
            "the recorded reason was not CONTENT_MISMATCH");
    require(record.replayed,
            "a captured content mismatch must record replayed == true");
    require(record.pc == kEntry, "the recorded pc did not match the entry pc");
    require(record.expected_word == UINT32_C(0x24010001),
            "the recorded expected_word did not match the decline");
    require(record.raw_word == kNop,
            "the recorded raw_word did not match the live memory word");
  }

  // Replayed == false: the memory implementation does not support capture, so
  // the decline is still recorded but never reaches the interpreter floor in
  // this dispatcher.
  {
    pdispatch::CompiledBlockRegistry registry({artifact()});
    ContentMismatchProgram program;
    pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
    pcpu::CpuState main(pcpu::CoreId::Main, kEntry);
    main.provenance = provenance();
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    TestMemory memory;
    memory.dispatch_enabled = true;
    memory.capture_enabled = false;
    memory.words[kEntry] = kNop;
    pcpu::Interpreter interpreter;
    pcpu::InstructionTiming timing;
    pcpu::CooperativeScheduler scheduler;

    const auto result = dispatcher.run(main, media_engine, memory,
                                       interpreter, scheduler, 1U, timing);
    require(result.reason == pdispatch::CompiledDispatchStopReason::CompiledExit,
            "the non-replayed decline did not surface as a terminal exit");
    require(dispatcher.miss_ring().size() == 1U,
            "the non-replayed decline was not recorded exactly once");
    const auto records = dispatcher.miss_ring().query_all();
    const auto& record = records[0];
    require(record.kind == pdispatch::DispatchMissKind::CompiledDecline,
            "the recorded kind was not CompiledDecline");
    require(!record.replayed,
            "an unsupported-capture content mismatch must record replayed == "
            "false");
  }
}

void test_ring_evicts_at_capacity_and_query_reports_the_gap() {
  // A tiny ring makes eviction reachable without looping thousands of times.
  pdispatch::DispatchMissRing ring(4U);
  for (std::uint32_t index = 0U; index < 10U; ++index) {
    ring.record(pdispatch::DispatchMissKind::RegistryMiss, kEntry + index,
               static_cast<std::uint32_t>(
                   pdispatch::CompiledSelectionStatus::NoEntry),
               0U, 0U, 0U, 0U, false, provenance(), index);
  }
  require(ring.capacity() == 4U, "capacity did not match the constructor");
  require(ring.size() == 4U, "size did not saturate at capacity");
  require(ring.total_recorded() == 10U,
          "total_recorded did not keep counting past capacity");
  require(ring.oldest_retained_sequence() == 6U,
          "oldest_retained_sequence did not account for eviction");

  const auto all = ring.query_all();
  require(all.size() == 4U, "query_all returned more than the retained set");
  require(all.front().sequence == 6U && all.front().pc == kEntry + 6U,
          "query_all did not start at the oldest retained record");
  require(all.back().sequence == 9U && all.back().pc == kEntry + 9U,
          "query_all did not end at the newest record");

  // A query for an already-evicted window silently starts at the oldest
  // retained record instead of fabricating the missing entries.
  const auto stale = ring.query(0U);
  require(stale.size() == 4U && stale.front().sequence == 6U,
          "querying an evicted window did not clamp to the retained start");

  // A query for exactly the retained window returns precisely that window.
  const auto partial = ring.query(8U);
  require(partial.size() == 2U && partial.front().sequence == 8U &&
              partial.back().sequence == 9U,
          "a query for a partially-retained window returned the wrong slice");

  // A query past the newest record returns nothing.
  const auto empty = ring.query(10U);
  require(empty.empty(), "a query past the newest record was not empty");
}

void test_dump_writes_every_retained_record() {
  pdispatch::DispatchMissRing ring(2U);
  ring.record(pdispatch::DispatchMissKind::RegistryMiss, kEntry,
             static_cast<std::uint32_t>(
                 pdispatch::CompiledSelectionStatus::NoEntry),
             0U, 0U, 0U, 0U, false, provenance(), 100U);
  ring.record(pdispatch::DispatchMissKind::CompiledDecline, kEntry + 4U,
             static_cast<std::uint32_t>(
                 PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION),
             0U, 0U, UINT32_C(0xdeadbeef), 0U, true, provenance(), 101U);

  const std::string path = "dispatch_miss_ring_test_dump.log";
  require(pdispatch::dump_dispatch_misses_log(ring, path),
          "dump_dispatch_misses_log reported failure");
  std::ifstream file(path);
  require(file.is_open(), "the dumped dispatch_misses.log could not be reopened");
  std::ostringstream contents;
  contents << file.rdbuf();
  const auto text = contents.str();
  require(text.find("capacity=2") != std::string::npos,
          "the dump header did not report capacity");
  require(text.find("total_recorded=2") != std::string::npos,
          "the dump header did not report total_recorded");
  require(text.find("RegistryMiss") != std::string::npos,
          "the dump did not contain the RegistryMiss record");
  require(text.find("CompiledDecline") != std::string::npos,
          "the dump did not contain the CompiledDecline record");
  require(text.find("UnsupportedInstruction") != std::string::npos,
          "the dump did not render the exit reason name");
  require(text.find("deadbeef") != std::string::npos,
          "the dump did not render the raw_word field");
  std::remove(path.c_str());
}

}  // namespace

int main() {
  test_registry_miss_is_recorded();
  test_compiled_decline_records_replayed_and_not_replayed();
  test_ring_evicts_at_capacity_and_query_reports_the_gap();
  test_dump_writes_every_retained_record();
  std::cout << "dispatch miss ring test passed\n";
  return 0;
}
