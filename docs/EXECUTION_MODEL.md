# Execution model

The strict route executes Allegrex code as PC-keyed basic blocks. Static and
runtime native code on that route are optimizations over the interpreter floor,
not alternate machine definitions. Decoder, interpreter, validator, and C
emitter consume one decoded instruction representation selected by main or ME
CPU profile. The separate product route is governed by the route contract below.

## Route separation

The strict firmware route is the accuracy baseline: real recompiled firmware
owns guest kernel state, syscalls enter the guest exception path, and unknown or
unsupported behavior remains a structured failure. A separate native product
route may stage a genuine VSH surface and explicit, versioned AOT/HLE service
contracts for a selected pilot. Route selection is fixed at compile/link time;
separate built executables may be launched, but the runtime never switches
between HLE and LLE while a title is running.

Native services may be implemented NID dispatcher services, with contracts over
guest-visible state. They validate pointer ownership, allocation lifetime,
caller-observable memory ordering, address ranges and asset identity before
producing a result. They must not fabricate success or weaken strict-route
unsupported errors. They need not reproduce strict internal cache or cycle
history unless a caller observes it through the contract. A licensed external
AOT generator may provide the product CPU path; its reached behavior must be
qualified against the reference instead of assuming equivalence from compilation.
Native services share caller contracts and observability surfaces, with a
separate route identity and acceptance tests. The qualified external
emulator floor is a reference, not automatic production qualification.
Permissively licensed reuse is preferred when comparable; GPL production reuse
is eligible after component-level review of compatible distribution terms,
notices, corresponding source and applicable relinking/replacement obligations.

Qualification is per subsystem or routine family. Each promoted native/HLE
replacement needs a functioning bounded LLE counterpart and comparable cases
for the observable caller contract. The reference may run without a complete
firmware/OS boot; XMB and game startup are separate integration consumers.
Source-backed expectations and native-only tests do not by themselves establish
agreement. Record reference independence, supported inputs, observable effects
and permitted approximations. Separate builds or test harnesses are sufficient;
continuous dual execution and live implementation switching are not required.
The qualification ledger and active order live in [PLAN.md](../PLAN.md).

The comparison may be many-to-one: a native operation can replace an entire
LLE instruction/call/device sequence. Compare legal starting states, input
sequences and observable effects at the agreed return, callback, wait and
completion boundaries. Preserve effects visible at intervening observations;
private intermediate structures, polling and instruction counts may differ.
Replacement work is recorded separately from guest retirement. Compatible
behavior does not require runtime switching or save-state compatibility between
builds. Current-build snapshot correctness and persistent in-game saves remain
separate contracts. See the [donor reassessment](NATIVE_CONTRACT_REASSESSMENT_20261022.md).

Native/HLE qualification also has a separate performance gate: the matched
consumer must run at its established nominal simulation/content cadence with
working input and audio. The LLE scaffold has no speed requirement. Measure
fresh content and guest-visible effects, not merely host presents or retired
instructions. The [donor catalog](DONOR_INVENTORY.md) and PLAN track game and
genuine-XMB outcomes independently. A constant-return handler is eligible when
the supported native operation actually makes it behaviorally correct; unknown
calls returning success remain unsupported implementation gaps.

## Dispatch order

At each deterministic dispatch boundary the runtime considers:

1. a profile- and layout-specialized static block;
2. a validated native shard produced by the isolated compiler worker;
3. the interpreter floor over the CPU's instruction-visible bytes.

Content and activation guards decide whether a candidate is callable. Address
registration alone never does. Worker completion is observed only at a defined
dispatch boundary, so host scheduling cannot affect guest time.

## Call contract

Every engine crossing preserves PC/next-PC and delay-slot state, GPRs, HI/LO,
LL/SC reservation, COP0 exception/syscall state, COP1/FCSR, main VFPU or ME VME
state, pending exception, retired cycles, next event deadline, and cache-state
handle. Direct call, tail transfer, exception entry, callback, return, and
fallthrough retain their distinct guest semantics. A bare assignment of a call
target to PC is not a call interface.

Exceptions are deliverable at every instruction boundary in every tier.
Syscall executes through COP0, including delay-slot Cause.BD/EPC behavior and
the real guest syscall table.

## Current implementation boundary

The opt-in `interruptman-01g-interrupt-dispatch-v1` boot profile connects
the modeled INTC request line to `Cause.IP2` at scheduler boundaries, after
device completion and before interrupt admission. Firmware executes exception
entry, its dispatcher and KIRK handler, acknowledgement, context restore and
`eret`; the host supplies no interrupt handler or event-flag implementation.
The profile requires the INTC, ExceptionMan, InterruptMan and measured
MTIC/Status.IE profiles. Context controls have explicit validity; control 23
uses an evidence-bearing exploratory handoff seed, with no reset claim.
Control 8 admits its zero startup/clear value or a word-aligned context pointer.
The admitted Status value families and immediate readback beyond IE/IM remain
source-backed inferences. Register jumps drop the low two target bits only in
this interpreter profile, inferred from firmware's flagged handler pointers;
PC/EPC/link behavior is queued as `HW-CPU-JR-LOWBITS-001`. The compiled tier
has no corresponding low-bit admission. Profile-off behavior is checked
against byte-identical canonical reports. See
[dispatch results](INTERRUPT_DISPATCH_RESULTS.md) for evidence and exclusions.

The separate `memlmd-01g-bfc-buffers-checked-miss-v1` CACHE1B profile
inherits the A00 scratch miss class and admits the six K1 BootRom lines
containing memlmd's `[0x280,0x310)` and `[0x340,0x3f4)` buffers. Each full
line must fit the configured initial window and pass the existing CPU,
tag, geometry and nonresidency checks. These addresses are a source/geometry
inference from the measured A00 miss, not additional hardware captures.
The operation changes no backing bytes or knownness; existing scalar mappings
and synthetic initial-byte provenance remain unchanged. See
[buffer results](MEMLMD_BFC_BUFFERS_RESULTS.md).

