#include "corpus_runner.hpp"
#include "machine_memory.hpp"
#include "scheduler.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace pcorpus = psprecomp::corpus;
namespace pcpu = psprecomp::cpu;
namespace pmemory = psprecomp::memory;

constexpr char kLsuId[] = "pspautotests/cpu/lsu/lsu.prx";
constexpr char kAluId[] = "pspautotests/cpu/cpu_alu/cpu_alu.prx";
constexpr char kBranchId[] =
    "pspautotests/cpu/cpu_alu/cpu_branch.prx";
constexpr char kBranch2Id[] =
    "pspautotests/cpu/cpu_alu/cpu_branch2.prx";
constexpr char kFpuId[] = "pspautotests/cpu/fpu/fpu.prx";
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

const char* receipt_kind_name(const pcorpus::OutputBoundaryKind kind) {
  switch (kind) {
    case pcorpus::OutputBoundaryKind::Format:
      return "format";
    case pcorpus::OutputBoundaryKind::Character:
      return "character";
    case pcorpus::OutputBoundaryKind::String:
      return "string";
  }
  return "invalid";
}

// The serialization is intentionally test-owned and independent of the
// fixture descriptor: v1 followed by ordinal|kind|pc|return_pc|cycle records
// in decimal, each LF-terminated.  This prevents a descriptor and execution
// drift from attesting each other merely by retaining the same count.
std::string canonical_receipt_digest(
    const std::vector<pcorpus::OutputBoundaryReceipt>& receipts) {
  std::string serialized = "psprecomp-output-receipts-v1\n";
  for (const auto& receipt : receipts) {
    serialized += std::to_string(receipt.ordinal);
    serialized += '|';
    serialized += receipt_kind_name(receipt.kind);
    serialized += '|';
    serialized += std::to_string(receipt.pc);
    serialized += '|';
    serialized += std::to_string(receipt.return_pc);
    serialized += '|';
    serialized += std::to_string(receipt.cycle);
    serialized += '\n';
  }
  return digest(serialized);
}

