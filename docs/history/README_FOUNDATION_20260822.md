# Historical foundation progress through 2026-08-22

Archived on 2026-09-05. This file is historical evidence, not current status.

# PSPrecomp

PSPrecomp is a game-agnostic PSP static recompilation framework: Allegrex guest
code is decoded and emitted as C, then linked to a faithful low-level PSP
runtime. The baseline runs the user's real PSP 6.61 firmware for the PSP-1000;
it does not replace the kernel with per-service host calls.
The user also has a PSP-1000 running 6.60 ME-1.6 connected through PSPLink
3.2.1. Transport readiness is captured; semantic results remain barred until
a reviewed metadata payload pins the remaining profile fields. This device
does not silently stand in for 6.61 firmware-specific boot traces. It is not a
global blocker: unresolved hardware questions, software-only fallbacks, and
the exact ask-again trigger are tracked in `docs/HARDWARE_ORACLE.md`.

The current implementation begins with P0, the cache-coherency crucible, and
the M0 executable machine specification. `PLAN.md` is the plan of record.
`CLAUDE.md`, `PRINCIPLES.md`, and `DEBUG.md` define repository and investigation
rules.

## Build and verify on Windows

```powershell
.\build.ps1
```

The script selects one native MinGW CMake/CTest/Ninja installation, stops on the
first failing command, and treats an empty CTest inventory as an error. Override
the CMake executable with `-CMakePath` or `PSPRECOMP_CMAKE` only when all three
native tools live together.

The current scaffold defaults to `PSPRECOMP_FOUNDATION_ONLY=ON`: the complete
runtime and recompiler report `NOT_PRESENT` honestly while policy,
documentation, P0, and the partial M0 executable-specification components
build. Set `PSPRECOMP_BUILD_M0_SPEC=OFF` only for a deliberately reduced policy
or P0 build. Once the required full targets exist, `.\build.ps1 -Full` requires
`psprecomp-fw`, `psprecomp-game`, and `psp-runtime` and fails if any is absent.

