> Historical snapshot, superseded on 2026-09-07. Execution priorities and current progress live only in [PLAN.md](../../PLAN.md). Claims and relative links below are preserved as originally written; relative paths were rooted at the repository. This journal is not an active work queue.

# PSPrecomp â€” Plan of Record

Static recompilation of PSP Allegrex software with real firmware as the LLE
operating system. The active recovery sequence is [BOOT_RECOVERY.md](docs/BOOT_RECOVERY.md).

The [technical XMB burndown](docs/XMB_BURNDOWN.md) now follows a demonstrated
reference: three Jpcsp IPL/firmware boots reach recognizable XMB, save nine
framebuffer images, and repeat the same 59 observed firmware module entries
in order. The [reference command and evidence](docs/JPCSP_ORACLE.md) record
private input provenance, emulator-only personalization, trace corrections and
limits. User-requested reference steps 4/5 are demonstrated; the broader
`beads-tud.7` retains its separate HLE CPU-autotest acceptance item.
Implementation steps 6–14 now list explicit canonical acceptance-gate
percentages, not effort estimates. Next: Status/CACHE8 integration, then
interrupts/timers, guest ThreadMan, reached device/storage behavior, the Init/VSH
module chain, GE execution and canonical display/capture. Compilation coverage
and unrelated hardware completeness remain off the critical path.

**2026-09-07: firmware reaches InterruptMan's Status interrupt-mask write
at `0x88023ef4`, word `0x40876000`, requested `0x400`, after 13,780,365
instructions / 14,084,733 Main active cycles.** The measured CACHE8 operand
extension advances 2,630 instructions; both public reports and identities
repeat exactly. Selecting the prior aligned-only profile reproduces the old
rejection report. Root hardware replay matches all 2,832 recorded observation
slots; native, memory and launcher tests pass in 44.54 seconds. The full runtime
build/test command passed in 686.34 seconds; the new frontier check and final
integration remain pending under `beads-tud.20`.
All 32 KIRK transactions complete. No PSPRecomp XMB frame exists; the rendered
XMB evidence above belongs to the external Jpcsp reference.

Guest-owned INTC initialization is committed in `47b5043`, with 88 active
registrations covered by the full suite and final frontier checks. Measured
CACHE8 probe source and lossless evidence are `f544344` and `43d2c68`;
the PSP is unloaded and restored to baseline module/free-memory state.
The current run has valid disabled IRQ, no LL/pending exception, and Status
zero before the rejected `0x400` write. `beads-tud.21` now pins the actual
Status sequence and readback-hazard requirements, preparing the smallest
hardware question if needed. Existing aligned CACHE8 and reboot Status-mask
behavior stay preserved. Compilation coverage and performance remain off the
critical path.

CACHE1B evidence is committed in `f98b0b9`. Root independently reproduced
all 3,744 physical observation words against the runtime, three focused CTests
(38.03 seconds), and two byte-identical public boots. Disabling only CACHE1B
preserves the earlier report byte for byte. The full RuntimeOnly suite passes 85 active CTests in 550.86 seconds. After
correcting the registration to retain the old frontier, both final frontier
CTests pass in 57.40 seconds: all 86 currently active tests are covered. The
manual evidence matrix remains disabled. Runtime integration is committed in
`0694852`.

InterruptMan control14/control15 CPU storage is committed in `9d2946a`;
`beads-tud.17` is closed. Root corrected the delegated execution-handler placement and
preserved the original ExceptionMan guard; five focused native/public/CPU/
dispatcher/checkpoint CTests pass in 30.65 seconds. The full suite passes 86
active tests in 580.58 seconds and the new frontier passes in 27.86 seconds;
all 87 current active registrations are covered. `beads-tud.18` prepares a
separate owned-buffer CACHE8 probe for the statically confirmed later hook
instruction `0xbc880000`, covering offsets `0/0x28/0x3c`. The capture is now accepted as described above; the new runtime policy is
under review.

The [CACHE8 probe/evidence](docs/CACHE8_RESULTS.md) is committed in `ca0b583`.
All 16 physical rows support selective instruction-line hit invalidation and
no fill on a miss for aligned K0 Main-kernel operands, with same-index/off-index
instruction and dirty-data controls preserved. Two independent builds matched
byte for byte; root reproduced actual linked-instruction auditing and artifact
rejection tests, then independently decoded every physical row. The probe is
unloaded; PSP module/free-memory state matches the baseline.

The opt-in runtime integration (`53a366a`, closed `beads-tud.15`) matches all 936 observed hardware
values in root's independent replay. Normal build, memory test, and four focused
native/public/CPU/cosim checks pass. Two public boots have identical report and
execution identities; disabling CACHE8 preserves the earlier report byte for
byte. The full RuntimeOnly build passes all 85 active CTests in 548.82 seconds,
including the new internally repeated CACHE1B frontier and original CACHE8-off
regression. See the [current command and hashes](docs/BOOT_RECOVERY.md).

The focused [CACHE1B capture](docs/CACHE1B_RESULTS.md) is now accepted:
18 physical rows and 3,744 independently checked words establish dirty-hit
writeback/invalidate, clean-hit invalidation, miss/no-fill, and retained dirty
same-index/off-index controls at offsets `0/0x2c/0x3c`. Root rejected an inherited
parser footer and insufficient control observations before hardware execution,
then reproduced the corrected build, artifact rejection tests, and 162 linked
leaf executions across nine hypotheses. The PSP is unloaded and restored to its
baseline module/free-memory state. `beads-tud.16` records completed regression validation and integration of the
reviewed runtime behavior; canonical boot now advances to control14. No XMB frame exists.

NMI initialization acknowledges all pending causes through a bounded
source-compatible clear-all endpoint. Firmware installs its handler table
itself; pending state starts unknown and becomes known zero after the guest
write. No reset value or NMI readback/delivery behavior is invented.

The CACHE1A probe/evidence and runtime are committed in `5359856` and `8a7f12c`;
its original NMI-store frontier regression is `5e99e0a`. Independent runtime
replay matched all 3,168 observed hardware words. NMI integration (`beads-k72a`)
passes `build.ps1 -BuildDirectory build-recovery -RuntimeOnly` and all 84 active
CTests in 512.03 seconds, including the new repeated CACHE8 frontier regression.
The earlier eight focused CTests passed in 36.35 seconds.
Two public NMI-on runs have identical reports and execution identities, and
the NMI-off report remains byte-identical. See the [current command and hashes](docs/BOOT_RECOVERY.md),
[NMI evidence](docs/NMI_INIT_RESULTS.md), and [CACHE1A evidence](docs/CACHE1A_RESULTS.md).

Reset/pending generation/readback and NMI delivery remain unresolved.
CACHE1A replacement-age effects and extension to unmeasured offsets remain
explicit assumptions. Earlier `530223e` passed all 82 active CTests in 137.88 seconds.

The [physical Count/activity captures](docs/CP0_COUNT_RESULTS.md) distinguish
Main CPU activity from elapsed idle time. The caller sleeps while a second
owned thread runs: Count advances about 2.21 million ticks during each 10 ms
interval, versus 15,924..45,646 without that worker. Probe source/evidence is
committed in `c90a713`; the PSP is restored to its original module/free-memory
state.

The runtime uses an explicit interpreter-only active-clock profile,
seed and provenance. Measured Count/NOP spacing and the busy-loop `5*N+1`
delta are reproduced; backward-taken BNE cost3/base1 elsewhere is explicitly
uncalibrated functional timing. Seed `0x4b1e58f0` is a live sample projected onto
the supplied handoff epoch, not measured boot/reset state. Clock/timing bindings
survive resumed execution; compiled Count-bound execution rejects.

Root independently rebuilt and reviewed the probes and runtime, reproduced
focused tests and both canonical runs, and preserved the Count-off report
`a53db980...`. All 81 active checks pass across the broad suite and focused reruns, including
the new ExceptionManager control25 frontier regression. Three old Count metadata
expectations were corrected; compiled Count reads and Count writes still reject.
The command, artifacts and assumptions are in [BOOT_RECOVERY.md](docs/BOOT_RECOVERY.md).
`beads-tud.9.2` is closed after validated Count integration; `beads-tud.9.3` now owns the reached
ExceptionManager control-bank initialization. Kernel services remain guest
firmware operations. Reset Count, writes, Compare, timer IRQs and complete
instruction timing remain unresolved.

The startup profile remains source-compatible partial modeling: initial
register48 is unknown until firmware writes one, and wider controller effects
remain unqualified. The owned-buffer KIRK CMD11 capture supports the explicit
KIRK bus-master distinction for a measured slot-1 C nibble. Generic DMA,
F-nibble DMA, user/ME/GE, cache-coherence effects and reset state remain
unqualified. Kernel services remain guest firmware operations; compilation
coverage and optimization remain off this critical path.

The approved priority is interpreter-first real firmware integration, followed
by core interactive XMB plus homebrew launch/return, then Maverick Hunter X.
Broad XMB feature completion and native-speed audiovisual polish do not block
commercial bring-up. Existing fidelity constraints continue to apply.

The earlier chronological status material is archived in
[the foundation journal](docs/history/PLAN_FOUNDATION_20260822.md). It must not
be used as the current next-blocker list. Central Beads owns live issue status;
BOOT_RECOVERY documents the canonical command and evidence contract.

## 0. Executive summary

- **LLE-first.** We recompile the real PSP firmware (one blessed version from
  the user's own dump) and let games reach the OS through the real, recompiled
  kernel. `sceKernelCreateThread` is recompiled MIPS writing real TCBs into
  guest kernel RAM. No per-NID sceKernel HLE baseline. This applies the
  family's hardest-won lesson (xboxrecomp `ARCHITECTURE-REVIEW.md`: HLE-first
  failed twice on PSX at the kernel interface; cdirecomp proves the
  recompile-the-OS model end-to-end on OS-9).
