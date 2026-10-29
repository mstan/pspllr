# PSPLLR: skip disabled instruction diagnostic calls

A5 catalog18 / `beads-tud.30.16.10`, campaign `beads-2wy8.1`.
Native42 removes the disabled profiler/observer callback from the AOT hot path.
Both matched MMX pairs use less prefix CPU: **26.70% and12.14% lower**; host
elapsed with observations is27.48% and10.56% lower. Baseline variation is visible,
so these are bounded route results, not universal percentages or interactive FPS.
Root and fresh final review pass; [PR9](https://github.com/mstan/psprecomp/pull/9)
exact head/base/all14 blobs is verified open/unmerged.

New owned builds select `guarded-instruction-diagnostics-v1`. At every existing
instruction, call the unchanged profiler only when profiling or observation is
active. Preserve the original post-call counter gate because Observe may change
flags. Preserve Observe before Media Engine profile suppression and fresh reads
at each instruction. Historical runtime descriptors without this field retain
the original calls. The selected helper is frozen with the build.

The35-source candidate changes only the68,550 original call/count boundaries in
`NativeXmbAot.inl`; reversing that delta restores the complete native37 source.
All34 other files and the actual profiler body are exact. Live word/data/Before/
Advance guards, cycles, delays, interrupts, callbacks, continuation and the
accepted CPU residual policy are unchanged. No interpretation conversion or
force-inline/layout package is involved. Retained72/828 profiler leaf samples
selected this work; they do not measure exclusive CPU share or a speedup.

83 host methods pass without skips. New compiled fixtures execute the actual
profiler and old/new boundaries across1,536 cases, including flag changes during
Observe and between instructions, ME suppression/order, PC/op/edge counters,
saturation and instruction-counter overflow. Four semantic mutants reject.
Observe/MIPSState are explicit recording doubles; these are host diagnostics
checks, not Allegrex, real observer internals or LLE qualification. Missing,
duplicate, partial and changed no-op admissions reject.

Build42 succeeds with zero warnings/errors in271.437seconds. Its executable is
37,672,448bytes versus35,852,800, up1,819,648bytes(5.08%). Longer build time and
larger code are reported costs. First two6GiB reservations refused for RAM and
launched nothing; the same budget succeeded naturally. No owner work stopped.

All four runs are serial, same host/D3D11/affinity3/settings, muted and capacity
reserved, with the unchanged14-checkpoint110-second NewGame input. Frozen37 is
A; frozen42 is B. No new gameplay acceptance or benchmark matrix is added.

| Sample | Package | Prefix CPU s | Host s with observations | Peak working set bytes |
|---|---|---:|---:|---:|
| A1 | Native37 | 21.421875 | 22.859 | 466944000 |
| B1 | Native42 | 15.703125 | 16.578 | 492052480 |
| B2 | Native42 | 15.828125 | 16.797 | 468779008 |
| A2 | Native37 | 18.015625 | 18.781 | 467435520 |

One candidate peak is about24MiB above its baseline; the other is about1.3MiB
above. Do not hide that variation or claim a general memory reduction. Both
candidate CPU samples are below both baseline samples. This supports a useful
bounded package; it does not qualify other consumers or final presentation.

Both candidate complete111.030567s PCM files match baselineA1 and the retained
canonical SHA256`fb31038c0c0bb9f2cdf2718bfac75c8d1171b4abaf50db328b1515bd66f35935`.
BaselineA2 differs in45,286 PCM bytes, first offset12,469,140, with the same full
frame count. Both candidate raw guest status sequences including ticks match
A1 after excluding host RPC correlation tickets. A2 differs224 raw ticks at five
checkpoints; all14 reported guest-us/PC/event/stepping/paused/clockHz fields match
at the unchanged zero reporting tolerance. Raw ticks and ticket differences are
retained. The debugger source documents `us` separately from variable-clock ticks;
no new tick tolerance or claim of full-state identity is introduced.

Both pairs differ only in `screen-14.0.png`; the same image differs between
baselines. Full32MiB RAM digests also vary. Raw RAM bytes are not saved. The
baseline image/RAM/PCM/tick variation remains undiagnosed and tracked with the
existing A6/audio gaps. It is not asserted harmless, repaired or an introduced
candidate defect. No save, audible quality, A/V, interactive or final LLE gate
closes. An initial strict audit exposed these differences; its original failure
is retained. A later CRLF log-matching error is corrected without rerunning tests
or games. The current audit pins the exact variation instead of claiming every
baseline output is identical.

Root285 source/output/preservation checks pass, with unchanged stubs/purity.
Source and compiled cache now42; use explicit frozen37 for the matched baseline.
No desktop42 exists; window13 remains unopened. Nine parked WIP, owner native
saves/settings/sessions, genuine XMB, GoW and prior evidence/builds are preserved.
Catalog18 remains Partial; full ledger1historical bounded complete/20Partial/
12Open/4Parked. Final LLE comparison remains required/deferred. PLAN is the sole
queue; the same validator directs ONE catalog12 geometry/resource-reuse item.

The [machine-readable receipt](reference-results/PSPLLR-INSTRUCTION-DIAGNOSTICS-20261029.json)
pins the sources, helpers, binaries, raw samples/settings/reservations, tests,
original failures and root audit.

Fresh initial review passes at4bf413a:285 reproduced checks plus26 controls,
83 host methods,144 added actual-profiler cases. Root independently reproduces
all26 with byte-identical fixture/result/stdout. Legacy descriptor admission,
edge-map capacity/drop counters, wrapping totals and PC bounds pass. A preparer
AST parenthesis error was caught/corrected before controls launched; original
retained, no product finding. The bounded remote gate passes; the same validator issues its final disposition
and ONE next item.

Final407 recorded checks/83 methods pass. Root reproduces all26 added semantic
and96 remote controls with byte-identical outputs. PR9 head73f48b30/base5d6ca05/
all14 raw blob identities is OPEN/UNMERGED; no merge. `.16.10` closes only the
bounded implementation/review/PR scope. Disposition SHA256
`36db806db44e399a86ff67e133651ddbfcbd6ae1998a2fee870b46a915479585`.