The M0 components currently include the locked profile and address map, a
partial declarative Allegrex table whose uncovered selectors are marked
`incomplete`, a pre-kernel PRX/corpus input boundary, and an initial
shared-decoder interpreter/event scheduler. One hundred twenty-one scalar, HI/LO,
multiply/divide, control-flow, scalar-memory, raw COP1/VFPU transport,
VFPU prefix-producer, strict CP0/ERET, `SYSCALL`, `BREAK`, and bounded
Main-kernel `MFIC`/`MTIC` rows have explicit generated execution bindings; every
other row still fails closed at the execution gate. The runtime Main-RAM
corpus census classified 351,614 of 352,896 words as executable before the
interrupt-control promotion; raw `MFC1`/`MTC1` and
`LWC1`/`SWC1` transport moved 1,229 words from unknown to executable and left
2,473 unknown, then correcting the hardware-proven `SEB` low bit moved 105
more and left 2,368 unknown. Main-only raw `MFV`/`MTV`, `LVS`/`SVS`, and
aligned transactional `LVQ`/`SVQ` then moved 674 words and left 1,694 unknown.
The distinct four-word `VWB.Q` family is recognized but remains unimplemented,
leaving 1,690 unknown and four recognized-unimplemented words.
Raw `MOV.S` copies add 292 executable words without host floating-point
semantics, leaving 1,398 unknown and the same four gated `VWB.Q` words.
Hardware-pinned FCR reads, ignored FCR0 writes, and `BC1F/T/FL/TL` move 52
more words to executable and leave 1,346 unknown. `CTC1 FCR31` remains
non-executable until floating-point exception code 15 and write-before-trap
ordering exist.
Strict decoding now classifies its five words, 42 boot-critical `MFIC/MTIC`
words, and 364 partial-quad VFPU words as recognized-unimplemented. The totals
therefore leave 415 explicitly gated. Exact `VPFXS`/`VPFXT`/`VPFXD`
producers move another 68 words into executable raw pending-prefix state,
leaving 351,614 executable and 867 unknown; no blocked family is counted as
runnable. Prefix consumers remain fail-closed until apply/consume semantics
land.
A recognition-only VFPU breadth pass classifies the remaining 554
operator/immediate words and 17 control-move words without attaching semantics.
An exact scalar-COP1 pass then classifies the final 296 words: the observed
single-precision arithmetic, unary, conversion, and FCC0 comparison forms are
shared by Main and ME but remain recognition-only pending FCSR and exception
semantics. That decoder breadth pass produced 351,614 executable, 1,282
recognized-unimplemented, and zero unknown. `HW-IRQ-002` subsequently promoted
the exact 42 Main-RAM-corpus `MFIC/MTIC rd=0` words for Main-core kernel
execution and MTIC values 0/1. Hardware-derived row/column results now also
promote word-aligned `LVL.Q`/`LVR.Q`/`SVL.Q`/`SVR.Q` through an atomic masked
quad-memory capability. Byte-misalignment, rejected memory transactions, and
unproven fault commit remain fail-closed. The current totals are 352,020
executable, 876 recognized-unimplemented, and zero unknown. Reset, user-mode,
ME, and non-boolean MTIC cases still fail closed before effects.
Shared Main/ME `ADD`, `ADDI`, and `SUB` now use unsigned host arithmetic plus
explicit signed-overflow tests and enter guest ExcCode 12 before the
destination write. This promotes 98,547 locked-firmware words from
metadata-only to executable. Exact zero-stype `SYNC` now performs one
runtime ordering barrier before retirement and promotes another 1,027 words.
The generic compiled begin/retire ABI rejects it until a dedicated barrier
operation exists; captured dispatcher fallback retains interpreter semantics.
The broader firmware census was therefore 6,883,910 executable and 61,299
metadata-only before `HW-IRQ-002`; its 44 MFIC and 174 MTIC words now raise
the executable total to 6,884,128 and reduce recognized-unimplemented to
171,625. Partial-quad promotion moves another 27,862 firmware words, yielding
6,911,990 executable and 143,763 recognized-unimplemented. The metadata
remainder was then exactly
16,639 `CACHE` plus 22,101 `LL` and 22,559 `SC` candidates, which stayed gated
on `HW-CACHE-001` selector behavior and `HW-CPU-002` reservation invalidation.
Two reviewed `HW-CPU-002-LLSC-001`/`-002` hardware runs resolved the
same-agent `LL`/`SC` reservation case in aligned module-owned user RAM, so
`LL` computes and faults exactly like `LW` before arming the reservation and
`SC` consumes it without an intervening ordinary same-agent store
unconditionally clearing it. This promotes all 22,101 `LL` and 22,559 `SC`
words, yielding 6,956,650 executable and 143,763 recognized-unimplemented.
The former 16,639-`CACHE` metadata remainder now has only an executable
fail-closed ordering binding: a decoded `CACHE` takes exactly one
cache-operation barrier and then faults unimplemented without retirement.
This changes census readiness, not CACHE semantics: no selector, cache-state,
or cross-agent visibility action is identified, and those 16,639 words remain
HW-gated on `HW-CACHE-001`/`HW-CACHE-002`, the same gate that keeps
cross-agent `LL`/`SC` invalidation out of scope.
`ABS.S`/`NEG.S` are then promoted out of the recognition-only scalar-COP1
tranche as pure sign-bit bit-ops on the raw FPR word (`fpu.expected`:
`abs(-inf) == inf`; `neg(0.0) == -0.000000`; `neg(-inf) == inf`), sharing
`MOV.S`'s CU1 gate and Main/ME profile. NaN operands are corpus-unrepresented
(`fpu.c`'s `isOperandOkay` skips NaN for every unary op, and its comment says
NaN "just crash[es]" on hardware) and fail closed as `UnimplementedInstruction`
(`HW-FPU-002`). This promotes 514 firmware words, yielding 6,957,164 executable
and 143,249 recognized-unimplemented; metadata-only and unknown are unchanged.
The 16 `C.cond.S` compares (functions `0x30`-`0x3F`) are then promoted as the
second scalar-COP1 slice, `cop1_compare_v1`: each predicate writes only `FCC0`
(`fcr31` bit 23) from a bit-exact sign/magnitude integer ordering of the raw
FPR words, with the full 16-predicate truth table transcribed row-for-row
from `fpu.expected`'s `testCompare` matrix. Unlike `ABS.S`/`NEG.S`, NaN
operands are corpus-represented for compares, so there is no NaN gate. This
promotes 2,811 firmware words, yielding 6,959,975 executable and 140,438
recognized-unimplemented; metadata-only and unknown are unchanged.
`TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S`/`CVT.W.S`/`CVT.S.W` are then promoted as
the third scalar-COP1 slice, `cop1_convert_v1`: bit-exact W.S/S.W conversion
between a raw single-precision word and a raw signed-32-bit integer word,
transcribed row-for-row from `fpu.expected`'s `testConvert` corpus (NaN and
`+infinity` saturate to `2147483647`, `-infinity` saturates to
`-2147483648`); `TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S` apply a fixed rounding
rule, and `CVT.W.S` alone reads its rounding mode from `fcr31` bits 1..0.
`CVT.S.W` is spec transcription from the MIPS IV `CVT.fmt` description rather
than a corpus measurement. None of the five rows writes any `fcr31` bit. This
promotes 5,362 firmware words, yielding 6,965,337 executable and 135,076
recognized-unimplemented; metadata-only and unknown are unchanged.
`ADD.S`/`SUB.S`/`MUL.S`/`DIV.S`/`SQRT.S` (functions `0x00`-`0x04`) are then
promoted as the fourth and final scalar-COP1 slice, `cop1_arith_v1`, closing
the scalar-arithmetic plan: every scalar COP1 row except `CTC1`-to-FCR31 is
now executable. Each op is bit-exact IEEE-754 single arithmetic (raw
mantissa/exponent bit manipulation, never a host float), diffed byte-for-byte
against all 1,626 rows of `fpu.expected`'s `add.s`/`sub.s`/`mul.s`/`div.s`/
`sqrt.s` cross-product (including the rounding-mode and flush-to-zero
sections) via an offline standalone harness before any production wiring.
Every corpus-unrepresented operand class (NaN for all five; both-infinite for
add/sub; `0*inf` for mul; divisor-zero or `inf/inf` for div; non-positive for
sqrt) fails closed as `UnimplementedInstruction`, plus a new fail-closed class
for an overflowing result exponent (`HW-FPU-003`) the corpus's largest
operand magnitude never drives. Every op is RM-aware from `fcr31` bits 1..0,
the same mechanism `CVT.W.S` already reads; none writes any `fcr31` bit. This
promotes 18,222 firmware words, yielding 6,983,559 executable and 116,854
recognized-unimplemented; metadata-only and unknown are unchanged.
`CTC1`-to-FCR31 (`cop1_control_v1`) is then promoted as a fifth scalar-COP1
slice, and a PARTIAL admission: it executes the corpus-proven write mask
transcribed row-for-row from `fcr.expected`'s `updatefcr31` sequence (RM
bits `1..0`, flags `6..2`, the exception-enable field `11..7`, cause
`16..12`, `FCC0` bit `23`, and `FS` bit `24` all propagate exactly as
written; every other bit reads back as zero) as a full-register overwrite,
but any write that would leave an exception-enable bit nonzero fails closed
as `UnimplementedInstruction` instead of executing, because no `fcr.c` row
ever arms an enable bit and then triggers the corresponding floating-point
exception -- the write-before-floating-point-exception path stays
corpus-unrepresented (`HW-FPU-001`). This promotes 15 firmware words,
yielding 6,983,574 executable and 116,839 recognized-unimplemented. The later
fail-closed CACHE ordering binding reattributes 16,639 words to executable
readiness, yielding current locked-firmware totals of 7,000,213 executable,
zero metadata-only, and 116,839 recognized-unimplemented; no CACHE word
retires or claims selector semantics.
The general Main block grammar then admits every executable scalar-COP1 row —
`ABS.S`/`NEG.S`, all sixteen `C.cond.S` predicates,
`TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S`/`CVT.W.S`/`CVT.S.W`,
`ADD.S`/`SUB.S`/`MUL.S`/`DIV.S`/`SQRT.S`, and `CTC1`-to-FCR31 — through the
same guarded transport call, with all operands derived from the live word and
runtime-owned state and corpus-unrepresented operand classes declining to
captured-fetch interpreter replay (`HW-FPU-001`/`002`/`003`). The four
executable COP1 branches `BC1F`/`BC1T`/`BC1FL`/`BC1TL` then join the grammar
as terminals through the guarded control and likely-branch operations, gated
on `Status.CU1`. The COP0 control bank then admits its two software-pinned
rows: CFC0/CTC0 execute control index 13 (firmware's interrupt-context latch,
all other indices failing closed) and MFC0-from-22 returns the CPU ID.
SYSCALL/BREAK become legal branch delay slots (EPC at the owning branch,
Cause.BD set; SYNC stays refused as a delay by design), and the block bound
moves to 256 instructions. Blocked firmware roots fall 168 to 13 with zero
unattributed; every remaining root is hardware-queued or a zero-word
placeholder, so this census frontier holds no further admission without new
hardware evidence.
The scheduler now admits generic MIPS interrupt exceptions as a distinct
zero-cost boundary: due events settle first, Cause.IP is gated by
Status.IE/EXL/ERL/IM, and eligible Main/ME cores enter ExcCode 0 in stable
order without consuming an instruction or guest cycle. On Main-core kernel
process entry, the hardware-reviewed rd=0 interrupt-control latch starts at 1;
MTIC 0/1 changes it immediately, MFIC returns the exact 0/1 state, and the
latch gates generic interrupt admission. PSP INTC routing/acknowledgement,
reset and user-mode behavior, ME behavior, non-boolean MTIC, and pending-IRQ
ordering remain deliberately unmodeled.
Status.KSU is now the sole privilege authority: EXL/ERL force effective kernel
mode while preserving the base KSU for return, and unsupported encodings reject
before fetch, scheduling, memory, or cache effects. Exact shared Main/ME CP0
rows read Status, Cause, EPC, PSP EBase, and ErrorEPC, write only EPC/ErrorEPC,
and execute full ERL-priority `ERET`. Count and PSP-specific Status/Cause/EBase
write masks remain execution-gated. Exact Main-core `CFC0/CTC0` encodings now
recognize all 32 control indices as non-executable. Locked 6.61 firmware plus
uOFW establish the family and its bulk context save/restore use, but not reset
values or special-register semantics; ME remains profile-gated. The 14-PRX
census contains neither form, so the burndown totals do not change.
The six
byte/halfword memory bindings moved exactly 10,803 words out of metadata-only
status, and the four hardware-oracled unaligned word merges moved another 88.
The SPECIAL3 bitfield and
scalar-transform bindings moved 777, and breakpoint-exception binding moved the
final 977 `BREAK` instances. No decoded word remains metadata-only. `SYSCALL`
has no words in this exact 14-PRX census, so its guest COP0 exception binding
did not affect those totals.
The PRX loader now accepts canonical sectionless firmware ELFs and explicitly
selected ordinary-loadcore or early-reboot `PT_PRX_RELOC2`, including signed
compressed offsets and unaligned destinations. Its optional locked-dump gate
relocates all 288 6.61 firmware PRXs and preserves the 44 no-entry sentinels.
Independent decoders pin SysMem's 2,952 and LoadCore's 1,341 reboot
relocations, exact relocated hashes at caller-selected bases, and module-info
inventories. Across all images the loader inventories 753 export libraries
(15,072 functions and 866 variables) plus 2,868 import libraries (26,590
functions and 526 variables). The guest-only function linker applies
LoadCore-compatible name/version/NOLINK/privilege selection and direct,
syscall, missing-NID, and weak-unresolved stub shapes without a host NID
service table. A stateful 4096-slot guest table now reproduces LoadCore's
Count-derived padding and rotation, first-fit allocation, target masking and
link-time unmasking, and non-clearing coalesced release. Typed reboot `a3` and
Count inputs derive the exact boot seed with 32-bit wrap; a live Count-source
path performs both later reads in firmware order, including on zero-function
and no-fit requests. Allocation handles are generation-safe and bound to the
exact ordered resident targets before any guest mutation. The resident registry
now owns stable normalized export copies,
uses LoadCore's exact signed-byte 128-bucket hash and head insertion, applies
existing-WEAK version rules, and releases registry-owned syscall reservations
through generation-tagged handles. Durable function clients now retain exact
guest import-table identities and importer ownership, attach to resident-local
chains, queue accepted weak misses, retry on matching registration, migrate
from upgraded weak providers, explicitly unlink to `JR RA; NOP`, and reproduce
weak-first partial release without older-provider fallback. The modeled
upgrade failure order can intentionally leave detached clients orphaned, as in
LoadCore. An owned nonthrowing sink now emits LoadCore's exact all, data-all,
range, and data-range callback families for each function-client lifecycle
path, including no callback on explicit unlink. Connecting those semantic calls
to runtime cache/translation state is now implemented by a pre-execution
installation context: attached PRXs relinquish their segment vectors, linker
writes enter the main CPU's cached `MachineMemory` view, and static-boot versus
dynamic callbacks lower to exact whole-cache or range operations. Variable
clients implement 6.61's zero-terminated type-2,
type-5, and type-6 relocation programs, including extended import records,
the distinct raw/effective variable counts, grouped-HI behavior, two-pass soft
failures, and the real ThreadMan/InterruptManager golden. Lifecycle integration
preserves the firmware's asymmetric behavior: migration adds without removing
the prior provider, explicit unlink leaves variable deltas intact, and weak
release subtracts the current provider even when a syscall link skipped the
corresponding add.
The complete potential-provider graph has no strong unresolved
function imports; 26 weak optional imports remain.
The runtime Main-RAM path now uses AddressMap translation, cached/uncached
aliases, physical device access,
and independent functional I/D cache state. It matches the independent P0
strict oracle over 100,000 randomized actions. The real prebuilt
`cpu/icache/icache.prx` smoke test executes 31 instructions through this path,
including three hardware-derived branch-likely decisions, and stops at the
unbound `ThreadManForUser:446D8DE6` CreateThread stub with its exact guest
arguments intact. The raw `jr ra; nop` import stub is not executed. The
pspautotests inventory explicitly lists this test as not working on real PSP
hardware, so it is an emulator/JIT compatibility corpus rather than a cache
hardware oracle. A separate direct test-main slice retires 11
instructions and stops at `UtilsForKernel:C2DF770E` with the exact
`sceKernelIcacheInvalidateRange(0x0881e384, 0x1000)` arguments; it deliberately
bypasses the unresolved thread services and does not dispatch the cache import.
An executable dynamic-code probe separately proves that I-cache invalidation
alone cannot expose a Main-CPU dirty D-cache write, while D-cache
writeback/invalidate followed by I-cache invalidation executes the replacement
instruction.
The source-owned no-import M4a framebuffer writer now enters through the
opt-in dynamic-PRX admission lane and reaches its named post-store VRAM
boundary under the authoritative scheduler/interpreter/memory path. The witness
pins exact CPU/cache/VRAM state plus explicit test-owned writeback/drain
samples, then composes with the latched display-controller shell to produce a
deterministic visible PPM (`fnv1a64=0x69d734b58e2e70ee`) from physical VRAM.
That display handoff now uses a guest-addressed framebuffer request, accepting
only PSP linear VRAM aliases before translating the top address to a scanout
offset. Its set-buffer boundary distinguishes immediate visibility from a
pending next-frame latch, but the frame boundary is still explicit and
test-owned rather than timed. A runtime-owned display surface now wraps that
controller over authoritative `MachineMemory` physical VRAM, so the same
visible-frame boundary is reusable outside the display unit tests. The same
surface now exposes guest-visible framebuffer query state for immediate and
pending modes, preserving accepted guest address aliases for a future
`sceDisplayGetFrameBuf` import, and models the pspautotests-backed PSP LCD
mode state by accepting only mode 0 at 480x272. A separate isolated display
import-service shim now handles `sceDisplaySetFrameBuf` and
`sceDisplayGetFrameBuf` over that runtime surface, mapping valid PSP ABI
framebuffer requests into the surface and writing query outputs atomically for
known-good output pointers; the loader-interpreter session can route exact
pending display imports through it, but there is still no generic automatic
display dispatch. The scanout layer also exposes the raw 480x272 RGB payload
directly for PSP RGB565 format 0 and ABGR8888 format 3; binary PPM export is
now just a container around those presenter-ready bytes. The controller now
also models the
pspautotests-backed display-off request: guest top address zero suppresses
scanout as an explicit OFF state instead of being treated as an invalid
framebuffer.
The loader-interpreter session now has a narrow pending-import service primitive
that matches the exact pending library/NID/stub, writes the PSP return value,
and resumes at guest `$ra` without executing the inert unresolved stub. It also
owns a display surface and can dispatch a pending supported `sceDisplay`
Set/GetFrameBuf import through the display service before using that same
return bridge. This is still not a real ThreadMan lifecycle, generic import
dispatcher, or XMB render path.
Rejection probes cover stale identity, events/IRQs, active authority, budget,
live-code mutation, and duplicate entry. It still does not configure display
MMIO, vblank/swap, or render.
The memory path now also owns one 2 MiB physical VRAM backing. CPU and device
accesses share the primary and second linear views through the existing
cache-visibility contract; both swizzled views remain fail-closed. A narrow
software scanout converts validated 480x272 RGB565 or ABGR8888 framebuffers to
deterministic binary PPM bytes. Its integration fixture retires a six-word
Allegrex loop for 783,360 instructions, writes all 130,560 pixels through the
uncached VRAM view, and checks every VRAM and scanout pixel against an exact
oracle. Its FNV value remains diagnostic only. This is an interpreter vertical
slice, not the M1 compiled tier or the M4a display-controller gate.
Scratchpad/MMIO/boot-ROM behavior, display MMIO/latching/timing, remaining
pixel formats, the evidence-pinned ME memory profile,
VFPU control/prefix-consumer/arithmetic state, remaining ISA/COP state, devices, and
full expected-output execution are still absent, so the M0 exit gate remains
open.

