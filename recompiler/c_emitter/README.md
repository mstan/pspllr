# Narrow C emitter checkpoints

This component proves that the shared Main Allegrex decoder can produce
deterministic C for the six-instruction framebuffer loop. It admits only
`SW`, `ADDIU`, and `BNE` followed by the canonical zero-word delay-slot NOP.
Decode, executable-readiness, canonical-encoding, closed-target, and
control-in-delay-slot checks all reject before any C source is returned.

Generated C is written beneath the build directory and uses only the hardened
compiled-runtime C ABI over the authoritative `CpuState` and `MachineMemory`.
It contains artifact-owned descriptors for the main block plus taken and
fallthrough delay resumption. Empty provenance strings and epoch zero are
fixture-only artifact identity for this synthetic program, not a general
code-generation policy. The main function retires `BNE`, attempts the NOP at
the next guarded instruction boundary, and returns to dispatch after the delay
slot rather than following a backward edge inside the host function.

The focused differential test compares authoritative GPR, PC/delay, timing,
and complete VRAM state with the interpreter. Budget or event exits at the
internal `SW`/`ADDIU` PCs deliberately fall back to the interpreter. A budget
exit immediately before the NOP resumes through one of the exact static delay
descriptors; a normal entry at that NOP PC is rejected.

This spike does not provide general block discovery/registration, nonempty
artifact identity, precise guest exception entry, or general delay slots.
Those boundaries remain required before this can be claimed as general M1
coverage.

## Bounded general Main block

`emit_main_block_c` is the first corpus-shaped emitter rather than a
fixture-shaped checkpoint. It accepts one to 128 words with exact grammar

```text
A   = SLL | SRL | SRA | SLLV | SRLV | SRAV | ROTRV | CLZ | CLO
    | BITREV | WSBH | ADDIU | ADDU | SUBU
    | AND | ANDI | OR | ORI | NOR | XOR | XORI | MOVZ | MOVN
    | MAX | MIN | SLTI | SLTIU | SLT | SLTU | EXT | INS | SEB | SEH | LUI
    | MFHI | MTHI | MFLO | MTLO | MULT | MULTU | MADD | MADDU
    | MSUB | MSUBU | DIV | DIVU | MFIC | MTIC | ROTR | WSBW
M   = LB | LBU | LH | LHU | LWL | LWR | LW | SB | SH | SWL | SWR | SW
    | LWC1 | SWC1
T   = MFC1 | MTC1 | MOV.S | CTC1 FCR0
    | CFC1 (FCR0 | FCR25 | FCR26 | FCR27 | FCR28 | FCR31)
    | ABS.S | NEG.S | C.cond.S (all 16 predicates)
    | TRUNC.W.S | CEIL.W.S | FLOOR.W.S | CVT.W.S | CVT.S.W
    | ADD.S | SUB.S | MUL.S | DIV.S | SQRT.S | CTC1 FCR31
K   = MFC0 (Status | Cause | EPC | EBase | ErrorEPC)
G   = ADD | SUB | ADDI               (signed-overflow trapping)
L   = A | T | K | G | M
C   = J | JAL | JR | JALR | BLTZ | BGEZ | BLTZAL | BGEZAL
    | BGTZ | BLEZ | BEQ | BNE | BC1F | BC1T
CL  = BLTZL | BGEZL | BLTZALL | BGEZALL | BGTZL | BLEZL | BEQL | BNEL
    | BC1FL | BC1TL
X   = SYSCALL | BREAK
S   = SYNC
D   = zero-word NOP | A | T | K | G
B   = L+ | L* (C | CL) (D | M | Xd) | L* X | L* S
Xd  = SYSCALL | BREAK as the delay slot (EPC at the owning branch, Cause.BD;
      SYNC is refused as a delay by design)
```