- **Functional cache visibility is a first-class subsystem from M0.** The
  PSP's cached/uncached aliases, two CPUs, and DMA/GE/KIRK bus masters are
  NOT immediately coherent; kernel and games rely on explicit
  writeback/invalidate. A line-accurate D-cache model (per CPU) is the
  authoritative value model; epochs/ranges are only an acceleration layer.
  This is the plan's single riskiest performance assumption and is de-risked
  by a dedicated prototype (P0, Â§5) before the load/store ABI is designed.
- **PRX module loading is the overlay problem**, solved with the family's
  shipped machinery (psxrecomp overlay system, gcnrecomp `DYNAMIC-CODE.md`):
  content-keyed multi-candidate dispatch, per-block byte-range dependencies,
  relocation-neutral module templates specialized per loaded instance,
  `static â†’ gcc â†’ tcc â†’ interpreter` tiering with an isolated compiler worker.
- **Decoders seed coverage; the interpreter floor grows it.** One Allegrex
  decoder (two CPU profiles: main, ME) shared by recompiler, validator, and
  interpreter. Coverage seeds from module export/import metadata, NID
  databases, uOFW, and SDK signatures â€” routed through one classifier with a
  three-tier authority model. Dispatch misses run on the interpreter floor,
  which harvests validated basic blocks and edges into next-regen seeds under
  a PROMOTE / AUTHORIZE / INVESTIGATE triage.
- **Dual CPU from day one.** Main Allegrex + Media Engine (a distinct CPU
  profile, not a clone) on one event scheduler, resync at every cross-CPU
  boundary (ndsrecomp rules).
- **Observability is always-on ring buffers + a TCP JSON debug server**;
  never printf, never arm-then-capture. Interpreter-vs-compiled cosim with
  fault-injection gates is built at M1, not after the first wedge.
- **Game-agnostic.** Milestones key to firmware/system bring-up under one
  hard-locked machine profile; per-game repos begin only at M5.

---

## 1. Lineage â€” what we inherit, and from where

| Source | What PSPrecomp takes |
|---|---|
| `psxrecomp` (core reference, `F:\Projects\psxrecomp\psxrecomp`) | Repo topology (shared core framework + thin per-game repos); recompiler/runtime split; PCâ†’block execution model; `_full.c`/`_dispatch.c` output shape; seed-driven BFS discovery with StrictTranslator hard-fail; `switch`-on-live-register jump tables with `call_by_address` default; dirty-RAM interpreter scope; overlay capture/compile/dispatch; codegen-hash cache invalidation; TCP debug server + ring doctrine; faithful-timing plan; CLAUDE.md constitution (no stubs, never edit generated code, no printf, two independent oracle processes, three sources of truth) |
| `recomp-template` | PRINCIPLES.md constitution; DISCOVERY-ALIASING.md (MIPS boundary evidence, interior-entry â†’ overlapping alias, one classifier, orphans stay interpreted); DIFFERENTIAL-COSIMULATION.md (five requirements, four validation gates, minimal protocol); DIVERGENCE-INSTRUMENTS.md (three-ring stack); ENHANCEMENTS.md (opt-in, byte-identical off); platform-folder house style and naming conventions |
| `ndsrecomp` | Dual-CPU scheduler rules: two cores, one scheduler, resync at every cross-CPU boundary, never sync by frame, never pause/step to compare; per-CPU call-return stacks; preempt at backward branches; firmware symbol-import pipeline from a reassembly/decomp |
| `gcnrecomp` | `docs/DYNAMIC-CODE.md`: Layer A/B split; identity is content not address; capture from execution-time visible bytes; the CALL CONTRACT (never surface a call as bare `pc = target`); next-dispatch-only promotion; libtcc in-process backend concepts; "recompiled boot ROM runs the native system menu" milestone template |
| `segagenesisrecomp` | Interpreter floor reuses the recompiler's own decoder (parity by construction); stack-neutral framed-capsule entry; miss-driven coverage harvesting; two-pairing cosim split (recompiler-vs-interpreter bit-exact; runner-vs-oracle visible-surface) with documented blind spots; dev-only oracle licensing separation enforced by build audit; per-game facts only through spec/layout tables |
| `snesrecomp` | `psprecomp.pin` per-game framework pinning with annotated changelog; runtime tripwires; stub-lint as a hard build gate; community-RE ingest for boundaries; PROMOTE/AUTHORIZE/INVESTIGATE triage ("no laundering a mis-execution into trusted AOT"); shared `cosim_state.c` in both sides; post-mortem JSON surviving crash and exit |
| `n64lle` | Cosim gate discipline (compiled tier trusted only after lockstep proof); boot-handoff posture (synthesize via clean-room transform over the user's own dump bytes; full LLE boot as opt-in validation oracle); "transcribe, don't approximate" with citations; anti-tamper auto-pass computing honest values |
| `n64recomp` | `COVERAGE.md` as the MIPS decoder checklist (LL/SC, SYNC/CACHE, traps, FPU rounding/FCSR, alias-ID hazards); `FRAGMENT_TIERS.md` shadow-diff promotion gate; re-JIT-from-manifest (never blob-reload) persistence |
| `cdirecomp` | Recompile-the-OS model: kernel state lives in guest RAM written by recompiled kernel code; syscalls dispatch into the recompiled kernel; module inventory with header parity as a boot gate |
| `xboxrecomp` | The postmortem: HLE-first + game-first fails at the kernel interface; independent oracle before frame debugging; one-question-one-file doc discipline |
| External (PSP ecosystem) | **uOFW** (6.60 kernel decompilation: names, structures, boot chain, loader semantics â€” annotation authority, not execution authority); **pspautotests** (hardware-derived expected outputs; first-class test input); **JPCSP LLE** (documented 6.61 firmware boot incl. optional pre-IPL â€” boot-sequence/MMIO-ordering oracle); **PPSSPP** (visible-surface oracle + VFPU hardware-test corpus); **PSPLink + real hardware** (the tie-breaking oracle); libkirk lineage (clean-room crypto) |
| Retired approaches (do not re-tread) | sljit second-native-codegen (psxrecomp: retired for bundled tcc); in-process statically-linked emulator oracle (snesrecomp: retired for external frontend); whole-RAM frame diffs vs a timing-dissimilar oracle (snesrecomp: too confounded); seeding interior addresses as function entries (template: broke shipped games); interpreter-as-primary-engine (psxrecomp v1â€“v3); JPCSP-style no-op D-cache (insufficient for a recompiler whose code cache depends on instruction visibility) |

---

## 2. Platform brief â€” what PSP is, from a recompiler's seat

**CPU (main): Allegrex** â€” MIPS32r2-generation core, 32-bit little-endian,
1â€“333 MHz software-set. Standard MIPS32 base + Allegrex extras (`ins`/`ext`,
`seb`/`seh`, `wsbh`, `bitrev`, `clz`/`clo`, `min`/`max`, `madd`/`msub`,
`rotr`/`rotrv`), branch-likely forms, **no TLB** (fixed segment translation â€”
n64lle's TLB/ERET burden does not apply). COP0 exceptions/interrupts with
EPC/Cause.BD/EXL/EBase semantics and a syscall-table control register;
kernel/user privilege split. LL/SC reservation.

**Caches â€” NOT optional modeling.** 16 KB I-cache + 16 KB D-cache per CPU
(main and ME each have their own). Cached (0x8â€¦), uncached (0xAâ€¦), and user
segment views alias the same physical memory but are **not coherent**: dirty
D-cache lines are invisible to DMA/GE/KIRK/ME until written back; device
writes are invisible through valid cached lines until invalidated; I-fetch
does not see D-side writes until the I-cache maintenance runs. Firmware and
games contain explicit `cache` maintenance loops and depend on these
semantics â€” including the deterministic "stale read" behaviors. See D3.

**FPU (COP1)** â€” single-precision, 32 FPRs, faithful FCSR rounding/flush
semantics required (games change rounding modes at runtime).

**VFPU (COP2, main CPU only)** â€” 128 single-precision registers as 4Ã—4
matrices; per-operand prefix modifiers (`vpfxs`/`vpfxt`/`vpfxd`) that are
**architected state** (an interrupt can land between a prefix producer and
its consumer); transcendentals with non-IEEE hardware-table results, still
being reverse-engineered (PPSSPP hardware-test corpus is the best source and
is explicitly incomplete). Per-thread lazy VFPU context save/restore.

**Media Engine (ME)** â€” a second Allegrex-class core with a **distinct CPU
profile**: COP1 yes, VFPU no, three ME-specific instructions
(`mtvme`/`mfvme` + debug), a VME register bank, its own interrupt/reset
behavior, its own caches, 2 MB local eDRAM, attached media hardware. Firmware
boots it with a code image copied by the main CPU. Shares recompiler
infrastructure (decoder framework, emitter, interpreter, scheduler API) but
needs its own decoder profile, context layout, exception vectors, memory
view, and reset path.

**GE (Graphics Engine)** â€” fixed-function display-list GPU: list fetch with
BASE/OFFSET, JUMP/CALL/RET, SIGNAL/FINISH/END, stall address, interrupts;
reads command lists and textures from physical RAM/VRAM (not through CPU
caches); renders into 2 MB VRAM eDRAM (0x04000000, with non-trivial mirror
mappings). Display controller scans out independently at ~59.94 Hz.

**Memory map (physical):** 16 KB scratchpad @ 0x00010000; 2 MB VRAM @
0x04000000; main RAM @ 0x08000000 (32 MB on 01g: kernel low 8 MB, user
24 MB; later models 64 MB â€” out of scope, see D0); MMIO @ 0x1C000000+;
boot ROM @ 0x1FC00000.

**Kernel & modules** â€” the OS is a set of **PRX modules** (relocatable ELF
with `.rodata.sceModuleInfo`, `.lib.ent`/`.lib.stub` export/import tables,
NID-hashed symbols). The loader supports nonstandard relocation sections
**and the compressed `PT_PRX_RELOC2` format**; relocations reference an
address segment and an offset/base segment (a segment-base *vector*, not one
scalar), with HI16/LO16 carry/pairing semantics. Userâ†’kernel crossings are
real `syscall` COP0 exceptions through the guest syscall table; the loader
patches import stubs at link time. Boot: pre-IPL ROM â†’ IPL â†’ loadcore loads
the early kernel chain through `init.prx`; Init then consumes the model's
`pspbtcnf` boot profile and loads everything else. Firmware modules on
flash0 are KIRK-encrypted; PRX decryption has multiple tag/format-dependent
paths.

**Crypto: KIRK** â€” hardware crypto engine (AES, SHA-1, ECDSA, key
derivation) with DMA and interrupts, used for module decryption, savedata,
UMD auth. Clean-room implementations exist (libkirk lineage). A device in
the runtime; decryption runs over the user's own dump bytes.

**Other devices** â€” system timers, interrupt controller, DMACplus, audio
output channels, UMD drive (ISO9660 via real fs drivers), Memory Stick
(real fatms driver over a host-backed image), power/RTC/GPIO/display
controller. Wi-Fi/USB-host: device-level "not present" states.

**What makes PSP easier than its size suggests:** no TLB; one ISA family
across both cores; flat address space (no banking); unusually rich external
ground truth (uOFW decompilation, NID databases, pspautotests with
hardware-derived expectations, JPCSP's documented LLE boot, PSPSDK, 20 years
of homebrew RE); cheap real hardware with a debug channel (PSPLink).

**What makes it hard:** cross-agent cache visibility (CPUâ†”DMAâ†”GEâ†”ME) â€” the
#1 diagnosability risk; firmware scale (uOFW's core-through-Init milestone
alone is substantial and incomplete); loader/linker mutation (compressed
relocations, patched stubs); the ME's sparse documentation; GE correctness
scope; VFPU undefined/edge behavior; model-specific bootstrap state.

---

## 3. Core architectural decisions

Each decision names its precedent. These are commitments, not options.

### D0. One hard-locked machine profile
```
model_generation        = 01g (PSP-1000)
firmware_version        = 6.61 (exactly one)
ram_size                = 32 MiB
flash0_manifest_digest  = required (user's dump)
preipl_digest           = optional (opt-in full-boot validation)
idstorage_profile       = explicit (synthetic or dumped)
```
No simultaneous 6.60/6.61, no multi-model claims until this profile passes
M5. **Every cache key, artifact identity, and oracle trace carries the
machine-profile digest.** Model/firmware breadth is the first scope cut and
the last feature added.

### D1. LLE-first: the recompiled firmware IS the OS
Kernel modules from the user's own 6.61 dump are decrypted (through the
runtime KIRK device, over the user's bytes) and statically recompiled like
any guest code. Kernel state lives in guest RAM written by recompiled kernel
code (cdirecomp model). There is no per-NID HLE shim layer in the baseline.

**Boot handoff â€” named honestly: an HLE bootstrap around an LLE kernel.**
Default boot synthesizes the IPLâ†’kernel handoff state via a clean-room
transform over the user's own firmware files. Every seeded item is
explicitly listed, provenanced, model/firmware-versioned, and forbidden from
containing post-decryption kernel snapshots. The full pre-IPL/IPL/NAND boot
is an opt-in validation path (JPCSP precedent: optional 4 KB pre-IPL dump
per hardware generation). **M1.5 gate:** the synthetic handoff must satisfy
its manifest-backed checkpoint contract (CPU/COP0, loadcore-relevant RAM,
interrupt controller, clocks, KIRK state, and module input buffers). When the
optional full-boot inputs become available, that path must converge on the
same checkpoint before it can be called validated; their absence does not
block the default path.

A faithful HLE tier MAY later sit on top exactly as psxrecomp's
`bios_hle.c` does (real guest structures, always-falls-through,
oracle-checked, off-switch = byte-identical build) â€” only after the LLE
baseline works, never to reach a milestone.

### D2. Execution model: PCâ†’block dispatch, three tiers
psxrecomp's model (MIPS is PC-keyed and JIT-friendly; snesrecomp's
host-stack model explicitly rejected). Tier order at every dispatch:

