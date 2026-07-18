#include "checkpoint.hpp"
#include "compiled_dispatcher.hpp"
#include "compiled_program.hpp"
#include "corpus_runner.hpp"
#include "machine_memory.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

extern "C" const PspCompiledProgramManifestV1
    psprecomp_generated_cpu_branch_manifest;
extern "C" std::uint32_t psprecomp_generated_cpu_branch_invoke(
    std::uint32_t implementation_id, PspCompiledRuntime* runtime,
    PspCompiledExitV1* exit, int* generated_result);

namespace {

namespace pcorpus = psprecomp::corpus;
namespace pcosim = psprecomp::cosim;
namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;
namespace pmemory = psprecomp::memory;

constexpr std::uint32_t kImplementationId = 301U;
constexpr std::uint32_t kEntry = 0x0880463cU;
constexpr std::uint32_t kJal = 0x08804654U;
constexpr std::uint32_t kDelay = 0x08804658U;
constexpr std::uint32_t kTarget = 0x08804340U;
constexpr std::uint32_t kLink = 0x0880465cU;
constexpr std::uint32_t kInitialStack = 0x09fff000U;
constexpr std::uint32_t kStack = kInitialStack - 16U;
constexpr std::uint32_t kSentinel = 0x0badf00cU;
constexpr std::array<std::uint32_t, 4> kInitialStackWords{{
    0U, 0U, 0U, kSentinel,
}};
constexpr char kArtifactId[] =
    "pspautotests/cpu/cpu_alu/cpu_branch.prx";
constexpr char kRelocatedDigest[] =
    "sha256:relocated-image-v1:"
    "2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35";

void require(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

class GeneratedAdapter final : public pdispatch::CompiledProgramAdapter {
 public:
  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return &psprecomp_generated_cpu_branch_manifest;
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId implementation_id,
      PspCompiledRuntime& runtime,
      PspCompiledExitV1& output) noexcept override {
    int generated_result = 0;
    const auto status = psprecomp_generated_cpu_branch_invoke(
        implementation_id, &runtime, &output, &generated_result);
    return {static_cast<PspCompiledInvokeStatus>(status), generated_result};
  }
};

struct PreparedPair final {
  PreparedPair()
      : interpreted(
            pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX)),
        compiled(
            pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX)),
        registry(pdispatch::import_compiled_program_manifest(
            psprecomp_generated_cpu_branch_manifest)),
        dispatcher(registry, adapter) {
    require(interpreted.ready(),
            "interpreter cpu_branch preparation failed: " +
                interpreted.detail);
    require(compiled.ready(),
            "compiled cpu_branch preparation failed: " + compiled.detail);
  }

  pcorpus::PreparedCpuBranchFirstBlock interpreted;
  pcorpus::PreparedCpuBranchFirstBlock compiled;
  pdispatch::CompiledBlockRegistry registry;
  GeneratedAdapter adapter;
  pdispatch::SingleMainCompiledDispatcher dispatcher;
  pcpu::CooperativeScheduler interpreted_scheduler;
  pcpu::CooperativeScheduler compiled_scheduler;
};

struct PairSummary final {
  pcpu::RunSummary interpreted;
  pdispatch::CompiledDispatchSummary compiled;
};

PairSummary run_pair(PreparedPair& pair, const std::size_t budget) {
  const pcpu::Interpreter interpreter;
  const pcpu::InstructionTiming timing;
  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, interpreter, budget, timing);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      interpreter, pair.compiled_scheduler, budget, timing);
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id == kImplementationId &&
              result.interpreted.cycle == result.compiled.cycle,
          "cpu_branch engines did not stop at the exact requested frontier");

  pcosim::Protocol protocol;
  require(protocol.submit(
                       pcosim::Engine::Interpreter,
                       pcosim::make_checkpoint(
                           0U, result.interpreted.cycle,
                           pair.interpreted.main,
                           pair.interpreted.media_engine,
                           *pair.interpreted.memory))
              .waiting(),
          "cpu_branch interpreter checkpoint was not admitted first");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, result.compiled.cycle, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal() && !protocol.failed(),
          "compiled cpu_branch block diverged at " + comparison.field);
  return result;
}

void require_stack_state(
    pcorpus::PreparedCpuBranchFirstBlock& prepared,
    const std::array<std::uint32_t, 4>& expected = kInitialStackWords) {
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < expected.size(); ++index) {
    const auto address = kStack + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t backing = 1U;
    std::uint32_t cached = 1U;
    require(prepared.memory->device_read(address, 4U, backing, fault) &&
                backing == 0U,
            "cpu_branch prologue leaked a dirty stack store to backing");
    require(prepared.memory->cpu_read(prepared.main,
                                      pmemory::CpuReadKind::Data, address, 4U,
                                      cached, fault) &&
                cached == expected[index],
            "cpu_branch prologue produced the wrong D-cache stack word");
  }
}

