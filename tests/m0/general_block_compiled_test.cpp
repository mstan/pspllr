#include "compiled_dispatcher.hpp"
#include "compiled_program.h"
#include "compiled_registry.hpp"
#include "compiled_runtime.hpp"

#include "interpreter.hpp"
#include "scheduler.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <unordered_map>

namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;

extern "C" int psprecomp_generated_general_main_mixed_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_beql_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_bnel_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lui_delay_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" const PspCompiledProgramManifestV1*
psprecomp_general_main_mixed_manifest(void);
extern "C" std::uint32_t psprecomp_general_main_mixed_invoke(
    std::uint32_t implementation_id, PspCompiledRuntime* runtime,
    PspCompiledExitV1* exit, int* generated_result);

namespace {

constexpr std::uint32_t kBasePc = UINT32_C(0x00001000);
constexpr std::uint32_t kDataAddress = UINT32_C(0x00002000);
constexpr std::array<std::uint32_t, 8> kWords{
    UINT32_C(0x3c080000), UINT32_C(0x25082000),
    UINT32_C(0x24091234), UINT32_C(0xad090000),
    UINT32_C(0x8d0a0000), UINT32_C(0x012a5821),
    UINT32_C(0x112a0002), UINT32_C(0x240c0007),
};

[[noreturn]] void fail(const std::string& message) {
  std::cerr << message << '\n';
  std::exit(1);
}

void check(const bool condition, const std::string& message) {
  if (!condition) fail(message);
}

class TestMemory final : public pcpu::Memory {
 public:
  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    ++fetches;
    return read(address, value, fault);
  }

  bool load(const pcpu::CpuState&, const std::uint32_t address,
            const std::uint32_t size, std::uint32_t& value,
            pcpu::MemoryFault& fault) override {
    ++loads;
    if (size != 4U || (address & 3U) != 0U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "invalid scalar load"};
      return false;
    }
    return read(address, value, fault);
  }

  bool store(const pcpu::CpuState&, const std::uint32_t address,
             const std::uint32_t value, const std::uint32_t size,
             pcpu::MemoryFault& fault) override {
    ++stores;
    if (size != 4U || (address & 3U) != 0U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "invalid scalar store"};
      return false;
    }
    words[address] = value;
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
  std::uint32_t fetches{};
  std::uint32_t loads{};
  std::uint32_t stores{};

 private:
  bool read(const std::uint32_t address, std::uint32_t& value,
            pcpu::MemoryFault& fault) const {
    const auto found = words.find(address);
    if (found == words.end()) {
      fault = {pcpu::MemoryFaultKind::BusError, address, "missing word"};
      return false;
    }
    value = found->second;
    return true;
  }
};

class GeneratedProgram final : public pdispatch::CompiledProgramAdapter {
 public:
  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return psprecomp_general_main_mixed_manifest();
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId implementation_id,
      PspCompiledRuntime& runtime,
      PspCompiledExitV1& output) noexcept override {
    ++calls;
    last_id = implementation_id;
    int generated_result = 0;
    const auto status = psprecomp_general_main_mixed_invoke(
        implementation_id, &runtime, &output, &generated_result);
    return {static_cast<PspCompiledInvokeStatus>(status), generated_result};
  }

  std::size_t calls{};
  pdispatch::CompiledImplementationId last_id{};
};

pcpu::CpuState initial_state() {
  pcpu::CpuState state(pcpu::CoreId::Main);
  state.pc = kBasePc;
  state.next_pc = kBasePc + 4U;
  state.next_event_deadline = std::numeric_limits<std::uint64_t>::max();
  state.provenance.module = "synthetic/general-main-mixed";
  state.provenance.segment = ".text";
  state.provenance.edge = "ordinary-entry";
  state.provenance.post_relocation_digest =
      "sha256:relocated-image-v1:synthetic-general-main-mixed";
  state.provenance.last_executable_writer =
      "general-block-c-emitter-generate";
  state.provenance.instruction_visibility_epoch = 1U;
  return state;
}

