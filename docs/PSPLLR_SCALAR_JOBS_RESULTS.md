# PSPLLR scalar ALU jobs: bounded MMX qualification

`--scalar-jobs` build-selects 6-16 contiguous, nontrapping scalar ALU operations
as one native job. It reuses the exact existing expressions, compares the whole
live code span, and charges the original cached guest cycles and block count.
Memory/control/trapping/side-effect boundaries split jobs. Debug/profile/witness,
delay/continuation state, low budget and unsupported code/memory keep the original
per-instruction path. There is one CPU/memory/kernel domain; JIT/IR remain off.

Unselected builds reproduce all 53 accepted Source28 runtime inputs byte for byte.
Selected builds change only the AOT header and one bounded admission-status field
in the existing disabled-profile readout. No new API, trace, user setting or live
backend switch is added. The compiler and feature helper are frozen with inputs.
Generic selection remains explicit/off for unqualified consumers.

On this Windows x64 host, the unchanged 110-second MMX input ran A/B/B/A with
identical settings, affinity 3, muted audio and matched read-only observations:

| Run | Package | Process CPU seconds | Observer-inclusive wall seconds |
|---|---|---:|---:|
| A1 | accepted original path | 13.140625 | 14.844 |
| B1 | scalar jobs | 12.687500 | 14.469 |
| B2 | scalar jobs | 13.015625 | 15.703 |
| A2 | accepted original path | 13.828125 | 15.672 |

CPU pair changes are -3.448%/-5.876%, mean -4.693%. These are observed bounded
results, with host variation; no universal speedup or FPS gain is claimed.
Wall pairs are -2.526%/+0.198%, neutral/inconclusive. Binary size grows 404,480
bytes (37,762,560 to 38,167,040). Both fresh candidate processes set the sticky admission bit before the first
2-second checkpoint, and it stays true at all 14 reads with profiling disabled.
This proves at least one admission per process; it does not measure admission
counts, each checkpoint interval, hot-site coverage or CPU share.

All 14 status/GPR/FPU/VFPU checkpoints and complete captured PCM agree. Images
match except A2's 14-second savedata clock minute, 13:48 to 13:49 (7 by 10 box).
Compiled differential controls use the unchanged donor Int_IType/RType3/ShiftType
bodies: 24 register/PC/cycle/block cases and 18 admission checks pass, including
zero-register, aliases, shift edges, tail-code changes, interior entry, span end,
budget and fallback flags. Decoded-word portable code compiles/runs on this x64
host; wrong cycle charge and weakened tail guard are rejected. CLI selection
checks pass. This is not a real big-endian-target or independent hardware oracle.

Qualification is for this MMX package/workload/host. Unchanged adopted-core
processing is the reference; full LLE, other consumers/hosts, whole-game/audio
quality and remaining consumer/delivery gates are not closed. The current owner
packages, saves, held work and accepted CPU residual are preserved. Broader H2
remains unfinished. Review/publication gates are tracked in PLAN and Beads.

[Structured evidence](reference-results/PSPLLR-SCALAR-JOBS-20261101.json).
