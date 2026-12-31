# Real PSP hardware evidence register

[PLAN.md](../PLAN.md) is the sole execution plan. This register identifies
hardware questions and captured evidence; older checkpoints below are historical.

## Step 7 evidence (2026-09-21)

The later [memlmd buffer CACHE1B profile](MEMLMD_BFC_BUFFERS_RESULTS.md)
extends the A00 checked-miss inference to the six containing lines of the
source-backed 0x280/0x340 buffer extents. Those lines were not separately
captured on hardware; the original `HW-CACHE1B-BFC-001` measured scope is
unchanged. Mapping and byte-knownness remain unchanged.

Canonical group B delivery evidence is separate from a new hardware capture:
the source-backed dispatch profile executes the real KIRK IRQ-24 handler and
`eret`. The earlier resume checkpoint restores all 32 GPRs and HI/LO and clears
EXL, interrupt context and the device pending line. See
[dispatch results](INTERRUPT_DISPATCH_RESULTS.md) and its input-identified
replay record. This does not qualify timer deadlines, nested interrupt ordering,
or all INTC sources. The existing raw hardware records retain their stated scope.

| Stable ID | Demonstrated position | Evidence / next qualification |
|---|---|---|
| HW-CACHE1B-BFC-001 | Qualified: CACHE1B at BFC00A00 is a physical miss — no fill, no eviction, no writeback, no Status/Cause/latch change | [Record and limits](hardware-results/HW-CACHE1B-BFC-MISS-20260912.md); [normalized](hardware-results/HW-CACHE1B-BFC-MISS-20260912.json), [root review](hardware-results/HW-CACHE1B-BFC-MISS-20260912.root-review.json). Suspended latch and line BFC00A00 only; A40/A80/AC0 are a geometry inference, enabled latch a generalization of HW-CACHE1B-ENABLED-LATCH-20260908, no BFC hit measured, scratch byte knownness untouched. Clean unload, zero-line preflight/postflight diff. Passes no Step 7 gate by itself. |
| HW-KIRK-ASYNC-IRQ-001 | Qualified: for KIRK command `0x0B`, INTC bank-0 bit 24 asserts on phase completion iff `(status & 0xBDE00020 arm pattern) != 0`; `0xBDE00028` acknowledges bitwise; a polled completion with no arm pattern raises no interrupt | [Record and limits](hardware-results/HW-KIRK-ASYNC-IRQ-20260912.md); [normalized](hardware-results/HW-KIRK-ASYNC-IRQ-20260912.json), [root review](hardware-results/HW-KIRK-ASYNC-IRQ-20260912.root-review.json). Answers BOOT-GAP group A questions Q1/Q7/Q8; Q8 resolved (no earlier `InitSys` divergence). Command `0x0B` only — command `8` is a same-interface inference; interrupt line measured, delivery not; phase 2, `NEEDPHASE2`, error bits `0x22` and `0x08` unmeasured; Count deltas `psplink_idle_not_canonical`; PSP-1000 6.60 vs guest 6.61 boundary open. Clean unload, zero-line preflight/post-unload diff. Passes no Step 7 gate by itself. |
| HW-MTIC-STATUS-IE-001 | Qualified: Allegrex `MTIC`/`MFIC` and CP0 `Status` bit 0 are one bit — `mtic rt,$0` writes `Status.IE` with `rt & 1`, `mfic` reads it, an `mtc0 Status` that changes bit 0 is seen by the next `mfic`, all visible to the very next instruction in both read orders | [Record and limits](hardware-results/HW-MTIC-STATUS-IE-20260912.md); [normalized](hardware-results/HW-MTIC-STATUS-IE-20260912.json), [root review](hardware-results/HW-MTIC-STATUS-IE-20260912.root-review.json). Answers BOOT-GAP Q2 (`beads-tud.23.2`): 12/12 rows, three operation classes x two sample orders x two repetitions, 108 Status/MFIC pairs all equal, immediate = settled (8 NOPs), no intra-sample drift. Main kernel, `Config 0x480`, `EXL = ERL = 0`, `Cause.IP = 0`, `mtic` inputs 0/1 and Status values `0x00088600`/`0x00088601` only; delivery, dispatcher, `eret`, user mode, ME and reset unmeasured; PSP-1000 6.60 vs guest 6.61 boundary open. Clean unload, zero-line preflight/post-unload diff. Passes no Step 7 gate by itself; the runtime admission is separate work. |
| HW-SYSTEMTIME-DIRECT-RATE-20260911 | Captured: 12 direct intervals differ 0–2 ticks from firmware microseconds | [Record and limits](hardware-results/HW-SYSTEMTIME-DIRECT-RATE-20260911.md); successful unload and unchanged postflight. |
| HW-SYSTEMTIME-EPOCH-001 | Startup counter/prescaler/write effects remain unqualified | The live rate capture supplies no cold-reset epoch or effect of startup offset-0 write. |
| HW-SYSTIMER1-PENDING-ACK-001 | Captured: pending bit 16 / Cause.IP2 assert, timer-data read clears both | [Record and limits](hardware-results/HW-SYSTIMER1-PENDING-ACK-20260911.md); corrected capture passed independent raw review and clean unload. |
| HW-SYSTIMER1-DELIVERY-20260911 | One firmware-API callback captured | [Record and limits](hardware-results/HW-SYSTIMER1-DELIVERY-20260911.md); does not establish raw acknowledgement or canonical emulator delivery. |
| HW-KIRK-CMD15-CANONICAL-INPUT-20260911 | Matching physical-input transaction captured and replayed | [Record and limits](hardware-results/HW-KIRK-CMD15-CANONICAL-INPUT-20260911.md); explicit single-use tuple, opaque RNG state, no reset/later RNG claim. |

All current work is tracked under `beads-tud.23` and its reached dependencies.
The PSP is connected; no further owner device action is currently needed.

## Historical production-path dependency (2026-09-07)