TestMemory initial_memory() {
  TestMemory memory;
  for (std::size_t index = 0; index < kWords.size(); ++index) {
    memory.words[kBasePc + static_cast<std::uint32_t>(index * 4U)] =
        kWords[index];
  }
  return memory;
}

pdispatch::CompiledArtifactSpec registered_artifact() {
  return {
      "general-main-mixed-artifact",
      pcpu::CoreId::Main,
      initial_state().provenance,
      {{kBasePc, kBasePc + static_cast<std::uint32_t>(kWords.size() * 4U)}},
      {{901U, kBasePc, kBasePc + 4U, 0U, false}},
  };
}

using GeneratedBlock =
    int (*)(PspCompiledRuntime*, PspCompiledExitV1*);

pcpu::CpuState likely_state(const std::uint32_t pc,
                            const std::string& stem) {
  pcpu::CpuState state(pcpu::CoreId::Main);
  state.pc = pc;
  state.next_pc = pc + 4U;
  state.next_event_deadline = std::numeric_limits<std::uint64_t>::max();
  state.provenance.module = "synthetic/general-main-likely";
  state.provenance.segment = ".text";
  state.provenance.edge = stem;
  state.provenance.post_relocation_digest =
      "sha256:relocated-image-v1:synthetic-general-main-likely";
  state.provenance.last_executable_writer =
      "general-block-c-emitter-generate";
  state.provenance.instruction_visibility_epoch = 1U;
  return state;
}

void generated_likely_branch_differential() {
  constexpr std::uint32_t kDelay = UINT32_C(0x24030009);
  struct Case final {
    std::uint32_t pc;
    std::uint32_t word;
    GeneratedBlock generated;
    const char* stem;
    std::uint32_t left;
    std::uint32_t right;
    bool taken;
    const char* label;
  };
  const std::array<Case, 4U> cases{{
      {UINT32_C(0x3000), UINT32_C(0x50220002),
       psprecomp_generated_general_main_beql_compiled,
       "general_main_beql_compiled", 7U, 7U, true, "taken BEQL"},
      {UINT32_C(0x3000), UINT32_C(0x50220002),
       psprecomp_generated_general_main_beql_compiled,
       "general_main_beql_compiled", 7U, 8U, false, "annulled BEQL"},
      {UINT32_C(0x3100), UINT32_C(0x5422fffe),
       psprecomp_generated_general_main_bnel_compiled,
       "general_main_bnel_compiled", 7U, 8U, true, "taken BNEL"},
      {UINT32_C(0x3100), UINT32_C(0x5422fffe),
       psprecomp_generated_general_main_bnel_compiled,
       "general_main_bnel_compiled", 7U, 7U, false, "annulled BNEL"},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& test : cases) {
    auto expected = likely_state(test.pc, test.stem);
    expected.write_gpr(1U, test.left);
    expected.write_gpr(2U, test.right);
    TestMemory expected_memory;
    expected_memory.words[test.pc] = test.word;
    if (test.taken) {
      expected_memory.words[test.pc + 4U] = kDelay;
    }
    const std::size_t expected_steps = test.taken ? 2U : 1U;
    for (std::size_t index = 0U; index < expected_steps; ++index) {
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            std::string(test.label) +
                " interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);
    }

    auto compiled = likely_state(test.pc, test.stem);
    compiled.write_gpr(1U, test.left);
    compiled.write_gpr(2U, test.right);
    TestMemory memory;
    memory.words[test.pc] = test.word;
    if (test.taken) {
      memory.words[test.pc + 4U] = kDelay;
    }
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    PspCompiledExitV1 output{};
    check(test.generated(&runtime, &output) != 0,
          std::string(test.label) + " generated block did not complete");
    check(output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == expected_steps &&
              memory.fetches == expected_steps &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          std::string(test.label) +
              " generated likely branch diverged from the interpreter");
  }

  {
    constexpr std::uint32_t kPc = UINT32_C(0x3000);
    auto expected = likely_state(kPc, "general_main_beql_compiled");
    expected.write_gpr(1U, 7U);
    expected.write_gpr(2U, 7U);
    TestMemory expected_memory;
    expected_memory.words[kPc] = UINT32_C(0x50220002);
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "one-budget BEQL reference did not reach its delay");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_beql_compiled");
    compiled.write_gpr(1U, 7U);
    compiled.write_gpr(2U, 7U);
    TestMemory memory;
    memory.words[kPc] = UINT32_C(0x50220002);
    memory.words[kPc + 4U] = kDelay;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_beql_compiled(
              &runtime, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
              output.retired_instructions == 1U &&
              memory.fetches == 1U &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "one-budget generated BEQL crossed or lost its delay frontier");
  }

  {
    constexpr std::uint32_t kPc = UINT32_C(0x3000);
    auto compiled = likely_state(kPc, "general_main_beql_compiled");
    compiled.write_gpr(1U, 7U);
    compiled.write_gpr(2U, 7U);
    TestMemory memory;
    memory.words[kPc] = UINT32_C(0x50220002);
    memory.words[kPc + 4U] = kDelay ^ 1U;
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_beql_compiled(
              &runtime, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
              output.retired_instructions == 1U &&
              output.raw_word == (kDelay ^ 1U) &&
              output.expected_word == kDelay &&
              compiled.pc == kPc + 4U && compiled.in_delay_slot &&
              compiled.delay_slot_owner_pc == kPc &&
              memory.fetches == 2U &&
              runtime.quiescent_for_handoff(),
          "taken generated BEQL did not guard its live delay");
  }
}

