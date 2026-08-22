#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace psprecomp::recompiler {

enum class CEmitStatus : std::uint8_t {
  Success,
  InvalidRequest,
  DecodeRejected,
  UnsupportedInstruction,
  InvalidControlFlow,
};

struct CEmitDiagnostic final {
  CEmitStatus status{CEmitStatus::InvalidRequest};
  std::uint32_t pc{};
  std::uint32_t raw_word{};
  std::string message;
};

struct CEmitResult final {
  CEmitStatus status{CEmitStatus::InvalidRequest};
  std::string source;
  CEmitDiagnostic diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == CEmitStatus::Success;
  }
};

struct CBlockIdentity final {
  std::string symbol_stem;
  std::string module;
  std::string segment;
  std::string edge;
  std::string post_relocation_digest;
  std::string last_executable_writer;
  std::uint64_t instruction_visibility_epoch{};
};

struct CMainCallBlockRequest final {
  std::vector<std::uint32_t> words;
  std::uint32_t base_pc{};
  CBlockIdentity identity;
};

struct CMainBlockRequest final {
  std::vector<std::uint32_t> words;
  std::uint32_t base_pc{};
  CBlockIdentity identity;
  bool entry_in_delay_slot{};
  std::uint32_t entry_delay_slot_owner_pc{};
};

struct CMainSharedEntry final {
  std::uint32_t pc{};
  std::string symbol_stem;
};

enum class CMainTerminalKind : std::uint8_t {
  Jump,
  Call,
  JumpRegister,
  CallRegister,
  BranchNegative,
  BranchNonNegative,
  BranchNegativeLink,
  BranchNonNegativeLink,
  BranchPositive,
  BranchLessEqualZero,
  BranchEqual,
  BranchNotEqual,
  // COP1 branches. They test FCC0 (fcr31 bit 23) rather than a GPR, and the
  // likely forms annul their delay slot when not taken exactly like the
  // integer likely branches.
  BranchFpuFalse,
  BranchFpuTrue,
  BranchEqualLikely,
  BranchNotEqualLikely,
  BranchPositiveLikely,
  BranchLessEqualZeroLikely,
  BranchNegativeLikely,
  BranchNonNegativeLikely,
  BranchNegativeLinkLikely,
  BranchNonNegativeLinkLikely,
  BranchFpuFalseLikely,
  BranchFpuTrueLikely,
  Syscall,
  Breakpoint,
  // SYNC. Unlike the two exception terminals its successor is statically known:
  // it is architecturally linear, so control resumes at the instruction after
  // it with no delay slot in between.
  Barrier,
};

// Exact control evidence produced by the same decode/validation pass that
// admits a general Main block. Static fields are absent when the architecture
// obtains them from a live register.
struct CMainTerminalEvidence final {
  CMainTerminalKind kind{CMainTerminalKind::Jump};
  std::uint32_t terminal_pc{};
  std::uint32_t raw_word{};
  std::uint32_t delay_pc{};
  std::optional<std::uint32_t> direct_target_pc;
  std::optional<std::uint32_t> fallthrough_pc;
  std::optional<std::uint32_t> link_continuation_pc;
  std::optional<std::uint8_t> target_register;
  std::optional<std::uint8_t> link_register;
};

struct CMainBlockPlanResult final {
  CEmitResult validation;
  CMainBlockRequest request;
  std::optional<CMainTerminalEvidence> terminal;
  bool needs_more_words{};

  [[nodiscard]] bool succeeded() const noexcept {
    return validation.succeeded();
  }
};

[[nodiscard]] bool valid_c_symbol_stem(std::string_view value) noexcept;

// Selects the shortest prefix ending in one supported terminal plus its safe
// delay slot. Validation is the same path used by emit_main_block_c. On
// success, terminal contains exact transfer evidence from that shared decode;
// this does not emit source or authorize any inferred target.
[[nodiscard]] CMainBlockPlanResult plan_main_block_prefix(
    const CMainBlockRequest& available);

