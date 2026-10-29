# PSPLLR pixel resource reuse

PLAN A5 catalog12, `beads-tud.30.16.11`, under the optimization campaign
`beads-2wy8.1`. This is one combined pixel-draw storage package. Geometry rings,
input layouts, render states and general texture caching already exist in the
adopted renderer; this work does not claim to introduce those systems.

The private43 witness on the unchanged muted110-second MMX route records660
pixel-texture requests:79 content hits,581 new textures, zero retired reuses,
zero allocation failures and zero dropped records. All use480x272 RGBA from a
512-pixel source stride. The draw-frame counter remains32. The textures total
303,421,440 logical RGBA bytes (289.36MiB), before driver overhead; this is not a
measured VRAM figure. Nested host wall time is117.706ms, including96.259ms around
creation and11.133ms preparation. Neither these timings nor counts establish
whole-process performance. The existing headless BeginFrame/EndFrame lifecycle
is present; the counter observation does not diagnose a missing lifecycle.

The following design describes the rejected prototype; production native42
does not select it. Rejected candidate44 introduced
`ordered-pixel-resource-reuse-v1` in its owned build
descriptor. Older descriptors remain valid without this field. New owned builds
select it by default and freeze its generator. Its requirements are an owned
entry and the existing matching-upload package. Unknown or incompatible policy
values reject admission.

The common Draw capability defaults false. Only a D3D11 immediate context sets
it. The existing D3D11 region upload uses `UpdateSubresource` on a DEFAULT,
single-sample, shader-resource texture. Microsoft documents that input is
snapshotted before return and contended updates preserve prior draw work using
temporary command storage. See [UpdateSubresource](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-updatesubresource)
and [GetType](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-gettype).
This is ordered command submission, not a completion fence or a claim of
zero driver copies.

Only matching RGBA uploads used immediately by `DrawPixels` can overwrite a
same-size/format entry early. Its Draw2D call submits DrawUP/Draw on that same
context before returning. Presentation retains a source for later CopyToOutput;
it never grants early reuse. Even an exact-content presentation hit revokes an
entry's early-overwrite eligibility. A later immediate content hit cannot restore
it. Other backends, deferred contexts, conversions and retained presentation
entries preserve the existing three-frame retirement fallback. No backend-specific
imports or dependencies enter common code.

Content matching includes dimensions, destination format, source format and all
visible source bytes. The existing64-bit hash is only a prefilter. Snapshots own
packed rows; guest pointers and row padding are excluded. Every changed upload
refreshes its snapshot. This prevents stale content after CPU/MPEG/GPU-visible
memory changes, including aliases and hash collisions. No guest memory, clock,
callback, completion or instruction policy changes. Source-format confusion is
a source-demonstrated risk, not an observed MMX defect.

Root compiled checks exercise the generated cache job with explicit Draw,
converter and hash doubles. They cover allocation failure, same-frame reuse,
portable retirement, retained presentation, dimensions, aliases, padding, format
changes, forced hash collisions and detached input lifetime. Three deliberately
wrong implementations reject. These tests do not qualify a real GPU, converter
semantics or LLE agreement. The D3D11 context capability is separately compiled
with an API type double and the actual common capability definition.

Candidate44 builds in120.360s with zero errors. Two signed/unsigned warnings are
in unchanged donor GPU sources recompiled through the common header. The binary
is37,674,496bytes, SHA256
`47e94174beb1f0b343b8ae772045c416a68bcbd895a660839fd4c6d23b3aca04`;
its38-source closure changes four graphics files. The other34 native42 sources,
including all68,550 AOT sites and their guards/timing, are byte-identical.
Root90 host methods pass without skips.

Private45 proves actual reachability:660 immediate/qualified requests become
77 exact hits,582 resource updates and one creation, with zero failures/drops.
Cache size stays one, frame32, reuse age zero. Fewer historical content hits mean
two extra uploads relative to43. Logical texture storage for this cache becomes
522,240bytes plus a packed522,240-byte identity snapshot. Driver temporary copies,
total GPU memory and whole-process memory savings are not established. The
private observer is reversed exactly; every38-source44 file is restored before
the same-binary confirmation. Private timings are not production speedup samples.

Eight unprofiled production samples use one host/configuration, exact existing
110-second input and capacity reservations, muted, in two A/B/B/A sequences.
A is reviewed native42 and B is candidate44. Prefix CPU excludes startup and the
final RAM observer; elapsed time includes the unchanged checkpoint observer.

