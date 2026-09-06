#include "c_emitter.hpp"

#include "allegrex_isa.generated.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace psprecomp::recompiler {
namespace {

namespace pisa = psprecomp::allegrex;

struct ValidatedInstruction final {
  pisa::InstructionId id{};
  pisa::ControlFlow control{pisa::ControlFlow::kLinear};
  std::uint8_t rs{};
  std::uint8_t rt{};
  std::uint8_t rd{};
  std::uint8_t bit_size{};
  std::uint8_t bit_lsb{};
  std::int32_t immediate{};
  std::size_t branch_target{};
  std::uint32_t transfer_target{};
};

CEmitResult reject(const CEmitStatus status, const std::uint32_t pc,
                   const std::uint32_t word, std::string message) {
  CEmitResult result;
  result.status = status;
  result.diagnostic = {status, pc, word, std::move(message)};
  return result;
}

std::string hex32(const std::uint32_t value) {
  std::ostringstream output;
  output << "UINT32_C(0x" << std::hex << std::setfill('0')
         << std::setw(8) << value << ')';
  return output.str();
}

// The exact memory set M: each row lowers to exactly one guarded runtime
// call named after it. This single table is both the membership test and the
// helper-name map, so the two cannot drift apart the way a separate
// membership condition and name mapping could.
const char* exact_memory_helper_name(
    const pisa::InstructionId id) noexcept {
  switch (id) {
    case pisa::InstructionId::kLb: return "lb";
    case pisa::InstructionId::kLbu: return "lbu";
    case pisa::InstructionId::kLh: return "lh";
    case pisa::InstructionId::kLhu: return "lhu";
    case pisa::InstructionId::kLwl: return "lwl";
    case pisa::InstructionId::kLwr: return "lwr";
    case pisa::InstructionId::kLw: return "lw";
    case pisa::InstructionId::kSb: return "sb";
    case pisa::InstructionId::kSh: return "sh";
    case pisa::InstructionId::kSwl: return "swl";
    case pisa::InstructionId::kSwr: return "swr";
    case pisa::InstructionId::kSw: return "sw";
    case pisa::InstructionId::kLwc1: return "lwc1";
    case pisa::InstructionId::kSwc1: return "swc1";
    default: return nullptr;
  }
}

// The COP1 transport and scalar-COP1 rows all lower to the one guarded
// psprecomp_compiled_execute_main_cop1_transport call, which decodes the row
// from the validated live word. This predicate is the single membership test
// used by body admission, delay-slot admission, and emission alike, so those
// three cannot disagree about which rows are admitted. Every executable
// scalar-COP1 family is listed: sign-bit ops, all sixteen C.cond.S
// predicates, the W.S/S.W conversions, single-precision arithmetic, and
// CTC1-to-FCR31. Their corpus-unrepresented operand classes are runtime
// declines (captured-fetch replay), not grammar rejections: readiness is an
// ISA-table fact and admission is a lowering decision, so this list must
// track the executable COP1 rows exactly.
bool cop1_transport_row(const pisa::InstructionId id) noexcept {
  switch (id) {
    case pisa::InstructionId::kMfc1:
    case pisa::InstructionId::kMtc1:
    case pisa::InstructionId::kMovs:
    case pisa::InstructionId::kCfc1Fcr0:
    case pisa::InstructionId::kCfc1Fcr25:
    case pisa::InstructionId::kCfc1Fcr26:
    case pisa::InstructionId::kCfc1Fcr27:
    case pisa::InstructionId::kCfc1Fcr28:
    case pisa::InstructionId::kCfc1Fcr31:
    case pisa::InstructionId::kCtc1Fcr0:
    case pisa::InstructionId::kAbss:
    case pisa::InstructionId::kNegs:
    case pisa::InstructionId::kCfs:
    case pisa::InstructionId::kCuns:
    case pisa::InstructionId::kCeqs:
    case pisa::InstructionId::kCueqs:
    case pisa::InstructionId::kColts:
    case pisa::InstructionId::kCults:
    case pisa::InstructionId::kColes:
    case pisa::InstructionId::kCules:
    case pisa::InstructionId::kCsfs:
    case pisa::InstructionId::kCngles:
    case pisa::InstructionId::kCseqs:
    case pisa::InstructionId::kCngls:
    case pisa::InstructionId::kClts:
    case pisa::InstructionId::kCnges:
    case pisa::InstructionId::kCles:
    case pisa::InstructionId::kCngts:
    case pisa::InstructionId::kTruncws:
    case pisa::InstructionId::kCeilws:
    case pisa::InstructionId::kFloorws:
    case pisa::InstructionId::kCvtws:
    case pisa::InstructionId::kCvtsw:
    case pisa::InstructionId::kAdds:
    case pisa::InstructionId::kSubs:
    case pisa::InstructionId::kMuls:
    case pisa::InstructionId::kDivs:
    case pisa::InstructionId::kSqrts:
    case pisa::InstructionId::kCtc1Fcr31:
      return true;
    default:
      return false;
  }
}

// The COP0 control reads all lower to the one guarded
// psprecomp_compiled_execute_main_cop0_read call, which decodes the row and the
// destination register from the validated live word. Single membership test for
// body admission, delay-slot admission, and emission alike. The executable MTC0
// writes stay absent on purpose: EPC/ErrorEPC would need a pending-COP0 path for
// atomic compiled retirement, and Status has an interpreter-only HW-CP0-001
// reboot-mask guard plus an unqualified post-write readback hazard.
bool cop0_read_row(const pisa::InstructionId id) noexcept {
  switch (id) {
    case pisa::InstructionId::kMfc0Status:
    case pisa::InstructionId::kMfc0Cause:
    case pisa::InstructionId::kMfc0Epc:
    case pisa::InstructionId::kMfc0Ebase:
    case pisa::InstructionId::kMfc0ErrorEpc:
    case pisa::InstructionId::kMfc0Cpuid:
      return true;
    default:
      return false;
  }
}

// The COP0 control-bank access lowers to the one guarded
// psprecomp_compiled_execute_main_cop0_control call, which re-derives the
// control index from the validated live word. Only control index 13 --
// uOFW's COP0_CTRL_IS_INTERRUPT, firmware-maintained as a plain
// interrupt-context latch -- is admitted; every other index stays rejected by
// the grammar so the census keeps attributing those roots to their real
// hardware-queued rows. The runtime declines a non-13 index anyway, so the
// two cannot disagree dangerously.
bool cop0_control_row(const ValidatedInstruction& instruction) noexcept {
  return (instruction.id == pisa::InstructionId::kCfc0 ||
          instruction.id == pisa::InstructionId::kCtc0) &&
         instruction.rd == 13U;
}

// An exception terminal is architecturally legal in a branch delay slot: the
// exception enters with EPC set to the owning branch and Cause.BD set, which
// the interpreter and the dedicated exception operation both already derive
// from the live delay frontier. SYNC stays refused as a delay by design -- a
// barrier that revokes dispatch authority while a transfer is still pending
// is an unspecified contract.
bool exception_delay_row(const ValidatedInstruction& instruction) noexcept {
  return instruction.id == pisa::InstructionId::kSyscall ||
         instruction.id == pisa::InstructionId::kBreak;
}

bool valid_symbol_stem_impl(const std::string_view value) noexcept {
  if (value.empty() || value.size() > 127U || value.front() < 'a' ||
      value.front() > 'z') {
    return false;
  }
  for (const char character : value) {
    const bool lowercase = character >= 'a' && character <= 'z';
    const bool digit = character >= '0' && character <= '9';
    if (!lowercase && !digit && character != '_') return false;
  }
  return true;
}

bool valid_identity_text(const std::string_view value) noexcept {
  if (value.empty()) return false;
  for (const unsigned char character : value) {
    if (character < 0x20U || character > 0x7eU) return false;
  }
  return true;
}

std::string c_string_literal(const std::string_view value) {
  std::string output;
  output.reserve(value.size() + 2U);
  output.push_back('"');
  for (const unsigned char character : value) {
    const bool alphanumeric =
        (character >= static_cast<unsigned char>('a') &&
         character <= static_cast<unsigned char>('z')) ||
        (character >= static_cast<unsigned char>('A') &&
         character <= static_cast<unsigned char>('Z')) ||
        (character >= static_cast<unsigned char>('0') &&
         character <= static_cast<unsigned char>('9'));
    const bool stable_punctuation =
        character == static_cast<unsigned char>(' ') ||
        character == static_cast<unsigned char>('.') ||
        character == static_cast<unsigned char>('/') ||
        character == static_cast<unsigned char>(':') ||
        character == static_cast<unsigned char>('-') ||
        character == static_cast<unsigned char>('_') ||
        character == static_cast<unsigned char>('+');
    if (alphanumeric || stable_punctuation) {
      output.push_back(static_cast<char>(character));
      continue;
    }
    // Fixed-width octal escapes cannot absorb a following source character,
    // and avoid C translation-phase trigraph or source-encoding surprises.
    output.push_back('\\');
    output.push_back(static_cast<char>('0' + ((character >> 6U) & 7U)));
    output.push_back(static_cast<char>('0' + ((character >> 3U) & 7U)));
    output.push_back(static_cast<char>('0' + (character & 7U)));
  }
  output.push_back('"');
  return output;
}

}  // namespace

bool valid_c_symbol_stem(const std::string_view value) noexcept {
  return valid_symbol_stem_impl(value);
}