The current command reaches `MTC0 a3,Status` at `0x88023ef4`, word
`0x40876000`, requesting `0x400` from old Status zero after 13,780,365
instructions / 14,084,733 cycles. Both runs repeat exactly; IRQ is explicitly
disabled and no Cause.IP, LL or exception is pending. `beads-tud.21` owns
the reached Status mask/readback qualification. The actual firmware sequence
and a bounded IRQ-disabled probe design are under independent review.
The PSP remains connected; no user device action is needed now.

Measured CACHE8 offsets `0/0x28/0x3c` pass all 2,832 recorded runtime replay
slots. Final validation passes six focused tests and both canonical frontier
regressions; integration `089bf68` closes `beads-tud.20`. Status remains open.
The older aligned-only profile preserves the previous rejection byte for byte.
See [current command and identities](BOOT_RECOVERY.md).

The connected PSP remains responsive after the accepted CACHE1B capture
`HW-CACHE-01B-20260907`. All 18 physical rows support containing-line data
writeback/invalidation, clean-hit invalidation, and miss/no-fill at offsets
`0/0x2c/0x3c`. Root independently checked all 3,744 observed words, including
final cached same-index/off-index dirty controls. The probe is unloaded and
version/module/free-memory logs match baseline. The measured behavior passes root runtime review and
validation under `beads-tud.16`; see [CACHE1B results](CACHE1B_RESULTS.md).
No additional device action is currently needed.

The earlier accepted CACHE8 capture
`HW-CACHE-008-20260907`. All 16 physical rows qualify selective aligned K0
I-cache hit invalidation with no fill on a miss and preserved I/D controls.
The probe is unloaded; module/free-memory/version logs match the baseline.
Source/evidence commit: `ca0b583`. Root runtime replay matches all 936 observed
values; runtime integration is committed as `53a366a`. Replacement age, invalid-line data/tag state, lock effects and other
operand forms remain unmeasured; see [CACHE8 results](CACHE8_RESULTS.md).

The preceding checkpoint executes control14/control15 and all three INTC
initialization writes, reaching CACHE8 at `0x88024948`, word `0xbc880000`,
EA `0x88023168`, after 13,777,735 instructions / 14,081,917 cycles.
Two public reports/identities repeat exactly; INTC-off preserves the original
store rejection. [INTC validation](INTC_INIT_RESULTS.md) covers all 88 current
active test registrations; `beads-tud.19` records the result.
No XMB exists.

`beads-tud.18` has captured the independent CACHE8 operand-offset probe.
All 48 rows at offsets `0/0x28/0x3c` support containing-line hit invalidation
and miss/no-fill, retaining same-index/off-index instruction peers and dirty
D-cache controls. `0x28` is now reached by actual firmware; `0x3c` is a
last-word stress case. Raw SHA-256:
`00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56`.
Source is committed as `f544344`. Probe unload succeeded and baseline
version/module/free-memory logs match exactly. No user device action is needed.
`beads-tud.20` owns the separate measured-offset runtime policy; the earlier
aligned evidence and runtime profile remain unchanged.

## Historical production-path dependency (2026-09-05)

The interpreter-first `psp-runtime` now executes 634,299 original reboot
instructions from `0x88600000` to the declared first boot-descriptor read at
`0x886029a8`. The bounded Status mask in `docs/CP0_STATUS.md` admits the
unchanged Status-zero writes; broader writes and hazard clearing remain
`HW-CP0-001`. The Status input is an explicit exploratory sample, not a reset
measurement. The raw prologue's own stack and BSS initialization now execute.
`docs/BOOT_RECOVERY.md` owns the command and current pre-kernel input work.
No framebuffer or hardware-validated handoff is claimed.

This file is the durable status source for questions that can ultimately need
a real PSP. Enqueueing a question does not block adjacent work. Only the exact
ISA rows, implementation tranche, or milestone gate named below may wait, and
only after local evidence and software-only alternatives are exhausted.

## Device readiness

| Field | Current value |
|---|---|
| Physical device | Model code `0` / PSP-1000 family confirmed by reviewed metadata PRX |
| Exact model/motherboard | PSP-1000 family confirmed; exact motherboard unverified |
| System software | User-read XMB value: `6.60 ME-1.6` (2026-07-16) |
| CFW/HEN and user-PRX route | ME CFW and PSPLink transport work; reviewed known-payload user-PRX round trip passed |
| PSPLink/USB/Memory Stick transport | PSPLink 3.2.1 connected through `libusb0`; read-only handshake and clean user-PRX stop/unload passed |
| Known-case handshake/profile digest | Bounded profile seed SHA-256 `f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b`; exact motherboard remains unknown |

The mounted 32 GB FAT32 Memory Stick had about 774 MiB free and Windows
reported `Full Repair Needed` on 2026-07-16. Preservation is mandatory: only
read existing PSP media; add new uniquely named files after a host backup; do
not delete, overwrite, rename, format, repair, update firmware, alter flash, or
replace existing plugins/configuration. Prefer a separate Memory Stick for
PSPLink and probes. The user's existing CFW/card contents are not disposable
test infrastructure.
The file-level backup completed with 1,503 files, zero failures, and zero
mismatches. PSPLink was then added as 11 new hash-verified files under its own
previously absent game directory; no existing PSP file was overwritten.

Do not ask the user to prepare the device merely because a probe would be
useful. Ask again only when the user volunteers readiness, or when an H0 probe
is locally `READY`, is the next plan-of-record dependency, and no useful local
work remains on its named scope. Before asking, finish the payload, build path,
host parser, emulator baselines, safety notes, handshake payload/protocol, and
an emulator or fixture sanity vector; then offer one batched probe bundle. The
device handshake and profile digest are captured with the user during setup.
The first trigger is whichever H0 row first becomes both `READY` and the next
exact dependency; no subsystem or calendar date is presumed in advance.