1. **Static (AOT)** â€” firmware boot set + observed-layout game modules.
2. **Native shard** â€” runtime-materialized code compiled in the background
   by gcc (dev) / bundled tcc (shipping, toolchain-free). **The compiler
   runs in an isolated worker process** (resource/time limits, read-only
   input, temp output, validation, atomic rename into cache, W^X mapping in
   the runtime â€” guest-derived bytes drive a native compiler; that is a
   security and determinism boundary). Promotion happens **only at
   deterministic dispatch boundaries**; background completion time must
   never change guest-visible timing.
3. **Interpreter** â€” the correctness floor for runtime-materialized code not
   yet covered. Loud on anything unimplemented. Worst case slow, never wrong.

**Artifact identity is BLAKE3** (or SHA-256) over: exact code bytes, entry
PC relative to module, segment layout, CPU profile, relocation manifest,
import-binding epoch, emitter version, compiler+flags, runtime ABI, machine
profile. CRC only as a quick rejection filter; an exact byte comparison
precedes every activation of persisted native code. Persistence is
re-compile-from-manifest, never blob reload (n64recomp lesson).

One C emitter, no second native codegen (sljit retirement lesson).
`Compiled â‰  Registered, Emitted â‰  Callable`. The cross-engine **call
contract** (gcnrecomp Â§6) carries the full state a crossing needs:
pc / next_pc / delay-slot state; HI/LO; LL/SC reservation; COP0 incl. EPC,
ErrorEPC, Cause, Status, EBase, syscall state; COP1 + FCSR; VFPU registers
+ control/prefix state; VME registers (ME); pending exception; retired
cycles + next event deadline; cache-state handle. A bare `cpu->pc = target`
surface for a call is a forbidden pattern.

### D3. Memory: line-accurate functional cache visibility (the load-bearing decision)
"One backing store per physical region" holds only for physical RAM itself.
The authoritative visibility model, per external review and uOFW-documented
firmware behavior:

```
Physical RAM
â”œâ”€â”€ Main CPU D-cache   (line data + tag + valid + dirty)
â”œâ”€â”€ Main CPU I-cache   (visibility state)
â”œâ”€â”€ ME   D-cache       (line data + tag + valid + dirty)
â”œâ”€â”€ ME   I-cache       (visibility state)
â”œâ”€â”€ Uncached aliases   â†’ physical RAM directly
â””â”€â”€ DMA / GE / KIRK / bus masters â†’ physical RAM directly
```

Required semantics (cycle-accurate replacement timing NOT required):
- Dirty D-lines invisible to devices until writeback (explicit op or
  eviction); invalidate without unintended writeback; writeback-invalidate
  ordering.
- Device writes invisible through valid cached lines until invalidate â€”
  including the deterministic "stale read after DMA without invalidate,"
  which is correct hardware behavior the model must NOT repair.
- Executable writes invisible to I-fetch until I-cache maintenance;
  D-writeback and I-invalidate are distinct stages for generated/relocated
  code.
- Separate cache state per CPU (main vs ME can cache the same line
  independently); mixed cached/uncached aliases to one address can return
  different values on the same CPU.
- Partial-line multi-agent writes resolve by line data, not coarse epochs.
- Natural dirty eviction exists (geometry/replacement pinned by hardware
  microtests; an infinite sparse line map is a stopgap only).

**Epochs/ranges are an acceleration layer only** â€” stale-shard discovery,
dirty-page summaries, native-code invalidation, provenance â€” never the value
model for an individual cached load. JPCSP's no-op D-cache is explicitly
NOT a precedent for us: our code cache depends on instruction visibility.

Fast path: compiled loads/stores go through an inlined line-tag check with
block-local lookup hoisting, per-set generation guards, distinct compiled
paths for scratchpad/VRAM/MMIO/uncached, cache-aware bulk helpers for
memcpy/memset idioms, block-level slow-path exit on line-crossing access.
An optional later "protocol-fast" mode may relax the model per-region but
never replaces the strict model as correctness oracle. **Performance of
this design is validated by prototype P0 (Â§5) before the load/store ABI is
frozen.**

The store path also carries: line-dirty marking, physical-generation bumps
at writeback/DMA, instruction-visibility epoch bumps at I-cache ops, watch
rings â€” faithful and boring (PRINCIPLES: never hide control-flow bugs in
accessors).

### D4. PRX modules: relocation-neutral templates, specialized instances
The real kernel loader runs (D1); load, relocation, and stub patching are
guest writes. The recompiler side is a two-stage design:

```
Original PRX
  â†’ ModuleTemplate (relocation-neutral, durable):
      decoded instructions, CFG + entries, symbolic relocation expressions,
      segment-relative per-block byte dependencies, import/export metadata,
      template hash
  â†’ ModuleInstance (created by the real loader at runtime):
      segment_base[N] + sizes, relocation result, import-binding epoch,
      text-visibility epoch, post-relocation bytes
  â†’ layout-specialized native artifact (validated against exact
      post-relocation instruction bytes at activation)
```