bool same_output_receipts(
    const std::vector<pcorpus::OutputBoundaryReceipt>& left,
    const std::vector<pcorpus::OutputBoundaryReceipt>& right) {
  if (left.size() != right.size()) return false;
  for (std::size_t index = 0U; index < left.size(); ++index) {
    if (left[index].ordinal != right[index].ordinal ||
        left[index].kind != right[index].kind ||
        left[index].pc != right[index].pc ||
        left[index].return_pc != right[index].return_pc ||
        left[index].cycle != right[index].cycle) {
      return false;
    }
  }
  return true;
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
                        const pcorpus::RunResult& expected,
                        const std::size_t transcript_budget = 4096U) {
  const auto short_run =
      pcorpus::run_registered(path, id, completion_budget - 1U,
                              transcript_budget);
  check(short_run.status == pcorpus::RunStatus::InstructionBudget &&
            short_run.instructions == completion_budget - 1U &&
            short_run.final_state.pc != kSentinel,
        "N-1 corpus budget did not stop before completion");
  const auto long_run =
      pcorpus::run_registered(path, id, completion_budget + 1U,
                              transcript_budget);
  check(long_run.status == expected.status &&
            long_run.instructions == expected.instructions &&
            long_run.output_calls == expected.output_calls &&
            long_run.cycle == expected.cycle &&
            long_run.transcript == expected.transcript &&
            long_run.memory_digest == expected.memory_digest &&
            long_run.canonical_memory_digest ==
                expected.canonical_memory_digest &&
            same_output_receipts(long_run.output_receipts,
                                 expected.output_receipts) &&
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
  constexpr std::array<std::uint32_t, 32> kLsuTerminalGprs = {
      0U, 0U, 0U, 0x88776655U, 0x0000000aU, 0x44332211U,
      0x88776655U, 0xccbbaa99U, 0x00ffeeddU, 0U, 0x0881ac74U,
      0x08821554U, 1U, 0U, 0U, 0U,
      0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U,
      0U, 0U, 0U, 0U, 0U, 0x09fff000U, 0U, kSentinel,
  };
  // The corresponding descriptor pins all 60 typed receipt
  // ordinal/frontier/cycle records before a semihost effect can commit. This
  // full state and memory witness remains local DEV_ORACLE conformance only.
  pcpu::CpuState expected_lsu_terminal(pcpu::CoreId::Main);
  expected_lsu_terminal.core = pcpu::CoreId::Main;
  expected_lsu_terminal.gpr = kLsuTerminalGprs;
  expected_lsu_terminal.hi = 0U;
  expected_lsu_terminal.lo = 0U;
  expected_lsu_terminal.pc = kSentinel;
  expected_lsu_terminal.next_pc = kSentinel + 4U;
  expected_lsu_terminal.in_delay_slot = false;
  expected_lsu_terminal.delay_slot_owner_pc = 0U;
  expected_lsu_terminal.ll_valid = false;
  expected_lsu_terminal.ll_address = 0U;
  expected_lsu_terminal.interrupt_control_valid = true;
  expected_lsu_terminal.interrupt_control_enabled = true;
  expected_lsu_terminal.cop0 = {
      0x20000000U, 0U, pcpu::Cop0StatusProfile::Unsupported,
      pcpu::Cop0InterruptLatchProfile::Unsupported,
      0U, 0U, 0U, 0U, 0U,
  };
  expected_lsu_terminal.cop1 = {};
  expected_lsu_terminal.cop1.fcr31 = 0x00000e00U;
  expected_lsu_terminal.vfpu = {};
  expected_lsu_terminal.pending_exception = false;
  expected_lsu_terminal.retired_cycles = 2557U;
  expected_lsu_terminal.next_event_deadline =
      std::numeric_limits<std::uint64_t>::max();
  expected_lsu_terminal.runnable = true;
  expected_lsu_terminal.fault = {};
  expected_lsu_terminal.provenance = {
      kLsuId,
      ".text",
      "hash-pinned test-main",
      "sha256:relocated-image-v1:1df86226ec3f09053017a667886fb385aa4ae3fe5d8bd6a1cf0798bfd8d9cbaa",
      "PrxImage+MemoryAdapter",
      1U,
  };
  check(lsu.canonical_memory_digest ==
                "8016da5dd6c169ad960bb75a60393461b4a5808e599aa767e791b019eccf3459" &&
            pcpu::same_cpu_state(lsu.final_state, expected_lsu_terminal) &&
            lsu.output_receipts.size() == 60U &&
            canonical_receipt_digest(lsu.output_receipts) ==
                "401be82645c2d0965d4fa6b16ab683d624397133ca888cfc9e8011fed54fcffb" &&
            lsu.output_receipts.front().ordinal == 0U &&
            lsu.output_receipts.front().kind ==
                pcorpus::OutputBoundaryKind::Format &&
            lsu.output_receipts.front().pc == 0x08809000U &&
            lsu.output_receipts.front().return_pc == 0x08804a70U &&
            lsu.output_receipts.front().cycle == 38U &&
            lsu.output_receipts.at(4U).ordinal == 4U &&
            lsu.output_receipts.at(4U).kind ==
                pcorpus::OutputBoundaryKind::Character &&
            lsu.output_receipts.at(4U).pc == 0x08809094U &&
            lsu.output_receipts.at(4U).return_pc == 0x08804b00U &&
            lsu.output_receipts.at(4U).cycle == 119U &&
            lsu.output_receipts.back().ordinal == 59U &&
            lsu.output_receipts.back().kind ==
                pcorpus::OutputBoundaryKind::Character &&
            lsu.output_receipts.back().pc == 0x08809094U &&
            lsu.output_receipts.back().return_pc == 0x08805a24U &&
            lsu.output_receipts.back().cycle == 2544U,
        "lsu complete terminal CPU/cache witness or ordered output receipt changed");
  check_budget_edges(PSP_LSU_PRX, kLsuId, 2557U, lsu);

  const auto alu =
      pcorpus::run_registered(PSP_CPU_ALU_PRX, kAluId, 106273U, 33489U);
  const auto alu_expected = read_file(PSP_CPU_ALU_EXPECTED);
  check(alu_expected.size() == 33489U &&
            digest(alu_expected) ==
                "38b3cb21f874eee2e718b59ba4338b9e8a91d6ad62a3e15584eb690ce653c5bc",
        "cpu_alu expected-output artifact identity changed");
  check_completion_frontier(alu, 106273U, 2763U);
  check(alu.transcript == alu_expected &&
            digest(alu.transcript) ==
                "38b3cb21f874eee2e718b59ba4338b9e8a91d6ad62a3e15584eb690ce653c5bc" &&
            static_cast<std::size_t>(
                std::count(alu.transcript.begin(), alu.transcript.end(),
                           '\n')) == 83U,
        "cpu_alu transcript did not match its byte-exact oracle");
  check(alu.final_state.provenance.post_relocation_digest ==
            "sha256:relocated-image-v1:86886a7cd75663ab43488504798566ad411933ac7b9f2f3bc7dee54b60660a0c",
        "cpu_alu relocated digest: " +
            alu.final_state.provenance.post_relocation_digest);
  check_budget_edges(PSP_CPU_ALU_PRX, kAluId, 106273U, alu, 33489U);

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
  constexpr std::array<std::uint32_t, 32> kCpuBranchTerminalGprs = {
      0U, 0U, 0U, 0U, 0x0881bbe8U, 2U, 0U, 0U,
      0U, 0x0880446cU, 0x088045e8U, 0U, 0U, 0U, 0U, 0U,
      0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U,
      0U, 0U, 0U, 0U, 0U, 0x09fff000U, 0U, kSentinel,
  };
  constexpr std::array<pcorpus::OutputBoundaryReceipt, 9>
      kCpuBranchOutputReceipts = {{
          {0U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x08804398U, 27U},
          {1U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x08804404U, 54U},
          {2U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x08804448U, 69U},
          {3U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x0880448cU, 84U},
          {4U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x088044d4U, 99U},
          {5U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x0880453cU, 125U},
          {6U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x08804580U, 139U},
          {7U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x088045e8U, 165U},
          {8U, pcorpus::OutputBoundaryKind::Format, 0x08808028U,
           0x0880462cU, 179U},
      }};
  // Pin the complete Main CPU frontier.  Do not reduce this to the GPRs
  // consumed by cpu_branch: the corpus terminal witness includes every
  // architectural field compared by same_cpu_state(), while its memory
  // witness remains a local DEV_ORACLE observation rather than PSP hardware
  // truth.
  pcpu::CpuState expected_cpu_branch_terminal(pcpu::CoreId::Main);
  expected_cpu_branch_terminal.core = pcpu::CoreId::Main;
  expected_cpu_branch_terminal.gpr = kCpuBranchTerminalGprs;
  expected_cpu_branch_terminal.hi = 0U;
  expected_cpu_branch_terminal.lo = 0U;
  expected_cpu_branch_terminal.pc = kSentinel;
  expected_cpu_branch_terminal.next_pc = kSentinel + 4U;
  expected_cpu_branch_terminal.in_delay_slot = false;
  expected_cpu_branch_terminal.delay_slot_owner_pc = 0U;
  expected_cpu_branch_terminal.ll_valid = false;
  expected_cpu_branch_terminal.ll_address = 0U;
  expected_cpu_branch_terminal.interrupt_control_valid = true;
  expected_cpu_branch_terminal.interrupt_control_enabled = true;
  expected_cpu_branch_terminal.cop0 = {
      0x20000000U, 0U, pcpu::Cop0StatusProfile::Unsupported,
      pcpu::Cop0InterruptLatchProfile::Unsupported,
      0U, 0U, 0U, 0U, 0U,
  };
  expected_cpu_branch_terminal.cop1 = {};
  expected_cpu_branch_terminal.cop1.fcr31 = 0x00000e00U;
  expected_cpu_branch_terminal.vfpu = {};
  expected_cpu_branch_terminal.pending_exception = false;
  expected_cpu_branch_terminal.retired_cycles = 191U;
  expected_cpu_branch_terminal.next_event_deadline =
      std::numeric_limits<std::uint64_t>::max();
  expected_cpu_branch_terminal.runnable = true;
  expected_cpu_branch_terminal.fault = {};
  expected_cpu_branch_terminal.provenance = {
      kBranchId,
      ".text",
      "hash-pinned test-main",
      "sha256:relocated-image-v1:2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35",
      "PrxImage+MemoryAdapter",
      1U,
  };
  check(branch.canonical_memory_digest ==
                "cf4197baad69f511af0d23643d808a8f56cf660ab3a1b5a7427d6304fa8f111b" &&
            pcpu::same_cpu_state(branch.final_state,
                                 expected_cpu_branch_terminal) &&
            branch.output_receipts.size() == kCpuBranchOutputReceipts.size() &&
            std::equal(branch.output_receipts.begin(),
                       branch.output_receipts.end(),
                       kCpuBranchOutputReceipts.begin(),
                       [](const auto& actual, const auto& expected) {
                         return actual.ordinal == expected.ordinal &&
                                actual.kind == expected.kind &&
                                actual.pc == expected.pc &&
                                actual.return_pc == expected.return_pc &&
                                actual.cycle == expected.cycle;
                       }),
        "cpu_branch complete terminal CPU/cache witness or ordered output receipt changed");
  check_budget_edges(PSP_CPU_BRANCH_PRX, kBranchId, 191U, branch);

  const auto branch2_expected = read_file(PSP_CPU_BRANCH2_EXPECTED);
  check(branch2_expected.size() == 16459U &&
            digest(branch2_expected) ==
                "beb98627ec48e2123a4cfe75e8e982019190a4b1b59e23a403eac78f46b5302d",
        "cpu_branch2 expected-output artifact identity changed");
  const auto branch2 =
      pcorpus::run_registered(PSP_CPU_BRANCH2_PRX, kBranch2Id, 25069U, 16459U);
  check_completion_frontier(branch2, 25069U, 1460U);
  check(branch2.transcript == branch2_expected &&
            digest(branch2.transcript) ==
                "beb98627ec48e2123a4cfe75e8e982019190a4b1b59e23a403eac78f46b5302d",
        "cpu_branch2 transcript did not match its byte-exact oracle");
  check(branch2.final_state.provenance.post_relocation_digest ==
            "sha256:relocated-image-v1:323880508c252d146cb3d3a2d02c4f3249751af673da553f169f4676af0e16d1",
        "cpu_branch2 relocated digest: " +
            branch2.final_state.provenance.post_relocation_digest);
  check_budget_edges(PSP_CPU_BRANCH2_PRX, kBranch2Id, 25069U, branch2, 16459U);

  // fpu.prx: the fifth registered fixture. Its transcript is byte-exact only
  // once the GenericTokens stack-spill lane is honored (see
  // resolve_generic_token_slot in corpus_runner.cpp) -- the mul.s rounding
  // format's fourth argument (a promoted double) is read from the caller's
  // own stack at sp+0/sp+4, never from $t4/$t5, matching the measured
  // testRoundingMul callsite disassembly.
  const auto fpu_expected = read_file(PSP_FPU_EXPECTED);
  check(fpu_expected.size() == 62630U &&
            digest(fpu_expected) ==
                "a6bf14fb2a1bdedf4d3ed6adf7674074f26b8618ba45fe0a022acc432b207cf9",
        "fpu expected-output artifact identity changed");
  const auto fpu =
      pcorpus::run_registered(PSP_FPU_PRX, kFpuId, 921845U, 62630U);
  // output_calls counts every semihost boundary hit (format + putchar +
  // puts), not just formatted-printf calls: 3312 GenericTokens format calls,
  // 362 puts() calls (folded no-conversion printf literals), and 1 direct
  // putchar() call (fpu.c's lone bare `printf("\n")`, which folds to
  // putchar('\n') rather than puts("")).
  check_completion_frontier(fpu, 921845U, 3675U);
  check(fpu.transcript == fpu_expected &&
            digest(fpu.transcript) ==
                "a6bf14fb2a1bdedf4d3ed6adf7674074f26b8618ba45fe0a022acc432b207cf9",
        "fpu transcript did not match its byte-exact oracle");
  check(fpu.final_state.provenance.post_relocation_digest ==
            "sha256:relocated-image-v1:9a2bf8fd3c8063a07ce4d9cfdf91a8df6c4cfb5449a8010378c59c40c1acbd56",
        "fpu relocated digest: " +
            fpu.final_state.provenance.post_relocation_digest);
  check_budget_edges(PSP_FPU_PRX, kFpuId, 921845U, fpu, 62630U);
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
  const std::vector<std::uint32_t> expected_fourth_words = {
      0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U, 0x27bdfff0U,
  };
  const std::vector<std::uint32_t> expected_fifth_words = {
      0x0e2010eaU, 0x00000000U,
  };
  const std::vector<std::uint32_t> expected_sixth_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x3c080880U, 0x250843e4U, 0x0100f809U, 0x241f0002U,
  };
  const std::vector<std::uint32_t> expected_seventh_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb38U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  const std::vector<std::uint32_t> expected_eighth_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c090880U,
      0x25294428U, 0x01201009U, 0x00000000U,
  };
  const std::vector<std::uint32_t> expected_ninth_words = {
      0x00000000U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb50U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  const std::vector<std::uint32_t> expected_tenth_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c090880U,
      0x2529446cU, 0x01201009U, 0x24020001U,
  };
  const std::vector<std::uint32_t> expected_eleventh_words = {
      0x00000000U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb64U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  const std::vector<std::uint32_t> expected_twelfth_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c080880U,
      0x250844b4U, 0x01004009U, 0x00000000U,
  };
  const std::vector<std::uint32_t> expected_thirteenth_words = {
      0x24020002U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb80U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U,
  };
  const std::vector<std::uint32_t> expected_fourteenth_words = {
      0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U, 0x27bdfff0U,
  };
  const std::vector<std::uint32_t> expected_fifteenth_words = {
      0x0e201139U, 0x00000000U,
  };
  const std::vector<std::uint32_t> expected_sixteenth_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x2408ffffU, 0x05100004U, 0x241f0002U,
  };
  const std::vector<std::uint32_t> expected_seventeenth_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb9cU, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  const std::vector<std::uint32_t> expected_eighteenth_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x2408ffffU, 0x05120004U, 0x241f0002U,
  };
  const std::vector<std::uint32_t> expected_nineteenth_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bbb4U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U,
  };
  const std::vector<std::uint32_t> expected_twentieth_words = {
      0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U, 0x27bdfff0U,
  };
  const std::vector<std::uint32_t> expected_twenty_first_words = {
      0x0e201164U, 0x00000000U,
  };
  const std::vector<std::uint32_t> expected_twenty_second_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x24080000U, 0x05110004U, 0x241f0002U,
  };
  const std::vector<std::uint32_t> expected_twenty_third_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bbd0U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  const std::vector<std::uint32_t> expected_twenty_fourth_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x24080000U, 0x05130004U, 0x241f0002U,
  };
  const std::vector<std::uint32_t> expected_twenty_fifth_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bbe8U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U,
  };
  const std::vector<std::uint32_t> expected_twenty_sixth_words = {
      0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U, 0x27bdfff0U,
  };
  const std::vector<std::uint32_t> expected_twenty_seventh_words = {
      0x00001021U, 0x03c0e821U, 0x8fbf000cU, 0x8fbe0008U,
      0x27bd0010U, 0x03e00008U, 0x00000000U,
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
            prepared.fourth_begin_pc == 0x08804398U &&
            prepared.fourth_end_pc == 0x088043acU &&
            prepared.fourth_words == expected_fourth_words &&
            prepared.fifth_begin_pc == 0x0880465cU &&
            prepared.fifth_end_pc == 0x08804664U &&
            prepared.fifth_words == expected_fifth_words &&
            prepared.sixth_begin_pc == 0x088043a8U &&
            prepared.sixth_end_pc == 0x088043d8U &&
            prepared.sixth_words == expected_sixth_words &&
            prepared.seventh_begin_pc == 0x088043e4U &&
            prepared.seventh_end_pc == 0x08804404U &&
            prepared.seventh_words == expected_seventh_words &&
            prepared.eighth_begin_pc == 0x08804404U &&
            prepared.eighth_end_pc == 0x08804420U &&
            prepared.eighth_words == expected_eighth_words &&
            prepared.ninth_begin_pc == 0x08804428U &&
            prepared.ninth_end_pc == 0x08804448U &&
            prepared.ninth_words == expected_ninth_words &&
            prepared.tenth_begin_pc == 0x08804448U &&
            prepared.tenth_end_pc == 0x08804464U &&
            prepared.tenth_words == expected_tenth_words &&
            prepared.eleventh_begin_pc == 0x0880446cU &&
            prepared.eleventh_end_pc == 0x0880448cU &&
            prepared.eleventh_words == expected_eleventh_words &&
            prepared.twelfth_begin_pc == 0x0880448cU &&
            prepared.twelfth_end_pc == 0x088044a8U &&
            prepared.twelfth_words == expected_twelfth_words &&
            prepared.thirteenth_begin_pc == 0x088044b4U &&
            prepared.thirteenth_end_pc == 0x088044d4U &&
            prepared.thirteenth_words == expected_thirteenth_words &&
            prepared.fourteenth_begin_pc == 0x088044d4U &&
            prepared.fourteenth_end_pc == 0x088044e8U &&
            prepared.fourteenth_words == expected_fourteenth_words &&
            prepared.fifteenth_begin_pc == 0x08804664U &&
            prepared.fifteenth_end_pc == 0x0880466cU &&
            prepared.fifteenth_words == expected_fifteenth_words &&
            prepared.sixteenth_begin_pc == 0x088044e4U &&
            prepared.sixteenth_end_pc == 0x08804510U &&
            prepared.sixteenth_words == expected_sixteenth_words &&
            prepared.seventeenth_begin_pc == 0x0880451cU &&
            prepared.seventeenth_end_pc == 0x0880453cU &&
            prepared.seventeenth_words == expected_seventeenth_words &&
            prepared.eighteenth_begin_pc == 0x0880453cU &&
            prepared.eighteenth_end_pc == 0x08804554U &&
            prepared.eighteenth_words == expected_eighteenth_words &&
            prepared.nineteenth_begin_pc == 0x08804560U &&
            prepared.nineteenth_end_pc == 0x08804580U &&
            prepared.nineteenth_words == expected_nineteenth_words &&
            prepared.twentieth_begin_pc == 0x08804580U &&
            prepared.twentieth_end_pc == 0x08804594U &&
            prepared.twentieth_words == expected_twentieth_words &&
            prepared.twenty_first_begin_pc == 0x0880466cU &&
            prepared.twenty_first_end_pc == 0x08804674U &&
            prepared.twenty_first_words == expected_twenty_first_words &&
            prepared.twenty_second_begin_pc == 0x08804590U &&
            prepared.twenty_second_end_pc == 0x088045bcU &&
            prepared.twenty_second_words == expected_twenty_second_words &&
            prepared.twenty_third_begin_pc == 0x088045c8U &&
            prepared.twenty_third_end_pc == 0x088045e8U &&
            prepared.twenty_third_words == expected_twenty_third_words &&
            prepared.twenty_fourth_begin_pc == 0x088045e8U &&
            prepared.twenty_fourth_end_pc == 0x08804600U &&
            prepared.twenty_fourth_words == expected_twenty_fourth_words &&
            prepared.twenty_fifth_begin_pc == 0x0880460cU &&
            prepared.twenty_fifth_end_pc == 0x0880462cU &&
            prepared.twenty_fifth_words == expected_twenty_fifth_words &&
            prepared.twenty_sixth_begin_pc == 0x0880462cU &&
            prepared.twenty_sixth_end_pc == 0x08804640U &&
            prepared.twenty_sixth_words == expected_twenty_sixth_words &&
            prepared.twenty_seventh_begin_pc == 0x08804674U &&
            prepared.twenty_seventh_end_pc == 0x08804690U &&
            prepared.twenty_seventh_words == expected_twenty_seventh_words &&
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
  for (std::size_t index = 0U; index < expected_fourth_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.fourth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_fourth_words[index],
          "prepared cpu_branch memory differs from its fourth block");
  }
  for (std::size_t index = 0U; index < expected_fifth_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.fifth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_fifth_words[index],
          "prepared cpu_branch memory differs from its fifth block");
  }
  for (std::size_t index = 0U; index < expected_sixth_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.sixth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_sixth_words[index],
          "prepared cpu_branch memory differs from its sixth block");
  }
  for (std::size_t index = 0U; index < expected_seventh_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.seventh_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_seventh_words[index],
          "prepared cpu_branch memory differs from its seventh block");
  }
  for (std::size_t index = 0U; index < expected_eighth_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.eighth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_eighth_words[index],
          "prepared cpu_branch memory differs from its eighth block");
  }
  for (std::size_t index = 0U; index < expected_ninth_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.ninth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_ninth_words[index],
          "prepared cpu_branch memory differs from its ninth block");
  }
  for (std::size_t index = 0U; index < expected_tenth_words.size(); ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.tenth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_tenth_words[index],
          "prepared cpu_branch memory differs from its tenth block");
  }
  for (std::size_t index = 0U; index < expected_eleventh_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.eleventh_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_eleventh_words[index],
          "prepared cpu_branch memory differs from its eleventh block");
  }
  for (std::size_t index = 0U; index < expected_twelfth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twelfth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twelfth_words[index],
          "prepared cpu_branch memory differs from its twelfth block");
  }
  for (std::size_t index = 0U; index < expected_thirteenth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.thirteenth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_thirteenth_words[index],
          "prepared cpu_branch memory differs from its thirteenth block");
  }
  for (std::size_t index = 0U; index < expected_fourteenth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.fourteenth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_fourteenth_words[index],
          "prepared cpu_branch memory differs from its fourteenth block");
  }
  for (std::size_t index = 0U; index < expected_fifteenth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.fifteenth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_fifteenth_words[index],
          "prepared cpu_branch memory differs from its fifteenth block");
  }
  for (std::size_t index = 0U; index < expected_sixteenth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.sixteenth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_sixteenth_words[index],
          "prepared cpu_branch memory differs from its sixteenth block");
  }
  for (std::size_t index = 0U; index < expected_seventeenth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.seventeenth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_seventeenth_words[index],
          "prepared cpu_branch memory differs from its seventeenth block");
  }
  for (std::size_t index = 0U; index < expected_eighteenth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.eighteenth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_eighteenth_words[index],
          "prepared cpu_branch memory differs from its eighteenth block");
  }
  for (std::size_t index = 0U; index < expected_nineteenth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.nineteenth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_nineteenth_words[index],
          "prepared cpu_branch memory differs from its nineteenth block");
  }
  for (std::size_t index = 0U; index < expected_twentieth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twentieth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twentieth_words[index],
          "prepared cpu_branch memory differs from its twentieth block");
  }
  for (std::size_t index = 0U; index < expected_twenty_first_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twenty_first_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twenty_first_words[index],
          "prepared cpu_branch memory differs from its twenty-first block");
  }
  for (std::size_t index = 0U; index < expected_twenty_second_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twenty_second_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twenty_second_words[index],
          "prepared cpu_branch memory differs from its twenty-second block");
  }
  for (std::size_t index = 0U; index < expected_twenty_third_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twenty_third_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twenty_third_words[index],
          "prepared cpu_branch memory differs from its twenty-third block");
  }
  for (std::size_t index = 0U; index < expected_twenty_fourth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twenty_fourth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twenty_fourth_words[index],
          "prepared cpu_branch memory differs from its twenty-fourth block");
  }
  for (std::size_t index = 0U; index < expected_twenty_fifth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twenty_fifth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twenty_fifth_words[index],
          "prepared cpu_branch memory differs from its twenty-fifth block");
  }
  for (std::size_t index = 0U; index < expected_twenty_sixth_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twenty_sixth_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twenty_sixth_words[index],
          "prepared cpu_branch memory differs from its twenty-sixth block");
  }
  for (std::size_t index = 0U; index < expected_twenty_seventh_words.size();
       ++index) {
    pcpu::MemoryFault fault;
    std::uint32_t actual = 0U;
    check(prepared.memory->fetch_u32(
              prepared.main,
              prepared.twenty_seventh_begin_pc +
                  static_cast<std::uint32_t>(index * 4U),
              actual, fault) &&
              actual == expected_twenty_seventh_words[index],
          "prepared cpu_branch memory differs from its twenty-seventh block");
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
            rejected.third_words.empty() && rejected.fourth_begin_pc == 0U &&
            rejected.fourth_end_pc == 0U && rejected.fourth_words.empty() &&
            rejected.fifth_begin_pc == 0U &&
            rejected.fifth_end_pc == 0U && rejected.fifth_words.empty() &&
            rejected.sixth_begin_pc == 0U &&
            rejected.sixth_end_pc == 0U && rejected.sixth_words.empty() &&
            rejected.seventh_begin_pc == 0U &&
            rejected.seventh_end_pc == 0U && rejected.seventh_words.empty() &&
            rejected.eighth_begin_pc == 0U &&
            rejected.eighth_end_pc == 0U && rejected.eighth_words.empty() &&
            rejected.ninth_begin_pc == 0U &&
            rejected.ninth_end_pc == 0U && rejected.ninth_words.empty() &&
            rejected.tenth_begin_pc == 0U &&
            rejected.tenth_end_pc == 0U && rejected.tenth_words.empty() &&
            rejected.eleventh_begin_pc == 0U &&
            rejected.eleventh_end_pc == 0U &&
            rejected.eleventh_words.empty() &&
            rejected.twelfth_begin_pc == 0U &&
            rejected.twelfth_end_pc == 0U &&
            rejected.twelfth_words.empty() &&
            rejected.thirteenth_begin_pc == 0U &&
            rejected.thirteenth_end_pc == 0U &&
            rejected.thirteenth_words.empty() &&
            rejected.fourteenth_begin_pc == 0U &&
            rejected.fourteenth_end_pc == 0U &&
            rejected.fourteenth_words.empty() &&
            rejected.fifteenth_begin_pc == 0U &&
            rejected.fifteenth_end_pc == 0U &&
            rejected.fifteenth_words.empty() &&
            rejected.sixteenth_begin_pc == 0U &&
            rejected.sixteenth_end_pc == 0U &&
            rejected.sixteenth_words.empty() &&
            rejected.seventeenth_begin_pc == 0U &&
            rejected.seventeenth_end_pc == 0U &&
            rejected.seventeenth_words.empty() &&
            rejected.eighteenth_begin_pc == 0U &&
            rejected.eighteenth_end_pc == 0U &&
            rejected.eighteenth_words.empty() &&
            rejected.nineteenth_begin_pc == 0U &&
            rejected.nineteenth_end_pc == 0U &&
            rejected.nineteenth_words.empty() &&
            rejected.twentieth_begin_pc == 0U &&
            rejected.twentieth_end_pc == 0U &&
            rejected.twentieth_words.empty() &&
            rejected.twenty_first_begin_pc == 0U &&
            rejected.twenty_first_end_pc == 0U &&
            rejected.twenty_first_words.empty() &&
            rejected.twenty_second_begin_pc == 0U &&
            rejected.twenty_second_end_pc == 0U &&
            rejected.twenty_second_words.empty() &&
            rejected.twenty_third_begin_pc == 0U &&
            rejected.twenty_third_end_pc == 0U &&
            rejected.twenty_third_words.empty() &&
            rejected.twenty_fourth_begin_pc == 0U &&
            rejected.twenty_fourth_end_pc == 0U &&
            rejected.twenty_fourth_words.empty() &&
            rejected.twenty_fifth_begin_pc == 0U &&
            rejected.twenty_fifth_end_pc == 0U &&
            rejected.twenty_fifth_words.empty() &&
            rejected.twenty_sixth_begin_pc == 0U &&
            rejected.twenty_sixth_end_pc == 0U &&
            rejected.twenty_sixth_words.empty() &&
            rejected.twenty_seventh_begin_pc == 0U &&
            rejected.twenty_seventh_end_pc == 0U &&
            rejected.twenty_seventh_words.empty() &&
            rejected.memory == nullptr,
        "mutated cpu_branch artifact escaped fixed preparation identity");
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_first_output() {
  auto prepared =
      pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
  check(prepared.ready(), "cpu_branch output preparation failed: " +
                              prepared.detail);
  const pcpu::Interpreter interpreter;
  const pcpu::InstructionTiming timing;
  pcpu::CooperativeScheduler scheduler;
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch first-output boundary was not exposed");
  const auto summary = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory, interpreter, 28U,
      timing, nullptr, boundary);
  check(summary.reason == pcpu::StopReason::InstructionBoundary &&
            summary.instructions == 27U && summary.cycle == 27U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            prepared.main.read_gpr(4U) == 0x0881bb20U &&
            prepared.main.read_gpr(5U) == 2U &&
            prepared.main.read_gpr(31U) == 0x08804398U,
        "interpreter did not reach the exact first cpu_branch output");
  return prepared;
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_second_output() {
  auto prepared =
      pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
  check(prepared.ready(), "cpu_branch second-output preparation failed: " +
                              prepared.detail);
  pcpu::CooperativeScheduler scheduler;
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch output boundary was not exposed");
  const auto first = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 28U, pcpu::InstructionTiming{}, nullptr, boundary);
  const auto first_service =
      pcorpus::service_cpu_branch_first_output(prepared);
  const auto second = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 28U, pcpu::InstructionTiming{}, nullptr, boundary);
  check(first.reason == pcpu::StopReason::InstructionBoundary &&
            first.instructions == 27U && first_service.serviced() &&
            second.reason == pcpu::StopReason::InstructionBoundary &&
            second.instructions == 27U && second.cycle == 54U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            prepared.main.read_gpr(4U) == 0x0881bb38U &&
            prepared.main.read_gpr(5U) == 2U &&
            prepared.main.read_gpr(31U) == 0x08804404U,
        "interpreter did not reach the exact second cpu_branch output");
  return prepared;
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_third_output() {
  auto prepared = prepared_at_second_output();
  const auto second_service =
      pcorpus::service_cpu_branch_second_output(prepared);
  check(second_service.serviced(),
        "cpu_branch third-output setup could not service output two");
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch third-output boundary was not exposed");
  pcpu::CooperativeScheduler scheduler;
  const auto summary = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 16U, pcpu::InstructionTiming{}, nullptr, boundary);
  check(summary.reason == pcpu::StopReason::InstructionBoundary &&
            summary.instructions == 15U && summary.cycle == 69U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            prepared.main.read_gpr(4U) == 0x0881bb50U &&
            prepared.main.read_gpr(5U) == 0x08804420U &&
            prepared.main.read_gpr(31U) == 0x08804448U,
        "interpreter did not reach the exact third cpu_branch output");
  return prepared;
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_fourth_output() {
  auto prepared = prepared_at_third_output();
  const auto third_service =
      pcorpus::service_cpu_branch_third_output(prepared);
  check(third_service.serviced(),
        "cpu_branch fourth-output setup could not service output three");
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch fourth-output boundary was not exposed");
  pcpu::CooperativeScheduler scheduler;
  const auto summary = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 16U, pcpu::InstructionTiming{}, nullptr, boundary);
  check(summary.reason == pcpu::StopReason::InstructionBoundary &&
            summary.instructions == 15U && summary.cycle == 84U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            prepared.main.read_gpr(2U) == 0xffffffffU &&
            prepared.main.read_gpr(4U) == 0x0881bb64U &&
            prepared.main.read_gpr(5U) == 1U &&
            prepared.main.read_gpr(9U) == 0x0880446cU &&
            prepared.main.read_gpr(10U) == 0x08804448U &&
            prepared.main.read_gpr(31U) == 0x0880448cU,
        "interpreter did not reach the exact fourth cpu_branch output");
  return prepared;
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_fifth_output() {
  auto prepared = prepared_at_fourth_output();
  const auto fourth_service =
      pcorpus::service_cpu_branch_fourth_output(prepared);
  check(fourth_service.serviced(),
        "cpu_branch fifth-output setup could not service output four");
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch fifth-output boundary was not exposed");
  pcpu::CooperativeScheduler scheduler;
  const auto summary = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 16U, pcpu::InstructionTiming{}, nullptr, boundary);
  check(summary.reason == pcpu::StopReason::InstructionBoundary &&
            summary.instructions == 15U && summary.cycle == 99U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            prepared.main.read_gpr(2U) == 0x08820000U &&
            prepared.main.read_gpr(4U) == 0x0881bb80U &&
            prepared.main.read_gpr(5U) == 2U &&
            prepared.main.read_gpr(8U) == 0x088044a8U &&
            prepared.main.read_gpr(10U) == 0x0880448cU &&
            prepared.main.read_gpr(29U) == 0x09ffefd0U &&
            prepared.main.read_gpr(30U) == 0x09ffefd0U &&
            prepared.main.read_gpr(31U) == 0x088044d4U,
        "interpreter did not reach the exact fifth cpu_branch output");
  return prepared;
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_sixth_output() {
  auto prepared = prepared_at_fifth_output();
  const auto fifth_service =
      pcorpus::service_cpu_branch_fifth_output(prepared);
  check(fifth_service.serviced(),
        "cpu_branch sixth-output setup could not service output five");
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch sixth-output boundary was not exposed");
  pcpu::CooperativeScheduler scheduler;
  const auto summary = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 27U, pcpu::InstructionTiming{}, nullptr, boundary);
  check(summary.reason == pcpu::StopReason::InstructionBoundary &&
            summary.instructions == 26U && summary.cycle == 125U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            !prepared.main.in_delay_slot &&
            prepared.main.delay_slot_owner_pc == 0U &&
            prepared.main.read_gpr(2U) == 0xffffffffU &&
            prepared.main.read_gpr(4U) == 0x0881bb9cU &&
            prepared.main.read_gpr(5U) == 2U &&
            prepared.main.read_gpr(8U) == 0xffffffffU &&
            prepared.main.read_gpr(10U) == 0x0880466cU &&
            prepared.main.read_gpr(29U) == 0x09ffefc0U &&
            prepared.main.read_gpr(30U) == 0x09ffefc0U &&
            prepared.main.read_gpr(31U) == 0x0880453cU,
        "interpreter did not reach the exact sixth cpu_branch output");
  return prepared;
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_seventh_output() {
  auto prepared = prepared_at_sixth_output();
  const auto sixth_service =
      pcorpus::service_cpu_branch_sixth_output(prepared);
  check(sixth_service.serviced(),
        "cpu_branch seventh-output setup could not service output six");
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch seventh-output boundary was not exposed");
  pcpu::CooperativeScheduler scheduler;
  const auto summary = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 15U, pcpu::InstructionTiming{}, nullptr, boundary);
  check(summary.reason == pcpu::StopReason::InstructionBoundary &&
            summary.instructions == 14U && summary.cycle == 139U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            !prepared.main.in_delay_slot &&
            prepared.main.delay_slot_owner_pc == 0U &&
            prepared.main.read_gpr(2U) == 0x08820000U &&
            prepared.main.read_gpr(4U) == 0x0881bbb4U &&
            prepared.main.read_gpr(5U) == 2U &&
            prepared.main.read_gpr(8U) == 0xffffffffU &&
            prepared.main.read_gpr(10U) == 0x0880453cU &&
            prepared.main.read_gpr(29U) == 0x09ffefc0U &&
            prepared.main.read_gpr(30U) == 0x09ffefc0U &&
            prepared.main.read_gpr(31U) == 0x08804580U,
        "interpreter did not reach the exact seventh cpu_branch output");
  return prepared;
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_eighth_output() {
  auto prepared = prepared_at_seventh_output();
  const auto seventh_service =
      pcorpus::service_cpu_branch_seventh_output(prepared);
  check(seventh_service.serviced(),
        "cpu_branch eighth-output setup could not service output seven");
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch eighth-output boundary was not exposed");
  pcpu::CooperativeScheduler scheduler;
  const auto summary = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 27U, pcpu::InstructionTiming{}, nullptr, boundary);
  check(summary.reason == pcpu::StopReason::InstructionBoundary &&
            summary.instructions == 26U && summary.cycle == 165U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            !prepared.main.in_delay_slot &&
            prepared.main.delay_slot_owner_pc == 0U &&
            prepared.main.read_gpr(2U) == 0xffffffffU &&
            prepared.main.read_gpr(4U) == 0x0881bbd0U &&
            prepared.main.read_gpr(5U) == 2U &&
            prepared.main.read_gpr(8U) == 0U &&
            prepared.main.read_gpr(10U) == 0x08804674U &&
            prepared.main.read_gpr(29U) == 0x09ffefb0U &&
            prepared.main.read_gpr(30U) == 0x09ffefb0U &&
            prepared.main.read_gpr(31U) == 0x088045e8U,
        "interpreter did not reach the exact eighth cpu_branch output");
  return prepared;
}

