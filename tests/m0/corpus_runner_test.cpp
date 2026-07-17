#include "corpus_runner.hpp"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace pcorpus = psprecomp::corpus;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

pcorpus::ExecutionManifest lsu_manifest() {
  pcorpus::ExecutionManifest manifest;
  manifest.artifact_id = "pspautotests/cpu/lsu/lsu.prx";
  manifest.artifact_sha256 =
      "3f3e9816d516432291d40d6bcfc72f2b6def9526c14f23bcd8a7ec4411cafcd5";
  manifest.artifact_size = 130362U;
  manifest.load_address = 0x08804000U;
  manifest.test_main_relative_address = 0x1a3cU;
  manifest.semihost_output_relative_address = 0x5000U;
  manifest.semihost_putchar_relative_address = 0x5094U;
  manifest.test_main_fingerprint = {
      0x1a3cU,
      {{0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U}}};
  manifest.semihost_output_fingerprint = {
      0x5000U,
      {{0x27bdffd0U, 0xafa60018U, 0x00803021U, 0x3c040882U}}};
  manifest.semihost_putchar_fingerprint = {
      0x5094U,
      {{0x00802821U, 0x3c040882U, 0x8c84c04cU, 0x0a2040f3U}}};
  manifest.maximum_format_bytes = 96U;
  manifest.maximum_transcript_bytes = 4096U;
  return manifest;
}

std::string read_file(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  check(static_cast<bool>(stream), "could not open corpus oracle");
  const std::string result(std::istreambuf_iterator<char>(stream), {});
  check(!stream.bad(), "could not read corpus oracle");
  return result;
}

void test_lsu_harness_assisted_oracle() {
  constexpr std::size_t kCompletionBudget = 2557U;
  const auto expected = read_file(PSP_LSU_EXPECTED);
  check(expected.size() == 1835U && !expected.empty() &&
            expected.back() == '\n' &&
            pcorpus::sha256_hex(std::vector<std::uint8_t>(expected.begin(),
                                                          expected.end())) ==
                "792919e469f748222faf958fdc67f49e6d8508ce7d122517128f6706c4278daf",
        "lsu expected-output artifact identity changed");
  const auto first =
      pcorpus::run_strict(PSP_LSU_PRX, lsu_manifest(), kCompletionBudget);
  check(first.status == pcorpus::RunStatus::HarnessAssistedComplete,
        "lsu test-main did not reach its strict return sentinel: " +
            first.detail + " pc=" + std::to_string(first.boundary_pc));
  // This pinned PRX emits twelve separator newlines while its paired capture
  // contains eleven. Preserve the raw byte instead of normalizing toward the
  // expected file; the mismatch is part of the development-oracle evidence.
  check(first.transcript.size() == expected.size() + 1U &&
            first.transcript.compare(0U, expected.size(), expected) == 0 &&
            first.transcript.back() == '\n',
        "lsu raw semihost transcript changed from expected-plus-final-LF");
  check(first.output_calls == 60U &&
            first.instructions == kCompletionBudget &&
            first.final_state.pc == lsu_manifest().return_sentinel &&
            first.final_state.next_pc ==
                lsu_manifest().return_sentinel + 4U &&
            !first.final_state.in_delay_slot &&
            first.final_state.delay_slot_owner_pc == 0U &&
            first.final_state.read_gpr(31U) ==
                lsu_manifest().return_sentinel &&
            first.final_state.read_gpr(0U) == 0U &&
            first.final_state.read_gpr(2U) == 0U,
        "lsu harness-assisted completion state diverged");

  const auto one_short = pcorpus::run_strict(
      PSP_LSU_PRX, lsu_manifest(), kCompletionBudget - 1U);
  check(one_short.status == pcorpus::RunStatus::InstructionBudget &&
            one_short.instructions == kCompletionBudget - 1U &&
            one_short.final_state.pc != lsu_manifest().return_sentinel,
        "lsu N-1 budget did not stop before completion");

  const auto second =
      pcorpus::run_strict(PSP_LSU_PRX, lsu_manifest(),
                          kCompletionBudget + 1U);
  check(second.status == first.status &&
            second.transcript == first.transcript &&
            second.instructions == first.instructions &&
            second.output_calls == first.output_calls &&
            second.cycle == first.cycle &&
            second.memory_digest == first.memory_digest &&
            second.final_state.pc == first.final_state.pc &&
            second.final_state.gpr == first.final_state.gpr,
        "lsu harness-assisted lane is not deterministic");
}

