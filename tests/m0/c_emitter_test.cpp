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