The metadata-only round trip is complete and independently reviewed. A
separately `READY` user-mode probe may use only trace-profile SHA-256
`f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b`;
it must preserve that profile's exclusions, including
`exact_motherboard=null`. This permission does not itself make another probe
`READY` or resolve any semantic question. No payload may request firmware,
keys, NAND, idstorage, game content, or console-secret bytes.

The device's 6.60 ME environment is directly useful for model-level ISA, CP0,
cache, memory, VFPU, ME, GE, and device probes whose payload owns its inputs.
It does not by itself settle a 6.61 firmware-specific boot, module-order, or
kernel-version question. Every result carries the exact 6.60 ME profile;
`HW-BOOT-002` remains scoped to an exact 01g/6.61 oracle or an explicitly
approved equivalent boot environment.

## Queue rules and states

Priorities are named H0/H1/H2 to avoid confusion with project phase P0. H0 is
a current provisional behavior or near exact gate; H1 is a next subsystem
tranche; H2 is later integration, fidelity, or optimization.

`DISCOVERED` means the question is known. `SPECIFIED` means its falsifiable
question and fallback are recorded. `READY` additionally requires a payload,
parser, sanity vector, and safe runbook. `WAITING_DEVICE_SETUP` means a ready
probe is waiting only for the device path. `CAPTURED_UNREVIEWED` is never
authority. `RESOLVED` requires independent review and deterministic tests.
`DEFERRED` and `SUPERSEDED` are terminal bookkeeping states. A row is never
called globally blocked; its blocking scope must be exact. Stable IDs are
never renumbered or reused. A split or replacement marks the old ID
`SUPERSEDED` and links its successors.

Each detailed probe specification records machine/firmware profile, current
evidence and competing hypotheses, exact words/registers/device surface,
inputs and seed, cache/clock/interrupt preconditions, ordered outputs and
undefined masks, restore/reboot risk, source and binary digests, raw artifact
path, normalized result path, reviewer, and date. Raw console captures remain
gitignored. Only lawful normalized vectors enter deterministic tests. Results
are scoped to the exact machine/profile/input and never silently generalized.

## Hardware question queue