pcorpus::PreparedCpuBranchFirstBlock prepared_at_ninth_output() {
  auto prepared = prepared_at_eighth_output();
  const auto eighth_service =
      pcorpus::service_cpu_branch_eighth_output(prepared);
  check(eighth_service.serviced(),
        "cpu_branch ninth-output setup could not service output eight");
  auto* boundary =
      pcorpus::cpu_branch_first_output_boundary(prepared);
  check(boundary != nullptr,
        "sealed cpu_branch ninth-output boundary was not exposed");
  pcpu::CooperativeScheduler scheduler;
  const auto summary = scheduler.run(
      prepared.main, prepared.media_engine, *prepared.memory,
      pcpu::Interpreter{}, 15U, pcpu::InstructionTiming{}, nullptr, boundary);
  check(summary.reason == pcpu::StopReason::InstructionBoundary &&
            summary.instructions == 14U && summary.cycle == 179U &&
            prepared.main.pc == 0x08808028U &&
            prepared.main.next_pc == 0x0880802cU &&
            !prepared.main.in_delay_slot &&
            prepared.main.delay_slot_owner_pc == 0U &&
            prepared.main.read_gpr(2U) == 0x08820000U &&
            prepared.main.read_gpr(4U) == 0x0881bbe8U &&
            prepared.main.read_gpr(5U) == 2U &&
            prepared.main.read_gpr(8U) == 0U &&
            prepared.main.read_gpr(10U) == 0x088045e8U &&
            prepared.main.read_gpr(29U) == 0x09ffefb0U &&
            prepared.main.read_gpr(30U) == 0x09ffefb0U &&
            prepared.main.read_gpr(31U) == 0x0880462cU,
        "interpreter did not reach the exact ninth cpu_branch output");
  return prepared;
}

