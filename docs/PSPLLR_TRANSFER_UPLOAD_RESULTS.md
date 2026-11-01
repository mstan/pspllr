# PSPLLR: reached MMX transfer uploads

`beads-tud.30.16.3`, campaign `beads-2wy8.1`, catalog14. Fresh independent
validation and root reproduction pass273 checks,75 host methods and corrected36
DMAC cases. [PR7](https://github.com/mstan/psprecomp/pull/7), exact head0e61f275/
base6f84592/all10remote blobs, is verified open/unmerged with59 remote checks. This is a
bounded upload implementation, with **neutral/inconclusive** measured process
cost. It does not complete the transfer catalog row or establish a speedup.

The earlier native19 profile selected `sceDmacMemcpy`:424 calls and376.7113ms
inclusive. A private native26-derived timing build29 resolves that lead: all424
requests copy557,056 bytes from RAM into one of two VRAM framebuffer addresses.
Their summed host time is244.1655ms, including236.2243ms inside framebuffer
uploads and6.3283ms copying the guest bytes. These are nested steady-clock host
times, including driver work, waiting, preemption and instrumentation. Do not add
nested scopes or compare29 with19 as a performance result. No readback or blit
path is reached by these transfers. A separate private31 witness confirms the
actual candidate path:424 qualifying transfers,348 direct uploads and76 existing
content-cache hits. All424 request/return/PC/guest-clock/deadline fields match29.
This confirms reached work removal; its instrumented timings are not included
in the matched performance samples. All424 request/clock/deadline/result rows are
retained without drops;36 compiled actual-DMAC controls confirm the observer's
equivalence against the original source with mocked lower boundaries.

Native30 changes only `MakePixelTexture` in the adopted framebuffer manager.
When D3D11 receives matching RGBA8888 bytes with a usable row pitch, it uploads
the visible rectangle using the existing `UpdateTextureRegions` interface.
The adopted D3D11 backend implements that interface through `UpdateSubresource`.
This removes the explicit staging-texture allocation, mapping, intermediate
pixel copy and resource copy from the adopted matching upload path. The API and
driver can still perform internal copies. New textures are
initialized by that upload before their first draw. Existing retired textures
receive the same full rectangle. Content hashing, exact-content cache hits,
the existing three-frame retirement check, rendering and upload statistics stay
intact. Other backends, formats and unsupported geometry retain the original
conversion callback. No platform-specific headers, assembly or new host API
dependency enter the common source.

The source remains valid through the upload call. Microsoft documents that
`UpdateSubresource` captures its source before returning and accepts the source
row pitch; resource contention can still cause internal copies. This preserves
the existing caller's source-buffer lifetime without promising a physical
zero-copy transfer. [API contract](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-updatesubresource).

All33 native26 frozen source files remain identical, including the full AOT
translation unit, guards, CPU policy and kernel/service lifecycle. Only the
framebuffer source is added to the generated closure. Actual DMAC copying,
range/error handling, aliases and overlap behavior, video propagation, memory
tags, CPU/GPU invalidation, ownership, ordering and guest completion/deadlines
remain unchanged. This change does not move more guest instructions from the
interpreter. The executable grows512 bytes, from35,852,288 to35,852,800.

Four fresh muted, capacity-reserved MMX startup/movie/title prefixes run in
A/B/B/A order on one host, with identical D3D11 settings, input, affinity3 and
the same frozen measurement runner. There is no instruction profiler, stack
sampler or private transfer observer in these cost runs.

| Sample | Package | Process CPU seconds | Host seconds with observer | Peak resident MiB | Boot-ready seconds |
|---|---|---:|---:|---:|---:|
| A1 | native26 | 3.593750 | 3.875 | 462.301 | 0.640 |
| B1 | native30 | 3.656250 | 4.062 | 463.227 | 0.657 |
| B2 | native30 | 3.546875 | 4.015 | 432.293 | 0.547 |
| A2 | native26 | 4.046875 | 4.422 | 432.734 | 0.531 |

CPU changes are+1.74%/-12.36%; host changes are+4.83%/-9.20%, with baseline
variation. Treat these samples as neutral/inconclusive, with neither a proven
speedup nor a reproducible regression. The owner accepts per-consumer neutral
results. The implementation eliminates the selected staging route, while the
current data do not establish an end-to-end runtime gain. No additional matrix
or repeated gameplay campaign is used to chase a favorable number.

The measured interval runs from paused CPU entry to the last paused checkpoint
and includes debugger observations. Memory is queried before the RAM observer,
outside the CPU interval. Boot-ready includes debugger connection. These are
not interactive frame-time, isolated startup-latency or audio/A-V measurements.
Headroom only admits the workload; it does not establish a win.

Each pair matches all six PNGs, the entire32MiB RAM hash and complete PCM.
Across baselines, the14-second animation and full RAM vary; this variation is
retained, not diagnosed or described as determinism. All four runs exit0 with
completed owned-entry/CPU reports, identical guest time/ticks/PC/clock at all
six checkpoints, and1,647,022 residual dispatches at exit. No new coverage
percentage is inferred. The previously accepted99.839769% remains scoped to
route07.

All75 host test methods pass. The new actual-function controls compare old/new
pixel bytes, padded row pitches, content-cache hits, texture retirement/reuse,
size changes, creation failure, five source formats and six backend choices.
They exercise462 combined requests against a recording Draw API and reject an
actual wrong-row-pitch mutation. Hash/conversion and driver implementations are
explicit test doubles; these controls qualify the changed job's selection and
byte/ordering behavior, not those lower layers or hardware/LLE agreement.

Root regenerates the frozen builds, rehashes raw outputs and all nine parked
WIP files, and preserves the prior original-library and window builds, owner
saves/sessions, genuine XMB and parked GoW. Window13 remains unopened and
Unverified. Private profiling sources are restored only after exact hash checks;
their frozen sources, binaries and rows remain outside the repository. Current
production sources contain no transfer observer. Retained temporary artifacts
and later cleanup needs are listed in the private storage ledger.

Catalog14 becomes **Partial**, with other transfers/conversions and consumer
qualification still open. The whole catalog is1 bounded historical completion,
19 partial,13 open and4 parked GoW rows. The runnable whole-game LLE floor,
coherent opt-outs, final required/deferred comparison, owned interaction,
broader gameplay, native progress-save/reload and delivery remain open.

The [machine-readable receipt](reference-results/PSPLLR-TRANSFER-UPLOADS-20261029.json)
retains package/source/binary/input/runner identities, raw sample and reservation
pins, attribution limits and preservation checks. No merge is authorized. The
fresh validator passes this item and directs one next PLAN item: catalog16
native audio jobs. Only the bounded child closes; wider acceptance remains open.

## October31: direct framebuffer uploads on the current native default

Source23 (`beads-tud.30.16.15`,code285b5024 on PR25) removes the remaining intermediate texture/hash/raster-draw job for full,unscaled,matching RGBA color-framebuffer transfers. The optional Draw API returns false without effects on unsupported backends. D3D11 excludes swapchains,multiple layers,MSAA,other formats and invalid dimensions/pitches; all nonmatching caller geometry keeps the original path. CPU/VRAM copying,source lifetime,flush/invalidation and guest completion/deadlines stay intact. [UpdateSubresource](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-updatesubresource) captures source bytes before returning; internal driver copies remain possible.

Five compiled transfer test methods plus23 admission checks pass; a focused five-method retest covers the final swapchain/layer exclusions. Actual caller/backend/default method bodies use explicit Draw/driver doubles; those checks do not prove driver behavior. A separate logging-only executable records566 real direct480x272 RGBA framebuffer uploads with2048-byte source pitch. Its only compiled differences are two logging insertions/includes (and one extra blank line),and its PNG/fullWAV output matches canonical B1. Its timing is excluded.

The two same-host matched36s native-MPEG/ATRAC pairs use the existing unprofiled input/checkpoint/PCM runner,affinity3 and no CPU hard cap. CPU seconds A1/B1/B2/A2 are2.078125/2.093750/2.265625/2.609375; paired changes+0.75%/-13.17% against25.56% baseline variation. Host seconds including the observer are2.812/3.032/3.015/4.437. Treat cost as neutral/inconclusive; no proven speedup,FPS gain,memory win or reproducible regression. Stop further pairs. All four runs have identical complete recorded CPU/register/thread/module snapshots,checkpoint stops,input readbacks,terminal policy,four PNGs and full WAV. This does not establish full RAM equality. Common18.000008s/36.000001s captures equal across builds,not exact requested ticks.

Canonical native save/load at22s continues through104s highway combat/gap movement using the existing stage script. Its seven snapshot times are exact;12 input readbacks differ by1-5us. The maintained original-library build also passes22s save/load and36s continuation. No stage-clear or interactive-cadence claim is added. CPU source40806904268ddaaef23aac24d5d48dcb7b53c80ab08448d6465e8418df85b9b7 and68,550 static sites remain unchanged; candidate52 and the accepted residual are untouched. XMB never selects this transfer helper,so its frozen generated closure is unchanged and accepted checks are reused without an XMB performance claim. GoW stays parked/unqualified for this package.

Same reused validation-only reviewer/root bounded review passes for a scoped PR,followed by exact remote verification. Accept bounded MMX work removal with neutral/inconclusive cost; catalog14 remains Partial and whole-row counts do not advance. After that gate,prepare one private native-default MMX delivery candidate with selected dependency notices and corresponding source/build materials. Final LLE,A/V timing/quality,rewind/rollback and whole-family delivery remain open. Exact raw identities and retained temporary data are in the structured evidence above.