| ID | Pri | State | One falsifiable question | Workaround while preparing hardware | Exact blocking scope |
|---|---|---|---|---|---|
| `HW-SETUP-001` | H0 | SUPERSEDED | Is the reported PSP-1000/6.60 ME device identity pinned, with a recoverable user-mode metadata-PRX/PSPLink round trip and trace-profile digest? | Split into the independently decidable `HW-SETUP-002` and `HW-SETUP-003` questions | Superseded by `HW-SETUP-002` and `HW-SETUP-003`; original transport artifacts remain preserved |
| `HW-SETUP-002` | H0 | RESOLVED | Does the hash-pinned v3 user-mode metadata PRX make one exclusive host0 result, report model code/devkit version, cleanly unload, and leave PSPLink responsive? | Not applicable; reviewed record and deterministic host tests pin the bounded result | No longer blocks a separately `READY`, profile-bound user-mode probe; grants no semantic scope itself |
| `HW-SETUP-003` | H0 | SPECIFIED | What exact motherboard revision is installed, from a reviewed nonintrusive source? | Keep `exact_motherboard=null` and bind permitted probes to the bounded profile seed | Claims that require a board revision; does not block separately `READY` probes whose scope preserves the profile exclusions |
| `HW-CPU-001` | H0 | RESOLVED | What separate raw HI/LO results does PSP produce for signed/unsigned DIV zero, signed overflow, and `DIV(1,-1)`? | Three clean loads produced stable raw HI/LO for all 20 exact cases across 96 observations per case, including seed and arithmetic controls | Only the reviewed user-mode leaves, exact inputs, one-NOP spacing, sequence hash, and bounded trace profile; other inputs, interleavings, timing, modes, and agents remain excluded |
| `HW-CPU-002` | H1 | SPECIFIED | Do custom delay-slot exception, LL/SC invalidation, and privilege/CU0/KSU cases match the current generic model? | Keep strict architectural rules and fail closed on uncovered cases | The affected custom M0 suite rows only |
| `HW-CPU-JR-LOWBITS-001` | H1 | SPECIFIED | For JR/JALR targets with bits 1:0 set, what are the fetched PC, link value, EPC and Cause.BD on an exception at the target or its delay slot? | InterruptMan stores flagged function pointers and jumps through them unmasked; the opt-in interpreter dispatch model aligns the target as an explicit source-backed inference | No hardware result yet; do not generalize to the compiled tier or profile-off CPU. A future capture must use owned executable targets and restore its exception state; no probe is READY from this specification alone |
| `HW-CPU-002-LLSC-001` | H0 | RESOLVED | Across three clean loads, what raw SC result and owned-word state follow the exact baseline, load-control, same-word-store, +4-store, and +4096-store leaf sequences? | All five exact same-agent cases returned SC=1 for 96/96 trials with zero anomalies; ordinary same-agent stores must not unconditionally clear the reservation | Only aligned module-owned user-RAM behavior for sequence hash `8c6477e366cee8e7627542938afc3e3f99dc72a5df43c716d962f6cd57d839b9`; all aliases, exceptions, interrupts, threads, caches, and agents remain excluded |
| `HW-CPU-002-LLSC-002` | H0 | RESOLVED | Does SC survive a nonblocking syscall and an identical semaphore handoff to a higher-priority user thread, and how do that thread's exact load/same-word-store/+4-store/+4096-store operations change the result? | Direct SC succeeded 96/96; the exact GetThreadId-call and no-target-access semaphore-handoff windows both failed SC 96/96, matching the existing completed-ERET reservation clear without requiring new production boundary logic | Worker load/store effects are not attributable because the no-target-access handoff control already failed; generic syscalls, context switches, scheduling, faults, interrupts, aliases, cache, DMA/ME/GE, and reservation granularity remain excluded |
| `HW-BREAK-001` | H1 | SPECIFIED | How are SYSCALL/BREAK code fields, including SCCODE, reflected in exception state? | Preserve raw instruction provenance; do not invent an exposed code value | SCCODE-dependent BREAK/SYSCALL behavior and its M0 probe |
| `HW-CP0-001` | H0 | SPECIFIED | Which Status bits are writable, and how do privilege/ERL/ERET and LLbit transitions order? | Execute the evidence-backed exception/ERET subset; keep unsupported Status writes gated | Broader MTC0 Status contexts, readback hazards and exception-return cases; post-ERET IRQ sampling depends on `HW-IRQ-001` |
| `HW-CP0-002` | H1 | SPECIFIED | What are EBase mask/alignment, CP0 identity/Config/PRId/CPUID/Tag values, and cold/reset validity? | Seed only manifest-backed values and fail closed on guest-visible unseeded reads | EBase writes and boot-only identity/control reads |
| `HW-IRQ-001` | H0 | SPECIFIED | What are MTC0 Cause per-IP write/ack semantics, retirement/resampling order, and first post-ERET IRQ boundary? | Route synthetic events through the generic Cause.IP seam | MTC0 Cause and real interrupt acknowledgement |
| `HW-IRQ-002` | H0 | RESOLVED | For Main-core kernel execution, what do exact `MFIC/MTIC rd=0` forms report for MTIC inputs 0/1, and when is the change instruction-visible? | Three clean loads produced the same 384 observations: entry/restore/settled state 1 and post-MTIC-zero state 0 at every tested spacing, including zero NOPs | Only Main-core kernel execution, exact rd=0 words, MTIC inputs 0/1, and the reviewed trace profile; reset, user mode, ME, other inputs, and pending-IRQ ordering remain excluded |
| `HW-MTIC-STATUS-IE-001` | H0 | RESOLVED | Is the `MFIC/MTIC` interrupt-control state CP0 `Status` bit 0, in both directions and at zero instruction distance? | One clean load, 12 rows: `mtic 0`/`mtic 1` move `Status` between `0x00088601` and `0x00088600`; `mtc0 Status` clearing or setting bit 0 moves `MFIC` between 1 and 0; every immediate read equals its settled read; both read orders agree ([record](hardware-results/HW-MTIC-STATUS-IE-20260912.md)) | Only Main-core kernel execution with `EXL = ERL = 0` and `Cause.IP = 0`, `mtic` inputs 0/1, Status writes differing from the read value in bit 0 only; delivery, dispatcher, `eret`, pending-IP interaction, user mode, ME and reset remain excluded |
| `HW-TIME-001` | H0 | SPECIFIED | What are Count reset/rate at PSP clock settings, write rebase, Compare match, rollover, timer IP, and acknowledgement? | Require explicit Count samples in loader tests; never derive them from host time or retired instructions | Live Count/Compare and timer-IRQ consumers |
| `HW-TIME-001-COUNT-001` | H0 | RESOLVED | At the current queried 222/111 MHz setting, how do literal Main/kernel Count reads behave across NOP spacings, a bounded busy loop, and thread delays? | [Owned capture and independent review](CP0_COUNT_RESULTS.md): adjacent read delta1, warm NOP spacing+1, busy `5*N+1`; delays reject an always-running elapsed-time Count model | Only the recorded read/loop/service observations; no reset, complete instruction timing, exact HALT gating, clock changes, writes, Compare, timer IRQ, or user/ME admission |
| `HW-CP0-COUNT-ACTIVITY-001-20260907` | H0 | RESOLVED | During a 10 ms delay by the caller, does Count advance when another owned lower-priority Main kernel thread is runnable? | [Owned activity capture and independent review](CP0_COUNT_RESULTS.md#activity-during-another-runnable-thread): no-worker delay rows stayed low and variable, while active-worker rows advanced `2,213,617..2,215,548` ticks over `10020..10030 us`; this supports global Main CPU activity over a current-thread-only Count source | Only the captured 222/111 MHz profile, owned lower-priority Main kernel worker, DelayThread interval, and read-only Count observations; no exact halt/idle gating, reset, writes, Compare, timer IRQs, user/ME, clock changes, or other frequencies |
| `HW-INTC-001` | H0 | SPECIFIED | What are PSP INTC routing, priority, masks, edge/level acknowledgement, and collision order? | Keep devices behind deterministic synthetic IRQ events | Real InterruptManager/device handler completion at M2a |
| `HW-COP0CTL-001` | H1 | SPECIFIED | Which `CFC0/CTC0` controls are valid, special/read-only, reset-defined, or Main/ME-specific? | Main control13 remains the firmware-owned interrupt-context latch. The opt-in [ExceptionMan initialization profile](EXCEPTION_CONTROL_RESULTS.md) admits source-backed control9/control18 aligned pointer writes and zero control25, with validity established by guest writes. Live 6.60 PSPLink snapshot independently distinguishes control25 from data25; it is consistency evidence only | Full exception/syscall context save/restore, nonzero profiler behavior, NMI delivery, write hazards, reset state and broader core/privilege contexts |
| `HW-SYSCALL-001` | H1 | SPECIFIED | Does one registered syscall round trip preserve the inferred control bank, exception state, table selection, and return ordering? | Build loader/registry/table plumbing and validate structural invariants | M2a real-syscall exit gate |
| `HW-BOOT-001` | H1 | SPECIFIED | What are cold/reboot entry `a3`, Count samples, and other guest-observable reset/checkpoint values? | Continue the versioned clean-room synthetic handoff with explicit injected samples | Only a reached reset value or optional full-boot convergence |
| `HW-BOOT-002` | H1 | DISCOVERED | What exact module load/fail sequence does the locked 01g/6.61 profile produce? | Use manifest/uOFW discovery and JPCSP-LLE as a lead, not hardware truth | M2b module-load/fail oracle gate |
| `HW-CACHE-001` | H1 | READY | What are Main I/D geometry, alias indexing, natural victim order, dirty eviction, and exact CACHE selectors? | Use the strict provisional Main-RAM visibility model; keep CACHE rows gated | Behavior depending on natural eviction or reached CACHE rows |
| `HW-CACHE-002` | H1 | SPECIFIED | How do Main, ME, DMA/KIRK, and GE observe dirty/clean partial-line handoffs? | Keep each agent behind explicit cache/device visibility seams | Named KIRK/DMAC M1.5, GE M4b, or ME M6 crossing reached |
| `HW-MEM-001` | H1 | SPECIFIED | What are scratchpad aliases/cacheability/privilege/boundaries and VRAM mirror lane transforms? | Keep metadata-only views and unsupported regions fail closed | First reachable scratchpad access; M4 VRAM CPU/GE gate |
| `HW-MEM-002` | H2 | SPECIFIED | For only traced MMIO/ROM locations, what are reset values, widths, masks/W1C, side effects, aliases, and faults? | Whitelist from firmware traces/uOFW/JPCSP; never sweep MMIO or fabricate open-bus values | First reached named device register or opt-in full-boot ROM access |
| `HW-FPU-001` | H1 | SPECIFIED | What are FCR31 masks, rounding/FTZ/sticky/cause/enable order, ExcCode 15, and uncovered raw arithmetic results? `CTC1`-to-FCR31's write mask is now corpus-proven (`fcr.expected`'s `updatefcr31` sequence), but no corpus row ever arms an exception-enable bit and then triggers the corresponding trap, so the write-before-floating-point-exception path (an enabled exception actually firing, ExcCode 15) remains unrepresented | Use hardware-derived corpus for represented cases; execute `CTC1`-to-FCR31's proven write mask, but gate enabled-exception `CTC1` writes (any write that would leave an exception-enable bit nonzero) and the rest of the arithmetic gaps | First uncovered/disputed reachable COP1 row, or a hardware run pinning write-before-floating-point-exception delivery |
| `HW-FPU-002` | H1 | SPECIFIED | What is the ISA-level behavior of scalar COP1 arithmetic (`ABS.S`/`NEG.S` and the rest of the family) when an operand is any NaN? `pspautotests` `fpu.c`'s `isOperandOkay` skips NaN for every unary op it exercises, and its comment says NaN "just crash[es]" on hardware, so no represented case exists | Fail closed with `UnimplementedInstruction` on any NaN-word operand (quiet or signaling); execute only the corpus-covered infinity/signed-zero/finite classes | `ABS.S`/`NEG.S` NaN-operand execution and, later, the rest of the scalar-arithmetic family's NaN handling |
| `HW-FPU-003` | H1 | SPECIFIED | What is the exact hardware RESULT VALUE for `ADD.S`/`SUB.S`/`MUL.S`/`DIV.S`/`SQRT.S` operand classes `fpu.c`'s `runOperands`/`isOperandOkay` never exercises: NaN arithmetic operands, div-by-zero, and `sqrt` of a non-positive operand — and for any operand pair whose true result overflows the exponent field? `pspautotests` `fcr.c` proves only that hardware records FLAG/cause state for these classes (`sqrt(-1)`, `1.0/0.0`, and `NaN*NaN` all end at `fcr31 = 0x00010040`; `FLT_MAX*FLT_MAX` overflow ends at `0x00005014`), never the arithmetic result register value, so no represented result-value case exists for any of them | Fail closed with `UnimplementedInstruction` for every one of these operand/result classes rather than fabricate a result word; execute only the corpus-covered finite/one-sided-infinity/subnormal classes that `fpu.expected`'s `add.s`/`sub.s`/`mul.s`/`div.s`/`sqrt.s`/flush-to-zero sections directly measure | First reachable overflow-producing operand pair, or a hardware run pinning the exact result register value (not just the flag word) for NaN arithmetic, div-by-zero, or `sqrt` of a non-positive operand |
| `HW-FPU-004` | H2 | SPECIFIED | When both operands of `ADD.S`/`SUB.S`/`MUL.S`/`DIV.S` are NaN and the first is negative (`ffc00000`, `7fc00000`), which one comes through? The native route follows newer `pspautotests` transcripts: `cpu/fpu/fpu_nan` (a NaN made from scratch is `7fc00000`) and `cpu/fpu/roundmode` (one NaN operand comes through made quiet; `7fc00000`, `ffc00000` gives `7fc00000`). They fit "the first operand" and "the positive one" alike. What `ABS.S`/`NEG.S`/`MOV.S` do to a signaling NaN is `HW-FPU-002`; the native route changes only the sign bit | Take the first operand, as the donor's source text does, in `tools/pspref/runtime/Core/MIPS/PspllrFloat.h` for generated code and interpreter alike | The sign and payload of a scalar result with two NaN operands, the first negative. VFPU NaN results are recorded for every order in `cpu/vfpu/nan_gen` (`7f800001`, with the signs of both operands for products) |
| `HW-VFPU-001` | H1 | SPECIFIED | What are VCR masks/reset validity, prefix consume/saturation, and interrupt/thread-save behavior? | Preserve raw prefix producers and gate unproven consumers | M1 prefix gate or first uncovered reachable consumer |
| `HW-VFPU-002` | H1 | SPECIFIED | What partially commits when `LVLQ/LVRQ/SVLQ/SVRQ` or `VWB.Q` faults at a later word/cache boundary? | Execute only the word-aligned atomic masked-quad `LVLQ/LVRQ/SVLQ/SVRQ` path, fail closed on misaligned or faulting transactions, and keep `VWB.Q` recognized-unimplemented | Executing misaligned/faulting partial-quad commit paths or promoting the write-buffer row |
| `HW-VFPU-003` | H2 | SPECIFIED | What exact bits/masks apply to uncovered VFPU arithmetic and transcendental regions? | Use versioned captured tables only where represented; compare independent emulators as leads | First uncovered/disputed row, otherwise M5 title reachability |
| `HW-VFPU-004` | H1 | SPECIFIED | Are the eight `pspautotests` vfpu `.expected` transcripts (`colors`/`convert`/`gum`/`matrix`/`prefixes`/`vavg`/`vector`/`vregs`) real-hardware ground truth? `refs/pspautotests/tests/not_working_on_real_psp.txt` lists the bare category `vfpu` with no documentation, and no automation in `pspautotests` or PPSSPP consumes that file; PPSSPP's `test.py` `modules` comment ("Doesn't work on a PSP for security reasons") suggests the list means the test *procedure* cannot be re-run on hardware today, while VFPU results are also known to vary by motherboard revision for undefined bits, so a single frozen capture may not be universal. PPSSPP's own trust split (`tests_good`: colors/convert/gum/matrix/vavg; `tests_next`: prefixes/vector/vregs) measures emulator agreement, not hardware provenance | Do not wire any vfpu corpus fixture, and do not treat any vfpu `.expected` byte as a measured hardware result, until this row is dispositioned by a hardware re-capture, an upstream provenance statement, or an explicit per-binary provenance argument recorded here; VFPU execution slices may proceed only on evidence classes that do not rest on these eight files (exact encodings, sign/bit-op identities, and any future hardware probe results) | First vfpu corpus-fixture registration or first VFPU row whose semantics would be transcribed from a vfpu `.expected` file |
| `HW-ME-001` | H1 | SPECIFIED | What are ME reset/halt/wake, vectors, COP0/FCR seeds, VME opcodes, and Main-controlled bootstrap? | Keep a distinct disabled-by-default ME profile and synthetic crossings | Enabling `me_wrapper`/firmware ME execution, normally M6a |
| `HW-ME-002` | H1 | SPECIFIED | What are ME local eDRAM aliases/cache geometry and Main/ME shared-memory visibility? | Do not infer Main-core geometry; keep production ME memory disabled | Enabling ME local/shared memory, normally M6a |
| `HW-ME-003` | H2 | SPECIFIED | What are mailbox/IRQ masks, wake order, clock ratio, and same-deadline behavior? | Use deterministic scheduler seams without PSP timing claims | M6a ordering; precise codec throughput M6b/M7 |
| `HW-GE-001` | H2 | SPECIFIED | What are GE control-flow/stall/SIGNAL/FINISH/END/IRQ and list-fetch visibility edge semantics? | Build software control plane and compare captured tests plus two emulators | M4b uncovered or disputed command |
| `HW-GE-002` | H2 | SPECIFIED | What exact framebuffer/depth/texture/CLUT/blend results and VRAM mirror effects are hardware-defined? | Replay deterministic micro-scenes against existing captured buffers and independent renderers | M4c/M4d exact hardware-buffer gates |
| `HW-DMA-001` | H1 | SPECIFIED | What are DMAC/KIRK width, alignment, chunking, cache visibility, completion, error, and IRQ rules? | Use libkirk functional results, pspautotests, and explicit deterministic device events | Named KIRK/DMAC path at M1.5/M2a |
| `HW-KIRK-CMD17-NULLDST-001` | H0 | RESOLVED | Command 17 through the firmware semaphore API accepts null/size-zero output; valid signature returns 0 and digest mismatch returns 5, matching an owned destination, with all source/output bytes unchanged across 8 rows | [Capture and limits](hardware-results/HW-KIRK-CMD17-DESTINATION-20260922.md); literal destination-register zero is a firmware-source inference, not a raw-register sample | Runtime admission is separate under `beads-tud.25.11`; no output-command DMA bounds, physical-zero mapping, timing/reset/busclock/IRQ/ack generalization |
| `HW-KIRK-BUSCLOCK-001` | H1 | SPECIFIED | What is `0xBC100050` bit 7 (`KIRK_BUS_CLOCK`) at reset and at the pre-kernel reboot handoff, and does a KIRK command issued with that bit clear behave as the captured gated block (writes inert, `0x1C` latched at 1, `0x14` = 1 = `KIRK_NOT_ENABLED`, no DMA)? The gated-block behaviour is measured — [HW-KIRK-ASYNC-IRQ-20260912](hardware-results/HW-KIRK-ASYNC-IRQ-20260912.md) run v2 ran twelve rows with the bit clear and KIRK did nothing, and run v3 shows the block returns retained values once the clock goes off again — but the reset and pre-kernel-handoff value of the bit is not: v3 found it clear at a PSPLink idle prompt and restored exactly what it read | Model KIRK accesses as ungated and `0xBC100050` as retained storage with the explicit zero compatibility seed (`memlmd-01g-bus-clock-storage-v1`); do not add a gating check that would retroactively reject the 73 completed pre-kernel KIRK jobs | Any KIRK clock-gating admission, and the reset/handoff value of `0xBC100050`; does not block the ungated KIRK model or `psp-1000-hw-kirk-async-irq-20260912` |
| `HW-DISPLAY-001` | H2 | SPECIFIED | When are framebuffer address/stride/format and vblank/hblank changes latched, observed, and acknowledged? | Use captured display tests and deterministic scanout deadlines | Display and scanout gate at M4a |
| `HW-AUDIO-001` | H2 | SPECIFIED | What are audio ring consumption, rate/clock response, underrun, completion, and IRQ semantics? | Use captured audio tests and a deterministic logical consumer | First audio path, normally M6b |
| `HW-STORAGE-001` | H2 | DISCOVERED | What are reached Memory Stick/UMD command, error, media-change, completion, and IRQ semantics? | Use API/storage corpora and isolate unimplemented devices | First dependent boot/title path, otherwise scope-cuttable peripheral breadth |
| `HW-INPUT-001` | H2 | DISCOVERED | What are controller sampling/latch, analog calibration, idle values, and input-event timing? | Inject deterministic normalized input at the controller seam | First timing-sensitive input consumer, normally M4/M5 |
| `HW-POWER-001` | H2 | DISCOVERED | What are reached RTC/GPIO/power/clock reset values, masks, transitions, and IRQ side effects? | Whitelist only firmware-reached registers; seed explicit profile values | First named firmware/device consumer, never all boot globally |
| `HW-SCHED-001` | H1 | SPECIFIED | Where do real timer/interrupt preemption, thread wake, dispatch, and return occur around branches and delay slots? | Keep deterministic scheduler boundaries and compare existing kernel/thread tests | M2a real timer/thread round trip and later timing-sensitive dispatch |