Three sealed DEV_ORACLE test-main lanes now execute through the authoritative
interpreter and memory path. LSU retires 2,557 instructions while preserving
its known expected-plus-final-LF mismatch; `cpu_alu` retires 106,273
instructions and matches 33,489 bytes over 2,763 typed output calls; and
`cpu_branch` retires 191 instructions and matches 239 bytes over nine calls.
These are hash-, relocation-, fingerprint-, grammar-, and budget-pinned
harness closures without CRT, imports, or kernel execution. They expand direct
CPU/control/memory evidence but leave the M0 corpus gate open.

The first breadth emitter is now separate from those fixture closures. A
locked one-pass topology census admits 74,546 syntactic candidate spans
covering 243,139 of 352,896 raw corpus words (68.8982%) under an exact
NOP/`ADDIU`/`ADDU`/`LUI`/`LW`/`SW` body and
`J`/`JAL`/`JR`/`JALR`/`BEQ`/`BNE` terminal grammar with
NOP/`ADDIU`/`ADDU`/`LUI` delays. Exact runtime operations
derive all scalar word-memory and control operands from guarded live words.
The bounded 128-word emitter produces no caller-supplied memory address,
width, value, condition, link, or destination, and a compiled mixed-block
differential preserves both completion and control-to-delay budget resumption.
A generated manifest also binds that synthetic block's exact descriptor to the
production registry and outer dispatcher. The census remains syntactic: it
does not invent relocated targets, entries, reachability, or executable
coverage.