static CEmitResult process_main_block_c(
    const CMainBlockRequest& request, const bool emit_source,
    bool* const has_terminal, std::size_t* const terminal_word_index,
    std::optional<CMainTerminalEvidence>* const terminal_evidence,
    const std::vector<CMainSharedEntry>* const shared_entries) {
  if (terminal_evidence != nullptr) terminal_evidence->reset();
  constexpr std::size_t kMaximumInstructionCount = 256U;
  const auto& words = request.words;
  const auto base_pc = request.base_pc;
  const auto& identity = request.identity;
  if (words.empty() || words.size() > kMaximumInstructionCount) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "Main block emission requires between 1 and 256 "
                  "instructions");
  }
  if ((base_pc & 3U) != 0U ||
      words.size() >
          (static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) -
           base_pc) /
              4U) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "Main block region is unaligned or its exclusive end wraps "
                  "the guest address space");
  }
  if (!valid_c_symbol_stem(identity.symbol_stem) ||
      !valid_identity_text(identity.module) ||
      !valid_identity_text(identity.segment) ||
      !valid_identity_text(identity.edge) ||
      !valid_identity_text(identity.post_relocation_digest) ||
      !valid_identity_text(identity.last_executable_writer) ||
      identity.instruction_visibility_epoch == 0U) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "Main block symbol or immutable artifact identity is "
                  "invalid");
  }
  if (request.entry_in_delay_slot ||
      request.entry_delay_slot_owner_pc != 0U) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "Main block tranche does not admit standalone delay-slot "
                  "entries");
  }

  std::vector<ValidatedInstruction> instructions(words.size());
  for (std::size_t index = 0U; index < words.size(); ++index) {
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    pisa::DecodeContext context;
    context.pc = pc;
    context.module = identity.module;
    context.segment = identity.segment;
    context.edge_provenance = identity.edge;
    context.post_relocation_digest = identity.post_relocation_digest;
    context.last_executable_writer = identity.last_executable_writer;
    context.instruction_visibility_epoch =
        identity.instruction_visibility_epoch;
    const auto decoded = pisa::decode_main(words[index], context);
    if (decoded.status != pisa::DecodeStatus::kDecoded ||
        decoded.instruction == nullptr) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "Main-profile decode rejected block instruction");
    }
    pisa::Diagnostic gate_diagnostic;
    if (!pisa::execution_gate(decoded, gate_diagnostic) ||
        pisa::canonical_encoding(decoded) != words[index]) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "block instruction failed the executable canonical "
                    "decode gate");
    }

    auto& instruction = instructions[index];
    instruction.id = decoded.instruction->id;
    instruction.control = decoded.instruction->control;
    switch (instruction.id) {
      case pisa::InstructionId::kSll:
      case pisa::InstructionId::kSrl:
      case pisa::InstructionId::kSra:
      // ROTR shares this operand shape exactly: source, destination, then a
      // constant amount, which is why the interpreter decodes it in the same
      // case as SRL and SRA.
      case pisa::InstructionId::kRotr:
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rd =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate =
            static_cast<std::int32_t>(decoded.operands[2].raw);
        break;
      case pisa::InstructionId::kAddi:
      case pisa::InstructionId::kAddiu:
      case pisa::InstructionId::kSlti:
      case pisa::InstructionId::kSltiu:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate = decoded.operands[2].signed_value;
        break;
      case pisa::InstructionId::kAndi:
      case pisa::InstructionId::kOri:
      case pisa::InstructionId::kXori:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate =
            static_cast<std::int32_t>(decoded.operands[2].raw);
        break;
      case pisa::InstructionId::kExt:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.bit_size =
            static_cast<std::uint8_t>(decoded.operands[2].raw + 1U);
        instruction.bit_lsb =
            static_cast<std::uint8_t>(decoded.operands[3].raw);
        if (static_cast<std::uint32_t>(instruction.bit_lsb) +
                instruction.bit_size >
            32U) {
          return reject(CEmitStatus::DecodeRejected, pc, words[index],
                        "EXT bitfield range is architecturally "
                        "UNPREDICTABLE");
        }
        break;
      case pisa::InstructionId::kIns: {
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        // INS carries msb/lsb rather than EXT's size-1/lsb. A range with
        // msb < lsb is architecturally UNPREDICTABLE, so it is rejected
        // before any register effect, exactly as the interpreter faults
        // closed on it.
        const auto msb = decoded.operands[2].raw;
        const auto lsb = decoded.operands[3].raw;
        if (msb < lsb) {
          return reject(CEmitStatus::DecodeRejected, pc, words[index],
                        "INS bitfield range is architecturally "
                        "UNPREDICTABLE");
        }
        instruction.bit_size = static_cast<std::uint8_t>(msb - lsb + 1U);
        instruction.bit_lsb = static_cast<std::uint8_t>(lsb);
        break;
      }
      case pisa::InstructionId::kClz:
      case pisa::InstructionId::kClo:
      case pisa::InstructionId::kSeb:
      case pisa::InstructionId::kSeh:
      case pisa::InstructionId::kBitrev:
      case pisa::InstructionId::kWsbh:
      // WSBW is the other (source, destination) unary in this family. The field
      // named rs here is the encoding's rt: these hold the *source* register,
      // which is what the name records.
      case pisa::InstructionId::kWsbw:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rd =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        break;
      // ADD and SUB share the (rs, rt, rd) shape of their non-trapping ADDU and
      // SUBU counterparts; only their overflow behaviour differs.
      case pisa::InstructionId::kAdd:
      case pisa::InstructionId::kSub:
      case pisa::InstructionId::kAddu:
      case pisa::InstructionId::kAnd:
      case pisa::InstructionId::kNor:
      case pisa::InstructionId::kOr:
      case pisa::InstructionId::kXor:
      case pisa::InstructionId::kMovz:
      case pisa::InstructionId::kMovn:
      case pisa::InstructionId::kMax:
      case pisa::InstructionId::kMin:
      case pisa::InstructionId::kSllv:
      case pisa::InstructionId::kSrlv:
      case pisa::InstructionId::kRotrv:
      case pisa::InstructionId::kSrav:
      case pisa::InstructionId::kSlt:
      case pisa::InstructionId::kSltu:
      case pisa::InstructionId::kSubu:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.rd =
            static_cast<std::uint8_t>(decoded.operands[2].raw);
        break;
      case pisa::InstructionId::kLui:
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.immediate =
            static_cast<std::int32_t>(decoded.operands[1].raw);
        break;
      case pisa::InstructionId::kJ:
      case pisa::InstructionId::kJal:
        instruction.transfer_target =
            ((pc + 4U) & 0xf0000000U) | (decoded.operands[0].raw << 2U);
        break;
      case pisa::InstructionId::kJr:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        break;
      case pisa::InstructionId::kJalr:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rd =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        break;
      case pisa::InstructionId::kBltz:
      case pisa::InstructionId::kBgez:
      case pisa::InstructionId::kBltzal:
      case pisa::InstructionId::kBgezal:
      case pisa::InstructionId::kBltzl:
      case pisa::InstructionId::kBgezl:
      case pisa::InstructionId::kBltzall:
      case pisa::InstructionId::kBgezall:
      case pisa::InstructionId::kBgtz:
      case pisa::InstructionId::kBlez:
      case pisa::InstructionId::kBgtzl:
      case pisa::InstructionId::kBlezl:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.immediate = decoded.operands[1].signed_value;
        instruction.transfer_target =
            pc + 4U +
            (static_cast<std::uint32_t>(instruction.immediate) << 2U);
        break;
      case pisa::InstructionId::kBeq:
      case pisa::InstructionId::kBne:
      case pisa::InstructionId::kBeql:
      case pisa::InstructionId::kBnel:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate = decoded.operands[2].signed_value;
        instruction.transfer_target =
            pc + 4U +
            (static_cast<std::uint32_t>(instruction.immediate) << 2U);
        break;
      case pisa::InstructionId::kBc1f:
      case pisa::InstructionId::kBc1t:
      case pisa::InstructionId::kBc1fl:
      case pisa::InstructionId::kBc1tl:
        // The COP1 branch rows carry a single signed immediate operand; the
        // condition comes from FCC0 at execution time, not from the word.
        instruction.immediate = decoded.operands[0].signed_value;
        instruction.transfer_target =
            pc + 4U +
            (static_cast<std::uint32_t>(instruction.immediate) << 2U);
        break;
      case pisa::InstructionId::kMfc0Cpuid:
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        break;
      case pisa::InstructionId::kCfc0:
      case pisa::InstructionId::kCtc0:
        // The control-bank rows carry rt plus the 5-bit control index; the
        // emitter admits only index 13, so the projection must expose it.
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rd =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        break;
      default:
        break;
    }
  }

  const auto is_linear = [](const ValidatedInstruction& instruction,
                            const std::size_t) noexcept {
    return instruction.id == pisa::InstructionId::kSll ||
           instruction.id == pisa::InstructionId::kSrl ||
           instruction.id == pisa::InstructionId::kSra ||
           instruction.id == pisa::InstructionId::kAddiu ||
           instruction.id == pisa::InstructionId::kAddu ||
           instruction.id == pisa::InstructionId::kAnd ||
           instruction.id == pisa::InstructionId::kAndi ||
           instruction.id == pisa::InstructionId::kOri ||
           instruction.id == pisa::InstructionId::kXori ||
           instruction.id == pisa::InstructionId::kExt ||
           instruction.id == pisa::InstructionId::kIns ||
           instruction.id == pisa::InstructionId::kNor ||
           instruction.id == pisa::InstructionId::kOr ||
           instruction.id == pisa::InstructionId::kXor ||
           instruction.id == pisa::InstructionId::kMovz ||
           instruction.id == pisa::InstructionId::kMovn ||
           instruction.id == pisa::InstructionId::kMax ||
           instruction.id == pisa::InstructionId::kMin ||
           instruction.id == pisa::InstructionId::kSeb ||
           instruction.id == pisa::InstructionId::kSeh ||
           instruction.id == pisa::InstructionId::kSllv ||
           instruction.id == pisa::InstructionId::kSrlv ||
           instruction.id == pisa::InstructionId::kSrav ||
           instruction.id == pisa::InstructionId::kSlti ||
           instruction.id == pisa::InstructionId::kSltiu ||
           instruction.id == pisa::InstructionId::kSlt ||
           instruction.id == pisa::InstructionId::kSltu ||
           instruction.id == pisa::InstructionId::kSubu ||
           instruction.id == pisa::InstructionId::kLui ||
           instruction.id == pisa::InstructionId::kLb ||
           instruction.id == pisa::InstructionId::kLbu ||
           instruction.id == pisa::InstructionId::kLh ||
           instruction.id == pisa::InstructionId::kLhu ||
           instruction.id == pisa::InstructionId::kLwl ||
           instruction.id == pisa::InstructionId::kLwr ||
           instruction.id == pisa::InstructionId::kLw ||
           instruction.id == pisa::InstructionId::kSb ||
           instruction.id == pisa::InstructionId::kSh ||
           instruction.id == pisa::InstructionId::kSwl ||
           instruction.id == pisa::InstructionId::kSwr ||
           instruction.id == pisa::InstructionId::kSw ||
           instruction.id == pisa::InstructionId::kLwc1 ||
           instruction.id == pisa::InstructionId::kSwc1 ||
           instruction.id == pisa::InstructionId::kMfhi ||
           instruction.id == pisa::InstructionId::kMthi ||
           instruction.id == pisa::InstructionId::kMflo ||
           instruction.id == pisa::InstructionId::kMtlo ||
           instruction.id == pisa::InstructionId::kMult ||
           instruction.id == pisa::InstructionId::kMultu ||
           instruction.id == pisa::InstructionId::kMadd ||
           instruction.id == pisa::InstructionId::kMaddu ||
           instruction.id == pisa::InstructionId::kMsub ||
           instruction.id == pisa::InstructionId::kMsubu ||
           instruction.id == pisa::InstructionId::kDiv ||
           instruction.id == pisa::InstructionId::kDivu ||
           instruction.id == pisa::InstructionId::kMfic ||
           instruction.id == pisa::InstructionId::kMtic ||
           instruction.id == pisa::InstructionId::kRotr ||
           instruction.id == pisa::InstructionId::kWsbw ||
            instruction.id == pisa::InstructionId::kAdd ||
            instruction.id == pisa::InstructionId::kSub ||
            instruction.id == pisa::InstructionId::kAddi ||
            instruction.id == pisa::InstructionId::kRotrv ||
            instruction.id == pisa::InstructionId::kClz ||
            instruction.id == pisa::InstructionId::kClo ||
            instruction.id == pisa::InstructionId::kBitrev ||
            instruction.id == pisa::InstructionId::kWsbh ||
            cop1_transport_row(instruction.id) ||
            cop0_read_row(instruction.id) ||
            cop0_control_row(instruction);
  };
  const auto is_terminal =
      [](const ValidatedInstruction& instruction) noexcept {
        return instruction.id == pisa::InstructionId::kJ ||
               instruction.id == pisa::InstructionId::kJal ||
               instruction.id == pisa::InstructionId::kJr ||
               instruction.id == pisa::InstructionId::kJalr ||
               instruction.id == pisa::InstructionId::kBltz ||
               instruction.id == pisa::InstructionId::kBgez ||
               instruction.id == pisa::InstructionId::kBltzal ||
               instruction.id == pisa::InstructionId::kBgezal ||
               instruction.id == pisa::InstructionId::kBltzl ||
               instruction.id == pisa::InstructionId::kBgezl ||
               instruction.id == pisa::InstructionId::kBltzall ||
               instruction.id == pisa::InstructionId::kBgezall ||
               instruction.id == pisa::InstructionId::kBgtz ||
               instruction.id == pisa::InstructionId::kBlez ||
               instruction.id == pisa::InstructionId::kBeq ||
               instruction.id == pisa::InstructionId::kBne ||
               instruction.id == pisa::InstructionId::kBeql ||
               instruction.id == pisa::InstructionId::kBnel ||
                instruction.id == pisa::InstructionId::kBgtzl ||
                instruction.id == pisa::InstructionId::kBlezl ||
                instruction.id == pisa::InstructionId::kBc1f ||
                instruction.id == pisa::InstructionId::kBc1t ||
                instruction.id == pisa::InstructionId::kBc1fl ||
                instruction.id == pisa::InstructionId::kBc1tl ||
                instruction.id == pisa::InstructionId::kSyscall ||
               instruction.id == pisa::InstructionId::kBreak ||
               // SYNC terminates a block because its memory-ordering barrier
               // revokes the block's own compiled dispatch authority. Nothing
               // after it could retire under that authority, so the grammar
               // states the stop rather than letting it happen implicitly.
               instruction.id == pisa::InstructionId::kSync;
      };
  const auto is_safe_delay =
      [](const ValidatedInstruction& instruction,
         const std::size_t) noexcept {
        return instruction.id == pisa::InstructionId::kSll ||
               instruction.id == pisa::InstructionId::kSrl ||
               instruction.id == pisa::InstructionId::kSra ||
               instruction.id == pisa::InstructionId::kAddiu ||
               instruction.id == pisa::InstructionId::kAddu ||
               instruction.id == pisa::InstructionId::kAnd ||
               instruction.id == pisa::InstructionId::kAndi ||
               instruction.id == pisa::InstructionId::kOri ||
               instruction.id == pisa::InstructionId::kXori ||
               instruction.id == pisa::InstructionId::kExt ||
               instruction.id == pisa::InstructionId::kIns ||
               instruction.id == pisa::InstructionId::kNor ||
               instruction.id == pisa::InstructionId::kOr ||
               instruction.id == pisa::InstructionId::kXor ||
               instruction.id == pisa::InstructionId::kMovz ||
               instruction.id == pisa::InstructionId::kMovn ||
               instruction.id == pisa::InstructionId::kMax ||
               instruction.id == pisa::InstructionId::kMin ||
               instruction.id == pisa::InstructionId::kSeb ||
               instruction.id == pisa::InstructionId::kSeh ||
               instruction.id == pisa::InstructionId::kSllv ||
               instruction.id == pisa::InstructionId::kSrlv ||
               instruction.id == pisa::InstructionId::kSrav ||
               instruction.id == pisa::InstructionId::kSlti ||
               instruction.id == pisa::InstructionId::kSltiu ||
               instruction.id == pisa::InstructionId::kSlt ||
               instruction.id == pisa::InstructionId::kSltu ||
               instruction.id == pisa::InstructionId::kSubu ||
               instruction.id == pisa::InstructionId::kLui ||
               instruction.id == pisa::InstructionId::kMfhi ||
               instruction.id == pisa::InstructionId::kMthi ||
               instruction.id == pisa::InstructionId::kMflo ||
               instruction.id == pisa::InstructionId::kMtlo ||
               instruction.id == pisa::InstructionId::kMult ||
               instruction.id == pisa::InstructionId::kMultu ||
               instruction.id == pisa::InstructionId::kMadd ||
               instruction.id == pisa::InstructionId::kMaddu ||
               instruction.id == pisa::InstructionId::kMsub ||
               instruction.id == pisa::InstructionId::kMsubu ||
               instruction.id == pisa::InstructionId::kDiv ||
               instruction.id == pisa::InstructionId::kDivu ||
               instruction.id == pisa::InstructionId::kMfic ||
               instruction.id == pisa::InstructionId::kMtic ||
               instruction.id == pisa::InstructionId::kRotr ||
               instruction.id == pisa::InstructionId::kWsbw ||
                instruction.id == pisa::InstructionId::kAdd ||
                instruction.id == pisa::InstructionId::kSub ||
                instruction.id == pisa::InstructionId::kAddi ||
                instruction.id == pisa::InstructionId::kRotrv ||
                instruction.id == pisa::InstructionId::kClz ||
                instruction.id == pisa::InstructionId::kClo ||
                instruction.id == pisa::InstructionId::kBitrev ||
                instruction.id == pisa::InstructionId::kWsbh ||
                cop1_transport_row(instruction.id) ||
                cop0_read_row(instruction.id) ||
                cop0_control_row(instruction);
      };

  std::size_t terminal_index = words.size();
  for (std::size_t index = 0U; index < instructions.size(); ++index) {
    if (is_terminal(instructions[index])) {
      terminal_index = index;
      break;
    }
  }

  const bool controlled = terminal_index != words.size();
  const bool exception_terminal =
      controlled &&
      (instructions[terminal_index].id ==
           pisa::InstructionId::kSyscall ||
       instructions[terminal_index].id ==
           pisa::InstructionId::kBreak);
  const bool barrier_terminal =
      controlled &&
      instructions[terminal_index].id == pisa::InstructionId::kSync;
  // Both terminal classes end the block as its final instruction with no
  // architectural delay slot. They differ only in where control resumes, which
  // is the runtime's decision and not the grammar's: an exception terminal
  // enters a guest vector, while the barrier terminal falls through to pc+4.
  const bool final_terminal = exception_terminal || barrier_terminal;
  if (has_terminal != nullptr) *has_terminal = controlled;
  if (terminal_word_index != nullptr) *terminal_word_index = terminal_index;
  if (controlled) {
    const auto terminal_pc =
        base_pc + static_cast<std::uint32_t>(terminal_index * 4U);
    if (!final_terminal &&
        terminal_index + 1U == words.size()) {
      return reject(CEmitStatus::InvalidControlFlow, terminal_pc,
                    words[terminal_index],
                    "terminal Main control has no architectural delay slot");
    }
    if ((!final_terminal &&
         terminal_index != words.size() - 2U) ||
        (final_terminal &&
         terminal_index != words.size() - 1U)) {
      return reject(
          CEmitStatus::InvalidControlFlow, terminal_pc, words[terminal_index],
          exception_terminal
              ? "terminal Main exception must be the final instruction"
              : barrier_terminal
                    ? "terminal Main SYNC barrier must be the final instruction"
                    : "terminal Main control must appear exactly once "
                      "immediately before the final delay slot");
    }
  }

  const auto body_end = controlled ? terminal_index : words.size();
  for (std::size_t index = 0U; index < body_end; ++index) {
    if (is_linear(instructions[index], index)) continue;
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    if (instructions[index].control != pisa::ControlFlow::kLinear) {
      return reject(
          CEmitStatus::InvalidControlFlow, pc, words[index],
          controlled
              ? "control transfer appears before the terminal Main control"
              : "control instruction is outside the general Main block "
                "terminal slice");
    }
    return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                  "linear instruction is outside the general Main block "
                  "slice");
  }

  if (controlled && !final_terminal) {
    const auto delay_index = terminal_index + 1U;
    const auto delay_pc =
        base_pc + static_cast<std::uint32_t>(delay_index * 4U);
    const bool exact_memory_delay =
        instructions[delay_index].id ==
            pisa::InstructionId::kLb ||
        instructions[delay_index].id ==
            pisa::InstructionId::kLbu ||
        instructions[delay_index].id ==
            pisa::InstructionId::kLh ||
        instructions[delay_index].id ==
            pisa::InstructionId::kLhu ||
        instructions[delay_index].id ==
            pisa::InstructionId::kLwl ||
        instructions[delay_index].id ==
            pisa::InstructionId::kLwr ||
        instructions[delay_index].id ==
            pisa::InstructionId::kLw ||
        instructions[delay_index].id ==
            pisa::InstructionId::kSb ||
        instructions[delay_index].id ==
            pisa::InstructionId::kSh ||
        instructions[delay_index].id ==
            pisa::InstructionId::kSwl ||
        instructions[delay_index].id ==
            pisa::InstructionId::kSwr ||
        instructions[delay_index].id ==
            pisa::InstructionId::kSw ||
        instructions[delay_index].id ==
            pisa::InstructionId::kLwc1 ||
        instructions[delay_index].id ==
            pisa::InstructionId::kSwc1;
    if (!is_safe_delay(instructions[delay_index], delay_index) &&
        !exact_memory_delay &&
        !exception_delay_row(instructions[delay_index])) {
      if (instructions[delay_index].control !=
          pisa::ControlFlow::kLinear) {
        return reject(CEmitStatus::InvalidControlFlow, delay_pc,
                      words[delay_index],
                      "control instruction is unsafe in a general Main block "
                      "delay slot");
      }
      return reject(CEmitStatus::InvalidControlFlow, delay_pc,
                    words[delay_index],
                    "general Main block delay must be SLL, SRL, SRA, ADDIU, "
                    "ADDU, AND, ANDI, ORI, XORI, EXT, INS, NOR, OR, XOR, "
                    "MOVZ, MOVN, "
                    "MAX, MIN, SEB, SEH, WSBW, ROTR, SLLV, SRLV, SRAV, "
                    "SLTI, SLTIU, "
                    "SLT, SLTU, SUBU, ADD, SUB, ADDI, ROTRV, CLZ, CLO, BITREV, WSBH, "
                    "LUI, scalar HI/LO arithmetic, LB, LBU, LH, LHU, LWL, LWR, "
                    "LW, SB, SH, SWL, SWR, SW, LWC1, SWC1, or a COP1 "
                    "transport or scalar row (MFC1, MTC1, MOV.S, CFC1 from "
                    "FCR0, FCR25, FCR26, FCR27, FCR28, or FCR31, CTC1 to "
                    "FCR0, ABS.S/NEG.S, the sixteen C.cond.S predicates, "
                    "TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S/CVT.S.W, "
                    "ADD.S/SUB.S/MUL.S/DIV.S/SQRT.S, or CTC1 to FCR31), "
                    "a COP0 control read (MFC0 from Status, Cause, EPC, "
                    "EBase, ErrorEPC, or the CPU ID register 22), or a "
                    "COP0 control-bank access to index 13 (CFC0/CTC0 "
                    "COP0_CTRL_IS_INTERRUPT)");
    }
  }

  if (controlled && terminal_evidence != nullptr) {
    const auto& terminal = instructions[terminal_index];
    CMainTerminalEvidence evidence;
    evidence.terminal_pc =
        base_pc + static_cast<std::uint32_t>(terminal_index * 4U);
    evidence.raw_word = words[terminal_index];
    evidence.delay_pc = evidence.terminal_pc + 4U;
    switch (terminal.id) {
      case pisa::InstructionId::kJ:
        evidence.kind = CMainTerminalKind::Jump;
        evidence.direct_target_pc = terminal.transfer_target;
        break;
      case pisa::InstructionId::kJal:
        evidence.kind = CMainTerminalKind::Call;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.link_continuation_pc = evidence.terminal_pc + 8U;
        evidence.link_register = std::uint8_t{31U};
        break;
      case pisa::InstructionId::kJr:
        evidence.kind = CMainTerminalKind::JumpRegister;
        evidence.target_register = terminal.rs;
        break;
      case pisa::InstructionId::kJalr:
        evidence.kind = CMainTerminalKind::CallRegister;
        evidence.target_register = terminal.rs;
        evidence.link_register = terminal.rd;
        if (terminal.rd != 0U) {
          evidence.link_continuation_pc = evidence.terminal_pc + 8U;
        }
        break;
      case pisa::InstructionId::kBltz:
        evidence.kind = CMainTerminalKind::BranchNegative;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBgez:
        evidence.kind = CMainTerminalKind::BranchNonNegative;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBltzal:
        evidence.kind = CMainTerminalKind::BranchNegativeLink;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        evidence.link_continuation_pc = evidence.terminal_pc + 8U;
        evidence.link_register = std::uint8_t{31U};
        break;
      case pisa::InstructionId::kBgezal:
        evidence.kind = CMainTerminalKind::BranchNonNegativeLink;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        evidence.link_continuation_pc = evidence.terminal_pc + 8U;
        evidence.link_register = std::uint8_t{31U};
        break;
      case pisa::InstructionId::kBgtz:
        evidence.kind = CMainTerminalKind::BranchPositive;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBlez:
        evidence.kind = CMainTerminalKind::BranchLessEqualZero;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBeq:
        evidence.kind = CMainTerminalKind::BranchEqual;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBne:
        evidence.kind = CMainTerminalKind::BranchNotEqual;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBeql:
        evidence.kind = CMainTerminalKind::BranchEqualLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBc1f:
        evidence.kind = CMainTerminalKind::BranchFpuFalse;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBc1t:
        evidence.kind = CMainTerminalKind::BranchFpuTrue;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBnel:
        evidence.kind = CMainTerminalKind::BranchNotEqualLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBgtzl:
        evidence.kind = CMainTerminalKind::BranchPositiveLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBlezl:
        evidence.kind = CMainTerminalKind::BranchLessEqualZeroLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBltzl:
        evidence.kind = CMainTerminalKind::BranchNegativeLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBgezl:
        evidence.kind = CMainTerminalKind::BranchNonNegativeLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBltzall:
        evidence.kind = CMainTerminalKind::BranchNegativeLinkLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        evidence.link_continuation_pc = evidence.terminal_pc + 8U;
        evidence.link_register = std::uint8_t{31U};
        break;
      case pisa::InstructionId::kBgezall:
        evidence.kind = CMainTerminalKind::BranchNonNegativeLinkLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        evidence.link_continuation_pc = evidence.terminal_pc + 8U;
        evidence.link_register = std::uint8_t{31U};
        break;
      case pisa::InstructionId::kBc1fl:
        evidence.kind = CMainTerminalKind::BranchFpuFalseLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kBc1tl:
        evidence.kind = CMainTerminalKind::BranchFpuTrueLikely;
        evidence.direct_target_pc = terminal.transfer_target;
        evidence.fallthrough_pc = evidence.terminal_pc + 8U;
        break;
      case pisa::InstructionId::kSyscall:
        evidence.kind = CMainTerminalKind::Syscall;
        break;
      case pisa::InstructionId::kBreak:
        evidence.kind = CMainTerminalKind::Breakpoint;
        break;
      case pisa::InstructionId::kSync:
        evidence.kind = CMainTerminalKind::Barrier;
        // SYNC has no delay slot, so its successor is the very next
        // instruction, not terminal_pc + 8 as it is for the branch terminals.
        evidence.fallthrough_pc = evidence.terminal_pc + 4U;
        break;
      default:
        return reject(CEmitStatus::InvalidControlFlow, evidence.terminal_pc,
                      evidence.raw_word,
                      "validated Main terminal lacks transfer evidence");
    }
    *terminal_evidence = std::move(evidence);
  }

  if (!emit_source) {
    CEmitResult result;
    result.status = CEmitStatus::Success;
    result.diagnostic = {
        CEmitStatus::Success, base_pc, 0U,
        controlled ? "general Main control block validated"
                   : "general linear Main block validated"};
    return result;
  }

  std::vector<CMainSharedEntry> canonical_shared_entries;
  if (shared_entries != nullptr) {
    canonical_shared_entries = *shared_entries;
    std::sort(
        canonical_shared_entries.begin(),
        canonical_shared_entries.end(),
        [](const CMainSharedEntry& left,
           const CMainSharedEntry& right) {
          return std::tie(left.pc, left.symbol_stem) <
                 std::tie(right.pc, right.symbol_stem);
        });
    if (canonical_shared_entries.empty() ||
        canonical_shared_entries.front().pc != base_pc) {
      return reject(
          CEmitStatus::InvalidRequest, base_pc, 0U,
          "shared Main body requires its natural base entry");
    }
    for (std::size_t index = 0U;
         index < canonical_shared_entries.size(); ++index) {
      const auto& entry = canonical_shared_entries[index];
      if (!valid_c_symbol_stem(entry.symbol_stem) ||
          entry.pc < base_pc || (entry.pc - base_pc) % 4U != 0U) {
        return reject(
            CEmitStatus::InvalidRequest, entry.pc, 0U,
            "shared Main wrapper is invalid or outside the aligned body");
      }
      const auto word_offset =
          static_cast<std::size_t>((entry.pc - base_pc) / 4U);
      if (word_offset >= words.size() ||
          (controlled && word_offset > terminal_index)) {
        return reject(
            CEmitStatus::InvalidRequest, entry.pc,
            word_offset < words.size() ? words[word_offset] : 0U,
            "shared Main wrapper enters a delay slot or leaves the body");
      }
      for (std::size_t prior = 0U; prior < index; ++prior) {
        if (canonical_shared_entries[prior].pc == entry.pc ||
            canonical_shared_entries[prior].symbol_stem ==
                entry.symbol_stem) {
          return reject(
              CEmitStatus::InvalidRequest, entry.pc, 0U,
              "shared Main wrapper PC or symbol is duplicated");
        }
      }
    }
  }

  const bool shared_body = shared_entries != nullptr;
  const auto descriptor_symbol =
      "psprecomp_" + identity.symbol_stem + "_block";
  const auto function_symbol =
      "psprecomp_generated_" + identity.symbol_stem;
  const bool likely_branch =
      controlled &&
      (instructions[terminal_index].id == pisa::InstructionId::kBeql ||
       instructions[terminal_index].id == pisa::InstructionId::kBnel ||
       instructions[terminal_index].id == pisa::InstructionId::kBgtzl ||
       instructions[terminal_index].id == pisa::InstructionId::kBlezl ||
       instructions[terminal_index].id == pisa::InstructionId::kBltzl ||
       instructions[terminal_index].id == pisa::InstructionId::kBgezl ||
       instructions[terminal_index].id == pisa::InstructionId::kBltzall ||
       instructions[terminal_index].id == pisa::InstructionId::kBgezall ||
       instructions[terminal_index].id == pisa::InstructionId::kBc1fl ||
       instructions[terminal_index].id == pisa::InstructionId::kBc1tl);
  std::ostringstream source;
  source << "/* Deterministically generated general Main block by PSPrecomp; "
            "do not edit. */\n"
         << "#include <stdint.h>\n"
         << "#include \"compiled_runtime.h\"\n\n";
  const auto append_descriptor =
      [&](const std::string& symbol_stem,
          const std::uint32_t entry_pc) {
        source << "static const PspCompiledBlockV1 psprecomp_"
               << symbol_stem << "_block = {\n"
               << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
               << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
               << "  " << hex32(entry_pc) << ", "
               << hex32(entry_pc + 4U) << ", UINT32_C(0),\n"
               << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(0), "
                  "UINT32_C(0),\n"
               << "  UINT64_C("
               << identity.instruction_visibility_epoch << "), "
               << c_string_literal(identity.module) << ", "
               << c_string_literal(identity.segment) << ", "
               << c_string_literal(identity.edge) << ", "
               << c_string_literal(identity.post_relocation_digest)
               << ", "
               << c_string_literal(identity.last_executable_writer)
               << "\n"
               << "};\n\n";
      };
  if (shared_body) {
    for (const auto& entry : canonical_shared_entries) {
      append_descriptor(entry.symbol_stem, entry.pc);
    }
    source << "static int " << function_symbol
           << "_shared_body(PspCompiledRuntime *runtime,\n"
           << "    PspCompiledExitV1 *exit, uint32_t word_offset) {\n"
           << "  uint32_t left = UINT32_C(0);\n"
           << "  uint32_t right = UINT32_C(0);\n";
  } else {
    append_descriptor(identity.symbol_stem, base_pc);
    source << "int " << function_symbol
           << "(PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
           << "  uint32_t left = UINT32_C(0);\n"
           << "  uint32_t right = UINT32_C(0);\n";
  }
  if (likely_branch) {
    source << "  uint32_t delay_executes = UINT32_C(0);\n";
  }
  source << "  (void)left;\n"
         << "  (void)right;\n";
  if (shared_body) {
    source << "  switch (word_offset) {\n";
    for (const auto& entry : canonical_shared_entries) {
      source << "    case UINT32_C("
             << (entry.pc - base_pc) / 4U
             << "): goto psprecomp_word_"
             << (entry.pc - base_pc) / 4U << ";\n";
    }
    source << "    default: return 0;\n"
           << "  }\n";
  } else {
    source << "  if (!psprecomp_compiled_enter(runtime, &"
           << descriptor_symbol << ", exit)) return 0;\n";
  }

  const auto append_linear =
      [&source, &words, base_pc](const ValidatedInstruction& instruction,
                                 const std::size_t index,
                                 const std::string_view indent) {
        const auto pc =
            base_pc + static_cast<std::uint32_t>(index * 4U);
        if (const auto* helper = exact_memory_helper_name(instruction.id);
            helper != nullptr) {
          source << indent << "if (!psprecomp_compiled_execute_main_" << helper
                 << "(\n"
                 << indent << "        runtime, " << hex32(pc) << ", "
                 << hex32(words[index]) << ", exit)) return 0;\n";
          return;
        }
        if (instruction.id == pisa::InstructionId::kMfhi ||
            instruction.id == pisa::InstructionId::kMthi ||
            instruction.id == pisa::InstructionId::kMflo ||
            instruction.id == pisa::InstructionId::kMtlo ||
            instruction.id == pisa::InstructionId::kMult ||
            instruction.id == pisa::InstructionId::kMultu ||
            instruction.id == pisa::InstructionId::kMadd ||
            instruction.id == pisa::InstructionId::kMaddu ||
            instruction.id == pisa::InstructionId::kMsub ||
            instruction.id == pisa::InstructionId::kMsubu ||
            instruction.id == pisa::InstructionId::kDiv ||
            instruction.id == pisa::InstructionId::kDivu) {
          source << indent
                 << "if (!psprecomp_compiled_execute_main_hilo(\n"
                 << indent << "        runtime, " << hex32(pc) << ", "
                 << hex32(words[index]) << ", exit)) return 0;\n";
          return;
        }
        if (cop1_transport_row(instruction.id)) {
          source << indent
                 << "if (!psprecomp_compiled_execute_main_cop1_transport(\n"
                 << indent << "        runtime, " << hex32(pc) << ", "
                 << hex32(words[index]) << ", exit)) return 0;\n";
          return;
        }
        if (cop0_read_row(instruction.id)) {
          source << indent
                 << "if (!psprecomp_compiled_execute_main_cop0_read(\n"
                 << indent << "        runtime, " << hex32(pc) << ", "
                 << hex32(words[index]) << ", exit)) return 0;\n";
          return;
        }
        if (cop0_control_row(instruction)) {
          source << indent
                 << "if (!psprecomp_compiled_execute_main_cop0_control(\n"
                 << indent << "        runtime, " << hex32(pc) << ", "
                 << hex32(words[index]) << ", exit)) return 0;\n";
          return;
        }
        // ADD, SUB, and ADDI are guarded rather than inlined like ADDU and
        // SUBU, because they can trap on signed overflow and the runtime owns
        // that decision along with the decline that hands entry to the
        // interpreter.
        if (instruction.id == pisa::InstructionId::kAdd ||
            instruction.id == pisa::InstructionId::kSub ||
            instruction.id == pisa::InstructionId::kAddi) {
          source << indent
                 << "if (!psprecomp_compiled_execute_main_trapping_arith(\n"
                 << indent << "        runtime, " << hex32(pc) << ", "
                 << hex32(words[index]) << ", exit)) return 0;\n";
          return;
        }
        if (instruction.id == pisa::InstructionId::kMfic ||
            instruction.id == pisa::InstructionId::kMtic) {
          source << indent
                 << "if (!psprecomp_compiled_execute_main_interrupt_control(\n"
                 << indent << "        runtime, " << hex32(pc) << ", "
                 << hex32(words[index]) << ", exit)) return 0;\n";
          return;
        }
        source << indent << "if (!psprecomp_compiled_begin_instruction(\n"
               << indent << "        runtime, " << hex32(pc) << ", "
               << hex32(words[index]) << ", exit)) return 0;\n";
        if ((instruction.id == pisa::InstructionId::kSll ||
             instruction.id == pisa::InstructionId::kSrl ||
             instruction.id == pisa::InstructionId::kSra ||
             instruction.id == pisa::InstructionId::kRotr) &&
            words[index] != 0U) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, ";
          if (instruction.id == pisa::InstructionId::kSll) {
            source << "left << "
                   << static_cast<unsigned>(instruction.immediate)
                   << "U";
          } else if (instruction.id == pisa::InstructionId::kSrl) {
            source << "left >> "
                   << static_cast<unsigned>(instruction.immediate)
                   << "U";
          } else if (instruction.id == pisa::InstructionId::kRotr) {
            // A zero amount is emitted as the identity rather than a rotate,
            // because the general form would shift left by 32 and that is
            // undefined in C rather than merely a different result.
            if (instruction.immediate == 0) {
              source << "left";
            } else {
              source << "(left >> "
                     << static_cast<unsigned>(instruction.immediate)
                     << "U) | (left << "
                     << 32U - static_cast<unsigned>(instruction.immediate)
                     << "U)";
            }
          } else if (instruction.immediate == 0) {
            source << "left";
          } else {
            source << "(left >> "
                   << static_cast<unsigned>(instruction.immediate)
                   << "U) | ((UINT32_C(0) - (left >> 31U)) << "
                   << 32U - static_cast<unsigned>(instruction.immediate)
                   << "U)";
          }
          source << ", exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kAddiu) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, left + "
                 << hex32(static_cast<std::uint32_t>(instruction.immediate))
                 << ", exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kAddu) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, left + right, exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kOr ||
                   instruction.id == pisa::InstructionId::kAnd ||
                   instruction.id == pisa::InstructionId::kXor) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, left "
                 << (instruction.id == pisa::InstructionId::kOr
                         ? "|"
                         : instruction.id == pisa::InstructionId::kAnd
                               ? "&"
                               : "^")
                 << " right, exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kNor) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, ~(left | right), exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kMovz ||
                   instruction.id == pisa::InstructionId::kMovn) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (right "
                 << (instruction.id == pisa::InstructionId::kMovz
                         ? "=="
                         : "!=")
                 << " UINT32_C(0)) {\n"
                 << indent << "  if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "          runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, left, exit)) return 0;\n"
                 << indent << "}\n";
        } else if (instruction.id == pisa::InstructionId::kMax ||
                   instruction.id == pisa::InstructionId::kMin) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, (left ^ UINT32_C(0x80000000)) "
                 << (instruction.id == pisa::InstructionId::kMax
                         ? ">="
                         : "<=")
                 << " (right ^ UINT32_C(0x80000000)) ? left : right, "
                    "exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kSllv ||
                   instruction.id == pisa::InstructionId::kSrlv ||
                   instruction.id == pisa::InstructionId::kRotrv ||
                   instruction.id == pisa::InstructionId::kSrav) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, ";
          if (instruction.id == pisa::InstructionId::kSllv) {
            source << "left << (right & UINT32_C(31))";
          } else if (instruction.id == pisa::InstructionId::kSrlv) {
            source << "left >> (right & UINT32_C(31))";
          } else if (instruction.id == pisa::InstructionId::kRotrv) {
            source << "(right & UINT32_C(31)) == UINT32_C(0) ? left : "
                      "(left >> (right & UINT32_C(31))) | "
                      "(left << (UINT32_C(32) - (right & UINT32_C(31))))";
          } else {
            source << "(right & UINT32_C(31)) == UINT32_C(0) ? left : "
                      "(left >> (right & UINT32_C(31))) | "
                      "((left & UINT32_C(0x80000000)) != UINT32_C(0) ? "
                      "(UINT32_C(0xffffffff) << "
                      "(UINT32_C(32) - (right & UINT32_C(31)))) : "
                      "UINT32_C(0))";
          }
          source << ", exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kAndi ||
                   instruction.id == pisa::InstructionId::kOri ||
                   instruction.id == pisa::InstructionId::kXori) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, left "
                 << (instruction.id == pisa::InstructionId::kAndi
                         ? "&"
                         : instruction.id == pisa::InstructionId::kOri
                               ? "|"
                               : "^")
                 << " "
                 << hex32(static_cast<std::uint32_t>(
                                instruction.immediate))
                 << ", exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kExt) {
          const auto mask =
              instruction.bit_size == 32U
                  ? std::numeric_limits<std::uint32_t>::max()
                  : (UINT32_C(1) << instruction.bit_size) - 1U;
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, (left >> "
                 << static_cast<unsigned>(instruction.bit_lsb)
                 << "U) & " << hex32(mask)
                 << ", exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kIns) {
          // INS merges a validated bitfield of rs into rt, so it reads
          // both registers before writing. The mask is derived here from
          // the validated msb/lsb; generated C carries no decode.
          const auto low_mask =
              instruction.bit_size == 32U
                  ? std::numeric_limits<std::uint32_t>::max()
                  : (UINT32_C(1) << instruction.bit_size) - 1U;
          const auto mask = static_cast<std::uint32_t>(
              low_mask << instruction.bit_lsb);
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, (right & " << hex32(~mask)
                 << ") | ((left << "
                 << static_cast<unsigned>(instruction.bit_lsb)
                 << "U) & " << hex32(mask)
                 << "), exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kBitrev) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent
                 << "right = ((left & UINT32_C(0x55555555)) << 1U) | "
                    "((left >> 1U) & UINT32_C(0x55555555));\n"
                 << indent
                 << "right = ((right & UINT32_C(0x33333333)) << 2U) | "
                    "((right >> 2U) & UINT32_C(0x33333333));\n"
                 << indent
                 << "right = ((right & UINT32_C(0x0f0f0f0f)) << 4U) | "
                    "((right >> 4U) & UINT32_C(0x0f0f0f0f));\n"
                 << indent
                 << "right = ((right & UINT32_C(0x00ff00ff)) << 8U) | "
                    "((right >> 8U) & UINT32_C(0x00ff00ff));\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, (right << 16U) | (right >> 16U), exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kWsbh) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, ((left & UINT32_C(0xff00ff00)) >> 8U) | "
                    "((left & UINT32_C(0x00ff00ff)) << 8U), exit)) "
                    "return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kWsbw) {
          // Full 32-bit byte reversal, transcribed from the interpreter's
          // unary family rather than expressed as two WSBH halves.
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, ((left & UINT32_C(0x000000ff)) << 24U) | "
                    "((left & UINT32_C(0x0000ff00)) << 8U) | "
                    "((left & UINT32_C(0x00ff0000)) >> 8U) | "
                    "((left & UINT32_C(0xff000000)) >> 24U)"
                 << ", exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kClz ||
                   instruction.id == pisa::InstructionId::kClo) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "right = UINT32_C(0);\n"
                 << indent
                 << "while (right < UINT32_C(32) && (((left >> "
                    "(UINT32_C(31) - right)) & UINT32_C(1)) "
                 << (instruction.id == pisa::InstructionId::kClz ? "=="
                                                                 : "!=")
                 << " UINT32_C(0))) ++right;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, right, exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kSeb ||
                   instruction.id == pisa::InstructionId::kSeh) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, ((left & "
                 << (instruction.id == pisa::InstructionId::kSeb
                         ? "UINT32_C(0x000000ff)) ^ "
                           "UINT32_C(0x00000080)) - "
                           "UINT32_C(0x00000080)"
                         : "UINT32_C(0x0000ffff)) ^ "
                           "UINT32_C(0x00008000)) - "
                           "UINT32_C(0x00008000)")
                 << ", "
                    "exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kSlti) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, (left ^ UINT32_C(0x80000000)) < ("
                 << hex32(static_cast<std::uint32_t>(
                                instruction.immediate))
                 << " ^ UINT32_C(0x80000000)) ? UINT32_C(1) : "
                    "UINT32_C(0), exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kSltiu) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, left < "
                 << hex32(static_cast<std::uint32_t>(
                                instruction.immediate))
                 << " ? UINT32_C(1) : UINT32_C(0), exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kSlt ||
                   instruction.id == pisa::InstructionId::kSltu) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, "
                 << (instruction.id == pisa::InstructionId::kSlt
                         ? "(left ^ UINT32_C(0x80000000)) < "
                           "(right ^ UINT32_C(0x80000000))"
                         : "left < right")
                 << " ? UINT32_C(1) : UINT32_C(0), "
                    "exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kSubu) {
          source << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rs)
                 << "U, &left, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_read_gpr(runtime, "
                 << static_cast<unsigned>(instruction.rt)
                 << "U, &right, exit)) return 0;\n"
                 << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rd)
                 << "U, left - right, exit)) return 0;\n";
        } else if (instruction.id == pisa::InstructionId::kLui) {
          source << indent << "if (!psprecomp_compiled_write_gpr(\n"
                 << indent << "        runtime, "
                 << static_cast<unsigned>(instruction.rt) << "U, "
                 << hex32(static_cast<std::uint32_t>(instruction.immediate)
                          << 16U)
                 << ", exit)) return 0;\n";
        }
        source << indent
               << "if (!psprecomp_compiled_retire_linear(runtime, exit)) "
                  "return 0;\n";
      };

  const auto shared_entry_at =
      [&](const std::size_t index) {
        return shared_body &&
               std::any_of(
                   canonical_shared_entries.begin(),
                   canonical_shared_entries.end(),
                   [&](const CMainSharedEntry& entry) {
                     return (entry.pc - base_pc) / 4U == index;
                   });
      };
  for (std::size_t index = 0U; index < body_end; ++index) {
    if (shared_entry_at(index)) {
      source << "psprecomp_word_" << index << ":\n";
    }
    append_linear(instructions[index], index, "  ");
  }
  if (controlled) {
    const auto terminal_pc =
        base_pc + static_cast<std::uint32_t>(terminal_index * 4U);
    if (shared_entry_at(terminal_index)) {
      source << "psprecomp_word_" << terminal_index << ":\n";
    }
    if (exception_terminal) {
      source << "  if (!psprecomp_compiled_execute_main_exception(\n"
             << "          runtime, " << hex32(terminal_pc) << ", "
             << hex32(words[terminal_index])
             << ", exit)) return 0;\n";
    } else if (barrier_terminal) {
      // The barrier operation is this block's epilogue, not a step before it:
      // its own barrier surrenders the dispatch authority that
      // psprecomp_compiled_leave would still require, so it closes the block
      // and reports the pc+4 resume point itself.
      source << "  return psprecomp_compiled_execute_main_barrier(\n"
             << "          runtime, " << hex32(terminal_pc) << ", "
             << hex32(words[terminal_index]) << ", exit);\n";
    } else if (likely_branch) {
      source << "  if (!psprecomp_compiled_execute_main_likely_branch(\n"
             << "          runtime, " << hex32(terminal_pc) << ", "
             << hex32(words[terminal_index])
             << ", &delay_executes, exit)) return 0;\n"
             << "  if (delay_executes != UINT32_C(0)) {\n";
    } else {
      source << "  if (!psprecomp_compiled_execute_main_control(\n"
             << "          runtime, " << hex32(terminal_pc) << ", "
             << hex32(words[terminal_index]) << ", exit)) return 0;\n";
    }
    if (!final_terminal) {
      const auto& delay = instructions[terminal_index + 1U];
      if (exception_delay_row(delay)) {
        // An exception in the delay slot enters the guest vector with EPC at
        // the owning branch and Cause.BD set; the dedicated operation derives
        // both from the live frontier. Under a likely branch it sits inside
        // the taken-delay guard like any other delay body.
        const auto delay_pc =
            base_pc + static_cast<std::uint32_t>((terminal_index + 1U) * 4U);
        source << (likely_branch ? "    " : "  ")
               << "if (!psprecomp_compiled_execute_main_exception(\n"
               << (likely_branch ? "    " : "  ")
               << "        runtime, " << hex32(delay_pc) << ", "
               << hex32(words[terminal_index + 1U])
               << ", exit)) return 0;\n";
      } else {
        append_linear(delay, terminal_index + 1U,
                      likely_branch ? "    " : "  ");
      }
      if (likely_branch) {
        source << "  }\n";
      }
    }
  }
  if (!barrier_terminal) {
    source << "  return psprecomp_compiled_leave(runtime, exit);\n";
  }
  source << "}\n";
  if (shared_body) {
    for (const auto& entry : canonical_shared_entries) {
      const auto word_offset = (entry.pc - base_pc) / 4U;
      source << "\nint psprecomp_generated_" << entry.symbol_stem
             << "(PspCompiledRuntime *runtime, "
                "PspCompiledExitV1 *exit) {\n"
             << "  if (!psprecomp_compiled_enter(runtime, "
                "&psprecomp_"
             << entry.symbol_stem
             << "_block, exit)) return 0;\n"
             << "  return " << function_symbol
             << "_shared_body(runtime, exit, UINT32_C("
             << word_offset << "));\n"
             << "}\n";
    }
  }

  CEmitResult result;
  result.status = CEmitStatus::Success;
  result.source = source.str();
  result.diagnostic = {CEmitStatus::Success, base_pc, 0U,
                       controlled ? "general Main control block emitted"
                                  : "general linear Main block emitted"};
  return result;
}