## Ready and captured payloads

`HW-IRQ-002` became `READY` on 2026-07-29. The bounded kernel payload,
exclusive host0 result parser, synthetic rejection vectors, preservation-first
runbook, and exact ELF/PRX inspector are under `tools/psp/irq_control/`.
The reviewed build is staged in
`../psp-probe-host/irq-control-build-20260729-01/`: PRX SHA-256
`7a08e24d78733c269c992347bb2699fdd32f4cd2ed26debc3892519a45794f95`,
source-bundle SHA-256
`6e1db117b9b97ce2f195a15848f7ac1718479e32c55aa4a82680ff11818fb805`,
sequence SHA-256
`354ff172d05ebeb2c7b7cc55816d64e44c0fef086a77b10565c39889703c9933`,
and the bounded trace-profile digest recorded above. Static inspection and
mutated manifest/source rejection passed.

After the PSP was connected, three independent clean module loads completed
under PSPLink v3.2.1. Each load produced 128 complete observations and was
stopped and unloaded by its returned UID; postflight module lists excluded the
probe and PSPLink remained responsive. All 384 observations agreed exactly:
entry state 1, MTIC-zero followed immediately by MFIC state 0, exact restore
state 1, and settled state 1 for 0, 1, 2, 4, 8, 12, 16, and 20 NOP spacings.
The reviewed aggregate is
`hardware-results/HW-IRQ-002-20260729.json`. It grants no claim about CPU
reset, user-mode privilege behavior, the Media Engine, MTIC values outside
0/1, or pending-interrupt acknowledgement/delivery order.

