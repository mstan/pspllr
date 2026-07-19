# Execution model

PSPrecomp executes Allegrex code as PC-keyed basic blocks. Static and runtime
native code are optimizations over the interpreter floor, not alternate machine
definitions. Decoder, interpreter, validator, and C emitter consume one decoded
instruction representation selected by main or ME CPU profile.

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

The M0 executable slice currently binds 115 instructions to the shared decoded
operand representation: non-trapping scalar shifts, rotates, conditional
moves, leading-bit counts, logical operations, comparisons, min/max,
immediates, HI/LO transfers, signed and unsigned multiply/divide/accumulate,
byte, halfword, and word loads/stores, and direct/register control flow
including the regular and likely integer branch families. Byte and halfword
loads preserve Allegrex sign/zero extension; halfword alignment faults before
effects, and byte and halfword stores use the same functional D-cache path as
word stores. Hardware-derived `LWL/LWR/SWL/SWR` merges cover every address low
bit without imposing aligned-word faults. Hardware-derived bitfield
extraction/insertion, sign extension, bit reversal, and byte swaps cover the
SPECIAL3 scalar family. Architecturally UNPREDICTABLE EXT/INS bit ranges use a
provisional fail-closed policy before register effects; this is not claimed as
hardware Reserved-Instruction behavior. The multiply/divide unit uses
explicit modulo-2^64 arithmetic. Its divide-by-zero and signed-overflow bit
patterns are
a provisional PPSSPP-compatible policy, implemented without host undefined
behavior; hardware evidence for those exceptional inputs remains open. The
same provisional boundary is recorded for signed `DIV(1,-1)`: ordinary
remainder semantics and both independent emulators produce `HI=0`, while the
current `cpu_alu.expected` corpus records `HI=0xffffffff`. A focused hardware
probe must resolve that conflict. It models delay-slot/link and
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
Consumers and VFPU control moves remain fail-closed so they cannot read, apply,
or consume this state early. Interrupt-control
privilege/alias/latency and partial-quad fault commit remain required
before either family can become executable.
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
acknowledgement clears them. Source-to-IP
routing, device priority/acknowledgement, and `MFIC/MTIC` state remain outside
this generic CPU boundary.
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
the final separator LF. The independent `cpu_branch.prx` test-main runs 191
instructions/cycles and its nine pinned lowercase-hex calls match the 239-byte
oracle exactly. Neither resolved closure reaches an import or instruction
fault. These are direct, harness-assisted reachability lanes without CRT or
kernel execution, so they do not close M0.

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
generated block.
