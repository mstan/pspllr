#pragma once

#include "cpu_state.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace psprecomp::memory {
class MachineMemory;
}

namespace psprecomp::corpus {

enum class RunStatus : std::uint8_t {
  HarnessAssistedComplete,
  UnknownFixture,
  ManifestMismatch,
  InstructionBudget,
  CpuFault,
  UnexpectedImport,
  OutputRejected,
  ReturnRejected,
  NoRunnableCpu,
  HostFailure,
};

// Fixed adversarial mutations of the private fixture registry. This is a
// DEV_ORACLE test seam, not a caller-configurable execution manifest.
enum class RejectionProbe : std::uint8_t {
  None,
  LiveFingerprintMismatch,
  LiveBoundaryFingerprintMismatch,
  UnalignedEntry,
  EntryAtImport,
  EntryAtGatedInstruction,
  InvalidOutputReturnAddress,
  DelaySlotOutputEntry,
  DisallowedFormatAddress,
  FormatContentMismatch,
  InvalidPutcharValue,
  OutputAtImport,
  DuplicateBoundary,
  SentinelInImage,
  HostException,
};

struct RunResult final {
  RunStatus status{RunStatus::ManifestMismatch};
  std::size_t instructions{};
  std::size_t output_calls{};
  std::uint64_t cycle{};
  std::uint64_t memory_digest{};
  std::uint32_t boundary_pc{};
  std::string transcript;
  std::string detail;
  cpu::CpuState final_state{cpu::CoreId::Main};
};

enum class PreparationStatus : std::uint8_t {
  Ready,
  ManifestMismatch,
  HostFailure,
};

// A fixed DEV_ORACLE projection of the registered cpu_branch test-main. The
// caller supplies bytes only: the registry owns its identity, entry, extent,
// relocated words, initial state, and provenance policy.
struct PreparedCpuBranchFirstBlock final {
  PreparationStatus status{PreparationStatus::ManifestMismatch};
  std::string detail;
  std::uint32_t begin_pc{};
  std::uint32_t end_pc{};
  std::vector<std::uint32_t> words;
  // The fixed test_jal entry prefix reached by the block above. These fields
  // extend the projection without changing the established first-block view.
  std::uint32_t second_begin_pc{};
  std::uint32_t second_end_pc{};
  std::vector<std::uint32_t> second_words;
  // The fixed continuation from test_jal through its first output boundary.
  // It is a projection boundary, not a claim that the function is complete.
  std::uint32_t third_begin_pc{};
  std::uint32_t third_end_pc{};
  std::vector<std::uint32_t> third_words;
  std::shared_ptr<memory::MachineMemory> memory;
  cpu::CpuState main{cpu::CoreId::Main};
  cpu::CpuState media_engine{cpu::CoreId::MediaEngine};

  PreparedCpuBranchFirstBlock() = default;
  PreparedCpuBranchFirstBlock(const PreparedCpuBranchFirstBlock&) = delete;
  PreparedCpuBranchFirstBlock& operator=(
      const PreparedCpuBranchFirstBlock&) = delete;
  PreparedCpuBranchFirstBlock(PreparedCpuBranchFirstBlock&&) noexcept = default;
  PreparedCpuBranchFirstBlock& operator=(
      PreparedCpuBranchFirstBlock&&) noexcept = default;

  [[nodiscard]] bool ready() const noexcept {
    return status == PreparationStatus::Ready;
  }
};

[[nodiscard]] std::string sha256_hex(
    const std::vector<std::uint8_t>& bytes);

[[nodiscard]] PreparedCpuBranchFirstBlock prepare_cpu_branch_first_block(
    const std::string& artifact_path);

// canonical_artifact_id is an exact lookup key into a compiled immutable
// fixture registry. The host path supplies bytes only; size, SHA-256,
// relocated fingerprints, and the registered policy establish identity. No
// caller-provided semihost policy is accepted.
[[nodiscard]] RunResult run_registered(
    const std::string& artifact_path,
    const std::string& canonical_artifact_id,
    std::size_t instruction_budget,
    std::size_t transcript_budget = 4096U);

[[nodiscard]] RunResult run_rejection_probe(
    const std::string& artifact_path,
    const std::string& canonical_artifact_id,
    std::size_t instruction_budget,
    RejectionProbe probe,
    std::size_t transcript_budget = 4096U);

}  // namespace psprecomp::corpus