`HW-CACHE-001` became `READY` on 2026-08-02. The sixth `tools/psp/` bundle,
`tools/psp/cache_line/`, carries a bare `PSP_MODULE_KERNEL` payload
(36 cells: 6 documented-safe MIPS32 CACHE encodings x clean/dirty state x
self/near(+64)/far(+4096) congruent-address boundary, 8 repeats each, 288
trials), hand-encoded `.word` sequences (no CACHE-mnemonic assembler
dependency, matching the reviewed IRQ-control precedent for MFIC/MTIC),
cached and `0xA0000000`-alias uncached observers per cell,
`inspect_cache_probe.py`/`normalize_cache_probe.py`/`aggregate_cache_runs.py`,
a preservation-first runbook, and a documented (never-authoritative) PPSSPP
headless lead procedure via `run_ppsspp_lead.py`. It never executes the two
reserved CACHE cache-selectors or any op outside the six listed, and it
never asserts a "correct" cached/uncached value -- that is exactly what this
row asks. The bundle was built the same day with the official `pspdev`
v20260801 Ubuntu toolchain (psp-gcc under `-Werror`, psp-fixup-imports,
psp-prxgen) and `inspect_cache_probe.py` ran to completion against the
built ELF/PRX/manifest: the disassembled CACHE-op allowlist matches the
hand-encoded sequence words exactly, and the committed
`static-inspection.json` pins the elf/prx/sequence-words/source-bundle
digests under trace-profile
`f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b`.
Rebuilding and re-inspecting before any live PSPLink invocation remains
the runbook's first step (the binary itself is not committed, matching
the irq_control precedent). `python test_cache_probe.py` normalizer/
aggregator rejection tests pass on the authoring host.
`HW-VFPU-004` is not itself `READY` -- the underlying provenance question is
unchanged -- but its recapture disposition tooling is: `tools/psp/
vfpu_recapture/` documents the exact `refs/pspautotests/gentest.py`
recapture mechanism and ships `compare_recapture.py` (byte-exact,
fail-closed, tested) to diff a fresh hardware capture of the eight vfpu
`.expected` transcripts against the shipped files without ever overwriting
them in place.

