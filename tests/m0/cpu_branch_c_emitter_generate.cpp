#include "c_emitter.hpp"
#include "corpus_runner.hpp"

#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

namespace {

bool safe_artifact_id(const std::string& value) {
  if (value.empty()) return false;
  for (const unsigned char character : value) {
    const bool lowercase = character >= 'a' && character <= 'z';
    const bool digit = character >= '0' && character <= '9';
    if (lowercase || digit || character == '/' || character == '_' ||
        character == '-' || character == '.') {
      continue;
    }
    return false;
  }
  return true;
}

}  // namespace

int main(const int argc, const char* const argv[]) {
  if (argc != 3) {
    std::cerr << "usage: psprecomp-cpu-branch-c-emitter-generate "
                 "<cpu_branch.prx> <output.c>\n";
    return EXIT_FAILURE;
  }

  auto prepared =
      psprecomp::corpus::prepare_cpu_branch_first_block(argv[1]);
  if (!prepared.ready()) {
    std::cerr << "cpu_branch preparation failed: " << prepared.detail << '\n';
    return EXIT_FAILURE;
  }
  const auto& provenance = prepared.main.provenance;
  if (!safe_artifact_id(provenance.module)) {
    std::cerr << "prepared cpu_branch artifact ID is not manifest-safe\n";
    return EXIT_FAILURE;
  }

  psprecomp::recompiler::CMainCallBlockRequest first_request;
  first_request.words = prepared.words;
  first_request.base_pc = prepared.begin_pc;
  first_request.identity = {
      "cpu_branch_test_main_entry",
      provenance.module,
      provenance.segment,
      provenance.edge,
      provenance.post_relocation_digest,
      provenance.last_executable_writer,
      provenance.instruction_visibility_epoch,
  };
  const auto first_emitted =
      psprecomp::recompiler::emit_main_call_block_c(first_request);
  if (!first_emitted.succeeded()) {
    std::cerr << "cpu_branch C emission failed: "
              << first_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest second_request;
  second_request.words = prepared.second_words;
  second_request.base_pc = prepared.second_begin_pc;
  second_request.identity = first_request.identity;
  second_request.identity.symbol_stem = "cpu_branch_test_jal_entry";
  const auto second_emitted =
      psprecomp::recompiler::emit_main_call_block_c(second_request);
  if (!second_emitted.succeeded()) {
    std::cerr << "cpu_branch second-block C emission failed: "
              << second_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest third_request;
  third_request.words = prepared.third_words;
  third_request.base_pc = prepared.third_begin_pc;
  third_request.identity = first_request.identity;
  third_request.identity.symbol_stem = "cpu_branch_test_jal_output_call";
  const auto third_emitted =
      psprecomp::recompiler::emit_main_call_block_c(third_request);
  if (!third_emitted.succeeded()) {
    std::cerr << "cpu_branch third-block C emission failed: "
              << third_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }

  std::ofstream output(argv[2], std::ios::binary | std::ios::trunc);
  if (!output) {
    std::cerr << "could not open generated cpu_branch C output\n";
    return EXIT_FAILURE;
  }
  output << first_emitted.source << '\n' << second_emitted.source << '\n'
         << third_emitted.source << R"MANIFEST(

/* DEV_ORACLE-derived, data-only registration and integer invocation switch. */
#include "compiled_program.h"

static const PspCompiledGuestSpanV1 psprecomp_cpu_branch_spans[] = {
)MANIFEST"
         << "  {UINT32_C(0x" << std::hex << std::setfill('0')
         << std::setw(8) << prepared.second_begin_pc << "), UINT32_C(0x"
         << std::setw(8) << prepared.second_end_pc << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8) << prepared.third_begin_pc
         << "), UINT32_C(0x" << std::setw(8) << prepared.third_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8) << prepared.begin_pc
         << "), UINT32_C(0x" << std::setw(8) << prepared.end_pc << ")}\n"
         << R"MANIFEST(};
static const PspCompiledManifestEntryV1 psprecomp_cpu_branch_entries[] = {
  {UINT32_C(301), UINT32_C(0),
   &psprecomp_cpu_branch_test_main_entry_block},
  {UINT32_C(302), UINT32_C(0),
   &psprecomp_cpu_branch_test_jal_entry_block},
  {UINT32_C(303), UINT32_C(0),
   &psprecomp_cpu_branch_test_jal_output_call_block}
};
static const PspCompiledArtifactManifestV1 psprecomp_cpu_branch_artifacts[] = {
  {
)MANIFEST"
         << "    \"" << provenance.module << "\",\n"
         << R"MANIFEST(    PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(3),
    psprecomp_cpu_branch_spans, UINT32_C(3), UINT32_C(0),
    psprecomp_cpu_branch_entries
  }
};

const PspCompiledProgramManifestV1 psprecomp_generated_cpu_branch_manifest = {
  PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION,
  (uint32_t)sizeof(PspCompiledProgramManifestV1),
  UINT32_C(1), UINT32_C(0), psprecomp_cpu_branch_artifacts
};

uint32_t psprecomp_generated_cpu_branch_invoke(
    uint32_t implementation_id, PspCompiledRuntime *runtime,
    PspCompiledExitV1 *exit, int *generated_result) {
  switch (implementation_id) {
    case UINT32_C(301):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_main_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(302):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jal_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(303):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jal_output_call(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    default:
      return PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID;
  }
}
)MANIFEST";
  if (!output.good()) {
    std::cerr << "could not write complete generated cpu_branch C source\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
