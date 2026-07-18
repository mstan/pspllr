#include "c_emitter.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace precomp = psprecomp::recompiler;

constexpr std::uint32_t kBasePc = 0x08001000U;
constexpr std::uint32_t kCpuBranchBasePc = 0x0880463cU;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

std::size_t count_occurrences(const std::string& text,
                              const std::string& needle) {
  std::size_t count = 0U;
  for (std::size_t position = 0U;
       (position = text.find(needle, position)) != std::string::npos;
       position += needle.size()) {
    ++count;
  }
  return count;
}

constexpr std::uint32_t addiu(const std::uint8_t rt,
                              const std::uint8_t rs,
                              const std::int16_t immediate) {
  return 0x24000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t sw(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0xac000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t lw(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0x8c000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bne(const std::uint8_t rs, const std::uint8_t rt,
                            const std::int16_t immediate) {
  return 0x14000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

std::vector<std::uint32_t> framebuffer_program() {
  return {sw(9U, 8U, 0), addiu(8U, 8U, 4), addiu(9U, 9U, 0x0101),
          addiu(10U, 10U, -1), bne(10U, 0U, -5), 0U};
}

std::vector<std::uint32_t> store_burst_program() {
  return {sw(9U, 8U, 0), sw(10U, 8U, 4), sw(11U, 8U, 8),
          sw(12U, 8U, 12)};
}

precomp::CBlockIdentity cpu_branch_identity() {
  return {
      "cpu_branch_test_main_entry",
      "pspautotests/cpu/cpu_alu/cpu_branch.prx",
      ".text",
      "hash-pinned test-main",
      "sha256:relocated-image-v1:2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35",
      "PrxImage+MemoryAdapter",
      1U,
  };
}

std::vector<std::uint32_t> cpu_branch_call_block() {
  // Exact post-relocation words at [0x0880463c, 0x0880465c). The R_MIPS_26
  // JAL relocation resolves from raw 0x0c0000d0 to 0x0e2010d0.
  return {0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
          0xafc40000U, 0xafc50004U, 0x0e2010d0U, 0x00000000U};
}

std::vector<std::uint32_t> cpu_branch_jal_entry_block() {
  return {0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
          0x2402ffffU, 0xafc20000U, lw(2U, 30U, 0), 0x03e05021U,
          0x24080000U, 0x0e2010deU, 0x241f0002U};
}

std::vector<std::uint32_t> cpu_branch_output_call_block() {
  return {0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
          0x2444bb20U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U};
}

void expect_call_rejection(const precomp::CMainCallBlockRequest& request,
                           const precomp::CEmitStatus status,
                           const std::string& diagnostic_fragment) {
  const auto result = precomp::emit_main_call_block_c(request);
  check(!result.succeeded(), "invalid Main call block unexpectedly emitted C");
  check(result.status == status,
        "invalid Main call block returned the wrong status");
  check(result.source.empty(),
        "failed Main call-block emission exposed partial C source");
  check(result.diagnostic.message.find(diagnostic_fragment) !=
            std::string::npos,
        "Main call-block rejection lost its stable reason");
}

void test_main_call_block_emitter() {
  const precomp::CMainCallBlockRequest request{
      cpu_branch_call_block(), kCpuBranchBasePc, cpu_branch_identity()};
  const auto first = precomp::emit_main_call_block_c(request);
  const auto second = precomp::emit_main_call_block_c(request);
  check(first.succeeded(), first.diagnostic.message);
  check(first.source == second.source,
        "identical Main call block did not emit byte-identical C");
  check(first.source.find(
            "static const PspCompiledBlockV1 "
            "psprecomp_cpu_branch_test_main_entry_block") !=
                std::string::npos &&
            first.source.find(
                "int psprecomp_generated_cpu_branch_test_main_entry(") !=
                std::string::npos &&
            first.source.find(
                "UINT32_C(0x0880463c), UINT32_C(0x08804640)") !=
                std::string::npos &&
            first.source.find(
                "\"pspautotests/cpu/cpu_alu/cpu_branch.prx\", \".text\", "
                "\"hash-pinned test-main\"") != std::string::npos &&
            first.source.find(
                "\"sha256:relocated-image-v1:"
                "2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35\"") !=
                std::string::npos &&
            first.source.find("UINT64_C(1)") != std::string::npos &&
            first.source.find("UINT32_C(0x0e2010d0)") !=
                std::string::npos &&
            first.source.find(
                "runtime, 31U, UINT32_C(0x0880465c)") !=
                std::string::npos &&
            first.source.find(
                "runtime, UINT32_C(0x08804340), exit") !=
                std::string::npos &&
            count_occurrences(first.source,
                              "psprecomp_compiled_begin_instruction") == 8U &&
            count_occurrences(first.source,
                              "psprecomp_compiled_retire_linear") == 7U &&
            count_occurrences(
                first.source,
                "psprecomp_compiled_retire_delayed_transfer") == 1U &&
            count_occurrences(first.source, "psprecomp_compiled_store") == 4U &&
            first.source.find("psprecomp_generated_state") ==
                std::string::npos &&
            first.source.find("store_u32") == std::string::npos &&
            first.source.find("effective_privilege") == std::string::npos,
        "real Main call-block C lost exact content, identity, or runtime calls");

  auto entry_identity = cpu_branch_identity();
  entry_identity.symbol_stem = "cpu_branch_test_jal_entry";
  const precomp::CMainCallBlockRequest entry_request{
      cpu_branch_jal_entry_block(), 0x08804340U, entry_identity};
  const auto entry = precomp::emit_main_call_block_c(entry_request);
  check(entry.succeeded(), entry.diagnostic.message);
  check(entry.source.find(
            "static const PspCompiledBlockV1 "
            "psprecomp_cpu_branch_test_jal_entry_block") !=
                std::string::npos &&
            entry.source.find(
                "int psprecomp_generated_cpu_branch_test_jal_entry(") !=
                std::string::npos &&
            entry.source.find(
                "psprecomp_compiled_load_word_and_retire") !=
                std::string::npos &&
            entry.source.find(
                "runtime, 31U, left + UINT32_C(0x00000002)") !=
                std::string::npos &&
            entry.source.find(
                "runtime, UINT32_C(0x08804378), exit") !=
                std::string::npos &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_begin_instruction") == 11U &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_retire_linear") == 9U &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_load_word_and_retire") == 1U &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_retire_delayed_transfer") == 1U &&
            count_occurrences(entry.source, "psprecomp_compiled_store") == 3U,
        "test_jal entry C lost its exact LW or non-NOP delay semantics");

  auto output_identity = cpu_branch_identity();
  output_identity.symbol_stem = "cpu_branch_test_jal_output_call";
  const precomp::CMainCallBlockRequest output_request{
      cpu_branch_output_call_block(), 0x08804378U, output_identity};
  const auto output_call = precomp::emit_main_call_block_c(output_request);
  check(output_call.succeeded(), output_call.diagnostic.message);
  check(output_call.source.find(
            "psprecomp_cpu_branch_test_jal_output_call_block") !=
                std::string::npos &&
            output_call.source.find(
                "runtime, 2U, UINT32_C(0x08820000)") !=
                std::string::npos &&
            output_call.source.find(
                "runtime, 29U, left + right, exit") !=
                std::string::npos &&
            output_call.source.find(
                "runtime, UINT32_C(0x08808028), exit") !=
                std::string::npos &&
            output_call.source.find(
                "runtime, 31U, UINT32_C(0x08804398)") !=
                std::string::npos &&
            count_occurrences(output_call.source,
                              "psprecomp_compiled_begin_instruction") == 8U &&
            count_occurrences(output_call.source,
                              "psprecomp_compiled_retire_linear") == 6U &&
            count_occurrences(output_call.source,
                              "psprecomp_compiled_load_word_and_retire") == 1U &&
            count_occurrences(output_call.source,
                              "psprecomp_compiled_store") == 1U,
        "output-call block C lost its relocated LUI or ADDU delay semantics");

  auto unsupported_lui_replacement = output_request;
  unsupported_lui_replacement.words[3] = 0x34420882U;
  expect_call_rejection(unsupported_lui_replacement,
                        precomp::CEmitStatus::UnsupportedInstruction,
                        "outside the Main call-block slice");

  auto unsupported_output_delay = output_request;
  unsupported_output_delay.words.back() = 0x37ff0001U;
  expect_call_rejection(unsupported_output_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "linear ADDIU or ADDU");

  auto unsupported_delay = entry_request;
  unsupported_delay.words.back() = 0x37ff0001U;
  expect_call_rejection(unsupported_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "canonical NOP or one linear ADDIU");

  auto missing_entry_delay = entry_request;
  missing_entry_delay.words.pop_back();
  expect_call_rejection(missing_entry_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "no architectural delay slot");

  auto early_entry_control = entry_request;
  early_entry_control.words[6] = 0x0e2010deU;
  expect_call_rejection(early_entry_control,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal JAL");

  auto extra_entry_word = entry_request;
  extra_entry_word.words.push_back(0U);
  expect_call_rejection(extra_entry_word,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal JAL");

  auto empty = request;
  empty.words.clear();
  expect_call_rejection(empty, precomp::CEmitStatus::InvalidRequest,
                        "linear body, terminal JAL");

  auto missing_delay = request;
  missing_delay.words.pop_back();
  expect_call_rejection(missing_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "no architectural delay slot");

  auto trailing = request;
  trailing.words.push_back(addiu(2U, 2U, 1));
  expect_call_rejection(trailing, precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal JAL");

  auto unaligned = request;
  unaligned.base_pc += 2U;
  expect_call_rejection(unaligned, precomp::CEmitStatus::InvalidRequest,
                        "unaligned or its exclusive end wraps");

  auto wrapping = request;
  wrapping.base_pc = 0xffffffe4U;
  expect_call_rejection(wrapping, precomp::CEmitStatus::InvalidRequest,
                        "exclusive end wraps");

  auto unsupported = request;
  unsupported.words[3] = 0x34020001U;
  expect_call_rejection(unsupported,
                        precomp::CEmitStatus::UnsupportedInstruction,
                        "outside the Main call-block slice");

  auto early_control = request;
  early_control.words[3] = 0x0e2010d0U;
  expect_call_rejection(early_control,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal JAL");

  auto non_jal = request;
  non_jal.words[6] = bne(8U, 0U, 1);
  expect_call_rejection(non_jal, precomp::CEmitStatus::InvalidControlFlow,
                        "must end in one direct JAL");

  auto non_nop = request;
  non_nop.words[7] = 0x37ff0001U;
  expect_call_rejection(non_nop, precomp::CEmitStatus::InvalidControlFlow,
                        "canonical NOP or one linear ADDIU");

  auto invalid_symbol = request;
  invalid_symbol.identity.symbol_stem = "cpu-branch";
  expect_call_rejection(invalid_symbol, precomp::CEmitStatus::InvalidRequest,
                        "symbol or immutable artifact identity");

  auto empty_identity = request;
  empty_identity.identity.post_relocation_digest.clear();
  expect_call_rejection(empty_identity, precomp::CEmitStatus::InvalidRequest,
                        "symbol or immutable artifact identity");

  auto control_identity = request;
  control_identity.identity.edge.push_back('\n');
  expect_call_rejection(control_identity, precomp::CEmitStatus::InvalidRequest,
                        "symbol or immutable artifact identity");

  auto escaped_identity = request;
  escaped_identity.identity.edge = "quoted\" slash\\ questions";
  escaped_identity.identity.edge.push_back('?');
  escaped_identity.identity.edge.push_back('?');
  escaped_identity.identity.edge.push_back('/');
  const auto escaped = precomp::emit_main_call_block_c(escaped_identity);
  check(escaped.succeeded() &&
            escaped.source.find(
                "\"quoted\\042 slash\\134 questions\\077\\077/\"") !=
                std::string::npos,
        "Main call-block identity was not escaped byte-exactly and safely");
}

void expect_rejection(const std::vector<std::uint32_t>& words,
                      const precomp::CEmitStatus status,
                      const std::string& diagnostic_fragment,
                      const std::uint32_t base_pc = kBasePc) {
  const auto result = precomp::emit_closed_main_c(words, base_pc);
  check(!result.succeeded(), "invalid program unexpectedly emitted C");
  check(result.status == status, "invalid program returned wrong status");
  check(result.source.empty(), "failed emission exposed partial C source");
  check(result.diagnostic.message.find(diagnostic_fragment) !=
            std::string::npos,
        "rejection diagnostic lost its stable reason");
}

void run_tests() {
  test_main_call_block_emitter();
  const auto first =
      precomp::emit_closed_main_c(framebuffer_program(), kBasePc);
  const auto second =
      precomp::emit_closed_main_c(framebuffer_program(), kBasePc);
  check(first.succeeded(), first.diagnostic.message);
  check(first.source == second.source,
        "identical program did not emit byte-identical C");
  check(first.source.find("psprecomp_generated_framebuffer_block") !=
                std::string::npos &&
            first.source.find("psprecomp_generated_framebuffer_delay_taken") !=
                std::string::npos &&
            first.source.find(
                "psprecomp_generated_framebuffer_delay_fallthrough") !=
                std::string::npos &&
            first.source.find("psprecomp_compiled_enter") != std::string::npos &&
            first.source.find("psprecomp_compiled_begin_instruction") !=
                std::string::npos &&
            first.source.find("psprecomp_compiled_store") !=
                std::string::npos &&
            first.source.find("psprecomp_compiled_leave") !=
                std::string::npos &&
            first.source.find("psprecomp_generated_state") ==
                std::string::npos &&
            first.source.find("store_u32") == std::string::npos &&
            first.source.find("PSP_EMITTED_PRIVILEGE") ==
                std::string::npos &&
            first.source.find("psp_emitted_block_begin") ==
                std::string::npos &&
            first.source.find("effective_privilege") == std::string::npos,
        "emitted C omitted required operations or leaked identity inputs");

  expect_rejection({0xffffffffU}, precomp::CEmitStatus::DecodeRejected,
                   "decode rejected");
  expect_rejection({0x8d090000U},
                   precomp::CEmitStatus::UnsupportedInstruction,
                   "outside the compiled framebuffer slice");
  expect_rejection({bne(10U, 0U, -1)},
                   precomp::CEmitStatus::InvalidControlFlow,
                   "no in-region architectural delay slot");
  expect_rejection({bne(10U, 0U, 0), bne(9U, 0U, -1), 0U},
                   precomp::CEmitStatus::InvalidControlFlow,
                   "delay slot must be the canonical NOP");
  expect_rejection({bne(10U, 0U, 1), 0U},
                   precomp::CEmitStatus::InvalidControlFlow,
                   "leaves the closed emitted region");
  expect_rejection({bne(10U, 0U, 2), 0U, bne(9U, 0U, -3), 0U},
                   precomp::CEmitStatus::InvalidControlFlow,
                   "enters another control transfer's delay slot");
  expect_rejection({0U}, precomp::CEmitStatus::UnsupportedInstruction,
                   "only as a proven BNE delay slot");
  expect_rejection(
      {addiu(9U, 9U, 0), addiu(8U, 8U, 4),
       addiu(9U, 9U, 0x0101), addiu(10U, 10U, -1),
       bne(10U, 0U, -5), 0U},
      precomp::CEmitStatus::InvalidControlFlow,
      "requires SW, three ADDIU");
  expect_rejection(framebuffer_program(),
                   precomp::CEmitStatus::InvalidRequest,
                   "unaligned or wraps", kBasePc + 2U);

  const auto burst_first =
      precomp::emit_main_store_burst_c(store_burst_program(), kBasePc);
  const auto burst_second =
      precomp::emit_main_store_burst_c(store_burst_program(), kBasePc);
  check(burst_first.succeeded(), burst_first.diagnostic.message);
  check(burst_first.source == burst_second.source,
        "identical store burst did not emit byte-identical C");
  check(burst_first.source.find(
            "static const PspCompiledBlockV1 psprecomp_store_burst_block") !=
                std::string::npos &&
            burst_first.source.find("psprecomp_generated_store_burst") !=
                std::string::npos &&
            burst_first.source.find("psprecomp_compiled_enter") !=
                std::string::npos &&
            burst_first.source.find("psprecomp_compiled_begin_instruction") !=
                std::string::npos &&
            burst_first.source.find("psprecomp_compiled_read_gpr") !=
                std::string::npos &&
            burst_first.source.find("psprecomp_compiled_store") !=
                std::string::npos &&
            burst_first.source.find("psprecomp_compiled_retire_linear") !=
                std::string::npos &&
            burst_first.source.find("psprecomp_compiled_leave") !=
                std::string::npos &&
            count_occurrences(burst_first.source,
                              "psprecomp_compiled_begin_instruction") == 4U &&
            count_occurrences(burst_first.source,
                              "psprecomp_compiled_store") == 4U &&
            count_occurrences(burst_first.source,
                              "psprecomp_compiled_retire_linear") == 4U &&
            burst_first.source.find("framebuffer_block") ==
                std::string::npos &&
            burst_first.source.find("psprecomp_compiled_write_gpr") ==
                std::string::npos &&
            burst_first.source.find(
                "psprecomp_compiled_retire_delayed_transfer") ==
                std::string::npos &&
            burst_first.source.find("effective_privilege") ==
                std::string::npos &&
            burst_first.source.find("core_id") == std::string::npos &&
            burst_first.source.find("cache") == std::string::npos &&
            burst_first.source.find("lease") == std::string::npos,
        "store-burst source omitted runtime calls or leaked lease identity");

  const auto expect_burst_rejection =
      [](const std::vector<std::uint32_t>& words,
         const precomp::CEmitStatus status, const std::string& fragment,
         const std::uint32_t pc = kBasePc) {
        const auto result = precomp::emit_main_store_burst_c(words, pc);
        check(!result.succeeded(),
              "invalid store burst unexpectedly emitted C");
        check(result.status == status,
              "invalid store burst returned the wrong status");
        check(result.source.empty(),
              "failed store-burst emission exposed partial C source");
        check(result.diagnostic.message.find(fragment) != std::string::npos,
              "store-burst rejection lost its stable reason");
      };
  expect_burst_rejection({}, precomp::CEmitStatus::InvalidRequest,
                         "exactly four");
  expect_burst_rejection(
      {sw(9U, 8U, 0), sw(10U, 8U, 4), sw(11U, 8U, 8)},
      precomp::CEmitStatus::InvalidRequest, "exactly four");
  expect_burst_rejection(
      {sw(9U, 8U, 0), sw(10U, 8U, 4), sw(11U, 8U, 8), 0xffffffffU},
      precomp::CEmitStatus::DecodeRejected, "decode rejected");
  expect_burst_rejection(
      {sw(9U, 8U, 0), addiu(10U, 8U, 4), sw(11U, 8U, 8),
       sw(12U, 8U, 12)},
      precomp::CEmitStatus::UnsupportedInstruction, "only canonical SW");
  expect_burst_rejection(
      {sw(9U, 8U, 0), bne(10U, 0U, 0), sw(11U, 8U, 8),
       sw(12U, 8U, 12)},
      precomp::CEmitStatus::UnsupportedInstruction, "only canonical SW");
  expect_burst_rejection(
      {sw(9U, 8U, 0), sw(10U, 7U, 4), sw(11U, 8U, 8),
       sw(12U, 8U, 12)},
      precomp::CEmitStatus::InvalidControlFlow, "one base GPR");
  expect_burst_rejection(
      {sw(9U, 8U, 0), sw(10U, 8U, 8), sw(11U, 8U, 4),
       sw(12U, 8U, 12)},
      precomp::CEmitStatus::InvalidControlFlow, "exactly 0, 4, 8, and 12");
  expect_burst_rejection(store_burst_program(),
                         precomp::CEmitStatus::InvalidRequest,
                         "unaligned or its linear fallthrough wraps",
                         kBasePc + 2U);
  expect_burst_rejection(store_burst_program(),
                         precomp::CEmitStatus::InvalidRequest,
                         "linear fallthrough wraps", 0xfffffff0U);
}

}  // namespace

int main() {
  try {
    run_tests();
    std::cout << "C emitter tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "C emitter test failed: " << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
