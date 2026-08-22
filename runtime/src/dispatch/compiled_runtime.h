#ifndef PSPRECOMP_COMPILED_RUNTIME_H
#define PSPRECOMP_COMPILED_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#define PSPRECOMP_COMPILED_NOEXCEPT noexcept
#else
#define PSPRECOMP_COMPILED_NOEXCEPT
#endif

#define PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION UINT32_C(1)

typedef struct PspCompiledRuntime PspCompiledRuntime;

typedef enum PspCompiledProfile {
  PSPRECOMP_COMPILED_PROFILE_MAIN = 1,
  PSPRECOMP_COMPILED_PROFILE_MEDIA_ENGINE = 2
} PspCompiledProfile;

typedef enum PspCompiledExitReason {
  PSPRECOMP_COMPILED_EXIT_NONE = 0,
  PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE = 1,
  PSPRECOMP_COMPILED_EXIT_ABI_MISMATCH = 2,
  PSPRECOMP_COMPILED_EXIT_ENTRY_MISMATCH = 3,
  PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH = 4,
  PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH = 5,
  PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH = 6,
  PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET = 7,
  PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY = 8,
  PSPRECOMP_COMPILED_EXIT_CYCLE_EXHAUSTED = 9,
  PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT = 10,
  PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH = 11,
  PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION = 12,
  PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT = 13,
  PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT = 14,
  PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION = 15,
  PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE = 16,
  PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION = 17,
  PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH = 18,
  PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED = 19,
  PSPRECOMP_COMPILED_EXIT_RUNTIME_BARRIER = 20,
  PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT = 21,
  /*
   * Status.CUx was clear for an admitted coprocessor operation. The detail
   * field carries the coprocessor number, which is the Cause.CE value the
   * guest exception will report. This is deliberately distinct from
   * UNSUPPORTED_INSTRUCTION: that reason means generated code invoked the
   * wrong exact helper, which is a protocol defect, whereas this is an
   * ordinary architectural state the compiled tier declines to enter an
   * exception for. Conflating them would hide a real class of bug.
   */
  PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE = 22,
  /*
   * A trapping ADD or SUB overflowed. The compiled tier computes the overflow
   * but does not enter the guest ArithmeticOverflow exception itself: it
   * declines with the captured fetch retained so the interpreter replays the
   * instruction and performs the architectural entry exactly once, in one
   * place. Nothing is staged or written before this exit, so the replay starts
   * from unmodified state. detail and address are both zero; unlike the memory
   * faults there is no faulting address to report.
   */
  PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW = 23
} PspCompiledExitReason;

typedef struct PspCompiledBlockV1 {
  uint32_t abi_version;
  uint32_t struct_size;
  uint32_t entry_pc;
  uint32_t entry_next_pc;
  uint32_t entry_delay_slot_owner_pc;
  uint32_t profile;
  uint32_t entry_in_delay_slot;
  uint32_t reserved;
  uint64_t instruction_visibility_epoch;
  const char* module;
  const char* segment;
  const char* edge;
  const char* post_relocation_digest;
  const char* last_executable_writer;
} PspCompiledBlockV1;

typedef struct PspCompiledExitV1 {
  uint32_t abi_version;
  uint32_t struct_size;
  uint32_t reason;
  uint32_t detail;
  uint32_t pc;
  uint32_t next_pc;
  uint32_t address;
  uint32_t raw_word;
  uint32_t expected_word;
  uint32_t reserved;
  uint64_t retired_instructions;
  uint64_t retired_cycles;
} PspCompiledExitV1;

