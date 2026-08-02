// Validates the offline fixture-measurement tool (tools/fixture_measure)
// against every fixture corpus_runner.cpp has hand-registered, per the
// GOAL: the tool must reproduce every constant the registry pins by
// independently MEASURING it live from the .prx/.expected pair, not by
// consulting the registry. The registry's own read-only projection
// (psprecomp::corpus::registered_fixture_view) is the single source of
// truth this test compares against, so a future edit to a fixture only has
// to change one place.

#include "corpus_runner.hpp"
#include "fixture_measure.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace pcorpus = psprecomp::corpus;
namespace pmeasure = psprecomp::fixture_measure;

namespace {

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

// The tool's own MeasuredFormatKind and the registry's read-only
// FormatKindView are independently defined enums (deliberately: the test
// should fail if either drifts out of the semantic correspondence stated
// here, rather than silently passing because two `enum class : uint8_t`
// happen to share ordinal values).
pcorpus::FormatKindView to_view_kind(const pmeasure::MeasuredFormatKind kind) {
  switch (kind) {
    case pmeasure::MeasuredFormatKind::Hex32Upper:
      return pcorpus::FormatKindView::Hex32Upper;
    case pmeasure::MeasuredFormatKind::Hex32Lower:
      return pcorpus::FormatKindView::Hex32Lower;
    case pmeasure::MeasuredFormatKind::LeftAlignedStaticString8:
      return pcorpus::FormatKindView::LeftAlignedStaticString8;
    case pmeasure::MeasuredFormatKind::Unsigned64Decimal:
      return pcorpus::FormatKindView::Unsigned64Decimal;
    case pmeasure::MeasuredFormatKind::Hex64Lower16:
      return pcorpus::FormatKindView::Hex64Lower16;
    case pmeasure::MeasuredFormatKind::GenericTokens:
      return pcorpus::FormatKindView::GenericTokens;
  }
  throw std::runtime_error("unmapped MeasuredFormatKind");
}

using FormatTuple = std::tuple<std::uint32_t, std::string, pcorpus::FormatKindView,
                               std::uint8_t>;
using StaticStringTuple = std::tuple<std::uint32_t, std::string>;

std::set<FormatTuple> format_set(const std::vector<pmeasure::MeasuredFormat>& formats) {
  std::set<FormatTuple> result;
  for (const auto& format : formats) {
    result.emplace(format.relative_address, format.bytes,
                   to_view_kind(format.kind), format.argument_count);
  }
  return result;
}

std::set<FormatTuple> format_set(const std::vector<pcorpus::FormatRuleView>& formats) {
  std::set<FormatTuple> result;
  for (const auto& format : formats) {
    result.emplace(format.relative_address, format.bytes, format.kind,
                   format.argument_count);
  }
  return result;
}

std::set<StaticStringTuple> string_set(
    const std::vector<pmeasure::MeasuredStaticString>& strings) {
  std::set<StaticStringTuple> result;
  for (const auto& entry : strings) {
    result.emplace(entry.relative_address, entry.bytes);
  }
  return result;
}

std::set<StaticStringTuple> string_set(
    const std::vector<pcorpus::StaticStringRuleView>& strings) {
  std::set<StaticStringTuple> result;
  for (const auto& entry : strings) {
    result.emplace(entry.relative_address, entry.bytes);
  }
  return result;
}

// Every field the descriptor pins, per fixture: identity, digests,
// addresses, fingerprints, putchar presence, formats, static strings, and
// transcript identity (including lsu's documented +1-trailing-LF
// divergence). instructions_executed/output_calls are not registry-pinned
// fields (they are run results, not registered constants), but are checked
// against the same literal values corpus_runner_test.cpp pins for its own
// independent confirmation that the measured run is the real one.
void check_fixture(const std::string& prx_path, const std::string& expected_path,
                   const std::string& artifact_id,
                   const std::size_t expected_instructions,
                   const std::size_t expected_output_calls,
                   const bool expect_transcript_identical,
                   const std::string& expected_divergence_needle) {
  const auto measured =
      pmeasure::measure_fixture(prx_path, expected_path, artifact_id);
  check(measured.ok, artifact_id + ": measurement failed: " + measured.diagnostic);

  const auto view = pcorpus::registered_fixture_view(artifact_id);
  check(view.found, artifact_id + ": not found in the corpus_runner registry");

  check(measured.artifact_id == artifact_id, artifact_id + ": artifact_id echo changed");
  check(measured.artifact_size == view.artifact_size,
        artifact_id + ": artifact_size diverged from the registry");
  check(measured.artifact_sha256 == view.artifact_sha256,
        artifact_id + ": artifact_sha256 diverged from the registry");
  check(measured.relocated_image_digest == view.relocated_image_digest,
        artifact_id + ": relocated_image_digest diverged from the registry");
  check(measured.load_address == view.load_address,
        artifact_id + ": load_address diverged from the registry");

  check(measured.test_main_relative_address == view.test_main_relative_address,
        artifact_id + ": test_main_relative_address diverged from the registry");
  check(measured.test_main_fingerprint_words == view.test_main_fingerprint_words,
        artifact_id + ": test_main_fingerprint diverged from the registry");

  check(measured.semihost_output_relative_address ==
            view.semihost_output_relative_address,
        artifact_id + ": semihost_output_relative_address diverged from the registry");
  check(measured.semihost_output_fingerprint_words ==
            view.semihost_output_fingerprint_words,
        artifact_id + ": semihost_output_fingerprint diverged from the registry");

  check(measured.has_putchar == view.has_putchar,
        artifact_id + ": has_putchar diverged from the registry");
  check(measured.semihost_putchar_relative_address ==
            view.semihost_putchar_relative_address,
        artifact_id +
            ": semihost_putchar_relative_address diverged from the registry");
  check(measured.semihost_putchar_fingerprint_words ==
            view.semihost_putchar_fingerprint_words,
        artifact_id + ": semihost_putchar_fingerprint diverged from the registry");

  check(format_set(measured.formats) == format_set(view.formats),
        artifact_id + ": measured format-string set diverged from the registry");
  check(string_set(measured.static_strings) == string_set(view.static_strings),
        artifact_id + ": measured static-string set diverged from the registry");

  check(measured.instructions_executed == expected_instructions,
        artifact_id + ": measured instruction count changed");
  check(measured.output_calls == expected_output_calls,
        artifact_id + ": measured output-call count changed");

  check(measured.expected_bytes_available,
        artifact_id + ": .expected bytes were not measured");
  check(measured.divergence.identical == expect_transcript_identical,
        artifact_id + ": transcript byte-exactness against .expected changed");
  check(measured.divergence.shape.find(expected_divergence_needle) !=
            std::string::npos,
        artifact_id + ": transcript divergence shape changed: " +
            measured.divergence.shape);
}

}  // namespace

