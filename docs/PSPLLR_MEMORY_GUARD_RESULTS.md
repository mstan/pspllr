# PSPLLR: main-RAM code-guard specialization

`beads-tud.30.16.7`, campaign `beads-2wy8.1`, catalog9. Root native37 builds,
79 host methods and200 source/output/preservation checks pass. Fresh independent
validation adds24 controls, which root reproduces with exact fixture/run outputs.
[PR8](https://github.com/mstan/psprecomp/pull/8) has exact head5d6ca05/base0e61f275
and all16 remote blobs independently verified; it remains open and unmerged. This is a
bounded candidate; catalog9 becomes **Partial**, with wider RAM/code-write work
and final LLE comparison still open. No additional CPU coverage is claimed.

Retained native27 has10 aligned-address leaf samples among171, all called from
`NativeXmbAot::Before`. Matching symbols/source identify the instruction guard;
these samples select investigation and are not exclusive CPU attribution.
The guard called the general address-space validator before reading each live
instruction word. The original main-space validator's first branch accepts
exactly `(address & 0x3E000003) == 0x08000000`. Native37 spells that same branch
directly at the guard when `edramSize == 0`. Every other address or Media Engine
space retains the original validator. The live word is still read and compared
on every invocation; it is never cached or assumed immutable.

All control/delay-slot checks, debugger checks, error counters, data/alias/MMIO
guards, generated operations, cycle charges, callbacks and continuation remain
unchanged. Reversing the one guard delta reconstructs the entire original AOT
file byte for byte. All33 other production30 source files remain exact. The
unchanged donor memory header is additionally frozen to bind the specialized
predicate to its source:35 files total. Generation rejects changed predicate
definitions. New owned builds report `ram_code_guard=main-ram-code-guard-v1` and
freeze its generator; historical builds without the field remain valid.
The source cache uses37; no hidden timing observer is included in the candidate.

Four new host test methods bring the suite to79, without skips. Actual old/new
`Before` bodies and original donor address predicates execute260,480 cases over
main/ME spaces, ranges, aliases, alignment, debugger/control/delay states and
random addresses. Recording word storage/debugger doubles verify read/error/
callback ordering. A legal code change is rejected by the next guard call;
bad alignment and removed live-word checks fail the same corpus. Changed donor
predicates reject generation. This is native guard equivalence with explicit
lower doubles, not PSP memory-device, Allegrex or LLE qualification.

Eight muted, reserved runs use the same frozen runner, D3D11, affinity3, input
and six-checkpoint36-second startup/movie/title prefix. First A/B/B/A is mixed:
CPU changes-5.62%/+17.83%, host-18.19%/+7.97%. Baseline CPU ranges4.03125–5.5625s.
The apparent regression justifies one tight serial A/B/B/A confirmation with
the same binaries; CPU changes-14.52%/-2.16%, host-15.01%/-6.68%. No matrix,
profiler, new gameplay or further tuning package is added.

| Run | Package | Process CPU s | Host s including observations |
|---|---|---:|---:|
| A1 | Native30 | 5.562500 | 6.703 |
| B1 | Native37 | 5.250000 | 5.484 |
| B2 | Native37 | 4.750000 | 5.094 |
| A2 | Native30 | 4.031250 | 4.718 |
| A3 | Native30 | 3.875000 | 4.265 |
| B3 | Native37 | 3.312500 | 3.625 |
| B4 | Native37 | 3.531250 | 3.703 |
| A4 | Native30 | 3.609375 | 3.968 |

Cost is **neutral/inconclusive under variation**, not a proven speedup or
reproducible regression. Retain all four pairs, including the initial slower
candidate. Headroom does not prove a win. The small equivalent guard candidate
is submitted under the per-game neutral-or-positive rule; changing mechanism
alone does not complete the row. Process intervals include debugger/capture
observations; boot-ready includes connection, and peak memory is sampled before
the RAM observer. This is not interactive performance or another game's result.

All eight complete PCM files and six guest checkpoints match. Both confirmation
pairs match all six PNGs and full32MiB RAM. The first pairs differ in14s animation
and RAM, as in retained baselines; their cause remains undiagnosed. No determinism
claim is made. All exits report1,647,022 residual dispatches; this is not a new
instruction census. The accepted99.839769% applies only to earlier route07.

Frozen native30 remains baseline; native37 is the current candidate. No desktop37
exists or has opened. Window13 remains unopened/Unverified, and all nine parked
WIP files, native saves, GoW, genuine XMB and owner sessions remain preserved.
Original25/window13 regenerate; canonical delivery gates remain unchanged.
Final LLE/native comparison stays required/deferred; original counterparts and
unavailable-selection rejection remain explicit. No whole-game floor, HLE
selection, gameplay/save, audio/A-V, interactive or delivery gate closes.

The [machine-readable receipt](reference-results/PSPLLR-MEMORY-GUARD-20261029.json)
retains exact sources/helpers/binaries/input/runner/configuration, reservations,
raw samples/output pins, initial134-check audit and final200-check audit. Header
line-ending normalization caused a dependent rebuild; its source semantics are
unchanged. Temporary storage/evidence remains tracked privately. Full catalog:
1 historical bounded completion,20 partial,12 open and4 parked GoW rows.
Only the bounded implementation/review/PR issue closes. The same validator
directs one next PLAN item: catalog10 whole mathematical jobs. No merge is authorized.
