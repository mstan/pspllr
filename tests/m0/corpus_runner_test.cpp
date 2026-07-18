#include "corpus_runner.hpp"
#include "machine_memory.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace pcorpus = psprecomp::corpus;
namespace pcpu = psprecomp::cpu;

constexpr char kLsuId[] = "pspautotests/cpu/lsu/lsu.prx";
constexpr char kBranchId[] =
    "pspautotests/cpu/cpu_alu/cpu_branch.prx";
constexpr std::uint32_t kSentinel = 0x0badf00cU;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

std::string read_file(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  check(static_cast<bool>(stream), "could not open corpus oracle");
  const std::string result(std::istreambuf_iterator<char>(stream), {});
  check(!stream.bad(), "could not read corpus oracle");
  return result;
}

std::string digest(const std::string& bytes) {
  return pcorpus::sha256_hex(
      std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
}

void check_completion_frontier(const pcorpus::RunResult& result,
                               const std::size_t instructions,
                               const std::size_t calls) {
  check(result.status == pcorpus::RunStatus::HarnessAssistedComplete &&
            result.instructions == instructions && result.cycle == instructions &&
            result.output_calls == calls && result.final_state.pc == kSentinel &&
            result.final_state.next_pc == kSentinel + 4U &&
            !result.final_state.in_delay_slot &&
            result.final_state.delay_slot_owner_pc == 0U &&
            result.final_state.read_gpr(31U) == kSentinel &&
            result.final_state.read_gpr(0U) == 0U &&
            result.final_state.read_gpr(2U) == 0U,
        "corpus completion frontier diverged: " + result.detail);
}

void check_budget_edges(const std::string& path, const std::string& id,
                        const std::size_t completion_budget,
                        const pcorpus::RunResult& expected) {
  const auto short_run =
      pcorpus::run_registered(path, id, completion_budget - 1U);
  check(short_run.status == pcorpus::RunStatus::InstructionBudget &&
            short_run.instructions == completion_budget - 1U &&
            short_run.final_state.pc != kSentinel,
        "N-1 corpus budget did not stop before completion");
  const auto long_run =
      pcorpus::run_registered(path, id, completion_budget + 1U);
  check(long_run.status == expected.status &&
            long_run.instructions == expected.instructions &&
            long_run.output_calls == expected.output_calls &&
            long_run.cycle == expected.cycle &&
            long_run.transcript == expected.transcript &&
            long_run.memory_digest == expected.memory_digest &&
            long_run.final_state.pc == expected.final_state.pc &&
            long_run.final_state.next_pc == expected.final_state.next_pc &&
            long_run.final_state.gpr == expected.final_state.gpr &&
            long_run.final_state.hi == expected.final_state.hi &&
            long_run.final_state.lo == expected.final_state.lo,
        "N+1 corpus completion was not deterministic");
}

void test_registered_fixtures() {
  const auto lsu_expected = read_file(PSP_LSU_EXPECTED);
  check(lsu_expected.size() == 1835U &&
            digest(lsu_expected) ==
                "792919e469f748222faf958fdc67f49e6d8508ce7d122517128f6706c4278daf",
        "lsu expected-output artifact identity changed");
  const auto lsu = pcorpus::run_registered(PSP_LSU_PRX, kLsuId, 2557U);
  check_completion_frontier(lsu, 2557U, 60U);
  check(lsu.transcript.size() == lsu_expected.size() + 1U &&
            lsu.transcript.compare(0U, lsu_expected.size(), lsu_expected) == 0 &&
            lsu.transcript.back() == '\n',
        "lsu raw expected-plus-final-LF evidence changed");
  check(lsu.final_state.provenance.post_relocation_digest ==
            "sha256:relocated-image-v1:1df86226ec3f09053017a667886fb385aa4ae3fe5d8bd6a1cf0798bfd8d9cbaa",
        "lsu relocated digest: " +
            lsu.final_state.provenance.post_relocation_digest);
  check_budget_edges(PSP_LSU_PRX, kLsuId, 2557U, lsu);

  const auto branch_expected = read_file(PSP_CPU_BRANCH_EXPECTED);
  check(branch_expected.size() == 239U &&
            digest(branch_expected) ==
                "5b20cea54613b34235105730c36230626b9989c73d7e65b65db95af9dce04057",
        "cpu_branch expected-output artifact identity changed");
  const auto branch =
      pcorpus::run_registered(PSP_CPU_BRANCH_PRX, kBranchId, 191U);
  check_completion_frontier(branch, 191U, 9U);
  check(branch.transcript == branch_expected &&
            digest(branch.transcript) ==
                "5b20cea54613b34235105730c36230626b9989c73d7e65b65db95af9dce04057",
        "cpu_branch transcript did not match its byte-exact oracle");
  check(branch.final_state.provenance.post_relocation_digest ==
            "sha256:relocated-image-v1:2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35",
        "cpu_branch relocated digest: " +
            branch.final_state.provenance.post_relocation_digest);
  check_budget_edges(PSP_CPU_BRANCH_PRX, kBranchId, 191U, branch);
}

class MutatedArtifact final {
 public:
  MutatedArtifact(const std::string& source, const std::string& name) {
    bytes_ = read_file(source);
    check(!bytes_.empty(), "cannot mutate an empty corpus artifact");
    bytes_[bytes_.size() / 2U] ^= 1;
    const auto nonce = std::chrono::steady_clock::now()
                           .time_since_epoch()
                           .count();
    path_ = std::filesystem::temp_directory_path() /
            (name + "-" + std::to_string(nonce) + ".prx");
    std::ofstream stream(path_, std::ios::binary | std::ios::trunc);
    check(static_cast<bool>(stream), "could not create mutated corpus fixture");
    stream.write(bytes_.data(), static_cast<std::streamsize>(bytes_.size()));
    check(static_cast<bool>(stream), "could not write mutated corpus fixture");
  }

  ~MutatedArtifact() {
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
  }

  [[nodiscard]] std::string path() const { return path_.string(); }

 private:
  std::string bytes_;
  std::filesystem::path path_;
};

void test_cpu_branch_first_block_preparation() {
  auto prepared =
      pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
  const std::vector<std::uint32_t> expected_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0xafc40000U, 0xafc50004U, 0x0e2010d0U, 0x00000000U,
  };
  const std::vector<std::uint32_t> expected_second_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x24080000U, 0x0e2010deU, 0x241f0002U,
  };
  const std::vector<std::uint32_t> expected_third_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb20U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U,
  };
  check(prepared.ready() && prepared.detail.empty() &&
            prepared.begin_pc == 0x0880463cU &&
            prepared.end_pc == 0x0880465cU &&
            prepared.words == expected_words &&
            prepared.second_begin_pc == 0x08804340U &&
            prepared.second_end_pc == 0x0880436cU &&
            prepared.second_words == expected_second_words &&
            prepared.third_begin_pc == 0x08804378U &&
            prepared.third_end_pc == 0x08804398U &&
            prepared.third_words == expected_third_words &&
            prepared.memory != nullptr,
        "cpu_branch first compiled block preparation failed: " +
            prepared.detail);
  check(prepared.main.core == pcpu::CoreId::Main &&
            prepared.main.pc == prepared.begin_pc &&
            prepared.main.next_pc == prepared.begin_pc + 4U &&
            !prepared.main.in_delay_slot &&
            prepared.main.delay_slot_owner_pc == 0U &&
            prepared.main.read_gpr(4U) == 0U &&
            prepared.main.read_gpr(5U) == 0U &&
            prepared.main.read_gpr(29U) == 0x09fff000U &&
            prepared.main.read_gpr(31U) == kSentinel &&
            prepared.main.provenance.module == kBranchId &&
            prepared.main.provenance.segment == ".text" &&
            prepared.main.provenance.edge == "hash-pinned test-main" &&
            prepared.main.provenance.post_relocation_digest ==
                "sha256:relocated-image-v1:2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35" &&
            prepared.main.provenance.last_executable_writer ==
                "PrxImage+MemoryAdapter" &&
            prepared.main.provenance.instruction_visibility_epoch == 1U &&
            prepared.media_engine.core == pcpu::CoreId::MediaEngine &&
            !prepared.media_engine.runnable,
        "prepared cpu_branch initial state or provenance changed");
  for (std::size_t index = 0U; index < expected_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.begin_pc + static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_words[index],
          "prepared cpu_branch memory differs from its relocated block");
  }
  for (std::size_t index = 0U; index < expected_second_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.second_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_second_words[index],
          "prepared cpu_branch memory differs from its second block");
  }
  for (std::size_t index = 0U; index < expected_third_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.third_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_third_words[index],
          "prepared cpu_branch memory differs from its third block");
  }
  auto retained_memory = prepared.memory;
  const auto retained_state = prepared.main;
  prepared = pcorpus::PreparedCpuBranchFirstBlock{};
  pcpu::MemoryFault retained_fault;
  std::uint32_t retained_word = 0U;
  check(retained_memory->fetch_u32(retained_state, 0x08804654U,
                                   retained_word, retained_fault) &&
            retained_word == 0x0e2010d0U,
        "prepared memory outlived its sealed installation authority");

  MutatedArtifact mutated(PSP_CPU_BRANCH_PRX,
                          "psprecomp-cpu-branch-prepare-mutated");
  auto rejected =
      pcorpus::prepare_cpu_branch_first_block(mutated.path());
  check(!rejected.ready() &&
            rejected.status == pcorpus::PreparationStatus::ManifestMismatch &&
            rejected.detail.find("SHA-256") != std::string::npos &&
            rejected.begin_pc == 0U && rejected.end_pc == 0U &&
            rejected.words.empty() && rejected.second_begin_pc == 0U &&
            rejected.second_end_pc == 0U && rejected.second_words.empty() &&
            rejected.third_begin_pc == 0U && rejected.third_end_pc == 0U &&
            rejected.third_words.empty() &&
            rejected.memory == nullptr,
        "mutated cpu_branch artifact escaped fixed preparation identity");
}

