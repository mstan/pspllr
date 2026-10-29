# PSPLLR capture and readback cost

PLAN A5 catalog13, `beads-tud.30.16.12`, under campaign `beads-2wy8.1`.
**Candidate47 is rejected, not promoted.** The owning issue is deferred/unresolved,
catalog13 remains Open and no success PR is warranted. Fresh validation of this
failure disposition and root reproduction are complete.

The selected D3D11 renderer already tracks framebuffer memory freshness until
the next render, supports shadow reuse for selected partial color downloads, and
reuses a512x512 color staging texture. Retained native38 attribution contains one
readback stack through `ReadFramebufferForDebug`/`GetDisplayFramebuffer` in
`RunAutoTest`; it selects debug capture, not a game-readback CPU percentage.

One private46 witness on the unchanged muted110-second MMX route records:

| Operation | Calls | Nested host wall | Map time | Result |
|---|---:|---:|---:|---|
| D3D11 `GetFramebuffer`,480x272 RGBA, stride480 |28|29.0262ms|26.1308ms|28success,0failure|
| Common `ReadFramebufferToMemory` |0|0|0|Unreached|

There is one row, zero dropped records and zero malformed tags. This is inclusive
host wall time, including preemption/driver waiting, not exclusive CPU or a
whole-process performance sample. Counts do not establish equal image content or
generation. This route provides no demonstrated game-side duplicate readback
package. Required captured images remain observable outputs.

Source identifies a bounded duplicate inside capture jobs. `SaveScreenshotNow`
and `SendDebugScreenshot` read at1x for reference pixels; `SaveDisplayScreenshot`
then reads again at full scale to determine native scale. At native1x, the second
image is discarded. The actual caller chain and `RebindFramebuffer` were inspected:
the latter restores framebuffer bindings/dirty state; there is no intervening
guest/render job between these helper calls.

Rejected47 used the successful first buffer's native scale only when it was
exactly1, retaining its converted pixels in that same capture call. Scaled,
unknown and failed reads, and default two-argument helper callers, retained the
original full-scale lookup. There was no cache across calls/frames, generation
guess, renderer replacement, CPU coverage or guest-memory change. Both capture
callers, codecs, alpha, depth, reference comparisons and reporting stayed in the
same owned domain. Its optional owned descriptor was
`capture_readbacks=single-read-1x-captures-v1`; old descriptors without it remained
valid. These defaults are archived and **are absent from current product code**.

Root86 host methods pass without skips. Actual old/new capture helpers compile
with explicit GPU, conversion and codec doubles and run1,920 cases covering
both callers, native scales-1/0/1/2/3, read/write failures, formats, alpha, target
choice, depth/comparison side paths and fresh captures. Two faulty scale/failure
guards reject. The doubles do not qualify rendering, codec semantics or LLE.

Product47 builds in12.641s. Its35-source overlay changes only
`headless/Headless.cpp`; all34 other frozen native42 sources and68,550 AOT sites
are byte-identical. Graphics/backend sources are unchanged. The executable is
37,672,448bytes, SHA256
`eaf4a4fd93b7a8b9250c4765188548dad8f2dd90732d27109ee921518c24abb0`.
It contains neither private observer. Source equality is not a claim that all
final machine-code placement or runtime costs are equal.

Eight unprofiled production samples use one host/configuration, the exact
existing110-second script and capacity reservations, in two A/B/B/A sequences.
A is reviewed frozen native42; B is47. Prefix costs exclude startup and the final
RAM observation, and include the unchanged checkpoint observer.

| Pair | A CPU seconds | B CPU seconds | CPU change | Prefix elapsed change |
|---|---:|---:|---:|---:|
| A1/B1 |20.656250|22.281250|+7.87%|+4.84%|
| A2/B2 |18.187500|21.843750|+20.10%|+19.35%|
| A3/B3 confirmation |15.828125|19.140625|+20.93%|+39.16%|
| A4/B4 confirmation |18.453125|19.031250|+3.13%|+15.50%|