`A` is the linear computational set, `T` the exact guarded COP1 transport set,
`K` the exact guarded COP0 control-read set, `M` the exact guarded memory set,
and `L` their union. `A`, `T`, `K`, and the canonical zero word are safe delays
on their own; `M` reaches a delay slot solely through the exact guarded memory
path. `T` and `K` need no memory carve-out because neither has a memory effect,
which is why they join `D` directly alongside `MFIC` and `MTIC`.
`X` and `S` each end the block as its final instruction with no architectural
delay slot. `S` is a terminal because `SYNC`'s memory-ordering barrier revokes
the block's own compiled dispatch authority, so nothing after it could retire
under that authority; making it a terminal states the stop rather than letting
it happen implicitly. Its guarded operation is the block epilogue and is emitted
as the block's `return`, with no trailing `psprecomp_compiled_leave`, because
`leave` still requires the authority the barrier surrendered. `S` resumes at the
ordinary pc+4 fallthrough, which is what distinguishes it from `X`'s guest
vector entry, and `SYNC` is not a safe delay in any position.
The doc comment on `emit_main_block_c` in `c_emitter.hpp` is the authoritative
statement of this grammar; this block restates it.

The request carries nonempty immutable module, segment, edge, relocated-image
digest, last-writer, and nonzero instruction-visibility identity. It describes
only an ordinary entry; a standalone delay-slot entry or stray delay owner is
rejected. All words are decoded, execution-gated, canonicalized, and checked
against the complete topology before source generation starts, so failure
never exposes a partial C translation.

Generated `M` instructions call exact guarded Main memory operations, one
guarded runtime call per instruction. Non-likely terminal control — including
the COP1 branches `BC1F` and `BC1T`, whose FCC0 condition is read inside the
runtime behind a `Status.CU1` gate — calls one exact guarded Main control
operation. `BEQL`,
`BNEL`, `BC1FL`, and
`BC1TL` call a separate exact operation which returns a taken-delay decision
only after atomically retiring the live branch; generated C lexically guards
the delay fetch and body with that decision. The not-taken route annuls the
delay without fetching it. Those calls receive only the runtime, instruction
PC, and expected live word; no generated effective address, memory
value/width, branch condition, link, or destination crosses the ABI. Linear
and controlled blocks both leave to outer dispatch, and an exit between a
taken terminal and its delay preserves the architectural delay frontier for
noncompiled resumption. Other likely branches, link branches, `LBU` in a
delay slot, merge/atomic memory, exception control, and every other linear
instruction remain outside this tranche. `LUI` is safe in a delay
because it has no memory, exception, or control effect beyond its decoded GPR
write; its live word is still guarded at the architectural delay PC before
retirement. A linear nonzero `SLL` reads its decoded `rt`, writes its decoded
`rd` with the decoded five-bit shift, and retires through the same guarded
path. The canonical zero word remains an optimized SLL-form NOP with no
synthetic GPR access. Only the zero word is admitted as an SLL delay.
`SLTU` captures both decoded sources before writing its decoded destination
and emits an unsigned 32-bit comparison result of exactly zero or one.
`SUBU` likewise captures both sources before writing its destination and uses
defined unsigned host subtraction, including wraparound and `rd==rt`.
`LBU` uses a dedicated exact helper which derives the base, sign-extended
displacement, destination, and one-byte width from the guarded live word and
zero-extends only after the authoritative memory access succeeds.
Every `M` instruction is also admitted after terminal control, including a
taken likely branch. The terminal first establishes the architectural delay
state; the exact Main memory helper then derives the live operands, guards the
delay word, performs the data access before architectural retirement, and
leaves at the transfer target. An untaken likely branch annuls the delay
before its word or data address is touched.

`LWL` and `LWR` each use a dedicated exact helper which derives the base,
destination, sign-extended displacement, access address, access size, previous
destination value, and little-endian merge from the guarded live word and CPU
state. They differ exactly as the interpreter does: `LWL` aligns its access
down to the containing word, takes `byte_offset + 1` bytes, and merges them
into the high bytes of the destination; `LWR` accesses the unaligned effective
address itself, takes `4 - byte_offset` bytes, and merges them into the low
bytes. Both read the base before staging the destination, so `rs == rt` uses
the pre-instruction base, and both perform the authoritative access when the
destination is `zero` without writing GPR zero. No shift, mask, or merge
arithmetic appears in generated C.