// Emits one bounded ordinary-entry Main-CPU block. The request contains
// between one and 128 instructions and has exactly one of these forms:
//
//   linear+
//   linear* terminal safe-delay
//   linear* terminal exception-delay
//   linear* exception-terminal
//   linear* barrier-terminal
//
// An exception delay is SYSCALL or BREAK in the architectural delay slot: the
// exception enters with EPC at the owning branch and Cause.BD set. SYNC stays
// refused as a delay by design (a barrier revoking authority mid-transfer is
// an unspecified contract).
// Linear instructions are SLL (with the zero word optimized as NOP), SRL,
// SRA, SLLV, SRLV, SRAV, ROTRV, CLZ, CLO, BITREV, WSBH, ADDIU, ADDU, SUBU,
// AND, ANDI, OR, ORI, NOR, XOR,
// XORI, EXT, INS, MOVZ, MOVN, MAX, MIN, SEB, SEH, SLTI, SLTIU, SLT, SLTU,
// LUI,
// the scalar HI/LO family (MFHI, MTHI, MFLO, MTLO, MULT, MULTU, MADD,
// MADDU, MSUB, MSUBU, DIV, DIVU), MFIC, MTIC, LB, LBU, LH, LHU, LWL, LWR,
// LW, SB, SH, SWL, SWR, SW, LWC1, SWC1, ROTR, WSBW, the COP1 transport and
// scalar rows (MFC1, MTC1, MOV.S, CFC1 from FCR0, FCR25, FCR26, FCR27,
// FCR28, or FCR31, CTC1 to FCR0, ABS.S/NEG.S, the sixteen C.cond.S
// predicates, TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S/CVT.S.W,
// ADD.S/SUB.S/MUL.S/DIV.S/SQRT.S, and CTC1 to FCR31; the scalar rows'
// corpus-unrepresented operand classes decline in the runtime with the
// captured fetch retained so the interpreter replays them onto its identical
// fail-closed fault, rather than the grammar rejecting whole executable
// rows), and the COP0 control reads (MFC0 from Status, Cause, EPC,
// EBase, ErrorEPC, or the CPU ID register 22) and the COP0 control-bank
// accesses CFC0/CTC0 restricted to control index 13 -- uOFW's
// COP0_CTRL_IS_INTERRUPT, a firmware-maintained interrupt-context latch whose
// other 31 indices stay rejected so census attribution keeps pointing at the
// hardware-queued rows -- and the trapping arithmetic pair ADD and SUB, which are
// guarded rather than inlined because they can raise ArithmeticOverflow: on
// overflow the runtime declines with the captured fetch retained so the
// interpreter performs the architectural entry, rather than the compiled tier
// transcribing COP0 exception sequencing a second time. Their non-trapping
// ADDU and SUBU counterparts stay inline, and ADDI joins the same trapping
// guard with its sign-extended immediate operand. Terminals are J, JAL, JR, JALR,
// BLTZ, BGEZ,
// BLTZAL, BGEZAL,
// BLTZL, BGEZL, BLTZALL, BGEZALL, BGTZ, BLEZ, BGTZL, BLEZL, BEQ, BNE,
// BEQL, BNEL, and the four COP1 branches BC1F/BC1T/BC1FL/BC1TL, which test
// FCC0 (fcr31 bit 23) with tf selecting the taken polarity and whose likely
// forms annul their delay slot when not taken exactly like the integer
// likely branches; Status.CU1 gates them in the guarded runtime operations.
// Plus the exception terminals SYSCALL and BREAK and the
// barrier terminal SYNC, each of which ends the block as its final
// instruction with no architectural delay slot. SYNC is a terminal because its
// memory-ordering barrier revokes the block's own compiled dispatch authority,
// so nothing after it could retire under that authority; the grammar states
// that stop instead of letting it happen implicitly. Its guarded operation is
// the block epilogue and is emitted as the block's return, with no trailing
// leave, because leave would still require the surrendered authority. Unlike an
// exception terminal it resumes at the ordinary pc+4 fallthrough rather than a
// guest vector.
// Safe delays are every linear computational instruction above (memory
// excluded), the COP1 transport rows, the COP0 control reads, and exact LB,
// LBU, LH, LHU, LWL, LWR, LW, SB, SH, SWL, SWR, SW, LWC1, and SWC1 memory
// delays. ROTR and WSBW are ordinary inline arithmetic; a ROTR by zero lowers
// to the identity because the general form would shift by 32, which is
// undefined in C rather than merely a different value.
// The COP0 control reads are guarded because the value is runtime-owned COP0
// state and the access is privilege gated: Status.CU0 restricts User execution
// only, so privilege is decided before the bit is consulted, and a refused read
// takes the same terminal coprocessor-unusable exit with detail 0. The MTC0
// writes to EPC and ErrorEPC are executable but not admitted, because staging a
// COP0 write to retire atomically is machinery this runtime does not have.
// The two COP1 memory rows transfer uninterpreted 32-bit words to and from
// the FPR file; no floating-point value ever crosses the compiled ABI, and
// Status.CU1 is checked inside the guarded operation before any address or
// transfer effect. The COP1 transport rows are register-to-register and carry
// the same uninterpreted-word and CU1-first contract, so they are admitted as
// ordinary non-memory delays alongside MFIC and MTIC rather than as memory
// delays. The scalar-COP1 rows — single-precision arithmetic, unary, the
// conversion family, all sixteen C.cond.S comparisons, and CTC1 to FCR31 —
// are admitted through the same guarded transport operation as the register
// transports: their bindings (cop1_sign_v1/cop1_compare_v1/cop1_convert_v1/
// cop1_arith_v1/cop1_control_v1) are executable, every operand derives from
// the live word and runtime-owned FPR/FCR state so nothing crosses the
// compiled ABI, and a corpus-unrepresented operand class declines in the
// runtime with the captured fetch retained for equal-word interpreter replay
// rather than the grammar rejecting whole executable rows.
// BEQL/BNEL execute that guarded delay only when taken and atomically annul it
// otherwise. Memory, including likely-branch memory delays, and terminal
// control are delegated to exact guarded runtime operations which derive all
// operands from the live instruction word; generated C supplies no effective
// address, value, width, condition, link, or destination. The request cannot
// describe a standalone delay-slot entry. Every successful block returns to
// the outer dispatcher.
CEmitResult emit_main_block_c(const CMainBlockRequest& request);