void generated_lui_delay_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x08804120);
  constexpr std::uint32_t kBranch = UINT32_C(0x10400003);
  constexpr std::uint32_t kDelay = UINT32_C(0x3c070004);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value : {UINT32_C(0), UINT32_C(1)}) {
    auto expected =
        likely_state(kPc, "general_main_lui_delay_compiled");
    expected.write_gpr(2U, value);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kBranch;
    expected_memory.words[kPc + 4U] = kDelay;
    for (std::size_t index = 0U; index < 2U; ++index) {
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            "LUI-delay interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);
    }

    auto compiled =
        likely_state(kPc, "general_main_lui_delay_compiled");
    compiled.write_gpr(2U, value);
    TestMemory memory;
    memory.words[kPc] = kBranch;
    memory.words[kPc + 4U] = kDelay;
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_lui_delay_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 2U &&
              memory.fetches == 2U &&
              compiled.read_gpr(7U) == UINT32_C(0x00040000) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          value == 0U
              ? "taken generated BEQ+LUI diverged from the interpreter"
              : "untaken generated BEQ+LUI diverged from the interpreter");
  }

  auto compiled =
      likely_state(kPc, "general_main_lui_delay_compiled");
  compiled.write_gpr(2U, 0U);
  TestMemory memory;
  memory.words[kPc] = kBranch;
  memory.words[kPc + 4U] = kDelay ^ 1U;
  PspCompiledRuntime runtime(compiled, memory, timing, 2U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_lui_delay_compiled(
            &runtime, &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            output.retired_instructions == 1U &&
            output.raw_word == (kDelay ^ 1U) &&
            output.expected_word == kDelay &&
            compiled.pc == kPc + 4U && compiled.in_delay_slot &&
            compiled.delay_slot_owner_pc == kPc &&
            compiled.read_gpr(7U) == 0U && memory.fetches == 2U &&
            runtime.quiescent_for_handoff(),
        "generated BEQ+LUI did not guard its live delay");
}

}  // namespace