The M0 executable slice currently binds 127 instructions to the shared decoded
operand representation: non-trapping scalar shifts, rotates, conditional
moves, leading-bit counts, logical operations, comparisons, min/max,
immediates, HI/LO transfers, signed and unsigned multiply/divide/accumulate,
byte, halfword, and word loads/stores, same-agent `LL`/`SC` reservation, and
direct/register control flow
including the regular and likely integer branch families. Byte and halfword
loads preserve Allegrex sign/zero extension; halfword alignment faults before
effects, and byte and halfword stores use the same functional D-cache path as
word stores. Hardware-derived `LWL/LWR/SWL/SWR` merges cover every address low
bit without imposing aligned-word faults. Hardware-derived bitfield
extraction/insertion, sign extension, bit reversal, and byte swaps cover the
SPECIAL3 scalar family. Architecturally UNPREDICTABLE EXT/INS bit ranges use a
provisional fail-closed policy before register effects; this is not claimed as
hardware Reserved-Instruction behavior. Shared Main/ME `ADD`, `ADDI`, and
`SUB` compute in unsigned host arithmetic and use explicit sign-bit overflow
tests, avoiding host signed-overflow behavior. Overflow enters guest ExcCode
12 before the destination write and preserves the common EPC/BD, nested-EXL,
BEV/EBase, and non-arithmetic state contract. These rows promote 98,547
locked-firmware words from metadata-only to executable. Exact zero-stype
`SYNC` invokes one runtime ordering barrier, revoking compiled dispatch
authority before linear retirement; a rejected barrier faults before guest
effects. The generic compiled begin/retire ABI still rejects `SYNC`; it is
admitted only through its dedicated barrier operation, which the compiled tier
now has (see the barrier terminal below). Captured dispatcher fallback replays
the fetched word through the interpreter and therefore still performs the
barrier. It
promotes another 1,027 firmware words, yielding 6,883,910
executable and 61,299 metadata-only there. The 14-PRX census contains none of
these four forms. The remaining firmware metadata candidates were then
exactly 16,639 `CACHE`, 22,101 `LL`, and 22,559 `SC` words; `HW-CACHE-001`
selector behavior and `HW-CPU-002` cross-agent reservation invalidation kept
them execution-gated. Two reviewed `HW-CPU-002-LLSC-001`/`-002` hardware runs
then resolved the same-agent `LL`/`SC` reservation case in aligned
module-owned user RAM: `LL` computes and faults exactly like `LW` before
arming the reservation, and `SC` consumes it and reports success/failure
without an intervening ordinary same-agent store unconditionally clearing it.
This promotes all 22,101 `LL` and 22,559 `SC` words to executable, yielding
6,956,650 executable and 143,763 recognized-unimplemented. The 16,639
`CACHE` words now have a deliberately narrower executable fail-closed binding:
the interpreter takes exactly one cache-operation ordering barrier, then
faults unimplemented without retirement. This reattributes them to executable
readiness (6,973,289 executable, zero metadata-only, and 143,763
recognized-unimplemented) without treating the words as identified Allegrex
cache selectors. Selector, cache-state, and cross-agent behavior remain
HW-gated on `HW-CACHE-001` and `HW-CACHE-002` (which also keeps cross-agent
`LL`/`SC` invalidation out of scope). The multiply/divide unit uses explicit modulo-2^64
arithmetic. `HW-CPU-001` now binds the exceptional-input policy to three
independently captured runs of exact user-mode leaves on the reviewed PSP
profile. For the tested divide-by-zero inputs, signed `HI` preserves the
numerator and `LO` is `0xffffffff` for nonnegative numerators or `1` for
negative numerators; unsigned `HI` preserves the numerator and `LO` is
`0x0000ffff` through numerator `0x0000ffff`, then `0xffffffff` for the tested
larger values. Signed `DIV(0x80000000,-1)` produces `HI=0`,
`LO=0x80000000`, and signed `DIV(1,-1)` produces `HI=0`,
`LO=0xffffffff`. The implementation handles these cases explicitly without
host undefined behavior. The old `cpu_alu.expected` row cannot expose `HI`
for `DIV(1,-1)`: its signed `LO=-1` is converted to 64 bits before OR-packing
and forces the printed upper half to ones. The bounded record is
`hardware-results/HW-CPU-001-DIV-20260728.json`; it does not generalize beyond
the recorded operands, seed schedule, leaf spacing, and trace profile. The
executable CPU slice also models delay-slot/link and
branch-likely annul ordering and AdEL/AdES/IBE/DBE entry, including EXL, BEV,
EBase, EPC, and Cause.BD behavior covered by the slice. Data-bus errors
preserve BadVAddr across scalar,
unaligned-merge, COP1, and VFPU memory paths; address errors alone record the
effective data address. `SYSCALL` now uses a
dedicated execution binding to enter that same guest COP0 path with exception
code 8. It writes the Allegrex SCCODE byte offset as `CODE20 << 2`, leaves
BadVAddr untouched, and handles ordinary, branch-delay, and already-EXL entry.
`BREAK` has its own binding and enters breakpoint exception code 9. Its CODE20
remains in the faulting word for the guest handler; it preserves SCCODE,
BadVAddr, scalar/HI-LO, and LL state while sharing the proven EPC/BD, EXL, BEV,
and EBase entry path. MIPS architecture defines no additional saved state, and
independent LLE behavior agrees, but a focused PSP hardware probe should still
confirm the Allegrex-specific SCCODE preservation. Raw `MFC1`/`MTC1` and
`LWC1`/`SWC1` preserve uninterpreted FPR words, including signed zero and NaN
payloads. Status.CU1 is checked before transfer or address effects; disabled
COP1 enters exception code 11 with Cause.CE=1. Aligned COP1 memory transport
reuses the scalar word cache/fault path, while AdEL/AdES and DBE leave the FPR
or memory destination unchanged. These four rows move 1,229 census words from
unknown to executable, yielding 350,423 executable, zero metadata-only, and
2,473 unknown words. Correcting `SEB` from the disproven `...421` encoding to
the compiler- and hardware-corpus `...420` encoding moves another 105 words,
yielding 350,528 executable and 2,368 unknown; the census contains zero
`SYSCALL` words. Main-only `MFV`/`MTV` and `LVS`/`SVS` preserve raw 32-bit
VFPU scalar-register identities. Aligned `LVQ`/`SVQ` expose the row/column
names as overlapping views over 128 raw scalar words and use a preflighted
16-byte memory operation, so a rejected quad access cannot partially commit
register or memory effects. Status.CU2 is checked before effective-address or
alignment handling; disabled VFPU enters exception code 11 with Cause.CE=2.
These six rows move another 674 census words, yielding 351,202 executable and
1,694 unknown. The four distinct `VWB.Q` words are recognized-unimplemented,
not conflated with `SVQ`, leaving 1,690 unknown. Initial VFPU register contents
remain invalid until written by guest transport; an attempted MFV/SVS/SVQ read
before initialization fails closed rather than exposing host-zeroed reset
storage. Shared Main/ME `MOV.S` performs an exact raw 32-bit FPR copy after the
same CU1-before-effects check, moving another 292 words to executable and
leaving 351,494 executable, four recognized-unimplemented, and 1,398 unknown.
Hardware-pinned Main-core CFC1 reads expose immutable FCR0 `0x00003351`, zero
FCR25-28, and raw FCR31; CTC1-to-FCR0 is ignored. The observed `0x00000e00`
FCR31 seed is injected only by an explicit PSP-process entry context, never by
generic reset or ME construction. `BC1F/T/FL/TL` use FCR31.FCC0 bit 23
with the same delay/likely-annul machinery as integer branches and check CU1
before condition or control-flow effects. These strict rows move another 52
words to executable, yielding 351,546 executable and 1,346 unknown. The five
CTC1-to-FCR31 words remain non-executable until write-before-FPE
exception-code-15 semantics are implemented. They are decoded as
recognized-unimplemented, alongside the exact 42-word `MFIC/MTIC` rd=0 subset
and 364 partial-quad `LVLQ/LVRQ/SVLQ/SVRQ` words. Exact Main-only
`VPFXS`/`VPFXT`/`VPFXD` producers then move 68 words to executable raw
architected state, leaving 351,614 executable, 415 explicitly execution-gated,
and 867 unknown. Prefix reset contents remain invalid until a producer writes
them; producers overwrite only their selected S/T/D state and mark it pending.
A decoder-only breadth pass additionally recognizes 554 VFPU
operator/immediate words and 17 VFPU control moves from the locked corpus. It
does not attach semantics or consume prefixes. A second decoder-only pass
recognizes the final 296 scalar COP1 words using exact single-precision
arithmetic, unary, conversion, and FCC0 comparison masks. The scalar rows are
shared by Main and ME; both tranches remain fail-closed. That recognition pass
produced 351,614 executable, 1,282 explicitly gated, and zero unknown.
`ABS.S`/`NEG.S` are then promoted out of that recognition-only tranche as the
first executable scalar-arithmetic slice. Both are pure sign-bit operations on
the raw FPR word, transcribed from the hardware-derived corpus
(`fpu.expected`: `abs(-inf) == inf`; `neg(0.0) == -0.000000`; `neg(-inf) ==
inf`) rather than routed through a host float: `ABS.S` clears bit 31 and
`NEG.S` flips it. NaN operands are corpus-unrepresented — `fpu.c`'s
`isOperandOkay` skips NaN for every unary op it exercises, and its comment
states NaN "just crash[es]" on hardware — so any NaN-word operand (quiet or
signaling) fails closed as `UnimplementedInstruction` rather than guessing an
unmeasured result (`HW-FPU-002`). The CU1 usability gate and shared Main/ME
profile follow the same contract as `MOV.S`. The remaining unary/conversion/
comparison scalar rows are unaffected and stay recognition-only.
The 16 `C.cond.S` compares (functions `0x30`-`0x3F`, binding
`cop1_compare_v1`) are the second promoted scalar-arithmetic slice. Every one
of the 16 MIPS-IV predicates (`C.F.S`, `C.UN.S`, `C.EQ.S`, `C.UEQ.S`,
`C.OLT.S`, `C.ULT.S`, `C.OLE.S`, `C.ULE.S`, `C.SF.S`, `C.NGLE.S`, `C.SEQ.S`,
`C.NGL.S`, `C.LT.S`, `C.NGE.S`, `C.LE.S`, `C.NGT.S`) writes only `FCC0`
(`fcr31` bit 23), computed from a bit-exact sign/magnitude integer ordering
of the two raw FPR words (`runtime/src/cpu/fpu_math.hpp`'s `compare_s`) —
never a host-float comparison. The predicate truth table is transcribed
row-for-row from `pspautotests/tests/cpu/fpu/fpu.expected`'s `testCompare`
matrix, covering ordered pairs, `(NaN, 1.0)`, `(1.0, NaN)`, `(inf, 1.0)`, and
`(1.0, inf)` for all 16 predicates. Unlike `ABS.S`/`NEG.S`, NaN operands are
corpus-represented for compares (`testCompare` exercises `NAN` directly
against every predicate), so there is no NaN gate: every operand class
executes and always produces a defined `FCC0`. No other `fcr31` bit is
written by this slice — rounding, flag/cause/enable semantics, and the
signaling-versus-quiet predicate distinction (funct bit 3) remain open under
`HW-FPU-001`. This is the read side of the contract `BC1F`/`BC1T`/`BC1FL`/
`BC1TL` already consume from `fcr31` bit 23.
`TRUNC.W.S`, `CEIL.W.S`, `FLOOR.W.S`, `CVT.W.S` (function `0x24`, format 16),
and `CVT.S.W` (function `0x20`, format 20, binding `cop1_convert_v1`) are the
third promoted scalar-arithmetic slice: bit-exact W.S/S.W conversion between
a raw single-precision word and a raw signed-32-bit integer word
(`runtime/src/cpu/fpu_math.hpp`'s `convert_s_to_w`/`convert_w_to_s`), never a
host float/int cast. Every saturation and rounding class for the four W.S
rows is transcribed row-for-row from `fpu.expected`'s `testConvert` corpus (28
values, including `0.5`/`1.5`/`2.5`/`3.5` and their negatives, `0.1`/`-0.1`,
`INFINITY`/`-INFINITY`, and `NAN`/`-NAN`): NaN (either sign or payload kind)
and `+infinity` saturate to `2147483647`, `-infinity` saturates to
`-2147483648`, and finite values round per the op. `TRUNC.W.S`/`CEIL.W.S`/
`FLOOR.W.S` always apply a fixed rule (truncate toward zero, round toward
`+infinity`, round toward `-infinity`); `CVT.W.S` alone reads its rounding
mode from `fcr31` bits 1..0 (`0`=round-to-nearest-even, `1`=truncate,
`2`=round up, `3`=round down — verified against `fpu.c`'s `cvtws()` helper,
which writes its `rm` argument straight into those bits via `ctc1`, and the
corpus ties `0.5→0`/`1.5→2`/`2.5→2`/`3.5→4` prove round-to-nearest-even for
mode `0`). Finite magnitudes whose unbiased exponent is `>= 31` saturate the
same way as infinity; the corpus's largest magnitude is `1000.0`, so this one
boundary is a documented generalization from the infinity/NaN rows, not a
directly measured value. `CVT.S.W` is not directly exercised by `fpu.c`;
its rounding-aware int32-to-single conversion is spec transcription from the
MIPS IV `CVT.fmt` description (converts, then rounds per the current `fcr31`
rounding mode) rather than a corpus measurement, documented at its call site.
Since every int32 magnitude is representable as a single (possibly rounded),
`CVT.S.W` has no saturation case. None of the five rows reads any `fcr31` bit
other than the rounding-mode field (`CVT.W.S`/`CVT.S.W` only), and none
writes any `fcr31` bit at all — unlike the compare family, there is no result
bit to record. `CTC1` to FCR31 is the only way to change the rounding mode
from architected code; at this point in the plan it is still blocked (see the
fifth slice below for its later partial promotion), so these tests seed
`fcr31` bits directly in `CpuState`, the same substitute the compare family's
FCC0 tests use.
`ADD.S`, `SUB.S`, `MUL.S`, `DIV.S` (functions `0x00`-`0x03`) and `SQRT.S`
(function `0x04`, binding `cop1_arith_v1`) are the fourth of what is now five
promoted scalar-arithmetic slices. Each op is an integer bit-manipulation
IEEE-754 single implementation (`runtime/src/cpu/fpu_math.hpp`'s `add_s`/
`sub_s`/`mul_s`/`div_s`/`sqrt_s`), never a host float: mantissas are aligned,
combined (add/sub via guard/round/sticky bit alignment; mul via a 24x24-bit
product; div via long division of the widened mantissas; sqrt via a
digit-by-digit binary restoring square root), then rounded and packed through
one shared routine so gradual underflow into the subnormal range and FCR31.FS
flush-to-zero apply identically to every op. Before an offline standalone
harness diffed the implementation against fpu.expected's full `runOperands`
cross-product (`add.s`/`sub.s`/`mul.s`/`div.s`/`sqrt.s`, 1,626 rows including
the rounding-mode and flush-to-zero sections) byte-for-byte, 0 mismatches, was
any production code wired. Every corpus-unrepresented operand class fails
closed as `UnimplementedInstruction` rather than guessing (transcribed from
`fpu.c`'s `isOperandOkay`/`areOperandsOkay`): NaN for all five ops;
both-infinite for `ADD.S`/`SUB.S` regardless of sign combination (`fpu.c`
skips `isinf(a1)&&isinf(a2)` identically for add and sub); `0*inf`/`inf*0`
for `MUL.S`; divisor-zero or `inf/inf` for `DIV.S`; sign-bit-set or zero
magnitude for `SQRT.S` (`+0.0` is skipped alongside every negative value).
One-sided infinities DO execute and are corpus-covered (`1.0 + inf = inf`,
`-1.0 * inf = -inf`, `1.0 / inf = 0.0`, `sqrt(inf) = inf`). The locked
corpus's largest operand magnitude (`2e7`) never drives an overflow-producing
result, and `fcr.c` only ever records FLAG state, never an overflowing result
value, so an overflowing exponent (field `>= 0xff`) is a second, independent
fail-closed class (`HW-FPU-003`) rather than a fabricated encoding. Every op
is RM-aware from `fcr31` bits 1..0, the same mechanism `CVT.W.S` already
reads; the corpus proves RM-sensitivity for `MUL.S` only (`testRoundingMul`),
so applying the identical mechanism to the other four is a documented
single-mechanism judgment call, not a per-op invention — the alternative
(hardcoding round-to-nearest-even for the other four) would contradict the
one proven mechanism without any corpus evidence either way. None of the five
writes any `fcr31` bit.
`CTC1` to FCR31 (binding `cop1_control_v1`, shared with the already-executable
`CFC1`/`CTC1`-to-FCR0 control rows) is the fifth promoted scalar-COP1 slice
and a PARTIAL admission rather than a full one. It executes the corpus-proven
write mask (`fpu_math.hpp`'s `kFcr31ProvenWritableMask` = `0x0181ffff`,
transcribed row-for-row from `refs/pspautotests/tests/cpu/fpu/fcr.expected`'s
`updatefcr31` sequence): RM bits `1..0`, flags bits `6..2`, the exception-
enable field bits `11..7`, cause bits `16..12`, `FCC0` bit `23`, and `FS` bit
`24` all propagate exactly as written; every other bit (`FO` bit `22`, `FN`
bit `21`, `FCC1`-`7` bits `31..25`, and reserved bits `20..18`) reads back as
zero regardless of what is written, and cause bit `17` (`E`, unimplemented
operation) is deliberately excluded from the mask because `fcr.c`'s own call
for it is commented out `// Crashes.` — the corpus records that writing it
is dangerous on real hardware, never what it actually does, so masking it to
always-zero is the fail-closed choice, not a transcribed one. Each write is a
full-register overwrite, not a merge with the prior value: `fcr.expected`'s
own sequence proves this directly (`updatefcr31(0x00000f80)`'s enables-field
write reads back as exactly `0x00000f80`, not `0x00000ffc`, clearing the
immediately preceding flags-field write rather than accumulating it). The
partial admission is the exception-enable field: a write that would leave any
of bits `11..7` nonzero fails closed with `UnimplementedInstruction` instead
of executing, because no `fcr.c` row ever arms an enable bit and then
triggers the corresponding floating-point exception — the write-before-
floating-point-exception path (an enabled exception actually firing) stays
corpus-unrepresented (`HW-FPU-001`). The scalar arithmetic family never
writes cause or flag bits, so an enabled trap on, for example, inexact would
make real hardware jump to a handler while this runtime would simply return a
value — invented behavior — hence the gate rather than a silent no-op or a
guessed trap delivery. Writes with an all-zero enable field execute normally;
every other field of the write, including cause and flags, still applies
under the proven mask even when the instruction as a whole is later gated on
a *different* write's enable bits, because the gate is evaluated once per
instruction from the raw written word, not accumulated across instructions.
A separate explicit reference-only `main-control-transport-v1` selection
admits cause-clear FCR31 control restores, including the reached original
00000e00 value, while rejecting all scalar computation/compares before effects.
Cause/E writes also reject; CU1 exception priority remains. The Interpreter
selection is fixed at construction, reported by the boot handoff, and refused
by compiled dispatch before events/fetch. This neither changes the default
partial corpus profile nor qualifies enabled floating-point exceptions; see
[bounded FCR31 evidence](PSPLLR_XMB_FCR31_TRANSPORT_RESULTS.md).

Integration is confirmed both ways: a `CTC1`-written `RM` is consumed by a
following `CVT.W.S`, a `CTC1`-written `FS` is consumed by a following
`MUL.S` flush-to-zero pair, and a `CTC1`-written `FCC0` is consumed by a
following `BC1T`, so the five previously-promoted scalar-COP1 slices and this
one now share one live `fcr31`, not five independently seeded copies. At
promotion time this slice was interpreter-only like the other four, with the
two `CTC1`-to-FCR31 first-blocker roots reattributed from
`recognized-unimplemented` to `executable`; the emitter has since admitted all
five families (see the scalar-COP1 compiled-lowering tranche below), so that
interpreter-only caveat no longer holds for any of them. Firmware word census
moves from executable `6,983,559` to `6,983,574` and recognized_unimplemented
`116,854` to `116,839` (+/-15, the firmware's full `ctc1_fcr31` word count).
The later `CACHE` ordering-floor reattribution adds 16,639 executable-ready
but still zero-retirement words, yielding the current firmware census
`7,000,213` executable, `0` metadata_only, `116,839`
recognized_unimplemented, and unchanged unknown. Root-plan census
total/planned/blocked/unattributed hold at `12,951`/`12,783`/`168`/`0`.
Consumers, VFPU control moves, and scalar floating-point operations therefore
cannot read, apply, or consume state early. Three independent reviewed
`HW-IRQ-002` runs promote the 42 exact `MFIC/MTIC rd=0` words only for
Main-core kernel execution and MTIC inputs 0/1. Process entry seeds the latch
to 1, MFIC returns its exact 0/1 value, and MTIC changes the value before the
immediately following instruction. This yields 351,656 executable and 1,240
explicitly gated words before the partial-quad tranche. Hardware-derived
row/column results now bind `LVL.Q`/`LVR.Q`/`SVL.Q`/`SVR.Q` for word-aligned
addresses through a preflighted masked quad-memory transaction. Only selected
VPR aliases and memory words participate; rejected transactions commit
nothing. This yields 352,020 executable and 876 explicitly gated words.
Byte-misalignment and memory-fault commit remain fail-closed rather than
inventing guest exceptions. Reset, user-mode, ME, non-boolean MTIC, and
pending-IRQ ordering also remain fail-closed. `HW-MTIC-STATUS-IE-001`
(2026-09-12) then measured that the MFIC/MTIC latch is CP0 Status bit 0 in
both directions at zero instruction distance; under the opt-in
`psp-1000-hw-mtic-status-ie-20260912` profile MTIC writes Status bit 0, MFIC
reads it, and the separate latch fields become its mirror
([MTIC_STATUS_IE_RESULTS.md](MTIC_STATUS_IE_RESULTS.md)). Without the
profile the separate-latch model above is unchanged.
Generic asynchronous interrupt admission is now a separate scheduler boundary,
not an instruction. A complete same-cycle event batch settles Cause.IP first;
then runnable Main and ME cores are sampled in stable order. Status.IE must be
set, EXL/ERL clear, and Status.IM must intersect Cause.IP. Entry preserves IP
and BadVAddr, uses the common EPC/BD/BEV/EBase path with ExcCode 0, and consumes
neither instruction budget nor retired cycles. Admission requires a semantic
barrier hook and fails closed before mutating CPU state when none is present.
The hook can also reject explicitly; scheduled delivery or interrupt admission
then returns `BarrierRejected` before guest effects, retains the pending source,
and permits exact retry after the runtime barrier is repaired.
That preflight covers raw IE/IM/IP requests deferred by EXL/ERL, because ERET
can expose them during the run.
Persistent lines remain pending until an external controller/guest
acknowledgement clears them. The reviewed Main interrupt-control latch gates
this admission boundary, but source-to-IP routing, device
priority/acknowledgement, and all excluded MFIC/MTIC cases remain outside it.
Status is the sole privilege authority. EXL/ERL force effective Kernel mode
without changing KSU; clearing them exposes KSU Kernel or User, while
Supervisor/reserved encodings reject before fetch, scheduling, memory, or cache
effects. Exact shared CP0 rows expose raw Status, Cause, EPC, PSP EBase, and
ErrorEPC reads plus full-width EPC/ErrorEPC writes. `ERET` gives ERL/ErrorEPC
precedence, otherwise clears EXL and selects EPC, clears LL state, and retires
before the scheduler resamples pending interrupts. Count and MTC0
Status/Cause/EBase remain execution-gated pending clock and PSP write-mask
evidence. Exact Main-only `CFC0/CTC0` rows recognize all 32 control indices but
remain non-executable: locked 6.61 firmware and uOFW prove the family and bulk
save/restore use, not reset/special-field behavior, and ME stays profile-gated.
Guest CP0 control-register execution, table dispatch, and complete handler
execution remain outside this CPU slice; the adjacent loader
specification now models LoadCore's guest
syscall-table allocation and link-time mutation. The executor can complete a
synthetic CP0 exception round trip, but guest control-register dispatch and the
full firmware syscall-table handler path remain outside this slice. An
annulled likely delay slot is neither fetched nor exposed to a same-boundary
scheduler event.
Allegrex EBase is treated as the direct handler address; BEV selects the PSP
pre-IPL vector at `0xBFC00200`.
Metadata-only, wrong-profile, unknown,
and unbound rows halt before instruction effects. This is an initial
interpreter substrate, not the complete crossing contract above: COP1
arithmetic/control and FCSR, VFPU control/prefix-consumer/arithmetic, VME, LL/SC
execution, remaining CP0 control state and PSP interrupt-controller state, non-Main-RAM
regions, and the evidence-pinned ME memory profile remain to be implemented.
Real-PSP questions in this contract—including `HW-IRQ-001`, `HW-IRQ-002`, and
`HW-INTC-001` for interrupt controls, `HW-CP0-001` and `HW-CP0-002` for CP0,
`HW-TIME-001` for Count/Compare, `HW-COP0CTL-001` for controls, and
`HW-VFPU-002` for partial faults—are queued
with explicit software fallbacks and blocker thresholds in
`HARDWARE_ORACLE.md`.

A DEV_ORACLE-only corpus runner now selects exact fixtures from an immutable
registry, checks bounded raw input identity plus a canonical post-relocation
image digest, and rechecks live instruction fingerprints at every typed output
boundary. The hash-pinned `lsu.prx` test-main runs 2,557 instructions and
captures 1,836 raw bytes; its paired capture is the first 1,835 bytes and omits
the final separator LF. The independent `cpu_alu.prx` test-main runs 106,273
instructions and makes 2,763 typed calls matching its 33,489-byte, 83-line
oracle exactly. Its 64-bit decimal and hexadecimal arguments use the PSP EABI
aligned `a2`/`a3` low/high pair, while string arguments are restricted to 31
exact guest addresses and NUL-inclusive bytes. The independent
`cpu_branch.prx` test-main runs 191
instructions/cycles and its nine pinned lowercase-hex calls match the 239-byte
oracle exactly. None of the resolved closures reaches an import or instruction
fault. These are direct, harness-assisted reachability lanes without CRT or
kernel execution, so they do not close M0.

The complete `lsu` lane additionally pins its 60 ordered typed helper
frontiers (ordinal, kind, PC, return PC, and cycle), full modeled terminal CPU
state, and a non-destructive canonical memory/cache witness. Fixed private
probes reject a due event, eligible interrupt, post-preflight live illegal
instruction, and an out-of-order first receipt before a helper effect commits.
Those witnesses concern the local DEV_ORACLE model only; they do not establish
PSP-service, display, firmware, real-hardware, or M0 correctness.

The first compiled real-program admission is the complete eight-instruction
`cpu_branch` entry block, including its relocated direct JAL and architectural
delay-slot NOP. Its descriptor inherits the corpus registry's canonical
artifact/relocated-image identity, and comparison occurs at exact seven- and
eight-cycle frontiers over complete current CPU and functional memory/cache
state. Execution returns to dispatch at the guest call target; no generated
host-to-host call edge is inferred.

## Discovery and misses

One classifier accepts authoritative, high-confidence, or speculative entry
evidence. Speculative entries do not become walk roots. Interior entries are
overlapping aliases and valid block roots. Indirect jump tables keep a loud
`call_by_address` fallback.

The interpreter records exact blocks and outgoing edges for a dispatch miss.
Only independently validated blocks can be promoted. Ambiguous runs remain in
the investigation stream rather than becoming trusted AOT coverage.

The current compiled-dispatch prerequisite is a sealed, selection-only
registry. It owns deep-copied artifact spans, stable integer implementation
IDs, exact core/control frontiers, and complete execution provenance including
the instruction-visibility epoch. Construction sorts deterministically and
rejects malformed or ambiguous registrations atomically; selection is
allocation-free, `noexcept`, and returns no callable authority. Consequently,
a registry miss is a safe pre-fetch interpreter decision. A fetch outcome can
be completed for supported-instruction fetch faults, exact content mismatches,
equal-word unsupported controls, and equal-word controls encountered in a delay
slot only when memory retains the complete success-or-failure result as an
opaque one-shot capability; a normal second interpreter fetch remains forbidden
because it would change functional I-cache/LRU state again.

Generated artifacts now publish a versioned data-only manifest derived from
the exact block descriptors used at entry, plus a generated integer-ID switch.
The first outer dispatcher supports one runnable Main CPU with ME halted. It
uses a zero-budget scheduler run as the event/interrupt pump before every
selection, falls back for exactly one interpreter instruction only on safe
pre-fetch nonmatches, and invokes hits with fresh runtime authority. A hit may
continue only after block completion, an event boundary, or exact budget
exhaustion and only when the runtime proves that no instruction, lease, or
memory-dispatch authority remains active. The narrow exception is an exact
captured fetch handoff from capable memory: the dispatcher validates the
runtime-emitted exit and reason-specific outcome, atomically consumes the
captured result and all dispatch authority, executes the shared interpreter
fetch-failure or post-fetch body, accounts retirement/cost or a zero-retirement
fault exactly, and only then pumps events. Unsupported memory and pre-fetch
semantic exits remain terminal. Selected compiled instruction entry now
performs the single live fetch and content comparison before decode, execution
gate, likely-control rejection, and timing lookup. Protocol, exact dispatch
identity/provenance, PC, budget, exhausted-cycle, and due-event admission stay
pre-fetch. Thus fetch faults and content mismatches have interpreter-consistent
precedence even when the generated expected word is invalid, while capable
memory can replay an equal unsupported word without fetching twice. Dual-core
scheduling/handoff, broader captured
outcomes, calls/imports/mapping barriers, and dynamic promotion remain separate
open work.

For completed static edges, the dispatcher may consult a registry-sealed
successor table. Each record names a source implementation ID and target
implementation ID; construction derives both complete artifact identities and
the target control frontier from the immutable registry, rejecting missing,
ambiguous, cross-core, and cross-generation records. Runtime binding requires
the live source provenance and exact resulting target frontier, mutates only
provenance, and otherwise falls back without mutation. This permits exact
redispatch between graph blocks whose edge identities intentionally differ.
Indirect edges remain unbound.

Offline rooted discovery now supplies the corresponding generated-program
side of this boundary. One replayed graph becomes one canonically ordered
artifact per final owner, one sequential nonzero implementation ID per exact
entry wrapper, and exact source/target ID pairs for all consumed static edges.
Final emission validates that immutable plan again, emits each instruction
body once with ordinary-entry wrappers, and emits the descriptor-backed
manifest plus integer invocation switch in the same C translation unit.
It also emits a separately versioned, canonical successor manifest whose
strict runtime importer deep-copies the ID pairs before registry sealing.
Owner, ID, geometry, symbol, and successor mutations fail atomically.
Register-indirect JR/JALR sources may name every already compiled ordinary
entry in the same immutable image generation. This predicts no register
value: after the control and delay retire, the successor binder accepts only
the one exact live target frontier, changes only provenance, and treats an
unknown target as a no-mutation miss.

One generated-body exit is also eligible: a decoded `SW` with an exactly
attested generated size/effective address that is misaligned before any
data-memory operation. The fetch ticket remains live through pure GPR
reads/staging, the runtime discards staging, and accepted replay enters the
interpreter's precise AddressErrorStore path without refetching. Every aligned
store abandons capture before lease, classification, or store activity. Thus a
generic store failure is never retried; it and all protocol, authority,
classification, barrier, and host failures remain terminal.

The next admitted real block is only the `test_jal` entry prefix
`[0x08804340,0x0880436c)`. It is selected independently after the original
entry block returns to dispatch. Its terminal JAL first stages the nominal
link `0x0880436c`; the fetched linear ADDIU delay slot then writes `ra=2` and
retires to `0x08804378`. Scalar `LW` is represented by a combined data access
and linear retirement so a successful cache-mutating read cannot be separated
from its architectural commit by another generated ABI call. This proves the
one exact topology only, not a host call edge, complete function, general
delay-slot lowering, or general load-fault rollback.

The following block `[0x08804378,0x08804398)` is another independently
selected guest block. It restores the saved guest link, overwrites the cached
result word with `2`, materializes the relocation-adjusted format address,
reloads the cached argument, and executes a JAL plus linear ADDU delay slot.
Retirement 27 lands on `0x08808028`, which remains an external typed corpus
boundary. Generated execution stops there; it neither calls a host formatter
nor consumes or emits transcript data.

Dispatcher integration observes that typed boundary only after due
event/interrupt admission and exact-budget handling. A sealed fixture
authority may then service the registered first call exactly once: it emits
24 bytes, sets `v0=24`, clears the call frontier, and resumes at `0x08804398`
without another guest retirement or cycle. This fixed DEV_ORACLE handoff does
not authorize general imports, semihost calls, or boundaries inside a
generated block. Its authority is a scheduler/dispatcher-recorded cycle-keyed exact-state
receipt, not the public boundary predicate itself, and a rejected service
consumes that receipt. Receipt snapshot failure rejects without terminating.

The following block `[0x08804398,0x088043ac)` restores the callee frame and
executes a live-target `JR` plus linear `ADDIU` delay slot. The generated block
does not write a link and redispatches at caller PC `0x0880465c` after
cumulative cycle 32. Address `0x088043a8` is also a later normal callee entry;
that future route must share one artifact span while carrying distinct
normal/delay frontier metadata. Until that route exists, an exact-budget stop
at the live JR delay frontier resumes its one instruction through the
interpreter floor.

The same artifact now merges ownership through `0x088043d8` and adds a normal
entry at the shared `0x088043a8` PC. A two-word caller JAL reaches that normal
frontier at cycle 34; the callee's terminal JALR captures its source before
link staging, then its ADDIU delay overwrites `ra=2` and reaches
`0x088043e4` at cycle 46. The cycle-31 delay frontier remains distinct and
continues through the interpreter floor rather than selecting the normal
entry.

Implementation 307 continues from that target through
`[0x088043e4,0x08804404)`. At cycle 53 its terminal JAL has
`pc=0x08804400`, `next_pc=0x08808028`, owner `0x088043fc`, and
`ra=0x08804404`; the delay word reaches the normal second-output frontier at
cycle 54. A split run installs the same sealed boundary while one
interpreter-floor instruction completes that otherwise unregistered delay
frontier. Budget exhaustion that merely lands at the output does not record
an observation. A later zero-retire observation authorizes the exact 25-byte
`jalr: ra order: 00000002\n` service, which sets `v0=25` and resumes at
`0x08804404` without advancing the guest timeline. Each observation receipt
is call-specific and fail-closed: a wrong service endpoint, state drift, code
fingerprint failure, or duplicate attempt cannot preserve reusable authority.

The next route is intentionally split around a dynamically skipped link path.
Implementation 308 compiles `0x08804404..0x08804420` and its terminal
`jalr v0,t1`; implementation 309 resumes normally at
`0x08804428..0x08804448`. Addresses `0x08804420` and `0x08804424` are not
owned. At cycle 60, `pc=0x0880441c`, `next_pc=0x08804428`, owner
`0x08804418`, and `v0=0x08804420`; one interpreter-floor delay retirement
reaches the registered normal target. At cycle 68, the output JAL similarly
leaves one unregistered delay frontier, this time completed with the sealed
boundary installed. Cycle 69 is the third output observation point. Its
ordered service requires both prior services, emits the exact 23-byte
`jalr: non-ra: 08804420\n` line, writes `v0=23`, and resumes at
`0x08804448` without retirement or cycle advance.

The following route repeats the non-`ra` topology with an architectural
ordering dependency. Implementation 310 owns
`0x08804448..0x08804464`; its `jalr v0,t1` stages link
`0x08804464`, then the delay instruction overwrites `v0` with one before
landing normally at `0x0880446c`. The intervening link-path J/NOP pair is
unowned. Implementation 311 owns `0x0880446c..0x0880448c` and reaches the
fourth formatter boundary. A cycle-75 split retains the JALR delay owner and
uses the interpreter floor for the delay; a cycle-83 split does the same for
the output JAL delay with the sealed boundary installed. Cycle 84 is the
fourth exact observation point. Its ordered service requires services one
through three, emits the exact 29-byte
`jalr: non-ra order: 00000001\n` line, writes `v0=29`, and resumes at
`0x0880448c` without retirement or cycle advance.

The fifth route makes JALR source/destination ordering observable.
Implementation 312 owns `0x0880448c..0x088044a8` and ends in
`jalr t0,t0`. The transfer target is the pre-write `t0=0x088044b4`; only
after capturing it may the generated code stage link `0x088044a8` into
`t0`. The link path at `0x088044a8..0x088044b4` is skipped and unowned.
Implementation 313 owns `0x088044b4..0x088044d4`, produces result two, and
reaches the fifth formatter call with an ADDU delay that writes `sp=fp`.
Cycle 90 pins old-target/new-link alias state, cycle 91 reaches the normal
target through one interpreter-floor delay, and cycle 99 is the exact fifth
output observation. Its service requires the prior four services, pins the
fifth format pointer and `a1=2`, emits the exact 28-byte
`jalr: rs/rd match: 00000002\n` line, writes `v0=28`, and resumes
at `0x088044d4` without retirement or cycle advance.

The sixth route gives one address two architectural contexts. Implementation
314 owns `0x088044d4..0x088044e8`; its `JR` executes `0x088044e4` as a
delay slot before returning to the caller at `0x08804664`. Implementation 315
calls `0x088044e4`, and implementation 316 owns
`0x088044e4..0x08804510` as a normal entry. Registry selection must reject
the first frontier as `DelayFrontierMismatch` and admit the second only after
the caller's delay lands normally. The terminal `BLTZAL` reads its signed
source before writing `ra=PC+8` unconditionally, chooses taken target or
fallthrough from that captured value, and executes its non-likely delay on
either route. The corpus takes `0x0880451c`; its delay overwrites `ra=2`.
Implementation 317 owns `0x0880451c..0x0880453c`; the untaken
`0x08804510..0x0880451c` path remains unowned. Cycle 125 is the exact sixth
output observation. After the prior five services, its one-shot service pins
the sixth format and `a1=2`, emits the exact 27-byte
`bltzal: ra order: 00000002\n` line, writes `v0=27`, and resumes at
`0x0880453c` without retirement or cycle advance.

The seventh route adds one deliberately narrow likely-control operation.
Implementation 318 owns `0x0880453c..0x08804554` and terminates in
`BLTZALL`. Generated code cannot begin that instruction through the ordinary
API. Instead, an exact-opcode atomic helper performs the guarded fetch/decode,
derives the signed source, target, and `PC+8` link, commits the link
unconditionally, and returns whether the delay executes. A taken branch
retires to the architectural delay frontier; an untaken branch retires once
while atomically annulling the delay and landing at `PC+8`. Only the taken
path enters the generated delay body. The real route is taken and its delay
overwrites `ra=2`; a synthetic untaken probe verifies that mutated delay
content is not fetched. The untaken `0x08804554..0x08804560` path remains
unowned. Implementation 319 owns `0x08804560..0x08804580` through the
seventh output delay. Cycle 139 is the exact observation; after the prior six
services, the one-shot service pins the seventh format and `a1=2`, emits the
exact 28-byte `bltzall: ra order: 00000002\n` line, writes `v0=28`, and
resumes at `0x08804580` without retirement or cycle advance.

The eighth route returns through implementation 320, whose `JR` delay at
`0x08804590` is deliberately also implementation 322's later normal entry.
Implementation 321's caller delay lands at that normal frontier. ID322 ends
in non-likely `BGEZAL`; generated code reads the old source before staging
the unconditional `PC+8` link, selects the target when the source is signed
nonnegative, and retires the ADDIU delay on both paths. The real route is
taken and the delay overwrites `ra=2`; the untaken
`0x088045bc..0x088045c8` path is unowned. Implementation 323 owns
`0x088045c8..0x088045e8` through the eighth output delay. Cycle 165 is the
exact observation; after the prior seven services, the one-shot authority
pins `v0=0xffffffff`, the eighth format, `a1=2`, and `ra=0x088045e8`, emits
the exact 27-byte `bgezal: ra order: 00000002\n` line, writes `v0=27`, and
resumes at `0x088045e8` without retirement or cycle advance.

The ninth route is implementation 324 at
`0x088045e8..0x08804600`, terminating in `BGEZALL`. The exact-opcode atomic
helper owns the guarded branch fetch, reads the source before writing the
unconditional `PC+8` link, and commits either a taken delay frontier or an
untaken annul directly to `PC+8`. The real nonnegative route executes its
delay and overwrites `ra=2`; the untaken
`0x08804600..0x0880460c` hole remains unowned. Implementation 325 owns the
taken target through the ninth output delay. At cycle 179, after eight prior
services, the one-shot authority pins `v0=0x08820000`, format
`0x0881bbe8`, `a1=2`, and `ra=0x0880462c`, emits the exact 28-byte
`bgezall: ra order: 00000002\n` line, writes `v0=28`, and resumes without a
guest retirement.

The bounded general Main-block pipeline also lowers canonical `LWL` and `LWR`
through one guarded runtime operation each. Each derives the live
instruction's operands and performs the little-endian partial-word load and
merge atomically; generated C supplies only the runtime, PC, expected word,
and exit (and no decoded memory operands). The two differ exactly as the
interpreter does: `LWL` aligns its access down to the containing word, takes
`byte_offset + 1` bytes, and merges them into the high bytes of the
destination; `LWR` accesses the unaligned effective address itself, takes
`4 - byte_offset` bytes, and merges them into the low bytes. Both perform the
authoritative access when the destination is `zero` and retire without writing
GPR zero. An `LWR` span always ends on the containing word boundary, so it
never crosses a page.

`SWL` and `SWR` are lowered the same way, through one shared guarded
operation parameterised only by which of the two opcodes it accepts. Each
derives the base, source, signed displacement, access address, access size,
and shifted source value from the validated live word and CPU state, and
matches the interpreter exactly: `SWL` aligns the access down to the
containing word, transfers `byte_offset + 1` bytes, and supplies the high
bytes of the source; `SWR` accesses the unaligned effective address itself,
transfers `4 - byte_offset` bytes, and supplies the low bytes. The shifted
source is passed unmasked and the transfer width discards the bytes above it,
exactly as the interpreter does. The source is read before any transfer is
staged, so `rs == rt` uses the pre-instruction source.

Staging those transfers required a second store-width contract rather than a
fourth caller of the existing one. `psprecomp_compiled_store` keeps the
architectural aligned-scalar contract: exactly 1, 2, or 4 bytes, naturally
aligned, raising the misaligned-store address error otherwise. The internal
exact-partial contract additionally admits the 3-byte width that `SWL` at
`byte_offset == 2` and `SWR` at `byte_offset == 1` derive, and imposes no
natural alignment, because a partial transfer whose width is derived from the
effective address has no natural alignment to violate. Both contracts share
one staging body, so lease acquisition, classification, captured-fetch
release, and retire-time commit are identical for every store. The
cached-store-lease path needed no change: it reports `Unsupported` for a
3-byte or unaligned request and the staged transfer falls through to the
authoritative generic store, which is byte-granular.

`LWC1` and `SWC1` are the two COP1 memory rows the compiled tier admits, and
they extend the exact memory set without extending the ABI. Each derives the
base register, the COP1 register, the sign-extended displacement, and the
effective address from the validated live word; generated code supplies only
fetch identity and never observes or supplies a floating-point value. Words
transfer uninterpreted, so signed zero and NaN payloads survive exactly.
`Status.CU1` is checked before any address or transfer effect, matching the
interpreter's ordering. A disabled COP1 returns the terminal
`COPROCESSOR_UNUSABLE` exit carrying the coprocessor number as the `Cause.CE`
value the guest exception will report, and leaves the FPR, memory, and
address computation unobserved: entering the guest CoprocessorUnusable
exception is the interpreter's path, which owns that entry, and the compiled
tier declines rather than inventing one. That exit is deliberately distinct
from `UNSUPPORTED_INSTRUCTION`, which means generated code invoked the wrong
exact helper and is a protocol defect rather than an ordinary architectural
state. That exit relinquishes the captured fetch and reaches the dispatcher
as an ordinary terminal `CompiledExit`. Making it captured-fetch replayable
instead — so the interpreter enters the guest exception precisely, as it
already does for pre-memory misaligned scalar accesses — is a live option
and structurally justified, because CU1 is checked before any effect. It is
recorded rather than taken: `consume_captured_fetch_exit` attests every
admitted reason individually, so adding one means designing its attestation
clause, not extending a list. Both rows are naturally aligned scalar words held to the
aligned-scalar contract, not the exact-partial one, so a misaligned effective
address is an address error that leaves the FPR or memory unchanged.
Destinations stage in a COP1-specific pending set because FPR 0 is an
ordinary architectural register with no hardwired-zero exemption.

The COP1 transport rows — `MFC1`, `MTC1`, `MOV.S`, the pinned `CFC1` control
reads from FCR0, FCR25, FCR26, FCR27, FCR28, and FCR31, and `CTC1` to FCR0 —
are admitted as one guarded operation,
`psprecomp_compiled_execute_main_cop1_transport`, which decodes the row and
every register index from the validated live word. They confirmed the
prediction that no ABI extension is needed: each is a register-to-register move
of an uninterpreted 32-bit word between files the runtime already owns, so no
floating-point value crosses the ABI here either. `Status.CU1` is checked
before any register is read or staged, returning the same terminal
`COPROCESSOR_UNUSABLE` exit with `Cause.CE` 1 when clear. Because no transport
row has a memory effect, they are ordinary non-memory safe delays alongside
`MFIC` and `MTIC` rather than needing the exact-memory delay carve-out, and the
captured fetch is relinquished by the shared retirement path rather than early.
`GPR 0` is never staged while `FPR 0` is staged like any other register, which
is exactly why the two files carry separate pending masks. `CTC1` to FCR0
retires with no architectural effect, matching the read-only implementation
register; `CFC1` from FCR0 yields the pinned implementation word.

The `SYSCALL`/`BREAK` exception terminal enters the guest exception inline, and
reaching it requires an explicit dedicated-ABI declaration. An exception-class
instruction must not retire through an ordinary linear or delayed-transfer
shape, so the generic control gate in `begin_instruction_impl` refuses any
control class that is neither linear nor delayed — which `kException` is. Only
the dedicated exception operation, which performs the architectural entry
itself, may begin one, and it says so explicitly rather than the gate having to
infer intent. This mirrors the barrier terminal's declaration.

That declaration was missing until it was tested. The operation passed the
generic value, so the gate refused every `SYSCALL` and `BREAK` it was emitted
for and the operation was unreachable: any compiled block ending in an exception
terminal would have failed at runtime with `UNSUPPORTED_INSTRUCTION`, and the
census counted such roots as planned. It survived because the operation had no
executable coverage at all — the only references asserted that generated C
*contained* the call, never that the call worked. The lesson is recorded here
deliberately: emission coverage is not execution coverage, and a guarded
operation with only text-level assertions should be treated as unverified.
Both terminals are now differentially tested against the interpreter, standalone
and from within a delay slot, where `EPC` must report the owning branch and
`Cause.BD` must be set.

The trapping arithmetic pair `ADD` and `SUB` is admitted through a third
response to an architectural trap, distinct from both the ones above. `SYSCALL`
and `BREAK` **enter** the guest exception inline, because they have dedicated
bindings. A disabled coprocessor **declines terminally** and leaves entry to the
interpreter without a replay. Trapping overflow instead **declines and is
replayed**: the guarded operation computes the overflow, stages nothing, and
returns `ARITHMETIC_OVERFLOW` with the captured fetch retained, and the
dispatcher hands the instruction to `consume_captured_fetch_exit`, which
re-executes it through the interpreter so the architectural entry happens
exactly once and in one place. `detail` and `address` are both zero: unlike the
memory faults sharing that replay path, a trapping ALU overflow has neither a
fault kind nor a faulting address. Where no captured fetch exists there is
nothing to replay through, so the same overflow degrades to a plain terminal
exit that retires nothing.

Admitting a new replayable reason means designing its attestation clause, which
is what the note further down predicted. The clause added here does not trust
the exit record: it requires `detail` and `address` to be exactly zero and then
**re-derives the overflow from first principles**, decoding the attested live
word and recomputing the signed-overflow predicate against the current register
file. A compiled defect that declined a non-overflowing `ADD` or `SUB` cannot
route it into the interpreter's exception path, because the replay simply
refuses. A refused replay leaves the captured fetch outstanding, so the runtime
is not quiescent and the dispatcher escalates to a protocol violation rather
than an ordinary terminal exit — tampering is treated as a defect, not a
fallback. Mutation testing confirms the re-derivation is defence in depth rather
than the sole barrier: with the attested-reason check already in place, no
externally reachable input was found that the re-derivation alone rejects.
The overflow predicate is necessarily duplicated across the boundary — the
operation must decide whether to decline and the attestation must independently
confirm it — but only the predicate, never the exception entry.

The COP0 control reads — `MFC0` from Status, Cause, EPC, EBase, and ErrorEPC —
are admitted as one guarded operation. They are guarded rather than inlined
because the value is runtime-owned COP0 state and the access is privilege
gated. `Status.CU0` restricts User execution only: kernel code reaches the
control bank regardless, so privilege is decided before the bit is consulted,
and a helper that tested only the bit would wrongly refuse kernel reads while
one that tested only privilege would wrongly admit User reads. A refused read
takes the same terminal `COPROCESSOR_UNUSABLE` exit as the COP1 rows, carrying
detail 0 as the `Cause.CE` value. An indeterminate privilege — a KSU encoding
that is neither Kernel nor User — is never guessed in either direction; the
guarantee is stronger than this operation refusing it, because the compiled tier
declines to enter a block at all in that state, so the operation's own check is
defense in depth. `GPR 0` is never written.

The `MTC0` writes to EPC and ErrorEPC are executable in the ISA and share the
interpreter's case with those reads, but they are **not** admitted. Staging a
COP0 write so that it retires atomically with the instruction needs a
pending-COP0 path this runtime does not have, which is new machinery rather than
a transcription of the read contract. `ROTR` and `WSBW` are admitted in the same
tranche as ordinary inline arithmetic, with the one subtlety that a `ROTR` by
zero lowers to the identity because the general complement would be a shift by
32, undefined in C rather than merely a different value.

`SYNC` is admitted as a third terminal class, the barrier terminal, distinct
from both control terminals and the `SYSCALL`/`BREAK` exception terminals. It
ends the block as its final instruction with no architectural delay slot, and it
is a terminal for a structural reason rather than an architectural one: its
memory-ordering barrier revokes the block's own compiled dispatch authority, so
no instruction after it could retire under that authority. Making it a terminal
states that stop in the grammar instead of letting execution stop implicitly
part-way through an emitted block.

Its guarded operation is the block epilogue, not a step before one, and
generated code returns that call's result directly with no trailing
`psprecomp_compiled_leave` — `leave` revalidates the dispatch authority the
barrier has just surrendered and would reject the close as a runtime barrier.
For the same reason the operation retires `SYNC` inline rather than through the
shared commit path, whose `require_active` performs that same revalidation; this
mirrors the exception terminal, which hand-rolls retirement for its own reasons.
The barrier is fired **before** retirement so that a barrier the memory model
rejects retires nothing, matching the interpreter, which faults without
advancing. The captured fetch is relinquished before the barrier, because the
ticket is held under the authority the barrier revokes. Since `SYNC` has no
register or memory effect and the barrier is a host-side coherence action rather
than guest state, nothing guest-visible occurs between the two, and the exit
reports the ordinary pc+4 fallthrough as the resume point.

`SYNC` is not a safe delay in any position, and it remains refused through every
path other than the dedicated barrier operation: the generic begin path gates it
on an explicit dedicated-ABI declaration, so it cannot retire without the
barrier-aware epilogue.

The scalar-COP1 compiled-lowering tranche admits every executable scalar-COP1
row into the general Main block grammar. The `C` emitter's
`cop1_transport_row()` membership list and the guarded
`psprecomp_compiled_execute_main_cop1_transport` helper's admitted list were
extended in lockstep to cover `ABS.S`/`NEG.S`, all sixteen `C.cond.S`
predicates, `TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S`/`CVT.W.S`/`CVT.S.W`,
`ADD.S`/`SUB.S`/`MUL.S`/`DIV.S`/`SQRT.S`, and `CTC1`-to-FCR31. No ABI
extension was needed: every operand derives from the validated live word and
`CpuState` (the FPR file and `fcr31`), so no value crosses the compiled
boundary, exactly like the transports. Scalar results reuse the interpreter's
measured `fpu_math.hpp` helpers and transcribed rounding/saturation tables, so
compiled and interpreted results are identical by construction. A scalar row
whose operand class is corpus-unrepresented declines instead of retiring:
nothing is staged, the captured fetch is retained, and the exit reports
`UNSUPPORTED_INSTRUCTION`, so the dispatcher replays the equal word through the
interpreter onto its identical fail-closed fault -- the same decline contract
as trapping `ADD`/`SUB`. The declining classes are NaN unary operands
(`HW-FPU-002`), the per-op arithmetic gates (`HW-FPU-002`), an
overflow-producing result value (`HW-FPU-003`), and a `CTC1`-to-FCR31 write
arming an exception-enable bit (`HW-FPU-001`). Readiness stays an ISA-table
fact: the shared execution gate still refuses every recognition-only row
before any membership list is consulted.

Measured against the full Flash0 corpus, blocked roots fell **168 to 115** and
planned roots rose 12,783 to 12,836 with zero unattributed at both
measurements. The previously attributed scalar-COP1 first-blocker groups
(`CLT.S` 27, `CVT.S.W` 21, `MUL.S` 20, `CLE.S` 12, `C.EQ.S` 6,
`ADD.S`/`DIV.S`/`SUB.S` 4 each, `NEG.S` 2, `CTC1`-to-FCR31 2) all cleared;
53 roots advanced past their floating-point blocker and now stop at the next
gate. The re-measured attribution is `cfc0` 46, `bc1t` 27, `bc1f` 18, `cache`
7, delay-slot `break` 6, `bc1fl` 4, window-exhausted 2, and one each of an
undecoded lowio word (`0x4003b000`), `ctc0`, `mfc0_count`, `mtc0_status`, and
delay-slot `sync`. The dominant remaining actionable class is therefore the
executable `BC1F/T/FL/TL` branch family at 49 roots: being branches, they need
the terminal/delay and likely-annul machinery rather than this transport shape.
The hardware-queued `cfc0`/`cache` groups stay gated on `HW-COP0CTL-001`/
`HW-CACHE-001`.

The COP1-branch terminal tranche then admits all four executable `BC1F/T/FL/
TL` forms into the general Main block grammar. `BC1F` and `BC1T` are non-
likely terminals lowering through the guarded
`psprecomp_compiled_execute_main_control` operation; `BC1FL` and `BC1TL`
lower through the guarded `psprecomp_compiled_execute_main_likely_branch`
operation with the same atomic taken-delay/annulled-delay contract as
`BEQL`/`BNEL`. Both operations derive the condition from FCC0 (`fcr31`
bit 23) with the word's tf bit selecting taken polarity and the signed
16-bit offset from the live word; generated C supplies no condition or
target claim. `Status.CU1` gates every form before any condition read or
control effect, returning the distinct terminal coprocessor-unusable exit so
the guest exception entry stays in the interpreter. Discovery classifies
their static successors like the integer branches — `BranchTaken` plus
`BranchFallthrough` for the non-likely pair, `LikelyBranchTaken` plus
`LikelyBranchAnnulFallthrough` for the likely pair.

Measured against the same corpus, blocked roots fell **115 to 66** and planned
roots rose 12,836 to 12,885 with zero unattributed at both measurements. All
49 BC1-attributed roots cleared without exposing a new first-blocker class:
the entire remainder is now hardware-queued (`cfc0` 46 under
`HW-COP0CTL-001`, `cache` 7 under `HW-CACHE-001`, plus one each of `ctc0`,
`mfc0_count`, and `mtc0_status`) or a block-shape/window decision already
parked in `PLAN.md` section 8 (delay-slot `break` 6, delay-slot `sync` 1,
window-exhausted 2), plus one undecoded lowio word (`0x4003b000`). No plain
instruction-lowering admission remains on this frontier.

The COP0 control-bank tranche admits the two software-pinned rows. CFC0/CTC0
promote to executable with one firmware-pinned executed index: control 13 is
uOFW's `COP0_CTRL_IS_INTERRUPT`, which the kernel itself maintains as an
interrupt-context counter (IntrManInit zeroes it; the interrupt vector
read-modify-writes it around dispatch; `sceKernelIsIntrContext` returns it
verbatim), so it is a plain read/write latch stored in
`CpuState::cop0.interrupt_context` with no hardware side effects, while every
other index faults closed in the interpreter and stays rejected by the emitter
grammar so census attribution keeps pointing at HW-COP0CTL-001. The new exact
MFC0-from-register-22 row returns CPU ID (0 = Main, 1 = Media Engine) from
uOFW's `COP0_STATE_CPUID`, corroborated by pspsdk's `0x4000B000` plain-module
check. Both directions lower through one guarded
`psprecomp_compiled_execute_main_cop0_control` call behind the CU0 User gate,
with the CTC0 write staged like HI/LO for all-or-nothing retirement.
Measured against the same corpus, blocked roots fell **66 to 20** and planned
roots rose 12,885 to 12,931 with zero unattributed; threadman.prx plans all
169 catalog roots with 104 full closures. The remainder is exactly the
non-lowering population: hardware-gated rows (`cache` 7 under HW-CACHE-001,
one non-13 `cfc0` and one non-13 `ctc0` word plus broad `mtc0_status`
contexts/`mfc0_count` under HW-COP0CTL-001/HW-CP0-001/HW-TIME-001) and the
parked PLAN section-8
block-shape decisions (delay-slot `break` 6, delay-slot `sync` 1, window-
exhausted 2).

The CP0 Status reboot-mask tranche promotes `MTC0 Status` to executable ISA
metadata but only the interpreter owns its runtime semantics. The admitted
write is `Status := old & 0xffbffff9` on the Main core with raw KSU=0
before/after, no delay slot, no live LL reservation, and no pending `Cause.IP`
bits. It updates `pending_exception` from the resulting `EXL|ERL` bits and
sets a local readback-hazard marker only when the Status value changes, so
later `MFC0 Status` reads remain fail-closed while the marker is set until
Allegrex's CP0 hazard clear path is qualified. See
`docs/CP0_STATUS.md`; `HW-CP0-001` remains open for every broader Status write.

The block-shape tranche then resolves the parked section-8 decisions.
SYSCALL/BREAK become legal branch delay slots: the exception enters with EPC
at the owning branch and Cause.BD set -- semantics the interpreter and the
dedicated exception operation already derive from the live frontier, so only
the grammar shape was missing -- and under a likely branch the exception sits
inside the taken-delay guard like any other delay body. SYNC remains refused
as a delay by design: a barrier that revokes dispatch authority while a
transfer is still pending is an unspecified contract. The general Main block
bound moves from 128 to 256 instructions across all seven literal copies,
with the emitter and planner bounds moving together. threadman closures rise
to 105; blocked roots fall **14 to 13** -- planned 12,938, zero unattributed
-- clearing exactly the one real window-exhausted root the earlier
measurement predicted (its terminal sits nine words past 128); the surviving
`<window-exhausted>` entry is the ~17k-zero-word placeholder body no bound
reaches. Every remaining blocked root is hardware-gated or refused by
recorded design: this census frontier holds no further instruction-lowering
or block-shape admission.

Implementation 326 executes the nested epilogue through a `JR` delay at
`0x0880463c`; that word is also the initial implementation-301 entry and is
selected by coherent PC/delay context. Implementation 327 executes the main
epilogue at `0x08804674..0x08804690`. Its final `JR` and NOP delay land at the
aligned `0x0badf00c` return sentinel on cycle 191 with `v0=0`, the original
stack pointer, and sentinel `ra`. The closed dynamic fixture uses ten
coalesced spans and twenty-seven entry records.


## Reference CACHE18 cached-alias selection

The explicit `main-cache18-cached-alias-v2` selection extends the existing
retain-selected-line operation to cached KU0/K0 MainRAM through the shared
physical map, under Main kernel/Config480/noLL/pinned-geometry guards. This is
a source-backed alias model; measured K0-only selection and scalar/DMA mapping
stay fixed. Retained bytes/backing/writeback and rejected-region knownness remain
unchanged. See [bounded evidence](PSPLLR_XMB_CACHE18_ALIAS_RESULTS.md); hardware
KU0 behavior and full consumer/family qualification remain open.