void test_cpu_branch_first_output_service() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    check(pcorpus::cpu_branch_first_output_boundary(empty) == nullptr,
          "unready preparation exposed a cpu_branch output boundary");
    const auto result =
        pcorpus::service_cpu_branch_first_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.output_calls == 0U &&
              result.transcript.empty(),
          "unready cpu_branch output service was accepted");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    check(prepared.ready(), prepared.detail);
    const auto state_before = prepared.main;
    const auto result =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(result.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              pcpu::same_cpu_state(prepared.main, state_before) &&
              result.transcript.empty(),
          "cpu_branch output was serviced before its boundary was observed");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    check(prepared.ready(), prepared.detail);
    const pcpu::Interpreter interpreter;
    const pcpu::InstructionTiming timing;
    pcpu::CooperativeScheduler scheduler;
    const auto summary = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory, interpreter,
        27U, timing);
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(summary.instructions == 27U && boundary != nullptr &&
              boundary->stop_before(pcpu::CoreId::Main, prepared.main),
          "direct boundary receipt rejection setup failed");
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              rejected.transcript.empty() &&
              pcpu::same_cpu_state(prepared.main, before),
          "direct boundary invocation forged an output observation receipt");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    check(prepared.ready(), prepared.detail);
    auto* retained_boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    auto moved = std::move(prepared);
    check(retained_boundary != nullptr &&
              retained_boundary ==
                  pcorpus::cpu_branch_first_output_boundary(moved),
          "moving prepared cpu_branch state changed its sealed boundary");
    const pcpu::Interpreter interpreter;
    const pcpu::InstructionTiming timing;
    pcpu::CooperativeScheduler scheduler;
    const auto summary = scheduler.run(
        moved.main, moved.media_engine, *moved.memory, interpreter, 28U,
        timing, nullptr, retained_boundary);
    check(summary.reason == pcpu::StopReason::InstructionBoundary &&
              summary.instructions == 27U,
          "retained cpu_branch boundary failed after prepared-state move");
    const auto before = moved.main;
    const auto serviced =
        pcorpus::service_cpu_branch_first_output(moved);
    auto expected = before;
    expected.write_gpr(2U, 24U);
    expected.pc = 0x08804398U;
    expected.next_pc = 0x0880439cU;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript ==
                  "jal: ra order: 00000002\n" &&
              serviced.transcript.size() == 24U &&
              pcpu::same_cpu_state(moved.main, expected),
          "fixed cpu_branch first output was not serviced exactly: " +
              serviced.detail);
    const auto after = moved.main;
    const auto duplicate =
        pcorpus::service_cpu_branch_first_output(moved);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.output_calls == 0U && duplicate.transcript.empty() &&
              pcpu::same_cpu_state(moved.main, after),
          "cpu_branch first output was serviced more than once");
  }
}

void test_cpu_branch_second_output_service() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    const auto result =
        pcorpus::service_cpu_branch_second_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.transcript.empty(),
          "unready second cpu_branch output service was accepted");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    check(prepared.ready(), prepared.detail);
    const auto before = prepared.main;
    const auto result =
        pcorpus::service_cpu_branch_second_output(prepared);
    check(result.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              pcpu::same_cpu_state(prepared.main, before),
          "second output was serviced before the first output");
  }
  {
    auto prepared = prepared_at_first_output();
    const auto wrong =
        pcorpus::service_cpu_branch_second_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong second service reused the first-output observation receipt");
  }
  {
    auto prepared = prepared_at_second_output();
    const auto before = prepared.main;
    const auto serviced =
        pcorpus::service_cpu_branch_second_output(prepared);
    auto expected = before;
    expected.write_gpr(2U, 25U);
    expected.pc = 0x08804404U;
    expected.next_pc = 0x08804408U;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript == "jalr: ra order: 00000002\n" &&
              serviced.transcript.size() == 25U &&
              pcpu::same_cpu_state(prepared.main, expected),
          "fixed cpu_branch second output was not serviced exactly: " +
              serviced.detail);
    const auto duplicate =
        pcorpus::service_cpu_branch_second_output(prepared);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.transcript.empty(),
          "cpu_branch second output was serviced more than once");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    check(prepared.ready(), prepared.detail);
    pcpu::CooperativeScheduler scheduler;
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    const auto first = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 28U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    const auto first_service =
        pcorpus::service_cpu_branch_first_output(prepared);
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 27U, pcpu::InstructionTiming{});
    check(first.reason == pcpu::StopReason::InstructionBoundary &&
              first_service.serviced() && landed.instructions == 27U &&
              boundary != nullptr &&
              boundary->stop_before(pcpu::CoreId::Main, prepared.main),
          "direct second-boundary receipt rejection setup failed");
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_second_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              pcpu::same_cpu_state(prepared.main, before),
          "direct second-boundary predicate forged an observation receipt");
  }
  {
    auto prepared = prepared_at_second_output();
    const auto exact = prepared.main;
    prepared.main.next_pc += 4U;
    const auto drifted =
        pcorpus::service_cpu_branch_second_output(prepared);
    prepared.main = exact;
    const auto reused =
        pcorpus::service_cpu_branch_second_output(prepared);
    check(drifted.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "rejected second-output state drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_second_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kOutput = 0x08808028U;
    check(prepared.memory->cpu_write(prepared.main, kOutput, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  psprecomp::memory::CacheOperation::DataWritebackInvalidate,
                  kOutput, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  psprecomp::memory::CacheOperation::InstructionInvalidate,
                  kOutput, 4U, fault),
          "could not expose second-output live-code mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_second_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_second_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::
                      LiveFingerprintMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "second-output fingerprint rejection left a reusable receipt");
  }
}