- **`PT_PRX_RELOC2` (compressed relocations) is first-class from day one**;
  HI16/LO16 resolution reproduces loader ordering and carry/pairing
  semantics. One scalar load base is NOT sound â€” segments relocate as a
  vector.
- **Three mutation classes with separate epochs:** relocation â†’
  import/export linking + syscall-stub patching â†’ true self-modification.
  A module is never blacklisted for loader-patched stubs; only pages that
  keep changing after a stable linked epoch blacklist to the interpreter.
- **Layer B (AOT) is a guarded specialization, primary for:** the
  boot-critical kernel set and boot-hot modules under the locked profile
  (canonical addresses observed from the canonical boot trace), and the
  game's own EBOOT/PRXs at their observed layout. Activation requires exact
  match on machine profile, module identity, segment-base vector,
  post-relocation bytes, binding epoch, CPU profile, codegen ABI. Mismatch â†’
  re-specialize from the template or fall to the interpreter.
  **Firmware-wide AOT is a cache-prewarming step** over the canonical boot
  trace, not a correctness dependency on addresses.
- **Layer A (runtime)**: capture the bytes **visible to that CPU's
  instruction fetch at first dispatch** (not DMA-landing bytes; relocation
  happens after landing â€” gcnrecomp's documented bug), keyed by content;
  multi-candidate chains per PC; per-block byte-range + visibility-epoch
  dependencies (reachable-range CRC alone can miss late-discovered indirect
  paths); background shard compile; next-dispatch promotion. DMA that
  changes physical executable memory invalidates the native-code dependency
  graph even before any cache op.

### D5. Syscalls remain guest exceptions
A `syscall` instruction is never lowered to `call_nid(...)`. The compiled
tier enters the real COP0 exception path â€” syscall code, EPC, Cause.BD for
delay slots, EXL/BEV/EBase, privilege and interrupt state, the guest syscall
table, the real kernel dispatcher and wrappers â€” which eventually reaches
the recompiled kernel export. (JPCSP's LLE path models exactly this;
transcribe the semantics.) Exceptions and interrupts are deliverable at
instruction boundaries in every tier.

### D6. Discovery: three-tier entry authority, one classifier
All entry sources route through ONE classifier (template DISCOVERY-ALIASING),
with authority tiers:

- **Authoritative:** module entry; exported functions (`.lib.ent`); patched
  import targets; observed hardware/kernel vectors.
- **High-confidence inferred:** direct `jal` targets; relocation-backed
  function pointers; validated SDK signature matches.
- **Speculative:** prologue patterns; post-epilogue gaps; unproven
  jump-table elements. (Never walk roots; never registered without further
  evidence.)

Module metadata is authoritative for exports/imports/metadata â€” NOT for all
function boundaries (text segments also contain stubs, linking structures,
embedded data). NID databases, uOFW names, and FLIRT signatures are
annotation/inference sources, never execution authority. Interior entries
become overlapping aliases (grouped shared-body emission) and are legal
block roots â€” execution never depends on the function classifier. Jump
tables emit `switch` on the live register with `call_by_address` default.
MIPS boundary evidence transfers verbatim from the template (`jr $ra` at
Aâˆ’8, `addiu sp,sp,-N` prologue not in a delay slot, region starts).

**Decoder gates (three levels):** (1) static inventory â€” every undecodable
word in executable segments recorded, tolerated as possible embedded data
when no authoritative edge reaches it; (2) authoritative-CFG â€” every
instruction reachable from authoritative/high-confidence edges decodes with
zero holes; (3) runtime â€” an unknown executed instruction is an immediate
fatal diagnostic (PC, module+segment, raw word, edge provenance, CPU
profile, post-relocation digest, last executable-memory writer, I-visibility
epoch). Canonical round-trip: word â†’ decoded â†’ canonical re-encoding, with
alias normalization. A second decoder (PPSSPP/JPCSP) used for differential
audit only.

### D7. Interpreter floor + coverage feedback
The floor reuses the recompiler's decoder per CPU profile (parity by
construction) and mirrors emitter semantics per-op. Stack-neutral
framed-capsule entry. On a dispatch miss it executes the missed code and
**harvests exact basic blocks and outgoing edges** (validated
independently â€” NOT "balanced call subtrees": PSP callbacks, exceptions,
tail calls, scheduler switches, and nonlocal exits make subtree balance
brittle). Clean, validated blocks feed PROMOTE; targets that already exist
elsewhere need AUTHORIZE; bailed/unsafe executions go to INVESTIGATE and
are never auto-promoted. `dispatch_misses.log` + `dispatch_miss_info` over
TCP, checked after every run. Misses are leads; resolution flows back
through the D6 classifier.

### D8. Dual CPU: main + ME, one scheduler, two profiles
ndsrecomp's rules verbatim: one event scheduler; resync at every cross-CPU
boundary (shared-RAM handoff, mailbox/interrupt crossings, any observed
I/O); never sync by frame; never pause/step to compare (rings + the shared
cycle ruler); per-CPU call-return state; cooperative preemption at backward
branches. The ME is a **distinct CPU profile** (D2/D6 tables): shared
decoder framework/emitter/interpreter/scheduler API; its own decode profile
(`mtvme`/`mfvme`/debug ops, VME register bank, no VFPU), context layout,
exception vectors, caches (D3), memory view, reset path. The ME firmware
image is runtime-materialized code through the standard D4 pipeline â€” no
special recompilation path. ME bring-up may need a skeleton before M5 if
the stock boot profile initializes ME hardware.

### D9. VFPU/FPU: architected prefix state; transcribe the hardware
- Prefix state (`vpfxs/t/d`) is **architected state at all times** â€” the
  normal path reads/writes the VFPU control registers in the CPU context.
  Folding a prefix into its consumer is an optimization legal only when the
  translator proves producer and consumer share one compiled block with no
  intervening branch/exception/debug/cosim boundary (PPSSPP's JIT flushes
  "uneaten prefixes" at block exits â€” same conclusion). Interrupts land
  between the pair; plan for it.
- Per-thread lazy VFPU context ownership/save-restore modeled; initial
  matrix contents not assumed defined.
- Transcendentals: hardware-test-derived helpers with **versioned** result
  tables/algorithms â€” the PPSSPP corpus is the best source and explicitly
  incomplete; undefined bits masked only where hardware tests prove them
  undefined. New hardware test vectors via PSPLink when gaps surface.
- Scalar COP1: bit-faithful helper layer, explicit FCSR rounding and
  NaN/zero/denormal handling, rounding-mode changes tracked, **no
  -ffast-math anywhere in guest math**.
- Scalar-faithful C first; SSE lowering later, cosim-gated (M7).

### D10. Timing: one guest-cycle ruler, event-deadline devices
psxrecomp's FAITHFUL_TIMING_PLAN adopted at design time: one shared
per-instruction cycle-cost function for compiled tier AND interpreter
(byte-identical charges); exact block totals with delay-slot ownership;
devices on scheduled event deadlines (GE list/DMA completion, timer match,
vblank ~59.94 Hz); timers computed on demand from the global cycle counter;
222/333 MHz switching is device state. Recompiled code yields into the
scheduler at real kernel sync points; frame pacing derives from the display
device, never instruction counts (segagenesisrecomp busy-wait-parking
lesson). Cache-maintenance operations are scheduling and visibility
boundaries (D3).

### D11. Sharded generated code (build-time AND runtime)
Firmware + game text is far too large for single-TU emission (the
segagenesisrecomp scaling gap, fixed up front):
- **Build-time:** one TU per module (large modules split at function
  boundaries into ~1â€“2 MB TUs), unified dispatch TU, layout TU; parallel
  compilation; `write_if_changed`; `-Wa,-mbig-obj` on MinGW.
- **Runtime:** Layer A shards per captured region through the isolated
  compiler worker (D2), cache keyed
  `cache/<game>/<compiler>/<arch-abi>/cg<N>_<hash>/â€¦` with the machine
  profile in the key; coverage manifests (portable, contributable) separate
  from derived binaries.
- **Codegen-hash staleness guard everywhere:** emitter sources hashed into
  recompiler binary and runtime; shard builds refuse a stale recompiler;
  cache paths carry the hash.

### D12. Observability: always-on rings, TCP JSON, tripwires, no printf
- TCP JSON debug server (dedicated I/O thread, serve budget) on **4390
  native / 4391 oracle** (`debug.ini`-configurable; family port registry;
  n64lle port-collision note heeded).
- Always-on rings from boot: frame ring; **syscall + module-event ring**
  (every syscall dispatch and module load/relocate/link/unload with NID
  resolution â€” the PSP analog of the BIOS-call ring); MMIO ring; IRQ-raise
  choke-point ring (`raise_irq(source, detail)`); **MEâ†”main handoff ring**;
  **cache-op/visibility-epoch ring**; dispatch-miss ring; last-writer
  provenance on watched words. Probes query windows; nothing arms at probe
  time; pause/step never used to sync observers.
- Reverse-debug tiers (`rdb_*`, regen-gated, zero-cost off).
- Runtime tripwires (snesrecomp): shard content claims vs live bytes,
  prefix-state claims (D9), kernel-structure invariants, cache-epoch claims.
- Post-mortem `last_run_report.json` surviving exit/crash/watchdog.
- Screenshot through the debug surface before asserting any visible state.

