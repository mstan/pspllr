#pragma once

#include "cpu_state.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace psprecomp::memory {
class MachineMemory;
}

namespace psprecomp::cpu {
class InstructionBoundary;
}

namespace psprecomp::dispatch {
class CompiledProgramAdapter;
}

namespace psprecomp::corpus {

class PreparedCpuBranchAuthority;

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
  // The scheduler stopped (instruction budget, in practice) with the main
  // CPU's pc outside every loaded segment and not at the registered return
  // sentinel or any registered semihost/import boundary. This is the
  // fail-closed signature of a silent escape -- e.g. an unhandled
  // exception vectoring to an uninitialized, all-zero exception base that
  // then free-runs as a NOP stream -- rather than an ordinary "needs a
  // bigger instruction budget" case.
  EscapedImage,
  ExecutionDivergence,
  // A fixed test-owned scheduler probe reached an event or interrupt
  // boundary, but its mandatory semantic hook rejected it before delivery.
  // This is an execution rejection, not a host exception or a guest fault.
  SchedulerRejected,
};

// Fixed adversarial mutations of the private fixture registry. This is a
// DEV_ORACLE test seam, not a caller-configurable execution manifest.
enum class RejectionProbe : std::uint8_t {
  None,
  LiveFingerprintMismatch,
  LiveBoundaryFingerprintMismatch,
  UnalignedEntry,
  EntryAtImport,
  InvalidOutputReturnAddress,
  DelaySlotOutputEntry,
  DisallowedFormatAddress,
  FormatContentMismatch,
  FormatGrammarMismatch,
  DisallowedStaticStringAddress,
  StaticStringContentMismatch,
  DisallowedPutsStringAddress,
  PutsStringContentMismatch,
  InvalidPutcharValue,
  OutputAtImport,
  DuplicateBoundary,
  SentinelInImage,
  HostException,
  // These are private fixed-fixture mutations used only to prove that a
  // hardened complete DEV_ORACLE lane fails closed after successful
  // admission. Callers cannot supply an event, instruction, or policy.
  SchedulerEventRejected,
  SchedulerInterruptRejected,
  UnsupportedLiveInstruction,
  OutputOrderMismatch,
};

// A successful test-owned semihost service records the exact pre-service
// guest frontier. This is a fixture receipt, not a PSP service trace.
enum class OutputBoundaryKind : std::uint8_t {
  Format,
  Character,
  String,
};

struct OutputBoundaryReceipt final {
  std::size_t ordinal{};
  OutputBoundaryKind kind{OutputBoundaryKind::Format};
  std::uint32_t pc{};
  std::uint32_t return_pc{};
  std::uint64_t cycle{};
};

struct RunResult final {
  RunStatus status{RunStatus::ManifestMismatch};
  std::size_t instructions{};
  std::size_t output_calls{};
  std::uint64_t cycle{};
  std::uint64_t memory_digest{};
  // Non-destructive, complete modeled-memory/cache/profile observation taken
  // before the legacy drain-and-snapshot terminal digest. It is a local
  // conformance witness, never a real-PSP RAM assertion.
  std::string canonical_memory_digest;
  std::uint32_t boundary_pc{};
  std::string transcript;
  std::vector<OutputBoundaryReceipt> output_receipts;
  std::string detail;
  cpu::CpuState final_state{cpu::CoreId::Main};
};

enum class CompiledCpuBranchPairStatus : std::uint8_t {
  Pending,
  Equal,
  ManifestMismatch,
  Diverged,
  HostFailure,
};

// Outcome of the one fixed generated-manifest bridge. This remains a
// DEV_ORACLE projection of cpu_branch: callers cannot supply guest identity,
// output policy, or a handwritten registry. `checkpoint_count` counts the
// cycle-keyed Protocol comparisons at scheduler stop frontiers. Sealed output
// services run at the same cycle, so their post-service CPU and canonical
// memory snapshots are compared directly rather than misrepresented as a
// second Protocol checkpoint.
struct CompiledCpuBranchPairResult final {
  RunResult interpreter;
  RunResult compiled;
  CompiledCpuBranchPairStatus status{CompiledCpuBranchPairStatus::Pending};
  bool checkpoints_equal{};
  std::size_t checkpoint_count{};
  std::string detail;
};

enum class PreparationStatus : std::uint8_t {
  Ready,
  ManifestMismatch,
  HostFailure,
};

enum class CpuBranchFirstOutputStatus : std::uint8_t {
  Serviced,
  NotReady,
  BoundaryNotObserved,
  IdentityMismatch,
  LiveFingerprintMismatch,
  OutputRejected,
  AlreadyServiced,
  HostFailure,
};

