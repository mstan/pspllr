#include "c_emitter.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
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

constexpr std::uint32_t lwl(const std::uint8_t rt, const std::uint8_t rs,
                            const std::int16_t immediate) {
  return 0x88000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t lwr(const std::uint8_t rt, const std::uint8_t rs,
                            const std::int16_t immediate) {
  return 0x98000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t swl(const std::uint8_t rt, const std::uint8_t rs,
                            const std::int16_t immediate) {
  return 0xa8000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t swr(const std::uint8_t rt, const std::uint8_t rs,
                            const std::int16_t immediate) {
  return 0xb8000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t lwc1(const std::uint8_t ft, const std::uint8_t rs,
                             const std::int16_t immediate) {
  return 0xc4000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(ft) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t swc1(const std::uint8_t ft, const std::uint8_t rs,
                             const std::int16_t immediate) {
  return 0xe4000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(ft) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t lbu(const std::uint8_t rt, const std::uint8_t rs,
                            const std::int16_t immediate) {
  return 0x90000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

// SPECIAL3 INS: supported by the general Main block body predicate and as
// a safe delay slot (see recompiler/c_emitter/c_emitter.cpp `is_linear` /
// `is_safe_delay`, both of which include kIns).
constexpr std::uint32_t ins(const std::uint8_t rt, const std::uint8_t rs,
                            const std::uint8_t msb, const std::uint8_t lsb) {
  return 0x7c000004U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(msb) << 11U) |
         (static_cast<std::uint32_t>(lsb) << 6U);
}

constexpr std::uint32_t lb(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0x80000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t ori(const std::uint8_t rt, const std::uint8_t rs,
                            const std::uint16_t immediate) {
  return 0x34000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) | immediate;
}

constexpr std::uint32_t addu(const std::uint8_t rd,
                             const std::uint8_t rs,
                             const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x21U;
}

constexpr std::uint32_t bit_and(const std::uint8_t rd,
                                const std::uint8_t rs,
                                const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x24U;
}

constexpr std::uint32_t bit_xor(const std::uint8_t rd,
                                const std::uint8_t rs,
                                const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x26U;
}

constexpr std::uint32_t movz(const std::uint8_t rd,
                             const std::uint8_t rs,
                             const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x0aU;
}

constexpr std::uint32_t max_word(const std::uint8_t rd,
                                 const std::uint8_t rs,
                                 const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x2cU;
}

constexpr std::uint32_t lui(const std::uint8_t rt,
                            const std::uint16_t immediate) {
  return 0x3c000000U | (static_cast<std::uint32_t>(rt) << 16U) |
         immediate;
}

constexpr std::uint32_t sll(const std::uint8_t rd,
                            const std::uint8_t rt,
                            const std::uint8_t amount) {
  return (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) |
         (static_cast<std::uint32_t>(amount) << 6U);
}

constexpr std::uint32_t sra(const std::uint8_t rd,
                            const std::uint8_t rt,
                            const std::uint8_t amount) {
  return (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) |
         (static_cast<std::uint32_t>(amount) << 6U) | 0x03U;
}

constexpr std::uint32_t sltu(const std::uint8_t rd,
                             const std::uint8_t rs,
                             const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x2bU;
}

constexpr std::uint32_t slt(const std::uint8_t rd,
                            const std::uint8_t rs,
                            const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x2aU;
}

constexpr std::uint32_t slti(const std::uint8_t rt,
                             const std::uint8_t rs,
                             const std::int16_t immediate) {
  return 0x28000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t subu(const std::uint8_t rd,
                             const std::uint8_t rs,
                             const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x23U;
}

constexpr std::uint32_t beq(const std::uint8_t rs, const std::uint8_t rt,
                            const std::int16_t immediate) {
  return 0x10000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bne(const std::uint8_t rs, const std::uint8_t rt,
                            const std::int16_t immediate) {
  return 0x14000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t beql(const std::uint8_t rs, const std::uint8_t rt,
                             const std::int16_t immediate) {
  return 0x50000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bnel(const std::uint8_t rs, const std::uint8_t rt,
                             const std::int16_t immediate) {
  return 0x54000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bltz(const std::uint8_t rs,
                             const std::int16_t immediate) {
  return 0x04000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bgez(const std::uint8_t rs,
                             const std::int16_t immediate) {
  return 0x04010000U | (static_cast<std::uint32_t>(rs) << 21U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bgtz(const std::uint8_t rs,
                             const std::int16_t immediate) {
  return 0x1c000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bgtzl(const std::uint8_t rs,
                              const std::int16_t immediate) {
  return 0x5c000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t blezl(const std::uint8_t rs,
                              const std::int16_t immediate) {
  return 0x58000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t blez(const std::uint8_t rs,
                             const std::int16_t immediate) {
  return 0x18000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t direct_j(const std::uint32_t target) {
  return 0x08000000U | ((target >> 2U) & 0x03ffffffU);
}

constexpr std::uint32_t direct_jal(const std::uint32_t target) {
  return 0x0c000000U | ((target >> 2U) & 0x03ffffffU);
}

constexpr std::uint32_t jr(const std::uint8_t rs) {
  return (static_cast<std::uint32_t>(rs) << 21U) | 0x08U;
}

constexpr std::uint32_t jalr(const std::uint8_t rd,
                             const std::uint8_t rs) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x09U;
}

constexpr std::uint32_t bltzal(const std::uint8_t rs,
                               const std::int16_t immediate) {
  return 0x04100000U | (static_cast<std::uint32_t>(rs) << 21U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bgezal(const std::uint8_t rs,
                               const std::int16_t immediate) {
  return 0x04110000U | (static_cast<std::uint32_t>(rs) << 21U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bgezall(const std::uint8_t rs,
                                const std::int16_t immediate) {
  return 0x04130000U | (static_cast<std::uint32_t>(rs) << 21U) |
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

std::vector<std::uint32_t> load_burst_program() {
  return {lw(9U, 8U, 0), lw(10U, 8U, 4), lw(11U, 8U, 8),
          lw(12U, 8U, 12)};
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

std::vector<std::uint32_t> cpu_branch_return_block() {
  return {0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U,
          0x27bdfff0U};
}

std::vector<std::uint32_t> cpu_branch_jalr_caller_block() {
  return {0x0e2010eaU, 0x00000000U};
}

std::vector<std::uint32_t> cpu_branch_jalr_entry_block() {
  return {0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
          0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
          0x3c080880U, 0x250843e4U, 0x0100f809U, 0x241f0002U};
}

std::vector<std::uint32_t> cpu_branch_jalr_nonra_entry_block() {
  return {0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c090880U,
          0x25294428U, 0x01201009U, 0x00000000U};
}

std::vector<std::uint32_t> cpu_branch_jalr_nonra_output_block() {
  return {0x00000000U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
          0x2444bb50U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU};
}

std::vector<std::uint32_t> cpu_branch_jalr_nonra_order_entry_block() {
  return {0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c090880U,
          0x2529446cU, 0x01201009U, 0x24020001U};
}

std::vector<std::uint32_t> cpu_branch_jalr_nonra_order_output_block() {
  return {0x00000000U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
          0x2444bb64U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU};
}

std::vector<std::uint32_t> cpu_branch_jalr_alias_entry_block() {
  return {0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c080880U,
          0x250844b4U, 0x01004009U, 0x00000000U};
}

std::vector<std::uint32_t> cpu_branch_jalr_alias_output_block() {
  return {0x24020002U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
          0x2444bb80U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U};
}

std::vector<std::uint32_t> cpu_branch_bltzal_entry_block() {
  return {0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
          0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
          0x2408ffffU, 0x05100004U, 0x241f0002U};
}

std::vector<std::uint32_t> cpu_branch_bltzall_entry_block() {
  return {0xafc20000U, 0x8fc20000U, 0x03e05021U,
          0x2408ffffU, 0x05120004U, 0x241f0002U};
}

std::vector<std::uint32_t> cpu_branch_bgezal_entry_block() {
  return {0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
          0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
          0x24080000U, 0x05110004U, 0x241f0002U};
}

std::vector<std::uint32_t> cpu_branch_bgezall_entry_block() {
  return {0xafc20000U, 0x8fc20000U, 0x03e05021U,
          0x24080000U, 0x05130004U, 0x241f0002U};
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

precomp::CMainBlockRequest main_block_request(
    std::vector<std::uint32_t> words, const std::string& symbol_stem,
    const std::uint32_t base_pc = 0x08808000U) {
  auto identity = cpu_branch_identity();
  identity.symbol_stem = symbol_stem;
  identity.edge = "general-main-block-test";
  return {std::move(words), base_pc, std::move(identity)};
}

void expect_main_block_rejection(
    const precomp::CMainBlockRequest& request,
    const precomp::CEmitStatus status,
    const std::string& diagnostic_fragment) {
  const auto result = precomp::emit_main_block_c(request);
  check(!result.succeeded(),
        "invalid general Main block unexpectedly emitted C: " +
            request.identity.symbol_stem);
  check(result.status == status,
        "invalid general Main block returned the wrong status: " +
            result.diagnostic.message);
  check(result.source.empty(),
        "failed general Main-block emission exposed partial C source");
  check(result.diagnostic.message.find(diagnostic_fragment) !=
            std::string::npos,
        "general Main-block rejection lost its stable reason");
}

void test_general_main_block_emitter() {
  const auto mixed_request = main_block_request(
      {0U, addiu(2U, 1U, -1), addu(5U, 3U, 4U), lui(6U, 0x1234U),
       lw(7U, 6U, -8), sw(7U, 6U, 12), beq(2U, 5U, 3),
       addu(8U, 8U, 0U)},
      "general_main_mixed");
  const auto mixed = precomp::emit_main_block_c(mixed_request);
  const auto mixed_again = precomp::emit_main_block_c(mixed_request);
  check(mixed.succeeded(), mixed.diagnostic.message);
  check(mixed.source == mixed_again.source,
        "general Main block emission was not byte deterministic");
  check(mixed.source.find(
            "static const PspCompiledBlockV1 "
            "psprecomp_general_main_mixed_block") != std::string::npos &&
            mixed.source.find(
                "int psprecomp_generated_general_main_mixed(") !=
                std::string::npos &&
            mixed.source.find(
                "UINT32_C(0x08808000), UINT32_C(0x08808004)") !=
                std::string::npos &&
            mixed.source.find(
                "psprecomp_compiled_execute_main_lw") !=
                std::string::npos &&
            mixed.source.find(
                "psprecomp_compiled_execute_main_sw") !=
                std::string::npos &&
            mixed.source.find(
                "psprecomp_compiled_execute_main_control") !=
                std::string::npos &&
            count_occurrences(
                mixed.source, "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(
                mixed.source, "psprecomp_compiled_execute_main_sw") == 1U &&
            count_occurrences(
                mixed.source, "psprecomp_compiled_execute_main_control") ==
                1U &&
            count_occurrences(
                mixed.source, "psprecomp_compiled_begin_instruction") == 5U &&
            count_occurrences(
                mixed.source, "psprecomp_compiled_retire_linear") == 5U &&
            mixed.source.find("psprecomp_compiled_store(") ==
                std::string::npos &&
            mixed.source.find(
                "psprecomp_compiled_load_word_and_retire(") ==
                std::string::npos &&
            mixed.source.find(
                "psprecomp_compiled_retire_delayed_transfer(") ==
                std::string::npos,
        "general Main block lost exact memory/control ABI isolation");

  const std::array<std::uint32_t, 6U> linear_words{
      0U, addiu(2U, 1U, -1), addu(5U, 3U, 4U),
      lui(6U, 0x1234U), lw(7U, 6U, -8), sw(7U, 6U, 12)};
  for (std::size_t index = 0U; index < linear_words.size(); ++index) {
    const auto request =
        main_block_request({linear_words[index]},
                           "general_linear_" + std::to_string(index));
    const auto result = precomp::emit_main_block_c(request);
    check(result.succeeded(),
          "general Main block rejected linear grammar member " +
              std::to_string(index) + ": " + result.diagnostic.message);
    check(result.source.find("psprecomp_compiled_execute_main_control") ==
                  std::string::npos &&
              result.source.find(
                  "psprecomp_compiled_retire_delayed_transfer") ==
                  std::string::npos,
          "pure linear Main block emitted a control operation");
    if (linear_words[index] == lw(7U, 6U, -8)) {
      check(count_occurrences(
                result.source, "psprecomp_compiled_execute_main_lw") == 1U &&
                result.source.find("psprecomp_compiled_read_gpr") ==
                    std::string::npos,
            "general LW exposed caller-derived operands");
    }
    if (linear_words[index] == sw(7U, 6U, 12)) {
      check(count_occurrences(
                result.source, "psprecomp_compiled_execute_main_sw") == 1U &&
                result.source.find("psprecomp_compiled_read_gpr") ==
                    std::string::npos &&
                result.source.find("psprecomp_compiled_store(") ==
                    std::string::npos,
            "general SW exposed caller-derived operands");
    }
  }

  const std::array<std::uint32_t, 16U> controls{
      direct_j(0x08809000U), direct_jal(0x08809000U), jr(3U),
      jalr(5U, 3U), beq(3U, 4U, 1), bne(3U, 4U, -2),
      bltz(3U, 2), bgez(3U, 2), bgtz(3U, 2), blez(3U, 2),
      0x04620002U, 0x04630002U,
      beql(3U, 4U, 1), bnel(3U, 4U, -2),
      bgtzl(3U, 2), blezl(3U, 2)};
  const std::array<std::uint32_t, 3U> delays{
      0U, addiu(2U, 1U, 1), addu(5U, 3U, 4U)};
  for (std::size_t control = 0U; control < controls.size(); ++control) {
    for (std::size_t delay = 0U; delay < delays.size(); ++delay) {
      const auto request = main_block_request(
          {controls[control], delays[delay]},
          "general_control_" + std::to_string(control) + "_" +
              std::to_string(delay));
      const auto result = precomp::emit_main_block_c(request);
      check(result.succeeded(),
            "general Main CxD matrix rejected member " +
                std::to_string(control) + "/" + std::to_string(delay) +
                ": " + result.diagnostic.message);
      const bool likely = control >= 10U;
      check(count_occurrences(
                result.source,
                "psprecomp_compiled_execute_main_control") ==
                (likely ? 0U : 1U) &&
                count_occurrences(
                    result.source,
                    "psprecomp_compiled_execute_main_likely_branch") ==
                    (likely ? 1U : 0U) &&
                count_occurrences(
                    result.source,
                    "psprecomp_compiled_begin_instruction") == 1U &&
                count_occurrences(
                    result.source,
                    "psprecomp_compiled_retire_linear") == 1U &&
                result.source.find(
                    "psprecomp_compiled_retire_delayed_transfer") ==
                    std::string::npos &&
                (!likely ||
                 (result.source.find(
                      "uint32_t delay_executes = UINT32_C(0);") !=
                      std::string::npos &&
                  result.source.find(
                      "if (delay_executes != UINT32_C(0)) {") !=
                      std::string::npos)),
            "empty-body CxD emitted loose or duplicate control");
    }
  }

  std::vector<std::uint32_t> maximum(256U, addiu(2U, 2U, 1));
  const auto maximum_result = precomp::emit_main_block_c(
      main_block_request(maximum, "general_main_256"));
  check(maximum_result.succeeded(), maximum_result.diagnostic.message);
  check(count_occurrences(maximum_result.source,
                          "psprecomp_compiled_begin_instruction") == 256U &&
            count_occurrences(maximum_result.source,
                              "psprecomp_compiled_retire_linear") == 256U,
        "256-word general Main block was not emitted completely");

  maximum.push_back(addiu(2U, 2U, 1));
  expect_main_block_rejection(
      main_block_request(maximum, "general_main_257"),
      precomp::CEmitStatus::InvalidRequest, "between 1 and 256");
  expect_main_block_rejection(
      main_block_request({}, "general_main_empty"),
      precomp::CEmitStatus::InvalidRequest, "between 1 and 256");

  const auto lui_delay = precomp::emit_main_block_c(
      main_block_request({direct_j(0x08809000U), lui(2U, 1U)},
                         "general_lui_delay"));
  check(lui_delay.succeeded() &&
            lui_delay.source.find(
                "runtime, UINT32_C(0x08808004), "
                "UINT32_C(0x3c020001), exit") != std::string::npos &&
            lui_delay.source.find(
                "runtime, 2U, UINT32_C(0x00010000), exit") !=
                std::string::npos,
        "general Main LUI delay lost its guarded decoded write");
  const auto lw_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), lw(31U, 29U, 4)},
          "general_lw_delay"));
  check(lw_delay.succeeded() &&
            lw_delay.source.find(
                "psprecomp_compiled_execute_main_lw(") !=
                std::string::npos &&
            lw_delay.source.find(
                "UINT32_C(0x8fbf0004), exit") !=
                std::string::npos,
        "general Main LW delay lost its exact guarded helper");
  const auto lwl_body = precomp::emit_main_block_c(
      main_block_request({lwl(2U, 4U, -3)}, "general_lwl_body"));
  const auto lwl_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), lwl(2U, 4U, 3)},
          "general_lwl_delay"));
  check(
      lwl_body.succeeded() && lwl_delay.succeeded() &&
          count_occurrences(
              lwl_body.source,
              "psprecomp_compiled_execute_main_lwl") == 1U &&
          count_occurrences(
              lwl_delay.source,
              "psprecomp_compiled_execute_main_lwl") == 1U &&
          lwl_body.source.find(
              "psprecomp_compiled_execute_main_lwl(\n"
              "          runtime, UINT32_C(0x08808000), "
              "UINT32_C(0x8882fffd), exit)") != std::string::npos &&
          lwl_delay.source.find(
              "psprecomp_compiled_execute_main_lwl(\n"
              "          runtime, UINT32_C(0x08808004), "
              "UINT32_C(0x88820003), exit)") != std::string::npos &&
          lwl_body.source.find("psprecomp_compiled_read_gpr") ==
              std::string::npos &&
          lwl_body.source.find("psprecomp_compiled_write_gpr") ==
              std::string::npos &&
          lwl_body.source.find("psprecomp_compiled_load_word_and_retire") ==
              std::string::npos &&
          lwl_body.source.find("psprecomp_compiled_store(") ==
              std::string::npos &&
          lwl_body.source.find(" << ") == std::string::npos &&
          lwl_body.source.find(" & ~") == std::string::npos &&
          lwl_body.source.find("psprecomp_compiled_execute_main_lwr") ==
              std::string::npos,
      "general Main LWL exposed decoded operands or merge arithmetic");
  const auto lwr_body = precomp::emit_main_block_c(
      main_block_request({lwr(2U, 4U, -3)}, "general_lwr_body"));
  const auto lwr_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), lwr(2U, 4U, 3)},
          "general_lwr_delay"));
  check(
      lwr_body.succeeded() && lwr_delay.succeeded() &&
          count_occurrences(
              lwr_body.source,
              "psprecomp_compiled_execute_main_lwr") == 1U &&
          count_occurrences(
              lwr_delay.source,
              "psprecomp_compiled_execute_main_lwr") == 1U &&
          lwr_body.source.find(
              "psprecomp_compiled_execute_main_lwr(\n"
              "          runtime, UINT32_C(0x08808000), "
              "UINT32_C(0x9882fffd), exit)") != std::string::npos &&
          lwr_delay.source.find(
              "psprecomp_compiled_execute_main_lwr(\n"
              "          runtime, UINT32_C(0x08808004), "
              "UINT32_C(0x98820003), exit)") != std::string::npos &&
          lwr_body.source.find("psprecomp_compiled_read_gpr") ==
              std::string::npos &&
          lwr_body.source.find("psprecomp_compiled_write_gpr") ==
              std::string::npos &&
          lwr_body.source.find("psprecomp_compiled_load_word_and_retire") ==
              std::string::npos &&
          lwr_body.source.find("psprecomp_compiled_store(") ==
              std::string::npos &&
          lwr_body.source.find(" << ") == std::string::npos &&
          lwr_body.source.find(" & ~") == std::string::npos &&
          lwr_body.source.find("psprecomp_compiled_execute_main_lwl") ==
              std::string::npos,
      "general Main LWR exposed decoded operands or merge arithmetic");

  const auto swl_body = precomp::emit_main_block_c(
      main_block_request({swl(2U, 4U, -3)}, "general_swl_body"));
  const auto swl_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), swl(2U, 4U, 3)},
          "general_swl_delay"));
  check(
      swl_body.succeeded() && swl_delay.succeeded() &&
          count_occurrences(
              swl_body.source,
              "psprecomp_compiled_execute_main_swl") == 1U &&
          count_occurrences(
              swl_delay.source,
              "psprecomp_compiled_execute_main_swl") == 1U &&
          swl_body.source.find(
              "psprecomp_compiled_execute_main_swl(\n"
              "          runtime, UINT32_C(0x08808000), "
              "UINT32_C(0xa882fffd), exit)") != std::string::npos &&
          swl_delay.source.find(
              "psprecomp_compiled_execute_main_swl(\n"
              "          runtime, UINT32_C(0x08808004), "
              "UINT32_C(0xa8820003), exit)") != std::string::npos &&
          swl_body.source.find("psprecomp_compiled_read_gpr") ==
              std::string::npos &&
          swl_body.source.find("psprecomp_compiled_write_gpr") ==
              std::string::npos &&
          swl_body.source.find("psprecomp_compiled_store(") ==
              std::string::npos &&
          swl_body.source.find(" << ") == std::string::npos &&
          swl_body.source.find(" >> ") == std::string::npos &&
          swl_body.source.find(" & ~") == std::string::npos &&
          swl_body.source.find("psprecomp_compiled_execute_main_swr") ==
              std::string::npos &&
          swl_body.source.find("psprecomp_compiled_execute_main_lwl") ==
              std::string::npos &&
          swl_body.source.find("psprecomp_compiled_execute_main_lwr") ==
              std::string::npos,
      "general Main SWL exposed decoded operands or merge arithmetic");
  const auto swr_body = precomp::emit_main_block_c(
      main_block_request({swr(2U, 4U, -3)}, "general_swr_body"));
  const auto swr_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), swr(2U, 4U, 3)},
          "general_swr_delay"));
  check(
      swr_body.succeeded() && swr_delay.succeeded() &&
          count_occurrences(
              swr_body.source,
              "psprecomp_compiled_execute_main_swr") == 1U &&
          count_occurrences(
              swr_delay.source,
              "psprecomp_compiled_execute_main_swr") == 1U &&
          swr_body.source.find(
              "psprecomp_compiled_execute_main_swr(\n"
              "          runtime, UINT32_C(0x08808000), "
              "UINT32_C(0xb882fffd), exit)") != std::string::npos &&
          swr_delay.source.find(
              "psprecomp_compiled_execute_main_swr(\n"
              "          runtime, UINT32_C(0x08808004), "
              "UINT32_C(0xb8820003), exit)") != std::string::npos &&
          swr_body.source.find("psprecomp_compiled_read_gpr") ==
              std::string::npos &&
          swr_body.source.find("psprecomp_compiled_write_gpr") ==
              std::string::npos &&
          swr_body.source.find("psprecomp_compiled_store(") ==
              std::string::npos &&
          swr_body.source.find(" << ") == std::string::npos &&
          swr_body.source.find(" >> ") == std::string::npos &&
          swr_body.source.find(" & ~") == std::string::npos &&
          swr_body.source.find("psprecomp_compiled_execute_main_swl") ==
              std::string::npos &&
          swr_body.source.find("psprecomp_compiled_execute_main_lwl") ==
              std::string::npos &&
          swr_body.source.find("psprecomp_compiled_execute_main_lwr") ==
              std::string::npos,
      "general Main SWR exposed decoded operands or merge arithmetic");

  // LWC1/SWC1 are the two executable COP1 memory rows. They lower to one
  // guarded runtime call each, in a body and in a safe delay slot, and no FPR
  // value crosses into generated C.
  const auto lwc1_body = precomp::emit_main_block_c(
      main_block_request({lwc1(2U, 4U, -3)}, "general_lwc1_body"));
  const auto lwc1_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), lwc1(2U, 4U, 3)},
          "general_lwc1_delay"));
  const auto swc1_body = precomp::emit_main_block_c(
      main_block_request({swc1(2U, 4U, -3)}, "general_swc1_body"));
  const auto swc1_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), swc1(2U, 4U, 3)},
          "general_swc1_delay"));
  check(
      lwc1_body.succeeded() && lwc1_delay.succeeded() &&
          swc1_body.succeeded() && swc1_delay.succeeded() &&
          count_occurrences(
              lwc1_body.source,
              "psprecomp_compiled_execute_main_lwc1") == 1U &&
          count_occurrences(
              lwc1_delay.source,
              "psprecomp_compiled_execute_main_lwc1") == 1U &&
          count_occurrences(
              swc1_body.source,
              "psprecomp_compiled_execute_main_swc1") == 1U &&
          count_occurrences(
              swc1_delay.source,
              "psprecomp_compiled_execute_main_swc1") == 1U &&
          lwc1_body.source.find(
              "psprecomp_compiled_execute_main_lwc1(\n"
              "          runtime, UINT32_C(0x08808000), "
              "UINT32_C(0xc482fffd), exit)") != std::string::npos &&
          lwc1_delay.source.find(
              "psprecomp_compiled_execute_main_lwc1(\n"
              "          runtime, UINT32_C(0x08808004), "
              "UINT32_C(0xc4820003), exit)") != std::string::npos &&
          swc1_body.source.find(
              "psprecomp_compiled_execute_main_swc1(\n"
              "          runtime, UINT32_C(0x08808000), "
              "UINT32_C(0xe482fffd), exit)") != std::string::npos &&
          swc1_delay.source.find(
              "psprecomp_compiled_execute_main_swc1(\n"
              "          runtime, UINT32_C(0x08808004), "
              "UINT32_C(0xe4820003), exit)") != std::string::npos &&
          lwc1_body.source.find("psprecomp_compiled_read_gpr") ==
              std::string::npos &&
          lwc1_body.source.find("psprecomp_compiled_write_gpr") ==
              std::string::npos &&
          lwc1_body.source.find("fpr") == std::string::npos &&
          swc1_body.source.find("fpr") == std::string::npos &&
          swc1_body.source.find("psprecomp_compiled_store(") ==
              std::string::npos &&
          lwc1_body.source.find("psprecomp_compiled_execute_main_lw(") ==
              std::string::npos &&
          swc1_body.source.find("psprecomp_compiled_execute_main_sw(") ==
              std::string::npos,
      "general Main COP1 memory rows did not lower to exactly one guarded "
      "runtime call without exposing FPR state");

  // Every executable scalar-COP1 row is admitted alongside the transports:
  // ADD.S, C.EQ.S, and CVT.W.S stand for the arithmetic, comparison, and
  // conversion families, and they lower to the same one guarded transport
  // call in a body and in a safe delay slot. Their corpus-unrepresented
  // operand classes are runtime declines with captured-fetch replay, not
  // grammar rejections, so the grammar must admit the whole row family.
  constexpr std::uint32_t kAddS = UINT32_C(0x46022180);
  constexpr std::uint32_t kCEqS = UINT32_C(0x46022032);
  constexpr std::uint32_t kCvtWS = UINT32_C(0x46002124);
  for (const auto word : {kAddS, kCEqS, kCvtWS}) {
    const auto scalar_body = precomp::emit_main_block_c(
        main_block_request({word}, "general_cop1_scalar_body"));
    const auto scalar_delay = precomp::emit_main_block_c(
        main_block_request({direct_jal(0x08809000U), word},
                           "general_cop1_scalar_delay"));
    check(scalar_body.succeeded() && scalar_delay.succeeded(),
          "general Main block rejected an admitted scalar-COP1 row");
    check(count_occurrences(
              scalar_body.source,
              "psprecomp_compiled_execute_main_cop1_transport") == 1U &&
              count_occurrences(
                  scalar_delay.source,
                  "psprecomp_compiled_execute_main_cop1_transport") == 1U,
          "a scalar-COP1 row did not lower to exactly one guarded call");
    check(scalar_body.source.find("fpr") == std::string::npos &&
              scalar_body.source.find("psprecomp_compiled_read_gpr") ==
                  std::string::npos &&
              scalar_body.source.find("psprecomp_compiled_write_gpr") ==
                  std::string::npos,
          "a scalar-COP1 row exposed register state to generated C");
  }

  // The COP1 transport rows are register-to-register, so they lower to the one
  // guarded transport call in a body and in a safe delay slot, with no register
  // index and no FPR value crossing into generated C.
  constexpr std::uint32_t kMfc1Word = UINT32_C(0x44021800);   // mfc1 v0,$f3
  constexpr std::uint32_t kMtc1Word = UINT32_C(0x44822800);   // mtc1 v0,$f5
  constexpr std::uint32_t kMovSWord = UINT32_C(0x46001906);   // mov.s $f4,$f3
  constexpr std::uint32_t kCfc1Fcr31Word = UINT32_C(0x4442f800);  // cfc1 v0,$31
  constexpr std::uint32_t kCfc1Fcr0Word = UINT32_C(0x44420000);   // cfc1 v0,$0
  constexpr std::uint32_t kCtc1Fcr0Word = UINT32_C(0x44c20000);   // ctc1 v0,$0
  for (const auto word : {kMfc1Word, kMtc1Word, kMovSWord, kCfc1Fcr31Word,
                          kCfc1Fcr0Word, kCtc1Fcr0Word}) {
    const auto transport_body = precomp::emit_main_block_c(
        main_block_request({word}, "general_cop1_transport_body"));
    const auto transport_delay = precomp::emit_main_block_c(
        main_block_request({direct_jal(0x08809000U), word},
                           "general_cop1_transport_delay"));
    check(transport_body.succeeded() && transport_delay.succeeded(),
          "general Main block rejected an admitted COP1 transport row");
    check(count_occurrences(
              transport_body.source,
              "psprecomp_compiled_execute_main_cop1_transport") == 1U &&
              count_occurrences(
                  transport_delay.source,
                  "psprecomp_compiled_execute_main_cop1_transport") == 1U,
          "a COP1 transport row did not lower to exactly one guarded call");
    check(transport_body.source.find("fpr") == std::string::npos &&
              transport_body.source.find("psprecomp_compiled_read_gpr") ==
                  std::string::npos &&
              transport_body.source.find("psprecomp_compiled_write_gpr") ==
                  std::string::npos &&
              transport_body.source.find(
                  "psprecomp_compiled_execute_main_hilo(") ==
                  std::string::npos,
          "a COP1 transport row exposed register state to generated C");
  }

  // Two rows pinned exactly, so a renamed helper or a dropped live word cannot
  // pass on call-count alone.
  const auto mfc1_body = precomp::emit_main_block_c(
      main_block_request({kMfc1Word}, "general_mfc1_body"));
  const auto movs_delay = precomp::emit_main_block_c(
      main_block_request({direct_jal(0x08809000U), kMovSWord},
                         "general_movs_delay"));
  check(mfc1_body.succeeded() &&
            mfc1_body.source.find(
                "psprecomp_compiled_execute_main_cop1_transport(\n"
                "          runtime, UINT32_C(0x08808000), "
                "UINT32_C(0x44021800), exit)") != std::string::npos,
        "general Main MFC1 did not pin its guarded call and live word");
  check(movs_delay.succeeded() &&
            movs_delay.source.find(
                "psprecomp_compiled_execute_main_cop1_transport(\n"
                "          runtime, UINT32_C(0x08808004), "
                "UINT32_C(0x46001906), exit)") != std::string::npos,
        "general Main MOV.S delay did not pin its guarded call and live word");

  // CTC1 to FCR31 is admitted like the rest of the scalar-COP1 families: its
  // write-mask semantics are corpus-proven (fpu_math.hpp's
  // kFcr31ProvenWritableMask) and a write that would arm an exception-enable
  // bit declines in the runtime with captured-fetch replay (HW-FPU-001), so
  // the grammar admits it in both positions exactly like its encoding
  // siblings.
  {
    constexpr std::uint32_t kCtc1Fcr31Word = UINT32_C(0x44c2f800);
    const auto ctc1_body = precomp::emit_main_block_c(
        main_block_request({kCtc1Fcr31Word}, "general_ctc1_fcr31_body"));
    const auto ctc1_delay = precomp::emit_main_block_c(
        main_block_request({direct_jal(0x08809000U), kCtc1Fcr31Word},
                           "general_ctc1_fcr31_delay"));
    check(ctc1_body.succeeded() && ctc1_delay.succeeded() &&
              count_occurrences(
                  ctc1_body.source,
                  "psprecomp_compiled_execute_main_cop1_transport") == 1U &&
              count_occurrences(
                  ctc1_delay.source,
                  "psprecomp_compiled_execute_main_cop1_transport") == 1U,
          "admitted CTC1 FCR31 did not lower to exactly one guarded call");
  }

  // The COP1 branches are terminals: BC1F/BC1T lower to the one guarded
  // non-likely control call with an unconditional delay slot, and BC1FL/BC1TL
  // lower to the guarded likely-branch call whose delay executes only when
  // the runtime's decision says so. Generated C supplies no FCC0 condition
  // and no target claim.
  {
    constexpr std::uint32_t kBc1t = UINT32_C(0x45010003);   // bc1t +3
    constexpr std::uint32_t kBc1tl = UINT32_C(0x45030007);  // bc1tl +7
    const auto bc1t_body = precomp::emit_main_block_c(
        main_block_request({kBc1t, 0U}, "general_bc1t_body"));
    const auto bc1tl_body = precomp::emit_main_block_c(
        main_block_request({kBc1tl, 0U}, "general_bc1tl_body"));
    check(bc1t_body.succeeded() &&
              count_occurrences(bc1t_body.source,
                                "psprecomp_compiled_execute_main_control") ==
                  1U &&
              bc1t_body.source.find("fcr31") == std::string::npos &&
              bc1t_body.source.find("0x00800000") == std::string::npos,
          "BC1T terminal did not lower to exactly one guarded control call");
    check(bc1tl_body.succeeded() &&
              count_occurrences(
                  bc1tl_body.source,
                  "psprecomp_compiled_execute_main_likely_branch") == 1U &&
              bc1tl_body.source.find("delay_executes") != std::string::npos &&
              bc1tl_body.source.find("fcr31") == std::string::npos,
          "BC1TL terminal did not lower to the guarded likely-branch call");
  }

  // The COP0 control-bank rows are linear body and safe-delay instructions,
  // admitted only for control index 13 (uOFW's COP0_CTRL_IS_INTERRUPT): both
  // directions lower to the one guarded control-bank call, while any other
  // index stays rejected so census attribution keeps pointing at the
  // hardware-queued rows. Generated C supplies no control-index claim.
  {
    constexpr std::uint32_t kCfc0Ctrl13 = UINT32_C(0x40426800);
    constexpr std::uint32_t kCtc0Ctrl13 = UINT32_C(0x40c26800);
    constexpr std::uint32_t kCfc0Ctrl12 = UINT32_C(0x40426000);
    const auto cfc0_body = precomp::emit_main_block_c(
        main_block_request({kCfc0Ctrl13}, "general_cfc0_ctrl13_body"));
    const auto ctc0_delay = precomp::emit_main_block_c(
        main_block_request({direct_jal(0x08809000U), kCtc0Ctrl13},
                           "general_ctc0_ctrl13_delay"));
    check(cfc0_body.succeeded() &&
              count_occurrences(
                  cfc0_body.source,
                  "psprecomp_compiled_execute_main_cop0_control") == 1U,
          "CFC0 index-13 did not lower to exactly one guarded call");
    check(ctc0_delay.succeeded() &&
              count_occurrences(
                  ctc0_delay.source,
                  "psprecomp_compiled_execute_main_cop0_control") == 1U,
          "CTC0 index-13 delay did not lower to exactly one guarded call");
    const auto cfc0_ctrl12 = precomp::emit_main_block_c(
        main_block_request({kCfc0Ctrl12}, "general_cfc0_ctrl12_body"));
    check(!cfc0_ctrl12.succeeded(),
          "general Main block admitted an unmodeled control index");
  }

  // An exception terminal in the branch delay slot is architecturally legal:
  // the delay lowers to the dedicated exception operation, which derives EPC
  // at the owning branch and Cause.BD from the live frontier. Under a likely
  // branch it sits inside the taken-delay guard; SYNC stays refused as a
  // delay by design.
  {
    constexpr std::uint32_t kBeqWord = UINT32_C(0x10220002);
    constexpr std::uint32_t kBeqlWord = UINT32_C(0x50220002);
    constexpr std::uint32_t kBreakWord = UINT32_C(0x000001cd);
    constexpr std::uint32_t kSyncWord = UINT32_C(0x0000000f);
    const auto beq_break = precomp::emit_main_block_c(
        main_block_request({kBeqWord, kBreakWord}, "general_beq_break_delay"));
    check(beq_break.succeeded() &&
              count_occurrences(
                  beq_break.source,
                  "psprecomp_compiled_execute_main_control") == 1U &&
              count_occurrences(
                  beq_break.source,
                  "psprecomp_compiled_execute_main_exception") == 1U,
        "BEQ with a BREAK delay did not lower to control plus exception");
    const auto beql_break =
        precomp::emit_main_block_c(
            main_block_request({kBeqlWord, kBreakWord},
                               "general_beql_break_delay"));
    check(beql_break.succeeded() &&
              beql_break.source.find("delay_executes") != std::string::npos &&
              count_occurrences(
                  beql_break.source,
                  "psprecomp_compiled_execute_main_exception") == 1U,
        "BEQL with a BREAK delay lost its taken-delay guard");
    const auto beq_sync = precomp::emit_main_block_c(
        main_block_request({kBeqWord, kSyncWord}, "general_beq_sync_delay"));
    check(!beq_sync.succeeded(),
          "SYNC was admitted as a branch delay slot");
  }

  // The inline integer rows that the shared begin/retire path executes
  // generically lower to exactly one begin plus one retire, and the trapping
  // immediate ADDI lowers to the guarded trapping-arithmetic call.
  {
    struct InlineIntegerCase final {
      std::uint32_t word;
      const char* semantic_fragment;
      const char* diagnostic;
    };
    constexpr InlineIntegerCase kInlineCases[] = {
        {UINT32_C(0x00853046),
         "(right & UINT32_C(31)) == UINT32_C(0) ? left : "
         "(left >> (right & UINT32_C(31))) | "
         "(left << (UINT32_C(32) - (right & UINT32_C(31))))",
         "ROTRV did not emit a variable rotate"},
        {UINT32_C(0x00c01016),
         "while (right < UINT32_C(32) && (((left >> "
         "(UINT32_C(31) - right)) & UINT32_C(1)) == UINT32_C(0))) ++right;",
         "CLZ did not emit a leading-zero count"},
        {UINT32_C(0x00c01817),
         "while (right < UINT32_C(32) && (((left >> "
         "(UINT32_C(31) - right)) & UINT32_C(1)) != UINT32_C(0))) ++right;",
         "CLO did not emit a leading-one count"},
        {UINT32_C(0x7c021d20), "UINT32_C(0x55555555)",
         "BITREV did not emit bit reversal"},
        {UINT32_C(0x7c0218a0), "UINT32_C(0xff00ff00)",
         "WSBH did not emit halfword byte swapping"},
    };
    for (const auto& row : kInlineCases) {
      const auto body = precomp::emit_main_block_c(
          main_block_request({row.word}, "general_inline_integer_body"));
      check(body.succeeded() &&
                count_occurrences(body.source,
                                  "psprecomp_compiled_begin_instruction") ==
                    1U &&
                count_occurrences(
                    body.source, "psprecomp_compiled_retire_linear") == 1U,
          std::string(row.diagnostic) +
              " (expected one guarded begin plus one retire)");
      check(body.source.find(row.semantic_fragment) != std::string::npos,
            row.diagnostic);
      const auto delay = precomp::emit_main_block_c(main_block_request(
          {direct_jal(0x08809000U), row.word},
          "general_inline_integer_delay"));
      check(delay.succeeded(),
            std::string(row.diagnostic) +
                " was refused as a safe delay slot: " +
                delay.diagnostic.message);
    }
    constexpr std::uint32_t kAddi = UINT32_C(0x2042ffff);  // addi v0,at,-1
    const auto addi_body = precomp::emit_main_block_c(
        main_block_request({kAddi}, "general_addi_trapping_body"));
    check(addi_body.succeeded() &&
              count_occurrences(
                  addi_body.source,
                  "psprecomp_compiled_execute_main_trapping_arith") == 1U,
        "ADDI did not lower to exactly one guarded trapping call");
  }

  // SYNC is a terminal because its memory-ordering barrier revokes the block's
  // own dispatch authority. It must be the final instruction, and the barrier
  // operation is the block epilogue: no psprecomp_compiled_leave may follow it,
  // because leave would demand the authority the barrier surrendered.
  {
    constexpr std::uint32_t kSync = UINT32_C(0x0000000f);
    const auto sync_only = precomp::emit_main_block_c(
        main_block_request({kSync}, "general_sync_only"));
    const auto sync_after_linear = precomp::emit_main_block_c(
        main_block_request({addiu(2U, 0U, 7), kSync},
                           "general_sync_after_linear"));
    check(sync_only.succeeded() && sync_after_linear.succeeded(),
          "general Main block rejected SYNC as its final instruction");
    check(sync_only.source.find(
              "return psprecomp_compiled_execute_main_barrier(\n"
              "          runtime, UINT32_C(0x08808000), "
              "UINT32_C(0x0000000f), exit);") != std::string::npos,
          "general Main SYNC did not pin its guarded barrier epilogue");
    check(sync_only.source.find("psprecomp_compiled_leave") ==
                  std::string::npos &&
              sync_after_linear.source.find("psprecomp_compiled_leave") ==
                  std::string::npos,
          "a SYNC-terminated block still called leave after surrendering "
          "dispatch authority");
    check(count_occurrences(
              sync_after_linear.source,
              "psprecomp_compiled_execute_main_barrier") == 1U,
          "SYNC did not lower to exactly one guarded barrier operation");

    // A SYNC that is not final would leave instructions that could never retire
    // under the revoked authority, and it is not a safe delay either.
    const auto sync_not_final = precomp::emit_main_block_c(
        main_block_request({kSync, addiu(2U, 0U, 7)},
                           "general_sync_not_final"));
    const auto sync_in_delay = precomp::emit_main_block_c(
        main_block_request({direct_jal(0x08809000U), kSync},
                           "general_sync_in_delay"));
    check(!sync_not_final.succeeded() && !sync_in_delay.succeeded(),
          "general Main block admitted SYNC outside the final terminal slot");

    // The rooted planner reaches this grammar through plan_main_block_prefix,
    // which asks for terminal transfer evidence; emit_main_block_c does not.
    // Admitting SYNC in the grammar alone therefore left the planner still
    // rejecting it for lacking evidence, and the corpus census caught what the
    // emission tests above could not. Pin the evidence here so that gap between
    // the two entry points cannot reopen silently.
    const auto planned = precomp::plan_main_block_prefix(main_block_request(
        {addiu(2U, 0U, 7), kSync, addiu(3U, 0U, 9)}, "general_sync_planned"));
    check(planned.succeeded(),
          std::string("prefix planner rejected a SYNC-terminated window: ") +
              planned.validation.diagnostic.message);
    check(planned.terminal.has_value(),
          "prefix planner produced no terminal evidence for SYNC");
    check(planned.terminal->kind == precomp::CMainTerminalKind::Barrier,
          "SYNC did not report the barrier terminal kind");
    check(planned.request.words.size() == 2U,
          "prefix planner did not stop the block at the SYNC");
    // No delay slot separates a barrier terminal from its successor, so the
    // fallthrough is terminal_pc + 4 rather than the branches' terminal_pc + 8.
    check(planned.terminal->terminal_pc == UINT32_C(0x08808004) &&
              planned.terminal->fallthrough_pc.has_value() &&
              *planned.terminal->fallthrough_pc == UINT32_C(0x08808008),
          "SYNC barrier evidence did not report the pc+4 fallthrough successor");
    check(!planned.terminal->direct_target_pc.has_value() &&
              !planned.terminal->link_continuation_pc.has_value(),
          "SYNC barrier evidence invented a transfer target or link");
  }

  // ROTR and WSBW are pure GPR arithmetic, so they lower to inline generated C
  // like SRL and SEB rather than to a guarded runtime call. Both words below are
  // the real ones the firmware corpus roots on.
  {
    constexpr std::uint32_t kRotr = UINT32_C(0x00231fc2);   // rotr v1,v1,31
    constexpr std::uint32_t kWsbw = UINT32_C(0x7c0358e0);   // wsbw t3,v1
    const auto rotr_body = precomp::emit_main_block_c(
        main_block_request({kRotr}, "general_rotr_body"));
    const auto rotr_delay = precomp::emit_main_block_c(main_block_request(
        {direct_jal(0x08809000U), kRotr}, "general_rotr_delay"));
    const auto wsbw_body = precomp::emit_main_block_c(
        main_block_request({kWsbw}, "general_wsbw_body"));
    const auto wsbw_delay = precomp::emit_main_block_c(main_block_request(
        {direct_jal(0x08809000U), kWsbw}, "general_wsbw_delay"));
    check(rotr_body.succeeded() && rotr_delay.succeeded() &&
              wsbw_body.succeeded() && wsbw_delay.succeeded(),
          "general Main block rejected ROTR or WSBW");
    // A rotate by 31 becomes a right shift of 31 or-ed with a left shift of 1.
    // The complement must never be emitted as a shift by 32, which is undefined.
    check(rotr_body.source.find(
              "runtime, 3U, (left >> 31U) | (left << 1U), exit)") !=
              std::string::npos,
          "general Main ROTR did not lower to the pinned inline rotate");
    // A rotate by zero must lower to the identity. The general form would
    // complement to a shift by 32, which is undefined behaviour in C rather
    // than a merely different value, so this case cannot share that path.
    const auto rotr_zero = precomp::emit_main_block_c(main_block_request(
        {UINT32_C(0x00231802)}, "general_rotr_zero"));  // rotr v1,v1,0
    check(rotr_zero.succeeded() &&
              rotr_zero.source.find("runtime, 3U, left, exit)") !=
                  std::string::npos &&
              rotr_zero.source.find("<< 32U") == std::string::npos,
          "general Main ROTR by zero did not lower to the identity");
    check(wsbw_body.source.find(
              "runtime, 11U, ((left & UINT32_C(0x000000ff)) << 24U)") !=
              std::string::npos,
          "general Main WSBW did not lower to the pinned inline byte reversal");
    // Neither may become a guarded call, and neither may borrow the other's
    // helper: they are arithmetic, not runtime operations.
    check(rotr_body.source.find("psprecomp_compiled_execute_main_") ==
                  std::string::npos &&
              wsbw_body.source.find("psprecomp_compiled_execute_main_") ==
                  std::string::npos,
          "ROTR or WSBW lowered to a guarded runtime operation");
  }

  // The COP0 control reads do the opposite: each lowers to the one guarded
  // control-read call, because the value comes from runtime-owned COP0 state and
  // the access is privilege gated.
  {
    constexpr std::uint32_t kMfc0Status = UINT32_C(0x40026000);
    constexpr std::uint32_t kMfc0Epc = UINT32_C(0x40067000);
    constexpr std::uint32_t kMtc0Epc = UINT32_C(0x40827000);
    for (const auto word : {kMfc0Status, kMfc0Epc}) {
      const auto body = precomp::emit_main_block_c(
          main_block_request({word}, "general_cop0_read_body"));
      const auto delay = precomp::emit_main_block_c(main_block_request(
          {direct_jal(0x08809000U), word}, "general_cop0_read_delay"));
      check(body.succeeded() && delay.succeeded(),
            "general Main block rejected an admitted COP0 control read");
      check(count_occurrences(
                body.source,
                "psprecomp_compiled_execute_main_cop0_read") == 1U &&
                count_occurrences(
                    delay.source,
                    "psprecomp_compiled_execute_main_cop0_read") == 1U,
            "a COP0 control read did not lower to exactly one guarded call");
      check(body.source.find("psprecomp_compiled_write_gpr") ==
                std::string::npos,
            "a COP0 control read exposed its destination to generated C");
    }
    const auto cop0_pinned = precomp::emit_main_block_c(
        main_block_request({kMfc0Status}, "general_cop0_pin"));
    check(cop0_pinned.succeeded() &&
              cop0_pinned.source.find(
                  "psprecomp_compiled_execute_main_cop0_read(\n"
                  "          runtime, UINT32_C(0x08808000), "
                  "UINT32_C(0x40026000), exit)") != std::string::npos,
          "general Main COP0 read did not pin its guarded call and live word");

    // MTC0 to EPC is executable in the ISA but writes COP0 state, which has no
    // atomic staging path yet, so it must stay rejected rather than be folded
    // into the read operation.
    const auto write_body = precomp::emit_main_block_c(
        main_block_request({kMtc0Epc}, "general_mtc0_epc_body"));
    const auto write_delay = precomp::emit_main_block_c(main_block_request(
        {direct_jal(0x08809000U), kMtc0Epc}, "general_mtc0_epc_delay"));
    check(!write_body.succeeded() && !write_delay.succeeded(),
          "general Main block admitted an MTC0 COP0 write");
  }

  // Trapping ADD and SUB are guarded rather than inlined, because they can
  // raise ArithmeticOverflow and the runtime owns both that decision and the
  // decline that hands entry to the interpreter. Their non-trapping ADDU and
  // SUBU counterparts stay inline, which is the distinction to pin.
  {
    constexpr std::uint32_t kSub = UINT32_C(0x00851022);   // sub v0,a0,a1
    constexpr std::uint32_t kAdd = UINT32_C(0x00851020);   // add v0,a0,a1
    constexpr std::uint32_t kAddu = UINT32_C(0x00851021);  // addu v0,a0,a1
    for (const auto word : {kSub, kAdd}) {
      const auto body = precomp::emit_main_block_c(
          main_block_request({word}, "general_trapping_body"));
      const auto delay = precomp::emit_main_block_c(main_block_request(
          {direct_jal(0x08809000U), word}, "general_trapping_delay"));
      check(body.succeeded() && delay.succeeded(),
            "general Main block rejected a trapping ADD or SUB");
      check(count_occurrences(
                body.source,
                "psprecomp_compiled_execute_main_trapping_arith") == 1U &&
                count_occurrences(
                    delay.source,
                    "psprecomp_compiled_execute_main_trapping_arith") == 1U,
            "a trapping row did not lower to exactly one guarded call");
      // The overflow test and the operand reads belong to the runtime; no
      // arithmetic may be inlined for these rows.
      check(body.source.find("psprecomp_compiled_read_gpr") ==
                    std::string::npos &&
                body.source.find("psprecomp_compiled_write_gpr") ==
                    std::string::npos,
            "a trapping row exposed its operands or result to generated C");
    }
    const auto addu_body = precomp::emit_main_block_c(
        main_block_request({kAddu}, "general_addu_body"));
    check(addu_body.succeeded() &&
              addu_body.source.find(
                  "psprecomp_compiled_execute_main_trapping_arith") ==
                  std::string::npos &&
              addu_body.source.find("psprecomp_compiled_write_gpr") !=
                  std::string::npos,
          "non-trapping ADDU stopped being inlined");
  }

  // INS (SPECIAL3 0x7C000004) is supported in a general Main block body and
  // as a safe delay slot. It reads both rs and rt before writing rt, and
  // emits inline generated arithmetic like EXT (no runtime helper
  // indirection). Masks below are derived by hand from msb/lsb, not copied
  // from the emitter.
  const auto ins_body = precomp::emit_main_block_c(
      main_block_request({ins(2U, 3U, 7U, 4U)}, "general_ins_body"));
  check(ins_body.succeeded(), ins_body.diagnostic.message);
  check(
      count_occurrences(
          ins_body.source, "psprecomp_compiled_read_gpr") == 2U &&
          count_occurrences(
              ins_body.source, "psprecomp_compiled_write_gpr") == 1U &&
          ins_body.source.find(
              "psprecomp_compiled_read_gpr(runtime, 3U, &left, exit)) "
              "return 0;\n"
              "  if (!psprecomp_compiled_read_gpr(runtime, 2U, &right, "
              "exit)) return 0;\n"
              "  if (!psprecomp_compiled_write_gpr(\n"
              "          runtime, 2U, (right & UINT32_C(0xffffff0f)) | "
              "((left << 4U) & UINT32_C(0x000000f0)), exit)) return "
              "0;\n") != std::string::npos,
      "general Main INS body lost its inline read/read/write bitfield "
      "merge (msb=7, lsb=4 => size=4, mask=0x000000f0)");

  // rs == rt: both reads target the same register before the single write.
  const auto ins_rs_eq_rt = precomp::emit_main_block_c(main_block_request(
      {ins(5U, 5U, 15U, 8U)}, "general_ins_rs_eq_rt"));
  check(ins_rs_eq_rt.succeeded(), ins_rs_eq_rt.diagnostic.message);
  check(
      count_occurrences(
          ins_rs_eq_rt.source, "psprecomp_compiled_read_gpr") == 2U &&
          count_occurrences(
              ins_rs_eq_rt.source, "psprecomp_compiled_write_gpr") == 1U &&
          ins_rs_eq_rt.source.find(
              "psprecomp_compiled_read_gpr(runtime, 5U, &left, exit)) "
              "return 0;\n"
              "  if (!psprecomp_compiled_read_gpr(runtime, 5U, &right, "
              "exit)) return 0;\n"
              "  if (!psprecomp_compiled_write_gpr(\n"
              "          runtime, 5U, (right & UINT32_C(0xffff00ff)) | "
              "((left << 8U) & UINT32_C(0x0000ff00)), exit)) return "
              "0;\n") != std::string::npos,
      "general Main INS with rs == rt lost the read-both-then-write-once "
      "ordering (msb=15, lsb=8 => size=8, mask=0x0000ff00)");

  // Full-width field: lsb == 0, msb == 31, size == 32 exercises the
  // numeric_limits guard instead of an undefined 1u << 32 shift.
  const auto ins_full_width = precomp::emit_main_block_c(main_block_request(
      {ins(6U, 7U, 31U, 0U)}, "general_ins_full_width"));
  check(ins_full_width.succeeded(), ins_full_width.diagnostic.message);
  check(
      ins_full_width.source.find(
          "psprecomp_compiled_read_gpr(runtime, 7U, &left, exit)) "
          "return 0;\n"
          "  if (!psprecomp_compiled_read_gpr(runtime, 6U, &right, "
          "exit)) return 0;\n"
          "  if (!psprecomp_compiled_write_gpr(\n"
          "          runtime, 6U, (right & UINT32_C(0x00000000)) | "
          "((left << 0U) & UINT32_C(0xffffffff)), exit)) return 0;\n") !=
          std::string::npos,
      "general Main INS full-width field lost the all-ones mask from the "
      "size==32 guard");

  // INS is a safe delay slot: both source registers are read and the
  // merge write happens at the delay-slot PC.
  const auto ins_delay = precomp::emit_main_block_c(main_block_request(
      {direct_jal(0x08809000U), ins(2U, 4U, 7U, 3U)}, "general_ins_delay"));
  check(ins_delay.succeeded(), ins_delay.diagnostic.message);
  check(
      ins_delay.source.find(
          "psprecomp_compiled_read_gpr(runtime, 4U, &left, exit)) "
          "return 0;\n"
          "  if (!psprecomp_compiled_read_gpr(runtime, 2U, &right, "
          "exit)) return 0;\n"
          "  if (!psprecomp_compiled_write_gpr(\n"
          "          runtime, 2U, (right & UINT32_C(0xffffff07)) | "
          "((left << 3U) & UINT32_C(0x000000f8)), exit)) return 0;\n") !=
          std::string::npos,
      "general Main INS delay slot lost its inline bitfield merge "
      "(msb=7, lsb=3 => size=5, mask=0x000000f8)");

  // msb < lsb is architecturally UNPREDICTABLE and must fail closed with
  // the offending PC and raw word, in both body and delay-slot position.
  expect_main_block_rejection(
      main_block_request(
          {ins(2U, 4U, 3U, 7U)}, "general_ins_unpredictable_body"),
      precomp::CEmitStatus::DecodeRejected,
      "INS bitfield range is architecturally UNPREDICTABLE");
  const auto ins_unpredictable_body = precomp::emit_main_block_c(
      main_block_request(
          {ins(2U, 4U, 3U, 7U)},
          "general_ins_unpredictable_body_evidence"));
  check(!ins_unpredictable_body.succeeded() &&
            ins_unpredictable_body.status ==
                precomp::CEmitStatus::DecodeRejected &&
            ins_unpredictable_body.diagnostic.pc == UINT32_C(0x08808000) &&
            ins_unpredictable_body.diagnostic.raw_word ==
                ins(2U, 4U, 3U, 7U),
        "general Main INS unpredictable-range body rejection lost the "
        "offending PC or word");

  expect_main_block_rejection(
      main_block_request(
          {direct_jal(0x08809000U), ins(2U, 4U, 3U, 7U)},
          "general_ins_unpredictable_delay"),
      precomp::CEmitStatus::DecodeRejected,
      "INS bitfield range is architecturally UNPREDICTABLE");
  const auto ins_unpredictable_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), ins(2U, 4U, 3U, 7U)},
          "general_ins_unpredictable_delay_evidence"));
  check(!ins_unpredictable_delay.succeeded() &&
            ins_unpredictable_delay.status ==
                precomp::CEmitStatus::DecodeRejected &&
            ins_unpredictable_delay.diagnostic.pc ==
                UINT32_C(0x08808004) &&
            ins_unpredictable_delay.diagnostic.raw_word ==
                ins(2U, 4U, 3U, 7U),
        "general Main INS unpredictable-range delay rejection lost the "
        "offending PC or word");

  // CFC0 (COP0 control-from, rs=2) was promoted with the COP0 control-bank
  // tranche: control index 13 -- uOFW's COP0_CTRL_IS_INTERRUPT, the word that
  // used to block firmware discovery here -- lowers through the guarded
  // cop0_control call, while any other index stays outside the general Main
  // block slice so census attribution keeps pointing at the hardware-queued
  // rows. The runtime re-derives the index and declines non-13 words, so the
  // grammar and the operation cannot disagree dangerously.
  {
    const auto cfc0_ctrl13 = precomp::emit_main_block_c(
        main_block_request({0x40456800U}, "general_cfc0_ctrl13_body"));
    check(cfc0_ctrl13.succeeded() &&
              count_occurrences(
                  cfc0_ctrl13.source,
                  "psprecomp_compiled_execute_main_cop0_control") == 1U,
        "the firmware CFC0 index-13 word did not lower to exactly one "
        "guarded control-bank call");
    const auto cfc0_other = precomp::emit_main_block_c(
        main_block_request({0x40444000U}, "general_cfc0_ctrl8_body"));
    check(!cfc0_other.succeeded() &&
              cfc0_other.diagnostic.raw_word == UINT32_C(0x40444000),
        "a non-13 COP0 control index was admitted by the general Main "
        "block grammar");
  }

  const auto subu_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_j(0x08809000U), subu(2U, 4U, 2U)},
          "general_subu_delay"));
  check(subu_delay.succeeded() &&
            subu_delay.source.find(
                "runtime, 2U, left - right, exit") !=
                std::string::npos,
        "general Main SUBU delay lost its decoded subtraction");
  const auto sw_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), sw(31U, 29U, 4)},
          "general_sw_delay"));
  check(sw_delay.succeeded() &&
            sw_delay.source.find(
                "psprecomp_compiled_execute_main_sw(") !=
                std::string::npos &&
            sw_delay.source.find(
                "UINT32_C(0xafbf0004), exit") !=
                std::string::npos,
        "general Main SW delay lost its exact guarded helper");
  const auto likely_sw_delay = precomp::emit_main_block_c(
      main_block_request(
          {beql(1U, 2U, 1), sw(31U, 29U, 4)},
          "general_likely_sw_delay"));
  check(likely_sw_delay.succeeded() &&
            likely_sw_delay.source.find(
                "if (delay_executes != UINT32_C(0)) {") !=
                std::string::npos &&
            likely_sw_delay.source.find(
                "psprecomp_compiled_execute_main_sw(") !=
                std::string::npos,
        "general Main likely SW delay lost its taken-only exact helper");
  expect_main_block_rejection(
      main_block_request(
          {direct_j(0x08809000U), direct_jal(0x08809000U)},
          "general_control_delay"),
      precomp::CEmitStatus::InvalidControlFlow,
      "control instruction is unsafe");

  expect_main_block_rejection(
      main_block_request(
          {direct_j(0x08809000U), 0U, addiu(2U, 2U, 1)},
          "general_early_control"),
      precomp::CEmitStatus::InvalidControlFlow,
      "exactly once immediately before");
  expect_main_block_rejection(
      main_block_request(
          {addiu(2U, 2U, 1), direct_j(0x08809000U), 0U,
           addiu(3U, 3U, 1)},
          "general_interior_control"),
      precomp::CEmitStatus::InvalidControlFlow,
      "exactly once immediately before");
  expect_main_block_rejection(
      main_block_request(
          {addiu(2U, 2U, 1), direct_j(0x08809000U), 0U,
           direct_jal(0x08809000U), 0U},
          "general_extra_control"),
      precomp::CEmitStatus::InvalidControlFlow,
      "exactly once immediately before");
  expect_main_block_rejection(
      main_block_request({direct_j(0x08809000U)}, "general_missing_delay"),
      precomp::CEmitStatus::InvalidControlFlow,
      "no architectural delay slot");

  const auto syscall_terminal = precomp::emit_main_block_c(
      main_block_request({0x00048d0cU}, "general_exception_syscall"));
  const auto break_terminal = precomp::emit_main_block_c(
      main_block_request({0x000d158dU}, "general_exception_break"));
  check(syscall_terminal.succeeded() && break_terminal.succeeded() &&
            count_occurrences(
                syscall_terminal.source,
                "psprecomp_compiled_execute_main_exception") == 1U &&
            count_occurrences(
                break_terminal.source,
                "psprecomp_compiled_execute_main_exception") == 1U &&
            syscall_terminal.source.find(
                "UINT32_C(0x00048d0c), exit") != std::string::npos &&
            break_terminal.source.find(
                "UINT32_C(0x000d158d), exit") != std::string::npos,
        "general Main exception terminal lost its exact guarded helper");
  expect_main_block_rejection(
      main_block_request({0xffffffffU}, "general_decode_reject"),
      precomp::CEmitStatus::DecodeRejected, "decode rejected");
  // MFC0 Count is executable in the interpreter when a guest-clock seed exists,
  // but the C emitter deliberately has no compiled lowering for it.
  expect_main_block_rejection(
      main_block_request({0x40024800U}, "general_mfc0_count_reject"),
      precomp::CEmitStatus::UnsupportedInstruction,
      "outside the general Main block slice");
  expect_main_block_rejection(
      main_block_request({0x40824800U}, "general_mtc0_count_reject"),
      precomp::CEmitStatus::UnsupportedInstruction,
      "outside the general Main block slice");
  expect_main_block_rejection(
      main_block_request({0x40825800U}, "general_mtc0_compare_reject"),
      precomp::CEmitStatus::UnsupportedInstruction,
      "outside the general Main block slice");
  expect_main_block_rejection(
      main_block_request({0x4082c800U}, "general_mtc0_ebase_reject"),
      precomp::CEmitStatus::UnsupportedInstruction,
      "outside the general Main block slice");
  const auto sll_result = precomp::emit_main_block_c(
      main_block_request({sll(7U, 2U, 10U)}, "general_sll"));
  check(sll_result.succeeded() &&
            sll_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 2U, &left, exit)") !=
                std::string::npos &&
            sll_result.source.find(
                "runtime, 7U, left << 10U, exit") !=
                std::string::npos,
        "general Main SLL lost its decoded source, destination, or shift");
  const auto sllv_result = precomp::emit_main_block_c(
      main_block_request({0x00c23804U}, "general_sllv"));
  check(sllv_result.succeeded() &&
            sllv_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 2U, &left, exit)") !=
                std::string::npos &&
            sllv_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 6U, &right, exit)") !=
                std::string::npos &&
            sllv_result.source.find(
                "runtime, 7U, left << (right & UINT32_C(31)), exit") !=
                std::string::npos,
        "general Main SLLV lost value-before-destination semantics");
  const auto or_result = precomp::emit_main_block_c(
      main_block_request({0x00a72825U}, "general_or"));
  check(or_result.succeeded() &&
            or_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 5U, &left, exit)") !=
                std::string::npos &&
            or_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 7U, &right, exit)") !=
                std::string::npos &&
            or_result.source.find(
                "runtime, 5U, left | right, exit") !=
                std::string::npos,
        "general Main OR lost source-before-aliased-destination semantics");
  const auto nor_result = precomp::emit_main_block_c(
      main_block_request({0x00071027U}, "general_nor"));
  check(nor_result.succeeded() &&
            nor_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 0U, &left, exit)") !=
                std::string::npos &&
            nor_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 7U, &right, exit)") !=
                std::string::npos &&
            nor_result.source.find(
                "runtime, 2U, ~(left | right), exit") !=
                std::string::npos,
        "general Main NOR lost its exact complement");
  const auto srl_result = precomp::emit_main_block_c(
      main_block_request({0x000610c2U}, "general_srl"));
  check(srl_result.succeeded() &&
            srl_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 6U, &left, exit)") !=
                std::string::npos &&
            srl_result.source.find(
                "runtime, 2U, left >> 3U, exit") !=
                std::string::npos,
        "general Main SRL lost its logical shift");
  const auto ext_result = precomp::emit_main_block_c(
      main_block_request({0x7c622100U}, "general_ext"));
  check(ext_result.succeeded() &&
            ext_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 3U, &left, exit)") !=
                std::string::npos &&
            ext_result.source.find(
                "runtime, 2U, (left >> 4U) & "
                "UINT32_C(0x0000001f), exit") !=
                std::string::npos,
        "general Main EXT lost its decoded bitfield");
  const auto ori_result = precomp::emit_main_block_c(
      main_block_request({ori(9U, 2U, 0xfeffU)}, "general_ori"));
  check(ori_result.succeeded() &&
            ori_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 2U, &left, exit)") !=
                std::string::npos &&
            ori_result.source.find(
                "runtime, 9U, left | UINT32_C(0x0000feff), exit") !=
                std::string::npos,
        "general Main ORI lost its zero-extended immediate");
  const auto and_result = precomp::emit_main_block_c(
      main_block_request({bit_and(3U, 3U, 2U)}, "general_and"));
  check(and_result.succeeded() &&
            and_result.source.find(
                "runtime, 3U, left & right, exit") != std::string::npos,
        "general Main AND lost its decoded operands");
  const auto xor_result = precomp::emit_main_block_c(
      main_block_request({bit_xor(2U, 10U, 5U)}, "general_xor"));
  check(xor_result.succeeded() &&
            xor_result.source.find(
                "runtime, 2U, left ^ right, exit") != std::string::npos,
        "general Main XOR lost its decoded operands");
  const auto movz_result = precomp::emit_main_block_c(
      main_block_request({movz(16U, 2U, 4U)}, "general_movz"));
  check(movz_result.succeeded() &&
            movz_result.source.find(
                "if (right == UINT32_C(0))") != std::string::npos &&
            movz_result.source.find(
                "runtime, 16U, left, exit") != std::string::npos,
        "general Main MOVZ lost its conditional write");
  const auto slt_result = precomp::emit_main_block_c(
      main_block_request({slt(2U, 2U, 3U)}, "general_slt"));
  check(slt_result.succeeded() &&
            slt_result.source.find(
                "(left ^ UINT32_C(0x80000000)) < "
                "(right ^ UINT32_C(0x80000000))") !=
                std::string::npos,
        "general Main SLT lost its signed comparison");
  const auto max_result = precomp::emit_main_block_c(
      main_block_request({max_word(2U, 2U, 3U)}, "general_max"));
  check(max_result.succeeded() &&
            max_result.source.find(
                "(left ^ UINT32_C(0x80000000)) >= "
                "(right ^ UINT32_C(0x80000000)) ? left : right") !=
                std::string::npos,
        "general Main MAX lost its signed selection");
  const auto sra_result = precomp::emit_main_block_c(
      main_block_request({sra(2U, 2U, 2U)}, "general_sra"));
  check(sra_result.succeeded() &&
            sra_result.source.find(
                "(left >> 2U) | ((UINT32_C(0) - (left >> 31U)) << "
                "30U)") != std::string::npos,
        "general Main SRA lost its explicit sign fill");
  expect_main_block_rejection(
      main_block_request({0x7c62f840U}, "general_ext_unpredictable"),
      precomp::CEmitStatus::DecodeRejected,
      "architecturally UNPREDICTABLE");
  const auto seb_result = precomp::emit_main_block_c(
      main_block_request({0x7c052420U}, "general_seb"));
  check(seb_result.succeeded() &&
            seb_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 5U, &left, exit)") !=
                std::string::npos &&
            seb_result.source.find(
                "runtime, 4U, ((left & UINT32_C(0x000000ff)) ^ "
                "UINT32_C(0x00000080)) - UINT32_C(0x00000080), "
                "exit") != std::string::npos,
        "general Main SEB lost its exact byte sign extension");
  const auto sltu_result = precomp::emit_main_block_c(
      main_block_request({sltu(2U, 16U, 20U)}, "general_sltu"));
  check(sltu_result.succeeded() &&
            sltu_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 16U, &left, exit)") !=
                std::string::npos &&
            sltu_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 20U, &right, exit)") !=
                std::string::npos &&
            sltu_result.source.find(
                "runtime, 2U, left < right ? UINT32_C(1) : "
                "UINT32_C(0), exit)") != std::string::npos,
        "general Main SLTU lost its unsigned operands or result");
  const auto slti_result = precomp::emit_main_block_c(
      main_block_request({slti(2U, 3U, 32)}, "general_slti"));
  check(slti_result.succeeded() &&
            slti_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 3U, &left, exit)") !=
                std::string::npos &&
            slti_result.source.find(
                "runtime, 2U, (left ^ UINT32_C(0x80000000)) < "
                "(UINT32_C(0x00000020) ^ UINT32_C(0x80000000)) ? "
                "UINT32_C(1) : UINT32_C(0), exit)") !=
                std::string::npos,
        "general Main SLTI lost its signed comparison");
  const auto sltiu_result = precomp::emit_main_block_c(
      main_block_request({0x2c62ffffU}, "general_sltiu"));
  check(sltiu_result.succeeded() &&
            sltiu_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 3U, &left, exit)") !=
                std::string::npos &&
            sltiu_result.source.find(
                "runtime, 2U, left < UINT32_C(0xffffffff) ? "
                "UINT32_C(1) : UINT32_C(0), exit)") !=
                std::string::npos,
        "general Main SLTIU lost its sign-extended unsigned bound");
  const auto andi_result = precomp::emit_main_block_c(
      main_block_request({0x30628001U}, "general_andi"));
  check(andi_result.succeeded() &&
            andi_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 3U, &left, exit)") !=
                std::string::npos &&
            andi_result.source.find(
                "runtime, 2U, left & UINT32_C(0x00008001), exit)") !=
                std::string::npos,
        "general Main ANDI lost its zero-extended mask");
  const auto subu_result = precomp::emit_main_block_c(
      main_block_request({subu(2U, 4U, 2U)}, "general_subu"));
  check(subu_result.succeeded() &&
            subu_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 4U, &left, exit)") !=
                std::string::npos &&
            subu_result.source.find(
                "psprecomp_compiled_read_gpr(runtime, 2U, &right, exit)") !=
                std::string::npos &&
            subu_result.source.find(
                "runtime, 2U, left - right, exit") !=
                std::string::npos,
        "general Main SUBU lost source-before-destination ordering");
  const auto lbu_result = precomp::emit_main_block_c(
      main_block_request({lbu(3U, 4U, 0)}, "general_lbu"));
  check(lbu_result.succeeded() &&
            lbu_result.source.find(
                "psprecomp_compiled_execute_main_lbu(") !=
                std::string::npos &&
            lbu_result.source.find(
                "UINT32_C(0x90830000), exit") !=
                std::string::npos,
        "general Main LBU lost its exact guarded helper");
  const auto lb_result = precomp::emit_main_block_c(
      main_block_request({lb(5U, 4U, 0)}, "general_lb"));
  check(lb_result.succeeded() &&
            lb_result.source.find(
                "psprecomp_compiled_execute_main_lb(") !=
                std::string::npos &&
            lb_result.source.find(
                "UINT32_C(0x80850000), exit") !=
                std::string::npos,
        "general Main LB lost its exact guarded helper");
  const auto lbu_delay_result = precomp::emit_main_block_c(
      main_block_request(
          {direct_j(0x08809000U), lbu(3U, 4U, 0)},
          "general_lbu_delay"));
  check(lbu_delay_result.succeeded() &&
            count_occurrences(
                lbu_delay_result.source,
                "psprecomp_compiled_execute_main_control") == 1U &&
            count_occurrences(
                lbu_delay_result.source,
                "psprecomp_compiled_execute_main_lbu") == 1U,
        "general Main LBU delay lost exact control/load ordering");
  const auto lh_result = precomp::emit_main_block_c(
      main_block_request({0x8482000cU}, "general_lh"));
  check(lh_result.succeeded() &&
            lh_result.source.find(
                "psprecomp_compiled_execute_main_lh(") !=
                std::string::npos &&
            lh_result.source.find(
                "UINT32_C(0x8482000c), exit") !=
                std::string::npos,
        "general Main LH lost its exact guarded helper");
  const auto lhu_delay_result = precomp::emit_main_block_c(
      main_block_request(
          {direct_j(0x08809000U), 0x9602000cU},
          "general_lhu_delay"));
  check(lhu_delay_result.succeeded() &&
            lhu_delay_result.source.find(
                "psprecomp_compiled_execute_main_lhu(") !=
                std::string::npos,
        "general Main LHU delay lost its exact guarded helper");
  const auto sb_delay_result = precomp::emit_main_block_c(
      main_block_request(
          {direct_jal(0x08809000U), 0xa3a00400U},
          "general_sb_delay"));
  check(sb_delay_result.succeeded() &&
            sb_delay_result.source.find(
                "psprecomp_compiled_execute_main_sb(") !=
                std::string::npos &&
            sb_delay_result.source.find(
                "UINT32_C(0xa3a00400), exit") !=
                std::string::npos,
        "general Main SB delay lost its exact guarded helper");
  const auto sh_result = precomp::emit_main_block_c(
      main_block_request({0xa5050000U}, "general_sh"));
  check(sh_result.succeeded() &&
            sh_result.source.find(
                "psprecomp_compiled_execute_main_sh(") !=
                std::string::npos,
        "general Main SH lost its exact guarded helper");
  const auto interrupt_control_result = precomp::emit_main_block_c(
      main_block_request({0x70020024U, 0x70040026U},
                         "general_interrupt_control"));
  check(interrupt_control_result.succeeded() &&
            count_occurrences(
                interrupt_control_result.source,
                "psprecomp_compiled_execute_main_interrupt_control") == 2U &&
            interrupt_control_result.source.find(
                "UINT32_C(0x70020024), exit") != std::string::npos &&
            interrupt_control_result.source.find(
                "UINT32_C(0x70040026), exit") != std::string::npos,
        "general Main MFIC/MTIC lost the exact guarded helper");
  const auto interrupt_control_delay = precomp::emit_main_block_c(
      main_block_request(
          {direct_j(0x08809000U), 0x70020024U},
          "general_interrupt_control_delay"));
  check(interrupt_control_delay.succeeded() &&
            count_occurrences(
                interrupt_control_delay.source,
                "psprecomp_compiled_execute_main_control") == 1U &&
            count_occurrences(
                interrupt_control_delay.source,
                "psprecomp_compiled_execute_main_interrupt_control") == 1U,
        "general Main MFIC delay lost exact control/latch ordering");

  auto invalid_identity =
      main_block_request({0U}, "general_invalid_identity");
  invalid_identity.identity.symbol_stem = "General-Invalid";
  expect_main_block_rejection(
      invalid_identity, precomp::CEmitStatus::InvalidRequest,
      "symbol or immutable artifact identity");
  auto empty_digest = main_block_request({0U}, "general_empty_digest");
  empty_digest.identity.post_relocation_digest.clear();
  expect_main_block_rejection(
      empty_digest, precomp::CEmitStatus::InvalidRequest,
      "symbol or immutable artifact identity");
  auto zero_epoch = main_block_request({0U}, "general_zero_epoch");
  zero_epoch.identity.instruction_visibility_epoch = 0U;
  expect_main_block_rejection(
      zero_epoch, precomp::CEmitStatus::InvalidRequest,
      "symbol or immutable artifact identity");

  expect_main_block_rejection(
      main_block_request({0U}, "general_unaligned", 0x08808002U),
      precomp::CEmitStatus::InvalidRequest, "unaligned");
  expect_main_block_rejection(
      main_block_request({0U}, "general_wrapping", 0xfffffffcU),
      precomp::CEmitStatus::InvalidRequest, "exclusive end wraps");

  auto delay_entry = main_block_request({addiu(2U, 2U, 1)},
                                        "general_delay_entry");
  delay_entry.entry_in_delay_slot = true;
  delay_entry.entry_delay_slot_owner_pc = delay_entry.base_pc - 4U;
  expect_main_block_rejection(
      delay_entry, precomp::CEmitStatus::InvalidRequest,
      "does not admit standalone delay-slot entries");
  auto stray_owner = main_block_request({0U}, "general_stray_delay_owner");
  stray_owner.entry_delay_slot_owner_pc = stray_owner.base_pc - 4U;
  expect_main_block_rejection(
      stray_owner, precomp::CEmitStatus::InvalidRequest,
      "does not admit standalone delay-slot entries");
}