The first pre-M1 compiled checkpoint emits that exact six-word loop as a real
C11 object with immutable normal, delay-taken, and delay-fallthrough artifact
entries. Generated code no longer owns a parallel CPU layout or memory
callback: it performs checked calls into the compiled runtime, which stages and
retires effects against authoritative `CpuState`, `MachineMemory`, instruction
timing, budgets, content, and provenance. The complete frame matches the
interpreter across current CPU/COP/FPU/VFPU state, physical VRAM, and exact
deterministic binary PPM scanout bytes. The differential executable optionally
writes the compiled PPM only after every rejection probe passes; its no-argument
CTest remains side-effect free. Rejection tests cover internal budget/event
fallback, both delay resumptions, stale
content and provenance, fetch/store faults and host exceptions, and malformed
delay state under MSVC and MinGW. The artifact still recognizes only this
synthetic `SW` + three `ADDIU` + `BNE` + NOP topology, uses empty fixture
identity, and lacks a general dispatcher, compiled guest exceptions, exact
replay, or the final P0 memory ABI. This does not change the interpreter census
or claim M1.

The next pre-M1 checkpoint gives that compiled runtime its first production
cached-store block lease. `MachineMemory` grants exclusive opaque dispatch
ownership and hit-only authorization for one already-resident Main-RAM D-cache
line, bound to the live core, effective privilege, invocation, exact cache
identity, and nonwrapping generation. A separately generated four-`SW` C block
is required to use one authorization, three same-line reuses, four atomic lease
commits, and zero generic stores; a real-memory differential matches the
interpreter's complete CPU state, D-cache values, dirty-backing isolation, and
retirement. Cache/device/snapshot and scheduler event/interrupt barriers revoke
before effects, including rejected-hook exact retry. MinGW and MSVC each pass
all 28 registered tests. This still lacks the general dispatcher, precise
replay, call/mapping/core-handoff barriers, load/fetch leases, specialized
region paths, and full compiled corpus cosim, so P0, M0, and M1 remain open.