The first result justified one same-binary confirmation. All four candidate CPU
costs are higher, with substantial baseline/host variation. The cause is
undiagnosed. Eligibility/headroom is not a performance win, and the initial
baseline's unusually long total startup/runtime is not credited to this change.
There is no dependable neutral-or-positive qualification, so47 is rejected.
No gameplay FPS or broad speedup is claimed.

All eight runs exit0, retain14 exact reported guest checkpoints at zero-us
tolerance, and match known42 raw guest statuses including ticks, excluding only
host RPC correlation tickets. Whole111.030567s stereoPCM16/44.1kHz is canonical
SHA256`fb31038c0c0bb9f2cdf2718bfac75c8d1171b4abaf50db328b1515bd66f35935`.
Only `screen-14.0.png` and32MiB RAM digests differ, as baseline pairs also do;
the causes remain undiagnosed, not harmless or repaired. Raw RAM bytes were not
retained. This is bounded output evidence, not broad gameplay/audio-A/V/LLE
acceptance.

Private48's preparer was written but **never executed**. There is no48 generator,
overlay, build or route. Actual reduction from28 to14 readbacks is consequently
Unverified; only the source/compiled-double optimization is established. No
extra witness or further capture tuning is justified after the unfavorable
confirmation. Together with rejected resource44, this prompts reassessment
toward larger measured jobs rather than accumulating small local changes.

Complete helper/test context is archived in `rejected-images-47-tools`. Two
tracked public files are restored and only two hash-checked new prototype files
are removed. All35 shared native42 source files and the original pinned D3D11
backend are restored. The private46 header is absent. **Shared compiled outputs
remain rejected47; use the explicit frozen native42 receipt.** Saves, settings,
owner/XMB/GoW sessions, evidence and all nine parked WIP files are preserved.
Owner window13 remains unopened; there is no desktop47/48.

The original37-row ledger remains1 historical bounded completion /20 Partial /
12 Open /4 Parked. This failure does not complete an optimization. Final
LLE/native comparison remains required and deferred; whole-game LLE floor/
opt-outs, A6 and delivery remain open. Raw samples, telemetry, source/binary/
settings identities, private46 observer/reversal, failed preparation assertion,
candidate47 tests/retirement and the unused48 preparer remain under
`G:/Temp/Codex/psprecomp/mmx-native-20261028` for review/reproducibility.

Root retirement audit passes536 recorded checks/367 artifact pins. Archival86
methods and unchanged source-policy stubs/purity gates pass.

The fresh reviewer independently recomputed all four cost pairs and raw output
identities. Root reproduced its292 added checks plus the536-check retirement
audit,2,016 extracted capture-helper cases, two consecutive fresh captures,
three rejected semantic mutants and12 raw-accounting corruptions. All35
deterministic generated source, fixture and output artifacts match byte for byte.
The original86-method suite was not repeated during this focused review.

Two validator harness defects were retained and reproduced: an enum/int
initializer-list compilation error, then an incorrect expected error marker
for the added empty-save-path mutant. Neither is a product finding. The first
compiler environment was not snapshotted; its recipe and that limitation remain
explicit. Corrected compiler identities, arguments and selected environments
are retained. An unpublished malformed disposition pin row was also retained
and superseded by the authoritative `disposition-final.json`.

The same reviewer verified root's proof and issued final disposition
`5bdbc09723e58b53d25aa4011d7527eac2c0570791c3e19ad5a7e9a3d9045863`.
Its456 final identity/semantic bookkeeping checks introduce no new behavioral
controls. Root checked all eight final evidence pins. The reviewer directs one
next PLAN item: catalog5, Guest progress versus presentation, claimed as
`beads-tud.30.16.13`. No further capture/resource microtuning is authorized by
this result.
[Machine-readable evidence](reference-results/PSPLLR-CAPTURE-READBACK-20261029.json).