void test_cpu_branch_third_output_service() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    const auto result =
        pcorpus::service_cpu_branch_third_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.transcript.empty(),
          "unready third cpu_branch output service was accepted");
  }
  {
    auto prepared = prepared_at_second_output();
    const auto wrong =
        pcorpus::service_cpu_branch_third_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_second_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "premature third service reused the second-output receipt");
  }
  {
    auto prepared = prepared_at_third_output();
    const auto before = prepared.main;
    const auto serviced =
        pcorpus::service_cpu_branch_third_output(prepared);
    auto expected = before;
    expected.write_gpr(2U, 23U);
    expected.pc = 0x08804448U;
    expected.next_pc = 0x0880444cU;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript == "jalr: non-ra: 08804420\n" &&
              serviced.transcript.size() == 23U &&
              pcpu::same_cpu_state(prepared.main, expected),
          "fixed cpu_branch third output was not serviced exactly: " +
              serviced.detail);
    const auto duplicate =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.transcript.empty(),
          "cpu_branch third output was serviced more than once");
  }
  {
    auto prepared = prepared_at_second_output();
    const auto second_service =
        pcorpus::service_cpu_branch_second_output(prepared);
    check(second_service.serviced(),
          "direct third-boundary setup could not service output two");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 15U, pcpu::InstructionTiming{});
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(landed.instructions == 15U && boundary != nullptr &&
              boundary->stop_before(pcpu::CoreId::Main, prepared.main),
          "direct third-boundary receipt rejection setup failed");
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              pcpu::same_cpu_state(prepared.main, before),
          "direct third-boundary predicate forged an observation receipt");
  }
  {
    auto prepared = prepared_at_third_output();
    const auto exact = prepared.main;
    prepared.main.next_pc += 4U;
    const auto drifted =
        pcorpus::service_cpu_branch_third_output(prepared);
    prepared.main = exact;
    const auto reused =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(drifted.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "rejected third-output state drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_third_output();
    const auto wrong =
        pcorpus::service_cpu_branch_second_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong earlier service reused the third-output receipt");
  }
  {
    auto prepared = prepared_at_third_output();
    const auto wrong =
        pcorpus::service_cpu_branch_first_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong first service reused the third-output receipt");
  }
  {
    auto prepared = prepared_at_third_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kOutput = 0x08808028U;
    check(prepared.memory->cpu_write(prepared.main, kOutput, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main, pmemory::CacheOperation::DataWritebackInvalidate,
                  kOutput, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main, pmemory::CacheOperation::InstructionInvalidate,
                  kOutput, 4U, fault),
          "could not expose third-output live-code mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_third_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::
                      LiveFingerprintMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "third-output fingerprint rejection left a reusable receipt");
  }
  {
    auto prepared = prepared_at_third_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kThirdFormat = 0x0881bb50U;
    check(prepared.memory->cpu_write(prepared.main, kThirdFormat, 0U, 4U,
                                     fault) &&
              prepared.memory->cache_operation(
                  prepared.main, pmemory::CacheOperation::DataWritebackInvalidate,
                  kThirdFormat, 4U, fault),
          "could not expose third-output live-format mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_third_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "third-output format rejection left a reusable receipt");
  }
}

void test_cpu_branch_fourth_output_service() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    const auto result =
        pcorpus::service_cpu_branch_fourth_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.transcript.empty(),
          "unready fourth cpu_branch output service was accepted");
  }
  {
    auto prepared = prepared_at_third_output();
    const auto wrong =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "premature fourth service reused the third-output receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto before = prepared.main;
    const auto serviced =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    auto expected = before;
    expected.write_gpr(2U, 29U);
    expected.pc = 0x0880448cU;
    expected.next_pc = 0x08804490U;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript ==
                  "jalr: non-ra order: 00000001\n" &&
              serviced.transcript.size() == 29U &&
              pcpu::same_cpu_state(prepared.main, expected),
          "fixed cpu_branch fourth output was not serviced exactly: " +
              serviced.detail);
    const auto duplicate =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.transcript.empty(),
          "cpu_branch fourth output was serviced more than once");
  }
  {
    auto prepared = prepared_at_third_output();
    const auto third_service =
        pcorpus::service_cpu_branch_third_output(prepared);
    check(third_service.serviced(),
          "direct fourth-boundary setup could not service output three");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 15U, pcpu::InstructionTiming{});
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(landed.instructions == 15U && landed.cycle == 84U &&
              boundary != nullptr &&
              boundary->stop_before(pcpu::CoreId::Main, prepared.main),
          "direct fourth-boundary receipt rejection setup failed");
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              pcpu::same_cpu_state(prepared.main, before),
          "direct fourth-boundary predicate forged an observation receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto exact = prepared.main;
    prepared.main.next_pc += 4U;
    const auto drifted =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    prepared.main = exact;
    const auto reused =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(drifted.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "rejected fourth-output state drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_third_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong third service reused the fourth-output receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_second_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong second service reused the fourth-output receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_first_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong first service reused the fourth-output receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto provenance = prepared.main.provenance;
    prepared.main.provenance.edge = "drifted fourth-output edge";
    const auto rejected =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    prepared.main.provenance = provenance;
    const auto reused =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fourth-output identity drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kOutput = 0x08808028U;
    check(prepared.memory->cpu_write(prepared.main, kOutput, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, kOutput,
                  4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate, kOutput,
                  4U, fault),
          "could not expose fourth-output live-code mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::
                      LiveFingerprintMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fourth-output fingerprint rejection left a reusable receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kFourthFormat = 0x0881bb64U;
    check(prepared.memory->cpu_write(prepared.main, kFourthFormat, 0U, 4U,
                                     fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate,
                  kFourthFormat, 4U, fault),
          "could not expose fourth-output live-format mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fourth-output format rejection left a reusable receipt");
  }
}

void test_cpu_branch_fifth_output_service() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    const auto result =
        pcorpus::service_cpu_branch_fifth_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.transcript.empty(),
          "unready fifth cpu_branch output service was accepted");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "premature fifth service reused the fourth-output receipt");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto before = prepared.main;
    const auto serviced =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    auto expected = before;
    expected.write_gpr(2U, 28U);
    expected.pc = 0x088044d4U;
    expected.next_pc = 0x088044d8U;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript ==
                  "jalr: rs/rd match: 00000002\n" &&
              serviced.transcript.size() == 28U &&
              pcpu::same_cpu_state(prepared.main, expected),
          "fixed cpu_branch fifth output was not serviced exactly: " +
              serviced.detail);
    const auto duplicate =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.transcript.empty(),
          "cpu_branch fifth output was serviced more than once");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto fourth_service =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(fourth_service.serviced(),
          "direct fifth-boundary setup could not service output four");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 15U, pcpu::InstructionTiming{});
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(landed.instructions == 15U && landed.cycle == 99U &&
              boundary != nullptr &&
              boundary->stop_before(pcpu::CoreId::Main, prepared.main),
          "direct fifth-boundary receipt rejection setup failed");
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              pcpu::same_cpu_state(prepared.main, before),
          "direct fifth-boundary predicate forged an observation receipt");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto exact = prepared.main;
    prepared.main.next_pc += 4U;
    const auto drifted =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    prepared.main = exact;
    const auto reused =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(drifted.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "rejected fifth-output state drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto fourth_service =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(fourth_service.serviced(),
          "wrong-argument fifth-boundary setup could not service output four");
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(boundary != nullptr,
          "wrong-argument fifth-boundary authority was not exposed");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 15U, pcpu::InstructionTiming{});
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 15U && landed.cycle == 99U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU &&
              prepared.main.read_gpr(5U) == 2U,
          "wrong-argument fifth-boundary landing was not exact");
    prepared.main.write_gpr(5U, 3U);
    const auto observed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    check(observed.reason == pcpu::StopReason::InstructionBoundary &&
              observed.instructions == 0U && observed.cycle == 99U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU &&
              prepared.main.read_gpr(5U) == 3U,
          "wrong-argument fifth-boundary observation was not exact");
    const auto rejected =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              rejected.transcript.empty() &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fresh wrong-argument fifth output was accepted or reusable");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong fourth service reused the fifth-output receipt");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_third_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong third service reused the fifth-output receipt");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_second_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong second service reused the fifth-output receipt");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_first_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong first service reused the fifth-output receipt");
  }
  {
    auto prepared = prepared_at_fourth_output();
    const auto fourth_service =
        pcorpus::service_cpu_branch_fourth_output(prepared);
    check(fourth_service.serviced(),
          "identity-drift fifth-boundary setup could not service output four");
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(boundary != nullptr,
          "identity-drift fifth-boundary authority was not exposed");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 15U, pcpu::InstructionTiming{});
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 15U && landed.cycle == 99U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU,
          "identity-drift fifth-boundary landing was not exact");
    const auto provenance = prepared.main.provenance;
    prepared.main.provenance.edge = "drifted fifth-output edge";
    const auto observed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    check(observed.reason == pcpu::StopReason::InstructionBoundary &&
              observed.instructions == 0U && observed.cycle == 99U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU,
          "identity-drift fifth-boundary observation was not exact");
    const auto rejected =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    prepared.main.provenance = provenance;
    const auto reused =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::IdentityMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fifth-output identity drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_fifth_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kOutput = 0x08808028U;
    check(prepared.memory->cpu_write(prepared.main, kOutput, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, kOutput,
                  4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate, kOutput,
                  4U, fault),
          "could not expose fifth-output live-code mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::
                      LiveFingerprintMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fifth-output fingerprint rejection left a reusable receipt");
  }
  {
    auto prepared = prepared_at_fifth_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kFifthFormat = 0x0881bb80U;
    check(prepared.memory->cpu_write(prepared.main, kFifthFormat, 0U, 4U,
                                     fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate,
                  kFifthFormat, 4U, fault),
          "could not expose fifth-output live-format mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fifth-output format rejection left a reusable receipt");
  }
}

void test_cpu_branch_sixth_output_service() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    const auto result =
        pcorpus::service_cpu_branch_sixth_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.transcript.empty(),
          "unready sixth cpu_branch output service was accepted");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "premature sixth service reused the fifth-output receipt");
  }
  {
    auto prepared = prepared_at_sixth_output();
    const auto before = prepared.main;
    const auto serviced =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    auto expected = before;
    expected.write_gpr(2U, 27U);
    expected.pc = 0x0880453cU;
    expected.next_pc = 0x08804540U;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript ==
                  "bltzal: ra order: 00000002\n" &&
              serviced.transcript.size() == 27U &&
              pcpu::same_cpu_state(prepared.main, expected),
          "fixed cpu_branch sixth output was not serviced exactly: " +
              serviced.detail);
    const auto duplicate =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.transcript.empty(),
          "cpu_branch sixth output was serviced more than once");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto fifth_service =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(fifth_service.serviced(),
          "direct sixth-boundary setup could not service output five");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 26U, pcpu::InstructionTiming{});
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 26U && landed.cycle == 125U &&
              boundary != nullptr &&
              boundary->stop_before(pcpu::CoreId::Main, prepared.main),
          "direct sixth-boundary receipt rejection setup failed");
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              pcpu::same_cpu_state(prepared.main, before),
          "direct sixth-boundary predicate forged an observation receipt");
  }
  {
    auto prepared = prepared_at_sixth_output();
    const auto exact = prepared.main;
    prepared.main.next_pc += 4U;
    const auto drifted =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    prepared.main = exact;
    const auto reused =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(drifted.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "rejected sixth-output state drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto fifth_service =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(fifth_service.serviced(),
          "wrong-argument sixth-boundary setup could not service output five");
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(boundary != nullptr,
          "wrong-argument sixth-boundary authority was not exposed");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 26U, pcpu::InstructionTiming{});
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 26U && landed.cycle == 125U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU &&
              prepared.main.read_gpr(5U) == 2U,
          "wrong-argument sixth-boundary landing was not exact");
    prepared.main.write_gpr(5U, 3U);
    const auto observed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    check(observed.reason == pcpu::StopReason::InstructionBoundary &&
              observed.instructions == 0U && observed.cycle == 125U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU &&
              prepared.main.read_gpr(5U) == 3U,
          "wrong-argument sixth-boundary observation was not exact");
    const auto rejected =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              rejected.transcript.empty() &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fresh wrong-argument sixth output was accepted or reusable");
  }
  for (std::uint32_t endpoint = 1U; endpoint <= 5U; ++endpoint) {
    auto prepared = prepared_at_sixth_output();
    const auto wrong = [&]() {
      switch (endpoint) {
        case 1U:
          return pcorpus::service_cpu_branch_first_output(prepared);
        case 2U:
          return pcorpus::service_cpu_branch_second_output(prepared);
        case 3U:
          return pcorpus::service_cpu_branch_third_output(prepared);
        case 4U:
          return pcorpus::service_cpu_branch_fourth_output(prepared);
        default:
          return pcorpus::service_cpu_branch_fifth_output(prepared);
      }
    }();
    const auto consumed =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong earlier service reused the sixth-output receipt at endpoint " +
              std::to_string(endpoint));
  }
  {
    auto prepared = prepared_at_fifth_output();
    const auto fifth_service =
        pcorpus::service_cpu_branch_fifth_output(prepared);
    check(fifth_service.serviced(),
          "identity-drift sixth-boundary setup could not service output five");
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(boundary != nullptr,
          "identity-drift sixth-boundary authority was not exposed");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 26U, pcpu::InstructionTiming{});
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 26U && landed.cycle == 125U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU,
          "identity-drift sixth-boundary landing was not exact");
    const auto provenance = prepared.main.provenance;
    prepared.main.provenance.edge = "drifted sixth-output edge";
    const auto observed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    check(observed.reason == pcpu::StopReason::InstructionBoundary &&
              observed.instructions == 0U && observed.cycle == 125U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU,
          "identity-drift sixth-boundary observation was not exact");
    const auto rejected =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    prepared.main.provenance = provenance;
    const auto reused =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::IdentityMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "sixth-output identity drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_sixth_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kOutput = 0x08808028U;
    check(prepared.memory->cpu_write(prepared.main, kOutput, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, kOutput,
                  4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate, kOutput,
                  4U, fault),
          "could not expose sixth-output live-code mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::
                      LiveFingerprintMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "sixth-output fingerprint rejection left a reusable receipt");
  }
  {
    auto prepared = prepared_at_sixth_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kSixthFormat = 0x0881bb9cU;
    check(prepared.memory->cpu_write(prepared.main, kSixthFormat, 0U, 4U,
                                     fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate,
                  kSixthFormat, 4U, fault),
          "could not expose sixth-output live-format mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "sixth-output format rejection left a reusable receipt");
  }
}