### D13. Oracles: five instruments, blind spots documented
| Instrument | Trust it for | Blind to |
|---|---|---|
| Interpreter-vs-compiled cosim (cycle-keyed lockstep, shared `cosim_state.c`, four gates incl. fault injection; built at M1) | our two CPU engines agreeing | PSP hardware correctness |
| PPSSPP via `pspref` frontend (dev-only, GPL-separated) | user-visible API behavior, GE streams, frames, audio | kernel RAM/layout/timing (HLE fiction) |
| JPCSP LLE, after `docs/JPCSP_ORACLE.md` qualification | boot sequence, MMIO-ordering leads, module topology | final hardware truth, cache/timing, or unmarked HLE substitutions (mixed LLE/HLE, esp. ME codecs) |
| uOFW | names, structures, control-flow hypotheses | completeness/exact behavior |
| Real PSP over PSPLink | ISA, caches, VFPU, GE, kernel semantics, timing â€” the tie-breaker | easy whole-system introspection |

- **Oracle posture â€” emulator-first, hardware-triggered.** Independence is
  satisfied from day one by two independently-authored emulators run as
  local processes (PPSSPP; JPCSP, Java present). Hardware-derived ground truth
  for represented cases is frozen into the corpora in hand (pspautotests
  `.expected` + PPSSPP VFPU tables). Live PSP hardware is the tie-breaker for
  uncovered cases and emulator disagreements; some of those are current
  CPU/interrupt questions, while others are later ME/cache/GE/timing work.
  `docs/HARDWARE_ORACLE.md` is the sole readiness, queue, blocking-scope, and
  ask-again status source. The independence
  trap still applies to cosim: interpreter-vs-compiled agreement proves the
  two engines match, NOT that they are right â€” a qualified external oracle
  is what catches a shared error.
- **pspautotests is a first-class input** (hardware-derived expected
  outputs â€” 433 `.expected` files, payloads prebuilt as `.prx`); its
  CPU-class payloads run in a bare-metal harness pre-kernel (see M0), then
  through compiled/cosim at M1.
- **Jpcsp is fetched, not yet qualified.** Its built-in headless autotest path
  is HLE, fixed to firmware 6.30, whole-suite-only, and always exits zero; its
  separate 6.61 reboot/LLE path is experimental, mixed with HLE substitution,
  and lacks a structured repeatable trace contract. `docs/JPCSP_ORACLE.md`
  defines the required pinned build, provenance ledger, bounded comparison,
  and repeatability experiment. No Jpcsp observation closes a hardware row.
- The hardware oracle is a **protocol, not ad-hoc tracing**: test_id,
  machine+firmware digests, input seed, ordered event records, defined
  register fields/memory ranges, framebuffer/audio hashes, undefined-field
  mask.
- PPSSPP comparison is narrow: test-owned buffers, relocated module bytes,
  import/export resolution, GE command streams, explicit API outputs,
  frame/audio streams â€” never arbitrary user RAM by write order.
- Cosim hard gate is **structured field comparison + strong incremental
  hash over dirty memory**; FNV only as a quick diagnostic checksum.
- GE dump replay is a permanent test interface: one captured command stream
  runs against hardware-derived buffers, our SW GE, and PPSSPP SoftGPU.

### D14. Licensing & clean-room posture
- Firmware is Sony's: never committed, never shipped. The repo carries
  transforms; the user supplies their own dump. No post-decryption kernel
  snapshots anywhere in the repo (D1).
- KIRK/crypto: clean-room lineage only; no console-unique keys.
- PPSSPP (GPL), JPCSP (GPL), any emulator oracle: dev-only external
  processes, zero linkage into shipping binaries, enforced by CMake target
  separation + a purity audit script.
- Anti-tamper/security checks may auto-pass while computing honest values
  (n64lle sanctioned exception), each instance documented.
- Recompiled output is a build artifact of the user's own dump; release
  repos ship no game or firmware bytes.

---

## 4. What we will NOT do

- **No HLE-first.** No per-NID sceKernel shims as baseline; no
  `call_nid()` syscall lowering. (xboxrecomp + psxrecomp v1â€“v3 postmortems.)
- **No stubs, ever.** Stub-lint is a hard build gate from M0.
- **No second native codegen** (sljit-class). One C emitter; tcc is the
  toolchain-free tier.
- **No hand-edits to generated code.** Fix the recompiler; regenerate.
- **No printf/log-file debugging.** TCP commands and rings only.
- **No interior addresses as walk roots.** Aliases only (but legal block
  roots at runtime).
- **No coherent-by-default memory.** The stale-read idioms are correct
  behavior; the model must not repair them.
- **No in-process runtime compilation.** Isolated worker only.
- **No whole-RAM diffs vs HLE oracles; no full-state-hash-only cosim gates.**
- **No arm-then-capture probes; no pause/step cross-CPU sync.** Rings.
- **No multi-model / multi-firmware until M5 passes on the locked profile.**
- **No Wi-Fi/IR/USB-host emulation.** Device-level "not present."
- **No game-specific hacks in the shared engine.** `game.toml`/spec tables.

---

## 5. P0 â€” the de-risk prototype (before any ABI freeze)

**The single riskiest assumption:** that exact PSP cache visibility can be
made cheap enough for every recompiled memory access (or safely compressed
into choke points). It underlies relocation, code discovery, native-code
invalidation, DMA/KIRK/GE visibility, ME handoff, self-modifying code,
cosim comparison, and scheduler boundaries â€” and has no working precedent
(JPCSP no-ops it).

**P0: cache-coherency crucible** â€” a standalone harness with: main-CPU and
ME executors (cached/uncached), physical RAM, a strict line-accurate
reference cache, a candidate optimized fast-path cache, synthetic DMA and
GE-fetch agents, a cache-op executor, a randomized trace generator, and a
per-observation differential checker. Trace coverage: cached write â†’ device
read before/after writeback; device write â†’ cached read before/after
invalidate; dirty-line vs device-write overlap; main+ME caching the same
line; mixed cached/uncached same-address; partial-line multi-agent writes;
conflict/capacity eviction; D-writeback with absent/delayed I-invalidate;
executable DMA landing then dispatch; cache ops in delay slots/adjacent to
interrupts. Pass criterion: the fast path matches the strict model on every
architecturally visible observation, or detects ambiguity and deoptimizes
before a differing observation. Benchmarks on realistic kernel idioms
(memcpy/memset, context save/restore, relocation loops, GE list building,
audio rings, ME mailboxes). **The emitted load/store ABI is designed from
P0's winner.** Runner-up risk (MMIO/bootstrap breadth for real Init) is
tractable â€” JPCSP demonstrates firmware boot; P0 has no precedent.

---

## 6. Milestones (game-agnostic, hard exit gates)

No partial credit. Every gate is observable through the debug surface.

- **P0 â€” Cache crucible** (Â§5; may overlap M0). *Gate: fast-path cache
  model differentially proven against the strict model; load/store ABI
  chosen from measurements.*
- **M0 â€” Machine profile + executable specification.** Locked 01g/6.61
  profile (D0); physical memory map; functional I/D caches + uncached
  aliases (D3); COP0 exceptions, delay slots, LL/SC; main and ME ISA
  profiles; strict decoder with the three-level gate (D6); bare-metal test
  harness. *Gate: interpreter passes the CPU-class hardware corpus â€”
  pspautotests cpu_alu, lsu, fpu, raw vfpu, and hardware-valid dynamic-code
  sequences â€” plus custom CP0/delay-slot/cache-visibility/LLSC suites. The
  pspautotests icache case is a separate emulator/JIT compatibility gate
  because its inventory says it does not work on a real PSP. All
  authoritative-CFG and executed firmware instructions decode holelessly;
  embedded data inventoried, not misclassified.*
- **M1 â€” Recompiler parity.** The same corpus through the compiled tier;
  interpreter/compiled cycle-keyed lockstep (structured field diff +
  incremental dirty-memory hash); delay-slot exception tests; FCSR + VFPU
  prefix tests; cache-visibility tests; fault injection. No firmware boot
  dependency. *Gate: all four cosim validation gates pass; zero divergence
  over the corpus.*
- **M1.5 â€” Bootstrap + KIRK.** KIRK command/DMA/interrupt tests; PRX
  tag/layout/decompression corpus (multiple decryption paths â€” "KIRK works"
  â‰  one AES command); dump manifest tooling; synthetic handoff checkpoint
  contract and, when optional inputs are present, full-boot differential (D1).
  *Gate: the synthetic path reaches the manifest-backed checkpoint; an
  enabled full-boot path also matches it field-for-field.*
