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
constexpr std::uint32_t kSecondImplementationId = 302U;
constexpr std::uint32_t kThirdImplementationId = 303U;
constexpr std::uint32_t kEntry = 0x0880463cU;
constexpr std::uint32_t kJal = 0x08804654U;
constexpr std::uint32_t kDelay = 0x08804658U;
constexpr std::uint32_t kTarget = 0x08804340U;
constexpr std::uint32_t kLink = 0x0880465cU;
constexpr std::uint32_t kSecondEntry = 0x08804340U;
constexpr std::uint32_t kSecondLw = 0x08804358U;
constexpr std::uint32_t kSecondJal = 0x08804364U;
constexpr std::uint32_t kSecondDelay = 0x08804368U;
constexpr std::uint32_t kSecondTarget = 0x08804378U;
constexpr std::uint32_t kSecondLink = 0x0880436cU;
constexpr std::uint32_t kThirdEntry = 0x08804378U;
constexpr std::uint32_t kThirdLui = 0x08804384U;
constexpr std::uint32_t kThirdAddiu = 0x08804388U;
constexpr std::uint32_t kThirdLw = 0x0880438cU;
constexpr std::uint32_t kThirdJal = 0x08804390U;
constexpr std::uint32_t kThirdDelay = 0x08804394U;
constexpr std::uint32_t kThirdTarget = 0x08808028U;
constexpr std::uint32_t kThirdLink = 0x08804398U;
constexpr std::uint32_t kOutputArgument = 0x0881bb20U;
constexpr std::uint32_t kInitialStack = 0x09fff000U;
constexpr std::uint32_t kStack = kInitialStack - 16U;
constexpr std::uint32_t kSecondStack = kStack - 16U;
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
              result.compiled.implementation_id ==
                  (budget <= 8U ? kImplementationId
                   : budget <= 19U ? kSecondImplementationId
                                   : kThirdImplementationId) &&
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

