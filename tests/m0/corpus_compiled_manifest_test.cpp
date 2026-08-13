#include "compiled_dispatcher.hpp"
#include "corpus_runner.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

extern "C" const PspCompiledProgramManifestV1
    psprecomp_generated_cpu_branch_manifest;
extern "C" std::uint32_t psprecomp_generated_cpu_branch_invoke(
    std::uint32_t implementation_id, PspCompiledRuntime* runtime,
    PspCompiledExitV1* exit, int* generated_result);

namespace {

namespace pcorpus = psprecomp::corpus;
namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;

constexpr char kArtifactId[] =
    "pspautotests/cpu/cpu_alu/cpu_branch.prx";
constexpr std::size_t kCompleteBudget = 191U;

void require(const bool condition, const std::string& detail) {
  if (!condition) throw std::runtime_error(detail);
}

class GeneratedAdapter final : public pdispatch::CompiledProgramAdapter {
 public:
  explicit GeneratedAdapter(const PspCompiledProgramManifestV1* manifest)
      : manifest_(manifest) {}

  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return manifest_;
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId implementation_id,
      PspCompiledRuntime& runtime,
      PspCompiledExitV1& exit) noexcept override {
    ++invocations_;
    int generated_result = 0;
    const auto status = psprecomp_generated_cpu_branch_invoke(
        implementation_id, &runtime, &exit, &generated_result);
    return {static_cast<PspCompiledInvokeStatus>(status), generated_result};
  }

  [[nodiscard]] std::size_t invocations() const noexcept { return invocations_; }

 private:
  const PspCompiledProgramManifestV1* manifest_{};
  std::size_t invocations_{};
};

class UnknownIdAdapter final : public pdispatch::CompiledProgramAdapter {
 public:
  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return &psprecomp_generated_cpu_branch_manifest;
  }

  pdispatch::CompiledInvocationResult invoke(
      pdispatch::CompiledImplementationId,
      PspCompiledRuntime&,
      PspCompiledExitV1&) noexcept override {
    ++invocations_;
    return {PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID, 0};
  }

  [[nodiscard]] std::size_t invocations() const noexcept { return invocations_; }

 private:
  std::size_t invocations_{};
};

void require_manifest_rejection(
    const PspCompiledProgramManifestV1* manifest,
    const std::string& expected_detail) {
  GeneratedAdapter adapter(manifest);
  const auto rejected = pcorpus::run_cpu_branch_compiled_pair(
      PSP_CPU_BRANCH_PRX, adapter, kCompleteBudget);
  require(rejected.status == pcorpus::CompiledCpuBranchPairStatus::ManifestMismatch &&
              rejected.interpreter.status == pcorpus::RunStatus::ManifestMismatch &&
              rejected.compiled.status == pcorpus::RunStatus::ManifestMismatch &&
              !rejected.checkpoints_equal && rejected.checkpoint_count == 0U &&
              adapter.invocations() == 0U &&
              rejected.detail.find(expected_detail) != std::string::npos,
          "invalid generated cpu_branch manifest was not rejected before dispatch");
}

}  // namespace