struct CpuBranchFirstOutputResult final {
  CpuBranchFirstOutputStatus status{CpuBranchFirstOutputStatus::NotReady};
  std::size_t output_calls{};
  std::string transcript;
  std::string detail;

  [[nodiscard]] bool serviced() const noexcept {
    return status == CpuBranchFirstOutputStatus::Serviced;
  }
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
  // The exact test_jal epilogue through its register-indirect return delay
  // slot. The delay word is also the later test_jalr entry, but this
  // projection owns only its execution as the return delay slot.
  std::uint32_t fourth_begin_pc{};
  std::uint32_t fourth_end_pc{};
  std::vector<std::uint32_t> fourth_words;
  // The two-word caller handoff from test-main into test_jalr.
  std::uint32_t fifth_begin_pc{};
  std::uint32_t fifth_end_pc{};
  std::vector<std::uint32_t> fifth_words;
  // The test_jalr entry through its JALR delay slot.
  std::uint32_t sixth_begin_pc{};
  std::uint32_t sixth_end_pc{};
  std::vector<std::uint32_t> sixth_words;
  // The JALR target continuation through the second formatted-output call's
  // delay slot. As with the third projection, the semihost body itself is
  // outside compiled ownership.
  std::uint32_t seventh_begin_pc{};
  std::uint32_t seventh_end_pc{};
  std::vector<std::uint32_t> seventh_words;
  // The post-second-output continuation through its non-ra JALR delay.
  std::uint32_t eighth_begin_pc{};
  std::uint32_t eighth_end_pc{};
  std::vector<std::uint32_t> eighth_words;
  // The JALR target continuation through the third formatted-output call's
  // delay slot.
  std::uint32_t ninth_begin_pc{};
  std::uint32_t ninth_end_pc{};
  std::vector<std::uint32_t> ninth_words;
  // The post-third-output continuation through the ordered non-ra JALR
  // delay. The delay overwrites the decoded v0 link with one.
  std::uint32_t tenth_begin_pc{};
  std::uint32_t tenth_end_pc{};
  std::vector<std::uint32_t> tenth_words;
  // The ordered JALR target continuation through the fourth formatted-output
  // call's delay slot.
  std::uint32_t eleventh_begin_pc{};
  std::uint32_t eleventh_end_pc{};
  std::vector<std::uint32_t> eleventh_words;
  // The post-fourth-output continuation through the rs/rd-alias JALR delay.
  // The transfer must capture t0 before replacing it with the decoded link.
  std::uint32_t twelfth_begin_pc{};
  std::uint32_t twelfth_end_pc{};
  std::vector<std::uint32_t> twelfth_words;
  // The alias JALR target continuation through the fifth formatted-output
  // call's delay slot.
  std::uint32_t thirteenth_begin_pc{};
  std::uint32_t thirteenth_end_pc{};
  std::vector<std::uint32_t> thirteenth_words;
  // The test_jalr epilogue through its JR delay. The terminal delay word is
  // also the later normal test_bltzal entry and is intentionally projected in
  // both control contexts.
  std::uint32_t fourteenth_begin_pc{};
  std::uint32_t fourteenth_end_pc{};
  std::vector<std::uint32_t> fourteenth_words;
  // The caller JAL/NOP handoff into test_bltzal.
  std::uint32_t fifteenth_begin_pc{};
  std::uint32_t fifteenth_end_pc{};
  std::vector<std::uint32_t> fifteenth_words;
  // The normal test_bltzal entry through its taken BLTZAL delay slot.
  std::uint32_t sixteenth_begin_pc{};
  std::uint32_t sixteenth_end_pc{};
  std::vector<std::uint32_t> sixteenth_words;
  // The taken BLTZAL target through the sixth formatted-output call's delay
  // slot.
  std::uint32_t seventeenth_begin_pc{};
  std::uint32_t seventeenth_end_pc{};
  std::vector<std::uint32_t> seventeenth_words;
  // The post-sixth-output continuation through the taken BLTZALL delay.
  // The untaken likely path is deliberately outside compiled ownership.
  std::uint32_t eighteenth_begin_pc{};
  std::uint32_t eighteenth_end_pc{};
  std::vector<std::uint32_t> eighteenth_words;
  // The taken BLTZALL target through the seventh formatted-output call's
  // delay slot.
  std::uint32_t nineteenth_begin_pc{};
  std::uint32_t nineteenth_end_pc{};
  std::vector<std::uint32_t> nineteenth_words;
  // The post-seventh-output epilogue through its JR delay. The terminal
  // delay word is also the later normal test_bgezal entry.
  std::uint32_t twentieth_begin_pc{};
  std::uint32_t twentieth_end_pc{};
  std::vector<std::uint32_t> twentieth_words;
  // The caller JAL/NOP handoff into test_bgezal.
  std::uint32_t twenty_first_begin_pc{};
  std::uint32_t twenty_first_end_pc{};
  std::vector<std::uint32_t> twenty_first_words;
  // The normal test_bgezal entry through its taken BGEZAL delay slot.
  std::uint32_t twenty_second_begin_pc{};
  std::uint32_t twenty_second_end_pc{};
  std::vector<std::uint32_t> twenty_second_words;
  // The taken BGEZAL target through the eighth formatted-output call's delay.
  std::uint32_t twenty_third_begin_pc{};
  std::uint32_t twenty_third_end_pc{};
  std::vector<std::uint32_t> twenty_third_words;
  // The post-eighth-output continuation through the taken BGEZALL delay.
  // Its untaken likely path remains deliberately outside compiled ownership.
  std::uint32_t twenty_fourth_begin_pc{};
  std::uint32_t twenty_fourth_end_pc{};
  std::vector<std::uint32_t> twenty_fourth_words;
  // The taken BGEZALL target through the ninth formatted-output call's delay.
  std::uint32_t twenty_fifth_begin_pc{};
  std::uint32_t twenty_fifth_end_pc{};
  std::vector<std::uint32_t> twenty_fifth_words;
  // The test_bgezal epilogue through its JR delay. The delay is the already
  // owned test-main entry and is intentionally projected in both contexts.
  std::uint32_t twenty_sixth_begin_pc{};
  std::uint32_t twenty_sixth_end_pc{};
  std::vector<std::uint32_t> twenty_sixth_words;
  // The final test-main epilogue through the return-sentinel JR/NOP delay.
  std::uint32_t twenty_seventh_begin_pc{};
  std::uint32_t twenty_seventh_end_pc{};
  std::vector<std::uint32_t> twenty_seventh_words;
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