void test_cpu_branch_seventh_output_service() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    const auto result =
        pcorpus::service_cpu_branch_seventh_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.output_calls == 0U &&
              result.transcript.empty(),
          "unready seventh cpu_branch output service was accepted");
  }
  {
    auto prepared = prepared_at_sixth_output();
    const auto wrong =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "premature seventh service reused the sixth-output receipt");
  }
  {
    auto prepared = prepared_at_seventh_output();
    const auto before = prepared.main;
    const auto serviced =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    auto expected = before;
    expected.write_gpr(2U, 28U);
    expected.pc = 0x08804580U;
    expected.next_pc = 0x08804584U;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript ==
                  "bltzall: ra order: 00000002\n" &&
              serviced.transcript.size() == 28U &&
              pcpu::same_cpu_state(prepared.main, expected),
          "fixed cpu_branch seventh output was not serviced exactly: " +
              serviced.detail);
    const auto duplicate =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.output_calls == 0U &&
              duplicate.transcript.empty(),
          "cpu_branch seventh output was serviced more than once");
  }
  {
    auto prepared = prepared_at_sixth_output();
    const auto sixth_service =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(sixth_service.serviced(),
          "direct seventh-boundary setup could not service output six");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 14U, pcpu::InstructionTiming{});
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 14U && landed.cycle == 139U &&
              boundary != nullptr &&
              boundary->stop_before(pcpu::CoreId::Main, prepared.main),
          "direct seventh-boundary receipt rejection setup failed");
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              rejected.output_calls == 0U && rejected.transcript.empty() &&
              pcpu::same_cpu_state(prepared.main, before),
          "direct seventh-boundary predicate forged an observation receipt");
  }
  {
    auto prepared = prepared_at_seventh_output();
    const auto exact = prepared.main;
    prepared.main.next_pc += 4U;
    const auto drifted =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    prepared.main = exact;
    const auto reused =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(drifted.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              drifted.output_calls == 0U && drifted.transcript.empty(),
          "rejected seventh-output state drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_sixth_output();
    const auto sixth_service =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(sixth_service.serviced(),
          "wrong-argument seventh-boundary setup could not service output six");
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(boundary != nullptr,
          "wrong-argument seventh-boundary authority was not exposed");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 14U, pcpu::InstructionTiming{});
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 14U && landed.cycle == 139U &&
              prepared.main.pc == 0x08808028U &&
              prepared.main.next_pc == 0x0880802cU &&
              prepared.main.read_gpr(5U) == 2U,
          "wrong-argument seventh-boundary landing was not exact");
    prepared.main.write_gpr(5U, 3U);
    const auto observed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    check(observed.reason == pcpu::StopReason::InstructionBoundary &&
              observed.instructions == 0U && observed.cycle == 139U &&
              prepared.main.read_gpr(5U) == 3U,
          "wrong-argument seventh-boundary observation was not exact");
    const auto rejected =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              rejected.output_calls == 0U && rejected.transcript.empty() &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fresh wrong-argument seventh output was accepted or reusable");
  }
  for (std::uint32_t endpoint = 1U; endpoint <= 6U; ++endpoint) {
    auto prepared = prepared_at_seventh_output();
    const auto wrong = [&]() {
      switch (endpoint) {
        case 1U:
          return pcorpus::service_cpu_branch_first_output(prepared);
        case 2U:
          return pcorpus::service_cpu_branch_second_output(prepared);
        case 3U:
          return pcorpus::service_cpu_branch_third_output(prepared);
        case 4U:
          return pcorpus::service_cpu_branch_fourth_output(prepared);
        case 5U:
          return pcorpus::service_cpu_branch_fifth_output(prepared);
        default:
          return pcorpus::service_cpu_branch_sixth_output(prepared);
      }
    }();
    const auto consumed =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong earlier service reused the seventh-output receipt at "
          "endpoint " +
              std::to_string(endpoint));
  }
  {
    auto prepared = prepared_at_sixth_output();
    const auto sixth_service =
        pcorpus::service_cpu_branch_sixth_output(prepared);
    check(sixth_service.serviced(),
          "identity-drift seventh-boundary setup could not service output six");
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(boundary != nullptr,
          "identity-drift seventh-boundary authority was not exposed");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 14U, pcpu::InstructionTiming{});
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 14U && landed.cycle == 139U,
          "identity-drift seventh-boundary landing was not exact");
    const auto provenance = prepared.main.provenance;
    prepared.main.provenance.edge = "drifted seventh-output edge";
    const auto observed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    check(observed.reason == pcpu::StopReason::InstructionBoundary &&
              observed.instructions == 0U && observed.cycle == 139U,
          "identity-drift seventh-boundary observation was not exact");
    const auto rejected =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    prepared.main.provenance = provenance;
    const auto reused =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::IdentityMismatch &&
              rejected.output_calls == 0U && rejected.transcript.empty() &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "seventh-output identity drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_seventh_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kOutput = 0x08808028U;
    check(prepared.memory->cpu_write(prepared.main, kOutput, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, kOutput,
                  4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate, kOutput,
                  4U, fault),
          "could not expose seventh-output live-code mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::
                      LiveFingerprintMismatch &&
              rejected.output_calls == 0U && rejected.transcript.empty() &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "seventh-output fingerprint rejection left a reusable receipt");
  }
  {
    auto prepared = prepared_at_seventh_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kSeventhFormat = 0x0881bbb4U;
    check(prepared.memory->cpu_write(prepared.main, kSeventhFormat, 0U, 4U,
                                     fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate,
                  kSeventhFormat, 4U, fault),
          "could not expose seventh-output live-format mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              rejected.output_calls == 0U && rejected.transcript.empty() &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "seventh-output format rejection left a reusable receipt");
  }
}

void test_cpu_branch_eighth_output_service() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    const auto result = pcorpus::service_cpu_branch_eighth_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.output_calls == 0U &&
              result.transcript.empty(),
          "unready eighth cpu_branch output service was accepted");
  }
  {
    auto prepared = prepared_at_seventh_output();
    const auto wrong = pcorpus::service_cpu_branch_eighth_output(prepared);
    const auto consumed =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "premature eighth service reused the seventh-output receipt");
  }
  {
    auto prepared = prepared_at_eighth_output();
    const auto before = prepared.main;
    const auto serviced =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    auto expected = before;
    expected.write_gpr(2U, 27U);
    expected.pc = 0x088045e8U;
    expected.next_pc = 0x088045ecU;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript == "bgezal: ra order: 00000002\n" &&
              serviced.transcript.size() == 27U &&
              pcpu::same_cpu_state(prepared.main, expected) &&
              prepared.main.retired_cycles == 165U,
          "fixed cpu_branch eighth output was not serviced exactly: " +
              serviced.detail);

    constexpr std::uint32_t kFifthStack = 0x09ffefb0U;
    constexpr std::array<std::uint32_t, 4> kExpectedFrame{{
        2U, 0U, 0x09ffeff0U, 0x08804674U,
    }};
    for (std::size_t index = 0U; index < kExpectedFrame.size(); ++index) {
      pcpu::MemoryFault fault;
      std::uint32_t backing = 1U;
      std::uint32_t cached = 1U;
      const auto address =
          kFifthStack + static_cast<std::uint32_t>(index * 4U);
      check(prepared.memory->device_read(address, 4U, backing, fault) &&
                backing == 0U &&
                prepared.memory->cpu_read(
                    prepared.main, pmemory::CpuReadKind::Data, address, 4U,
                    cached, fault) &&
                cached == kExpectedFrame[index],
            "eighth output changed the fifth-frame cache/backing contract");
    }

    const auto duplicate =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.output_calls == 0U &&
              duplicate.transcript.empty(),
          "cpu_branch eighth output was serviced more than once");
  }
  {
    auto prepared = prepared_at_seventh_output();
    const auto seventh_service =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(seventh_service.serviced(),
          "direct eighth-boundary setup could not service output seven");
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 26U, pcpu::InstructionTiming{});
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    check(landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 26U && landed.cycle == 165U &&
              boundary != nullptr &&
              boundary->stop_before(pcpu::CoreId::Main, prepared.main),
          "direct eighth-boundary receipt rejection setup failed");
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              rejected.output_calls == 0U && rejected.transcript.empty() &&
              pcpu::same_cpu_state(prepared.main, before),
          "direct eighth-boundary predicate forged an observation receipt");
  }

  for (std::uint32_t mutation = 0U; mutation < 6U; ++mutation) {
    auto prepared = prepared_at_eighth_output();
    const auto exact = prepared.main;
    switch (mutation) {
      case 0U:
        prepared.main.next_pc += 4U;
        break;
      case 1U:
        prepared.main.write_gpr(2U, 0U);
        break;
      case 2U:
        prepared.main.write_gpr(31U, 0x088045ecU);
        break;
      case 3U:
        prepared.main.write_gpr(4U, 0x0881bbd4U);
        break;
      case 4U:
        prepared.main.write_gpr(5U, 3U);
        break;
      default:
        ++prepared.main.retired_cycles;
        break;
    }
    const auto drifted =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    prepared.main = exact;
    const auto reused =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(drifted.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              drifted.output_calls == 0U && drifted.transcript.empty(),
          "rejected eighth-output state drift left a reusable receipt");
  }

  {
    auto prepared = prepared_at_seventh_output();
    const auto seventh_service =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(seventh_service.serviced(),
          "wrong-argument eighth-boundary setup could not service output "
          "seven");
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 26U, pcpu::InstructionTiming{});
    check(boundary != nullptr &&
              landed.reason == pcpu::StopReason::InstructionBudget &&
              landed.instructions == 26U && landed.cycle == 165U,
          "wrong-argument eighth-boundary landing was not exact");
    prepared.main.write_gpr(5U, 3U);
    const auto observed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    check(observed.reason == pcpu::StopReason::InstructionBoundary &&
              observed.instructions == 0U && observed.cycle == 165U,
          "wrong-argument eighth-boundary observation was not exact");
    const auto rejected =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              rejected.output_calls == 0U && rejected.transcript.empty() &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "fresh wrong-argument eighth output was accepted or reusable");
  }

  for (std::uint32_t endpoint = 1U; endpoint <= 7U; ++endpoint) {
    auto prepared = prepared_at_eighth_output();
    const auto wrong = [&]() {
      switch (endpoint) {
        case 1U:
          return pcorpus::service_cpu_branch_first_output(prepared);
        case 2U:
          return pcorpus::service_cpu_branch_second_output(prepared);
        case 3U:
          return pcorpus::service_cpu_branch_third_output(prepared);
        case 4U:
          return pcorpus::service_cpu_branch_fourth_output(prepared);
        case 5U:
          return pcorpus::service_cpu_branch_fifth_output(prepared);
        case 6U:
          return pcorpus::service_cpu_branch_sixth_output(prepared);
        default:
          return pcorpus::service_cpu_branch_seventh_output(prepared);
      }
    }();
    const auto consumed =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(wrong.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              consumed.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "wrong earlier service reused the eighth-output receipt at endpoint " +
              std::to_string(endpoint));
  }

  {
    auto prepared = prepared_at_seventh_output();
    const auto seventh_service =
        pcorpus::service_cpu_branch_seventh_output(prepared);
    check(seventh_service.serviced(),
          "identity-drift eighth-boundary setup could not service output "
          "seven");
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(prepared);
    pcpu::CooperativeScheduler scheduler;
    const auto landed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 26U, pcpu::InstructionTiming{});
    const auto provenance = prepared.main.provenance;
    prepared.main.provenance.edge = "drifted eighth-output edge";
    const auto observed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    check(landed.instructions == 26U && landed.cycle == 165U &&
              observed.reason == pcpu::StopReason::InstructionBoundary &&
              observed.instructions == 0U,
          "identity-drift eighth-boundary observation was not exact");
    const auto rejected =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    prepared.main.provenance = provenance;
    const auto reused =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::IdentityMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "eighth-output identity drift left a reusable receipt");
  }
  {
    auto prepared = prepared_at_eighth_output();
    prepared.memory.reset();
    const auto rejected =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::IdentityMismatch &&
              rejected.output_calls == 0U && rejected.transcript.empty(),
          "replaced eighth-output memory retained service authority");
  }
  {
    auto prepared = prepared_at_eighth_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kOutput = 0x08808028U;
    check(prepared.memory->cpu_write(prepared.main, kOutput, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, kOutput,
                  4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate, kOutput,
                  4U, fault),
          "could not expose eighth-output live-code mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::
                      LiveFingerprintMismatch &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "eighth-output fingerprint rejection left a reusable receipt");
  }
  {
    auto prepared = prepared_at_eighth_output();
    pcpu::MemoryFault fault;
    constexpr std::uint32_t kEighthFormat = 0x0881bbd0U;
    check(prepared.memory->cpu_write(prepared.main, kEighthFormat, 0U, 4U,
                                     fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate,
                  kEighthFormat, 4U, fault),
          "could not expose eighth-output live-format mutation");
    const auto rejected =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    const auto reused =
        pcorpus::service_cpu_branch_eighth_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              reused.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
          "eighth-output format rejection left a reusable receipt");
  }
}

