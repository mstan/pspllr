#include "c_emitter.hpp"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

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

}  // namespace

int main(const int argc, const char* const argv[]) {
  if (argc != 2) {
    std::cerr << "usage: psprecomp-c-emitter-generate <output.c>\n";
    return EXIT_FAILURE;
  }
  const std::vector<std::uint32_t> words = {
      sw(9U, 8U, 0), addiu(8U, 8U, 4), addiu(9U, 9U, 0x0101),
      addiu(10U, 10U, -1), bne(10U, 0U, -5), 0U};
  const auto result =
      psprecomp::recompiler::emit_closed_main_c(words, 0x08001000U);
  if (!result.succeeded()) {
    std::cerr << "C emission failed: " << result.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  const std::vector<std::uint32_t> store_burst_words = {
      sw(9U, 8U, 0), sw(10U, 8U, 4), sw(11U, 8U, 8),
      sw(12U, 8U, 12)};
  const auto store_burst = psprecomp::recompiler::emit_main_store_burst_c(
      store_burst_words, 0x08002000U);
  if (!store_burst.succeeded()) {
    std::cerr << "store-burst C emission failed: "
              << store_burst.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  std::ofstream output(argv[1], std::ios::binary | std::ios::trunc);
  output.write(result.source.data(),
               static_cast<std::streamsize>(result.source.size()));
  output.write(store_burst.source.data(),
               static_cast<std::streamsize>(store_burst.source.size()));
  if (!output.good()) {
    std::cerr << "could not write complete generated C source\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