void test_shared_main_block_emitter() {
  constexpr std::uint32_t base_pc = UINT32_C(0x08808000);
  const auto request = main_block_request(
      {addiu(8U, 0U, 1), addiu(9U, 0U, 2), beq(8U, 9U, 2),
       addiu(10U, 0U, 3)},
      "shared_body_fixture", base_pc);
  const std::vector<precomp::CMainSharedEntry> canonical_entries{
      {base_pc, "shared_host_entry"},
      {base_pc + 4U, "shared_suffix_entry"},
      {base_pc + 8U, "shared_terminal_entry"},
  };
  const std::vector<precomp::CMainSharedEntry> permuted_entries{
      {base_pc + 8U, "shared_terminal_entry"},
      {base_pc, "shared_host_entry"},
      {base_pc + 4U, "shared_suffix_entry"},
  };
  const auto emitted =
      precomp::emit_main_shared_block_c(request, canonical_entries);
  const auto permuted =
      precomp::emit_main_shared_block_c(request, permuted_entries);
  check(emitted.succeeded(), emitted.diagnostic.message);
  check(permuted.succeeded() && emitted.source == permuted.source,
        "shared Main wrapper order changed deterministic C output");
  check(
      count_occurrences(
          emitted.source,
          "static int psprecomp_generated_shared_body_fixture_shared_body(") ==
              1U &&
          count_occurrences(
              emitted.source,
              "int psprecomp_generated_shared_host_entry(") == 1U &&
          count_occurrences(
              emitted.source,
              "int psprecomp_generated_shared_suffix_entry(") == 1U &&
          count_occurrences(
              emitted.source,
              "int psprecomp_generated_shared_terminal_entry(") == 1U &&
          count_occurrences(emitted.source,
                            "\"general-main-block-test\"") == 3U &&
          count_occurrences(emitted.source,
                            "UINT32_C(0x24090002)") == 1U &&
          emitted.source.find(
              "case UINT32_C(0): goto psprecomp_word_0;") !=
              std::string::npos &&
          emitted.source.find(
              "case UINT32_C(1): goto psprecomp_word_1;") !=
              std::string::npos &&
          emitted.source.find(
              "case UINT32_C(2): goto psprecomp_word_2;") !=
              std::string::npos &&
          emitted.source.find("psprecomp_word_3:") == std::string::npos,
      "shared Main emission duplicated its body or lost exact wrappers");

  const auto expect_shared_rejection =
      [&](std::vector<precomp::CMainSharedEntry> entries,
          const std::string& diagnostic_fragment) {
        const auto result =
            precomp::emit_main_shared_block_c(request, std::move(entries));
        check(!result.succeeded() &&
                  result.status == precomp::CEmitStatus::InvalidRequest &&
                  result.source.empty() &&
                  result.diagnostic.message.find(diagnostic_fragment) !=
                      std::string::npos,
              "invalid shared Main entry set lost its atomic rejection");
      };
  expect_shared_rejection({}, "natural base entry");
  expect_shared_rejection(
      {{base_pc + 4U, "shared_suffix_entry"}}, "natural base entry");
  expect_shared_rejection(
      {{base_pc, "shared_host_entry"},
       {base_pc, "shared_duplicate_pc"}},
      "PC or symbol is duplicated");
  expect_shared_rejection(
      {{base_pc, "shared_host_entry"},
       {base_pc + 4U, "shared_host_entry"}},
      "PC or symbol is duplicated");
  expect_shared_rejection(
      {{base_pc, "shared_host_entry"},
       {base_pc + 12U, "shared_delay_entry"}},
      "enters a delay slot");
  expect_shared_rejection(
      {{base_pc, "shared_host_entry"},
       {base_pc + 16U, "shared_past_end"}},
      "leaves the body");
  expect_shared_rejection(
      {{base_pc, "shared_host_entry"},
       {base_pc + 2U, "shared_unaligned"}},
      "invalid or outside");
  expect_shared_rejection(
      {{base_pc, "shared_host_entry"},
       {base_pc + 4U, "shared-invalid-symbol"}},
      "invalid or outside");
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
                              "psprecomp_compiled_begin_instruction") == 4U &&
            count_occurrences(first.source,
                              "psprecomp_compiled_retire_linear") == 3U &&
            count_occurrences(
                first.source,
                "psprecomp_compiled_retire_delayed_transfer") == 1U &&
            count_occurrences(
                first.source,
                "psprecomp_compiled_execute_main_sw") == 4U &&
            first.source.find("psprecomp_compiled_store(") ==
                std::string::npos &&
            first.source.find("psprecomp_generated_state") ==
                std::string::npos &&
            first.source.find("store_u32") == std::string::npos &&
            first.source.find("effective_privilege") == std::string::npos,
        "real Main call-block C lost exact content, identity, or runtime calls");

  auto exact_memory_identity = cpu_branch_identity();
  exact_memory_identity.symbol_stem = "exact_main_memory_operands";
  const precomp::CMainCallBlockRequest exact_memory_request{
      {sw(1U, 1U, -4), lw(2U, 1U, -8), 0x0e2010d0U, 0U},
      0x08807000U, exact_memory_identity};
  const auto exact_memory =
      precomp::emit_main_call_block_c(exact_memory_request);
  check(exact_memory.succeeded(), exact_memory.diagnostic.message);
  check(exact_memory.source.find(
            "psprecomp_compiled_execute_main_sw(\n"
            "          runtime, UINT32_C(0x08807000), "
            "UINT32_C(0xac21fffc), exit)") != std::string::npos &&
            exact_memory.source.find(
                "psprecomp_compiled_execute_main_lw(\n"
                "          runtime, UINT32_C(0x08807004), "
                "UINT32_C(0x8c22fff8), exit)") != std::string::npos &&
            count_occurrences(exact_memory.source,
                              "psprecomp_compiled_execute_main_sw") == 1U &&
            count_occurrences(exact_memory.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            exact_memory.source.find("psprecomp_compiled_read_gpr") ==
                std::string::npos &&
            exact_memory.source.find("psprecomp_compiled_store(") ==
                std::string::npos &&
            exact_memory.source.find(
                "psprecomp_compiled_load_word_and_retire") ==
                std::string::npos &&
            exact_memory.source.find("left + UINT32_C(0xfffffffc)") ==
                std::string::npos &&
            exact_memory.source.find("right, UINT32_C(4)") ==
                std::string::npos,
        "generated Main memory lowering retained operand/address/size claims");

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
                "psprecomp_compiled_execute_main_lw(\n"
                "          runtime, UINT32_C(0x08804358), "
                "UINT32_C(0x8fc20000), exit)") != std::string::npos &&
            entry.source.find(
                "runtime, 31U, left + UINT32_C(0x00000002)") !=
                std::string::npos &&
            entry.source.find(
                "runtime, UINT32_C(0x08804378), exit") !=
                std::string::npos &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_begin_instruction") == 7U &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_retire_linear") == 6U &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_retire_delayed_transfer") == 1U &&
            count_occurrences(entry.source,
                              "psprecomp_compiled_execute_main_sw") == 3U &&
            entry.source.find("psprecomp_compiled_load_word_and_retire") ==
                std::string::npos &&
            entry.source.find("psprecomp_compiled_store(") ==
                std::string::npos,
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
                              "psprecomp_compiled_begin_instruction") == 6U &&
            count_occurrences(output_call.source,
                              "psprecomp_compiled_retire_linear") == 5U &&
            count_occurrences(output_call.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(output_call.source,
                              "psprecomp_compiled_execute_main_sw") == 1U,
        "output-call block C lost its relocated LUI or ADDU delay semantics");

  auto return_identity = cpu_branch_identity();
  return_identity.symbol_stem = "cpu_branch_test_jal_return";
  const precomp::CMainCallBlockRequest return_request{
      cpu_branch_return_block(), 0x08804398U, return_identity};
  const auto return_block =
      precomp::emit_main_call_block_c(return_request);
  check(return_block.succeeded(), return_block.diagnostic.message);
  check(return_block.source.find(
            "psprecomp_cpu_branch_test_jal_return_block") !=
                std::string::npos &&
            return_block.source.find(
                "runtime, 31U, &left, exit") != std::string::npos &&
            return_block.source.find(
                "runtime, left, exit") != std::string::npos &&
            return_block.source.find(
                "runtime, 29U, left + UINT32_C(0xfffffff0)") !=
                std::string::npos &&
            return_block.source.find(
                "runtime, 31U, UINT32_C(0x088043ac)") ==
                std::string::npos &&
            count_occurrences(return_block.source,
                              "psprecomp_compiled_begin_instruction") == 3U &&
            count_occurrences(return_block.source,
                              "psprecomp_compiled_retire_linear") == 2U &&
            count_occurrences(
                return_block.source,
                "psprecomp_compiled_retire_delayed_transfer") == 1U &&
            count_occurrences(return_block.source,
                              "psprecomp_compiled_execute_main_lw") == 2U,
        "return block C lost its exact JR target or delay semantics");

  auto caller_identity = cpu_branch_identity();
  caller_identity.symbol_stem = "cpu_branch_test_jalr_caller";
  const precomp::CMainCallBlockRequest caller_request{
      cpu_branch_jalr_caller_block(), 0x0880465cU, caller_identity};
  const auto caller = precomp::emit_main_call_block_c(caller_request);
  check(caller.succeeded(), caller.diagnostic.message);
  check(caller.source.find(
            "psprecomp_cpu_branch_test_jalr_caller_block") !=
                std::string::npos &&
            caller.source.find(
                "runtime, 31U, UINT32_C(0x08804664)") !=
                std::string::npos &&
            caller.source.find(
                "runtime, UINT32_C(0x088043a8), exit") !=
                std::string::npos &&
            count_occurrences(caller.source,
                              "psprecomp_compiled_begin_instruction") == 2U &&
            count_occurrences(caller.source,
                              "psprecomp_compiled_retire_linear") == 1U,
        "two-word JAL caller lost its exact link, target, or NOP delay");

  auto jalr_identity = cpu_branch_identity();
  jalr_identity.symbol_stem = "cpu_branch_test_jalr_entry";
  const precomp::CMainCallBlockRequest jalr_request{
      cpu_branch_jalr_entry_block(), 0x088043a8U, jalr_identity};
  const auto jalr = precomp::emit_main_call_block_c(jalr_request);
  check(jalr.succeeded(), jalr.diagnostic.message);
  const auto jalr_target_read =
      jalr.source.find("runtime, 8U, &left, exit");
  const auto jalr_link_write =
      jalr.source.find("runtime, 31U, UINT32_C(0x088043d8)");
  const auto jalr_transfer =
      jalr.source.find("runtime, left, exit", jalr_link_write);
  check(jalr.source.find(
            "psprecomp_cpu_branch_test_jalr_entry_block") !=
                std::string::npos &&
            jalr_target_read != std::string::npos &&
            jalr_link_write != std::string::npos &&
            jalr_transfer != std::string::npos &&
            jalr_target_read < jalr_link_write &&
            jalr_link_write < jalr_transfer &&
            jalr.source.find(
                "runtime, 31U, left + UINT32_C(0x00000002)") !=
                std::string::npos &&
            count_occurrences(jalr.source,
                              "psprecomp_compiled_begin_instruction") == 8U &&
            count_occurrences(jalr.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(jalr.source,
                              "psprecomp_compiled_execute_main_sw") == 3U &&
            count_occurrences(jalr.source,
                              "psprecomp_compiled_retire_delayed_transfer") ==
                1U,
        "JALR block lost target-before-link or delay overwrite semantics");

  auto alias_identity = cpu_branch_identity();
  alias_identity.symbol_stem = "jalr_rs_rd_alias";
  const precomp::CMainCallBlockRequest alias_request{
      {0x01004009U, 0U}, 0x08805000U, alias_identity};
  const auto alias = precomp::emit_main_call_block_c(alias_request);
  check(alias.succeeded(), alias.diagnostic.message);
  const auto alias_read =
      alias.source.find("runtime, 8U, &left, exit");
  const auto alias_write =
      alias.source.find("runtime, 8U, UINT32_C(0x08805008)");
  const auto alias_transfer =
      alias.source.find("runtime, left, exit", alias_write);
  check(alias_read != std::string::npos &&
            alias_write != std::string::npos &&
            alias_transfer != std::string::npos &&
            alias_read < alias_write && alias_write < alias_transfer,
        "JALR rs/rd alias did not capture its target before link staging");

  auto nonra_identity = cpu_branch_identity();
  nonra_identity.symbol_stem = "cpu_branch_test_jalr_nonra_entry";
  const precomp::CMainCallBlockRequest nonra_request{
      cpu_branch_jalr_nonra_entry_block(), 0x08804404U, nonra_identity};
  const auto nonra = precomp::emit_main_call_block_c(nonra_request);
  check(nonra.succeeded(), nonra.diagnostic.message);
  const auto nonra_target_read =
      nonra.source.find("runtime, 9U, &left, exit");
  const auto nonra_link_write =
      nonra.source.find("runtime, 2U, UINT32_C(0x08804420)");
  const auto nonra_transfer =
      nonra.source.find("runtime, left, exit", nonra_link_write);
  check(nonra_target_read != std::string::npos &&
            nonra_link_write != std::string::npos &&
            nonra_transfer != std::string::npos &&
            nonra_target_read < nonra_link_write &&
            nonra_link_write < nonra_transfer &&
            nonra.source.find(
                "runtime, 9U, left + UINT32_C(0x00004428)") !=
                std::string::npos &&
            count_occurrences(nonra.source,
                              "psprecomp_compiled_begin_instruction") == 5U &&
            count_occurrences(nonra.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(nonra.source,
                              "psprecomp_compiled_execute_main_sw") == 1U,
        "non-ra JALR block lost target-before-link semantics");

  auto nonra_output_identity = cpu_branch_identity();
  nonra_output_identity.symbol_stem =
      "cpu_branch_test_jalr_nonra_output_call";
  const precomp::CMainCallBlockRequest nonra_output_request{
      cpu_branch_jalr_nonra_output_block(), 0x08804428U,
      nonra_output_identity};
  const auto nonra_output =
      precomp::emit_main_call_block_c(nonra_output_request);
  check(nonra_output.succeeded(), nonra_output.diagnostic.message);
  const auto nop_begin = nonra_output.source.find(
      "runtime, UINT32_C(0x08804428), UINT32_C(0x00000000)");
  const auto after_nop = nonra_output.source.find(
      "runtime, UINT32_C(0x0880442c)", nop_begin);
  const auto nop_slice =
      nop_begin != std::string::npos && after_nop != std::string::npos
          ? nonra_output.source.substr(nop_begin, after_nop - nop_begin)
          : std::string{};
  check(nop_begin != std::string::npos && after_nop != std::string::npos &&
            nop_slice.find("psprecomp_compiled_read_gpr") ==
                std::string::npos &&
            nop_slice.find("psprecomp_compiled_write_gpr") ==
                std::string::npos &&
            nop_slice.find("psprecomp_compiled_retire_linear") !=
                std::string::npos &&
            count_occurrences(nonra_output.source,
                              "psprecomp_compiled_begin_instruction") == 6U &&
            count_occurrences(nonra_output.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(nonra_output.source,
                              "psprecomp_compiled_execute_main_sw") == 1U,
        "linear canonical NOP emitted synthetic GPR effects");

  auto noncanonical_linear_nop = nonra_output_request;
  noncanonical_linear_nop.words.front() = 0x00000040U;
  expect_call_rejection(noncanonical_linear_nop,
                        precomp::CEmitStatus::UnsupportedInstruction,
                        "only the canonical zero word");

  auto order_identity = cpu_branch_identity();
  order_identity.symbol_stem =
      "cpu_branch_test_jalr_nonra_order_entry";
  const precomp::CMainCallBlockRequest order_request{
      cpu_branch_jalr_nonra_order_entry_block(), 0x08804448U,
      order_identity};
  const auto order = precomp::emit_main_call_block_c(order_request);
  check(order.succeeded(), order.diagnostic.message);
  const auto order_target_read =
      order.source.find("runtime, 9U, &left, exit");
  const auto order_link_write =
      order.source.find("runtime, 2U, UINT32_C(0x08804464)");
  const auto order_transfer =
      order.source.find("runtime, left, exit", order_link_write);
  const auto order_delay_write =
      order.source.find("runtime, 2U, left + UINT32_C(0x00000001)",
                        order_link_write);
  check(order_target_read != std::string::npos &&
            order_link_write != std::string::npos &&
            order_transfer != std::string::npos &&
            order_delay_write != std::string::npos &&
            order_target_read < order_link_write &&
            order_link_write < order_transfer &&
            order_transfer < order_delay_write &&
            order.source.find(
                "runtime, 9U, left + UINT32_C(0x0000446c)") !=
                std::string::npos &&
            count_occurrences(order.source,
                              "psprecomp_compiled_begin_instruction") == 5U &&
            count_occurrences(order.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(order.source,
                              "psprecomp_compiled_execute_main_sw") == 1U,
        "ordered non-ra JALR lost link-before-delay overwrite semantics");

  auto order_output_identity = cpu_branch_identity();
  order_output_identity.symbol_stem =
      "cpu_branch_test_jalr_nonra_order_output_call";
  const precomp::CMainCallBlockRequest order_output_request{
      cpu_branch_jalr_nonra_order_output_block(), 0x0880446cU,
      order_output_identity};
  const auto order_output =
      precomp::emit_main_call_block_c(order_output_request);
  check(order_output.succeeded(), order_output.diagnostic.message);
  check(order_output.source.find(
            "runtime, UINT32_C(0x0880446c), UINT32_C(0x00000000)") !=
                std::string::npos &&
            order_output.source.find(
                "runtime, 4U, left + UINT32_C(0xffffbb64)") !=
                std::string::npos &&
            order_output.source.find(
                "runtime, UINT32_C(0x08808028), exit") !=
                std::string::npos &&
            order_output.source.find(
                "runtime, 31U, UINT32_C(0x0880448c)") !=
                std::string::npos &&
            count_occurrences(order_output.source,
                              "psprecomp_compiled_begin_instruction") == 6U &&
            count_occurrences(order_output.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(order_output.source,
                              "psprecomp_compiled_execute_main_sw") == 1U,
        "ordered non-ra output block lost its exact format or call edge");

  auto real_alias_identity = cpu_branch_identity();
  real_alias_identity.symbol_stem = "cpu_branch_test_jalr_alias_entry";
  const precomp::CMainCallBlockRequest real_alias_request{
      cpu_branch_jalr_alias_entry_block(), 0x0880448cU,
      real_alias_identity};
  const auto real_alias =
      precomp::emit_main_call_block_c(real_alias_request);
  check(real_alias.succeeded(), real_alias.diagnostic.message);
  const auto real_alias_read =
      real_alias.source.find("runtime, 8U, &left, exit");
  const auto real_alias_write =
      real_alias.source.find("runtime, 8U, UINT32_C(0x088044a8)");
  const auto real_alias_transfer =
      real_alias.source.find("runtime, left, exit", real_alias_write);
  check(real_alias_read != std::string::npos &&
            real_alias_write != std::string::npos &&
            real_alias_transfer != std::string::npos &&
            real_alias_read < real_alias_write &&
            real_alias_write < real_alias_transfer &&
            real_alias.source.find(
                "runtime, 8U, left + UINT32_C(0x000044b4)") !=
                std::string::npos &&
            real_alias.source.find(
                "runtime, UINT32_C(0x088044a4), "
                "UINT32_C(0x00000000)") != std::string::npos &&
            count_occurrences(real_alias.source,
                              "psprecomp_compiled_begin_instruction") == 5U &&
            count_occurrences(real_alias.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(real_alias.source,
                              "psprecomp_compiled_execute_main_sw") == 1U,
        "real rs/rd-alias JALR did not capture its target before link write");

  auto alias_output_identity = cpu_branch_identity();
  alias_output_identity.symbol_stem =
      "cpu_branch_test_jalr_alias_output_call";
  const precomp::CMainCallBlockRequest alias_output_request{
      cpu_branch_jalr_alias_output_block(), 0x088044b4U,
      alias_output_identity};
  const auto alias_output =
      precomp::emit_main_call_block_c(alias_output_request);
  check(alias_output.succeeded(), alias_output.diagnostic.message);
  const auto alias_delay_begin = alias_output.source.find(
      "runtime, UINT32_C(0x088044d0), UINT32_C(0x03c0e821)");
  const auto alias_delay_end = alias_output.source.find(
      "return psprecomp_compiled_leave", alias_delay_begin);
  const auto alias_delay_slice =
      alias_delay_begin != std::string::npos &&
              alias_delay_end != std::string::npos
          ? alias_output.source.substr(
                alias_delay_begin, alias_delay_end - alias_delay_begin)
          : std::string{};
  check(alias_output.source.find(
            "runtime, 2U, left + UINT32_C(0x00000002)") !=
                std::string::npos &&
            alias_output.source.find(
                "runtime, 4U, left + UINT32_C(0xffffbb80)") !=
                std::string::npos &&
            alias_output.source.find(
                "runtime, UINT32_C(0x08808028), exit") !=
                std::string::npos &&
            alias_output.source.find(
                "runtime, 31U, UINT32_C(0x088044d4)") !=
                std::string::npos &&
            alias_delay_slice.find("runtime, 30U, &left, exit") !=
                std::string::npos &&
            alias_delay_slice.find("runtime, 0U, &right, exit") !=
                std::string::npos &&
            alias_delay_slice.find(
                "runtime, 29U, left + right, exit") !=
                std::string::npos &&
            count_occurrences(alias_output.source,
                              "psprecomp_compiled_begin_instruction") == 6U &&
            count_occurrences(alias_output.source,
                              "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(alias_output.source,
                              "psprecomp_compiled_execute_main_sw") == 1U,
        "rs/rd-alias output block lost its result, format, or delay");

  auto bltzal_identity = cpu_branch_identity();
  bltzal_identity.symbol_stem = "cpu_branch_test_bltzal_entry";
  const precomp::CMainCallBlockRequest bltzal_request{
      cpu_branch_bltzal_entry_block(), 0x088044e4U, bltzal_identity};
  const auto bltzal_block =
      precomp::emit_main_call_block_c(bltzal_request);
  check(bltzal_block.succeeded(), bltzal_block.diagnostic.message);
  const auto bltzal_source_read =
      bltzal_block.source.find("runtime, 8U, &left, exit");
  const auto bltzal_link_write =
      bltzal_block.source.find("runtime, 31U, UINT32_C(0x08804510)");
  const auto bltzal_sign_test =
      bltzal_block.source.find(
          "(left & UINT32_C(0x80000000)) != UINT32_C(0)");
  const auto bltzal_taken =
      bltzal_block.source.find("? UINT32_C(0x0880451c)");
  const auto bltzal_fallthrough =
      bltzal_block.source.find(": UINT32_C(0x08804510)");
  const auto bltzal_transfer =
      bltzal_block.source.find(
          "psprecomp_compiled_retire_delayed_transfer", bltzal_link_write);
  const auto bltzal_delay_begin =
      bltzal_block.source.find(
          "runtime, UINT32_C(0x0880450c), UINT32_C(0x241f0002)");
  const auto bltzal_delay_write =
      bltzal_block.source.find(
          "runtime, 31U, left + UINT32_C(0x00000002)",
          bltzal_delay_begin);
  check(bltzal_source_read != std::string::npos &&
            bltzal_link_write != std::string::npos &&
            bltzal_sign_test != std::string::npos &&
            bltzal_taken != std::string::npos &&
            bltzal_fallthrough != std::string::npos &&
            bltzal_transfer != std::string::npos &&
            bltzal_delay_begin != std::string::npos &&
            bltzal_delay_write != std::string::npos &&
            bltzal_source_read < bltzal_link_write &&
            bltzal_link_write < bltzal_sign_test &&
            bltzal_sign_test < bltzal_transfer &&
            bltzal_transfer < bltzal_delay_begin &&
            bltzal_delay_begin < bltzal_delay_write &&
            count_occurrences(
                bltzal_block.source,
                "psprecomp_compiled_begin_instruction") == 7U &&
            count_occurrences(
                bltzal_block.source,
                "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(
                bltzal_block.source,
                "psprecomp_compiled_execute_main_sw") == 3U &&
            count_occurrences(
                bltzal_block.source,
                "psprecomp_compiled_retire_delayed_transfer") == 1U,
        "real BLTZAL block lost sign selection, target, link, or delay order");

  auto backward_bltzal_identity = cpu_branch_identity();
  backward_bltzal_identity.symbol_stem = "bltzal_signed_dynamic";
  const precomp::CMainCallBlockRequest backward_bltzal_request{
      {bltzal(31U, -2), addiu(31U, 0U, 3)}, 0x08805000U,
      backward_bltzal_identity};
  const auto backward_bltzal =
      precomp::emit_main_call_block_c(backward_bltzal_request);
  check(backward_bltzal.succeeded(),
        backward_bltzal.diagnostic.message);
  const auto backward_source_read =
      backward_bltzal.source.find("runtime, 31U, &left, exit");
  const auto backward_link_write =
      backward_bltzal.source.find(
          "runtime, 31U, UINT32_C(0x08805008)");
  const auto backward_sign_test =
      backward_bltzal.source.find(
          "(left & UINT32_C(0x80000000)) != UINT32_C(0)");
  const auto backward_taken =
      backward_bltzal.source.find("? UINT32_C(0x08804ffc)");
  const auto backward_fallthrough =
      backward_bltzal.source.find(": UINT32_C(0x08805008)");
  const auto backward_transfer =
      backward_bltzal.source.find(
          "psprecomp_compiled_retire_delayed_transfer",
          backward_link_write);
  check(backward_source_read != std::string::npos &&
            backward_link_write != std::string::npos &&
            backward_sign_test != std::string::npos &&
            backward_taken != std::string::npos &&
            backward_fallthrough != std::string::npos &&
            backward_transfer != std::string::npos &&
            backward_source_read < backward_link_write &&
            backward_link_write < backward_sign_test &&
            backward_sign_test < backward_transfer,
        "synthetic BLTZAL did not preserve old-ra sign selection, backward "
        "target, or nonnegative fallthrough");

  auto bltzal_nop_delay = bltzal_request;
  bltzal_nop_delay.words.back() = 0U;
  expect_call_rejection(bltzal_nop_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BLTZAL delay slot must be one linear ADDIU");

  auto bltzal_addu_delay = bltzal_request;
  bltzal_addu_delay.words.back() = 0x03c0e821U;
  expect_call_rejection(bltzal_addu_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BLTZAL delay slot must be one linear ADDIU");

  auto early_bltzal = bltzal_request;
  early_bltzal.words[8] = bltzal(8U, 1);
  expect_call_rejection(early_bltzal,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal transfer");

  auto unsupported_bgez = bltzal_request;
  unsupported_bgez.words[9] = 0x05010004U;
  expect_call_rejection(unsupported_bgez,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "non-likely BLTZAL");

  auto bltzall_identity = cpu_branch_identity();
  bltzall_identity.symbol_stem = "cpu_branch_test_bltzall_entry";
  const precomp::CMainCallBlockRequest bltzall_request{
      cpu_branch_bltzall_entry_block(), 0x0880453cU, bltzall_identity};
  const auto bltzall =
      precomp::emit_main_call_block_c(bltzall_request);
  check(bltzall.succeeded(), bltzall.diagnostic.message);
  const auto bltzall_helper = bltzall.source.find(
      "psprecomp_compiled_execute_bltzall(\n"
      "          runtime, UINT32_C(0x0880454c), "
      "UINT32_C(0x05120004), &delay_executes, exit)");
  const auto bltzall_guard = bltzall.source.find(
      "  if (delay_executes != UINT32_C(0)) {", bltzall_helper);
  const auto bltzall_delay_begin = bltzall.source.find(
      "runtime, UINT32_C(0x08804550), UINT32_C(0x241f0002)",
      bltzall_guard);
  const auto bltzall_delay_read = bltzall.source.find(
      "runtime, 0U, &left, exit", bltzall_delay_begin);
  const auto bltzall_delay_write = bltzall.source.find(
      "runtime, 31U, left + UINT32_C(0x00000002)",
      bltzall_delay_read);
  const auto bltzall_delay_retire = bltzall.source.find(
      "psprecomp_compiled_retire_linear(runtime, exit)",
      bltzall_delay_write);
  const auto bltzall_guard_end = bltzall.source.find(
      "  }\n  return psprecomp_compiled_leave", bltzall_delay_retire);
  check(bltzall_helper != std::string::npos &&
            bltzall_guard != std::string::npos &&
            bltzall_delay_begin != std::string::npos &&
            bltzall_delay_read != std::string::npos &&
            bltzall_delay_write != std::string::npos &&
            bltzall_delay_retire != std::string::npos &&
            bltzall_guard_end != std::string::npos &&
            bltzall_helper < bltzall_guard &&
            bltzall_guard < bltzall_delay_begin &&
            bltzall_delay_begin < bltzall_delay_read &&
            bltzall_delay_read < bltzall_delay_write &&
            bltzall_delay_write < bltzall_delay_retire &&
            bltzall_delay_retire < bltzall_guard_end &&
            bltzall.source.find(
                "runtime, UINT32_C(0x0880453c), "
                "UINT32_C(0xafc20000)") != std::string::npos &&
            bltzall.source.find(
                "runtime, UINT32_C(0x08804540), "
                "UINT32_C(0x8fc20000)") != std::string::npos &&
            bltzall.source.find(
                "runtime, UINT32_C(0x08804544), "
                "UINT32_C(0x03e05021)") != std::string::npos &&
            bltzall.source.find(
                "runtime, UINT32_C(0x08804548), "
                "UINT32_C(0x2408ffff)") != std::string::npos &&
            count_occurrences(
                bltzall.source,
                "psprecomp_compiled_begin_instruction") == 3U &&
            count_occurrences(
                bltzall.source,
                "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(
                bltzall.source,
                "psprecomp_compiled_execute_main_sw") == 1U &&
            count_occurrences(
                bltzall.source,
                "psprecomp_compiled_execute_bltzall") == 1U &&
            count_occurrences(bltzall.source, "delay_executes") == 3U &&
            count_occurrences(
                bltzall.source, "UINT32_C(0x0880454c)") == 1U &&
            count_occurrences(
                bltzall.source, "UINT32_C(0x05120004)") == 1U &&
            count_occurrences(
                bltzall.source, "UINT32_C(0x08804550)") == 1U &&
            count_occurrences(
                bltzall.source, "UINT32_C(0x241f0002)") == 1U &&
            bltzall.source.find("runtime, 8U, &left, exit") ==
                std::string::npos &&
            bltzall.source.find(
                "runtime, 31U, UINT32_C(0x08804554)") ==
                std::string::npos &&
            bltzall.source.find(
                "psprecomp_compiled_retire_delayed_transfer") ==
                std::string::npos &&
            bltzall.source.find("UINT32_C(0x08804560)") ==
                std::string::npos,
        "real BLTZALL block lost its atomic branch or conditional delay scope");

  auto bltzall_nop_delay = bltzall_request;
  bltzall_nop_delay.words.back() = 0U;
  expect_call_rejection(bltzall_nop_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BLTZALL delay slot must be one linear ADDIU");

  auto bltzall_addu_delay = bltzall_request;
  bltzall_addu_delay.words.back() = 0x03c0e821U;
  expect_call_rejection(bltzall_addu_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BLTZALL delay slot must be one linear ADDIU");

  auto early_bltzall = bltzall_request;
  early_bltzall.words[3] = 0x05120004U;
  expect_call_rejection(early_bltzall,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal transfer");

  auto bgezall_identity = cpu_branch_identity();
  bgezall_identity.symbol_stem = "cpu_branch_test_bgezall_entry";
  const precomp::CMainCallBlockRequest bgezall_request{
      cpu_branch_bgezall_entry_block(), 0x088045e8U, bgezall_identity};
  const auto bgezall_block =
      precomp::emit_main_call_block_c(bgezall_request);
  check(bgezall_block.succeeded(), bgezall_block.diagnostic.message);
  const auto bgezall_helper = bgezall_block.source.find(
      "psprecomp_compiled_execute_bgezall(\n"
      "          runtime, UINT32_C(0x088045f8), "
      "UINT32_C(0x05130004), &delay_executes, exit)");
  const auto bgezall_guard = bgezall_block.source.find(
      "  if (delay_executes != UINT32_C(0)) {", bgezall_helper);
  const auto bgezall_delay = bgezall_block.source.find(
      "runtime, UINT32_C(0x088045fc), UINT32_C(0x241f0002)",
      bgezall_guard);
  check(bgezall_helper != std::string::npos &&
            bgezall_guard != std::string::npos &&
            bgezall_delay != std::string::npos &&
            bgezall_helper < bgezall_guard &&
            bgezall_guard < bgezall_delay &&
            count_occurrences(
                bgezall_block.source,
                "psprecomp_compiled_begin_instruction") == 3U &&
            count_occurrences(
                bgezall_block.source,
                "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(
                bgezall_block.source,
                "psprecomp_compiled_execute_main_sw") == 1U &&
            count_occurrences(
                bgezall_block.source,
                "psprecomp_compiled_execute_bgezall") == 1U &&
            bgezall_block.source.find(
                "psprecomp_compiled_execute_bltzall") == std::string::npos &&
            bgezall_block.source.find("runtime, 8U, &left, exit") ==
                std::string::npos &&
            bgezall_block.source.find(
                "runtime, 31U, UINT32_C(0x08804600)") ==
                std::string::npos &&
            bgezall_block.source.find(
                "psprecomp_compiled_retire_delayed_transfer") ==
                std::string::npos &&
            bgezall_block.source.find("UINT32_C(0x0880460c)") ==
                std::string::npos,
        "real BGEZALL block lost atomic sign/link/annul ownership");

  auto bgezall_nop_delay = bgezall_request;
  bgezall_nop_delay.words.back() = 0U;
  expect_call_rejection(bgezall_nop_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BGEZALL delay slot must be one linear ADDIU");

  auto bgezall_addu_delay = bgezall_request;
  bgezall_addu_delay.words.back() = 0x03c0e821U;
  expect_call_rejection(bgezall_addu_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BGEZALL delay slot must be one linear ADDIU");

  auto early_bgezall = bgezall_request;
  early_bgezall.words[3] = bgezall(8U, 4);
  expect_call_rejection(early_bgezall,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal transfer");

  auto unsupported_bltzl = bltzall_request;
  unsupported_bltzl.words[4] = 0x05020004U;
  expect_call_rejection(unsupported_bltzl,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BLTZALL");

  auto bgezal_identity = cpu_branch_identity();
  bgezal_identity.symbol_stem = "cpu_branch_test_bgezal_entry";
  const precomp::CMainCallBlockRequest bgezal_request{
      cpu_branch_bgezal_entry_block(), 0x08804590U, bgezal_identity};
  const auto bgezal_block =
      precomp::emit_main_call_block_c(bgezal_request);
  check(bgezal_block.succeeded(), bgezal_block.diagnostic.message);
  const auto bgezal_source_read =
      bgezal_block.source.find("runtime, 8U, &left, exit");
  const auto bgezal_link_write =
      bgezal_block.source.find("runtime, 31U, UINT32_C(0x088045bc)");
  const auto bgezal_sign_test =
      bgezal_block.source.find(
          "(left & UINT32_C(0x80000000)) == UINT32_C(0)");
  const auto bgezal_taken =
      bgezal_block.source.find("? UINT32_C(0x088045c8)");
  const auto bgezal_fallthrough =
      bgezal_block.source.find(": UINT32_C(0x088045bc)");
  const auto bgezal_transfer = bgezal_block.source.find(
      "psprecomp_compiled_retire_delayed_transfer", bgezal_link_write);
  const auto bgezal_delay_begin = bgezal_block.source.find(
      "runtime, UINT32_C(0x088045b8), UINT32_C(0x241f0002)");
  const auto bgezal_delay_write = bgezal_block.source.find(
      "runtime, 31U, left + UINT32_C(0x00000002)",
      bgezal_delay_begin);
  check(bgezal_source_read != std::string::npos &&
            bgezal_link_write != std::string::npos &&
            bgezal_sign_test != std::string::npos &&
            bgezal_taken != std::string::npos &&
            bgezal_fallthrough != std::string::npos &&
            bgezal_transfer != std::string::npos &&
            bgezal_delay_begin != std::string::npos &&
            bgezal_delay_write != std::string::npos &&
            bgezal_source_read < bgezal_link_write &&
            bgezal_link_write < bgezal_sign_test &&
            bgezal_sign_test < bgezal_transfer &&
            bgezal_transfer < bgezal_delay_begin &&
            bgezal_delay_begin < bgezal_delay_write &&
            count_occurrences(
                bgezal_block.source,
                "psprecomp_compiled_begin_instruction") == 7U &&
            count_occurrences(
                bgezal_block.source,
                "psprecomp_compiled_execute_main_lw") == 1U &&
            count_occurrences(
                bgezal_block.source,
                "psprecomp_compiled_execute_main_sw") == 3U &&
            count_occurrences(
                bgezal_block.source,
                "psprecomp_compiled_retire_delayed_transfer") == 1U &&
            bgezal_block.source.find(
                "psprecomp_compiled_execute_bltzall") == std::string::npos,
        "real BGEZAL block lost sign selection, target, link, or delay order");

  auto negative_bgezal_identity = cpu_branch_identity();
  negative_bgezal_identity.symbol_stem = "bgezal_signed_dynamic";
  const precomp::CMainCallBlockRequest negative_bgezal_request{
      {bgezal(31U, -2), addiu(31U, 0U, 3)}, 0x08806000U,
      negative_bgezal_identity};
  const auto negative_bgezal =
      precomp::emit_main_call_block_c(negative_bgezal_request);
  check(negative_bgezal.succeeded(),
        negative_bgezal.diagnostic.message);
  const auto negative_source_read =
      negative_bgezal.source.find("runtime, 31U, &left, exit");
  const auto negative_link_write = negative_bgezal.source.find(
      "runtime, 31U, UINT32_C(0x08806008)");
  const auto negative_sign_test = negative_bgezal.source.find(
      "(left & UINT32_C(0x80000000)) == UINT32_C(0)");
  const auto negative_taken =
      negative_bgezal.source.find("? UINT32_C(0x08805ffc)");
  const auto negative_fallthrough =
      negative_bgezal.source.find(": UINT32_C(0x08806008)");
  const auto negative_transfer = negative_bgezal.source.find(
      "psprecomp_compiled_retire_delayed_transfer",
      negative_link_write);
  const auto negative_delay = negative_bgezal.source.find(
      "runtime, UINT32_C(0x08806004), UINT32_C(0x241f0003)");
  check(negative_source_read != std::string::npos &&
            negative_link_write != std::string::npos &&
            negative_sign_test != std::string::npos &&
            negative_taken != std::string::npos &&
            negative_fallthrough != std::string::npos &&
            negative_transfer != std::string::npos &&
            negative_delay != std::string::npos &&
            negative_source_read < negative_link_write &&
            negative_link_write < negative_sign_test &&
            negative_sign_test < negative_transfer &&
            negative_transfer < negative_delay,
        "synthetic BGEZAL lost old-ra, negative fallthrough, or delay order");

  auto bgezal_nop_delay = bgezal_request;
  bgezal_nop_delay.words.back() = 0U;
  expect_call_rejection(bgezal_nop_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BGEZAL delay slot must be one linear ADDIU");

  auto bgezal_addu_delay = bgezal_request;
  bgezal_addu_delay.words.back() = 0x03c0e821U;
  expect_call_rejection(bgezal_addu_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BGEZAL delay slot must be one linear ADDIU");

  auto early_bgezal = bgezal_request;
  early_bgezal.words[8] = 0x05110004U;
  expect_call_rejection(early_bgezal,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal transfer");

  auto bgez_instead = bgezal_request;
  bgez_instead.words[9] = 0x05010004U;
  expect_call_rejection(bgez_instead,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "BGEZAL");

  auto missing_two_word_delay = caller_request;
  missing_two_word_delay.words.pop_back();
  expect_call_rejection(missing_two_word_delay,
                        precomp::CEmitStatus::InvalidRequest,
                        "terminal JAL, JR, JALR, or BLTZAL");

  auto unsupported_return_delay = return_request;
  unsupported_return_delay.words.back() = 0x37ff0001U;
  expect_call_rejection(unsupported_return_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "linear ADDIU or ADDU");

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
                        "before the terminal transfer");

  auto extra_entry_word = entry_request;
  extra_entry_word.words.push_back(0U);
  expect_call_rejection(extra_entry_word,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal transfer");

  auto empty = request;
  empty.words.clear();
  expect_call_rejection(empty, precomp::CEmitStatus::InvalidRequest,
                        "terminal JAL, JR, JALR, or BLTZAL");

  auto missing_delay = request;
  missing_delay.words.pop_back();
  expect_call_rejection(missing_delay,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "no architectural delay slot");

  auto trailing = request;
  trailing.words.push_back(addiu(2U, 2U, 1));
  expect_call_rejection(trailing, precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal transfer");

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

  for (const auto unsupported_executable :
       {0x01095020U, 0x01095022U, 0x210a0001U, 0x0000000fU}) {
    auto unsupported_executable_request = request;
    unsupported_executable_request.words[3] = unsupported_executable;
    expect_call_rejection(unsupported_executable_request,
                          precomp::CEmitStatus::UnsupportedInstruction,
                          "outside the Main call-block slice");
  }

  auto early_control = request;
  early_control.words[3] = 0x0e2010d0U;
  expect_call_rejection(early_control,
                        precomp::CEmitStatus::InvalidControlFlow,
                        "before the terminal transfer");

  auto non_jal = request;
  non_jal.words[6] = bne(8U, 0U, 1);
  expect_call_rejection(non_jal, precomp::CEmitStatus::InvalidControlFlow,
                        "register-indirect JR/JALR, or non-likely BLTZAL");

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
  test_general_main_block_emitter();
  test_shared_main_block_emitter();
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

  const auto load_burst =
      precomp::emit_main_load_burst_c(load_burst_program(), kBasePc);
  check(load_burst.succeeded() &&
            load_burst.source.find("psprecomp_generated_load_burst") !=
                std::string::npos &&
            count_occurrences(load_burst.source,
                              "psprecomp_compiled_load_word_and_retire") ==
                4U &&
            load_burst.source.find("psprecomp_compiled_store") ==
                std::string::npos &&
            load_burst.source.find("lease") == std::string::npos,
        "load-burst source changed the established C ABI surface");
  const auto invalid_load_burst = precomp::emit_main_load_burst_c(
      {lw(9U, 8U, 0), lw(10U, 8U, 8), lw(11U, 8U, 4),
       lw(12U, 8U, 12)},
      kBasePc);
  check(!invalid_load_burst.succeeded() &&
            invalid_load_burst.status == precomp::CEmitStatus::InvalidControlFlow &&
            invalid_load_burst.source.empty(),
        "load-burst accepted a noncontiguous access topology");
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
