# Native run-loop boundary inlining: rejected experiment

Catalog6 / `beads-tud.30.16.2`, campaign `beads-2wy8.1`.
Retain guarded native26. The private native28 inlining experiment completes the
bounded MMX workload but establishes no dependable performance benefit. It adds
16,569,344 executable bytes (46.22%) and about8MiB of peak resident memory.
The experimental production-generator edits are removed; no success PR or
default promotion is warranted. Fresh validation of this disposition is pending.

One current-native26 attribution run selected existing `Before` and `Advance`
scaffolding as a useful lead. A private sampler accepted only the explicit
owned PID and exact image, used its matching frozen PDB, and collected171
activity-triggered stacks with0 failures. The EmuThread accrued3.390625 CPU
seconds; leaf counts included29 in `Before` and20 in `Advance`. Its179.9ms of
total thread suspension, coarse CPU-delta trigger and possible wait-after-work
bias make these diagnostic counts, not precise exclusive CPU shares or a speedup.
The sampler passed a known hot-function fixture and wrong-image/zero-PID rejection
controls. No administrator privilege, global trace, owner process, desktop,
device or PSP hardware was used.

Native28 applies MSVC inlining hints to those two existing helpers, with an
ordinary portable-inline fallback. Normalizing the hints yields the exact
native26 translation unit, including every helper body, validity/debug check,
cycle charge, delay-slot and scheduling operation and all68,550 sites. The other
32 generated files are identical. The candidate builds successfully in1122.25
seconds. Build time alone is not its rejection reason.

Four fresh, serial, capacity-reserved MMX36-second startup/movie/title prefixes
use identical input/configuration, D3D11 and two-logical-CPU affinity, muted with
complete PCM capture. The same frozen measurement runner executes A/B then B/A
without the sampler or instruction profiler.

| Sample | Package | Process CPU seconds | Host seconds with observer | Peak resident MiB | Boot-ready seconds |
|---|---|---:|---:|---:|---:|
| A1 | native26 | 3.781250 | 4.031 | 432.262 | 0.766 |
| B1 | native28 | 3.906250 | 4.250 | 440.410 | 0.640 |
| B2 | native28 | 4.656250 | 5.235 | 439.582 | 0.844 |
| A2 | native26 | 5.390625 | 5.594 | 432.320 | 0.547 |

Process CPU/host intervals start at paused ready entry and end at the last paused
checkpoint, including matched debugger observations. Memory is queried before
the RAM witness, outside the CPU interval. Boot-ready includes debugger connection
and is not isolated startup latency. Whole-harness time includes the later RAM
observer/teardown and is not used as runtime cost.

CPU changes are+3.31% and-13.62%, with substantial baseline variation; host-wall
direction also reverses. Treat the result as **neutral/inconclusive**, with
neither a proven speedup nor a proven reproducible runtime regression. The larger
binary and resident cost have no demonstrated return. Reassess architectural or
whole-job opportunities instead of continuing local inlining-hint tuning.

All runs exit0 with complete entry/CPU reports and matching guest time, ticks,
PC and clock at all six checkpoints. PCM is identical across all four. Each pair
matches five PNGs; the14-second animation differs, including across baselines.
The first pair matches the entire32MiB RAM hash; the reverse pair and baseline
repeat vary. That variation is retained and undiagnosed. All four report exactly
1,641,655 interpreter dispatches at36seconds and1,647,022 at process exit. No new
coverage percentage, full determinism or independent LLE agreement is claimed.

Root regenerates native26 and the exact rejected28 using its private frozen
renderer/helper closure, rehashes prior original-library/window builds and
rechecks all nine parked WIP hashes, unopened window13 and canonical gates.
Production generator/test bytes again match reviewed6f84592; the untracked
experimental helper is removed after its frozen copy is verified. Only the
exact matching rejected AOT source in the shared cache is restored to26.
The frozen candidate, sources, helper, raw routes, reservations and PDB remain
private for review and future attribution. No new game/window/device run or merge
is required to inspect this evidence. Native saves, genuine XMB and GoW remain
preserved. Final LLE comparison is required/deferred; catalog6 stays **Partial**.

The [machine-readable receipt](reference-results/PSPLLR-NATIVE-BOUNDARY-COST-20261029.json)
retains identities, raw samples, observer limitations and the rejection. There
is no next item until a fresh validation-only agent confirms the disposition.