- **M2a â€” Core kernel.** The early chain (sysmem, loadcore, exceptionman,
  interruptman, threadman, dmacman, systimer, iofilemgr, memlmd,
  modulemgr â†’ init entry â€” the uOFW milestone chain; exact set derived from
  the dump's pspbtcnf, never hardcoded). *Gate: idle thread scheduled;
  timer interrupt raised and serviced; real syscall exception round-trip;
  zero unexplained dispatch misses on the defined trace.* (pspautotests:
  intr/threads/sysmem/timers families.)
- **M2b â€” Real Init profile.** Real Init parses the dump's boot
  configuration; every requested module loads or fails exactly as hardware
  (validated vs qualified, repeatable JPCSP-LLE boot traces + PSPLink; see
  `docs/JPCSP_ORACLE.md`). No VSH rendering
  requirement. *Gate: module load/fail sequence matches the oracle traces.*
- **M3 â€” Real PRX lifecycle.** Homebrew PRX (plain ELF first) through the
  real loader: relocation (incl. PT_PRX_RELOC2) + stub linking validated;
  start/stop/unload/reload; same-address-different-content reuse; runtime
  capture â†’ isolated-worker shard compile â†’ next-dispatch promotion;
  mutation/quiescence tests. *Gate: loader/module pspautotests pass; floor
  coverage log empty on second run of the homebrew.*
- **M4a â€” Display.** Display controller, scanout, vblank/hblank timing,
  CPU-written framebuffer, swap. *Gate: framebuffer-blit homebrew renders;
  display pspautotests pass.*
- **M4b â€” GE control plane.** List fetch, BASE/OFFSET, JUMP/CALL/RET,
  SIGNAL/FINISH/END, stall, interrupts, block/image transfer, clears.
  *Gate: GE list/callback/transfer tests pass; GE dump replay harness live.*
- **M4c â€” Primitive conformance.** Untextured primitives, viewport/scissor,
  clipping, depth/stencil. *Gate: exact framebuffer hashes vs hardware
  microtests.*
- **M4d â€” Full software GE.** Textures/swizzle, CLUT, filtering,
  blending/logic ops, fog/lighting, patches. *Gate: remaining gpu test
  categories; dump replay parity vs hardware buffers.*
- **M4e â€” Core real VSH/XMB integration.** The locked profile's real VSH
  chain, resources/fonts, storage, controller and display/GE path execute on
  the interpreter-first LLE machine. *Gate: repeatable visible XMB boot,
  deterministic navigation, and homebrew launch/return through guest firmware.*
  This gate unlocks commercial work. Exhaustive categories/settings/applets,
  suspend/resume, network/peripheral breadth, native cadence and audiovisual
  polish are follow-on gates, not prerequisites. Reached device semantics
  remain mandatory even when their presentation/polish is deferred.

### Historical VSH exploration checklist (2026-08-13; superseded)

The following records a DEV_ORACLE service-substitution experiment. It does
not satisfy the LLE milestones and is not the production boot work queue.
See BOOT_RECOVERY for the active path.

Current local inputs are sufficient to start XMB/VSH inventory work:
`F:\Projects\psprecomp\dumps\firmware661\out\F0\vsh\module` contains
`vshmain.prx`, `paf.prx`, `pafmini.prx`, `common_gui.prx`, and plugin PRXs;
`F:\Projects\psprecomp\dumps\firmware661\out\F0\vsh\resource` contains the
topmenu/system/plugin RCO resources; and `F0\font` contains PGF/BWFON font
assets. The 2026-08-13 M4a display PRX boundary now reaches the clean terminal
`LoadExecForUser:sceKernelExitGame` frontier after presenting and reporting the
visible framebuffer, so the next work should move to VSH inventory instead of
extending that completed homebrew transcript.

- [x] Add a sealed VSH manifest/inventory test for `F0\vsh\module\vshmain.prx`
      and its first-order VSH dependencies, using raw-size/SHA/import/export
      checks before execution. The first probe pins `vshmain.prx` at
      397,158 bytes, SHA-256
      `dd283103f78db14a8bd08c8aa03ecc01807850baed54fb77b3c38ba7ffff712f`,
      entry `0x088135f0`, module `vsh_module`, 40 import libraries
      (501 function NIDs, 7 variable NIDs), and 2 export libraries.
- [x] Build the first bounded VSH admission probe: relocate `vshmain.prx` and
      stop at its first import or unsupported relocation/device boundary with a
      precise module/NID/register report. The first execution stop is
      `scePaf` import index 3, NID `0x03b20f85`, after 67 instructions at
      stub PC `0x08843010`, with `$ra=0x0880adf0`, `$a0=0x08860c44`, and
      `$a1=0x0884aae0`.
- [x] Seal the first provider dependency for that boundary. `paf.prx` is
      pinned at 1,744,980 bytes, SHA-256
      `699413b667199732af0b3cc2379ea65df0c4e2daa7727c6d1bbb757df0160417`,
      entry `0x08837f04`, module `scePaf_Module`, 18 import libraries, and 2
      export libraries; its `scePaf` export table has 1,078 function NIDs, 24
      variable NIDs, and includes the first `vshmain.prx` boundary NID
      `0x03b20f85`.
- [x] Add explicit host-file routing for `flash0:/vsh/resource` and
      `flash0:/font` reads, failing closed for missing/unsupported paths rather
      than synthesizing resources. The `psprecomp::runtime-flash0-host-path`
      helper resolves only those read-only Flash0 subtrees, and
      `psprecomp-vshmain-inventory` pins the local 6.61
      `topmenu_plugin.rco`/`ltn0.pgf` identities.
- [x] Add a minimal debug presenter over
      `RuntimeDisplaySurface::scanout_latched_rgb` so a latched 480x272 frame
      can be inspected directly instead of only exporting PPM/RGB bytes. The
      presenter emits a deterministic top-down 24-bit BMP diagnostic over the
      latched RGB frame and propagates display scanout status fail-closed.
- [x] Keep the first XMB visual probe non-interactive: one VSH frame or a
      precise first visual failure is enough before controller navigation,
      menu audio, suspend/resume, and full cold-boot cadence. The current probe
      pins the precise no-frame failure: `vshmain.prx` stops after 67
      instructions at `scePaf` import index 3 / NID `0x03b20f85`, and the
      debug presenter reports `NoLatchedFramebuffer`.
- [x] Advance the first provider frontier by linking `vshmain.prx`'s `scePaf`
      imports to the local `paf.prx` `scePaf` export table. With PAF loaded at
      `0x08900000`, the old VSH boundary is bypassed and execution now stops
      after 75 instructions at PAF's `ThreadManForUser` import index 31 / NID
      `0x19cff145`, still with `NoLatchedFramebuffer`.
- [x] Service the first PAF ThreadMan boundary enough to continue provider
      bring-up. The probe models `sceKernelCreateLwMutex` by filling the
      documented lightweight-mutex workarea and returning success, then models
      `sceKernelCpuSuspendIntr` by returning a prior interrupt state. The next
      pinned no-frame frontier is PAF's `Kernel_Library` import index 0 / NID
      `0xa089eca4` (`sceKernelMemset`) after 30 more instructions.
- **M5a â€” Commercial loader gate.** Encrypted commercial EBOOT accepted,
  real decryption path, user entry reached, first syscall completes.
- **M5b â€” First rendered commercial frame.** A title not requiring full ME
  media before rendering. *Gate: first in-game frame matches PPSSPP
  visible-surface + GE dump replay.* Thin per-game repos
  (`game.toml`, seeds, `psprecomp.pin`) begin here.
- **M6a â€” ME foundation.** Reset/boot/halt/interrupts; ME firmware
  execution through the standard pipeline; ME-specific opcodes; mainâ†”ME
  visibility + cache-maintenance tests; mailbox/event scheduling. (Skeleton
  earlier if the boot profile initializes ME hardware.)
- **M6b â€” Audio + media.** Audio hardware, SAS, Atrac, MPEG, ME-assisted
  codec paths. *Gate: audio-stream hashes; in-game BGM + an FMV correct in
  a commercial title.*
- **M7 â€” Optimization.** VFPU SSE lowering (cosim-gated), native GE
  backend, larger scheduler quanta, cache fast paths, shipping runtime
  compilation. *Gate: sustained full-speed gameplay at native timing;
  dispatch misses zero across a full session.*

### Scope-cut policy when the schedule slips
**Cut first:** multi-model; 6.60+6.61 duality; full pre-IPL/NAND as default
boot; shipping runtime compilation (keep interpreter tail); GE rasterization
beyond the test subset; full ME codecs; peripheral breadth outside the defined
XMB inventory.
**Never cut:** functional cache visibility; exception/delay-slot
correctness; real loader/linker behavior; native-cache validation;
interpreter/compiled cosim; deterministic scheduler boundaries;
hardware-test automation.

---

## 7. Repo layout & conventions

```
F:\Projects\psprecomp\                  workspace root
  psprecomp\                            core framework (this repo)
    PLAN.md                             this document
    CLAUDE.md  PRINCIPLES.md  DEBUG.md  TCP.md        (constitution, M0)
    recompiler\                         C++ CLI: psprecomp-fw / psprecomp-game
    runtime\                            C99/C++17 engine + runtime.cmake
    generated\                          firmware output (gitignored)
    tools\                              regen, cosim coordinator, miss collectors,
                                        pspref frontend, hw-oracle protocol,
                                        purity audit, crucible (P0)
    docs\                               EXECUTION_MODEL, CACHE_VISIBILITY,
                                        DYNAMIC-CODE (PRX), TIMING, COSIM_ORACLE,
                                        VFPU, ME, GE, BOOT_HANDOFF
  <Game>Recomp\                         thin per-game repos (from M5b)
    game.toml  seeds\  psprecomp.pin  CMakeLists.txt
```

Naming (family registry): recompiler tools `psprecomp-fw`/`psprecomp-game`;
runtime target `psp-runtime`; oracle frontend `pspref`; cosim target
`psp-cosim`, guard `PSP_COSIM`, coordinator `tools/psp_cosim.py`;
reverse-debug guard `PSPRECOMP_REVERSE_DEBUG`; ports 4390/4391; miss log
`dispatch_misses.log`. A `PSP/` folder is contributed back to
`recomp-template` (CLAUDE.md, PRINCIPLES.md, DEBUG.md, TCP.md +
`DIFFERENTIAL-COSIM-PROPOSAL.md` in the house skeleton) once M2a proves the
shapes.

---

## 8. Remaining risks & open questions

### Parked 2026-08-01 â€” verified state, with 2026-08-09 burndown updates

Measured or read directly, not inferred. Recorded here because a later reader
would otherwise have to rediscover each one.

- **P0 is open, and the shipping memory ABI is not its output.** The crucible's
  own README states "P0 remains open" and lists eleven items required "before an
  ABI can be frozen". Its ABI-comparison benchmarks (`psp-cache-crucible-bench`,
  `psp-cache-emitted-bench`, `psp-cache-block-lease-bench`) are `add_executable`
  only, registered with **no** `add_test`, so the numbers meant to *choose* the
  ABI are run by hand and can rot without failing a build. The crucible labels
  its own result "compile-time selection evidence, not a final ABI decision",
  and provisionally favours a block-lease design. The ABI in
  `compiled_runtime.h` today is the one-guarded-call-per-access baseline those
  benchmarks measure *against*. The admission tranches below added rows under
  that ABI; they did not freeze it. Â§5's claim that the ABI "is designed from
  P0's winner" describes intended sequencing that has not happened.