CMainBlockPlanResult plan_main_block_prefix(
    const CMainBlockRequest& available) {
  CMainBlockPlanResult plan;
  if (available.words.empty()) {
    plan.validation =
        reject(CEmitStatus::InvalidRequest, available.base_pc, 0U,
               "Main rooted planning requires at least one available word");
    return plan;
  }
  const auto maximum =
      std::min<std::size_t>(available.words.size(), 256U);
  bool terminal_needs_delay = false;
  for (std::size_t count = 1U; count <= maximum; ++count) {
    CMainBlockRequest candidate = available;
    candidate.words.resize(count);
    bool has_terminal = false;
    std::size_t terminal_index = count;
    std::optional<CMainTerminalEvidence> terminal;
    auto validation = process_main_block_c(
        candidate, false, &has_terminal, &terminal_index, &terminal,
        nullptr);
    if (validation.succeeded()) {
      if (!has_terminal) {
        terminal_needs_delay = false;
        continue;
      }
      plan.validation = std::move(validation);
      plan.request = std::move(candidate);
      plan.terminal = std::move(terminal);
      return plan;
    }
    if (has_terminal && terminal_index + 1U == count) {
      terminal_needs_delay = true;
      continue;
    }
    plan.validation = std::move(validation);
    return plan;
  }
  plan.validation =
      reject(CEmitStatus::InvalidControlFlow, available.base_pc, 0U,
             "Main rooted prefix has no supported terminal and safe delay "
             "within the available window");
  const std::size_t required_words = terminal_needs_delay ? 1U : 2U;
  const auto address_capacity =
      (static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) -
       available.base_pc) /
      4U;
  plan.needs_more_words =
      maximum + required_words <= 256U &&
      maximum + required_words <= address_capacity;
  return plan;
}