void test_manifest_rejections() {
  auto wrong_hash = lsu_manifest();
  wrong_hash.artifact_sha256[0] = '0';
  check(pcorpus::run_strict(PSP_LSU_PRX, wrong_hash, 1U).status ==
            pcorpus::RunStatus::ManifestMismatch,
        "corpus runner accepted a mismatched artifact hash");

  auto uppercase_hash = lsu_manifest();
  uppercase_hash.artifact_sha256[1] = 'F';
  check(pcorpus::run_strict(PSP_LSU_PRX, uppercase_hash, 1U).status ==
            pcorpus::RunStatus::ManifestMismatch,
        "corpus runner accepted non-lowercase SHA-256 identity");

  for (const auto& artifact_id :
       std::vector<std::string>{"/absolute/lsu.prx",
                                "pspautotests/../lsu.prx",
                                "pspautotests\\cpu\\lsu.prx",
                                "pspautotests//lsu.prx",
                                std::string("pspautotests/lsu\n.prx")}) {
    auto invalid_id = lsu_manifest();
    invalid_id.artifact_id = artifact_id;
    check(pcorpus::run_strict(PSP_LSU_PRX, invalid_id, 1U).status ==
              pcorpus::RunStatus::ManifestMismatch,
          "corpus runner accepted an ambiguous artifact identity");
  }

  auto wrong_fingerprint = lsu_manifest();
  wrong_fingerprint.test_main_fingerprint.words[2] ^= 1U;
  check(pcorpus::run_strict(PSP_LSU_PRX, wrong_fingerprint, 1U).status ==
            pcorpus::RunStatus::ManifestMismatch,
        "corpus runner accepted mismatched live code bytes");

  check(pcorpus::run_strict(PSP_LSU_PRX, lsu_manifest(), 0U).status ==
            pcorpus::RunStatus::InstructionBudget,
        "corpus runner executed despite a zero instruction budget");

  auto unaligned = lsu_manifest();
  ++unaligned.test_main_relative_address;
  unaligned.test_main_fingerprint.relative_address =
      unaligned.test_main_relative_address;
  check(pcorpus::run_strict(PSP_LSU_PRX, unaligned, 1U).status ==
            pcorpus::RunStatus::ManifestMismatch,
        "corpus runner accepted an unaligned test-main address");

  auto sentinel_in_main = lsu_manifest();
  sentinel_in_main.return_sentinel =
      sentinel_in_main.load_address +
      sentinel_in_main.test_main_relative_address + 4U;
  check(pcorpus::run_strict(PSP_LSU_PRX, sentinel_in_main, 1U).status ==
            pcorpus::RunStatus::ManifestMismatch,
        "corpus runner accepted an in-image return sentinel");

  auto sentinel_at_import = lsu_manifest();
  sentinel_at_import.return_sentinel =
      sentinel_at_import.load_address + 0x15624U;
  check(pcorpus::run_strict(PSP_LSU_PRX, sentinel_at_import, 1U).status ==
            pcorpus::RunStatus::ManifestMismatch,
        "corpus runner accepted an imported-stub return sentinel");
}