void require_second_block_stack_state(
    pcorpus::PreparedCpuBranchFirstBlock& prepared,
    const std::uint32_t first_word = 0xffffffffU) {
  const std::array<std::uint32_t, 4> expected{{
      first_word, 0U, kStack, kLink,
  }};
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < expected.size(); ++index) {
    const auto address =
        kSecondStack + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t backing = 1U;
    std::uint32_t cached = 1U;
    require(prepared.memory->device_read(address, 4U, backing, fault) &&
                backing == 0U,
            "cpu_branch second block leaked a dirty stack store to backing");
    require(prepared.memory->cpu_read(prepared.main,
                                      pmemory::CpuReadKind::Data, address, 4U,
                                      cached, fault) &&
                cached == expected[index],
            "cpu_branch second block produced the wrong D-cache stack word");
  }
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
              artifact.span_count == 3U && artifact.spans != nullptr &&
              artifact.spans[0].begin == kSecondEntry &&
              artifact.spans[0].end == kSecondLink &&
              artifact.spans[1].begin == kThirdEntry &&
              artifact.spans[1].end == kThirdLink &&
              artifact.spans[2].begin == kEntry &&
              artifact.spans[2].end == kLink && artifact.entry_count == 3U &&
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
  const auto& second_entry = artifact.entries[1];
  require(second_entry.implementation_id == kSecondImplementationId &&
              second_entry.block != nullptr,
          "generated cpu_branch test_jal entry routing changed");
  const auto& second_block = *second_entry.block;
  require(second_block.entry_pc == kSecondEntry &&
              second_block.entry_next_pc == kSecondEntry + 4U &&
              second_block.entry_in_delay_slot == 0U &&
              second_block.entry_delay_slot_owner_pc == 0U &&
              second_block.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              second_block.instruction_visibility_epoch == 1U &&
              std::string(second_block.module) == kArtifactId &&
              std::string(second_block.segment) == ".text" &&
              std::string(second_block.edge) == "hash-pinned test-main" &&
              std::string(second_block.post_relocation_digest) ==
                  kRelocatedDigest &&
              std::string(second_block.last_executable_writer) ==
                  "PrxImage+MemoryAdapter",
          "generated cpu_branch second block lost exact prepared identity");
  const auto& third_entry = artifact.entries[2];
  require(third_entry.implementation_id == kThirdImplementationId &&
              third_entry.block != nullptr,
          "generated cpu_branch output-call entry routing changed");
  const auto& third_block = *third_entry.block;
  require(third_block.entry_pc == kThirdEntry &&
              third_block.entry_next_pc == kThirdEntry + 4U &&
              third_block.entry_in_delay_slot == 0U &&
              third_block.entry_delay_slot_owner_pc == 0U &&
              third_block.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              third_block.instruction_visibility_epoch == 1U &&
              std::string(third_block.module) == kArtifactId &&
              std::string(third_block.segment) == ".text" &&
              std::string(third_block.edge) == "hash-pinned test-main" &&
              std::string(third_block.post_relocation_digest) ==
                  kRelocatedDigest &&
              std::string(third_block.last_executable_writer) ==
                  "PrxImage+MemoryAdapter",
          "generated cpu_branch third block lost exact prepared identity");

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
  require(psprecomp_generated_cpu_branch_invoke(
              kSecondImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "invalid second-block invocation arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kThirdImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "invalid third-block invocation arguments reached generated code");
}

void exact_second_block_frontiers_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 14U);
    require(pair.compiled.main.pc == kSecondLw &&
                pair.compiled.main.next_pc == kSecondLw + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(10U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled cpu_branch lost its exact pre-LW frontier");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 15U);
    require(pair.compiled.main.pc == kSecondLw + 4U &&
                pair.compiled.main.next_pc == kSecondLw + 8U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(10U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled cpu_branch lost its exact post-LW/cache frontier");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 17U);
    require(pair.compiled.main.pc == kSecondJal &&
                pair.compiled.main.next_pc == kSecondDelay &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(10U) == kLink &&
                pair.compiled.main.read_gpr(8U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 9U,
            "compiled cpu_branch second block lost its pre-JAL frontier");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 18U);
    require(pair.compiled.main.pc == kSecondDelay &&
                pair.compiled.main.next_pc == kSecondTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kSecondJal &&
                pair.compiled.main.read_gpr(31U) == kSecondLink &&
                pair.compiled.main.read_gpr(10U) == kLink &&
                pair.compiled.main.read_gpr(8U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 10U,
            "compiled cpu_branch second block lost its JAL delay frontier");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 19U);
    require(pair.compiled.main.pc == kSecondTarget &&
                pair.compiled.main.next_pc == kSecondTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                pair.compiled.main.read_gpr(10U) == kLink &&
                pair.compiled.main.read_gpr(8U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 11U,
            "compiled cpu_branch second block lost its eleven-retire target");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
}

void exact_third_block_frontiers_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 22U);
    require(pair.compiled.main.pc == kThirdLui &&
                pair.compiled.main.next_pc == kThirdLui + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled cpu_branch third block lost its post-store frontier");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 23U);
    require(pair.compiled.main.pc == kThirdAddiu &&
                pair.compiled.main.next_pc == kThirdAddiu + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 4U,
            "compiled cpu_branch third block lost its post-LUI frontier");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 25U);
    require(pair.compiled.main.pc == kThirdJal &&
                pair.compiled.main.next_pc == kThirdJal + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) == kOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled cpu_branch third block lost its pre-output-call frontier");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 26U);
    require(pair.compiled.main.pc == kThirdDelay &&
                pair.compiled.main.next_pc == kThirdTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kThirdJal &&
                pair.compiled.main.read_gpr(4U) == kOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kThirdLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled cpu_branch third block lost its output-call delay frontier");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 27U);
    require(pair.compiled.main.pc == kThirdTarget &&
                pair.compiled.main.next_pc == kThirdTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(4U) == kOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kThirdLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 8U,
            "compiled cpu_branch third block crossed the first output boundary");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
}

void first_output_boundary_services_and_resumes_exactly() {
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "prepared cpu_branch did not expose its first output boundary");
    const auto interpreted = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 28U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
        pcpu::Interpreter{}, pair.compiled_scheduler, 28U,
        pcpu::InstructionTiming{}, nullptr, compiled_boundary);
    require(interpreted.reason == pcpu::StopReason::InstructionBoundary &&
                interpreted.instructions == 27U && interpreted.cycle == 27U &&
                compiled.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
                compiled.scheduler_reason ==
                    pcpu::StopReason::InstructionBoundary &&
                compiled.instructions == 27U && compiled.cycle == 27U &&
                pair.compiled.main.pc == kThirdTarget &&
                pair.compiled.main.next_pc == kThirdTarget + 4U,
            "compiled cpu_branch crossed or missed its first output boundary");

    pcosim::Protocol before_service;
    require(before_service
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 27U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "pre-output interpreter checkpoint was not admitted");
    const auto before_comparison = before_service.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 27U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(before_comparison.equal(),
            "compiled first-output frontier diverged at " +
                before_comparison.field);

    const auto interpreted_output =
        pcorpus::service_cpu_branch_first_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_first_output(pair.compiled);
    constexpr char kFirstLine[] = "jal: ra order: 00000002\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.output_calls == 1U &&
                compiled_output.output_calls == 1U &&
                interpreted_output.transcript == kFirstLine &&
                compiled_output.transcript == kFirstLine &&
                pair.compiled.main.pc == kThirdLink &&
                pair.compiled.main.next_pc == kThirdLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 24U &&
                pair.compiled.main.retired_cycles == 27U,
            "compiled cpu_branch first output was not serviced exactly");

    pcosim::Protocol after_service;
    require(after_service
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 27U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "post-output interpreter checkpoint was not admitted");
    const auto after_comparison = after_service.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 27U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(after_comparison.equal(),
            "compiled first-output service diverged at " +
                after_comparison.field);

    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
        pcpu::Interpreter{}, pair.compiled_scheduler, 1U,
        pcpu::InstructionTiming{}, nullptr, compiled_boundary);
    require(interpreted_resume.reason == pcpu::StopReason::InstructionBudget &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                compiled_resume.instructions == 1U &&
                pair.compiled.main.pc == kThirdLink + 4U,
            "compiled dispatcher did not resume after first output service");
    pcosim::Protocol resumed;
    require(resumed
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 28U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "resumed interpreter checkpoint was not admitted");
    const auto resumed_comparison = resumed.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 28U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(resumed_comparison.equal(),
            "compiled post-output resume diverged at " +
                resumed_comparison.field);
  }
  {
    PreparedPair pair;
    auto* boundary = pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(boundary != nullptr, "exact-budget output boundary was unavailable");
    const auto exact_budget = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
        pcpu::Interpreter{}, pair.compiled_scheduler, 27U,
        pcpu::InstructionTiming{}, nullptr, boundary);
    const auto premature =
        pcorpus::service_cpu_branch_first_output(pair.compiled);
    require(exact_budget.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                exact_budget.instructions == 27U &&
                premature.status ==
                    pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly serviced the landed output boundary");
    const auto observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
        pcpu::Interpreter{}, pair.compiled_scheduler, 1U,
        pcpu::InstructionTiming{}, nullptr, boundary);
    const auto serviced =
        pcorpus::service_cpu_branch_first_output(pair.compiled);
    require(observed.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
                observed.instructions == 0U && serviced.serviced(),
            "resumed dispatcher did not observe the landed output boundary");
  }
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

