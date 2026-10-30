#include "allegrex_isa.generated.h"

#include <cstdint>
#include <iostream>
#include <string_view>

using namespace psprecomp::allegrex;

namespace {
int failures = 0;

void check(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}
}  // namespace

int main() {
  const InstructionInfo* table = instruction_table();
  check(instruction_count() >= 80, "initial table unexpectedly small");

  // Every declared canonical vector (the match encoding) decodes and round
  // trips. Then vary every operand at once to prove fields are extracted and
  // re-encoded rather than merely accepting the canonical word.
  for (std::size_t index = 0; index < instruction_count(); ++index) {
    const auto& info = table[index];
    const CpuProfile profile = (info.profile_bits & 1u) != 0 ? CpuProfile::kMain
                                                             : CpuProfile::kMediaEngine;
    auto canonical = decode(info.match, profile);
    check(canonical.status == DecodeStatus::kDecoded, "canonical vector did not decode");
    check(canonical.instruction == &info, "canonical vector selected wrong row");
    check(canonical_encoding(canonical) == info.match, "canonical vector did not round trip");

    std::uint32_t varied_word = info.match;
    for (std::uint8_t operand = 0; operand < canonical.operand_count; ++operand) {
      const auto kind = canonical.operands[operand].kind;
      (void)kind;
      // Use the descriptor-independent public round-trip surface: assigning a
      // width-safe low value is enough to perturb all nonzero-width fields.
      canonical.operands[operand].raw = 1u;
    }
    varied_word = canonical_encoding(canonical);
    auto varied = decode(varied_word, profile);
    check(varied.status == DecodeStatus::kDecoded && varied.instruction == &info,
          "operand variation changed decode row");
    check(canonical_encoding(varied) == varied_word, "operand variation did not round trip");
  }

  struct PinnedVector { std::uint32_t word; std::string_view name; };
  constexpr PinnedVector vectors[] = {
      {0x00221902u, "rotr"}, {0x00853046u, "rotrv"},
      {0x7C223900u, "ext"}, {0x7C223904u, "ins"},
      {0x7C021C20u, "seb"}, {0x7C021E20u, "seh"},
      {0x7C021D20u, "bitrev"}, {0x7C0218A0u, "wsbh"},
      {0x0085302Cu, "max"}, {0x0085302Du, "min"},
      {0x0085001Cu, "madd"}, {0x0085002Eu, "msub"},
      {0x02AF378Cu, "syscall"}, {0x02AF378Du, "break"},
      {0x40026000u, "mfc0_status"}, {0x40036800u, "mfc0_cause"},
      {0x40028000u, "mfc0_config"},
      {0x4018C000u, "mfc0_register24"},
      {0x40047000u, "mfc0_epc"}, {0x4008C800u, "mfc0_ebase"},
      {0x4009F000u, "mfc0_error_epc"},
      {0x408A7000u, "mtc0_epc"}, {0x408BF000u, "mtc0_error_epc"},
      {0x4080E000u, "mtc0_tag_lo"}, {0x4080E800u, "mtc0_tag_hi"},
      {0x42000018u, "eret"}, {0x4089C800u, "mtc0_ebase"},
      {0x4042F800u, "cfc0"}, {0x40C40000u, "ctc0"},
      {0x44086000u, "mfc1"}, {0x4489F800u, "mtc1"},
      {0xC4400004u, "lwc1"}, {0xE4400004u, "swc1"},
      {0x460060C6u, "movs"}, {0x4600FFC6u, "movs"},
      {0x44420000u, "cfc1_fcr0"}, {0x4443F800u, "cfc1_fcr31"},
      {0x44C40000u, "ctc1_fcr0"}, {0x44C2F800u, "ctc1_fcr31"},
      {0x4500FFFEu, "bc1f"}, {0x45010003u, "bc1t"},
      {0x45020003u, "bc1fl"}, {0x45030003u, "bc1tl"},
      {0x4862003Fu, "mfv"}, {0x48E4007Fu, "mtv"},
      {0xDC00F824u, "vpfxs"}, {0xDD001F25u, "vpfxt"},
      {0xDE000055u, "vpfxd"},
      {0xC864FFF3u, "lvs"}, {0xE864FFF3u, "svs"},
      {0xD864FFF1u, "lvq"}, {0xF864FFF1u, "svq"},
      {0xD480000Cu, "lvlq"}, {0xD4800002u, "lvrq"},
      {0xF4A1000Cu, "svlq"}, {0xF4A10002u, "svrq"},
      {0x70020024u, "mfic"}, {0x70040026u, "mtic"},
      {0x8C85FFF0u, "lw"}, {0xE0850010u, "sc"}, {0xBC850020u, "cache"},
  };
  for (const auto& vector : vectors) {
    const auto decoded = decode_main(vector.word);
    check(decoded.status == DecodeStatus::kDecoded, "pinned raw vector did not decode");
    check(decoded.instruction != nullptr && decoded.instruction->mnemonic == vector.name,
          "pinned raw vector selected wrong mnemonic");
    check(canonical_encoding(decoded) == vector.word, "pinned raw vector did not round trip");
    if (vector.word == 0x8C85FFF0u) {
      check(decoded.operands[2].signed_value == -16, "signed memory offset extraction failed");
    }
    if (vector.word == 0x7C223900u) {
      check(decoded.operands[2].kind == OperandKind::kExtSizeMinusOne &&
                decoded.operands[2].raw == 7u && decoded.operands[3].kind == OperandKind::kLsb &&
                decoded.operands[3].raw == 4u,
            "ext size-minus-one/lsb fields were mislabeled or misdecoded");
    }
    if (vector.word == 0xC4400004u) {
      check(decoded.operands[1].kind == OperandKind::kFt &&
                decoded.operands[1].raw == 0u &&
                decoded.operands[2].signed_value == 4,
            "LWC1 FT or signed offset extraction failed");
    }
    if (vector.word == 0x460060C6u) {
      check(decoded.operands[0].kind == OperandKind::kFs &&
                decoded.operands[0].raw == 12u &&
                decoded.operands[1].kind == OperandKind::kFd &&
                decoded.operands[1].raw == 3u &&
                decoded.instruction->mask == 0xFFFF003Fu &&
                decoded.instruction->match == 0x46000006u &&
                decoded.instruction->semantics_binding ==
                    ExecutionSemanticsBinding::kCop1MoveV1,
            "MOV.S FS/FD fields or raw-copy binding diverged");
    }
    if (vector.word == 0xC864FFF3u) {
      check(decoded.operands[1].kind == OperandKind::kVt5 &&
                decoded.operands[1].raw == 4u &&
                decoded.operands[2].kind == OperandKind::kImm14 &&
                decoded.operands[2].signed_value == -4 &&
                decoded.operands[3].kind == OperandKind::kVt2 &&
                decoded.operands[3].raw == 3u,
            "LVS split VPR or signed word offset extraction failed");
    }
    if (vector.word == 0xDC00F824u) {
      check(decoded.operands[0].kind == OperandKind::kPrefixSt &&
                decoded.operands[0].raw == 0xF824u &&
                decoded.instruction->mask == 0xFFF00000u &&
                decoded.instruction->semantics_binding ==
                    ExecutionSemanticsBinding::kVfpuPrefixV1,
            "VPFXS raw field, mask, or execution binding diverged");
    }
    if (vector.word == 0x40026000u) {
      check(decoded.operands[0].kind == OperandKind::kRt &&
                decoded.operands[0].raw == 2u &&
                decoded.instruction->mask == 0xFFE0FFFFu &&
                decoded.instruction->semantics_binding ==
                    ExecutionSemanticsBinding::kCop0TransferV1,
            "MFC0 Status exact register binding diverged");
    }
    if (vector.word == 0x4042F800u) {
      check(decoded.operands[0].kind == OperandKind::kRt &&
                decoded.operands[0].raw == 2u &&
                decoded.operands[1].kind == OperandKind::kRd &&
                decoded.operands[1].raw == 31u &&
                decoded.instruction->mask == 0xFFE007FFu,
            "CFC0 RT/control-index fields or fixed-bit mask diverged");
    }
    if (vector.word == 0x42000018u) {
      check(decoded.operand_count == 0u &&
                decoded.instruction->mask == 0xFFFFFFFFu &&
                decoded.instruction->control ==
                    ControlFlow::kExceptionReturn &&
                decoded.instruction->semantics_binding ==
                    ExecutionSemanticsBinding::kExceptionReturnV1,
            "ERET exact exception-return binding diverged");
    }
    if (vector.word == 0xDE000055u) {
      check(decoded.operands[0].kind == OperandKind::kPrefixD &&
                decoded.operands[0].raw == 0x55u &&
                decoded.instruction->mask == 0xFFFFF000u &&
                decoded.instruction->semantics_binding ==
                    ExecutionSemanticsBinding::kVfpuPrefixV1,
            "VPFXD raw field, mask, or execution binding diverged");
    }
    if (vector.word == 0x02AF378Cu) {
      check(decoded.operands[0].kind == OperandKind::kCode20 &&
                decoded.operands[0].raw == 0xABCDEu &&
                decoded.instruction->semantics_binding ==
                    ExecutionSemanticsBinding::kSyscallExceptionV1,
            "syscall CODE20 or dedicated execution binding diverged");
    }
    if (vector.word == 0x02AF378Du) {
      check(decoded.operands[0].kind == OperandKind::kCode20 &&
                decoded.operands[0].raw == 0xABCDEu &&
                decoded.instruction->semantics_binding ==
                    ExecutionSemanticsBinding::kBreakpointExceptionV1,
            "break CODE20 or dedicated execution binding diverged");
    }
  }

  DecodeContext context;
  context.pc = 0x88001234u;
  context.module = "loadcore.prx";
  context.segment = ".text";
  context.edge_provenance = "authoritative export";
  context.post_relocation_digest = "sha256:test";
  context.last_executable_writer = "loader";
  context.instruction_visibility_epoch = 17;
  auto wrong_profile = decode_main(0x68E20001u, context);
  check(wrong_profile.status == DecodeStatus::kProfileViolation, "ME opcode accepted on main CPU");
  check(wrong_profile.instruction != nullptr && wrong_profile.instruction->mnemonic == "mfvme",
        "profile violation lost recognized instruction identity");
  check(wrong_profile.diagnostic.pc == context.pc && wrong_profile.diagnostic.module == context.module &&
            wrong_profile.diagnostic.raw_word == 0x68E20001u &&
            wrong_profile.diagnostic.profile == CpuProfile::kMain &&
            wrong_profile.diagnostic.segment == context.segment &&
            wrong_profile.diagnostic.edge_provenance == context.edge_provenance &&
            wrong_profile.diagnostic.post_relocation_digest == context.post_relocation_digest &&
            wrong_profile.diagnostic.last_executable_writer == context.last_executable_writer &&
            wrong_profile.diagnostic.instruction_visibility_epoch == 17,
        "profile diagnostic lost execution provenance");
  check(decode_media_engine(0x68020001u).status == DecodeStatus::kUnknown,
        "mfvme accepted without its mandatory rs=7 selector");

  auto mfvme = decode_media_engine(0x68E20001u, context);
  check(mfvme.status == DecodeStatus::kDecoded, "mfvme rejected on ME");
  check(mfvme.instruction != nullptr &&
            mfvme.instruction->readiness == ExecutionReadiness::kRecognizedUnimplemented,
        "mfvme lost recognized-but-unimplemented metadata");
  Diagnostic gate_diagnostic;
  check(!execution_gate(mfvme, gate_diagnostic), "unimplemented ME opcode passed execution gate");
  check(gate_diagnostic.message.find("no executable semantics") != std::string::npos,
        "execution rejection was not loud");

  auto dbreak = decode_media_engine(0x7000003Fu, context);
  check(dbreak.status == DecodeStatus::kDecoded && dbreak.instruction != nullptr &&
            dbreak.instruction->mnemonic == "dbreak",
        "ME dbreak vector did not decode");
  check(!execution_gate(dbreak, gate_diagnostic), "dbreak passed execution gate");
  InstructionInfo forged_dbreak = *dbreak.instruction;
  forged_dbreak.readiness = ExecutionReadiness::kExecutable;
  auto forged_decode = dbreak;
  forged_decode.instruction = &forged_dbreak;
  check(!execution_gate(forged_decode, gate_diagnostic),
        "execution gate trusted forged readiness without a semantics binding");
  check(gate_diagnostic.message.find("no executable semantics") != std::string::npos,
        "forged-readiness rejection was not loud");
  auto syscall_decode = decode_main(0x02AF378Cu, context);
  check(syscall_decode.status == DecodeStatus::kDecoded &&
            syscall_decode.instruction != nullptr,
        "SYSCALL forgery probe did not decode");
  InstructionInfo forged_syscall = *syscall_decode.instruction;
  forged_syscall.semantics_binding = ExecutionSemanticsBinding::kIntegerCoreV1;
  syscall_decode.instruction = &forged_syscall;
  check(!execution_gate(syscall_decode, gate_diagnostic),
        "execution gate accepted SYSCALL through the generic integer binding");
  check(gate_diagnostic.message.find("no executable semantics") != std::string::npos,
        "forged-SYSCALL binding rejection was not loud");
  auto break_decode = decode_main(0x02AF378Du, context);
  check(break_decode.status == DecodeStatus::kDecoded &&
            break_decode.instruction != nullptr,
        "BREAK forgery probe did not decode");
  InstructionInfo forged_break = *break_decode.instruction;
  forged_break.semantics_binding = ExecutionSemanticsBinding::kSyscallExceptionV1;
  break_decode.instruction = &forged_break;
  check(!execution_gate(break_decode, gate_diagnostic),
        "execution gate accepted BREAK through the SYSCALL binding");
  check(decode_main(0x7000003Fu).status == DecodeStatus::kProfileViolation,
        "dbreak accepted on main CPU");
  check(decode_media_engine(0x7000007Fu).status == DecodeStatus::kUnknown,
        "noncanonical dbreak encoding was accepted");
  check(decode_main(0x4008C801u).status == DecodeStatus::kUnknown &&
            decode_main(0x4089C804u).status == DecodeStatus::kUnknown,
        "Allegrex COP0 move accepted nonzero fixed low bits");
  for (std::uint32_t rd = 0U; rd < 32U; ++rd) {
    const auto mfc = decode_main(0x40020000u | (rd << 11U));
    const auto mtc = decode_main(0x40820000u | (rd << 11U));
    const bool executable_read =
        rd == 9U || rd == 12U || rd == 13U || rd == 14U || rd == 16U ||
        rd == 22U || rd == 24U || rd == 25U || rd == 30U;
    const bool count_read = rd == 9U;
    // Count/Compare already have guarded interpreter semantics; Cause now
    // joins them under the explicit software-RMW profile. This is metadata
    // readiness, not admission of arbitrary CPU state or every Cause write.
    const bool executable_write =
        rd == 9U || rd == 11U || rd == 12U || rd == 13U || rd == 14U ||
        rd == 25U || rd == 28U || rd == 29U || rd == 30U;
    check(mfc.status == (executable_read
                            ? DecodeStatus::kDecoded
                            : DecodeStatus::kUnknown) &&
              mtc.status == (executable_write
                            ? DecodeStatus::kDecoded
                            : DecodeStatus::kUnknown),
          "exact CP0 RD classification admitted a broad register row");
    if (count_read) {
      check(mfc.instruction->readiness ==
                    ExecutionReadiness::kExecutable &&
                execution_gate(mfc, gate_diagnostic),
            "MFC0 Count failed the interpreter execution gate");
    }
    if (executable_write) {
      check(mtc.instruction->readiness ==
                    ExecutionReadiness::kExecutable &&
                execution_gate(mtc, gate_diagnostic),
            "guarded executable MTC0 register lost its execution binding");
    }
    const auto me_read_status =
        (rd == 16U || rd == 24U) ? DecodeStatus::kProfileViolation
                                 : mfc.status;
    const auto me_write_status =
        (rd == 25U || rd == 28U || rd == 29U)
            ? DecodeStatus::kProfileViolation
            : mtc.status;
    check(decode_media_engine(0x40020000u | (rd << 11U)).status ==
                  me_read_status &&
              decode_media_engine(0x40820000u | (rd << 11U)).status ==
                  me_write_status,
          "shared CP0 register classification diverged on the ME");
  }
  check(decode_main(0x42000019u).status == DecodeStatus::kUnknown &&
            decode_main(0x42000818u).status == DecodeStatus::kUnknown,
        "ERET accepted a noncanonical bit variant");
  for (std::uint32_t control = 0U; control < 32U; ++control) {
    const auto cfc0 = decode_main(0x40420000u | (control << 11U));
    const auto ctc0 = decode_main(0x40C30000u | (control << 11U));
    check(cfc0.status == DecodeStatus::kDecoded &&
              ctc0.status == DecodeStatus::kDecoded &&
              cfc0.instruction != nullptr && ctc0.instruction != nullptr &&
              cfc0.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              ctc0.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              execution_gate(cfc0, gate_diagnostic) &&
              execution_gate(ctc0, gate_diagnostic),
          "COP0 control bank lost its promoted executable row contract");
    check(decode_media_engine(0x40420000u | (control << 11U)).status ==
                  DecodeStatus::kProfileViolation &&
              decode_media_engine(0x40C30000u | (control << 11U)).status ==
                  DecodeStatus::kProfileViolation,
          "unproven ME COP0 control bank escaped the profile gate");
  }
  check(decode_main(0x40420001u).status == DecodeStatus::kUnknown &&
            decode_main(0x40C30001u).status == DecodeStatus::kUnknown &&
            decode_main(0x40620000u).status == DecodeStatus::kUnknown &&
            decode_main(0x40E30000u).status == DecodeStatus::kUnknown,
        "COP0 control move accepted nonzero low bits or adjacent rs values");
  check(decode_main(0x44086001u).status == DecodeStatus::kUnknown &&
            decode_main(0x4489F804u).status == DecodeStatus::kUnknown,
        "COP1 move accepted nonzero fixed low bits");
  check(decode_main(0x460160C6u).status == DecodeStatus::kUnknown,
        "MOV.S accepted a nonzero fixed FT field");
  check(decode_main(0x468060C6u).status == DecodeStatus::kUnknown,
        "MOV.S accepted a wrong format");
  const auto adjacent_abs = decode_main(0x460060C5u);
  const auto adjacent_neg = decode_main(0x460060C7u);
  check(adjacent_abs.status == DecodeStatus::kDecoded &&
            adjacent_abs.instruction != nullptr &&
            adjacent_abs.instruction->mnemonic == "abss" &&
            adjacent_neg.status == DecodeStatus::kDecoded &&
            adjacent_neg.instruction != nullptr &&
            adjacent_neg.instruction->mnemonic == "negs",
        "MOV.S collided with adjacent ABS.S/NEG.S functions");
  check(decode_media_engine(0x460060C6u).status == DecodeStatus::kDecoded,
        "shared MOV.S was hidden from the Media Engine COP1 profile");
  // ABS.S/NEG.S are the first promoted scalar-COP1 slice: pure sign-bit
  // operations bound to cop1_sign_v1, shared by Main and ME like MOV.S.
  check(adjacent_abs.instruction->mask == 0xFFFF003Fu &&
            adjacent_abs.instruction->match == 0x46000005u &&
            adjacent_abs.instruction->readiness ==
                ExecutionReadiness::kExecutable &&
            adjacent_abs.instruction->semantics_binding ==
                ExecutionSemanticsBinding::kCop1SignV1 &&
            canonical_encoding(adjacent_abs) == 0x460060C5u &&
            execution_gate(adjacent_abs, gate_diagnostic) &&
            adjacent_neg.instruction->mask == 0xFFFF003Fu &&
            adjacent_neg.instruction->match == 0x46000007u &&
            adjacent_neg.instruction->readiness ==
                ExecutionReadiness::kExecutable &&
            adjacent_neg.instruction->semantics_binding ==
                ExecutionSemanticsBinding::kCop1SignV1 &&
            canonical_encoding(adjacent_neg) == 0x460060C7u &&
            execution_gate(adjacent_neg, gate_diagnostic),
        "ABS.S/NEG.S lost their promoted executable cop1_sign_v1 contract");
  check(decode_media_engine(0x460060C5u).status == DecodeStatus::kDecoded &&
            decode_media_engine(0x460060C7u).status == DecodeStatus::kDecoded,
        "shared ABS.S/NEG.S were hidden from the Media Engine COP1 profile");
  // ADD.S/SUB.S/MUL.S/DIV.S/SQRT.S (functions 0x00-0x04) are the fourth and
  // final promoted scalar-COP1 slice: bound to cop1_arith_v1, shared by Main
  // and ME like every prior promoted family. ADD.S/SUB.S/MUL.S/DIV.S take
  // (FT, FS, FD) operands (mask leaves bits 20..6 free); SQRT.S alone shares
  // the (FS, FD) shape (and mask) with ABS.S/NEG.S/the W.S conversions.
  struct ExecutableArithVector {
    std::uint32_t word;
    std::string_view name;
    std::uint32_t mask;
  };
  constexpr ExecutableArithVector arith_vectors[] = {
      {0x460208C0u, "adds", 0xFFE0003Fu},
      {0x460208C1u, "subs", 0xFFE0003Fu},
      {0x460208C2u, "muls", 0xFFE0003Fu},
      {0x460208C3u, "divs", 0xFFE0003Fu},
      {0x46000844u, "sqrts", 0xFFFF003Fu},
  };
  for (const auto& vector : arith_vectors) {
    const auto main = decode_main(vector.word);
    const auto media_engine = decode_media_engine(vector.word);
    check(main.status == DecodeStatus::kDecoded &&
              media_engine.status == DecodeStatus::kDecoded &&
              main.instruction != nullptr &&
              media_engine.instruction == main.instruction &&
              main.instruction->mnemonic == vector.name &&
              main.instruction->mask == vector.mask &&
              main.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              main.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop1ArithV1 &&
              canonical_encoding(main) == vector.word &&
              execution_gate(main, gate_diagnostic) &&
              execution_gate(media_engine, gate_diagnostic),
          "scalar COP1 arithmetic row lost its promoted executable "
          "cop1_arith_v1 contract");
  }
  // The 16 C.cond.S compares (functions 0x30-0x3F) are the second promoted
  // scalar-COP1 slice: bound to cop1_compare_v1, shared by Main and ME like
  // ABS.S/NEG.S/MOV.S. Unlike the sign family they take (FT, FS) operands
  // (no destination register: the result is FCC0, fcr31 bit 23).
  struct ExecutableCompareVector {
    std::uint32_t word;
    std::string_view name;
  };
  constexpr ExecutableCompareVector compare_vectors[] = {
      {0x46020830u, "cfs"},   {0x46020831u, "cuns"},
      {0x46020832u, "ceqs"},  {0x46020833u, "cueqs"},
      {0x46020834u, "colts"}, {0x46020835u, "cults"},
      {0x46020836u, "coles"}, {0x46020837u, "cules"},
      {0x46020838u, "csfs"},  {0x46020839u, "cngles"},
      {0x4602083Au, "cseqs"}, {0x4602083Bu, "cngls"},
      {0x4602083Cu, "clts"},  {0x4602083Du, "cnges"},
      {0x4602083Eu, "cles"},  {0x4602083Fu, "cngts"},
  };
  for (const auto& vector : compare_vectors) {
    const auto main = decode_main(vector.word);
    const auto media_engine = decode_media_engine(vector.word);
    check(main.status == DecodeStatus::kDecoded &&
              media_engine.status == DecodeStatus::kDecoded &&
              main.instruction != nullptr &&
              media_engine.instruction == main.instruction &&
              main.instruction->mnemonic == vector.name &&
              main.instruction->mask == 0xFFE007FFu &&
              main.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              main.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop1CompareV1 &&
              canonical_encoding(main) == vector.word &&
              execution_gate(main, gate_diagnostic) &&
              execution_gate(media_engine, gate_diagnostic),
          "C.cond.S row lost its promoted executable cop1_compare_v1 contract");
  }
  // TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S/CVT.S.W are the third promoted
  // scalar-COP1 slice: bound to cop1_convert_v1, shared by Main and ME like
  // ABS.S/NEG.S/C.cond.S. The first four share format 16 (S) and the
  // (FS, FD) operand shape with ABS.S/NEG.S; CVT.S.W alone uses format 20
  // (W) -- same operand shape and mask, different fixed format bits.
  struct ExecutableConvertVector {
    std::uint32_t word;
    std::string_view name;
  };
  constexpr ExecutableConvertVector convert_vectors[] = {
      {0x4600084Du, "truncws"}, {0x4600084Eu, "ceilws"},
      {0x4600084Fu, "floorws"}, {0x46000864u, "cvtws"},
      {0x46800860u, "cvtsw"},
  };
   for (const auto& vector : convert_vectors) {
    const auto main = decode_main(vector.word);
    const auto media_engine = decode_media_engine(vector.word);
    check(main.status == DecodeStatus::kDecoded &&
              media_engine.status == DecodeStatus::kDecoded &&
              main.instruction != nullptr &&
              media_engine.instruction == main.instruction &&
              main.instruction->mnemonic == vector.name &&
              main.instruction->mask == 0xFFFF003Fu &&
              main.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              main.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop1ConvertV1 &&
              canonical_encoding(main) == vector.word &&
              execution_gate(main, gate_diagnostic) &&
              execution_gate(media_engine, gate_diagnostic),
          "W.S/S.W conversion row lost its promoted executable "
          "cop1_convert_v1 contract");
  }
  // The COP0 control-bank rows are promoted to executable with one
  // firmware-pinned executed index: CFC0/CTC0 execute only control 13
  // (uOFW's COP0_CTRL_IS_INTERRUPT) and fail closed elsewhere at run time,
  // so the readiness contract here covers the whole row while the
  // interpreter/guarded-operation tests pin the index gate. Main-only, with
  // MFC0 state register 24 separately Main-only behind an explicit seed, while
  // MFC0 from state register 22 (CPU ID) is the shared read-only row.
  {
    const auto cfc0 = decode_main(0x40426800u);  // cfc0 $5,$13
    check(cfc0.status == DecodeStatus::kDecoded &&
              cfc0.instruction != nullptr &&
              cfc0.instruction->mnemonic == "cfc0" &&
              cfc0.instruction->mask == 0xFFE007FFu &&
              cfc0.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              cfc0.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              execution_gate(cfc0, gate_diagnostic),
          "CFC0 row lost its promoted executable cop0_transfer_v1 contract");
    const auto ctc0 = decode_main(0x40C2F800u);  // ctc0 $5,$31
    check(ctc0.status == DecodeStatus::kDecoded &&
              ctc0.instruction != nullptr &&
              ctc0.instruction->mnemonic == "ctc0" &&
              ctc0.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              ctc0.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              execution_gate(ctc0, gate_diagnostic),
          "CTC0 row lost its promoted executable cop0_transfer_v1 contract");
    const auto mtc0_ebase = decode_main(0x4089C800u);  // mtc0 $9,$25
    check(mtc0_ebase.status == DecodeStatus::kDecoded &&
              mtc0_ebase.instruction != nullptr &&
              mtc0_ebase.instruction->mnemonic == "mtc0_ebase" &&
              mtc0_ebase.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              mtc0_ebase.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              execution_gate(mtc0_ebase, gate_diagnostic),
          "MTC0 data register 25 row lost its guarded executable cop0_transfer_v1 contract");
    const auto cpuid = decode_main(0x4003B000u);  // mfc0 $3,$22
    check(cpuid.status == DecodeStatus::kDecoded &&
              cpuid.instruction != nullptr &&
              cpuid.instruction->mnemonic == "mfc0_cpuid" &&
              cpuid.instruction->mask == 0xFFE0FFFFu &&
              cpuid.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              cpuid.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              canonical_encoding(cpuid) == 0x4003B000u &&
              execution_gate(cpuid, gate_diagnostic),
          "MFC0 CPUID row lost its promoted executable cop0_transfer_v1 "
          "contract");
    const auto config = decode_main(0x40038000u);  // mfc0 $3,Config
    check(config.status == DecodeStatus::kDecoded &&
              config.instruction != nullptr &&
              config.instruction->mnemonic == "mfc0_config" &&
              config.instruction->mask == 0xFFE0FFFFu &&
              config.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              config.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              canonical_encoding(config) == 0x40038000u &&
              execution_gate(config, gate_diagnostic),
          "MFC0 Config row lost its Main executable cop0_transfer_v1 contract");
    const auto me_config = decode_media_engine(0x40038000u);
    check(me_config.status == DecodeStatus::kProfileViolation,
          "MFC0 Config row became advertised on ME without evidence");
    const auto register24 = decode_main(0x4018C000u);  // mfc0 t8,$24
    check(register24.status == DecodeStatus::kDecoded &&
              register24.instruction != nullptr &&
              register24.instruction->mnemonic == "mfc0_register24" &&
              register24.instruction->mask == 0xFFE0FFFFu &&
              register24.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              register24.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              canonical_encoding(register24) == 0x4018C000u &&
              execution_gate(register24, gate_diagnostic),
          "MFC0 CP0 register 24 row lost its Main executable "
          "cop0_transfer_v1 contract");
    const auto me_register24 = decode_media_engine(0x4018C000u);
    check(me_register24.status == DecodeStatus::kProfileViolation,
          "MFC0 CP0 register 24 row became advertised on ME without "
          "evidence");
    const auto status_write = decode_main(0x409A6000u);  // mtc0 k0,Status
    check(status_write.status == DecodeStatus::kDecoded &&
              status_write.instruction != nullptr &&
              status_write.instruction->mnemonic == "mtc0_status" &&
              status_write.instruction->mask == 0xFFE0FFFFu &&
              status_write.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              status_write.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              canonical_encoding(status_write) == 0x409A6000u &&
              execution_gate(status_write, gate_diagnostic),
          "MTC0 Status lost its bounded executable cop0_transfer_v1 "
          "contract");
    for (const auto& cause_write : {decode_main(0x40826800u),
                                   decode_media_engine(0x40826800u)}) {
      check(cause_write.status == DecodeStatus::kDecoded &&
                cause_write.instruction != nullptr &&
                cause_write.instruction->mnemonic == "mtc0_cause" &&
                cause_write.instruction->mask == 0xFFE0FFFFu &&
                cause_write.instruction->semantics_binding ==
                    ExecutionSemanticsBinding::kCop0TransferV1 &&
                execution_gate(cause_write, gate_diagnostic),
            "MTC0 Cause lost shared decode geometry or guarded interpreter binding");
    }
    const auto tag_lo_write = decode_main(0x4080E000u);  // mtc0 zero,TagLo
    const auto tag_hi_write = decode_main(0x4081E800u);  // mtc0 at,TagHi
    check(tag_lo_write.status == DecodeStatus::kDecoded &&
              tag_lo_write.instruction != nullptr &&
              tag_lo_write.instruction->mnemonic == "mtc0_tag_lo" &&
              tag_lo_write.instruction->mask == 0xFFE0FFFFu &&
              tag_lo_write.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              tag_lo_write.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              canonical_encoding(tag_lo_write) == 0x4080E000u &&
              execution_gate(tag_lo_write, gate_diagnostic),
          "MTC0 TagLo row lost its Main executable cop0_transfer_v1 contract");
    check(tag_hi_write.status == DecodeStatus::kDecoded &&
              tag_hi_write.instruction != nullptr &&
              tag_hi_write.instruction->mnemonic == "mtc0_tag_hi" &&
              tag_hi_write.instruction->mask == 0xFFE0FFFFu &&
              tag_hi_write.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              tag_hi_write.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kCop0TransferV1 &&
              canonical_encoding(tag_hi_write) == 0x4081E800u &&
              execution_gate(tag_hi_write, gate_diagnostic),
          "MTC0 TagHi row lost its Main executable cop0_transfer_v1 contract");
    check(decode_media_engine(0x4080E000u).status ==
                  DecodeStatus::kProfileViolation &&
              decode_media_engine(0x4081E800u).status ==
                  DecodeStatus::kProfileViolation,
          "MTC0 TagLo/TagHi rows became advertised on ME without evidence");
  }
  for (const std::uint32_t word :
       {0x46010804u, 0x4601080Du, 0x46810820u,
        0x46000870u, 0x46000872u, 0x46000930u,
        0x4600080Cu, 0x46000810u, 0x46210800u, 0x46A00820u}) {
    check(decode_main(word).status == DecodeStatus::kUnknown &&
              decode_media_engine(word).status == DecodeStatus::kUnknown,
          "scalar COP1 recognition admitted a reserved field or format");
  }
  check(decode_media_engine(0xDC00F824u).status ==
                DecodeStatus::kProfileViolation &&
            decode_main(0xDC10F824u).status == DecodeStatus::kUnknown &&
            decode_main(0xDE001055u).status == DecodeStatus::kUnknown,
        "VFPU prefix profile or fixed-bit rejection diverged");
  for (std::uint32_t control = 0U; control < 32U; ++control) {
    const auto cfc = decode_main(0x44420000u | (control << 11U));
    const bool supported_cfc = control == 0U ||
                               (control >= 25U && control <= 28U) ||
                               control == 31U;
    check((cfc.status == DecodeStatus::kDecoded) == supported_cfc,
          "CFC1 control-index rejection set diverged");
    const auto ctc = decode_main(0x44C20000u | (control << 11U));
    check((ctc.status == DecodeStatus::kDecoded) ==
              (control == 0U || control == 31U),
          "CTC1 control-index rejection set diverged");
  }
  check(decode_main(0x44420001u).status == DecodeStatus::kUnknown &&
            decode_main(0x44C20001u).status == DecodeStatus::kUnknown,
        "COP1 control move accepted nonzero fixed low bits");
  const auto ctc1_fcr31 = decode_main(0x44C2F800u);
  check(ctc1_fcr31.status == DecodeStatus::kDecoded &&
            ctc1_fcr31.instruction != nullptr &&
            ctc1_fcr31.instruction->readiness ==
                ExecutionReadiness::kExecutable &&
            execution_gate(ctc1_fcr31, gate_diagnostic),
        "CTC1 FCR31 did not promote to executable ISA readiness");
  check(decode_main(0x45040000u).status == DecodeStatus::kUnknown,
        "BC1 accepted a reserved condition-selector encoding");
  check(decode_media_engine(0x44420000u).status ==
                DecodeStatus::kProfileViolation &&
            decode_media_engine(0x45030003u).status == DecodeStatus::kDecoded,
        "unproven ME FCR values or shared BC1 profile exposure diverged");
  check(decode_main(0x70020824u).status == DecodeStatus::kUnknown &&
            decode_main(0x70220024u).status == DecodeStatus::kUnknown,
        "MFIC accepted an unproven IC register or nonzero fixed rs field");
  for (const std::uint32_t word :
       {0xD480000Cu, 0xD4800002u, 0xF4A1000Cu, 0xF4A10002u}) {
    const auto promoted = decode_main(word);
    check(promoted.status == DecodeStatus::kDecoded &&
              promoted.instruction != nullptr &&
              promoted.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              promoted.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kVfpuPartialMemoryV1 &&
              execution_gate(promoted, gate_diagnostic),
          "evidence-bounded partial VFPU memory missed its exact gate");
  }
  for (const std::uint32_t word : {0x70020024u, 0x70040026u}) {
    const auto promoted = decode_main(word);
    check(promoted.status == DecodeStatus::kDecoded &&
              promoted.instruction != nullptr &&
              promoted.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              promoted.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kInterruptControlV1 &&
              execution_gate(promoted, gate_diagnostic),
          "HW-IRQ-002 instruction did not pass its exact execution gate");
  }
  check(decode_media_engine(0xD480000Cu).status ==
                DecodeStatus::kProfileViolation &&
            decode_media_engine(0x70020024u).status == DecodeStatus::kDecoded,
        "partial VFPU or shared interrupt-control profile diverged");
  check(decode_main(0x48620090u).status == DecodeStatus::kUnknown &&
            decode_main(0x486200BFu).status == DecodeStatus::kUnknown &&
            decode_main(0x48E400BFu).status == DecodeStatus::kUnknown,
        "VFPU control move accepted an unproven control selector");
  check(decode_main(0xD0600000u).status == DecodeStatus::kUnknown &&
            decode_main(0xD0610100u).status == DecodeStatus::kUnknown &&
            decode_main(0xD0740000u).status == DecodeStatus::kUnknown &&
            decode_main(0xD07F0000u).status == DecodeStatus::kUnknown,
        "VCST accepted a reserved constant selector");
  const auto vwbq = decode_main(0xF8000002u);
  check(vwbq.status == DecodeStatus::kDecoded &&
            vwbq.instruction != nullptr &&
            vwbq.instruction->mnemonic == "vwbq" &&
            vwbq.instruction->readiness ==
                ExecutionReadiness::kRecognizedUnimplemented &&
            !execution_gate(vwbq, gate_diagnostic),
        "VWB.Q was conflated with SVQ or passed the execution gate");
  check(decode_media_engine(0xF8000002u).status ==
            DecodeStatus::kProfileViolation,
        "main-only VWB.Q was exposed to the Media Engine");
  for (const auto& vector : {
           PinnedVector{0x48620083u, "mfvc"},
           PinnedVector{0x48E40083u, "mtvc"},
           PinnedVector{0x60000000u, "vadd"},
           PinnedVector{0x64000000u, "vmul"},
           PinnedVector{0x6C000000u, "vcmp"},
           PinnedVector{0xD0000000u, "vmov"},
           PinnedVector{0xD0200000u, "vrnds"},
           PinnedVector{0xD0400000u, "vsrt1"},
           PinnedVector{0xD0610000u, "vcst_01"},
           PinnedVector{0xD2000000u, "vf2in"},
           PinnedVector{0xD3000000u, "vwbn"},
           PinnedVector{0xDF000000u, "viim"},
           PinnedVector{0xDF800000u, "vfim"},
           PinnedVector{0xF0000000u, "vmmul"},
           PinnedVector{0xF3800000u, "vmmov"},
           PinnedVector{0xF3A00000u, "vrot"},
       }) {
    const auto classified = decode_main(vector.word);
    check(classified.status == DecodeStatus::kDecoded &&
              classified.instruction != nullptr &&
              classified.instruction->mnemonic == vector.name &&
              classified.instruction->readiness ==
                  ExecutionReadiness::kRecognizedUnimplemented &&
              !execution_gate(classified, gate_diagnostic),
          "recognized VFPU breadth row was not loudly execution-gated");
    check(decode_media_engine(vector.word).status ==
              DecodeStatus::kProfileViolation,
          "recognized VFPU breadth row escaped the Main-only profile");
  }
  check(decode_media_engine(0x4862003Fu).status ==
                DecodeStatus::kProfileViolation &&
            decode_media_engine(0xD864FFF1u).status ==
                DecodeStatus::kProfileViolation,
        "main-only VFPU transport was exposed to the Media Engine");
  check(decode_main(0xC8008000u).operands[2].signed_value == -8192 &&
            decode_main(0xC8007FFCu).operands[2].signed_value == 8191,
        "VFPU IMM14 signed extrema did not decode exactly");
  const auto sync_main = decode_main(0x0000000fu);
  const auto sync_me = decode_media_engine(0x0000000fu);
  check(sync_main.status == DecodeStatus::kDecoded &&
            sync_me.status == DecodeStatus::kDecoded &&
            sync_main.instruction != nullptr &&
            sync_me.instruction == sync_main.instruction &&
            sync_main.instruction->mask == 0xffffffffu &&
            sync_main.instruction->readiness ==
                ExecutionReadiness::kExecutable &&
            sync_main.instruction->semantics_binding ==
                ExecutionSemanticsBinding::kSyncBarrierV1 &&
            execution_gate(sync_main, gate_diagnostic) &&
            execution_gate(sync_me, gate_diagnostic),
        "exact SYNC lost its shared executable barrier contract");
  check(decode_main(0x0000004Fu).status == DecodeStatus::kUnknown,
        "Allegrex SYNC accepted a nonzero generic-MIPS stype");
  check(decode_main(0x7C021C21u).status == DecodeStatus::kUnknown,
        "SEB accepted the disproven low-bit encoding");

  auto mtvme = decode_media_engine(0xB0E31234u, context);
  check(mtvme.status == DecodeStatus::kDecoded && mtvme.instruction != nullptr &&
            mtvme.instruction->mnemonic == "mtvme",
        "mtvme vector did not decode on ME");
  check(decode_main(0xB0E31234u).status == DecodeStatus::kProfileViolation,
        "mtvme accepted on main CPU");

  for (const auto& vector : {
           PinnedVector{0x01095020u, "add"},
           PinnedVector{0x01095022u, "sub"},
           PinnedVector{0x210a0001u, "addi"},
       }) {
    const auto main = decode_main(vector.word);
    const auto media_engine = decode_media_engine(vector.word);
    check(main.status == DecodeStatus::kDecoded &&
              media_engine.status == DecodeStatus::kDecoded &&
              main.instruction != nullptr &&
              media_engine.instruction == main.instruction &&
              main.instruction->mnemonic == vector.name &&
              main.instruction->readiness ==
                  ExecutionReadiness::kExecutable &&
              main.instruction->semantics_binding ==
                  ExecutionSemanticsBinding::kIntegerCoreV1 &&
              execution_gate(main, gate_diagnostic) &&
              execution_gate(media_engine, gate_diagnostic),
          "trapping integer arithmetic lost its shared executable contract");
  }

  // CACHE exposes an executable structural ordering boundary only. Its
  // selector/geometry effects remain fail-closed in the interpreter pending
  // HW-CACHE-001/-002.
  auto ordinary_me = decode_media_engine(0xBC85FFF0u, context);
  check(ordinary_me.status == DecodeStatus::kDecoded && ordinary_me.instruction != nullptr &&
            ordinary_me.instruction->mnemonic == "cache",
        "shared integer opcode was not exposed to the ME profile");
  check(ordinary_me.instruction->readiness == ExecutionReadiness::kExecutable &&
            ordinary_me.instruction->semantics_binding ==
                ExecutionSemanticsBinding::kCacheBarrierV1 &&
            execution_gate(ordinary_me, gate_diagnostic),
        "CACHE lost its executable structural-barrier contract");

  auto unknown = decode_main(0xFFFFFFFFu, context);
  check(unknown.status == DecodeStatus::kUnknown, "reserved encoding was not unknown");
  check(unknown.diagnostic.raw_word == 0xFFFFFFFFu && unknown.diagnostic.segment == ".text",
        "unknown diagnostic lost raw/provenance fields");

  if (failures != 0) return 1;
  std::cout << "PASS: " << instruction_count()
            << " rows, canonical/operand/profile/diagnostic gates\n";
  return 0;
}