- **One P0 trace class remains absent, and candidate ambiguity coverage is
  narrow.** The 2026-08-09 slice added transactional, pre-effect deoptimization
  for crossing cached scalars, exact one-replay enforcement, nonzero randomized
  differential coverage, and visible benchmark counters. This proves the
  structural fast-path guard inside the configured model; it does not resolve
  provisional geometry/replacement behavior or freeze the ABI. Crucible
  strict/candidate traces cover structural `CacheOperation` visibility and
  deoptimization, not CPU delay-slot or IRQ scheduling; the M0
  interpreter/runtime/captured-dispatcher tests now cover those frontiers
  (one pre-effect barrier, zero CACHE retirement, due-event/eligible-IRQ
  precedence). None of this identifies a CACHE selector or resolves hardware
  cache-state/cross-agent semantics.
- **There is no production build yet, and that is deliberate rather than
  broken.** `recompiler/CMakeLists.txt` and `runtime/CMakeLists.txt` do not
  exist, so the `psprecomp-fw`, `psprecomp-game`, and `psp-runtime` targets the
  root `CMakeLists.txt` requires are absent. This is staged, not rotted: the root
  file checks for each subdirectory file *before* adding it and fails with a
  named `FATAL_ERROR` if full mode is requested without it, and `build.ps1`
  defaults to `PSPRECOMP_FOUNDATION_ONLY=ON`, which is why everything builds and
  the suite passes without touching that path. The project still consists of
  foundation libraries plus tests, with no machine boot loop. A 2026-08-09
  DEV_ORACLE topology probe now owns a locked profile, memory, CPU contexts,
  scheduler, interpreter, watchdog, and non-destructive report for one exact
  three-word sealed input. A separate DEV_ORACLE host-loader session now pins
  the real `icache.prx` raw and canonical relocated identities independently,
  transfers its loaded image through the sealed `MemoryAdapter`, and retires
  31 instructions before the exact unserviced `ThreadManForUser` CreateThread
  import. Its inspection API exposes copied metadata only, and unhandled
  scheduler events reject before effects. These close lifecycle and real-PRX
  pre-execution seams. A separate shipping-core primitive now authenticates and
  atomically admits the source-owned no-import lifecycle PRX into already-sealed
  memory at a scheduler-certified quiescent frontier, recording a fresh module
  instance/epoch. It still does not execute that module or provide resident
  linking, imports, module threads, guest LoadCore, unload/reload, compiled
  promotion, the missing loader-owned `psp-runtime`, or production target
  topology.
- **The first generated-manifest dispatcher bridge now runs, but remains
  test-scoped.** The 2026-08-09 opt-in corpus route imports the generated,
  versioned `cpu_branch` manifest through the data-only registry, verifies it
  against the SHA-256-pinned prepared artifact, and drives
  `SingleMainCompiledDispatcher` beside the interpreter through all nine sealed
  output services. Cycle-keyed checkpoints, exact post-service comparisons,
  identity rejection, budget boundaries, and a faulty-adapter divergence are
  tested. This completes the smallest pre-M1 integration experiment; it is not
  a production machine loop, general manifest discovery path, or whole-corpus
  M1 parity claim. Generated execution is still reached through the corpus
  harness, and broader compiled-tier admission remains open.
- **Trapping ADD/SUB landed, replay verified** (merged from
  `wip/trapping-arith-replay`). The interim failure was a fixture gap rather than
  a defect, and is worth remembering as a diagnostic pattern: the captured fetch
  is only attempted while dispatch is claimed, so a fixture that enabled capture
  without enabling dispatch skipped capture *silently*, the guarded operation
  correctly took its no-capture terminal branch, and the attestation correctly
  refused a capture it had never been handed. Three components each behaving
  correctly produced a failure that looked like a defect in the newest one.
  The attestation's overflow re-derivation is defence in depth, not the sole
  barrier: mutation testing shows removing it survives, because the
  attested-reason check already blocks every externally reachable path.
- **Two decisions await a human.** `BREAK` in a branch delay slot is a
  block-shape question, not missing machinery â€” the runtime already sets `EPC` to
  the owning branch and `Cause.BD`. The 128-instruction block bound blocks one
  real, complete function whose terminal sits nine words past it; the window and
  the bound must move together.
  Both were resolved on 2026-08-21: delay-slot SYSCALL/BREAK are admitted by the
  general grammar (SYNC stays refused as a delay by design), and the bound moved
  to 256 across all seven literal copies, clearing the one predicted root.
- **The 128 bound, costed.** It is six independent literal copies, not one shared
  constant: `c_emitter.cpp` at the `kMaximumInstructionCount` definition, its
  rejection message, the prefix planner's growth cap and its `needs_more_words`
  arithmetic; `rooted_block_planner.cpp` in both the root and child window
  computations; and `tools/baremetal/block_topology_census.py` in Python, which
  cannot share the C++ constant. It is **not** ABI-visible â€” neither
  `PspCompiledBlockV1` nor `PspCompiledExitV1` carries an instruction count â€” so
  this is a constant change, not a struct bump. Nothing in the emitter is sized
  per-instruction, so there is no overflow risk; generated functions simply get
  proportionally longer. Three tests pin it, including whole-corpus aggregate
  counts in the Python census test that must be regenerated rather than
  hand-edited. Measured payoff: **exactly one additional plannable root**, since
  the only other window-exhausted root is a placeholder blob no bound reaches.
  Recorded so the decision is made against the real number rather than an
  intuition that it unlocks a class of functions.

1. **P0 outcome unknown** â€” if no fast path survives the crucible, the
   fallback is region-scoped strict modeling (scratchpad/kernel RAM strict,
   user RAM protocol-fast with deopt guards); that trade is decided by
   measurement, not assumption.
2. **MMIO breadth before M2b** â€” the amount of device modeling real Init
   demands is discovered, not known; JPCSP-LLE traces bound it. Mitigation:
   M2a is deliberately pre-Init.
3. **VFPU spec gaps** â€” the corpus is incomplete; budget a PSPLink
   test-vector campaign when M1 prefix/denormal tests surface holes.
4. **GE remains the long pole after M4b** â€” M4c/M4d are the elastic phases;
   scope-cut policy applies (test-subset rasterization first).
5. **ME documentation sparsity** â€” real-hardware traces are the only
   trustworthy oracle for ME timing; keep ME work behind the standard
   pipeline so fidelity is incremental.
6. **Savedata/DRM per-console material** â€” n64lle sanctioned exception
   (auto-pass computing honest values), each instance documented.
7. **64 MB models / PSP Go / 6.60** â€” explicitly deferred (D0).

---

## 9. Reading list

- Family: `psxrecomp/psxrecomp` â€” `docs/EXECUTION_MODEL.md`,
  `docs/ARCHITECTURE.md`, `CLAUDE.md`, `docs/overlay-recompilation-design.md`,
  `docs/internal/COSIM_ORACLE.md`, `docs/internal/FAITHFUL_TIMING_PLAN.md`,
  `TCP_COMMANDS.md`; workspace `SLJIT.md` (retirement reasoning);
  `recomp-template` â€” `PRINCIPLES.md`, `DISCOVERY-ALIASING.md`,
  `DIFFERENTIAL-COSIMULATION.md`, `DIVERGENCE-INSTRUMENTS.md`,
  `ENHANCEMENTS.md`, `NES/` (house style);
  `gcnrecomp/docs/DYNAMIC-CODE.md`; `n64recomp` `COVERAGE.md` +
  `FRAGMENT_TIERS.md`; `ndsrecomp` `PRINCIPLES.md` +
  `docs/scheduler_design.md` + `docs/dispatch_architecture.md`;
  `segagenesisrecomp` `COSIM.md` + `m68k_interp.h`; `snesrecomp`
  `docs/MULTI_TIER.md` + `docs/TRIPWIRES.md`; `n64lle` `HANDOFF.md` +
  `docs/COSIM_PROTOCOL.md`; `xboxrecomp/ARCHITECTURE-REVIEW.md`;
  `cdirecomp` (OS-9 module/syscall model).
- External: uOFW (6.60 kernel decompilation + loader/loadcore docs);
  pspautotests (esp. cpu/, kernel/, gpu/ trees); JPCSP source (LLE boot,
  syscall exception model, ME notes); PPSSPP (VFPU hardware-test docs, JIT
  prefix handling, SoftGPU as comparison target); PSPSDK headers + NID
  databases; libkirk lineage; PSPLink.

---

## Appendix A â€” review provenance

External design review conducted 2026-07-13 in the ChatGPT "Recomp" project
(two rounds, Extra High reasoning, web/GitHub-sourced). Round 1 identified
the five structural corrections (cache visibility, machine profile,
segment-vector relocation, ME profile, syscalls-as-exceptions) plus the
milestone restructure and the JPCSP-LLE/pspautotests oracle additions.
Round 2 froze: line-accurate cache as the authoritative model with epochs
as acceleration only (P0 crucible mandated before ABI freeze); the M0
pspautotests gate and three-level decoder gate; the
template-plus-specialized-instance Layer B architecture with firmware-wide
AOT as cache prewarming; and named the fast-cache assumption as the
project's single riskiest, to be prototyped first.

---

## Appendix B â€” Required inputs (Bill of Materials)