`SWL` and `SWR` use one shared exact helper parameterised only by which
opcode it accepts. `SWL` aligns its access down to the containing word,
transfers `byte_offset + 1` bytes, and supplies the high bytes of the source;
`SWR` accesses the unaligned effective address itself, transfers
`4 - byte_offset` bytes, and supplies the low bytes. The shifted source is
passed unmasked and the transfer width discards the bytes above it, matching
the interpreter. The source is read before the transfer is staged, so
`rs == rt` uses the pre-instruction source. No shift, mask, address, width,
or value arithmetic appears in generated C. These stage under an internal
exact-partial store contract that admits the 3-byte width and imposes no
natural alignment; the architectural aligned-scalar contract used by `SB`,
`SH`, and `SW` is unchanged and still raises the misaligned-store address
error.

`LWC1` and `SWC1` are the two executable COP1 memory rows and join `M` on the
same terms as the integer rows: one guarded helper each, deriving the base
register, the COP1 register, the displacement, and the effective address from
the live word. No floating-point value crosses into generated C, so admitting
them required no ABI extension — the FPR file is runtime state throughout.
They transfer uninterpreted words, preserving signed zero and NaN payloads,
and are held to the aligned-scalar store contract. The helper checks
`Status.CU1` before any address or transfer effect and returns a distinct
terminal coprocessor-unusable exit when it is clear, leaving the guest
exception entry to the interpreter.

`T` is the executable COP1 transport and scalar set: `MFC1`, `MTC1`, `MOV.S`,
the pinned `CFC1` control reads from FCR0, FCR25, FCR26, FCR27, FCR28, and
FCR31, `CTC1` to FCR0, `ABS.S`/`NEG.S`, all sixteen `C.cond.S` predicates,
`TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S`/`CVT.W.S`/`CVT.S.W`,
`ADD.S`/`SUB.S`/`MUL.S`/`DIV.S`/`SQRT.S`, and `CTC1` to FCR31. All of them
lower to the single guarded
`psprecomp_compiled_execute_main_cop1_transport` helper, which decodes the row
and every register index from the live word. They move uninterpreted 32-bit
words between runtime-owned register files, so like `LWC1`/`SWC1` they required
no ABI extension: no floating-point value crosses into generated C. Scalar
results use the same measured `fpu_math.hpp` helpers and corpus-transcribed
rounding/saturation tables as the interpreter. `Status.CU1` is checked before
any register is read or staged, returning the same terminal
coprocessor-unusable exit when clear. `GPR 0` is never written while `FPR 0`
is an ordinary destination, which is why the runtime stages the two files under
separate masks. `CTC1` to FCR0 retires with no architectural effect, matching
the read-only implementation register.

A scalar row whose operand class is corpus-unrepresented does not retire and
does not guess an encoding: nothing is staged, the captured fetch is retained,
and the exit reports `UNSUPPORTED_INSTRUCTION` so the dispatcher replays the
equal word through the interpreter onto its identical fail-closed fault. The
declining classes are NaN unary operands (`HW-FPU-002`), the per-op arithmetic
operand gates (`HW-FPU-002`), an overflow-producing arithmetic result value
(`HW-FPU-003`), and a `CTC1`-to-FCR31 write that would arm an exception-enable
bit (`HW-FPU-001`). This mirrors the trapping `ADD`/`SUB` overflow decline:
readiness is an ISA-table fact and admission is a lowering decision, so the
grammar admits whole executable rows while their unmeasured operand classes
stay fail-closed in one place — the interpreter's.

The rest of the COP1 opcode is *not* admitted. The remaining rows are either
hardware-gated (`CFC0`/`CTC0` control-bank forms under `HW-COP0CTL-001`) or
belong to other coprocessors, and the shared execution gate refuses any row
whose readiness is not executable regardless of membership lists. A refused
recognition-only row retains its captured fetch so the interpreter replays it
precisely, which is what distinguishes it from a generated-code protocol
failure.