void test_cpu_branch_ninth_output_service_and_completion() {
  {
    pcorpus::PreparedCpuBranchFirstBlock empty;
    const auto result = pcorpus::service_cpu_branch_ninth_output(empty);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::NotReady &&
              !result.serviced() && result.output_calls == 0U &&
              result.transcript.empty(),
          "unready ninth cpu_branch output service was accepted");
  }
  {
    auto prepared = prepared_at_eighth_output();
    const auto premature =
        pcorpus::service_cpu_branch_ninth_output(prepared);
    check(premature.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              premature.output_calls == 0U &&
              premature.transcript.empty(),
          "premature ninth cpu_branch output service was accepted");
  }
  {
    auto prepared = prepared_at_ninth_output();
    const auto before = prepared.main;
    const auto serviced =
        pcorpus::service_cpu_branch_ninth_output(prepared);
    auto expected = before;
    expected.write_gpr(2U, 28U);
    expected.pc = 0x0880462cU;
    expected.next_pc = 0x08804630U;
    expected.in_delay_slot = false;
    expected.delay_slot_owner_pc = 0U;
    check(serviced.serviced() && serviced.output_calls == 1U &&
              serviced.transcript == "bgezall: ra order: 00000002\n" &&
              serviced.transcript.size() == 28U &&
              pcpu::same_cpu_state(prepared.main, expected) &&
              prepared.main.retired_cycles == 179U,
          "fixed cpu_branch ninth output was not serviced exactly: " +
              serviced.detail);
    const auto duplicate =
        pcorpus::service_cpu_branch_ninth_output(prepared);
    check(duplicate.status ==
                  pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
              duplicate.output_calls == 0U &&
              duplicate.transcript.empty(),
          "cpu_branch ninth output was serviced more than once");

    pcpu::CooperativeScheduler scheduler;
    const auto completed = scheduler.run(
        prepared.main, prepared.media_engine, *prepared.memory,
        pcpu::Interpreter{}, 12U, pcpu::InstructionTiming{});
    check(completed.reason == pcpu::StopReason::InstructionBudget &&
              completed.instructions == 12U && completed.cycle == 191U &&
              prepared.main.pc == kSentinel &&
              prepared.main.next_pc == kSentinel + 4U &&
              !prepared.main.in_delay_slot &&
              prepared.main.delay_slot_owner_pc == 0U &&
              prepared.main.read_gpr(2U) == 0U &&
              prepared.main.read_gpr(29U) == 0x09fff000U &&
              prepared.main.read_gpr(31U) == kSentinel,
          "cpu_branch did not complete at its exact cycle-191 sentinel");
  }
}

void test_cpu_branch_first_output_rejections() {
  for (std::size_t mutation = 0U; mutation < 4U; ++mutation) {
    auto prepared = prepared_at_first_output();
    if (mutation == 0U) {
      prepared.main.next_pc += 4U;
    } else if (mutation == 1U) {
      prepared.main.in_delay_slot = true;
      prepared.main.delay_slot_owner_pc = 0x08804390U;
    } else if (mutation == 2U) {
      prepared.main.write_gpr(31U, 0x0880439cU);
    } else {
      prepared.main.write_gpr(4U, 0x0881bb38U);
    }
    const auto before = prepared.main;
    const auto result =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(result.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              result.transcript.empty() &&
              pcpu::same_cpu_state(prepared.main, before),
          "mutated cpu_branch first-output frontier was accepted");
  }
  {
    auto prepared = prepared_at_first_output();
    prepared.main.provenance.instruction_visibility_epoch += 1U;
    const auto before = prepared.main;
    const auto result =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(result.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              result.transcript.empty() &&
              pcpu::same_cpu_state(prepared.main, before),
          "stale cpu_branch output provenance retained authority");
  }
  {
    auto prepared = prepared_at_first_output();
    prepared.main.retired_cycles += 1U;
    const auto before = prepared.main;
    const auto rejected =
        pcorpus::service_cpu_branch_first_output(prepared);
    prepared.main.retired_cycles -= 1U;
    const auto replay =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(rejected.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              replay.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              rejected.transcript.empty() && replay.transcript.empty() &&
              before.retired_cycles == 28U,
          "stale cycle observation survived rejection and state restoration");
  }
  {
    auto prepared = prepared_at_first_output();
    prepared.memory.reset();
    const auto before = prepared.main;
    check(pcorpus::cpu_branch_first_output_boundary(prepared) == nullptr,
          "replaced prepared memory retained its output boundary");
    const auto result =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(result.status ==
                  pcorpus::CpuBranchFirstOutputStatus::IdentityMismatch &&
              result.transcript.empty() &&
              pcpu::same_cpu_state(prepared.main, before),
          "replaced prepared memory retained output service authority");
  }
  {
    auto prepared = prepared_at_first_output();
    pcpu::MemoryFault fault;
    std::uint32_t original = 0U;
    check(prepared.memory->fetch_u32(prepared.main, 0x08808028U, original,
                                     fault) &&
              prepared.memory->cpu_write(prepared.main, 0x08808028U,
                                         original ^ 1U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate,
                  0x08808028U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate,
                  0x08808028U, 4U, fault),
          "could not expose a live cpu_branch output-code mutation");
    const auto before = prepared.main;
    const auto result =
        pcorpus::service_cpu_branch_first_output(prepared);
    const auto retry =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(result.status == pcorpus::CpuBranchFirstOutputStatus::
                               LiveFingerprintMismatch &&
              retry.status ==
                  pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved &&
              result.transcript.empty() && retry.transcript.empty() &&
              pcpu::same_cpu_state(prepared.main, before),
          "failed fingerprint service retained an observation receipt");
  }
  {
    auto prepared = prepared_at_first_output();
    pcpu::MemoryFault fault;
    check(prepared.memory->cpu_write(prepared.main, 0x0881bb20U,
                                     static_cast<std::uint32_t>('x'), 1U,
                                     fault),
          "could not expose a cpu_branch first-format mutation");
    const auto before = prepared.main;
    const auto result =
        pcorpus::service_cpu_branch_first_output(prepared);
    check(result.status ==
                  pcorpus::CpuBranchFirstOutputStatus::OutputRejected &&
              result.transcript.empty() &&
              pcpu::same_cpu_state(prepared.main, before),
          "mutated cpu_branch first format was authorized");
  }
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

pcorpus::RunResult pre_effect_baseline(const pcorpus::RejectionProbe value,
                                       const std::size_t budget = 100000U) {
  return pcorpus::run_rejection_probe_pre_effect_baseline(
      PSP_LSU_PRX, kLsuId, budget, value);
}

void check_pre_effect_no_change(const pcorpus::RunResult& baseline,
                                const pcorpus::RunResult& actual,
                                const std::string& label) {
  check(baseline.status == pcorpus::RunStatus::InstructionBudget &&
            baseline.transcript.empty() && baseline.output_calls == 0U &&
            baseline.output_receipts.empty() &&
            pcpu::same_cpu_state(baseline.final_state, actual.final_state) &&
            baseline.canonical_memory_digest == actual.canonical_memory_digest &&
            baseline.memory_digest == actual.memory_digest &&
            actual.transcript.empty() && actual.output_calls == 0U &&
            actual.output_receipts.empty(),
        label + " changed CPU or canonical machine state after its fixed setup");
}

void check_live_illegal_fault_delta(const pcorpus::RunResult& baseline,
                                    const pcorpus::RunResult& actual) {
  auto normalized = actual.final_state;
  normalized.runnable = baseline.final_state.runnable;
  normalized.fault = baseline.final_state.fault;
  check(baseline.status == pcorpus::RunStatus::InstructionBudget &&
            baseline.instructions == 0U && baseline.cycle == 0U &&
            actual.status == pcorpus::RunStatus::CpuFault &&
            actual.instructions == 0U && actual.cycle == 0U &&
            !actual.final_state.runnable &&
            actual.final_state.fault.kind == pcpu::FaultKind::UnknownInstruction &&
            actual.final_state.fault.pc == baseline.final_state.pc &&
            actual.final_state.fault.address == baseline.final_state.pc &&
            actual.final_state.fault.raw_word == 0xffffffffU &&
            pcpu::same_cpu_state(normalized, baseline.final_state) &&
            actual.canonical_memory_digest == baseline.canonical_memory_digest &&
            actual.memory_digest == baseline.memory_digest &&
            actual.transcript.empty() && actual.output_calls == 0U &&
            actual.output_receipts.empty(),
        "lsu live illegal instruction did not fault through the interpreter "
        "without an additional CPU or machine-memory effect");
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
            (bad_ra.detail.find("return address") != std::string::npos ||
             bad_ra.detail.find("receipt") != std::string::npos),
        "semihost output accepted an invalid return address");
  const auto delay = probe(pcorpus::RejectionProbe::DelaySlotOutputEntry, 20U);
  check(delay.status == pcorpus::RunStatus::OutputRejected &&
            delay.output_calls == 0U && delay.transcript.empty() &&
            (delay.detail.find("PC/delay frontier") != std::string::npos ||
             delay.detail.find("receipt") != std::string::npos),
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
  for (const auto value : {pcorpus::RejectionProbe::SchedulerEventRejected,
                           pcorpus::RejectionProbe::SchedulerInterruptRejected}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_CPU_BRANCH_PRX, kBranchId, 1U, value);
    check(result.status == pcorpus::RunStatus::SchedulerRejected &&
              result.instructions == 0U && result.output_calls == 0U &&
              result.transcript.empty() && result.final_state.pc == 0x0880463cU &&
              result.output_receipts.empty(),
          "cpu_branch scheduler barrier rejection had a guest side effect");
  }
  const auto unsupported = pcorpus::run_rejection_probe(
      PSP_CPU_BRANCH_PRX, kBranchId, 1U,
      pcorpus::RejectionProbe::UnsupportedLiveInstruction);
  check(unsupported.status == pcorpus::RunStatus::CpuFault &&
            unsupported.instructions == 0U && unsupported.output_calls == 0U &&
            unsupported.transcript.empty(),
        "post-preflight cpu_branch unsupported instruction was not fail-closed");
  const auto reordered = pcorpus::run_rejection_probe(
      PSP_CPU_BRANCH_PRX, kBranchId, 100U,
      pcorpus::RejectionProbe::OutputOrderMismatch);
  check(reordered.status == pcorpus::RunStatus::OutputRejected &&
            reordered.instructions == 27U && reordered.output_calls == 0U &&
            reordered.output_receipts.empty() && reordered.transcript.empty() &&
            reordered.final_state.pc == 0x08808028U,
        "cpu_branch output receipt accepted an out-of-order boundary");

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

void test_lsu_complete_policy_rejections() {
  for (const auto value : {pcorpus::RejectionProbe::SchedulerEventRejected,
                           pcorpus::RejectionProbe::SchedulerInterruptRejected}) {
    const auto baseline = pre_effect_baseline(value, 1U);
    const auto result = probe(value, 1U);
    check(result.status == pcorpus::RunStatus::SchedulerRejected &&
              result.instructions == 0U && result.output_calls == 0U &&
              result.transcript.empty() &&
              result.final_state.pc == 0x08805a3cU &&
              result.output_receipts.empty(),
          "lsu scheduler barrier rejection had a guest side effect");
    check_pre_effect_no_change(baseline, result,
                               "lsu scheduler barrier rejection");
  }
  const auto unsupported_baseline =
      pre_effect_baseline(pcorpus::RejectionProbe::UnsupportedLiveInstruction, 1U);
  const auto unsupported =
      probe(pcorpus::RejectionProbe::UnsupportedLiveInstruction, 1U);
  check(unsupported.status == pcorpus::RunStatus::CpuFault &&
            unsupported.instructions == 0U && unsupported.output_calls == 0U &&
            unsupported.transcript.empty() &&
            unsupported.output_receipts.empty(),
        "post-preflight lsu unsupported instruction was not fail-closed");
  check_live_illegal_fault_delta(unsupported_baseline, unsupported);
  const auto reordered_baseline =
      pre_effect_baseline(pcorpus::RejectionProbe::OutputOrderMismatch, 100U);
  const auto reordered = probe(pcorpus::RejectionProbe::OutputOrderMismatch, 100U);
  check(reordered.status == pcorpus::RunStatus::OutputRejected &&
            reordered.instructions == 38U && reordered.output_calls == 0U &&
            reordered.output_receipts.empty() && reordered.transcript.empty() &&
            reordered.final_state.pc == 0x08809000U,
        "lsu output receipt accepted an out-of-order boundary");
  check_pre_effect_no_change(reordered_baseline, reordered,
                             "lsu output-order rejection");
}

void test_cpu_branch2_policy_rejections() {
  const auto expected = read_file(PSP_CPU_BRANCH2_EXPECTED);
  check(expected.size() == 16459U,
        "cpu_branch2 rejection oracle has an unexpected size");

  const auto grammar = pcorpus::run_rejection_probe(
      PSP_CPU_BRANCH2_PRX, kBranch2Id, 1U,
      pcorpus::RejectionProbe::FormatGrammarMismatch, 16459U);
  check(grammar.status == pcorpus::RunStatus::ManifestMismatch &&
            grammar.instructions == 0U && grammar.output_calls == 0U &&
            grammar.transcript.empty(),
        "cpu_branch2 accepted a grammar/format mismatch");

  // The registered fixture's first format rule ("%s:\n") is the very first
  // semihost call cpu_branch2 makes (measured: 18 instructions in), so
  // corrupting it must reject before any output is committed.
  for (const auto value : {pcorpus::RejectionProbe::DisallowedFormatAddress,
                           pcorpus::RejectionProbe::FormatContentMismatch}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_CPU_BRANCH2_PRX, kBranch2Id, 100U, value, 16459U);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.instructions == 18U && result.output_calls == 0U &&
              result.transcript.empty() && result.final_state.pc == 0x08810d08U,
          "cpu_branch2 format allowlist was broadened or committed partially");
  }
  const auto short_transcript =
      pcorpus::run_registered(PSP_CPU_BRANCH2_PRX, kBranch2Id, 100U, 4U);
  check(short_transcript.status == pcorpus::RunStatus::OutputRejected &&
            short_transcript.instructions == 18U &&
            short_transcript.output_calls == 0U &&
            short_transcript.transcript.empty(),
        "cpu_branch2 transcript budget leaked a partial first format");

  // The first registered static string ("followed") is first read as a `%s`
  // argument on the third semihost call (measured: 75 instructions in, after
  // two successful calls), so corrupting it must reject there without
  // disturbing the first two committed calls.
  for (const auto value :
       {pcorpus::RejectionProbe::DisallowedStaticStringAddress,
        pcorpus::RejectionProbe::StaticStringContentMismatch}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_CPU_BRANCH2_PRX, kBranch2Id, 100U, value, 16459U);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.instructions == 75U && result.output_calls == 2U &&
              result.final_state.pc == 0x08810d08U &&
              result.transcript == expected.substr(0U, 17U),
          "cpu_branch2 static-string rejection was broadened or committed "
          "partially");
  }

  MutatedArtifact mutated(PSP_CPU_BRANCH2_PRX, "psprecomp-cpu-branch2-mutated");
  const auto stale =
      pcorpus::run_registered(mutated.path(), kBranch2Id, 1U, 16459U);
  check(stale.status == pcorpus::RunStatus::ManifestMismatch &&
            stale.instructions == 0U && stale.output_calls == 0U &&
            stale.transcript.empty() &&
            stale.detail.find("SHA-256") != std::string::npos,
        "same-size cpu_branch2 artifact with stale content was accepted");
}