void replace_second_delay_link_value(
    pcorpus::PreparedCpuBranchFirstBlock& prepared) {
  pcpu::MemoryFault fault;
  require(prepared.memory->cpu_write(prepared.main, kSecondDelay,
                                     0x241f0003U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate,
                  kSecondDelay, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate,
                  kSecondDelay, 4U, fault),
          "could not expose the live cpu_branch second-block delay mutation");
}

void live_second_delay_content_mismatch_replays_exactly() {
  PreparedPair pair;
  replace_second_delay_link_value(pair.interpreted);
  replace_second_delay_link_value(pair.compiled);
  const auto summary = run_pair(pair, 19U);
  require(pair.compiled.main.pc == kSecondTarget &&
              pair.compiled.main.next_pc == kSecondTarget + 4U &&
              !pair.compiled.main.in_delay_slot &&
              pair.compiled.main.delay_slot_owner_pc == 0U &&
              pair.compiled.main.read_gpr(31U) == 3U &&
              summary.compiled.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
              summary.compiled.compiled_exit.retired_instructions == 10U &&
              summary.compiled.compiled_exit.raw_word == 0x241f0003U &&
              summary.compiled.compiled_exit.expected_word == 0x241f0002U,
          "live cpu_branch second-block delay mutation lost captured-fetch replay");
  require_second_block_stack_state(pair.interpreted);
  require_second_block_stack_state(pair.compiled);
}