void test_boundaries_fail_closed() {
  auto bad_output = lsu_manifest();
  bad_output.semihost_output_relative_address = 0x1a4cU;
  bad_output.semihost_output_fingerprint = {
      0x1a4cU,
      {{0xafc40000U, 0xafc50004U, 0x0e20128dU, 0x00000000U}}};
  const auto rejected_output =
      pcorpus::run_strict(PSP_LSU_PRX, bad_output, 20U);
  check(rejected_output.status == pcorpus::RunStatus::OutputRejected &&
            rejected_output.transcript.empty() &&
            rejected_output.detail.find("return address") !=
                std::string::npos,
        "semihost boundary accepted an invalid return address");

  auto delay_output = lsu_manifest();
  delay_output.semihost_output_relative_address = 0x1a58U;
  delay_output.semihost_output_fingerprint = {
      0x1a58U,
      {{0x00000000U, 0x0e2013e3U, 0x00000000U, 0x0e201539U}}};
  const auto rejected_delay =
      pcorpus::run_strict(PSP_LSU_PRX, delay_output, 20U);
  check(rejected_delay.status == pcorpus::RunStatus::OutputRejected &&
            rejected_delay.transcript.empty() &&
            rejected_delay.detail.find("PC/delay frontier") !=
                std::string::npos,
        "semihost boundary accepted an entry in a branch delay slot");

  auto short_format = lsu_manifest();
  short_format.maximum_format_bytes = 5U;
  const auto rejected_format =
      pcorpus::run_strict(PSP_LSU_PRX, short_format, 100U);
  check(rejected_format.status == pcorpus::RunStatus::OutputRejected &&
            rejected_format.output_calls == 0U &&
            rejected_format.transcript.empty() &&
            rejected_format.final_state.pc ==
                short_format.load_address +
                    short_format.semihost_output_relative_address &&
            rejected_format.final_state.next_pc ==
                rejected_format.final_state.pc + 4U,
        "rejected partial format leaked staged transcript bytes");

  auto short_transcript = lsu_manifest();
  short_transcript.maximum_transcript_bytes = 5U;
  const auto rejected_transcript =
      pcorpus::run_strict(PSP_LSU_PRX, short_transcript, 100U);
  check(rejected_transcript.status == pcorpus::RunStatus::OutputRejected &&
            rejected_transcript.output_calls == 0U &&
            rejected_transcript.transcript.empty() &&
            rejected_transcript.final_state.pc ==
                short_transcript.load_address +
                    short_transcript.semihost_output_relative_address,
        "rejected transcript limit leaked staged output bytes");

  auto wrong_character = lsu_manifest();
  wrong_character.semihost_putchar_value = '\r';
  const auto rejected_character =
      pcorpus::run_strict(PSP_LSU_PRX, wrong_character, 100000U);
  const auto expected = read_file(PSP_LSU_EXPECTED);
  const auto first_separator = expected.find("\n\n");
  check(rejected_character.status == pcorpus::RunStatus::OutputRejected &&
            rejected_character.output_calls == 4U &&
            first_separator != std::string::npos &&
            rejected_character.transcript ==
                expected.substr(0U, first_separator + 1U) &&
            rejected_character.final_state.pc ==
                wrong_character.load_address +
                    wrong_character.semihost_putchar_relative_address,
        "semihost putchar boundary accepted a byte outside its manifest");

  auto import_entry = lsu_manifest();
  import_entry.test_main_relative_address = 0x15624U;
  import_entry.test_main_fingerprint = {
      0x15624U,
      {{0x03e00008U, 0x00000000U, 0x03e00008U, 0x00000000U}}};
  const auto rejected_import =
      pcorpus::run_strict(PSP_LSU_PRX, import_entry, 1U);
  check(rejected_import.status == pcorpus::RunStatus::UnexpectedImport &&
            rejected_import.instructions == 0U &&
            rejected_import.transcript.empty(),
        "corpus runner executed or serviced an imported stub");

  auto gated_instruction = lsu_manifest();
  gated_instruction.test_main_relative_address = 0x8a24U;
  gated_instruction.test_main_fingerprint = {
      0x8a24U,
      {{0x70020024U, 0x70000026U, 0x00000000U, 0x00000000U}}};
  const auto rejected_instruction =
      pcorpus::run_strict(PSP_LSU_PRX, gated_instruction, 1U);
  check(rejected_instruction.status == pcorpus::RunStatus::CpuFault &&
            rejected_instruction.instructions == 0U &&
            rejected_instruction.final_state.fault.kind ==
                psprecomp::cpu::FaultKind::UnimplementedInstruction &&
            rejected_instruction.final_state.fault.pc ==
                gated_instruction.load_address + 0x8a24U &&
            rejected_instruction.final_state.fault.raw_word == 0x70020024U &&
            rejected_instruction.transcript.empty(),
        "corpus runner did not preserve the gated-instruction fault frontier");
}

}  // namespace

int main() {
  try {
    test_lsu_harness_assisted_oracle();
    test_manifest_rejections();
    test_boundaries_fail_closed();
    std::cout << "Strict corpus runner tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