Dispatch discovery now also has a sealed, selection-only registry. It owns
deep-copied artifact spans and exact core/control/provenance keys, returns only
stable integer implementation IDs, permits explicit same-artifact delay-entry
aliases, and rejects ambiguous cross-artifact overlap. It intentionally does
not invoke generated code yet. Registry misses can later use the interpreter
floor before fetch; post-fetch compiled exits remain structured and unreplayed
until a one-shot captured-fetch handoff preserves exact I-cache/LRU behavior.
The resulting 29-test registered suite passes under both MinGW and MSVC.

The next dispatcher slice adds a versioned data-only generated manifest and a
generated integer-ID invocation switch. Manifest import and binding require
the exact artifact, core, provenance, spans, entry frontiers, and IDs used by
the runtime entry descriptors; the registry itself remains pointer- and
callable-free. A single-Main outer dispatcher now pumps scheduler boundaries,
uses one authoritative interpreter instruction only for safe pre-fetch
nonmatches, invokes compiled hits with fresh runtime authority, and rejects
any continuation that is malformed or not fully quiescent. The actual emitted
framebuffer manifest/switch runs through this path over `MachineMemory` with
full CPU-state and complete-VRAM parity. Fetches on capable memory now retain
one opaque success-or-failure ticket for supported-instruction fetch faults,
exact content mismatches, equal-word unsupported controls, and equal-word
controls encountered in a delay slot. The dispatcher completes the accepted
outcome through the interpreter's shared fetch-failure or post-fetch body
without fetching twice.
Acceptance atomically validates the exact output, owner/token, original full
`CpuState`, address, provenance, retirement, and cycle frontier before
releasing dispatch/store authority. Replay happens before the next event pump;
unsupported memory and pre-fetch decode/gate/likely rejects remain terminal.
Rejection probes cover stale/foreign state, malformed output, intervening
access/lease/barriers, double use, replay faults, and a throwing replay after
an earlier compiled retirement. Captured instruction-bus/address faults,
`SYSCALL`, and delay-slot `JR` probes preserve exact exception/fault accounting
and event order. Authoritative `MachineMemory` fetch-fault parity and a real
captured `SW` both compare complete CPU/RAM/VRAM state. The 30-test registered
suite passes under MinGW and MSVC; dual-CPU handoff, universal
fetch-before-decode precedence, remaining post-fetch replay,
calls/imports/mapping barriers, dynamic shards, and full compiled corpus cosim
remain open.

The dispatcher also accepts an optional registry-sealed static-successor
table. Exact source implementation, source provenance, and resulting target
frontier are required before only the target provenance is installed.
Ambiguous or cross-generation construction fails, while a missing edge is an
unchanged interpreter fallback. This closes compiled-to-compiled redispatch
between blocks with distinct discovery edge identities without making the
registry callable.