void replace_live_word(pcorpus::PreparedCpuBranchFirstBlock& prepared,
                       const std::uint32_t address,
                       const std::uint32_t word) {
  pcpu::MemoryFault fault;
  require(prepared.memory->cpu_write(prepared.main, address, word, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, address,
                  4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate, address,
                  4U, fault),
          "could not expose a live cpu_branch mutation");
}

void live_second_lw_and_jal_mismatches_replay_exactly() {
  {
    PreparedPair pair;
    replace_live_word(pair.interpreted, kSecondLw, 0U);
    replace_live_word(pair.compiled, kSecondLw, 0U);
    const auto summary = run_pair(pair, 15U);
    require(pair.compiled.main.pc == kSecondLw + 4U &&
                pair.compiled.main.next_pc == kSecondLw + 8U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions == 6U &&
                summary.compiled.compiled_exit.raw_word == 0U &&
                summary.compiled.compiled_exit.expected_word == 0x8fc20000U,
            "live second-block LW mutation lost exact captured replay");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    replace_live_word(pair.interpreted, kSecondJal, 0U);
    replace_live_word(pair.compiled, kSecondJal, 0U);
    const auto summary = run_pair(pair, 18U);
    require(pair.compiled.main.pc == kSecondDelay &&
                pair.compiled.main.next_pc == kSecondLink &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions == 9U &&
                summary.compiled.compiled_exit.raw_word == 0U &&
                summary.compiled.compiled_exit.expected_word == 0x0e2010deU,
            "live second-block JAL mutation lost exact captured replay");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
}

void live_third_block_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 4> kMutations{{
      {kThirdLui, 0U, 0x3c020882U, 23U, 3U},
      {kThirdAddiu, 0U, 0x2444bb20U, 24U, 4U},
      {kThirdJal, 0U, 0x0e20200aU, 26U, 6U},
      {kThirdDelay, 0x27dd0004U, 0x03c0e821U, 27U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary = run_pair(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live third-block mutation lost exact captured-fetch replay");
    if (mutation.address == kThirdLui) {
      require(pair.compiled.main.pc == kThirdAddiu &&
                  pair.compiled.main.next_pc == kThirdAddiu + 4U &&
                  pair.compiled.main.read_gpr(2U) == 2U,
              "mutated third-block LUI replay produced the wrong frontier");
    } else if (mutation.address == kThirdAddiu) {
      require(pair.compiled.main.pc == kThirdLw &&
                  pair.compiled.main.next_pc == kThirdLw + 4U &&
                  pair.compiled.main.read_gpr(4U) == 0U,
              "mutated third-block ADDIU replay produced the wrong frontier");
    } else if (mutation.address == kThirdJal) {
      require(pair.compiled.main.pc == kThirdDelay &&
                  pair.compiled.main.next_pc == kThirdLink &&
                  !pair.compiled.main.in_delay_slot &&
                  pair.compiled.main.delay_slot_owner_pc == 0U &&
                  pair.compiled.main.read_gpr(31U) == kLink,
              "mutated third-block JAL replay produced the wrong frontier");
    } else {
      require(pair.compiled.main.pc == kThirdTarget &&
                  pair.compiled.main.next_pc == kThirdTarget + 4U &&
                  !pair.compiled.main.in_delay_slot &&
                  pair.compiled.main.delay_slot_owner_pc == 0U &&
                  pair.compiled.main.read_gpr(31U) == kThirdLink &&
                  pair.compiled.main.read_gpr(29U) == kSecondStack + 4U,
              "mutated third-block delay replay produced the wrong frontier");
    }
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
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
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    PspCompiledExitV1 first_output{};
    PspCompiledExitV1 second_output{};
    PspCompiledExitV1 third_output{};
    int first_result = 0;
    int second_result = 0;
    int third_result = 0;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 12U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kImplementationId, &runtime, &first_output, &first_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  first_result != 0 &&
                  first_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  first_output.retired_instructions == 8U &&
                  runtime.quiescent_for_handoff(),
              "direct cpu_branch first block did not hand off to test_jal");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 12U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSecondImplementationId, &runtime, &second_output, &second_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  second_result != 0 &&
                  second_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  second_output.retired_instructions == 11U &&
                  prepared.main.retired_cycles == 19U &&
                  prepared.main.pc == kSecondTarget &&
                  prepared.main.next_pc == kSecondTarget + 4U &&
                  prepared.main.read_gpr(31U) == 2U &&
                  runtime.quiescent_for_handoff(),
              "direct cpu_branch second block did not stop after eleven retires");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 9U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kThirdImplementationId, &runtime, &third_output, &third_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  third_result != 0 &&
                  third_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  third_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 27U &&
                  prepared.main.pc == kThirdTarget &&
                  prepared.main.next_pc == kThirdTarget + 4U &&
                  prepared.main.read_gpr(4U) == kOutputArgument &&
                  prepared.main.read_gpr(5U) == 2U &&
                  prepared.main.read_gpr(31U) == kThirdLink &&
                  runtime.quiescent_for_handoff(),
              "direct cpu_branch third block crossed the output boundary");
    }
    require_second_block_stack_state(prepared, 2U);
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.pc = kSecondEntry;
    prepared.main.next_pc = kSecondEntry + 4U;
    prepared.main.provenance.edge = "stale second-block edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 11U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSecondImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale cpu_branch second-block provenance reached generated code");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected cpu_branch second-block provenance changed CPU or memory");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.pc = kThirdEntry;
    prepared.main.next_pc = kThirdEntry + 4U;
    prepared.main.provenance.edge = "stale third-block edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kThirdImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale cpu_branch third-block provenance reached generated code");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected cpu_branch third-block provenance changed CPU or memory");
  }
}

}  // namespace

int main() {
  try {
    manifest_is_exact_hash_pinned_data();
    exact_call_and_delay_frontiers_match();
    exact_second_block_frontiers_match();
    exact_third_block_frontiers_match();
    first_output_boundary_services_and_resumes_exactly();
    live_jal_content_mismatch_replays_exactly();
    live_second_delay_content_mismatch_replays_exactly();
    live_second_lw_and_jal_mismatches_replay_exactly();
    live_third_block_mismatches_replay_exactly();
    distinct_store_sources_match();
    direct_invocation_and_provenance_rejection();
    std::cout << "compiled cpu_branch three-block prefix tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "compiled cpu_branch three-block prefix test failed: "
              << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