Everything the project consumes end-to-end, by source. Three classes:
**[USER]** you must supply (physical/legal blocker â€” never committed);
**[FETCH]** open-source, gathered into gitignored `refs/`;
**[MAKE]** written or generated by us. Status as of 2026-07-13.

### B.1 User-supplied blockers â€” the only things that gate progress

- [x] **6.61 firmware â€” SATISFIED via the official Sony updater** (preferred
      over a console `flash0` dump: version-exact, model-agnostic, publicly
      distributed). Source: `661.PBP` = "PSPâ„¢ Update ver 6.61" updater
      (verified via PARAM.SFO). Extracted 2026-07-13 with `pspdecrypt` (see
      B.2) to `dumps/firmware661/out/` (gitignored, 456 files / 54 MB):
  - [x] `F0/kd/*.prx` â€” 188 kernel modules. Boot-critical set all present
        (sysmem, loadcore, exceptionman, interruptman, threadman, dmacman,
        systimer, iofilemgr, `memlmd_01g`, modulemgr, init, `loadexec_01g`),
        plus `ge.prx`, `me_wrapper.prx`, UMD stack (isofs/umd9660/umdman/
        umdcache), media (mpeg*/sc_sascore/libatrac3plus).
  - [x] `F0/kd/pspbtcnf.bin` â€” 01g boot config (+ per-model 02gâ€“11g
        variants). The M2 module list is derived from this, not hardcoded.
  - [x] `PSARDUMPER/kkeys_nandipl_01g.bin` â€” per-model NAND IPL keys
        (bonus; supports the opt-in full-boot path).
  - NOTE: the updater ships all models' per-model modules
        (`display_01g`â€¦`_11g`, `codec_01g`â€¦, `memlmd_01g`â€¦); we select the
        `_01g` variants per D0. VSH/font/data dirs are present but empty in
        the updater (user-config; synthesized, not needed for LLE boot).
        Firmware bytes remain gitignored (D14).
- [ ] **[USER, DEFERRED to M5] One commercial UMD dump (ISO/CSO)** â€” a
      well-behaved title that renders before requiring full ME media
      playback (M5b gate). Provides the encrypted `EBOOT.BIN`, ISO9660 fs,
      `PARAM.SFO`. **Gated behind the full firmware stack** (its EBOOT is
      KIRK-decrypted and loaded by the recompiled kernel loader â€” needs
      M2 kernel boot + M3 loader + M4 GE first), so it is NOT an early
      dependency. The first headline milestones (P0â†’M4) use only firmware +
      homebrew; the project is explicitly fine with no commercial game
      until M5. Place under `dumps/games/` (gitignored) when the time comes.
- [ ] **[USER, AVAILABLE AFTER PREPARATION] Real PSP-1000 + PSPLink** â€” the
      physical device is confirmed and its XMB reports 6.60 ME-1.6. That CFW
      now connects through PSPLink 3.2.1 and `libusb0`; the transport record is
      captured, while a known-payload PRX round trip and exact profile digest
      remain pending. It is not an exact 6.61 firmware boot oracle or a global
      blocker. Existing corpora and independent emulators permit work on
      represented surfaces, but do not waive hardware gates for uncovered
      semantics. `docs/HARDWARE_ORACLE.md` remains authoritative.
- [ ] **[USER, optional] Pre-IPL dump (~4 KB, 01g) + NAND/IPL** â€” only for
      the opt-in full-boot validation path (M1.5). Default synthetic handoff
      does not require it.

### B.2 Open-source references â€” fetched into `refs/` (gitignored)

- [x] **[FETCH] uofw** â€” `refs/uofw` (11 MB). 6.60 kernel decompilation +
      `src/{ipl,kd,kirk,preipl}` â€” boot chain, kernel modules, KIRK, and
      pre-IPL notes all present. Discovery/boot-chain annotation. (M0/M2)
- [x] **[FETCH] pspautotests** â€” `refs/pspautotests` (153 MB). M0 CPU corpus
      confirmed present: `tests/cpu/{cpu_alu,fpu,lsu,vfpu,icache,crash}`;
      kernel/gpu trees for later. First-class gate input. (M0â€“M4)
- [x] **[FETCH] pspsdk** â€” `refs/pspsdk` (7 MB). SDK headers, NID names,
      homebrew samples (source for M3/M4 test binaries once a toolchain
      exists).
- [x] **[FETCH] ppsspp** â€” `refs/ppsspp` (145 MB, no submodules).
      Visible-surface oracle source, `Core/MIPS/MIPS*VFPU.*` +
      JIT prefix handling, SoftGPU as GE comparison. GPL, dev-only, never
      linked into a shipping build. (M1/M4/M5)
- [x] **[FETCH] jpcsp** â€” `refs/jpcsp` (243 MB). LLE boot-trace oracle:
      documented 6.61 firmware boot, syscall-exception model, ME notes.
      GPL, dev-only. (M1.5/M2)
- [x] **[FETCH] pspdecrypt** â€” `refs/pspdecrypt`, built to
      `pspdecrypt.exe` (gcc/MinGW, `-lz -lcrypto`). Decrypts PRX/PSAR/PBP/IPL
      and extracts firmware updaters; used to produce the B.1 firmware tree.
      **Bundles `libkirk`** (AES/SHA-1/ECDSA/bn/ec/kirk_engine + amctrl) â€”
      the clean-room KIRK reference the B.4 [MAKE] item builds on.
- [ ] **[FETCH] NID â†’ name database** â€” sourced from uofw/ppsspp/jpcsp/pspsdk
      trees above (no single canonical repo; assembled at M0).
- [ ] **[FETCH] PSP hardware documentation** â€” PSP developer wiki / PSP-SPX
      equivalents (memory map, cache geometry, GE registers). Reference,
      not a build input.

### B.3 Toolchains â€” installed on the dev machine

- [x] **host C/C++**: gcc (MinGW), cmake, ninja, make, git â€” present.
- [ ] **tcc (TinyCC)** â€” the toolchain-free shard tier (D2/D11). Build or
      vendor; bundled beside shipping binaries. Absent â€” to install.
- [x] **pspdev / PSP toolchain (mips-allegrex gcc + PSPSDK)** â€” an exact
      Linux/amd64 `pspdev/pspdev:v20260701` container manifest and its PSPDEV /
      PSPSDK source revisions are pinned in
      `tools/psp/m4a_fixtures/toolchain.lock.json`. The source-owned
      no-import lifecycle and CPU framebuffer-writer fixtures reproduce under
      that digest without installing a host toolchain. This provides build
      tooling; it does not provide display MMIO/timing, PSP service behavior,
      or a rendered frame.
- [ ] **rabbitizer** (MIPS disassembler) â€” decoder-parity differential
      audit (family uses it). Absent â€” vendor into `recompiler/lib/`.
- [ ] **Ghidra + MIPS** â€” RE/annotation (template `GHIDRA.MD`). Absent â€”
      optional, install when hand-RE is needed.

### B.4 Written / generated by us â€” no external dependency

- [ ] **[MAKE] Clean-room KIRK implementation** â€” AES/SHA-1/ECDSA/key-derive
      device. **Reference in hand:** `refs/pspdecrypt/libkirk` (draan
      lineage) already decrypts 6.61; the runtime KIRK device adapts it as a
      scheduled MMIO device (D3 cache-visible, interrupts, DMA). Public
      command keys baked in; no console-unique keys, no committed keys (D14).
      (M1.5)
- [ ] **[MAKE] Bare-metal test harness** â€” extracts pspautotests CPU
      payloads to run pre-kernel (M0), then through compiled/cosim (M1).
- [ ] **[MAKE] Homebrew test binaries** â€” hello-world PRX (M3),
      framebuffer-blit (M4a), GE cube (M4b): buildable with pspdev or
      downloadable prebuilt. No licensing issue. Source-owned no-import
      lifecycle and CPU-only framebuffer-write seeds now build reproducibly;
      the framebuffer seed also executes through the opt-in admission lane to
      its post-store VRAM boundary with cache/VRAM witness coverage and a
      latched deterministic PPM over physical VRAM. It still neither performs
      nor claims a display-buffer swap. Import execution and the display/GE
      fixtures remain open.
- [ ] **[MAKE] Memory Stick image** â€” a host directory / FAT image standing
      in for the stick (savedata). Generated, not obtained.
- [ ] **[MAKE] The recompiler + runtime + P0 crucible** â€” this project.

### B.5 Legal / sensitivity note (D14)

Never committed to any repo: firmware bytes, decryption keys (incl. public
KIRK keys â€” kept in code, not as data files), and game content. `.gitignore`
excludes `dumps/`, `*.prx/*.bin/*.iso/*.cso/*.pbp`, `flash0*`, key/idstorage
patterns, and `refs/`. The user supplies all dumps locally; the repo carries
only transforms and code.

**Net blockers on the critical path (updated 2026-07-16):**
- ~~firmware~~ â€” **SATISFIED** (6.61 updater extracted; â†’ M1.5 unblocked).
- real PSP + PSPLink â€” **PHYSICALLY AVAILABLE; PREPARATION PENDING.** It is
  not a global blocker. Exact rows or gates wait only at the thresholds in
  `docs/HARDWARE_ORACLE.md`; unrelated work continues.
- ~~commercial UMD~~ â€” **DEFERRED to M5** (gated behind full firmware boot).
- **No global external blocker prevents continued P0â†’M4 work.** Named
  hardware-specific acceptance gates remain. All of B.2 is fetched;
  the pspautotests conformance payloads are prebuilt (no toolchain needed
  to *run* them). B.3/B.4 are install/build tasks; the pspdev toolchain is
  needed only to *build new* homebrew (M3/M4), and many samples are
  downloadable prebuilt.
