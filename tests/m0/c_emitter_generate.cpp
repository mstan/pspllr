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
  const std::vector<std::uint32_t> load_burst_words = {
      lw(9U, 8U, 0), lw(10U, 8U, 4), lw(11U, 8U, 8), lw(12U, 8U, 12)};
  const auto load_burst = psprecomp::recompiler::emit_main_load_burst_c(
      load_burst_words, 0x08004000U);
  if (!load_burst.succeeded()) {
    std::cerr << "load-burst C emission failed: "
              << load_burst.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  std::ofstream output(argv[1], std::ios::binary | std::ios::trunc);
  output.write(result.source.data(),
               static_cast<std::streamsize>(result.source.size()));
  output.write(store_burst.source.data(),
               static_cast<std::streamsize>(store_burst.source.size()));
  output.write(load_burst.source.data(),
               static_cast<std::streamsize>(load_burst.source.size()));
  output << R"MANIFEST(

/* Fixture-owned, data-only registration manifest and integer switch. */
#include "compiled_program.h"

static const PspCompiledGuestSpanV1 psprecomp_framebuffer_spans[] = {
  {UINT32_C(0x08001000), UINT32_C(0x08001018)}
};
static const PspCompiledManifestEntryV1 psprecomp_framebuffer_entries[] = {
  {UINT32_C(101), UINT32_C(0), &psprecomp_framebuffer_block},
  {UINT32_C(102), UINT32_C(0), &psprecomp_framebuffer_delay_taken},
  {UINT32_C(103), UINT32_C(0), &psprecomp_framebuffer_delay_fallthrough}
};
static const PspCompiledGuestSpanV1 psprecomp_store_burst_spans[] = {
  {UINT32_C(0x08002000), UINT32_C(0x08002010)}
};
static const PspCompiledManifestEntryV1 psprecomp_store_burst_entries[] = {
  {UINT32_C(201), UINT32_C(0), &psprecomp_store_burst_block}
};
static const PspCompiledGuestSpanV1 psprecomp_load_burst_spans[] = {
  {UINT32_C(0x08004000), UINT32_C(0x08004010)}
};
static const PspCompiledManifestEntryV1 psprecomp_load_burst_entries[] = {
  {UINT32_C(202), UINT32_C(0), &psprecomp_load_burst_block}
};
static const PspCompiledArtifactManifestV1 psprecomp_fixture_artifacts[] = {
  {
    "framebuffer", PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(1),
    psprecomp_framebuffer_spans, UINT32_C(3), UINT32_C(0),
    psprecomp_framebuffer_entries
  },
  {
    "store-burst", PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(1),
    psprecomp_store_burst_spans, UINT32_C(1), UINT32_C(0),
    psprecomp_store_burst_entries
  },
  {
    "load-burst", PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(1),
    psprecomp_load_burst_spans, UINT32_C(1), UINT32_C(0),
    psprecomp_load_burst_entries
  }
};

const PspCompiledProgramManifestV1 psprecomp_generated_fixture_manifest = {
  PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION,
  (uint32_t)sizeof(PspCompiledProgramManifestV1),
  UINT32_C(3), UINT32_C(0), psprecomp_fixture_artifacts
};

uint32_t psprecomp_generated_fixture_invoke(
    uint32_t implementation_id, PspCompiledRuntime *runtime,
    PspCompiledExitV1 *exit, int *generated_result) {
  switch (implementation_id) {
    case UINT32_C(101):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_framebuffer_block(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(102):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_framebuffer_delay_taken(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(103):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_framebuffer_delay_fallthrough(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(201):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result = psprecomp_generated_store_burst(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(202):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result = psprecomp_generated_load_burst(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    default:
      return PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID;
  }
}
)MANIFEST";
  if (!output.good()) {
    std::cerr << "could not write complete generated C source\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