CEmitResult emit_main_block_c(const CMainBlockRequest& request) {
  return process_main_block_c(
      request, true, nullptr, nullptr, nullptr, nullptr);
}

CEmitResult emit_main_shared_block_c(
    const CMainBlockRequest& request,
    std::vector<CMainSharedEntry> entries) {
  return process_main_block_c(
      request, true, nullptr, nullptr, nullptr, &entries);
}

CEmitResult emit_main_call_block_c(const CMainCallBlockRequest& request) {
  constexpr std::size_t kMinimumInstructionCount = 2U;
  const auto& words = request.words;
  const auto base_pc = request.base_pc;
  const auto& identity = request.identity;
  if (words.size() < kMinimumInstructionCount) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "Main transfer-block emission requires a terminal JAL, JR, "
                  "JALR, or BLTZAL/BGEZAL/BLTZALL and an architectural "
                  "delay slot");
  }
  if ((base_pc & 3U) != 0U ||
      words.size() >
          (static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) -
           base_pc) /
              4U) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "Main call-block region is unaligned or its exclusive end "
                  "wraps the guest address space");
  }
  if (!valid_c_symbol_stem(identity.symbol_stem) ||
      !valid_identity_text(identity.module) ||
      !valid_identity_text(identity.segment) ||
      !valid_identity_text(identity.edge) ||
      !valid_identity_text(identity.post_relocation_digest) ||
      !valid_identity_text(identity.last_executable_writer)) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "Main call-block symbol or immutable artifact identity is "
                  "invalid");
  }

  std::vector<ValidatedInstruction> instructions(words.size());
  for (std::size_t index = 0U; index < words.size(); ++index) {
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    pisa::DecodeContext context;
    context.pc = pc;
    context.module = identity.module;
    context.segment = identity.segment;
    context.edge_provenance = identity.edge;
    context.post_relocation_digest = identity.post_relocation_digest;
    context.last_executable_writer = identity.last_executable_writer;
    context.instruction_visibility_epoch =
        identity.instruction_visibility_epoch;
    const auto decoded = pisa::decode_main(words[index], context);
    if (decoded.status != pisa::DecodeStatus::kDecoded ||
        decoded.instruction == nullptr) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "Main-profile decode rejected call-block instruction");
    }
    pisa::Diagnostic gate_diagnostic;
    if (!pisa::execution_gate(decoded, gate_diagnostic) ||
        pisa::canonical_encoding(decoded) != words[index]) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "call-block instruction failed the executable canonical "
                    "decode gate");
    }

    auto& instruction = instructions[index];
    instruction.id = decoded.instruction->id;
    instruction.control = decoded.instruction->control;
    switch (instruction.id) {
      case pisa::InstructionId::kAddiu:
      case pisa::InstructionId::kSw:
      case pisa::InstructionId::kLw:
        instruction.rs = static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt = static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate = decoded.operands[2].signed_value;
        break;
      case pisa::InstructionId::kAddu:
        instruction.rs = static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt = static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.rd = static_cast<std::uint8_t>(decoded.operands[2].raw);
        break;
      case pisa::InstructionId::kLui:
        instruction.rt = static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.immediate =
            static_cast<std::int32_t>(decoded.operands[1].raw);
        break;
      case pisa::InstructionId::kJal:
        instruction.transfer_target =
            ((pc + 4U) & 0xf0000000U) | (decoded.operands[0].raw << 2U);
        break;
      case pisa::InstructionId::kJr:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        break;
      case pisa::InstructionId::kJalr:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rd =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        break;
      case pisa::InstructionId::kBltzal:
      case pisa::InstructionId::kBgezal:
      case pisa::InstructionId::kBltzall:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.immediate = decoded.operands[1].signed_value;
        instruction.transfer_target =
            pc + 4U +
            (static_cast<std::uint32_t>(instruction.immediate) << 2U);
        break;
      case pisa::InstructionId::kSll:
        if (words[index] != 0U) {
          return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                        "only the canonical zero word is admitted as a linear "
                        "NOP");
        }
        break;
      default:
        break;
    }
  }

  const auto transfer_index = words.size() - 2U;
  const auto delay_index = words.size() - 1U;
  if (instructions[delay_index].id == pisa::InstructionId::kJal) {
    return reject(CEmitStatus::InvalidControlFlow,
                  base_pc + static_cast<std::uint32_t>(delay_index * 4U),
                  words[delay_index],
                  "terminal JAL has no architectural delay slot");
  }
  for (std::size_t index = 0U; index < transfer_index; ++index) {
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    const auto id = instructions[index].id;
    if (id == pisa::InstructionId::kAddiu ||
        id == pisa::InstructionId::kSw ||
        id == pisa::InstructionId::kLw ||
        id == pisa::InstructionId::kLui ||
        id == pisa::InstructionId::kAddu ||
        (id == pisa::InstructionId::kSll && words[index] == 0U)) {
      continue;
    }
    if (instructions[index].control != pisa::ControlFlow::kLinear) {
      return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                    "control transfer appears before the terminal transfer");
    }
    return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                  "linear instruction is outside the Main call-block slice");
  }
  const auto transfer_pc =
      base_pc + static_cast<std::uint32_t>(transfer_index * 4U);
  const bool direct_jal =
      instructions[transfer_index].id == pisa::InstructionId::kJal;
  const bool indirect_jr =
      instructions[transfer_index].id == pisa::InstructionId::kJr;
  const bool indirect_jalr =
      instructions[transfer_index].id == pisa::InstructionId::kJalr;
  const bool conditional_bltzal =
      instructions[transfer_index].id == pisa::InstructionId::kBltzal;
  const bool conditional_bgezal =
      instructions[transfer_index].id == pisa::InstructionId::kBgezal;
  const bool conditional_bltzall =
      instructions[transfer_index].id == pisa::InstructionId::kBltzall;
  const bool conditional_bgezall =
      instructions[transfer_index].id == pisa::InstructionId::kBgezall;
  if (!direct_jal && !indirect_jr && !indirect_jalr &&
      !conditional_bltzal && !conditional_bgezal &&
      !conditional_bltzall && !conditional_bgezall) {
    return reject(CEmitStatus::InvalidControlFlow, transfer_pc,
                  words[transfer_index],
                  "Main transfer block must end in one direct JAL, "
                  "register-indirect JR/JALR, or non-likely BLTZAL/BGEZAL or "
                  "likely BLTZALL/BGEZALL");
  }
  const auto delay_pc =
      base_pc + static_cast<std::uint32_t>(delay_index * 4U);
  const bool canonical_nop =
      words[delay_index] == 0U &&
      instructions[delay_index].id == pisa::InstructionId::kSll;
  const bool linear_addiu =
      instructions[delay_index].id == pisa::InstructionId::kAddiu;
  const bool linear_addu =
      instructions[delay_index].id == pisa::InstructionId::kAddu;
  if ((conditional_bltzal || conditional_bgezal) && !linear_addiu) {
    return reject(CEmitStatus::InvalidControlFlow, delay_pc,
                  words[delay_index],
                  conditional_bgezal
                      ? "terminal BGEZAL delay slot must be one linear ADDIU"
                      : "terminal BLTZAL delay slot must be one linear ADDIU");
  }
  if ((conditional_bltzall || conditional_bgezall) && !linear_addiu) {
    return reject(CEmitStatus::InvalidControlFlow, delay_pc,
                  words[delay_index],
                  conditional_bgezall
                      ? "terminal BGEZALL delay slot must be one linear ADDIU"
                      : "terminal BLTZALL delay slot must be one linear ADDIU");
  }
  if (!canonical_nop && !linear_addiu && !linear_addu) {
    return reject(CEmitStatus::InvalidControlFlow, delay_pc,
                  words[delay_index],
                  "terminal transfer delay slot must be the canonical NOP or "
                  "one linear ADDIU or ADDU");
  }

  const auto descriptor_symbol =
      "psprecomp_" + identity.symbol_stem + "_block";
  const auto function_symbol =
      "psprecomp_generated_" + identity.symbol_stem;
  std::ostringstream source;
  source << "/* Deterministically generated Main call block by PSPrecomp; do "
            "not edit. */\n"
         << "#include <stdint.h>\n"
         << "#include \"compiled_runtime.h\"\n\n"
         << "static const PspCompiledBlockV1 " << descriptor_symbol << " = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(base_pc) << ", " << hex32(base_pc + 4U)
         << ", UINT32_C(0),\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(0), UINT32_C(0),\n"
         << "  UINT64_C(" << identity.instruction_visibility_epoch << "), "
         << c_string_literal(identity.module) << ", "
         << c_string_literal(identity.segment) << ", "
         << c_string_literal(identity.edge) << ", "
         << c_string_literal(identity.post_relocation_digest) << ", "
         << c_string_literal(identity.last_executable_writer) << "\n"
         << "};\n\n"
         << "int " << function_symbol
         << "(PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  uint32_t left = UINT32_C(0);\n"
         << "  uint32_t right = UINT32_C(0);\n";
  const bool conditional_likely_link =
      conditional_bltzall || conditional_bgezall;
  if (conditional_likely_link) {
    source << "  uint32_t delay_executes = UINT32_C(0);\n";
  }
  source << "  (void)left;\n"
         << "  (void)right;\n"
         << "  if (!psprecomp_compiled_enter(runtime, &" << descriptor_symbol
         << ", exit)) return 0;\n";

  for (std::size_t index = 0U; index < transfer_index; ++index) {
    const auto& instruction = instructions[index];
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    if (instruction.id == pisa::InstructionId::kSw ||
        instruction.id == pisa::InstructionId::kLw) {
      source << "  if (!psprecomp_compiled_execute_main_"
             << (instruction.id == pisa::InstructionId::kSw ? "sw" : "lw")
             << "(\n"
             << "          runtime, " << hex32(pc) << ", "
             << hex32(words[index]) << ", exit)) return 0;\n";
      continue;
    }
    source << "  if (!psprecomp_compiled_begin_instruction(\n"
           << "          runtime, " << hex32(pc) << ", "
           << hex32(words[index]) << ", exit)) return 0;\n";
    if (instruction.id == pisa::InstructionId::kSll) {
      // Canonical zero-word SLL is a true architectural NOP. The guarded
      // fetch and retirement remain visible, but no synthetic GPR access is
      // emitted.
    } else if (instruction.id == pisa::InstructionId::kAddiu) {
      source << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rs)
             << "U, &left, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_write_gpr(\n"
             << "          runtime, "
             << static_cast<unsigned>(instruction.rt)
             << "U, left + "
             << hex32(static_cast<std::uint32_t>(instruction.immediate))
             << ", exit)) return 0;\n";
    } else if (instruction.id == pisa::InstructionId::kLui) {
      source << "  if (!psprecomp_compiled_write_gpr(\n"
             << "          runtime, "
             << static_cast<unsigned>(instruction.rt) << "U, "
             << hex32(static_cast<std::uint32_t>(instruction.immediate)
                      << 16U)
             << ", exit)) return 0;\n";
    } else {
      source << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rs)
             << "U, &left, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rt)
             << "U, &right, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_write_gpr(\n"
             << "          runtime, "
             << static_cast<unsigned>(instruction.rd)
             << "U, left + right, exit)) return 0;\n";
    }
    source << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) "
              "return 0;\n";
  }

  const auto& transfer = instructions[transfer_index];
  if (conditional_likely_link) {
    source << "  if (!psprecomp_compiled_execute_"
           << (conditional_bgezall ? "bgezall" : "bltzall") << "(\n"
           << "          runtime, " << hex32(transfer_pc) << ", "
           << hex32(words[transfer_index])
           << ", &delay_executes, exit)) return 0;\n";
  } else {
    source << "  if (!psprecomp_compiled_begin_instruction(\n"
           << "          runtime, " << hex32(transfer_pc) << ", "
           << hex32(words[transfer_index]) << ", exit)) return 0;\n";
    if (direct_jal) {
      source << "  if (!psprecomp_compiled_write_gpr(\n"
             << "          runtime, 31U, " << hex32(transfer_pc + 8U)
             << ", exit)) return 0;\n"
             << "  if (!psprecomp_compiled_retire_delayed_transfer(\n"
             << "          runtime, " << hex32(transfer.transfer_target)
             << ", exit)) return 0;\n";
    } else if (conditional_bltzal || conditional_bgezal) {
      source << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(transfer.rs)
             << "U, &left, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_write_gpr(\n"
             << "          runtime, 31U, " << hex32(transfer_pc + 8U)
             << ", exit)) return 0;\n"
             << "  right =\n"
             << "      (left & UINT32_C(0x80000000)) "
             << (conditional_bgezal ? "==" : "!=") << " UINT32_C(0)\n"
             << "          ? " << hex32(transfer.transfer_target) << "\n"
             << "          : " << hex32(transfer_pc + 8U) << ";\n"
             << "  if (!psprecomp_compiled_retire_delayed_transfer(\n"
             << "          runtime, right, exit)) return 0;\n";
    } else {
      source << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(transfer.rs)
             << "U, &left, exit)) return 0;\n";
      if (indirect_jalr) {
        source << "  if (!psprecomp_compiled_write_gpr(\n"
               << "          runtime, "
               << static_cast<unsigned>(transfer.rd) << "U, "
               << hex32(transfer_pc + 8U) << ", exit)) return 0;\n";
      }
      source
          << "  if (!psprecomp_compiled_retire_delayed_transfer(\n"
          << "          runtime, left, exit)) return 0;\n";
    }
  }
  const char* const delay_indent = conditional_likely_link ? "    " : "  ";
  if (conditional_likely_link) {
    source << "  if (delay_executes != UINT32_C(0)) {\n";
  }
  source << delay_indent
         << "if (!psprecomp_compiled_begin_instruction(\n"
         << delay_indent << "        runtime, " << hex32(delay_pc) << ", "
         << hex32(words[delay_index]) << ", exit)) return 0;\n";
  if (linear_addiu) {
    const auto& delay = instructions[delay_index];
    source << delay_indent << "if (!psprecomp_compiled_read_gpr(runtime, "
           << static_cast<unsigned>(delay.rs)
           << "U, &left, exit)) return 0;\n"
           << delay_indent << "if (!psprecomp_compiled_write_gpr(\n"
           << delay_indent << "        runtime, "
           << static_cast<unsigned>(delay.rt)
           << "U, left + "
           << hex32(static_cast<std::uint32_t>(delay.immediate))
           << ", exit)) return 0;\n";
  } else if (linear_addu) {
    const auto& delay = instructions[delay_index];
    source << delay_indent << "if (!psprecomp_compiled_read_gpr(runtime, "
           << static_cast<unsigned>(delay.rs)
           << "U, &left, exit)) return 0;\n"
           << delay_indent << "if (!psprecomp_compiled_read_gpr(runtime, "
           << static_cast<unsigned>(delay.rt)
           << "U, &right, exit)) return 0;\n"
           << delay_indent << "if (!psprecomp_compiled_write_gpr(\n"
           << delay_indent << "        runtime, "
           << static_cast<unsigned>(delay.rd)
           << "U, left + right, exit)) return 0;\n";
  }
  source << delay_indent
         << "if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n";
  if (conditional_likely_link) {
    source << "  }\n";
  }
  source << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n";

  CEmitResult result;
  result.status = CEmitStatus::Success;
  result.source = source.str();
  result.diagnostic = {CEmitStatus::Success, base_pc, 0U,
                       "Main transfer C block emitted"};
  return result;
}

