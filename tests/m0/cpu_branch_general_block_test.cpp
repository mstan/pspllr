#include "checkpoint.hpp"
#include "compiled_runtime.hpp"
#include "corpus_runner.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

extern "C" int psprecomp_generated_cpu_branch_general_first_entry(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);

namespace {

namespace pcorpus = psprecomp::corpus;
namespace pcosim = psprecomp::cosim;
namespace pcpu = psprecomp::cpu;
namespace pmemory = psprecomp::memory;

constexpr std::uint32_t kEntry = 0x0880463cU;
constexpr std::uint32_t kEnd = 0x0880465cU;
constexpr std::uint32_t kJal = 0x08804654U;
constexpr std::uint32_t kDelay = 0x08804658U;
constexpr std::uint32_t kTarget = 0x08804340U;
constexpr std::uint32_t kLink = 0x0880465cU;
constexpr std::uint32_t kStack = 0x09ffeff0U;
constexpr std::array<std::uint32_t, 8U> kRelocatedWords{{
    0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
    0xafc40000U, 0xafc50004U, 0x0e2010d0U, 0x00000000U,
}};
constexpr char kModule[] =
    "pspautotests/cpu/cpu_alu/cpu_branch.prx";
constexpr char kDigest[] =
    "sha256:relocated-image-v1:"
    "2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35";

void require(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

void require_prepared(const pcorpus::PreparedCpuBranchFirstBlock& prepared,
                      const std::string& lane) {
  require(prepared.ready(), lane + " preparation failed: " + prepared.detail);
  require(prepared.begin_pc == kEntry &&
              prepared.end_pc == kEnd &&
              prepared.words.size() == kRelocatedWords.size() &&
              std::equal(prepared.words.begin(), prepared.words.end(),
                         kRelocatedWords.begin()),
          lane + " lost the exact first relocated block");
  const auto& provenance = prepared.main.provenance;
  require(provenance.module == kModule && provenance.segment == ".text" &&
              provenance.edge == "hash-pinned test-main" &&
              provenance.post_relocation_digest == kDigest &&
              provenance.last_executable_writer == "PrxImage+MemoryAdapter" &&
              provenance.instruction_visibility_epoch == 1U,
          lane + " lost the authoritative relocated identity");
}

void step_interpreter(pcorpus::PreparedCpuBranchFirstBlock& prepared,
                      const std::size_t count,
                      const pcpu::InstructionTiming& timing) {
  pcpu::Interpreter interpreter;
  for (std::size_t index = 0U; index < count; ++index) {
    const auto step = interpreter.step(prepared.main, *prepared.memory);
    require(step.status == pcpu::StepStatus::Retired,
            "interpreter did not retire the real cpu_branch prefix");
    prepared.main.retired_cycles += timing.cost(step.instruction);
  }
}

void require_complete_match(
    const pcorpus::PreparedCpuBranchFirstBlock& interpreted,
    const pcorpus::PreparedCpuBranchFirstBlock& compiled,
    const std::string& frontier) {
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, interpreted.main.retired_cycles,
                          interpreted.main, interpreted.media_engine,
                          *interpreted.memory))
              .waiting(),
          frontier + " interpreter checkpoint was not admitted first");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, compiled.main.retired_cycles, compiled.main,
                              compiled.media_engine, *compiled.memory));
  require(comparison.equal() && !protocol.failed(),
          frontier + " diverged at " + comparison.field);
}