int main() {
  try {
    {
      GeneratedAdapter zero_budget_adapter(
          &psprecomp_generated_cpu_branch_manifest);
      const auto zero_budget = pcorpus::run_cpu_branch_compiled_pair(
          PSP_CPU_BRANCH_PRX, zero_budget_adapter, 0U);
      require(zero_budget.checkpoints_equal &&
                  zero_budget.status ==
                      pcorpus::CompiledCpuBranchPairStatus::Equal &&
                  zero_budget.checkpoint_count == 1U &&
                  zero_budget.interpreter.status ==
                      pcorpus::RunStatus::InstructionBudget &&
                  zero_budget.compiled.status ==
                      pcorpus::RunStatus::InstructionBudget &&
                  zero_budget.interpreter.instructions == 0U &&
                  zero_budget.compiled.instructions == 0U &&
                  zero_budget_adapter.invocations() == 0U,
              "zero-budget corpus compiled bridge did not preserve its initial frontier");
    }

    {
      UnknownIdAdapter faulty_adapter;
      const auto divergent = pcorpus::run_cpu_branch_compiled_pair(
          PSP_CPU_BRANCH_PRX, faulty_adapter, 1U);
      require(divergent.status ==
                  pcorpus::CompiledCpuBranchPairStatus::Diverged &&
                  !divergent.checkpoints_equal &&
                  divergent.interpreter.status !=
                      pcorpus::RunStatus::ManifestMismatch &&
                  divergent.compiled.status !=
                      pcorpus::RunStatus::ManifestMismatch &&
                  faulty_adapter.invocations() == 1U,
              "generated invocation failure leaked as a manifest mismatch");
    }

    {
      GeneratedAdapter boundary_budget_adapter(
          &psprecomp_generated_cpu_branch_manifest);
      const auto boundary_budget = pcorpus::run_cpu_branch_compiled_pair(
          PSP_CPU_BRANCH_PRX, boundary_budget_adapter, 27U);
      require(boundary_budget.checkpoints_equal &&
                  boundary_budget.checkpoint_count == 1U &&
                  boundary_budget.interpreter.status ==
                      pcorpus::RunStatus::InstructionBudget &&
                  boundary_budget.compiled.status ==
                      pcorpus::RunStatus::InstructionBudget &&
                  boundary_budget.interpreter.output_calls == 0U &&
                  boundary_budget.compiled.output_calls == 0U &&
                  boundary_budget.interpreter.transcript ==
                      boundary_budget.compiled.transcript &&
                  boundary_budget.compiled.transcript.empty(),
              "exact output-boundary budget serviced output after exhaustion");
    }

    GeneratedAdapter adapter(&psprecomp_generated_cpu_branch_manifest);
    const auto paired = pcorpus::run_cpu_branch_compiled_pair(
        PSP_CPU_BRANCH_PRX, adapter, kCompleteBudget);
    const auto reference = pcorpus::run_registered(
        PSP_CPU_BRANCH_PRX, kArtifactId, kCompleteBudget);
    require(paired.status == pcorpus::CompiledCpuBranchPairStatus::Equal &&
                paired.checkpoints_equal && paired.checkpoint_count == 10U &&
                paired.interpreter.status ==
                    pcorpus::RunStatus::HarnessAssistedComplete &&
                paired.compiled.status ==
                    pcorpus::RunStatus::HarnessAssistedComplete &&
                paired.interpreter.instructions == kCompleteBudget &&
                paired.compiled.instructions == kCompleteBudget &&
                paired.interpreter.output_calls == 9U &&
                paired.compiled.output_calls == 9U &&
                paired.interpreter.transcript == paired.compiled.transcript &&
                paired.compiled.transcript == reference.transcript &&
                paired.compiled.memory_digest == reference.memory_digest &&
                pcpu::same_cpu_state(paired.interpreter.final_state,
                                     paired.compiled.final_state) &&
                pcpu::same_cpu_state(paired.compiled.final_state,
                                     reference.final_state) &&
                adapter.invocations() == 27U,
            "generated cpu_branch manifest bridge did not match the interpreter");

    auto malformed = psprecomp_generated_cpu_branch_manifest;
    malformed.struct_size = 0U;
    require_manifest_rejection(&malformed,
                               "generated cpu_branch manifest rejected");

    auto wrong_artifact = psprecomp_generated_cpu_branch_manifest;
    auto artifact = wrong_artifact.artifacts[0];
    artifact.artifact_id = "unrelated/generated/cpu_branch";
    wrong_artifact.artifacts = &artifact;
    require_manifest_rejection(&wrong_artifact,
                               "does not match the prepared entry");

    // A later entry can retain a valid manifest shape while no longer matching
    // the generated adapter's integer switch. It must deterministically
    // diverge after dispatch, never obtain Equal through interpreter fallback
    // or be mislabeled as an artifact-identity failure.
    auto wrong_later_entry = psprecomp_generated_cpu_branch_manifest;
    auto later_artifact = wrong_later_entry.artifacts[0];
    std::array<PspCompiledManifestEntryV1, 27U> later_entries{};
    std::copy_n(later_artifact.entries, later_entries.size(),
                later_entries.begin());
    later_entries[1U].implementation_id += 1000U;
    later_artifact.entries = later_entries.data();
    wrong_later_entry.artifacts = &later_artifact;
    GeneratedAdapter later_adapter(&wrong_later_entry);
    const auto later_divergence = pcorpus::run_cpu_branch_compiled_pair(
        PSP_CPU_BRANCH_PRX, later_adapter, kCompleteBudget);
    require(later_divergence.status ==
                pcorpus::CompiledCpuBranchPairStatus::Diverged &&
                !later_divergence.checkpoints_equal &&
                later_divergence.interpreter.status !=
                    pcorpus::RunStatus::ManifestMismatch &&
                later_divergence.compiled.status !=
                    pcorpus::RunStatus::ManifestMismatch &&
                later_adapter.invocations() > 0U &&
                later_adapter.invocations() < 27U,
            "wrong later generated entry did not diverge deterministically");

    std::cout << "corpus compiled manifest bridge passed; checkpoints="
              << paired.checkpoint_count << " output_calls="
              << paired.compiled.output_calls << '\n';
    return EXIT_SUCCESS;
  } catch (const std::exception& error) {
    std::cerr << "corpus compiled manifest bridge failed: " << error.what()
              << '\n';
    return EXIT_FAILURE;
  }
}