CEmitResult emit_closed_main_c(const std::vector<std::uint32_t>& words,
                               const std::uint32_t base_pc) {
  if (words.empty()) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "closed C emission requires at least one instruction");
  }
  if ((base_pc & 3U) != 0U ||
      words.size() >
          (static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) -
           base_pc) /
              4U +
              1U) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "instruction region is unaligned or wraps the guest address space");
  }

  std::vector<ValidatedInstruction> instructions(words.size());
  std::vector<bool> delay_slots(words.size(), false);
  for (std::size_t index = 0; index < words.size(); ++index) {
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    pisa::DecodeContext context;
    context.pc = pc;
    context.module = "compiled-framebuffer-slice";
    context.segment = "closed-region";
    const auto decoded = pisa::decode_main(words[index], context);
    if (decoded.status != pisa::DecodeStatus::kDecoded ||
        decoded.instruction == nullptr) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "Main-profile decode rejected instruction before C emission");
    }
    pisa::Diagnostic gate_diagnostic;
    if (!pisa::execution_gate(decoded, gate_diagnostic) ||
        pisa::canonical_encoding(decoded) != words[index]) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "instruction failed the executable canonical decode gate");
    }

    auto& instruction = instructions[index];
    instruction.id = decoded.instruction->id;
    switch (instruction.id) {
      case pisa::InstructionId::kAddiu:
      case pisa::InstructionId::kSw:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate = decoded.operands[2].signed_value;
        break;
      case pisa::InstructionId::kBne: {
        if (index + 1U >= words.size()) {
          return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                        "BNE has no in-region architectural delay slot");
        }
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate = decoded.operands[2].signed_value;
        const auto target_pc =
            pc + 4U + static_cast<std::uint32_t>(instruction.immediate) * 4U;
        if (target_pc < base_pc || ((target_pc - base_pc) & 3U) != 0U) {
          return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                        "BNE target leaves the closed emitted region");
        }
        const auto target =
            static_cast<std::size_t>((target_pc - base_pc) / 4U);
        if (target >= words.size()) {
          return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                        "BNE target leaves the closed emitted region");
        }
        instruction.branch_target = target;
        delay_slots[index + 1U] = true;
        break;
      }
      case pisa::InstructionId::kSll:
        if (words[index] != 0U) {
          return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                        "only the canonical zero word is admitted as a NOP");
        }
        break;
      default:
        return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                      "instruction is outside the compiled framebuffer slice");
    }
  }

  for (std::size_t index = 0; index < words.size(); ++index) {
    if (!delay_slots[index]) continue;
    if (words[index] != 0U) {
      return reject(CEmitStatus::InvalidControlFlow,
                    base_pc + static_cast<std::uint32_t>(index * 4U),
                    words[index],
                    "control transfer delay slot must be the canonical NOP");
    }
  }
  for (const auto& instruction : instructions) {
    if (instruction.id == pisa::InstructionId::kBne &&
        delay_slots[instruction.branch_target]) {
      return reject(CEmitStatus::InvalidControlFlow, base_pc, 0U,
                    "branch target enters another control transfer's delay slot");
    }
  }
  for (std::size_t index = 0; index < words.size(); ++index) {
    if (instructions[index].id == pisa::InstructionId::kSll &&
        !delay_slots[index]) {
      return reject(CEmitStatus::UnsupportedInstruction,
                    base_pc + static_cast<std::uint32_t>(index * 4U),
                    words[index],
                    "NOP is admitted only as a proven BNE delay slot");
    }
  }

  if (instructions.size() != 6U ||
      instructions[0].id != pisa::InstructionId::kSw ||
      instructions[1].id != pisa::InstructionId::kAddiu ||
      instructions[2].id != pisa::InstructionId::kAddiu ||
      instructions[3].id != pisa::InstructionId::kAddiu ||
      instructions[4].id != pisa::InstructionId::kBne ||
      instructions[4].branch_target != 0U ||
      instructions[5].id != pisa::InstructionId::kSll ||
      !delay_slots[5]) {
    return reject(CEmitStatus::InvalidControlFlow, base_pc, 0U,
                  "compiled runtime framebuffer slice requires SW, three "
                  "ADDIU, backward BNE, and its canonical NOP delay slot");
  }

  std::ostringstream source;
  const auto branch_pc = base_pc + 16U;
  const auto delay_pc = base_pc + 20U;
  const auto fallthrough_pc = base_pc + 24U;
  source << "/* Deterministically generated by PSPrecomp; do not edit. */\n"
         << "#include <stdint.h>\n"
         << "#include \"compiled_runtime.h\"\n\n"
         << "static const PspCompiledBlockV1 psprecomp_framebuffer_block = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(base_pc) << ", " << hex32(base_pc + 4U)
         << ", UINT32_C(0),\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(0), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n"
         << "static const PspCompiledBlockV1 psprecomp_framebuffer_delay_taken = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(delay_pc) << ", " << hex32(base_pc) << ", "
         << hex32(branch_pc) << ",\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(1), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n"
         << "static const PspCompiledBlockV1 psprecomp_framebuffer_delay_fallthrough = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(delay_pc) << ", " << hex32(fallthrough_pc)
         << ", " << hex32(branch_pc) << ",\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(1), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n\n"
         << "int psprecomp_generated_framebuffer_block(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  uint32_t left = UINT32_C(0);\n"
         << "  uint32_t right = UINT32_C(0);\n"
         << "  uint32_t destination = UINT32_C(0);\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_framebuffer_block, exit)) return 0;\n";

  for (std::size_t index = 0U; index < 4U; ++index) {
    const auto& instruction = instructions[index];
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    source << "  if (!psprecomp_compiled_begin_instruction(\n"
           << "          runtime, " << hex32(pc) << ", "
           << hex32(words[index]) << ", exit)) return 0;\n";
    if (instruction.id == pisa::InstructionId::kSw) {
      source << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rs)
             << "U, &left, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rt)
             << "U, &right, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_store(\n"
             << "          runtime, left + "
             << hex32(static_cast<std::uint32_t>(instruction.immediate))
             << ", right, UINT32_C(4), exit)) return 0;\n";
    } else {
      source << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rs)
             << "U, &left, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_write_gpr(\n"
             << "          runtime, "
             << static_cast<unsigned>(instruction.rt)
             << "U, left + "
             << hex32(static_cast<std::uint32_t>(instruction.immediate))
             << ", exit)) return 0;\n";
    }
    source << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) "
              "return 0;\n";
  }

  const auto& branch = instructions[4];
  source << "  if (!psprecomp_compiled_begin_instruction(\n"
         << "          runtime, " << hex32(branch_pc) << ", "
         << hex32(words[4]) << ", exit)) return 0;\n"
         << "  if (!psprecomp_compiled_read_gpr(runtime, "
         << static_cast<unsigned>(branch.rs)
         << "U, &left, exit)) return 0;\n"
         << "  if (!psprecomp_compiled_read_gpr(runtime, "
         << static_cast<unsigned>(branch.rt)
         << "U, &right, exit)) return 0;\n"
         << "  destination = left != right ? " << hex32(base_pc) << " : "
         << hex32(fallthrough_pc) << ";\n"
         << "  if (!psprecomp_compiled_retire_delayed_transfer(\n"
         << "          runtime, destination, exit)) return 0;\n"
         << "  if (!psprecomp_compiled_begin_instruction(\n"
         << "          runtime, " << hex32(delay_pc) << ", "
         << hex32(words[5]) << ", exit)) return 0;\n"
         << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n"
         << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n\n"
         << "int psprecomp_generated_framebuffer_delay_taken(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_framebuffer_delay_taken, exit)) "
            "return 0;\n"
         << "  if (!psprecomp_compiled_begin_instruction(\n"
         << "          runtime, " << hex32(delay_pc) << ", "
         << hex32(words[5]) << ", exit)) return 0;\n"
         << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n"
         << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n\n"
         << "int psprecomp_generated_framebuffer_delay_fallthrough(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_framebuffer_delay_fallthrough, exit)) "
            "return 0;\n"
         << "  if (!psprecomp_compiled_begin_instruction(\n"
         << "          runtime, " << hex32(delay_pc) << ", "
         << hex32(words[5]) << ", exit)) return 0;\n"
         << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n"
         << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n";

  CEmitResult result;
  result.status = CEmitStatus::Success;
  result.source = source.str();
  result.diagnostic = {CEmitStatus::Success, base_pc, 0U,
                       "closed Main C region emitted"};
  return result;
}