Per the device-readiness policy above, the payload, build path, host
parser, safety notes, and an emulator lead procedure are now finished for
both `HW-CACHE-001` and the `HW-VFPU-004` recapture tooling. Consistent with
"finish ... then offer one batched probe bundle" and "ask again only when
the user volunteers readiness," these two are recorded here as ready to be
offered together as one batched hardware bundle alongside any other H0/H1
row that independently reaches the same state; this note does not itself
constitute asking the user, and grants no claim about cache geometry,
natural eviction, reserved selectors, ME/DMA/KIRK/GE visibility, or vfpu
provenance until a real capture is reviewed.

## Probe shape

CPU/CP0 probes use exact instruction words around controlled sentinels and an
exception ring. Cache probes use congruent-address matrices, cached/uncached or
device observers, and one dirty/clean/tag state per operation and boundary.
VFPU/FPU probes use raw-bit seeded tables, guard boundaries, and explicit
undefined masks. ME probes use a privileged Main controller and test-owned
local/shared RAM. GE/display probes use one-command-difference lists and exact
buffers/hashes. MMIO probes are whitelist-only, one field and interrupt source
at a time. No probe writes flash, idstorage, savedata, configuration, or any
other persistent console state.

## Work that continues without hardware

- exact decoder recognition and corpus/firmware instruction inventories;
- raw state transport whose input is explicitly seeded and whose reset value is
  not exposed;
- guest loader, registry, syscall-table, relocation, and memory adapters;
- generic exception/interrupt admission and deterministic scheduler barriers;
- strict device seams, event contracts, trace schemas, and packaged probes;
- interpreter/AOT parity, negative gates, provenance, and cosimulation tools;
- software-only boot/handler discovery using the locked firmware and uOFW;
- classification of uncertain operations as recognized-unimplemented.