`K` is the executable COP0 control-read set. Each row lowers to the single
guarded `psprecomp_compiled_execute_main_cop0_read` call, because the value
comes from runtime-owned COP0 state and the access is privilege gated.
`Status.CU0` gates User execution only — kernel code reaches the control bank
regardless — so privilege is decided first and the bit is consulted only for
User. A refused read returns the same terminal coprocessor-unusable exit as the
COP1 rows, with detail 0. An indeterminate privilege is never guessed in either
direction, and the guarantee is stronger than this operation refusing it: the
compiled tier will not enter a block at all in that state. The `MTC0` writes to
EPC and ErrorEPC are executable in the ISA but stay rejected, because staging a
COP0 write to retire atomically needs a pending-COP0 path that does not exist
yet — new machinery, not a transcription of the read contract.

`ROTR` and `WSBW` join `A` as inline generated arithmetic rather than guarded
calls, since both are pure GPR computation. A `ROTR` by zero lowers to the
identity: the general form would complement to a shift by 32, which is
undefined in C rather than merely a different value.

`G` is the trapping arithmetic pair. `ADD` and `SUB` are guarded rather than
inlined precisely because their non-trapping `ADDU`/`SUBU` counterparts are not:
the difference is signed-overflow behaviour, and the runtime owns both the
overflow decision and what follows it. On the ordinary path the guarded
operation stages the destination and retires like any linear row. On overflow it
does **not** enter the guest exception. It declines, retaining the captured
fetch, and the dispatcher replays the instruction through the interpreter, which
performs the architectural entry. Exception entry therefore exists in one place
rather than being transcribed a second time into the compiled tier — the
opposite choice from `SYSCALL`/`BREAK`, which do enter inline because they have
dedicated bindings. Nothing is staged before the decline, so the replay begins
from unmodified state.

`EXT` and `INS` are the SPECIAL3 bitfield pair and are lowered as inline
generated arithmetic rather than a guarded runtime call, because neither has a
memory, exception, or control effect beyond its decoded GPR write. `INS` reads
both `rs` and `rt` before writing, since its destination is also a source, and
merges with a mask derived at emit time from the validated `msb`/`lsb`. A
range with `msb < lsb` is architecturally UNPREDICTABLE and is rejected as
`DecodeRejected` before any register effect, matching the interpreter's
fail-closed fault rather than inventing a result. Both are safe delays.

`emit_main_shared_block_c` uses that same complete validation pass for one
owner with multiple ordinary entry PCs. It canonicalizes the entry set,
requires the natural base, rejects duplicate/unaligned/out-of-span entries
and delay-slot entry, and emits the instruction body exactly once. Each public
wrapper owns its own immutable descriptor, performs exact runtime entry at its
PC, and selects only its validated instruction label in the internal body.
Permuting the supplied wrappers is byte-stable. Generated-C differentials
enter the same four-word body at its host, linear suffix, and terminal control
and match the interpreter from every frontier.