/*
 * All operations return nonzero only when generated code may continue.
 * A zero return carries a terminal, versioned exit and invalidates the
 * current invocation. The sole exception is an attempted nested enter: it is
 * rejected without disturbing the already-active invocation or its staged
 * effects. Block entry validates the complete control/provenance identity
 * before generated code can observe or change architectural state.
 * Every operation requires non-null exit storage. Passing a null exit pointer
 * is outside the callable ABI contract because no terminal record can be
 * returned to the dispatcher.
 *
 * DATA_STORE_FAULT, DATA_LOAD_FAULT, and HOST_EXCEPTION are safe compiled-tier
 * exits. The outer dispatcher can precisely replay only attested pre-memory
 * misaligned exact scalar-access faults retained by capable memory; other data
 * faults and host exceptions do not promise precise guest exception entry or
 * fallback.
 */
int psprecomp_compiled_enter(
    PspCompiledRuntime* runtime, const PspCompiledBlockV1* block,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_begin_instruction(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires exactly one guarded BLTZALL or BGEZALL. Each helper
 * derives the source, unconditional link, and branch target from the validated
 * instruction. On success, delay_executes is one for the taken delay frontier
 * and zero for the not-taken annul frontier. It is not modified on failure.
 * BEQL/BNEL use the separate exact helper below; all other likely controls
 * remain outside the compiled ABI.
 */
int psprecomp_compiled_execute_bltzall(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    uint32_t* delay_executes,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_bgezall(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    uint32_t* delay_executes,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires exactly one guarded Main-CPU BEQL, BNEL, BC1FL, or
 * BC1TL. The helper derives both sources, equality sense, and the signed
 * branch target from the validated live word; the COP1 forms test FCC0
 * (fcr31 bit 23) with tf selecting the taken polarity, and Status.CU1 gates
 * them before any condition read or control effect, returning the terminal
 * COPROCESSOR_UNUSABLE exit when clear. On success, delay_executes is one at
 * the taken delay frontier and zero after the not-taken delay has been
 * atomically annulled. It is not modified on failure. No other branch-likely
 * form is admitted.
 */
int psprecomp_compiled_execute_main_likely_branch(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    uint32_t* delay_executes,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires exactly one guarded Main-CPU LB, LBU, LH, LWL, LWR,
 * LW, SB, SH, or SW.
 * The helpers derive both register indices, the sign-extended displacement,
 * effective address, transferred value, and opcode-fixed transfer width from
 * the validated live instruction. Generated code supplies no memory operands.
 * A zero return is terminal and preserves the existing captured-fetch replay
 * contract for eligible pre-memory faults and live fetch/content rejections.
 * Calling an exact helper for another ordinarily admitted opcode is
 * generated-code protocol misuse and quiesces without retaining the captured
 * fetch.
 */
int psprecomp_compiled_execute_main_lw(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/* Executes and retires one guarded Main-CPU LWL. The runtime derives the
 * base, destination, signed displacement, aligned access address, access
 * size, old destination value, and little-endian merge from the validated
 * live word and CPU state. Generated code supplies only fetch identity. */
int psprecomp_compiled_execute_main_lwl(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/* Executes and retires one guarded Main-CPU LWR. The runtime derives the
 * base, destination, signed displacement, unaligned access address, access
 * size, old destination value, and little-endian merge from the validated
 * live word and CPU state. Generated code supplies only fetch identity. */
int psprecomp_compiled_execute_main_lwr(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/* Executes and retires one guarded Main-CPU SWL or SWR. The runtime derives
 * the base, source, signed displacement, access address, access size, and
 * shifted source value from the validated live word and CPU state, and stages
 * the transfer under the exact-partial store contract, which admits the
 * 3-byte width and imposes no natural alignment. Generated code supplies only
 * fetch identity. */
int psprecomp_compiled_execute_main_swl(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_swr(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_lb(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_lbu(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_lh(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_lhu(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_sb(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_sh(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_sw(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires one guarded Main-CPU LWC1 or SWC1. The runtime derives
 * the base register, the COP1 destination or source register, the
 * sign-extended displacement, and the effective address from the validated
 * live word; generated code supplies only fetch identity and never observes
 * or supplies an FPR value. Words transfer uninterpreted, so signed zero and
 * NaN payloads are preserved exactly.
 *
 * Status.CU1 is checked before any address or transfer effect. A disabled
 * COP1 returns the terminal COPROCESSOR_UNUSABLE exit with detail 1 and
 * leaves the FPR, memory, and address computation unobserved, because
 * entering the guest CoprocessorUnusable exception is the interpreter's
 * path, not the compiled tier's. The transfer is a naturally aligned scalar
 * word held to the AlignedScalar store contract; a misaligned effective
 * address is an address error that leaves the FPR or memory unchanged.
 */
int psprecomp_compiled_execute_main_lwc1(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_execute_main_swc1(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires one guarded Main-CPU COP1 transport or scalar-COP1
 * instruction: MFC1, MTC1, MOV.S, CFC1 from FCR0, FCR25, FCR26, FCR27, FCR28,
 * or FCR31, CTC1 to FCR0, ABS.S/NEG.S, all sixteen C.cond.S predicates,
 * TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S/CVT.S.W, ADD.S/SUB.S/MUL.S/DIV.S/
 * SQRT.S, and CTC1 to FCR31. The runtime derives every register index from
 * the validated live word; generated code supplies only fetch identity.
 *
 * These rows move whole uninterpreted 32-bit words between the GPR file, the
 * FPR file, and pinned FCR control state, so no floating-point value crosses
 * the compiled ABI and no ABI extension is required. Signed zero and NaN
 * payloads are therefore preserved exactly. GPR 0 is never written; FPR 0 is
 * an ordinary destination. Scalar results use the same measured fpu_math
 * helpers and corpus-transcribed rounding/saturation tables as the
 * interpreter.
 *
 * Status.CU1 is checked before any register is read or staged. A disabled
 * COP1 returns the terminal COPROCESSOR_UNUSABLE exit with detail 1 and
 * leaves the GPR and FPR files unobserved, because entering the guest
 * CoprocessorUnusable exception is the interpreter's path.
 *
 * A scalar row whose operand class is corpus-unrepresented declines instead
 * of guessing: nothing is staged, the captured fetch is retained, and the
 * exit reports UNSUPPORTED_INSTRUCTION so the dispatcher replays the equal
 * word through the interpreter and its identical fail-closed fault. The
 * declining classes are NaN unary operands (HW-FPU-002), the per-op
 * arithmetic operand gates (HW-FPU-002), an overflow-producing arithmetic
 * result value (HW-FPU-003), and a CTC1-to-FCR31 write that would arm an
 * exception-enable bit (HW-FPU-001). Where no captured fetch is available to
 * replay, the same decline is a plain terminal exit and retires nothing.
 */
int psprecomp_compiled_execute_main_cop1_transport(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires one guarded Main-CPU scalar HI/LO instruction:
 * MFHI, MTHI, MFLO, MTLO, MULT, MULTU, MADD, MADDU, MSUB, MSUBU, DIV, or
 * DIVU. All decoded operands and HI/LO effects are derived from the live word
 * and committed atomically with retirement.
 */
int psprecomp_compiled_execute_main_hilo(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires one guarded Main-CPU MFIC or MTIC for the exact rd=0
 * interrupt-control latch. Only kernel execution, valid MFIC state, and MTIC
 * values 0/1 belong to the hardware-pinned contract.
 */
int psprecomp_compiled_execute_main_interrupt_control(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires one guarded Main-CPU trapping ADD or SUB.
 *
 * These are the signed-overflow-trapping forms; ADDU and SUBU are inlined by
 * generated code because they cannot trap. On the ordinary path this stages the
 * destination register and retires like any other linear operation.
 *
 * On overflow it does NOT enter the guest exception. It declines with the
 * captured fetch retained, returning ARITHMETIC_OVERFLOW so the dispatcher
 * replays the instruction through the interpreter, which performs the
 * architectural entry. That keeps exception entry in one place rather than
 * transcribing COP0 sequencing a second time. Nothing is staged or written
 * before the decline, so the replay begins from unmodified state, and the
 * replay attestation independently re-derives the overflow from the live word
 * and register file before accepting it.
 *
 * Where no captured fetch is available to replay, the same overflow is a plain
 * terminal exit and retires nothing.
 */
int psprecomp_compiled_execute_main_trapping_arith(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires one guarded Main-CPU COP0 control read: MFC0 from
 * Status, Cause, EPC, EBase, ErrorEPC, or the CPU ID register 22. The runtime
 * derives the destination register from the validated live word and reads the
 * control value from its own COP0 state, so no COP0 value crosses the
 * compiled ABI; the CPU ID derives from the dispatch core (0 = Main,
 * 1 = Media Engine, per uOFW's COP0_STATE_CPUID).
 *
 * Status.CU0 gates User execution only; kernel code reaches the control bank
 * regardless, so privilege is decided before the bit is consulted. A User read
 * with CU0 clear returns the terminal COPROCESSOR_UNUSABLE exit with detail 0,
 * the Cause.CE value the guest exception will report. An indeterminate
 * privilege is a terminal INVALID_CPU_STATE rather than a guess in either
 * direction. GPR 0 is never written.
 *
 * The MTC0 writes to EPC and ErrorEPC are executable in the ISA but are not
 * admitted here: staging a COP0 write to retire atomically needs a pending-COP0
 * path this runtime does not yet have, which is new machinery rather than a
 * transcription of the read contract above.
 */
int psprecomp_compiled_execute_main_cop0_read(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires one guarded Main-CPU COP0 control-bank access: CFC0
 * from, or CTC0 to, control index 13 only -- uOFW's COP0_CTRL_IS_INTERRUPT,
 * which firmware maintains itself as an interrupt-context counter, so it is
 * a plain read/write latch with no hardware side effects. Any other control
 * index declines with the captured fetch retained so the interpreter takes
 * its identical fail-closed fault; the emitter admits only index 13 in the
 * first place. The CTC0 write stages like HI/LO and commits atomically with
 * retirement.
 *
 * Status.CU0 gates User execution exactly like the COP0 state-read operation:
 * a User access with CU0 clear returns the terminal COPROCESSOR_UNUSABLE exit
 * with detail 0; an indeterminate privilege is a terminal INVALID_CPU_STATE.
 */
int psprecomp_compiled_execute_main_cop0_control(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires one guarded Main-CPU SYNC and closes the block.
 *
 * This operation is a block epilogue, not a step before one: SYNC's
 * memory-ordering barrier revokes the compiled dispatch authority that
 * psprecomp_compiled_leave still requires, so nothing after it could retire
 * under that authority. Generated code therefore returns this call's result
 * directly and never follows it with a leave. On success the exit reports
 * BLOCK_COMPLETE with the ordinary pc+4 fallthrough as the resume point, since
 * SYNC is architecturally linear and has no register or memory effect.
 *
 * The captured fetch is relinquished before the barrier fires, because the
 * ticket is held under the authority the barrier revokes. A barrier the memory
 * model rejects is a terminal MEMORY_DISPATCH_REJECTED exit and retires
 * nothing.
 */
int psprecomp_compiled_execute_main_barrier(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/* Executes and retires one guarded Main-CPU SYSCALL or BREAK exception. */
int psprecomp_compiled_execute_main_exception(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/*
 * Executes and retires exactly one guarded Main-CPU non-likely J, JAL, JR,
 * JALR, BLTZ, BGEZ, BGTZ, BEQ, BNE, BC1F, or BC1T. The helper derives
 * comparisons, destinations, fallthrough, and link state from the validated
 * live word and current CPU state; the COP1 forms test FCC0 (fcr31 bit 23)
 * with tf selecting the taken polarity, and Status.CU1 gates them before any
 * condition read or control effect, returning the terminal
 * COPROCESSOR_UNUSABLE exit when clear. Indirect source values are captured
 * before any link write. Success exposes the architectural delay frontier;
 * generated code supplies no condition, destination, or link claims.
 */
int psprecomp_compiled_execute_main_control(
    PspCompiledRuntime* runtime, uint32_t pc, uint32_t expected_word,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_read_gpr(PspCompiledRuntime* runtime, uint32_t index,
                                uint32_t* value, PspCompiledExitV1* exit)
    PSPRECOMP_COMPILED_NOEXCEPT;
/* Writes and the single scalar store are staged until a retire call. */
int psprecomp_compiled_write_gpr(PspCompiledRuntime* runtime, uint32_t index,
                                 uint32_t value, PspCompiledExitV1* exit)
    PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_store(
    PspCompiledRuntime* runtime, uint32_t address, uint32_t value,
    uint32_t size, PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
/* A validated LW data access and its linear architectural retirement. */
int psprecomp_compiled_load_word_and_retire(
    PspCompiledRuntime* runtime, uint32_t address,
    PspCompiledExitV1* exit) PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_retire_linear(PspCompiledRuntime* runtime,
                                     PspCompiledExitV1* exit)
    PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_retire_delayed_transfer(PspCompiledRuntime* runtime,
                                               uint32_t destination,
                                               PspCompiledExitV1* exit)
    PSPRECOMP_COMPILED_NOEXCEPT;
int psprecomp_compiled_leave(PspCompiledRuntime* runtime,
                             PspCompiledExitV1* exit)
    PSPRECOMP_COMPILED_NOEXCEPT;

#ifdef __cplusplus
}
#endif

#if defined(__cplusplus)
#define PSPRECOMP_COMPILED_STATIC_ASSERT(condition, message) \
  static_assert(condition, message)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define PSPRECOMP_COMPILED_STATIC_ASSERT(condition, message) \
  _Static_assert(condition, message)
#else
#define PSPRECOMP_COMPILED_STATIC_ASSERT(condition, message)
#endif

PSPRECOMP_COMPILED_STATIC_ASSERT(sizeof(uint32_t) == 4,
                                 "compiled ABI requires 32-bit uint32_t");
PSPRECOMP_COMPILED_STATIC_ASSERT(sizeof(uint64_t) == 8,
                                 "compiled ABI requires 64-bit uint64_t");
PSPRECOMP_COMPILED_STATIC_ASSERT(offsetof(PspCompiledBlockV1, abi_version) == 0,
                                 "compiled block ABI drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    offsetof(PspCompiledBlockV1, instruction_visibility_epoch) == 32,
    "compiled block scalar layout drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(offsetof(PspCompiledBlockV1, module) == 40,
                                 "compiled block pointer layout drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    offsetof(PspCompiledBlockV1, last_executable_writer) ==
        40 + 4 * sizeof(const char*),
    "compiled block pointer sequence drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(offsetof(PspCompiledExitV1, reason) == 8,
                                 "compiled exit enum layout drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    offsetof(PspCompiledExitV1, retired_instructions) == 40,
    "compiled exit counter layout drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(sizeof(PspCompiledExitV1) == 56,
                                 "compiled exit size drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(PSPRECOMP_COMPILED_PROFILE_MAIN == 1,
                                 "compiled profile value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_PROFILE_MEDIA_ENGINE == 2,
    "compiled profile value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(PSPRECOMP_COMPILED_EXIT_NONE == 0,
                                 "compiled exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE == 1,
    "compiled exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE == 16,
    "compiled exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION == 17,
    "compiled exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH == 18,
    "compiled classification exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED == 19,
    "compiled dispatch rejection exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_RUNTIME_BARRIER == 20,
    "compiled runtime barrier exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT == 21,
    "compiled data-load exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE == 22,
    "compiled coprocessor-unusable exit reason value drift");
PSPRECOMP_COMPILED_STATIC_ASSERT(
    PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW == 23,
    "compiled arithmetic-overflow exit reason value drift");

#undef PSPRECOMP_COMPILED_STATIC_ASSERT
#undef PSPRECOMP_COMPILED_NOEXCEPT

#endif
