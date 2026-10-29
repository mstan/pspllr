# PSPLLR runtime ownership and native CPU checkpoint

October28,2026. [PLAN](../PLAN.md#next-execution) is the sole queue and burndown;
`beads-tud.30.17` owns runtime adoption/selection and `.30.16` owns optimization
qualification under campaign `beads-2wy8.1`.
The bounded review/PR checkpoint is `beads-ryld`.
[Structured evidence](reference-results/PSPLLR-CPU-POLICY-20261028.json).

The owner-facing MMX preview was a modified PPSSPP application. Generated AOT
code and its coverage were real; the standalone runtime did not run the game.
PSPLLR now owns product identity and execution policy. Substantial licensed
donor reuse is allowed. This checkpoint does not claim the donor frontend has
been replaced or the desired runtime architecture is complete.

| Component | Demonstrated position | Remaining obligation |
|---|---|---|
| Static CPU | 68,550-site candidate runs99.839769% of route07 guest CPU instructions natively | Owner accepts above99.5% for this route; stop coverage conversion, retain0.160231% interpretation explicitly; no runtime-ownership/whole-game claim |
| CPU admission | Normal selection `aot-with-residual`; optional fail-closed `aot-only`, developer `capture` and CPU `reference`; JIT/IR drivers rejected | Validated game binary07 is `capture`; the new normal-policy name has host control-flow coverage, not another game run |
| Native HLE | Adopted donor kernel/HLE is the current implementation; new static syscall bridge calls its real service dispatcher | Explicit native-default/coherent LLE opt-out is unavailable; no whole-game counterpart claim |
| Runtime state | AOT operates on the donor's existing CPU/memory/kernel/scheduler domain | Deliberate PSPLLR component/ABI adoption and owned entry/configuration; no second kernel or allocator alongside it |
| Renderer/audio/platform | Substantial donor implementations remain; D3D11 and working software builds preserved | Combined-boundary correctness, matched per-consumer performance, audio/A-V, portable/licensed delivery |
| LLE floor | Bounded original-firmware references exist; own strict runtime remains pre-kernel | Runnable counterparts for the selected combined operations; final comparison remains required and deferred |
| Presentation | Producer now selects a PSPLLR game caption; historical donor launch identity is retained | Caption is not frontend ownership. No new desktop build/window validation or owner handoff is claimed |

The original37-row catalog has1 completed bounded historical GoW correction,
18 partial rows,14 open rows and4 parked GoW rows. It mixes optimizations,
contracts, functionality and delivery. The added ownership/native/LLE packages
retain open architecture/performance obligations despite accepted A2 coverage.
See PLAN's ledger for precise scope; neither deferred
work nor inherited C++ counts as a completed optimization.

## CPU policy proof

`pspllr-headless-06` builds with68,399 static sites including the selected VFPU
bindings. A reserved muted fresh run rejects the first uncovered syscall at
`0x089a526c`, records **zero interpreter dispatches**, exits with code1, and
requires no forced child termination. This is an intentional coverage rejection,
not a playable AOT-only pass. The raw route status remains Failed.

Rejection initially closed the debug socket before the runner could retain its
cause. An explicit bounded terminal JSON report now survives normal teardown;
the existing debugger also exposes `pspllr.cpu.policy`. The runner verifies
owner/mode/count identity, rejects hidden interpretation in AOT-only mode and
retains actual rejection/exit evidence. Missing or corrupt reports cannot pass.

Root reproduced35 focused host methods, including compiled actual transformed
loop/stepping/backend control flow, linked policy symbols, terminal reports with
and without an output path, and a removed-fast-gate rejection fault. The syscall
spy checks the hash-verified donor continuation against emitted code for ordinary
and delayed calls, reschedules, errors and callbacks; six control-flow faults
are rejected. Memory/timing/service spies are declared mocks. These tests are
integration evidence, not independent original-firmware LLE agreement.

Independent review caught a legacy CLI regression: supplying only a base build
must still produce a utility overlay without AOT policy. That path is restored;
two CLI checks cover base-only and normal AOT selection. The base-only check
also rejects the original regressed commit. No donor source cache is changed
by these isolated CLI tests.

Root also regenerates and verifies retained headless02, desktop02, strict06 and
capture07 source/dependency/executable identities. Frozen policy helpers are
loaded from their pinned overlay so changing the current policy default does
not invalidate those retained builds. None of these checks launches a game.

## Static binding and residual evidence

The accepted `route-pspllr-capture-07` follows the unchanged route03 startup,
New Game and highway inputs through110guest seconds. It exits0 with14 images,
**1,257,780,310 native /1,259,798,896 total instructions (99.83976918804984%)**,
and2,018,586 interpreted (0.16023081195016%). CPU profile records have no code
misses or dropped/saturated/outside-RAM entries. The terminal process count is
2,023,991 because it includes execution after the final profile checkpoint;
that count is not the route coverage denominator.

The owner explicitly accepts coverage above99.5% here and directs moving on.
No further VRAM or runtime-code coverage work is queued. The accepted residual
does not waive HLE opt-out, owned runtime, boundary correctness, performance or
the deferred final LLE comparison. Strict `aot-only` remains useful diagnostics.

Eleven of14 PNG files match route03 byte for byte. The three differing pairs
(14/28/80guest seconds) were visually reviewed:14 shows the real save timestamp;
28 and80 retain the title and highway scene respectively. No full-image equality
or renderer-equivalence claim is made for those three. This reserved, muted,
profiled capture is functional evidence; its54.266-second wall time includes
the observer and is not a matched performance result.

The frozen route03 contains1,259,798,893 guest CPU instructions, of which
1,239,723,990 are native and20,074,903 interpreted. Root independently reproduced
the weighted audit:

| Residual class | Instructions |
|---|---:|
| Reached VFPU operations | 16,427,503 |
| Captured syscall continuations | 1,628,817 |
| Interpretation at compiled sites | 1,448,996 |
| Runtime code outside captured modules | 569,587 |

The VFPU emitter statically binds constant words to13 named donor primitives
covering17 reached families/126 reached PCs. It never calls a CPU opcode
dispatcher. The primitives retain operand extraction, prefix/overlap/memory and
numerical semantics; this is not whole-job HLE or direct host SIMD specialization.
The native syscall emitter preserves original delay/PC, rounding, post-call
cycle charging and rescheduled state through `CallSyscallWithPC`. Native service
lookup remains distinct from CPU interpretation. No performance win follows
from either source change alone.

Data rejection counters describe attempts, often repeated after a successful
native prefix. They cannot be equated to retired interpreted instructions.
Capture-only diagnostics retain64 bounded sites with actual first/min/max
guarded-span addresses, widths, alignments, attempt/drop counts. Profiling must
be enabled; production builds omit this observer. Merge operations can pass
an aligned span start rather than their original effective address. A sampled
address or its range does not establish every accessed memory domain. Route07
has2,897,907 observed attempts,64 used rows and8 dropped attempts; those address
records are partial even though the CPU instruction profile is complete.

The runner can also retain at most8 explicitly selected reached main-RAM pages,
with a128-variant bound. These are paused-memory observations, not an execution
word trace. They supply missing runtime-code inputs without inferring private
trampoline words from donor source shapes. Unknown/changed native code is not
admitted; the selected CPU policy determines interpretation or rejection.
Route07 retains12 page variants. These and the optional audit notes are retained
for future evidence, not an active CPU conversion task.

Private evidence is retained beneath
`G:/Temp/Codex/psprecomp/mmx-native-20261028`, including failed intermediate
attempts, source/build/pool receipts and semantic-spy logs. Original firmware,
game code, generated translations, binaries, captures and saves stay private.
The nine parked WIP files retain their checkpoint hashes. No owner desktop
session or hardware was controlled, and no new visible launch occurred.