The focused mixed-block fixture also emits a C11 program manifest whose
integer ID is bound to the exact generated descriptor. The production
registry and outer Main dispatcher select and invoke that generated body once,
matching the interpreter's complete CPU and scalar-memory result. A separate
seven-retire invocation stops after terminal `BEQ`, exposes the exact delay
frontier, and resumes its final instruction through the interpreter. This
proves one explicit registered entry; it is not automatic block discovery.
Additional compiled-C differentials cover taken and annulled `BEQL`/`BNEL`,
including a missing annulled delay, a one-budget taken delay frontier, and a
mutated taken delay. They are direct generated-block probes and add no
registration. An exact real-shape `BEQ 0x08804120` plus
`LUI 0x08804124` differential covers both non-likely branch outcomes, the
decoded high-half write, and live delay mismatch after the branch retires.
A generated one-word `SLL a3,v0,10` differential covers zero, high-bit, and
discarded-bit inputs against the interpreter, plus a mutated live word that
must reject before the destination or timeline changes.
A generated `SLTU v0,s0,s4` differential covers equality, boundary, and
signedness-opposed inputs plus the same pre-effect live-word rejection.
A generated `JAL` plus `SW ra,4(sp)` differential proves link-before-delay
store ordering, the exact one-instruction budget frontier, and a mutated
delay that cannot reach memory.
A generated `LBU v1,0(a0)` differential covers aligned and unaligned byte
addresses, high-bit values, zero extension, and mutation before data access.
A generated `SUBU v0,a0,v0` differential covers source/destination aliasing
and unsigned wraparound. A generated `JAL` plus `LW ra,4(sp)` differential
pins delay-after-link overwrite ordering, the split budget frontier, and
mutation before the data load.
Further generated differentials cover signed and unsigned immediate compares,
zero-extended `ANDI`, variable shifts, `OR`/`NOR`, bounded `EXT`, byte sign
extension, logical right shift, signed `LH`, exact `SB`, `BLTZ`, `BGEZ`, and
`BGTZ`. A likely-branch plus `LW` case pins taken data access and untaken
annul without a delay fetch. Each family includes adversarial signedness,
aliasing, boundary, or live-word mutation cases as applicable.

`plan_main_block_prefix` reuses the same validator without generating source.
It returns the shortest prefix ending in a supported terminal and safe delay,
or distinguishes a still-incomplete prefix from a fatal rejection up to the
128-word bound. The same successful decode returns exact terminal kind, PCs,
raw word, direct target/fallthrough/link fields, and register operands without
authorizing any target. The PRX discovery layer uses that evidence only after
authoritative offline entry cataloging to classify one unconsumed successor
frontier. That wrapper binds the request identity to shared canonical
module/root/segment encodings and the whole relocated-image digest before
returning the request; the emitter remains unaware of PRX loading and performs
no canonicalization or hashing itself.

The first real-program extension emits one ordinary Main call block with exact
nonempty identity. It admits a canonically decoded linear body of `ADDIU`,
`SW`, and `ADDU`, followed by exactly one terminal direct `JAL` and its
zero-word NOP delay slot. The link write, delayed transfer, delay instruction,
and block exit all use the same compiled-runtime ABI above; generated C never
calls another generated host function directly. The first consumer is the
eight-word hash-pinned `cpu_branch.prx` test-main block, prepared and registered
by DEV_ORACLE test infrastructure. This remains a deliberately narrow
instruction/control topology, not a general basic-block emitter.

The second real-program consumer is the exact 11-word `test_jal` entry prefix
at `[0x08804340,0x0880436c)`. The narrow topology adds one canonical scalar
`LW` in the linear body and one linear `ADDIU` as the terminal JAL delay slot.
Linear `LW` and `SW` now use exact guarded Main-runtime operations that derive
their register indices, signed displacement, effective address, value, and
four-byte width from the validated live word, then retire atomically. Generated
C supplies no memory operands. The delay slot is fetched and guarded normally,
then overwrites `ra` before block leave. Other loads, other delay instructions,
early control, missing or extra words, and noncanonical encodings reject
atomically. This is not general call, load, delay-slot, or whole-function
lowering.

The third exact consumer, `[0x08804378,0x08804398)`, adds canonical `LUI` to
the linear body and uses the already supported scalar `ADDU` form as the JAL
delay instruction. LUI writes its decoded 16-bit immediate shifted into the
high half through the normal staged GPR ABI; it is not routed through the ADDU
fallback. This admits the relocation-pinned output-call setup only. Other
immediate operations and delay-slot forms remain rejected.

The fourth consumer, `[0x08804398,0x088043ac)`, extends the same narrow
transfer topology to one terminal canonical `JR`. Generated C reads the live
source GPR, retires the delayed transfer without writing a link register, and
executes the linear `ADDIU` delay slot before leaving to the dispatcher.

