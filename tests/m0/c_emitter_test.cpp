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