void exact_frontier_matches(const std::size_t budget) {
  auto interpreted =
      pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
  auto compiled =
      pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
  require_prepared(interpreted, "interpreter");
  require_prepared(compiled, "compiled");

  const pcpu::InstructionTiming timing;
  step_interpreter(interpreted, budget, timing);

  PspCompiledRuntime runtime(compiled.main, *compiled.memory, timing, budget);
  PspCompiledExitV1 output{};
  const auto generated =
      psprecomp_generated_cpu_branch_general_first_entry(&runtime, &output);
  require(runtime.quiescent_for_handoff(),
          "real general block retained runtime authority");
  require(output.retired_instructions == budget,
          "real general block retired the wrong instruction count");
  require_complete_match(interpreted, compiled,
                         budget == 7U ? "seven-retire frontier"
                                      : "eight-retire frontier");

  if (budget == 7U) {
    require(generated == 0 &&
                output.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                compiled.main.pc == kDelay &&
                compiled.main.next_pc == kTarget &&
                compiled.main.in_delay_slot &&
                compiled.main.delay_slot_owner_pc == kJal &&
                compiled.main.read_gpr(31U) == kLink &&
                compiled.main.read_gpr(29U) == kStack &&
                compiled.main.read_gpr(30U) == kStack,
            "real general block lost its control-to-delay frontier");
  } else {
    require(budget == 8U && generated != 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                compiled.main.pc == kTarget &&
                compiled.main.next_pc == kTarget + 4U &&
                !compiled.main.in_delay_slot &&
                compiled.main.delay_slot_owner_pc == 0U &&
                compiled.main.read_gpr(31U) == kLink &&
                compiled.main.read_gpr(29U) == kStack &&
                compiled.main.read_gpr(30U) == kStack,
            "real general block lost its post-delay target frontier");
  }
}

void replace_live_jal_with_nop(
    pcorpus::PreparedCpuBranchFirstBlock& prepared) {
  pcpu::MemoryFault fault;
  require(prepared.memory->cpu_write(prepared.main, kJal, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, kJal, 4U,
                  fault) &&
              prepared.memory->cache_operation(
                  prepared.main, pmemory::CacheOperation::InstructionInvalidate,
                  kJal, 4U, fault),
          "could not expose the live real-block JAL mutation");
}

void live_word_rejects_before_control_effects() {
  auto interpreted =
      pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
  auto compiled =
      pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
  require_prepared(interpreted, "mutated interpreter");
  require_prepared(compiled, "mutated compiled");
  replace_live_jal_with_nop(interpreted);
  replace_live_jal_with_nop(compiled);

  const pcpu::InstructionTiming timing;
  step_interpreter(interpreted, 6U, timing);
  std::uint32_t observed_word = UINT32_MAX;
  pcpu::MemoryFault observed_fault;
  require(interpreted.memory->fetch_u32(interpreted.main, kJal,
                                         observed_word, observed_fault) &&
              observed_word == 0U,
          "interpreter oracle could not observe the mutated JAL guard");
  PspCompiledExitV1 output{};
  {
    PspCompiledRuntime runtime(compiled.main, *compiled.memory, timing, 7U);
    const auto generated =
        psprecomp_generated_cpu_branch_general_first_entry(&runtime, &output);
    require(generated == 0 && !runtime.quiescent_for_handoff(),
            "live real-block mutation did not retain its captured rejection");
    require(output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                output.retired_instructions == 6U,
            "live real-block mutation lost its content-mismatch frontier");
    require(output.raw_word == 0U &&
                output.expected_word == kRelocatedWords[6],
            "live real-block mutation lost its exact word evidence");
    require(compiled.main.pc == kJal && compiled.main.next_pc == kDelay &&
                !compiled.main.in_delay_slot &&
                compiled.main.read_gpr(31U) != kLink,
            "live real-block mutation crossed the guarded JAL");
  }
  require_complete_match(interpreted, compiled,
                         "live-word rejection frontier");
}

void provenance_rejects_atomically() {
  auto prepared =
      pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
  require_prepared(prepared, "stale-provenance");
  prepared.main.provenance.instruction_visibility_epoch += 1U;
  const auto before_state = prepared.main;
  const auto before_memory = prepared.memory->cosim_checkpoint();

  const pcpu::InstructionTiming timing;
  PspCompiledRuntime runtime(prepared.main, *prepared.memory, timing, 8U);
  PspCompiledExitV1 output{};
  require(psprecomp_generated_cpu_branch_general_first_entry(
              &runtime, &output) == 0 &&
              runtime.quiescent_for_handoff() &&
              output.reason == PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
              output.retired_instructions == 0U &&
              pcpu::same_cpu_state(prepared.main, before_state) &&
              prepared.memory->cosim_checkpoint() == before_memory,
          "stale real-block provenance exposed architectural effects");
}

}  // namespace

int main() {
  try {
    exact_frontier_matches(7U);
    exact_frontier_matches(8U);
    live_word_rejects_before_control_effects();
    provenance_rejects_atomically();
    std::cout << "real cpu_branch general-block bridge passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "real cpu_branch general-block bridge failed: "
              << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
