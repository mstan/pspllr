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
  psprecomp::recompiler::CMainCallBlockRequest fourth_request;
  fourth_request.words = prepared.fourth_words;
  fourth_request.base_pc = prepared.fourth_begin_pc;
  fourth_request.identity = first_request.identity;
  fourth_request.identity.symbol_stem = "cpu_branch_test_jal_return";
  const auto fourth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(fourth_request);
  if (!fourth_emitted.succeeded()) {
    std::cerr << "cpu_branch fourth-block C emission failed: "
              << fourth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest fifth_request;
  fifth_request.words = prepared.fifth_words;
  fifth_request.base_pc = prepared.fifth_begin_pc;
  fifth_request.identity = first_request.identity;
  fifth_request.identity.symbol_stem = "cpu_branch_test_jalr_caller";
  const auto fifth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(fifth_request);
  if (!fifth_emitted.succeeded()) {
    std::cerr << "cpu_branch fifth-block C emission failed: "
              << fifth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest sixth_request;
  sixth_request.words = prepared.sixth_words;
  sixth_request.base_pc = prepared.sixth_begin_pc;
  sixth_request.identity = first_request.identity;
  sixth_request.identity.symbol_stem = "cpu_branch_test_jalr_entry";
  const auto sixth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(sixth_request);
  if (!sixth_emitted.succeeded()) {
    std::cerr << "cpu_branch sixth-block C emission failed: "
              << sixth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest seventh_request;
  seventh_request.words = prepared.seventh_words;
  seventh_request.base_pc = prepared.seventh_begin_pc;
  seventh_request.identity = first_request.identity;
  seventh_request.identity.symbol_stem =
      "cpu_branch_test_jalr_output_call";
  const auto seventh_emitted =
      psprecomp::recompiler::emit_main_call_block_c(seventh_request);
  if (!seventh_emitted.succeeded()) {
    std::cerr << "cpu_branch seventh-block C emission failed: "
              << seventh_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest eighth_request;
  eighth_request.words = prepared.eighth_words;
  eighth_request.base_pc = prepared.eighth_begin_pc;
  eighth_request.identity = first_request.identity;
  eighth_request.identity.symbol_stem =
      "cpu_branch_test_jalr_nonra_entry";
  const auto eighth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(eighth_request);
  if (!eighth_emitted.succeeded()) {
    std::cerr << "cpu_branch eighth-block C emission failed: "
              << eighth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest ninth_request;
  ninth_request.words = prepared.ninth_words;
  ninth_request.base_pc = prepared.ninth_begin_pc;
  ninth_request.identity = first_request.identity;
  ninth_request.identity.symbol_stem =
      "cpu_branch_test_jalr_nonra_output_call";
  const auto ninth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(ninth_request);
  if (!ninth_emitted.succeeded()) {
    std::cerr << "cpu_branch ninth-block C emission failed: "
              << ninth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest tenth_request;
  tenth_request.words = prepared.tenth_words;
  tenth_request.base_pc = prepared.tenth_begin_pc;
  tenth_request.identity = first_request.identity;
  tenth_request.identity.symbol_stem =
      "cpu_branch_test_jalr_nonra_order_entry";
  const auto tenth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(tenth_request);
  if (!tenth_emitted.succeeded()) {
    std::cerr << "cpu_branch tenth-block C emission failed: "
              << tenth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest eleventh_request;
  eleventh_request.words = prepared.eleventh_words;
  eleventh_request.base_pc = prepared.eleventh_begin_pc;
  eleventh_request.identity = first_request.identity;
  eleventh_request.identity.symbol_stem =
      "cpu_branch_test_jalr_nonra_order_output_call";
  const auto eleventh_emitted =
      psprecomp::recompiler::emit_main_call_block_c(eleventh_request);
  if (!eleventh_emitted.succeeded()) {
    std::cerr << "cpu_branch eleventh-block C emission failed: "
              << eleventh_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twelfth_request;
  twelfth_request.words = prepared.twelfth_words;
  twelfth_request.base_pc = prepared.twelfth_begin_pc;
  twelfth_request.identity = first_request.identity;
  twelfth_request.identity.symbol_stem =
      "cpu_branch_test_jalr_alias_entry";
  const auto twelfth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twelfth_request);
  if (!twelfth_emitted.succeeded()) {
    std::cerr << "cpu_branch twelfth-block C emission failed: "
              << twelfth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest thirteenth_request;
  thirteenth_request.words = prepared.thirteenth_words;
  thirteenth_request.base_pc = prepared.thirteenth_begin_pc;
  thirteenth_request.identity = first_request.identity;
  thirteenth_request.identity.symbol_stem =
      "cpu_branch_test_jalr_alias_output_call";
  const auto thirteenth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(thirteenth_request);
  if (!thirteenth_emitted.succeeded()) {
    std::cerr << "cpu_branch thirteenth-block C emission failed: "
              << thirteenth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest fourteenth_request;
  fourteenth_request.words = prepared.fourteenth_words;
  fourteenth_request.base_pc = prepared.fourteenth_begin_pc;
  fourteenth_request.identity = first_request.identity;
  fourteenth_request.identity.symbol_stem =
      "cpu_branch_test_bltzal_return";
  const auto fourteenth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(fourteenth_request);
  if (!fourteenth_emitted.succeeded()) {
    std::cerr << "cpu_branch fourteenth-block C emission failed: "
              << fourteenth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest fifteenth_request;
  fifteenth_request.words = prepared.fifteenth_words;
  fifteenth_request.base_pc = prepared.fifteenth_begin_pc;
  fifteenth_request.identity = first_request.identity;
  fifteenth_request.identity.symbol_stem =
      "cpu_branch_test_bltzal_caller";
  const auto fifteenth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(fifteenth_request);
  if (!fifteenth_emitted.succeeded()) {
    std::cerr << "cpu_branch fifteenth-block C emission failed: "
              << fifteenth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest sixteenth_request;
  sixteenth_request.words = prepared.sixteenth_words;
  sixteenth_request.base_pc = prepared.sixteenth_begin_pc;
  sixteenth_request.identity = first_request.identity;
  sixteenth_request.identity.symbol_stem =
      "cpu_branch_test_bltzal_entry";
  const auto sixteenth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(sixteenth_request);
  if (!sixteenth_emitted.succeeded()) {
    std::cerr << "cpu_branch sixteenth-block C emission failed: "
              << sixteenth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest seventeenth_request;
  seventeenth_request.words = prepared.seventeenth_words;
  seventeenth_request.base_pc = prepared.seventeenth_begin_pc;
  seventeenth_request.identity = first_request.identity;
  seventeenth_request.identity.symbol_stem =
      "cpu_branch_test_bltzal_output_call";
  const auto seventeenth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(seventeenth_request);
  if (!seventeenth_emitted.succeeded()) {
    std::cerr << "cpu_branch seventeenth-block C emission failed: "
              << seventeenth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest eighteenth_request;
  eighteenth_request.words = prepared.eighteenth_words;
  eighteenth_request.base_pc = prepared.eighteenth_begin_pc;
  eighteenth_request.identity = first_request.identity;
  eighteenth_request.identity.symbol_stem =
      "cpu_branch_test_bltzall_entry";
  const auto eighteenth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(eighteenth_request);
  if (!eighteenth_emitted.succeeded()) {
    std::cerr << "cpu_branch eighteenth-block C emission failed: "
              << eighteenth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest nineteenth_request;
  nineteenth_request.words = prepared.nineteenth_words;
  nineteenth_request.base_pc = prepared.nineteenth_begin_pc;
  nineteenth_request.identity = first_request.identity;
  nineteenth_request.identity.symbol_stem =
      "cpu_branch_test_bltzall_output_call";
  const auto nineteenth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(nineteenth_request);
  if (!nineteenth_emitted.succeeded()) {
    std::cerr << "cpu_branch nineteenth-block C emission failed: "
              << nineteenth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twentieth_request;
  twentieth_request.words = prepared.twentieth_words;
  twentieth_request.base_pc = prepared.twentieth_begin_pc;
  twentieth_request.identity = first_request.identity;
  twentieth_request.identity.symbol_stem =
      "cpu_branch_test_bgezal_return";
  const auto twentieth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twentieth_request);
  if (!twentieth_emitted.succeeded()) {
    std::cerr << "cpu_branch twentieth-block C emission failed: "
              << twentieth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twenty_first_request;
  twenty_first_request.words = prepared.twenty_first_words;
  twenty_first_request.base_pc = prepared.twenty_first_begin_pc;
  twenty_first_request.identity = first_request.identity;
  twenty_first_request.identity.symbol_stem =
      "cpu_branch_test_bgezal_caller";
  const auto twenty_first_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twenty_first_request);
  if (!twenty_first_emitted.succeeded()) {
    std::cerr << "cpu_branch twenty-first-block C emission failed: "
              << twenty_first_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twenty_second_request;
  twenty_second_request.words = prepared.twenty_second_words;
  twenty_second_request.base_pc = prepared.twenty_second_begin_pc;
  twenty_second_request.identity = first_request.identity;
  twenty_second_request.identity.symbol_stem =
      "cpu_branch_test_bgezal_entry";
  const auto twenty_second_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twenty_second_request);
  if (!twenty_second_emitted.succeeded()) {
    std::cerr << "cpu_branch twenty-second-block C emission failed: "
              << twenty_second_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twenty_third_request;
  twenty_third_request.words = prepared.twenty_third_words;
  twenty_third_request.base_pc = prepared.twenty_third_begin_pc;
  twenty_third_request.identity = first_request.identity;
  twenty_third_request.identity.symbol_stem =
      "cpu_branch_test_bgezal_output_call";
  const auto twenty_third_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twenty_third_request);
  if (!twenty_third_emitted.succeeded()) {
    std::cerr << "cpu_branch twenty-third-block C emission failed: "
              << twenty_third_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twenty_fourth_request;
  twenty_fourth_request.words = prepared.twenty_fourth_words;
  twenty_fourth_request.base_pc = prepared.twenty_fourth_begin_pc;
  twenty_fourth_request.identity = first_request.identity;
  twenty_fourth_request.identity.symbol_stem =
      "cpu_branch_test_bgezall_entry";
  const auto twenty_fourth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twenty_fourth_request);
  if (!twenty_fourth_emitted.succeeded()) {
    std::cerr << "cpu_branch twenty-fourth-block C emission failed: "
              << twenty_fourth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twenty_fifth_request;
  twenty_fifth_request.words = prepared.twenty_fifth_words;
  twenty_fifth_request.base_pc = prepared.twenty_fifth_begin_pc;
  twenty_fifth_request.identity = first_request.identity;
  twenty_fifth_request.identity.symbol_stem =
      "cpu_branch_test_bgezall_output_call";
  const auto twenty_fifth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twenty_fifth_request);
  if (!twenty_fifth_emitted.succeeded()) {
    std::cerr << "cpu_branch twenty-fifth-block C emission failed: "
              << twenty_fifth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twenty_sixth_request;
  twenty_sixth_request.words = prepared.twenty_sixth_words;
  twenty_sixth_request.base_pc = prepared.twenty_sixth_begin_pc;
  twenty_sixth_request.identity = first_request.identity;
  twenty_sixth_request.identity.symbol_stem =
      "cpu_branch_test_bgezall_return";
  const auto twenty_sixth_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twenty_sixth_request);
  if (!twenty_sixth_emitted.succeeded()) {
    std::cerr << "cpu_branch twenty-sixth-block C emission failed: "
              << twenty_sixth_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest twenty_seventh_request;
  twenty_seventh_request.words = prepared.twenty_seventh_words;
  twenty_seventh_request.base_pc = prepared.twenty_seventh_begin_pc;
  twenty_seventh_request.identity = first_request.identity;
  twenty_seventh_request.identity.symbol_stem =
      "cpu_branch_test_main_return";
  const auto twenty_seventh_emitted =
      psprecomp::recompiler::emit_main_call_block_c(twenty_seventh_request);
  if (!twenty_seventh_emitted.succeeded()) {
    std::cerr << "cpu_branch twenty-seventh-block C emission failed: "
              << twenty_seventh_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest synthetic_bltzal_request;
  synthetic_bltzal_request.words = {0x05100004U, 0x24020007U};
  synthetic_bltzal_request.base_pc = 0x08804510U;
  synthetic_bltzal_request.identity = first_request.identity;
  synthetic_bltzal_request.identity.symbol_stem =
      "cpu_branch_synthetic_bltzal";
  const auto synthetic_bltzal_emitted =
      psprecomp::recompiler::emit_main_call_block_c(
          synthetic_bltzal_request);
  if (!synthetic_bltzal_emitted.succeeded()) {
    std::cerr << "cpu_branch synthetic BLTZAL C emission failed: "
              << synthetic_bltzal_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest synthetic_bltzall_request;
  synthetic_bltzall_request.words = {0x05120004U, 0x24020007U};
  synthetic_bltzall_request.base_pc = 0x08804554U;
  synthetic_bltzall_request.identity = first_request.identity;
  synthetic_bltzall_request.identity.symbol_stem =
      "cpu_branch_synthetic_bltzall";
  const auto synthetic_bltzall_emitted =
      psprecomp::recompiler::emit_main_call_block_c(
          synthetic_bltzall_request);
  if (!synthetic_bltzall_emitted.succeeded()) {
    std::cerr << "cpu_branch synthetic BLTZALL C emission failed: "
              << synthetic_bltzall_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest synthetic_bgezal_request;
  synthetic_bgezal_request.words = {0x07f10004U, 0x24020007U};
  synthetic_bgezal_request.base_pc = 0x088045bcU;
  synthetic_bgezal_request.identity = first_request.identity;
  synthetic_bgezal_request.identity.symbol_stem =
      "cpu_branch_synthetic_bgezal";
  const auto synthetic_bgezal_emitted =
      psprecomp::recompiler::emit_main_call_block_c(
          synthetic_bgezal_request);
  if (!synthetic_bgezal_emitted.succeeded()) {
    std::cerr << "cpu_branch synthetic BGEZAL C emission failed: "
              << synthetic_bgezal_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }
  psprecomp::recompiler::CMainCallBlockRequest synthetic_bgezall_request;
  synthetic_bgezall_request.words = {0x07f30004U, 0x24020007U};
  synthetic_bgezall_request.base_pc = 0x08804600U;
  synthetic_bgezall_request.identity = first_request.identity;
  synthetic_bgezall_request.identity.symbol_stem =
      "cpu_branch_synthetic_bgezall";
  const auto synthetic_bgezall_emitted =
      psprecomp::recompiler::emit_main_call_block_c(
          synthetic_bgezall_request);
  if (!synthetic_bgezall_emitted.succeeded()) {
    std::cerr << "cpu_branch synthetic BGEZALL C emission failed: "
              << synthetic_bgezall_emitted.diagnostic.message << '\n';
    return EXIT_FAILURE;
  }

  std::ofstream output(argv[2], std::ios::binary | std::ios::trunc);
  if (!output) {
    std::cerr << "could not open generated cpu_branch C output\n";
    return EXIT_FAILURE;
  }
  output << first_emitted.source << '\n' << second_emitted.source << '\n'
         << third_emitted.source << '\n' << fourth_emitted.source
         << '\n' << fifth_emitted.source << '\n' << sixth_emitted.source
         << '\n' << seventh_emitted.source
         << '\n' << eighth_emitted.source << '\n' << ninth_emitted.source
         << '\n' << tenth_emitted.source << '\n' << eleventh_emitted.source
         << '\n' << twelfth_emitted.source
         << '\n' << thirteenth_emitted.source
         << '\n' << fourteenth_emitted.source
         << '\n' << fifteenth_emitted.source
         << '\n' << sixteenth_emitted.source
         << '\n' << seventeenth_emitted.source
         << '\n' << synthetic_bltzal_emitted.source
         << '\n' << eighteenth_emitted.source
         << '\n' << nineteenth_emitted.source
         << '\n' << synthetic_bltzall_emitted.source
         << '\n' << twentieth_emitted.source
         << '\n' << twenty_first_emitted.source
         << '\n' << twenty_second_emitted.source
         << '\n' << twenty_third_emitted.source
         << '\n' << twenty_fourth_emitted.source
         << '\n' << twenty_fifth_emitted.source
         << '\n' << twenty_sixth_emitted.source
         << '\n' << twenty_seventh_emitted.source
         << '\n' << synthetic_bgezal_emitted.source
         << '\n' << synthetic_bgezall_emitted.source
         << R"MANIFEST(

/* DEV_ORACLE-derived, data-only registration and integer invocation switch. */
#include "compiled_program.h"

static const PspCompiledGuestSpanV1 psprecomp_cpu_branch_spans[] = {
)MANIFEST"
         << "  {UINT32_C(0x" << std::hex << std::setfill('0')
         << std::setw(8) << prepared.second_begin_pc << "), UINT32_C(0x"
         << std::setw(8) << prepared.second_end_pc << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8) << prepared.third_begin_pc
         << "), UINT32_C(0x" << std::setw(8) << prepared.sixth_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8) << prepared.seventh_begin_pc
         << "), UINT32_C(0x" << std::setw(8) << prepared.eighth_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8) << prepared.ninth_begin_pc
         << "), UINT32_C(0x" << std::setw(8) << prepared.tenth_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8) << prepared.eleventh_begin_pc
         << "), UINT32_C(0x" << std::setw(8) << prepared.twelfth_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8)
         << prepared.thirteenth_begin_pc
         << "), UINT32_C(0x" << std::setw(8)
         << prepared.sixteenth_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8)
         << prepared.seventeenth_begin_pc
         << "), UINT32_C(0x" << std::setw(8)
         << prepared.eighteenth_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8)
         << prepared.nineteenth_begin_pc
         << "), UINT32_C(0x" << std::setw(8)
         << prepared.twenty_second_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8)
         << prepared.twenty_third_begin_pc
         << "), UINT32_C(0x" << std::setw(8)
         << prepared.twenty_fourth_end_pc
         << ")},\n"
         << "  {UINT32_C(0x" << std::setw(8)
         << prepared.twenty_fifth_begin_pc
         << "), UINT32_C(0x" << std::setw(8)
         << prepared.twenty_seventh_end_pc
         << ")}\n"
         << R"MANIFEST(};
static const PspCompiledManifestEntryV1 psprecomp_cpu_branch_entries[] = {
  {UINT32_C(301), UINT32_C(0),
   &psprecomp_cpu_branch_test_main_entry_block},
  {UINT32_C(302), UINT32_C(0),
   &psprecomp_cpu_branch_test_jal_entry_block},
  {UINT32_C(303), UINT32_C(0),
   &psprecomp_cpu_branch_test_jal_output_call_block},
  {UINT32_C(304), UINT32_C(0),
   &psprecomp_cpu_branch_test_jal_return_block},
  {UINT32_C(305), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_caller_block},
  {UINT32_C(306), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_entry_block},
  {UINT32_C(307), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_output_call_block},
  {UINT32_C(308), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_nonra_entry_block},
  {UINT32_C(309), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_nonra_output_call_block},
  {UINT32_C(310), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_nonra_order_entry_block},
  {UINT32_C(311), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_nonra_order_output_call_block},
  {UINT32_C(312), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_alias_entry_block},
  {UINT32_C(313), UINT32_C(0),
   &psprecomp_cpu_branch_test_jalr_alias_output_call_block},
  {UINT32_C(314), UINT32_C(0),
   &psprecomp_cpu_branch_test_bltzal_return_block},
  {UINT32_C(315), UINT32_C(0),
   &psprecomp_cpu_branch_test_bltzal_caller_block},
  {UINT32_C(316), UINT32_C(0),
   &psprecomp_cpu_branch_test_bltzal_entry_block},
  {UINT32_C(317), UINT32_C(0),
   &psprecomp_cpu_branch_test_bltzal_output_call_block},
  {UINT32_C(318), UINT32_C(0),
   &psprecomp_cpu_branch_test_bltzall_entry_block},
  {UINT32_C(319), UINT32_C(0),
   &psprecomp_cpu_branch_test_bltzall_output_call_block},
  {UINT32_C(320), UINT32_C(0),
   &psprecomp_cpu_branch_test_bgezal_return_block},
  {UINT32_C(321), UINT32_C(0),
   &psprecomp_cpu_branch_test_bgezal_caller_block},
  {UINT32_C(322), UINT32_C(0),
   &psprecomp_cpu_branch_test_bgezal_entry_block},
  {UINT32_C(323), UINT32_C(0),
   &psprecomp_cpu_branch_test_bgezal_output_call_block},
  {UINT32_C(324), UINT32_C(0),
   &psprecomp_cpu_branch_test_bgezall_entry_block},
  {UINT32_C(325), UINT32_C(0),
   &psprecomp_cpu_branch_test_bgezall_output_call_block},
  {UINT32_C(326), UINT32_C(0),
   &psprecomp_cpu_branch_test_bgezall_return_block},
  {UINT32_C(327), UINT32_C(0),
   &psprecomp_cpu_branch_test_main_return_block}
};
static const PspCompiledArtifactManifestV1 psprecomp_cpu_branch_artifacts[] = {
  {
)MANIFEST"
         << "    \"" << provenance.module << "\",\n"
         << R"MANIFEST(    PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(10),
    psprecomp_cpu_branch_spans, UINT32_C(27), UINT32_C(0),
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
    case UINT32_C(304):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jal_return(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(305):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_caller(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(306):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(307):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_output_call(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(308):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_nonra_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(309):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_nonra_output_call(runtime,
                                                                     exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(310):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_nonra_order_entry(runtime,
                                                                     exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(311):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_nonra_order_output_call(
              runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(312):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_alias_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(313):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_jalr_alias_output_call(runtime,
                                                                     exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(314):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bltzal_return(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(315):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bltzal_caller(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(316):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bltzal_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(317):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bltzal_output_call(runtime,
                                                                 exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(318):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bltzall_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(319):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bltzall_output_call(runtime,
                                                                  exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(320):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bgezal_return(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(321):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bgezal_caller(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(322):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bgezal_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(323):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bgezal_output_call(runtime,
                                                                 exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(324):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bgezall_entry(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(325):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bgezall_output_call(runtime,
                                                                  exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(326):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_bgezall_return(runtime, exit);
      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
    case UINT32_C(327):
      if (runtime == NULL || exit == NULL || generated_result == NULL)
        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
      *generated_result =
          psprecomp_generated_cpu_branch_test_main_return(runtime, exit);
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
