#pragma once

#include "cpu_state.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::corpus {

struct CodeFingerprint final {
  std::uint32_t relative_address{};
  std::array<std::uint32_t, 4> words{};
};

// A corpus lane is intentionally narrower than a PSP process. Every host
// boundary and executable entry must be pinned to one exact input artifact.
struct ExecutionManifest final {
  std::string artifact_id;
  std::string artifact_sha256;
  std::uint64_t artifact_size{};
  std::uint32_t load_address{};
  std::uint32_t test_main_relative_address{};
  std::uint32_t semihost_output_relative_address{};
  std::uint32_t semihost_putchar_relative_address{};
  CodeFingerprint test_main_fingerprint;
  CodeFingerprint semihost_output_fingerprint;
  CodeFingerprint semihost_putchar_fingerprint;
  std::uint32_t initial_stack_pointer{0x09fff000U};
  std::uint32_t return_sentinel{0x0badf00cU};
  std::uint8_t semihost_putchar_value{'\n'};
  std::size_t maximum_format_bytes{256U};
  std::size_t maximum_transcript_bytes{4096U};
};

enum class RunStatus : std::uint8_t {
  HarnessAssistedComplete,
  ManifestMismatch,
  InstructionBudget,
  CpuFault,
  UnexpectedImport,
  OutputRejected,
  ReturnRejected,
  NoRunnableCpu,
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

// Executes a hash-pinned test-main directly. The only modeled service is the
// manifest-pinned semihost transcript entry (the artifact's statically linked
// formatter), and that boundary accepts literals plus %08X only. Imports and
// every other boundary fail closed. HarnessAssistedComplete is a development
// oracle result, not evidence that the PRX or PSP kernel ran end to end.
[[nodiscard]] RunResult run_strict(const std::string& artifact_path,
                                   const ExecutionManifest& manifest,
                                   std::size_t instruction_budget);

}  // namespace psprecomp::corpus