void manifest_is_exact_hash_pinned_data() {
  const auto& manifest = psprecomp_generated_cpu_branch_manifest;
  require(manifest.abi_version == PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION &&
              manifest.struct_size == sizeof(PspCompiledProgramManifestV1) &&
              manifest.artifact_count == 1U && manifest.artifacts != nullptr,
          "generated cpu_branch manifest header changed");
  const auto& artifact = manifest.artifacts[0];
  require(std::string(artifact.artifact_id) == kArtifactId &&
              artifact.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              artifact.span_count == 1U && artifact.spans != nullptr &&
              artifact.spans[0].begin == kEntry &&
              artifact.spans[0].end == kLink && artifact.entry_count == 1U &&
              artifact.entries != nullptr &&
              artifact.entries[0].implementation_id == kImplementationId &&
              artifact.entries[0].block != nullptr,
          "generated cpu_branch artifact routing changed");
  const auto& block = *artifact.entries[0].block;
  require(block.entry_pc == kEntry && block.entry_next_pc == kEntry + 4U &&
              block.entry_in_delay_slot == 0U &&
              block.entry_delay_slot_owner_pc == 0U &&
              block.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              block.instruction_visibility_epoch == 1U &&
              std::string(block.module) == kArtifactId &&
              std::string(block.segment) == ".text" &&
              std::string(block.edge) == "hash-pinned test-main" &&
              std::string(block.post_relocation_digest) == kRelocatedDigest &&
              std::string(block.last_executable_writer) ==
                  "PrxImage+MemoryAdapter",
          "generated cpu_branch block lost exact prepared identity");

  PspCompiledExitV1 untouched{};
  untouched.reason = PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION;
  int generated_result = 71;
  require(psprecomp_generated_cpu_branch_invoke(
              999U, nullptr, &untouched, &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "unknown cpu_branch implementation ID had side effects");
  require(psprecomp_generated_cpu_branch_invoke(
              kImplementationId, nullptr, &untouched, &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "invalid cpu_branch invocation arguments reached generated code");
}

void exact_call_and_delay_frontiers_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 7U);
    require(pair.compiled.main.pc == kDelay &&
                pair.compiled.main.next_pc == kTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kJal &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kStack &&
                pair.compiled.main.read_gpr(30U) == kStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled cpu_branch lost its seven-retire JAL delay frontier");
    require_stack_state(pair.interpreted);
    require_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 8U);
    require(pair.compiled.main.pc == kTarget &&
                pair.compiled.main.next_pc == kTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kStack &&
                pair.compiled.main.read_gpr(30U) == kStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 8U,
            "compiled cpu_branch lost its eight-retire call target frontier");
    require_stack_state(pair.interpreted);
    require_stack_state(pair.compiled);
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
          "could not expose the live cpu_branch JAL mutation");
}

void live_jal_content_mismatch_replays_exactly() {
  PreparedPair pair;
  replace_live_jal_with_nop(pair.interpreted);
  replace_live_jal_with_nop(pair.compiled);
  const auto summary = run_pair(pair, 7U);
  require(pair.compiled.main.pc == kDelay &&
              pair.compiled.main.next_pc == kLink &&
              !pair.compiled.main.in_delay_slot &&
              pair.compiled.main.delay_slot_owner_pc == 0U &&
              pair.compiled.main.read_gpr(31U) == kSentinel &&
              summary.compiled.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
              summary.compiled.compiled_exit.retired_instructions == 6U &&
              summary.compiled.compiled_exit.raw_word == 0U &&
              summary.compiled.compiled_exit.expected_word == 0x0e2010d0U,
          "live cpu_branch JAL mutation lost exact captured-fetch replay");
  require_stack_state(pair.interpreted);
  require_stack_state(pair.compiled);
}

void distinct_store_sources_match() {
  constexpr std::uint32_t kA0 = 0x11112222U;
  constexpr std::uint32_t kA1 = 0x33334444U;
  constexpr std::uint32_t kOldFramePointer = 0x55556666U;
  constexpr std::array<std::uint32_t, 4> kExpected{{
      kA0, kA1, kOldFramePointer, kSentinel,
  }};
  PreparedPair pair;
  for (auto* prepared : {&pair.interpreted, &pair.compiled}) {
    prepared->main.write_gpr(4U, kA0);
    prepared->main.write_gpr(5U, kA1);
    prepared->main.write_gpr(30U, kOldFramePointer);
  }
  static_cast<void>(run_pair(pair, 8U));
  require_stack_state(pair.interpreted, kExpected);
  require_stack_state(pair.compiled, kExpected);
}

void direct_invocation_and_provenance_rejection() {
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    PspCompiledExitV1 output{};
    int generated_result = 0;
    PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                               pcpu::InstructionTiming{}, 9U);
    const auto status = psprecomp_generated_cpu_branch_invoke(
        kImplementationId, &runtime, &output, &generated_result);
    require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                generated_result != 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                output.retired_instructions == 8U &&
                prepared.main.retired_cycles == 8U &&
                prepared.main.pc == kTarget && runtime.quiescent_for_handoff(),
            "budget-nine direct cpu_branch invocation did not stop at block end");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.provenance.edge = "stale edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale cpu_branch provenance reached generated instructions");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected cpu_branch provenance changed CPU or memory state");
  }
}

}  // namespace

int main() {
  try {
    manifest_is_exact_hash_pinned_data();
    exact_call_and_delay_frontiers_match();
    live_jal_content_mismatch_replays_exactly();
    distinct_store_sources_match();
    direct_invocation_and_provenance_rejection();
    std::cout << "compiled cpu_branch first-block tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "compiled cpu_branch first-block test failed: "
              << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