| Pair | A CPU seconds | B CPU seconds | CPU change | Elapsed change |
|---|---:|---:|---:|---:|
| A1/B1 |14.796875|14.421875|-2.53%|-1.31%|
| A2/B2 |14.812500|16.265625|+9.81%|+9.74%|
| A3/B3 confirmation |15.609375|17.984375|+15.22%|+17.09%|
| A4/B4 confirmation |14.718750|15.453125|+4.99%|+0.89%|

The first mixed result justified one same-binary confirmation. Both confirmation
pairs cost more CPU. Host variation remains real; no quiet-host, universal-FPS or
other-consumer claim is made. There is no dependable neutral-or-positive runtime
qualification. Allocation reduction does not offset that failure. **Candidate44
is rejected, not promoted.** No success PR or catalog completion.

All eight runs exit0 through the owned entry, retain14 exact reported guest
checkpoints at zero-us reporting tolerance, and match complete111.030567s stereo
PCM16/44.1kHz SHA256
`fb31038c0c0bb9f2cdf2718bfac75c8d1171b4abaf50db328b1515bd66f35935`.
Raw guest status, including ticks and excluding host RPC correlation tickets,
matches previously retained native42 status. A1/B1 has14 exact PNGs and identical
32MiB RAM digests. Other pairs differ only at `screen-14.0.png` and RAM digests,
as baseline pairs also do. Those causes remain undiagnosed. RAM bytes were not
saved. Peak working set changes across matched pairs are+19.77/-2.82/-2.11/-1.82MiB;
there is no dependable process-memory saving. These are bounded functional
witnesses, not broad gameplay/audio-A/V or LLE acceptance.

The complete candidate helper/test context is archived privately in
`rejected-resources-44-tools`. The two tracked generator/test files are restored;
only the two hash-checked new prototype files are removed. All35 native42 frozen
source files are byte-identical again. The three additional donor files are
restored to exact pinned donor HEAD blobs; their original checkout line-ending
bytes were not retained. Compiled cache remains private45 diagnostic: use the
explicit frozen native42 receipt. No desktop44/45 exists and owner window13
remains unopened. Nine parked files match their original checkpoint.

The issue is **deferred/unresolved**, not closed. Catalog12 stays Open and the
37-row ledger remains1 historical bounded completion /20 Partial /12 Open /
4 Parked. Source-format/hash-only identity risks and frame-counter/driver-cost
uncertainties remain recorded; the rejected prototype does not repair the
production cache. Fresh validation supports this failure disposition; no objective product finding remains.

Final LLE/native comparison remains
required and deferred; whole-game opt-outs, broad mechanics/progression, progress
saves, audio/A-V, interactive performance, genuine owned XMB and delivery remain
open. Baseline14s image/RAM and PCM/raw-tick variation remains undiagnosed.

Private provenance, raw per-game samples and machine-readable costs are retained under
`G:/Temp/Codex/psprecomp/mmx-native-20261028`: private43 raw route/aggregates,
reverse-edit proof and exact35-source42 restoration; rejected44 source/build,
reserved jobs, two cost analyses, private45 reach proof, retirement manifest and
host checks. No visible launch, owner profile/save modification,
GoW/XMB disturbance, CPU-coverage expansion or merge is authorized by this work.

Root retirement audit passes742 recorded checks/433 artifact pins. The original
audit assumed nonexistent pool stdout sidecars; its script, failure and replay
folder remain retained. V2 reads the actual structured pool JSON, route console
and raw samples. No game/test rerun was needed for that harness correction.
[Machine-readable evidence](reference-results/PSPLLR-PIXEL-RESOURCE-REUSE-20261029.json).

The same fresh validator issues FINAL PASS for this failure disposition after
742 root checks plus269 independent main controls and25 preservation controls
(1,036 recorded checks;90 host methods). Root reproduces every added control,
39 cache assertions, five semantic mutants and nine observer-tamper controls.
All29 compared source/result/stdout/stderr artifacts are byte-identical. The
original ambiguous validation-selector failure also reproduces; the corrected
script differs only in that selector. The final disposition and immutable root
proof are pinned in the machine-readable result. The same validator directs ONE
next PLAN catalog13 duplicate raster/readback item; it does not complete catalog12.