int main() {
  generated_likely_branch_differential();
  generated_lui_delay_differential();
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  auto expected = initial_state();
  auto expected_memory = initial_memory();
  for (std::size_t index = 0; index < kWords.size(); ++index) {
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "interpreter reference did not retire the mixed block");
    expected.retired_cycles += timing.cost(step.instruction);
  }

  auto compiled = initial_state();
  auto compiled_memory = initial_memory();
  PspCompiledRuntime runtime(compiled, compiled_memory, timing, kWords.size());
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_mixed_compiled(&runtime, &output) != 0,
        "generated general Main block did not complete");
  check(runtime.quiescent_for_handoff(),
        "generated general Main block retained runtime authority");
  check(pcpu::same_cpu_state(compiled, expected),
        "generated general Main block diverged from the interpreter");
  check(compiled_memory.words == expected_memory.words &&
            compiled_memory.words[kDataAddress] == UINT32_C(0x00001234),
        "generated general Main block diverged in scalar memory");
  check(compiled_memory.fetches == kWords.size() &&
            compiled_memory.loads == 1U && compiled_memory.stores == 1U &&
            output.retired_instructions == kWords.size() &&
            compiled.pc == UINT32_C(0x00001024) &&
            compiled.next_pc == UINT32_C(0x00001028) &&
            !compiled.in_delay_slot &&
            compiled.read_gpr(10U) == UINT32_C(0x00001234) &&
            compiled.read_gpr(11U) == UINT32_C(0x00002468) &&
            compiled.read_gpr(12U) == 7U,
        "generated general Main block lost exact retire/control state");

  auto split_expected = initial_state();
  auto split_expected_memory = initial_memory();
  for (std::size_t index = 0; index + 1U < kWords.size(); ++index) {
    const auto step = interpreter.step(split_expected, split_expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "split interpreter reference did not reach the delay frontier");
    split_expected.retired_cycles += timing.cost(step.instruction);
  }
  auto split = initial_state();
  auto split_memory = initial_memory();
  PspCompiledRuntime split_runtime(split, split_memory, timing,
                                   kWords.size() - 1U);
  PspCompiledExitV1 split_output{};
  check(psprecomp_generated_general_main_mixed_compiled(
            &split_runtime, &split_output) == 0,
        "exact budget unexpectedly executed the general-block delay");
  check(split_output.reason ==
            PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
            split_output.retired_instructions == kWords.size() - 1U &&
            split_runtime.quiescent_for_handoff() &&
            pcpu::same_cpu_state(split, split_expected) &&
            split_memory.words == split_expected_memory.words &&
            split.pc == UINT32_C(0x0000101c) &&
            split.next_pc == UINT32_C(0x00001024) &&
            split.in_delay_slot &&
            split.delay_slot_owner_pc == UINT32_C(0x00001018),
        "general block lost its exact control-to-delay budget frontier");
  const auto resumed = interpreter.step(split, split_memory);
  check(resumed.status == pcpu::StepStatus::Retired,
        "interpreter could not resume the generated delay frontier");
  split.retired_cycles += timing.cost(resumed.instruction);
  check(pcpu::same_cpu_state(split, expected) &&
            split_memory.words == expected_memory.words,
        "interpreter resumption from the generated delay diverged");

  auto dispatched = initial_state();
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  auto dispatched_memory = initial_memory();
  pdispatch::CompiledBlockRegistry registry({registered_artifact()});
  GeneratedProgram program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  pcpu::CooperativeScheduler scheduler;
  const auto summary = dispatcher.run(
      dispatched, media_engine, dispatched_memory, interpreter, scheduler,
      kWords.size(), timing);
  check(summary.reason ==
                pdispatch::CompiledDispatchStopReason::InstructionBudget &&
            summary.instructions == kWords.size() &&
            summary.implementation_id == 901U &&
            program.calls == 1U && program.last_id == 901U &&
            pcpu::same_cpu_state(dispatched, expected) &&
            dispatched_memory.words == expected_memory.words,
        "registered generated general block diverged through the dispatcher");
  std::cout << "general compiled block differential passed\n";
  return 0;
}
