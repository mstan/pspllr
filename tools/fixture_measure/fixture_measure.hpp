#pragma once

// An offline DEV_ORACLE measurement tool. Given a pspautotests .prx and its
// .expected sibling, it MEASURES every constant the corpus runner's
// FixtureDescriptor pins -- artifact identity, the relocated-image digest,
// the test_main/semihost_output/semihost_putchar entry points and their code
// fingerprints, the format strings and static strings actually referenced,
// and the resulting transcript -- by loading the real PrxImage and
// free-running it through the real Interpreter/CooperativeScheduler/
// MachineMemory exactly as corpus_runner.cpp's run_internal does, then
// intercepting the semihost boundaries the same way. Static byte scanning is
// used only to discover *candidate* addresses; every candidate is confirmed
// by live execution before being reported. Anything the tool cannot measure
// this way is omitted and reported as a failure, never guessed.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::fixture_measure {

// Mirrors psprecomp::corpus::FormatKindView exactly. Kept as an independent
// enum (rather than reusing the corpus_runner header) so the measurement
// tool's classification is not textually coupled to the registry it is being
// used to validate; the validation test is what ties the two together.
enum class MeasuredFormatKind : std::uint8_t {
  Hex32Upper,
  Hex32Lower,
  LeftAlignedStaticString8,
  Unsigned64Decimal,
  Hex64Lower16,
  GenericTokens,
};

struct MeasuredFormat final {
  std::uint32_t relative_address{};
  std::string bytes;
  MeasuredFormatKind kind{MeasuredFormatKind::Hex32Upper};
  std::uint8_t argument_count{};
};

struct MeasuredStaticString final {
  std::uint32_t relative_address{};
  std::string bytes;
};

// The observed divergence shape between the measured transcript and the
// supplied .expected oracle, reported instead of a bare "mismatch" boolean so
// a known-shape divergence (like lsu's documented trailing-LF difference) is
// visible without re-running a diff by hand.
struct TranscriptDivergence final {
  bool identical{true};
  std::size_t common_prefix_bytes{};
  std::size_t common_suffix_bytes{};
  // Human-readable classification, e.g. "identical",
  // "measured is expected plus 1 trailing byte", or a generic
  // "diverges after N shared prefix bytes" description.
  std::string shape;
};

struct MeasuredFixture final {
  bool ok{};
  // Populated only when ok is false: the first unmet measurement
  // precondition, never a guess at what the value "should" be.
  std::string diagnostic;

  std::string artifact_id;
  std::uint64_t artifact_size{};
  std::string artifact_sha256;
  std::string relocated_image_digest;
  std::uint32_t load_address{};

  std::uint32_t test_main_relative_address{};
  std::array<std::uint32_t, 4> test_main_fingerprint_words{};

  std::uint32_t semihost_output_relative_address{};
  std::array<std::uint32_t, 4> semihost_output_fingerprint_words{};

  bool has_putchar{};
  std::uint32_t semihost_putchar_relative_address{};
  std::array<std::uint32_t, 4> semihost_putchar_fingerprint_words{};

  // The third semihost boundary: PSP libc's puts(), reached whenever the
  // compiler lowers a printf("literal\n") call to puts("literal") (see
  // corpus_runner.cpp's FixtureDescriptor::semihost_puts_relative_address for
  // the full rationale). Discovered the same way test_main is: a structural
  // byte-shape scan proposes candidates, and only a candidate actually hit
  // live during the real free-run is ever reported here. `false`/default
  // means the corpus never called anything matching that shape.
  bool has_puts{};
  std::uint32_t semihost_puts_relative_address{};
  std::array<std::uint32_t, 4> semihost_puts_fingerprint_words{};
  std::vector<MeasuredStaticString> puts_strings;

  std::vector<MeasuredFormat> formats;
  std::vector<MeasuredStaticString> static_strings;

  std::size_t instructions_executed{};
  std::size_t output_calls{};
  std::size_t transcript_bytes{};
  std::string transcript_sha256;
  bool expected_bytes_available{};
  std::uint64_t expected_size{};
  TranscriptDivergence divergence;

  // Recommendations only; the validation test does not require these to
  // equal the hand-registered budget exactly (the registry's budgets carry a
  // deliberate safety margin the tool has no way to reverse-engineer).
  std::size_t recommended_maximum_format_bytes{};
  std::size_t recommended_maximum_transcript_bytes{};
};

// Measures `prx_path` live. `expected_path` may be empty, in which case the
// transcript is still measured and digested but no divergence is reported.
// `artifact_id` is an identity label supplied by the caller (the tool cannot
// derive a corpus-relative ID from an arbitrary filesystem path without
// guessing); it is echoed back verbatim and used for nothing else.
// The default covers every currently registered fixture with a comfortable
// margin (the largest, fpu, completes in 921,845 instructions -- measured
// live; cpu_alu is the next largest at 106,273) while staying small enough
// that the many test_main candidates that turn out to be wrong (see
// fixture_measure.cpp) fail fast instead of free-running to a
// multi-million-instruction cap apiece. A too-small default silently
// misidentifies test_main: fpu.prx's real test_main candidate used to run
// out of this exact budget before reaching the return sentinel, so it never
// joined the completed-candidate set and an unrelated, quickly-returning
// helper function won the tie-break instead (its output_calls tied for the
// coincidental maximum among candidates that actually completed).
[[nodiscard]] MeasuredFixture measure_fixture(const std::string& prx_path,
                                              const std::string& expected_path,
                                              const std::string& artifact_id,
                                              std::size_t instruction_budget =
                                                  1'000'000U);

// Deterministic JSON rendering of a MeasuredFixture, used by the CLI. Byte
// strings are escaped as JSON strings; every field above appears under its
// own name.
[[nodiscard]] std::string to_json(const MeasuredFixture& fixture);

}  // namespace psprecomp::fixture_measure