The real rooted `cpu_branch.prx` graph now closes the planning-to-C seam as
well. Its 146 retained nodes plus root become 147 stable artifacts; every
natural or alias entry receives a canonical sequential implementation ID and
every consumed static edge names an exact target wrapper. Final emission
produces one shared body per owner, all wrapper descriptors, a data-only
manifest, and an integer invocation switch. The full graph is byte-stable on
repeat and rejects mutated owners, IDs, offsets, symbols, and successors
atomically. A generated C11 host/suffix/terminal fixture executes through the
same manifest/invocation path with interpreter parity. Register-indirect
JR/JALR exits now bind only when their live resulting frontier matches an
already compiled same-generation entry; unknown dynamic targets remain safe
fallback misses. Recursive worklist completion, discovery of unknown indirect
targets, and reachable compiled execution remain open.
The same generated translation unit now publishes a versioned successor
manifest; strict import constructs the registry-sealed successor object used
for exact provenance handoff after a suffix-wrapper dispatch.
Discovery also has a replayed worklist driver: it deterministically consumes
exact-entry convergence, ordinary children, suffix groups, evidence-complete
alias transactions, backward owner expansion, and borrowed delay words while
returning an exact policy boundary instead of guessing at ownership. The
former incoming-interior boundary at `0x08807f54` is now one atomic
child-and-alias transaction. Bounded execution retains an ordered action trace
and an
exactly resumable graph; an eight-action run and two four-action runs advance
from 147 to 155 nodes and emit byte-identical compiled programs.
The bounded driver now traverses incrementally instead of re-replaying the
whole graph on every action: `run_rooted_discovery_worklist` replays the
supplied graph once and then applies each further action directly to that
live state through the same shared transaction helpers replay uses, so an
N-action run costs proportionally to the graph produced instead of
`actions x graph size`. A committed test proves this incremental path is
exactly equivalent (byte-identical compiled output, identical action trace,
repeat- and resume-deterministic) to threading the single-action driver by
hand. A temporary deep probe from the 146-node checkpoint completed 2,109
incremental actions (146 to 1,634 nodes) in 16.3 seconds — the same fixture's
prior full-replay-per-action driver needed roughly 2,800 seconds just to reach
2,000 nodes — then hit an ownership-topology `RequiresPolicy` boundary (a
suffix-sharing group has no existing-owner-alias variant yet) whose exact
required transaction is not unambiguous from the diagnostic, so it was
reported rather than implemented. Full static worklist completion remains
open at that deeper boundary.

The first cycle-keyed same-process cosimulation checkpoint now compares the
interpreter before the compiled engine at each exact Main-CPU cycle frontier.
It covers complete current Main/ME CPU state and a non-destructive canonical
snapshot of physical RAM, VRAM, all configured functional cache state, and
memory-control/profile identity. Domain-separated SHA-256 digests accelerate
mismatch classification, while exact retained canonical bytes decide equality
and identify the first differing physical address or serialized cache/control
offset. Known-equal, injected
register, injected memory, and protocol-order gates are all exercised;
the first failure latches. Both toolchains pass all 31 registered tests. This
is the initial in-process checkpoint contract, not yet incremental dirty-memory
hashing, an external coordinator/schema transport, full compiled corpus cosim,
or an M1 claim.

The first real hash-pinned compiled corpus block now comes from
`cpu_branch.prx`, not a synthetic word array. A DEV_ORACLE preparation seam
accepts only the artifact path, verifies the registry's exact size/raw SHA-256,
loads and relocates the PRX, pins the complete canonical relocated-image
SHA-256, installs/seals `MachineMemory`, and returns only the registered
eight-word test-main block and exact initial provenance. The shipping emitter
lowers its decoded `ADDIU`/`SW`/`ADDU` body, relocated `JAL 0x08804340`, and
architectural NOP delay slot through the existing compiled-runtime ABI. At
budget seven, compiled and interpreter states agree on the live delay frontier
and link register; at budget eight they agree at the call target across complete
CPU and canonical RAM/VRAM/cache/control state. Distinct input registers prove
all four dirty stack stores, and a live relocated-JAL mutation proves exact
captured-fetch replay. Both toolchains pass all 32 registered tests. This is one
real basic block, not the full 191-instruction/9-output-call compiled fixture,
general call dispatch, full corpus cosim, or M1.

Selected compiled instructions now fetch/capture and compare the live word
before semantic decode, execution gating, likely-control rejection, or timing
lookup. Fetch faults therefore beat malformed expected words, and live content
mismatches beat expected-word decode decisions. With capable memory, the
existing one-shot handoff replays the exact fetched outcome without a second
I-cache access, including equal unknown/gated/likely words; without capture,
the post-fetch semantic exit remains terminal. Entry identity/provenance,
budget, exhausted-cycle, and due-event checks deliberately remain pre-fetch.
Both toolchains pass all 32 tests, including explicit precedence, ticket
cleanup, and branch-likely replay probes. This closes universal semantic
fetch-before-decode ordering, not general post-fetch replay, dual-core
dispatch, call/import/mapping barriers, full corpus cosim, or M1.

The captured handoff now reaches one generated-body fault: a misaligned `SW`
detected before any data-memory access. Replay is admitted only when the store
size and effective address exactly match the fetched instruction and live base
register. Staged generated writes are discarded, the interpreter consumes the
retained word without another fetch, and normal/delay-slot exception state plus
canonical cache/memory state matches exactly. Captureless memory remains
terminal. A fail-once aligned-store probe makes exactly one store attempt and
never replays, so this is not a claim for generic data faults or arbitrary body
rollback. Both toolchains continue to pass all 32 registered tests.

The real `cpu_branch` compiled prefix now continues through the exact
11-instruction `test_jal` entry block at `0x08804340..0x0880436c`, for 19
compiled instructions across two independently registered guest blocks. Its
three stack stores, cached `LW`, relocated `JAL`, and non-NOP `ADDIU` delay
slot match the interpreter at cumulative budgets 14, 15, 17, 18, and 19 over
complete CPU and canonical memory/cache state. The delay slot intentionally overwrites
the architectural link with `ra=2`; a live mutation to `ra=3` proves exact
captured-word replay after ten new compiled retires; live `LW` and JAL
mutations localize their earlier replay frontiers. The combined scalar-LW
runtime operation also permits only the precisely attested pre-memory
misaligned AddressErrorLoad path to replay. This does not compile the target at
`0x08804378`, the first output call, the remaining 172 instructions, general
calls/delay slots/loads, or M1.