void test_registry_and_input_rejections() {
  for (const auto& id : std::vector<std::string>{
           "", "PSPAUTOTESTS/cpu/lsu/lsu.prx", "/absolute/lsu.prx",
           "pspautotests/cpu/../lsu.prx", "pspautotests\\cpu\\lsu.prx"}) {
    const auto result = pcorpus::run_registered(PSP_LSU_PRX, id, 1U);
    check(result.status == pcorpus::RunStatus::UnknownFixture &&
              result.instructions == 0U && result.transcript.empty(),
          "unregistered corpus identity was accepted");
  }
  check(pcorpus::run_registered(PSP_LSU_EXPECTED, kLsuId, 1U).status ==
            pcorpus::RunStatus::ManifestMismatch,
        "wrong-size corpus artifact was accepted");
  check(pcorpus::run_registered(PSP_LSU_PRX, kBranchId, 1U).status ==
            pcorpus::RunStatus::ManifestMismatch,
        "artifact bytes were accepted under another registered identity");
  MutatedArtifact mutated(PSP_LSU_PRX, "psprecomp-lsu-mutated");
  const auto stale = pcorpus::run_registered(mutated.path(), kLsuId, 1U);
  check(stale.status == pcorpus::RunStatus::ManifestMismatch &&
            stale.instructions == 0U && stale.transcript.empty() &&
            stale.detail.find("SHA-256") != std::string::npos,
        "same-size corpus artifact with stale content was accepted");
  check(pcorpus::run_registered(PSP_LSU_PRX, kLsuId, 0U).status ==
            pcorpus::RunStatus::InstructionBudget,
        "zero instruction budget executed corpus code");
  check(pcorpus::run_registered(PSP_LSU_PRX, kLsuId, 1U, 0U).status ==
            pcorpus::RunStatus::ManifestMismatch &&
            pcorpus::run_registered(PSP_LSU_PRX, kLsuId, 1U, 4097U).status ==
                pcorpus::RunStatus::ManifestMismatch,
        "invalid transcript budget was accepted");
}