 private:
  std::shared_ptr<PreparedCpuBranchAuthority> authority_;

  friend PreparedCpuBranchFirstBlock prepare_cpu_branch_first_block(
      const std::string& artifact_path);
  friend cpu::InstructionBoundary* cpu_branch_first_output_boundary(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_first_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_second_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_third_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_fourth_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_fifth_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_sixth_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_seventh_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_eighth_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
  friend CpuBranchFirstOutputResult service_cpu_branch_ninth_output(
      PreparedCpuBranchFirstBlock& prepared) noexcept;
};

[[nodiscard]] std::string sha256_hex(
    const std::vector<std::uint8_t>& bytes);

[[nodiscard]] PreparedCpuBranchFirstBlock prepare_cpu_branch_first_block(
    const std::string& artifact_path);

// A fixed DEV_ORACLE bridge for the first registered cpu_branch output call.
// The prepared authority owns the LoadedPrx/import topology, fingerprint,
// format rule, transcript extent, and return address. Callers provide no host
// policy. The returned boundary remains valid across moves of `prepared` but
// not after the prepared value and every retained prepared-memory alias die.
[[nodiscard]] cpu::InstructionBoundary* cpu_branch_first_output_boundary(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services at most one boundary previously observed through the boundary
// above. Success formats exactly 24 bytes from the pinned first format and
// live guest arguments, then resumes at the exact registered link without
// retiring a guest instruction.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_first_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services the next exact observation of the same registered output boundary
// after the first service succeeds. Success formats the pinned 25-byte
// `jalr: ra order` line and resumes at the second call's registered link
// without retiring a guest instruction. It is fail-closed before the first
// service and one-shot after success.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_second_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services the third exact observation after both earlier services succeed.
// Success emits the pinned 23-byte `jalr: non-ra` line, resumes at the third
// call's registered link, and retires no guest instruction. Ordering,
// observation, and duplicate failures consume any pending receipt.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_third_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services the fourth exact observation after all three earlier services
// succeed. Success emits the pinned 29-byte `jalr: non-ra order` line,
// resumes at the fourth call's registered link, and retires no guest
// instruction. Ordering, observation, and duplicate failures consume any
// pending receipt.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_fourth_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services the fifth exact observation after all four earlier services
// succeed. Success emits the pinned 28-byte `jalr: rs/rd match` line,
// resumes at the fifth call's registered link, and retires no guest
// instruction. Ordering, observation, and duplicate failures consume any
// pending receipt.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_fifth_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services the sixth exact observation after all five earlier services
// succeed. Success emits the pinned 27-byte `bltzal: ra order` line, resumes
// at the sixth call's registered link, and retires no guest instruction.
// Ordering, observation, and duplicate failures consume any pending receipt.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_sixth_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services the seventh exact observation after all six earlier services
// succeed. Success emits the pinned 28-byte `bltzall: ra order` line, resumes
// at the seventh call's registered link, and retires no guest instruction.
// Ordering, observation, and duplicate failures consume any pending receipt.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_seventh_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services the eighth exact observation after all seven earlier services
// succeed. Success emits the pinned 27-byte `bgezal: ra order` line, resumes
// at the eighth call's registered link, and retires no guest instruction.
// Ordering, observation, and duplicate failures consume any pending receipt.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_eighth_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Services the ninth and final exact observation after all eight earlier
// services succeed. Success emits the pinned 28-byte `bgezall: ra order` line,
// resumes at the ninth call's registered link, and retires no guest
// instruction. Ordering, observation, and duplicate failures consume any
// pending receipt.
[[nodiscard]] CpuBranchFirstOutputResult service_cpu_branch_ninth_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept;

// Runs the fixed, hash-pinned cpu_branch test-main through both the
// interpreter and a generated program supplied by the caller.  The generated
// program is accepted only through its versioned manifest and the
// data-only registry importer; the runner validates that the manifest selects
// the prepared immutable entry before either engine executes.  Nine sealed
// output services are fixed by the fixture registry, not caller policy.
//
// This is deliberately an opt-in corpus bridge, not a general compiled
// corpus runner or an M1 claim.
[[nodiscard]] CompiledCpuBranchPairResult run_cpu_branch_compiled_pair(
    const std::string& artifact_path,
    dispatch::CompiledProgramAdapter& generated_program,
    std::size_t instruction_budget);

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

// Builds an independent fixed-probe baseline at the earliest pre-effect
// frontier. Event/IRQ and live-illegal probes stop after their injection and
// before scheduler dispatch; the receipt-order probe runs only to its first
// output boundary, before any test-owned helper effect. This is intentionally
// available only for the four fixed conformance probes above, never as caller
// supplied execution policy.
[[nodiscard]] RunResult run_rejection_probe_pre_effect_baseline(
    const std::string& artifact_path,
    const std::string& canonical_artifact_id,
    std::size_t instruction_budget,
    RejectionProbe probe,
    std::size_t transcript_budget = 4096U);

// The exact classification an output format string is pinned under. Mirrors
// the private FixtureDescriptor's FormatKind/HexCase pair one-for-one; kept
// as a distinct public enum so the registry's internal representation stays
// free to change without breaking this read-only projection.
enum class FormatKindView : std::uint8_t {
  Hex32Upper,
  Hex32Lower,
  LeftAlignedStaticString8,
  Unsigned64Decimal,
  Hex64Lower16,
  GenericTokens,
};

struct FormatRuleView final {
  std::uint32_t relative_address{};
  std::string bytes;
  FormatKindView kind{FormatKindView::Hex32Upper};
  std::uint8_t argument_count{};
};

struct StaticStringRuleView final {
  std::uint32_t relative_address{};
  std::string bytes;
};

// A read-only projection of a compiled-in FixtureDescriptor. It exists so an
// independent offline measurement tool (which measures the same constants
// live, from bytes, without consulting this registry) can be checked against
// the hand-registered values without duplicating them by hand in a second
// place or exporting the registry's mutable internals. `found` is false, and
// every other field default-initialized, when the artifact ID is not
// registered.
struct FixtureDescriptorView final {
  bool found{};
  std::string artifact_id;
  std::string artifact_sha256;
  std::string relocated_image_digest;
  std::uint64_t artifact_size{};
  std::uint32_t load_address{};
  std::uint32_t test_main_relative_address{};
  std::array<std::uint32_t, 4> test_main_fingerprint_words{};
  std::uint32_t semihost_output_relative_address{};
  std::array<std::uint32_t, 4> semihost_output_fingerprint_words{};
  bool has_putchar{};
  std::uint32_t semihost_putchar_relative_address{};
  std::array<std::uint32_t, 4> semihost_putchar_fingerprint_words{};
  std::uint8_t semihost_putchar_value{'\n'};
  bool has_puts{};
  std::uint32_t semihost_puts_relative_address{};
  std::array<std::uint32_t, 4> semihost_puts_fingerprint_words{};
  std::vector<StaticStringRuleView> puts_strings;
  std::size_t maximum_format_bytes{};
  std::size_t maximum_transcript_bytes{};
  std::vector<FormatRuleView> formats;
  std::vector<StaticStringRuleView> static_strings;
};

[[nodiscard]] FixtureDescriptorView registered_fixture_view(
    const std::string& canonical_artifact_id);

}  // namespace psprecomp::corpus