An eight-instruction third block now continues from `0x08804378` through the
JAL delay slot at `0x08804394`, reaching the first output boundary at
`0x08808028` after 27 cumulative retires. Exact relocated `LUI`/low-ADDIU
address materialization, the cached `a1=2` load, and the linear `ADDU` delay
slot use the existing runtime operations. Strong checkpoints at budgets
22/23/25/26/27 and live LUI/ADDIU/JAL/delay mutations match the interpreter.
The block deliberately stops at the boundary: no output bytes or semihost call
are serviced by the compiled dispatcher, and 164 fixture instructions remain.

The next dispatcher/corpus integration services that exact first boundary
without broadening it into a caller-controlled host policy. Due events,
interrupts, topology checks, and exact budget exhaustion retain precedence;
an observed `0x08808028` boundary then formats 24 bytes from the pinned first
format and live arguments. The canonical state emits
`jal: ra order: 00000002\n` once and resumes at `0x08804398` with
`v0=24` at the unchanged cumulative cycle 27. Full CPU and canonical
memory/cache cosim matches before service, after service, and after one resumed
instruction. Observation is now a scheduler/dispatcher-minted, cycle-keyed exact-state
one-shot receipt: calling the boundary predicate directly cannot authorize
service, state drift rejects and consumes the receipt, and a failed service
must be observed again. Receipt snapshot failure also rejects without
terminating the runtime.

A five-instruction fourth block now compiles the `test_jal` epilogue at
`[0x08804398,0x088043ac)`. Two cached stack loads restore `ra` and `fp`,
`ADDIU` restores the caller stack, and the first generated register-indirect
`JR` plus its `ADDIU` delay slot returns to `0x0880465c` after 32 cumulative
retires. Strong delay and return checkpoints plus live mutations of both
loads, `JR`, and the delay word match the interpreter. Implementation 304
does not write a synthetic link and always returns to the outer dispatcher.
An exact-budget stop in the live delay frontier currently resumes that shared
word through the interpreter floor; an explicit delay route remains open.
The delay word at `0x088043a8` is also the future normal `test_jalr` entry, so
that continuation must use distinct frontier routes within one artifact span,
not overlapping registry spans. At that frontier, 159 instructions and later
output calls are still open.

That shared frontier is now resolved without overlapping ownership. The
generated manifest merges the contiguous code into three sorted artifact
spans, keeps the cycle-31 JR-delay state as an interpreter-floor
`DelayFrontierMismatch`, and routes the normal cycle-34 state at
`0x088043a8` to implementation 306. Implementation 305 first compiles the
two-word caller JAL/NOP at `[0x0880465c,0x08804664)`. Implementation 306
compiles the 12-word `test_jalr` entry through its non-NOP delay slot at
`[0x088043a8,0x088043d8)`. JALR captures the live source target before
staging its link, including when source and destination alias. Strong
checkpoints through cycles 33/34/40/41/44/45/46 and live relocation/control
mutations match the interpreter, including the isolated third cached stack
frame. Compiled coverage is now 46 of 191 instructions; the next block at
`0x088043e4`, second output call, and remaining 145 instructions are open.

Implementation 307 compiles the next eight words at
`[0x088043e4,0x08804404)`. It preserves the incoming JALR result, stores and
reloads it through the isolated third cached frame, materializes the second
format address, and reaches the formatter at cycle 54 through an exact JAL
delay. The sealed output authority requires a fresh cycle-54 observation and
emits exactly `jalr: ra order: 00000002\n` before resuming at
`0x08804404` with `v0=25`; service itself retires nothing. Split-delay,
exact-budget, wrong-service, stale-receipt, live-code, provenance, and
all-word mutation probes are fail-closed. The manifest now carries seven
entries over four sorted nonoverlapping spans. Compiled coverage is
54 of 191 instructions, leaving 137 instructions and seven output calls.

Implementations 308 and 309 extend the compiled route from the second service
through the third output boundary. The first block ends in a non-`ra` JALR
that links through `v0=0x08804420`; the second begins at its normal target
`0x08804428`, with the skipped link-path J/NOP pair deliberately unowned.
The emitter now admits a canonical zero-word NOP in a linear body while
emitting only its guarded fetch and retirement. At cycle 69, the third sealed
service produces exactly `jalr: non-ra: 08804420\n`, sets `v0=23`, and
resumes at `0x08804448` without advancing the guest timeline. Five exact
manifest spans route nine implementations, and exhaustive word mutations plus
split-delay, receipt, cache/backing, provenance, and direct-invocation probes
match the interpreter. Compiled coverage is **69/191**, leaving 122
instructions and six output calls.

Implementations 310 and 311 carry the next ordered non-`ra` JALR through the
fourth output boundary. The JALR stages `v0=0x08804464` only long enough for
its delay-slot `li v0,1` to overwrite it; `ra` stays on the caller return.
The skipped J/NOP link path remains outside ownership, while the normal target
stores and reloads `1` before the output call. At cycle 84, the fourth sealed
service emits exactly `jalr: non-ra order: 00000001\n`, sets `v0=29`, and
resumes at `0x0880448c` without advancing time. Six spans route eleven
implementations, with all words, both split-delay floors, cache/backing
isolation, receipt ordering, provenance, and direct invocation checked
differentially. Compiled coverage is **84/191**, leaving 107 instructions and
five output calls.

Implementations 312 and 313 compile the real `jalr t0,t0` alias case through
the fifth output. The generated transfer captures target `0x088044b4` before
writing link `0x088044a8` back into the same register; the three-word link
path is deliberately outside ownership. The normal target produces result
`2`, and its output-call ADDU delay restores `sp` from `fp`. At cycle 99, the
fifth sealed service pins `a1=2`, emits exactly
`jalr: rs/rd match: 00000002\n`, sets
`v0=28`, and resumes at `0x088044d4` without advancing time. Seven spans
route thirteen implementations, with exact alias-order, all-word mutation,
split-delay, cache/backing, receipt, provenance, and direct-chain probes.
Compiled coverage is **99/191**, leaving 92 instructions and four output
calls.