void test_cpu_alu_policy_rejections() {
  const auto expected = read_file(PSP_CPU_ALU_EXPECTED);
  check(expected.size() == 33489U,
        "cpu_alu rejection oracle has an unexpected size");

  const auto grammar = pcorpus::run_rejection_probe(
      PSP_CPU_ALU_PRX, kAluId, 1U,
      pcorpus::RejectionProbe::FormatGrammarMismatch, 33489U);
  check(grammar.status == pcorpus::RunStatus::ManifestMismatch &&
            grammar.instructions == 0U && grammar.output_calls == 0U &&
            grammar.transcript.empty(),
        "cpu_alu accepted a grammar/format mismatch");

  for (const auto value :
       {pcorpus::RejectionProbe::DisallowedStaticStringAddress,
        pcorpus::RejectionProbe::StaticStringContentMismatch}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_CPU_ALU_PRX, kAluId, 106273U, value, 33489U);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.output_calls != 0U &&
              result.final_state.pc == 0x0880cda8U &&
              result.transcript.size() < expected.size() &&
              expected.compare(0U, result.transcript.size(),
                               result.transcript) == 0,
          "cpu_alu static-string rejection was broadened or committed "
          "partially");
  }

  for (const auto value : {pcorpus::RejectionProbe::DisallowedFormatAddress,
                           pcorpus::RejectionProbe::FormatContentMismatch}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_CPU_ALU_PRX, kAluId, 106273U, value, 33489U);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.output_calls == 2762U &&
              result.transcript == expected.substr(0U, 33480U) &&
              result.final_state.pc == 0x0880cda8U,
          "cpu_alu final-format rejection leaked a partial output call: " +
              std::to_string(static_cast<unsigned int>(result.status)) + "/" +
              std::to_string(result.output_calls) + "/" +
              std::to_string(result.transcript.size()) + "/" +
              std::to_string(result.final_state.pc) + "/" + result.detail);
  }

  const auto short_transcript =
      pcorpus::run_registered(PSP_CPU_ALU_PRX, kAluId, 106273U, 33488U);
  check(short_transcript.status == pcorpus::RunStatus::OutputRejected &&
            short_transcript.output_calls == 2762U &&
            short_transcript.transcript == expected.substr(0U, 33480U) &&
            short_transcript.final_state.pc == 0x0880cda8U,
        "cpu_alu transcript cap leaked a partial final call");

  const auto import = pcorpus::run_rejection_probe(
      PSP_CPU_ALU_PRX, kAluId, 1U, pcorpus::RejectionProbe::EntryAtImport,
      33489U);
  check(import.status == pcorpus::RunStatus::UnexpectedImport &&
            import.instructions == 0U && import.output_calls == 0U &&
            import.transcript.empty(),
        "cpu_alu import entry executed or became semihost output");

  MutatedArtifact mutated(PSP_CPU_ALU_PRX, "psprecomp-cpu-alu-mutated");
  const auto stale =
      pcorpus::run_registered(mutated.path(), kAluId, 1U, 33489U);
  check(stale.status == pcorpus::RunStatus::ManifestMismatch &&
            stale.instructions == 0U && stale.output_calls == 0U &&
            stale.transcript.empty() &&
            stale.detail.find("SHA-256") != std::string::npos,
        "same-size cpu_alu artifact with stale content was accepted");
}

void test_fpu_policy_rejections() {
  const auto expected = read_file(PSP_FPU_EXPECTED);
  check(expected.size() == 62630U,
        "fpu rejection oracle has an unexpected size");

  // Grammar mismatch is rejected at fixture-validation time, before any
  // guest instruction executes -- identical shape to every other fixture.
  const auto grammar = pcorpus::run_rejection_probe(
      PSP_FPU_PRX, kFpuId, 1U, pcorpus::RejectionProbe::FormatGrammarMismatch,
      62630U);
  check(grammar.status == pcorpus::RunStatus::ManifestMismatch &&
            grammar.instructions == 0U && grammar.output_calls == 0U &&
            grammar.transcript.empty(),
        "fpu accepted a grammar/format mismatch");

  // The registered fixture's first format rule ("%s.s:\n") is test_main's
  // very first semihost call (measured: 27 instructions in), so corrupting
  // it must reject before any output is committed.
  for (const auto value : {pcorpus::RejectionProbe::DisallowedFormatAddress,
                           pcorpus::RejectionProbe::FormatContentMismatch}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_FPU_PRX, kFpuId, 100U, value, 62630U);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.instructions == 27U && result.output_calls == 0U &&
              result.transcript.empty() && result.final_state.pc == 0x08807dd8U,
          "fpu format allowlist was broadened or committed partially");
  }
  const auto short_transcript =
      pcorpus::run_registered(PSP_FPU_PRX, kFpuId, 100U, 6U);
  check(short_transcript.status == pcorpus::RunStatus::OutputRejected &&
            short_transcript.instructions == 27U &&
            short_transcript.output_calls == 0U &&
            short_transcript.transcript.empty(),
        "fpu transcript budget leaked a partial first format");

  // The first registered static string ("add") is first read as a `%s`
  // argument on that same first semihost call, so corrupting it rejects at
  // the identical instruction count with nothing yet committed.
  for (const auto value :
       {pcorpus::RejectionProbe::DisallowedStaticStringAddress,
        pcorpus::RejectionProbe::StaticStringContentMismatch}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_FPU_PRX, kFpuId, 100U, value, 62630U);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.instructions == 27U && result.output_calls == 0U &&
              result.transcript.empty() && result.final_state.pc == 0x08807dd8U,
          "fpu static-string rejection was broadened or committed partially");
  }

  // fpu is the first registered fixture with a puts() boundary. The first
  // registered puts string ("SKIPPED") is first reached after 38 formatted
  // output calls have already committed 622 transcript bytes (measured
  // live); corrupting it must reject at that exact point with the prior 38
  // calls' output intact and not one byte of "SKIPPED\n" leaked -- proving
  // the puts lane is fail-closed exactly like the format/static-string
  // lanes, not merely permissive because it is newer.
  for (const auto value : {pcorpus::RejectionProbe::DisallowedPutsStringAddress,
                           pcorpus::RejectionProbe::PutsStringContentMismatch}) {
    const auto result = pcorpus::run_rejection_probe(
        PSP_FPU_PRX, kFpuId, 20000U, value, 62630U);
    check(result.status == pcorpus::RunStatus::OutputRejected &&
              result.instructions == 9662U && result.output_calls == 38U &&
              result.final_state.pc == 0x08807f48U &&
              result.transcript == expected.substr(0U, 622U),
          "fpu puts-string rejection was broadened or committed partially");
  }

  MutatedArtifact mutated(PSP_FPU_PRX, "psprecomp-fpu-mutated");
  const auto stale =
      pcorpus::run_registered(mutated.path(), kFpuId, 1U, 62630U);
  check(stale.status == pcorpus::RunStatus::ManifestMismatch &&
            stale.instructions == 0U && stale.output_calls == 0U &&
            stale.transcript.empty() &&
            stale.detail.find("SHA-256") != std::string::npos,
        "same-size fpu artifact with stale content was accepted");
}

}  // namespace

int main() {
  try {
    test_registered_fixtures();
    test_cpu_branch_first_block_preparation();
    test_cpu_branch_first_output_service();
    test_cpu_branch_second_output_service();
    test_cpu_branch_third_output_service();
    test_cpu_branch_fourth_output_service();
    test_cpu_branch_fifth_output_service();
    test_cpu_branch_sixth_output_service();
    test_cpu_branch_seventh_output_service();
    test_cpu_branch_eighth_output_service();
    test_cpu_branch_ninth_output_service_and_completion();
    test_cpu_branch_first_output_rejections();
    test_registry_and_input_rejections();
    test_descriptor_and_boundary_rejections();
    test_lsu_complete_policy_rejections();
    test_cpu_branch_policy_rejections();
    test_cpu_branch2_policy_rejections();
    test_cpu_alu_policy_rejections();
    test_fpu_policy_rejections();
    std::cout << "Registered strict corpus runner tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