// Emits one validated Main block as one internal shared body plus ordinary
// entry wrappers. Every wrapper owns an immutable descriptor with the shared
// request provenance, enters at its exact PC, and jumps to the corresponding
// instruction label without re-emitting the suffix. Entries must be unique,
// aligned offsets inside the linear body or at the terminal control, and must
// include the natural shared base. No standalone delay-slot entry is admitted.
CEmitResult emit_main_shared_block_c(
    const CMainBlockRequest& request,
    std::vector<CMainSharedEntry> entries);

// Emits one ordinary Main-CPU basic block whose decoded body consists of
// linear ADDIU, SW, LW, LUI, ADDU, and canonical zero-word NOP instructions
// followed by one terminal direct JAL, register-indirect JR/JALR, or
// non-likely BLTZAL/BGEZAL or likely BLTZALL/BGEZALL. JAL/JR/JALR admit a
// canonical zero-word NOP or one linear ADDIU/ADDU delay slot; BLTZAL, BGEZAL,
// BLTZALL, and BGEZALL deliberately admit only linear ADDIU. BLTZAL/BGEZAL
// read their old source,
// write ra unconditionally, and dynamically select their signed target or
// PC+8 fallthrough before always executing the non-likely delay.
// BLTZALL/BGEZALL delegate their fetch, signed test, unconditional link, and
// taken/annulled PC transition to one atomic runtime operation, then execute
// their delay only when that operation reports the taken route. The linear
// body may be empty.
// Linear LW and SW are emitted through exact guarded Main-CPU runtime
// operations that derive all memory operands and retire atomically; generated
// C supplies only PC and expected instruction word. A linear NOP emits no
// synthetic GPR access. The generated descriptor carries the caller-supplied
// immutable artifact identity verbatim, and the C body uses only the
// authoritative compiled-runtime ABI. The guest transfer always returns to
// dispatch; generated C never calls another generated host function directly.
CEmitResult emit_main_call_block_c(const CMainCallBlockRequest& request);

// Emits one closed Main-CPU code region. This first compiled-tier slice admits
// only ADDIU, SW, and BNE with an architectural NOP delay slot. All branch
// targets must remain inside the region and may not enter a delay slot.
CEmitResult emit_closed_main_c(const std::vector<std::uint32_t>& words,
                               std::uint32_t base_pc);

// Emits one exact linear Main-CPU store burst: four canonical aligned SW
// instructions using one base GPR and the contiguous displacements 0, 4, 8,
// and 12. The deliberately narrow entry is a proof workload for compiled
// cached-store paths; requests outside that topology are rejected atomically.
CEmitResult emit_main_store_burst_c(
    const std::vector<std::uint32_t>& words, std::uint32_t base_pc);

// Equivalent proof workload for four contiguous canonical LW instructions.
// It intentionally emits only the established compiled-runtime C ABI.
CEmitResult emit_main_load_burst_c(const std::vector<std::uint32_t>& words,
                                   std::uint32_t base_pc);

}  // namespace psprecomp::recompiler