The transfer topology now also permits an empty linear body and one terminal
canonical `JALR`. The first two consumers are the two-word `test_jalr` caller
and its 12-word callee entry. JALR reads the decoded source GPR into a host
temporary before staging the decoded destination link, so `rs==rd` preserves
the architectural target. The transfer and non-NOP ADDIU delay still retire
through the authoritative runtime and return to outer dispatch.

The same terminal-JAL topology now emits implementation 307, the exact
eight-word `[0x088043e4,0x08804404)` continuation to the second output
boundary. This adds no broader ISA claim: it composes the already admitted
ADDU/SW/LUI/ADDIU/LW/JAL forms while pinning their relocated words, live
delay state, and outer-dispatch handoff.

Implementation 309 requires a canonical zero-word NOP in the linear body
rather than only in a terminal delay slot. The emitter now admits that one
encoding as a true NOP: it emits the guarded instruction fetch and retirement
but no synthetic GPR read or write. That older call-block grammar still
rejects nonzero SLL encodings; the bounded general Main block above now owns
their lowering.
Implementation 308 separately exercises JALR with decoded destination `v0`;
the emitter still captures the source target before staging that link.

Implementation 310 exercises the same decoded `v0` destination with a
non-NOP ADDIU delay: generated C reads the JALR source, stages link
`0x08804464`, retires the delayed transfer, and only then writes `v0=1`
while retiring the delay. Implementation 311 reuses the canonical linear NOP
and existing output-call forms. This adds no opcode surface; it pins the
source-before-link and link-before-delay ordering required by the real words.

Implementation 312 turns the synthetic `rs==rd` JALR probe into a real
consumer: `jalr t0,t0` reads the old target into a host temporary before
writing link `0x088044a8` to `t0`, then transfers through the temporary.
Implementation 313 composes existing linear forms and an ADDU output delay
that reads `fp`/zero and writes `sp`. No new opcode is admitted; the emitted
source is checked for the exact alias and delay access ordering.

Implementation 316 adds one bounded conditional-call topology: terminal
non-likely `BLTZAL` with a linear `ADDIU` delay. Generated C reads the old
source GPR, unconditionally stages `ra=PC+8`, tests the source sign bit at
runtime, and retires a delayed transfer to either the decoded PC-relative
target or the `PC+8` fallthrough. Both outcomes execute the delay; the real
delay then overwrites `ra` with `2`. The emitter does not specialize the
fixture's taken path. Other conditional calls and other BLTZAL delay
instructions remain rejected.

Implementation 318 adds only terminal `BLTZALL` with one linear `ADDIU`
delay. One atomic compiled-runtime operation owns the branch fetch, signed
test, unconditional link, and taken-versus-annulled PC transition. Generated
C neither rereads the source nor separately writes the link or retires the
branch. The delay fetch, reads, write, and retirement are lexically contained
by the runtime operation's `delay_executes` result, so the untaken route
annuls the delay without exposing partial delay effects. Other likely controls
and other BLTZALL delay instructions remain rejected at that checkpoint.

Implementation 322 extends the non-likely conditional-call lane only with
terminal `BGEZAL` and one linear `ADDIU` delay. Generated C captures the old
source before writing `ra=PC+8` unconditionally, selects the target when the
captured value is signed nonnegative and the `PC+8` fallthrough otherwise,
then executes the delay on both routes. The real zero-valued source takes
`0x088045c8`, links `0x088045bc`, and lets the delay overwrite `ra=2`.
Synthetic negative and `rs==ra` cases prevent taken-path specialization and
post-link source reads. Other branch families and other BGEZAL delay
instructions remain rejected.

Implementation 324 adds terminal `BGEZALL` with one linear `ADDIU` delay.
Generated C delegates the exact opcode guard, source-before-link read,
unconditional link, and taken-delay/untaken-annul transition to one atomic
runtime operation. It emits the delay body only when the operation returns
`delay_executes`; an annulled path cannot fetch or partially execute a mutated
delay. Synthetic `rs==ra` taken and untaken cases reject post-link source
reads, taken-path specialization, and accidental non-likely behavior. Other
likely controls and other BGEZALL delay forms remain rejected.