pcorpus::RunResult probe(const pcorpus::RejectionProbe value,
                         const std::size_t budget = 100000U,
                         const std::size_t transcript_budget = 4096U) {
  return pcorpus::run_rejection_probe(PSP_LSU_PRX, kLsuId, budget, value,
                                      transcript_budget);
}

void test_descriptor_and_boundary_rejections() {
  for (const auto value : {pcorpus::RejectionProbe::LiveFingerprintMismatch,
                           pcorpus::RejectionProbe::UnalignedEntry,
                           pcorpus::RejectionProbe::OutputAtImport,
                           pcorpus::RejectionProbe::DuplicateBoundary,
                           pcorpus::RejectionProbe::SentinelInImage}) {
    const auto result = probe(value, 1U);
    check(result.status == pcorpus::RunStatus::ManifestMismatch &&
              result.instructions == 0U && result.transcript.empty(),
          "malformed registered descriptor passed preflight");
  }

  const auto import = probe(pcorpus::RejectionProbe::EntryAtImport, 1U);
  check(import.status == pcorpus::RunStatus::UnexpectedImport &&
            import.instructions == 0U && import.transcript.empty(),
        "import entry executed or was reclassified as semihost output");

  const auto gated =
      probe(pcorpus::RejectionProbe::EntryAtGatedInstruction, 1U);
  check(gated.status == pcorpus::RunStatus::CpuFault &&
            gated.instructions == 0U && gated.transcript.empty() &&
            gated.final_state.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            gated.final_state.fault.raw_word == 0x70020024U,
        "gated instruction did not preserve its exact CPU fault frontier");

  const auto stale_boundary =
      probe(pcorpus::RejectionProbe::LiveBoundaryFingerprintMismatch, 100U);
  check(stale_boundary.status == pcorpus::RunStatus::ManifestMismatch &&
            stale_boundary.output_calls == 0U &&
            stale_boundary.transcript.empty() &&
            stale_boundary.final_state.pc == 0x08809000U &&
            stale_boundary.detail.find("code fingerprint mismatch") !=
                std::string::npos,
        "post-preflight semihost code mutation retained stale authorization");

  const auto bad_ra =
      probe(pcorpus::RejectionProbe::InvalidOutputReturnAddress, 20U);
  check(bad_ra.status == pcorpus::RunStatus::OutputRejected &&
            bad_ra.output_calls == 0U && bad_ra.transcript.empty() &&
            bad_ra.detail.find("return address") != std::string::npos,
        "semihost output accepted an invalid return address");
  const auto delay = probe(pcorpus::RejectionProbe::DelaySlotOutputEntry, 20U);
  check(delay.status == pcorpus::RunStatus::OutputRejected &&
            delay.output_calls == 0U && delay.transcript.empty() &&
            delay.detail.find("PC/delay frontier") != std::string::npos,
        "semihost output accepted a delay-slot entry");

  for (const auto value : {pcorpus::RejectionProbe::DisallowedFormatAddress,
                           pcorpus::RejectionProbe::FormatContentMismatch}) {
    const auto result = probe(value, 100U);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.output_calls == 0U && result.transcript.empty() &&
              result.final_state.pc == 0x08809000U &&
              result.final_state.next_pc == 0x08809004U,
          "rejected format changed transcript or output frontier");
  }
  const auto short_transcript =
      pcorpus::run_registered(PSP_LSU_PRX, kLsuId, 100U, 5U);
  check(short_transcript.status == pcorpus::RunStatus::OutputRejected &&
            short_transcript.output_calls == 0U &&
            short_transcript.transcript.empty() &&
            short_transcript.final_state.pc == 0x08809000U,
        "transcript-limit rejection leaked a partial boundary effect");

  const auto invalid_putchar =
      probe(pcorpus::RejectionProbe::InvalidPutcharValue);
  const auto expected = read_file(PSP_LSU_EXPECTED);
  const auto first_separator = expected.find("\n\n");
  check(invalid_putchar.status == pcorpus::RunStatus::OutputRejected &&
            invalid_putchar.output_calls == 4U &&
            first_separator != std::string::npos &&
            invalid_putchar.transcript ==
                expected.substr(0U, first_separator + 1U) &&
            invalid_putchar.final_state.pc == 0x08809094U,
        "invalid putchar value was accepted or committed partially");

  const auto host = probe(pcorpus::RejectionProbe::HostException, 1U);
  check(host.status == pcorpus::RunStatus::HostFailure &&
            host.instructions == 0U && host.transcript.empty() &&
            host.detail.find("injected") != std::string::npos,
        "host exception escaped or was misclassified");
}

void test_cpu_branch_policy_rejections() {
  for (const auto value : {pcorpus::RejectionProbe::DisallowedFormatAddress,
                           pcorpus::RejectionProbe::FormatContentMismatch}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_CPU_BRANCH_PRX, kBranchId, 100U, value);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.instructions == 27U && result.output_calls == 0U &&
              result.transcript.empty() && result.final_state.pc == 0x08808028U,
          "cpu_branch format allowlist was broadened or committed partially");
  }
  const auto short_transcript =
      pcorpus::run_registered(PSP_CPU_BRANCH_PRX, kBranchId, 100U, 8U);
  check(short_transcript.status == pcorpus::RunStatus::OutputRejected &&
            short_transcript.instructions == 27U &&
            short_transcript.output_calls == 0U &&
            short_transcript.transcript.empty(),
        "cpu_branch transcript budget leaked a partial lowercase format");
}

}  // namespace

int main() {
  try {
    test_registered_fixtures();
    test_cpu_branch_first_block_preparation();
    test_registry_and_input_rejections();
    test_descriptor_and_boundary_rejections();
    test_cpu_branch_policy_rejections();
    std::cout << "Registered strict corpus runner tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