A firmware instruction inventory over executable `PT_LOAD` bytes is only
evidence when it carries a control, because those segments also contain
literal pools, tables, and padding that decode as plausible instructions.
Counting an *undefined* encoding of the same shape measures that floor. For
the COP0 control bank over the locked 6.61 Flash0 corpus (288 ELF files,
8,275,776 executable words), the canonical rows yield 298 `CFC0` and 115
`CTC0`, while the undefined `rs=3` and `rs=7` COP0 forms yield 88 and 156 by
the same method. `CTC0` therefore sits *below* its own noise control, and the
per-index counts cluster at the same indices in both, so "all 32 indices are
used" is an artifact rather than a finding. Only reachability-confirmed uses
count toward `HW-COP0CTL-001`, which today means rooted discovery. That route
has now been run over every `threadman.prx` root: 56 of 169 reach static
completion (`tests/m0/prx_entry_catalog_test.cpp`,
`firmware_threadman_discovery_frontier`, `kCompletedRoots`; independently
reproduced by the `psprecomp-closure-census` tool's full-closure sweep,
`tools/census/closure_census.cpp`), and every remaining instruction-level
obstruction is the same `CFC0 rt, $13`, except for one `MFC0` from CP0
register 22 (`HW-CP0-002`), which is a genuine decode hole rather than a
recognized-but-unimplemented row. So the reachability-confirmed inventory is
exactly one control index, not thirty-two, and the committed regression fails
if any other instruction ever becomes the obstruction.

Evidence survey, 2026-08-21 (software sources only; nothing here closes a
hardware row):

- uOFW `include/common/cop0.h` names the separate control namespace accessed
  by `cfc0`/`ctc0` (`pspCop0CtrlGet`/`pspCop0CtrlSet` inline asm) and names
  control index 13 `COP0_CTRL_IS_INTERRUPT` (`include/common/common.S`
  mirrors the table in assembly).
- Firmware usage pins the software-visible semantics of control 13 as an
  interrupt-context counter that the kernel itself maintains:
  `IntrManInit` zeroes it (`src/kd/interruptman/interruptman.c`),
  the interrupt vector reads it on entry and increments it on dispatch while
  decrementing it on completion (`src/kd/interruptman/start.S`),
  `sceKernelIsIntrContext` returns it verbatim (`jr $ra; cfc0 $v0, $13`),
  and a syscall-path stub reads it before `eret`. Because the count is
  maintained by explicit ALU-plus-`ctc0` sequences, hardware must not
  auto-modify this index: a plain read/write latch is firmware-proven for
  index 13. Its reset value and full width remain unobserved.
- CP0 state register 22 is documented once in uOFW (`common.S`: "CPU ID
  (0 = Main, 1 = ME)", named `COP0_STATE_CPUID`) with six firmware sites
  branching on it to choose Main-versus-ME vector/config paths. pspsdk
  independently identifies loadexec's plain-module check by the exact
  opcode `0x4000B000` (`mfc0 $rt, $22`) and patches it to `li 1`,
  corroborating the row shape and the Main/ME reading.
- Emulator posture (dev-only instruments, not closure): ppsspp has no
  `CFC0`/`CTC0` table entries at all (`INVALID` rs=2/rs=6 slots in
  `tableCop0`) and no CP0 register state anywhere; jpcsp models the control
  bank as raw 32-entry integer storage with real transfer semantics and
  consumes control 13 only as an interrupt-context logging flag.
- Admission design constraint recorded for the implementing tranche: the ISA
  generator rejects ambiguous mask/match overlap between rows
  (`gen_allegrex_isa.py`'s pairwise check), so exact executable `rd=13`
  rows cannot simply coexist with the generic recognized-unimplemented
  `cfc0`/`ctc0` rows. The tranche must either classify the control index
  through a selector table under the existing `cop0_rs` parent or split the
  generic rows, and the `CTC0` write needs staged-commit machinery for
  atomic retirement (the scalar-COP1 `pending_fcr31` precedent).

Architecture manuals, the locked 6.61 firmware, uOFW, pspautotests, and
independently authored emulators can advance represented surfaces. Emulator
agreement does not close a hardware question. The device is a tie-breaker and
vector source, not a reason to approximate semantics or leave unrelated work
idle.

## Captured results

| Probe | State | Normalized record | Scope |
|---|---|---|---|
| `HW-SETUP-001` | `SUPERSEDED` | `hardware-results/HW-SETUP-001-20260716.json` | Original PSPLink transport capture; split into `HW-SETUP-002` and `HW-SETUP-003` |
| `HW-SETUP-002` | `RESOLVED` | `hardware-results/HW-SETUP-002-20260728.json` | Reviewed user-mode metadata round trip and bounded trace-profile seed |
| `HW-SETUP-003` | `SPECIFIED` | — | Exact motherboard identity remains unknown |
| `HW-CPU-001` | `RESOLVED` | `hardware-results/HW-CPU-001-DIV-20260728.json` | Reviewed three-run raw HI/LO observations for the exact user-mode DIV/DIVU leaves and 20-case input set |
| `HW-CPU-002-LLSC-001` | `RESOLVED` | `hardware-results/HW-CPU-002-LLSC-001-20260728.json` | Reviewed exact same-agent LL/SC windows in aligned module-owned user RAM |
| `HW-CPU-002-LLSC-002` | `RESOLVED` | `hardware-results/HW-CPU-002-LLSC-002-20260728.json` | Reviewed exact direct, GetThreadId-call, and semaphore-handoff observations; worker-operation attribution rejected by the failed handoff control |
| `HW-IRQ-002` | `RESOLVED` | `hardware-results/HW-IRQ-002-20260729.json` | Reviewed three-run Main-core kernel MFIC/MTIC rd=0 observations for exact MTIC inputs 0/1 and eight fixed spacings |
| `HW-MTIC-STATUS-IE-001` | `RESOLVED` | `hardware-results/HW-MTIC-STATUS-IE-20260912.json` | Reviewed one-load, 12-row ordered Status/MFIC capture: MTIC writes Status.IE, mtc0 Status.IE drives MFIC, zero-distance visibility in both read orders |