CEmitResult emit_main_store_burst_c(
    const std::vector<std::uint32_t>& words, const std::uint32_t base_pc) {
  constexpr std::size_t kInstructionCount = 4U;
  constexpr std::uint32_t kBlockSize =
      static_cast<std::uint32_t>(kInstructionCount * 4U);
  if (words.size() != kInstructionCount) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "store-burst C emission requires exactly four instructions");
  }
  if ((base_pc & 3U) != 0U ||
      base_pc > std::numeric_limits<std::uint32_t>::max() - kBlockSize) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "store-burst region is unaligned or its linear "
                  "fallthrough wraps");
  }

  std::array<ValidatedInstruction, kInstructionCount> instructions{};
  for (std::size_t index = 0U; index < words.size(); ++index) {
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    pisa::DecodeContext context;
    context.pc = pc;
    context.module = "compiled-store-burst-slice";
    context.segment = "linear-region";
    const auto decoded = pisa::decode_main(words[index], context);
    if (decoded.status != pisa::DecodeStatus::kDecoded ||
        decoded.instruction == nullptr) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "Main-profile decode rejected store-burst instruction");
    }
    pisa::Diagnostic gate_diagnostic;
    if (!pisa::execution_gate(decoded, gate_diagnostic) ||
        pisa::canonical_encoding(decoded) != words[index]) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "store-burst instruction failed the executable canonical "
                    "decode gate");
    }
    if (decoded.instruction->id != pisa::InstructionId::kSw) {
      return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                    "store-burst topology admits only canonical SW "
                    "instructions");
    }

    auto& instruction = instructions[index];
    instruction.id = decoded.instruction->id;
    instruction.rs = static_cast<std::uint8_t>(decoded.operands[0].raw);
    instruction.rt = static_cast<std::uint8_t>(decoded.operands[1].raw);
    instruction.immediate = decoded.operands[2].signed_value;
    if (instruction.immediate != static_cast<std::int32_t>(index * 4U)) {
      return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                    "store-burst offsets must be exactly 0, 4, 8, and 12");
    }
    if (index != 0U && instruction.rs != instructions[0].rs) {
      return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                    "store-burst instructions must use one base GPR");
    }
  }

  std::ostringstream source;
  source << "/* Deterministically generated store burst by PSPrecomp; do not "
            "edit. */\n"
         << "#include <stdint.h>\n"
         << "#include \"compiled_runtime.h\"\n\n"
         << "static const PspCompiledBlockV1 psprecomp_store_burst_block = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(base_pc) << ", " << hex32(base_pc + 4U)
         << ", UINT32_C(0),\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(0), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n\n"
         << "int psprecomp_generated_store_burst(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  uint32_t base = UINT32_C(0);\n"
         << "  uint32_t value = UINT32_C(0);\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_store_burst_block, exit)) return 0;\n";

  for (std::size_t index = 0U; index < instructions.size(); ++index) {
    const auto& instruction = instructions[index];
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    source << "  if (!psprecomp_compiled_begin_instruction(\n"
           << "          runtime, " << hex32(pc) << ", "
           << hex32(words[index]) << ", exit)) return 0;\n"
           << "  if (!psprecomp_compiled_read_gpr(runtime, "
           << static_cast<unsigned>(instruction.rs)
           << "U, &base, exit)) return 0;\n"
           << "  if (!psprecomp_compiled_read_gpr(runtime, "
           << static_cast<unsigned>(instruction.rt)
           << "U, &value, exit)) return 0;\n"
           << "  if (!psprecomp_compiled_store(\n"
           << "          runtime, base + "
           << hex32(static_cast<std::uint32_t>(instruction.immediate))
           << ", value, UINT32_C(4), exit)) return 0;\n"
           << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n";
  }

  source << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n";

  CEmitResult result;
  result.status = CEmitStatus::Success;
  result.source = source.str();
  result.diagnostic = {CEmitStatus::Success, base_pc, 0U,
                       "linear Main store burst emitted"};
  return result;
}

