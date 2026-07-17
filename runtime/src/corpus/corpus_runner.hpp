#pragma once

#include "cpu_state.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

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

[[nodiscard]] std::string sha256_hex(
    const std::vector<std::uint8_t>& bytes);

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