int main() {
  try {
    check_fixture(PSP_LSU_PRX, PSP_LSU_EXPECTED, "pspautotests/cpu/lsu/lsu.prx",
                 2557U, 60U, /*identical=*/false, "trailing LF");
    check_fixture(PSP_CPU_ALU_PRX, PSP_CPU_ALU_EXPECTED,
                 "pspautotests/cpu/cpu_alu/cpu_alu.prx", 106273U, 2763U,
                 /*identical=*/true, "identical");
    check_fixture(PSP_CPU_BRANCH_PRX, PSP_CPU_BRANCH_EXPECTED,
                 "pspautotests/cpu/cpu_alu/cpu_branch.prx", 191U, 9U,
                 /*identical=*/true, "identical");
    check_fixture(PSP_CPU_BRANCH2_PRX, PSP_CPU_BRANCH2_EXPECTED,
                 "pspautotests/cpu/cpu_alu/cpu_branch2.prx", 25069U, 1460U,
                 /*identical=*/true, "identical");
    // fpu.prx: the fifth registered fixture. It needs a larger discovery
    // budget than the tool's default (see measure_fixture's own comment) --
    // its real test_main free-runs 921,845 instructions, well past the
    // four leaner fixtures' worst case (cpu_alu at 106,273) -- and needs
    // the GenericTokens stack-spill lane for the mul.s rounding format's
    // fourth argument (see resolve_generic_token_slot in corpus_runner.cpp
    // and advance_double_slot in fixture_measure.cpp).
    check_fixture(PSP_FPU_PRX, PSP_FPU_EXPECTED, "pspautotests/cpu/fpu/fpu.prx",
                 921845U, 3675U, /*identical=*/true, "identical");
    std::cout << "Offline fixture-measurement tool matches the registered "
                 "corpus_runner descriptors\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
