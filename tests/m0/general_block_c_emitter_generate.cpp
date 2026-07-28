#include "c_emitter.hpp"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace precomp = psprecomp::recompiler;

namespace {

constexpr std::uint32_t kBasePc = UINT32_C(0x00001000);

std::vector<std::uint32_t> mixed_block() {
  return {
      UINT32_C(0x3c080000),  // lui t0,0
      UINT32_C(0x25082000),  // addiu t0,t0,0x2000
      UINT32_C(0x24091234),  // addiu t1,zero,0x1234
      UINT32_C(0xad090000),  // sw t1,0(t0)
      UINT32_C(0x8d0a0000),  // lw t2,0(t0)
      UINT32_C(0x012a5821),  // addu t3,t1,t2
      UINT32_C(0x112a0002),  // beq t1,t2,2
      UINT32_C(0x240c0007),  // addiu t4,zero,7
  };
}

precomp::CBlockIdentity identity() {
  return {
      "general_main_mixed_compiled",
      "synthetic/general-main-mixed",
      ".text",
      "ordinary-entry",
      "sha256:relocated-image-v1:synthetic-general-main-mixed",
      "general-block-c-emitter-generate",
      1U,
  };
}

precomp::CBlockIdentity likely_identity(const std::string& stem) {
  return {
      stem,
      "synthetic/general-main-likely",
      ".text",
      stem,
      "sha256:relocated-image-v1:synthetic-general-main-likely",
      "general-block-c-emitter-generate",
      1U,
  };
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: general_block_c_emitter_generate <output.c>\n";
    return 2;
  }
  const precomp::CMainBlockRequest request{
      mixed_block(), kBasePc, identity(), false, 0U};
  const auto result = precomp::emit_main_block_c(request);
  if (!result.succeeded()) {
    std::cerr << result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest beql_request{
      {UINT32_C(0x50220002), UINT32_C(0x24030009)},
      UINT32_C(0x00003000),
      likely_identity("general_main_beql_compiled"),
      false,
      0U};
  const auto beql_result = precomp::emit_main_block_c(beql_request);
  if (!beql_result.succeeded()) {
    std::cerr << beql_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest bnel_request{
      {UINT32_C(0x5422fffe), UINT32_C(0x24030009)},
      UINT32_C(0x00003100),
      likely_identity("general_main_bnel_compiled"),
      false,
      0U};
  const auto bnel_result = precomp::emit_main_block_c(bnel_request);
  if (!bnel_result.succeeded()) {
    std::cerr << bnel_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lui_delay_request{
      {UINT32_C(0x10400003), UINT32_C(0x3c070004)},
      UINT32_C(0x08804120),
      likely_identity("general_main_lui_delay_compiled"),
      false,
      0U};
  const auto lui_delay_result =
      precomp::emit_main_block_c(lui_delay_request);
  if (!lui_delay_result.succeeded()) {
    std::cerr << lui_delay_result.diagnostic.message << '\n';
    return 1;
  }
  std::ofstream output(argv[1], std::ios::binary | std::ios::trunc);
  if (!output) {
    std::cerr << "could not open generated C output\n";
    return 1;
  }
  output.write(result.source.data(),
               static_cast<std::streamsize>(result.source.size()));
  output.write(beql_result.source.data(),
               static_cast<std::streamsize>(beql_result.source.size()));
  output.write(bnel_result.source.data(),
               static_cast<std::streamsize>(bnel_result.source.size()));
  output.write(
      lui_delay_result.source.data(),
      static_cast<std::streamsize>(lui_delay_result.source.size()));
  output << R"MANIFEST(

#include "compiled_program.h"

static const PspCompiledGuestSpanV1 psprecomp_general_main_mixed_spans[] = {
  {UINT32_C(0x00001000), UINT32_C(0x00001020)}
};
static const PspCompiledManifestEntryV1
    psprecomp_general_main_mixed_entries[] = {
  {UINT32_C(901), UINT32_C(0),
   &psprecomp_general_main_mixed_compiled_block}
};
static const PspCompiledArtifactManifestV1
    psprecomp_general_main_mixed_artifacts[] = {
  {"general-main-mixed-artifact", PSPRECOMP_COMPILED_PROFILE_MAIN,
   UINT32_C(1), psprecomp_general_main_mixed_spans, UINT32_C(1), UINT32_C(0),
   psprecomp_general_main_mixed_entries}
};
static const PspCompiledProgramManifestV1
    psprecomp_general_main_mixed_program = {
  PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION,
  (uint32_t)sizeof(PspCompiledProgramManifestV1),
  UINT32_C(1), UINT32_C(0), psprecomp_general_main_mixed_artifacts
};

const PspCompiledProgramManifestV1 *
psprecomp_general_main_mixed_manifest(void) {
  return &psprecomp_general_main_mixed_program;
}

uint32_t psprecomp_general_main_mixed_invoke(
    uint32_t implementation_id, PspCompiledRuntime *runtime,
    PspCompiledExitV1 *exit, int *generated_result) {
  if (implementation_id != UINT32_C(901))
    return PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID;
  if (runtime == NULL || exit == NULL || generated_result == NULL)
    return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
  *generated_result =
      psprecomp_generated_general_main_mixed_compiled(runtime, exit);
  return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
}
)MANIFEST";
  if (!output) {
    std::cerr << "could not write generated C output\n";
    return 1;
  }
  return 0;
}