CEmitResult emit_main_load_burst_c(
    const std::vector<std::uint32_t>& words, const std::uint32_t base_pc) {
  constexpr std::size_t kInstructionCount = 4U;
  constexpr std::uint32_t kBlockSize =
      static_cast<std::uint32_t>(kInstructionCount * 4U);
  if (words.size() != kInstructionCount) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "load-burst C emission requires exactly four instructions");
  }
  if ((base_pc & 3U) != 0U ||
      base_pc > std::numeric_limits<std::uint32_t>::max() - kBlockSize) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "load-burst region is unaligned or its linear fallthrough wraps");
  }
  std::array<ValidatedInstruction, kInstructionCount> instructions{};
  for (std::size_t index = 0U; index < words.size(); ++index) {
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    pisa::DecodeContext context;
    context.pc = pc;
    context.module = "compiled-load-burst-slice";
    context.segment = "linear-region";
    const auto decoded = pisa::decode_main(words[index], context);
    pisa::Diagnostic gate_diagnostic;
    if (decoded.status != pisa::DecodeStatus::kDecoded ||
        decoded.instruction == nullptr ||
        !pisa::execution_gate(decoded, gate_diagnostic) ||
        pisa::canonical_encoding(decoded) != words[index]) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "Main-profile decode rejected load-burst instruction");
    }
    if (decoded.instruction->id != pisa::InstructionId::kLw) {
      return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                    "load-burst topology admits only canonical LW instructions");
    }
    auto& instruction = instructions[index];
    instruction.id = decoded.instruction->id;
    instruction.rs = static_cast<std::uint8_t>(decoded.operands[0].raw);
    instruction.rt = static_cast<std::uint8_t>(decoded.operands[1].raw);
    instruction.immediate = decoded.operands[2].signed_value;
    if (instruction.immediate != static_cast<std::int32_t>(index * 4U)) {
      return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                    "load-burst offsets must be exactly 0, 4, 8, and 12");
    }
    if (index != 0U && instruction.rs != instructions[0].rs) {
      return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                    "load-burst instructions must use one base GPR");
    }
  }
  std::ostringstream source;
  source << "/* Deterministically generated load burst by PSPrecomp; do not edit. */\n"
         << "#include <stdint.h>\n"
         << "#include \"compiled_runtime.h\"\n\n"
         << "static const PspCompiledBlockV1 psprecomp_load_burst_block = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(base_pc) << ", " << hex32(base_pc + 4U)
         << ", UINT32_C(0),\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(0), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n\n"
         << "int psprecomp_generated_load_burst(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  uint32_t base = UINT32_C(0);\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_load_burst_block, exit)) return 0;\n";
  for (std::size_t index = 0U; index < instructions.size(); ++index) {
    const auto& instruction = instructions[index];
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    source << "  if (!psprecomp_compiled_begin_instruction(\n"
           << "          runtime, " << hex32(pc) << ", "
           << hex32(words[index]) << ", exit)) return 0;\n"
           << "  if (!psprecomp_compiled_read_gpr(runtime, "
           << static_cast<unsigned>(instruction.rs)
           << "U, &base, exit)) return 0;\n"
           << "  if (!psprecomp_compiled_load_word_and_retire(\n"
           << "          runtime, base + "
           << hex32(static_cast<std::uint32_t>(instruction.immediate))
           << ", exit)) return 0;\n";
  }
  source << "  return psprecomp_compiled_leave(runtime, exit);\n}\n";
  CEmitResult result;
  result.status = CEmitStatus::Success;
  result.source = source.str();
  result.diagnostic = {CEmitStatus::Success, base_pc, 0U,
                       "linear Main load burst emitted"};
  return result;
}

}  // namespace psprecomp::recompiler
