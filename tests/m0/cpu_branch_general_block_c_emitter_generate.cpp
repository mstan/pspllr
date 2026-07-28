#include "c_emitter.hpp"
#include "corpus_runner.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

namespace {

constexpr std::uint32_t kEntry = 0x0880463cU;
constexpr std::uint32_t kEnd = 0x0880465cU;
constexpr std::array<std::uint32_t, 8U> kRelocatedWords{{
    0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
    0xafc40000U, 0xafc50004U, 0x0e2010d0U, 0x00000000U,
}};

}  // namespace

int main(const int argc, const char* const argv[]) {
  if (argc != 3) {
    std::cerr
        << "usage: psprecomp-cpu-branch-general-c-emitter-generate "
           "<cpu_branch.prx> <output.c>\n";
    return EXIT_FAILURE;
  }

  auto prepared =
      psprecomp::corpus::prepare_cpu_branch_first_block(argv[1]);
  if (!prepared.ready()) {
    std::cerr << "cpu_branch preparation failed: " << prepared.detail << '\n';
    return EXIT_FAILURE;
  }
  if (prepared.begin_pc != kEntry || prepared.end_pc != kEnd ||
      prepared.words.size() != kRelocatedWords.size() ||
      !std::equal(prepared.words.begin(), prepared.words.end(),
                  kRelocatedWords.begin())) {
    std::cerr << "prepared cpu_branch first block lost its exact relocated "
                 "topology\n";
    return EXIT_FAILURE;
  }

  const auto& provenance = prepared.main.provenance;
  psprecomp::recompiler::CMainBlockRequest request;
  request.words = prepared.words;
  request.base_pc = prepared.begin_pc;
  request.identity = {
      "cpu_branch_general_first_entry",
      provenance.module,
      provenance.segment,
      provenance.edge,
      provenance.post_relocation_digest,
      provenance.last_executable_writer,
      provenance.instruction_visibility_epoch,
  };
  const auto emitted = psprecomp::recompiler::emit_main_block_c(request);
  if (!emitted.succeeded()) {
    std::cerr << "cpu_branch general-block C emission failed: "
              << emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }

  std::ofstream output(argv[2], std::ios::binary | std::ios::trunc);
  if (!output) {
    std::cerr << "could not open generated cpu_branch C output\n";
    return EXIT_FAILURE;
  }
  output.write(emitted.source.data(),
               static_cast<std::streamsize>(emitted.source.size()));
  if (!output) {
    std::cerr << "could not write generated cpu_branch C output\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