Implementations 314 through 317 continue through the sixth output. The
`0x088044e4` instruction is deliberately dual-context: ID314 executes it as a
`JR` delay, then ID316 later enters it normally after ID315's caller delay.
The registry rejects the delay frontier as an ID316 entry while admitting the
later normal frontier. ID316's terminal `BLTZAL` writes its link
unconditionally, selects the target from signed `t0`, and then allows the
delay to overwrite `ra=2`; an independent untaken runtime probe pins the
fallthrough case. The three-word untaken path stays outside ownership. At
cycle 125, the sixth sealed service pins `a1=2`, emits exactly
`bltzal: ra order: 00000002\n`, sets `v0=27`, and resumes at
`0x0880453c` without advancing time. Eight spans route seventeen
implementations, with shared-entry, all-word mutation, split-delay,
cache/backing, receipt, provenance, and direct-chain probes. Compiled coverage
is **125/191**, leaving 66 instructions and three output calls.

Implementations 318 and 319 continue through the seventh output and introduce
the first compiled `BLTZALL`. An exact-opcode atomic runtime helper owns its
guarded fetch/decode and commits either a taken delay frontier or an untaken
annul; the ordinary begin API still rejects all likely controls. The real
negative source links unconditionally, executes the delay, and lands at
`0x08804560`; a synthetic nonnegative case proves the delay is neither fetched
nor retired while the link still commits. The three-word untaken path remains
unowned. At cycle 139, the seventh sealed service pins `a1=2`, emits exactly
`bltzall: ra order: 00000002\n`, sets `v0=28`, and resumes at
`0x08804580` without advancing time. Nine spans route nineteen
implementations, with taken/annul, mutated-delay, all-word, split, receipt,
cache/backing, provenance, and direct-chain probes. Compiled coverage is
**139/191**, leaving 52 instructions and two output calls.

Implementations 320 through 323 continue through the eighth output. The word
at `0x08804590` first executes as ID320's `JR` delay and later as ID322's
normal entry after ID321's caller delay. ID322 adds only terminal non-likely
`BGEZAL`: it captures the signed source before the unconditional link,
selects the target for nonnegative input, and executes the ADDIU delay on both
routes. The real route is taken; its delay overwrites `ra=2`. The three-word
untaken path remains unowned. At cycle 165, the eighth sealed service emits
exactly `bgezal: ra order: 00000002\n`, sets `v0=27`, and resumes at
`0x088045e8` without advancing time. Ten spans route twenty-three
implementations, with shared-entry, signed/alias, all-word mutation,
exact-budget, receipt, cache/backing, provenance, and direct-chain probes.
Compiled coverage is **165/191**, leaving 26 instructions and one output call.

Implementations 324 through 327 close the dynamic fixture. ID324 adds exact
terminal `BGEZALL` with an unconditional link and taken-delay/untaken-annul
atomic transition; the real route is taken and its ADDIU delay writes `ra=2`.
The three-word untaken hole remains outside compiled ownership. ID325 reaches
the ninth call, whose cycle-179 one-shot service emits exactly
`bgezall: ra order: 00000002\n` and resumes at `0x0880462c`. IDs 326 and 327
execute the nested return and main epilogue, reaching the aligned return
sentinel at cycle 191 with `v0=0`, restored `sp`, and restored `ra`. Ten
coalesced spans route twenty-seven implementations. Exact-budget, every-word
mutation, source/link alias, annulled-delay, receipt, provenance, fabricated
state, direct-chain, and interpreter/compiled differential probes cover the
complete **191/191** route and all nine output calls.

External borrowing follows the adversarial
[donor-adoption firewall](docs/UPSTREAM_ADOPTION.md). No reviewed donor code is
currently part of the runtime authority, and no adoption may substitute HLE
for real firmware execution.

P0 currently includes an emitted C ABI prototype with per-access guarded
sites and a provisional cooperative block lease. The lease authorizes an
already-resident cache span once, then permits lexically dominated accesses
while the dispatcher guarantees that no device, CPU, cache, scheduler, or
mapping event can intervene. Its narrow Release benchmark uses fixed C symbols
with 1, 4, and 16 static accesses and strict fail-closed controls. GCC results
show a crossover: the lease loses for one access and wins for four and sixteen,
while growing the measured fixed symbols by about 1.6x in aggregate. This
now drives a provisional compile-time hybrid: one access retains its site;
four and sixteen proven same-line, barrier-free accesses use the lease. The
hybrid has separate fixed C symbols and strict/fail-closed controls. Scheduled
event delivery now has a tested lease-revocation barrier, but that narrow path
is not an ABI selection: dispatcher/call/cache/mapping/other-CPU barriers,
region paths, real emitted workloads, code-size budgeting, and the
compiler/toolchain matrix remain open.

The independent MSVC Release run passes the same controls but reverses the
one-access timing: its lease is modestly faster there as well as at four and
sixteen accesses. The GCC-derived hybrid remains deliberately visible in that
lane to expose this disagreement; toolchain-aware selection and the code-size
budget must be resolved before the ABI can be frozen.

Every build runs the unfinished-code lint and clean-room purity audit.
First-party targets link `psprecomp::warnings`; vendored code does not inherit
that warning contract.

The script deliberately does not use the devkitPro MSYS CMake earlier on
`PATH`; that executable rewrites source paths for its POSIX environment and
cannot drive the native MinGW/Ninja pair correctly.

## Repository boundaries

- `recompiler/`: `psprecomp-fw` and `psprecomp-game`, shared decoder, discovery,
  PRX templates, and C emission.
- `runtime/`: `psp-runtime`, machine state, CPU engines, scheduler, memory,
  devices, dispatch, and observability.
- `tools/`: deterministic developer tools, P0 crucible, regeneration,
  cosimulation coordinator, and external oracle frontends.
- `docs/`: stable architecture contracts.
- `tests/`: CTest integration and policy/conformance tests.
- `generated/`: ignored products of the user's local firmware/game inputs.

Firmware, games, keys, emulator source trees, and other restricted inputs stay
outside this Git repository as described by `PLAN.md` D14.
