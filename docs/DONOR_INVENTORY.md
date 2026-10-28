# PSP donor information and investigation findings

Updated 2026-10-25 under `beads-tud.30.12` / `beads-tud.30.15`. [PLAN.md](../PLAN.md) owns work
order and burndown. This catalog records candidates, not adopted correctness.
Exact revisions and hashed selected files are in the
[source inventory](reference-results/PSP-DONOR-INVENTORY-20261022.json).
The October 23 PPSSPP addition is pinned in its separate
[foundation receipt](reference-results/PPSSPP-XMB-FOUNDATION-20261023.json).
The later uOFW source/license selection is pinned in the
[Slim counterpart receipt](reference-results/XMB-SLIM-MODEL-20261025.json).
Additional pinned SysMem allocation interpretation accompanies the
[fixed-address edge receipt](reference-results/XMB-MEMORY-EDGES-20261025.json);
the counterpart executes owned original instructions rather than compiled uOFW.

The [headless content/cost report](XMB_CONTENT_COST_RESULTS.md) adapts only the
pinned foundation's headless host loop under the existing GPL-3.0-only combined
experiment. It leaves the selected CPU/HLE/renderer sources byte-identical,
records exact displayed-RGB changes and preserves software rendering. Its
observations do not qualify a new HLE/LLE contract or desktop performance.

**HLE must match our runnable LLE contract and meet its performance gate.**
Many LLE instructions, calls or device interactions may become one HLE operation.
We supply the LLE scaffold where a useful donor does not have one. LLE need not
be performant. A donor's use of HLE is not a rejection reason.

## Candidate list

License entries below describe the upstream declarations. Before importing a
component, inspect that file and its dependencies; the repository-level label
does not settle the combined artifact's terms. Permissive licensing is preferred
when capability and integration cost are comparable; GPL is acceptable.

| Donor | Frozen revision | Declared terms | Useful components and first investigation |
|---|---|---|---|
| [uOFW](https://github.com/uofw/uofw) | `28306bb5bd4fcdcc0c1d469bf1f3bdb885dde3e9` | MIT project with included PSPSDK BSD notices | SysMem boot-argument and partition interpretation for the [bounded Slim counterpart](XMB_SLIM_MODEL_RESULTS.md). Selected source/license hashes retained privately. The counterpart executes owned original firmware, not compiled uOFW; no new shipping dependency |
| [hrydgard/ppsspp](https://github.com/hrydgard/ppsspp) | `31e94fcf68e55d4794e436236dfcde10c817c0fb` | GPL-2.0-or-later project; separate component terms | **Working XMB foundation:** real owned-firmware menu/navigation. [Native CPU expansion](XMB_AOT_COVERAGE_RESULTS.md) covers 99.84973% whole-route / 99.86215% navigation with exact full-state route comparisons; owner accepts the residual. [D3D11 differential](XMB_GE_DIFFERENTIAL_RESULTS.md) has lower diagnostic host cost and unresolved timing/pixel/ownership differences; software stays available. Owner tried the prior native desktop preview: "A bit sluggish but honestly not bad." The [indexed CPU lookup](XMB_NATIVE_DISPATCH_RESULTS.md) later reduces unpaced native route duration from about 45s to 13.5s with unchanged sampled state/coverage; desktop timing remains open. [Adoption limits](XMB_FOUNDATION_RESULTS.md): the [uncontended mutex comparison](XMB_LWMUTEX_CONTRACT_RESULTS.md) now exercises this actual kernel; broader HLE and product performance remain unqualified |
| [DrummingBird1/gow-psp-recomp](https://github.com/DrummingBird1/gow-psp-recomp) | `ef886b037bf936921835f563e03008dea87dfa3e` | GPL-3.0 project; PPSSPP-derived GPL and other component terms | Game-neutral Allegrex decoder/scalar emitter adapted into the [XMB static CPU generator](XMB_AOT_COVERAGE_RESULTS.md), retaining attribution and GPL-3.0-only combined terms. Actual owned US game now executes title/movie/Attica on native CPU/HLE with an experimental Vulkan renderer; [ballista/floor/lower-room progression](GOW_NATURAL_PROGRESSION_RESULTS.md) and a [bounded native texture-color comparison](NATIVE_TEXTURE_COLOR_RESULTS.md) are retained. Full renderer interchangeability and product performance remain open |
| [arnaldolima1/gow-chains-of-olympus-pc (Olympus)](https://github.com/arnaldolima1/gow-chains-of-olympus-pc/tree/0a374068769b13d11886af3f11acb1c84407ea7a) | `0a374068769b13d11886af3f11acb1c84407ea7a`; PortableKit `73a6d93474ad5ad90e4f073b6e6e465588833e48` | Frozen parent/runtime LICENSE files say MIT; component/transitive audit unfinished | Source-only additional exact-game lead with EU UCES00842 profile, mobile Vulkan work and unqualified Windows support. [Pinned source receipt](reference-results/PSP-OLYMPUS-DONOR-20261028.json); no build/adoption/performance reproduction. Do not import frameskip, disabled framebuffer writeback or movie bypass. Current local command fetch already avoids the documented out-of-line fetch cost; investigate other native jobs only for a demonstrated gap |
| [Tzeentchnet/KillzoneLiberation-Recomp](https://github.com/Tzeentchnet/KillzoneLiberation-Recomp) | `39a23a3c452d1379e5a1569511f615a3d992ed5b` | GPL-2.0-or-later source; secure-save libkirk adds GPL-3.0-or-later terms | Priority D3D12 GE candidate, plus XAudio2, Media Foundation and savedata work. Actual runtime is a separate pinned submodule; see below |
| [TeamGDB/Yakumo](https://github.com/TeamGDB/Yakumo) | `4a5debda0affe97e03722d1a58e77c4f2de2c7ab` | MIT project; separate third-party terms | Monster Hunter runtime, kernel/synchronization, Vulkan, PSP saves and 355 overlay modules. Inspect `profiles/mhp3rd/host/kernel/`, `host/gpu/`, save-data and overlay lifetime; useful game-neutral fixes may transfer to our related C++ framework |
| [jessicanataliagta/PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp) | `f6e7d415c7f447b934cc3865a31eb725f353d659` | MIT framework; profile dependencies separate | Shared ancestry of the current snuri route, Yakumo and LCS. Includes VCS `ge_gpu_backend.hpp`, `ge_gpu_backend_dx12.cpp`, profile architecture and generator/runtime work; compare forks before duplicating a fix |
| [elmasas/lcs-recomp](https://github.com/elmasas/lcs-recomp) | `1132a76e59a29d7395635a5239a0d4aadd948385` | MIT project; `lcs/THIRD_PARTY.md` | Windows D3D12 and Linux Vulkan GE backends, input, audio and another commercial-title profile on the related C++ framework |
| [gasparegas/tkdr-recomp](https://github.com/gasparegas/tkdr-recomp) | `6b6196b539628bddad821bf850d203d8855e140e` | MIT project; LGPL ATRAC/H.264 and other third-party terms | Tekken kernel/scheduler, software/OpenGL/WebGL renderer, movies/audio, native/browser code generation and input. A different title/engine provides additional exercised cases; audit matched timing and completion behavior |
| [Jstar269/nakagawa-recomp](https://github.com/Jstar269/nakagawa-recomp) | `42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e` | GPL-3.0-or-later project; inherited per-file terms | PRX loader, synchronization/object services, fixtures and explicit evidence inventory. Existing [assessment](NATIVE_CONTRACT_REASSESSMENT_20261022.md) records allocator placement/alignment gaps and missing LLE interrupt delivery |
| [snuri00/psp-web-recomp](https://github.com/snuri00/psp-web-recomp) | `37826ab881d9a593efb842fe47adfae2e9118b5d` | MIT project; AT3 and other dependencies separate | Current working baseline. Preserve the reviewed native menu/movie/Attica route and 211-unit generated archive. It inherits Jessica's framework; movie skipping and unknown-success behavior were corrected/rejected in our candidate |

Jessica, snuri, Yakumo and LCS share framework ancestry. Killzone and Nakagawa
both descend from the sal063 family and retain PPSSPP-derived work. GoW also
documents PPSSPP-derived components. Treat shared agreement as corroboration,
not independent proof. These source families can still be valuable donors.

The reached PAF lightweight-mutex gap was checked against the exact-game
GoW `runtime/rt_thread.c`/`rt_kernel.h` and Yakumo's
`profiles/mhp3rd/host/hle/hle_threadman.cpp`/`kernel/kernel.hpp` at these pins.
Those selected layers do not implement the API. The retained MIT Kernel was
adapted for the [qualified uncontended cases](LWMUTEX_NATIVE_CONTRACT_RESULTS.md);
this does not reject either donor for its other components. Additional source
identities are recorded in the inventory JSON.

## Killzone D3D12: concrete component boundary

The parent pins `external/psp-recomp` to
[`Tzeentchnet/psp-recomp@a78695ae5e1cf476cc422a941e19e82e92a71553`](https://github.com/Tzeentchnet/psp-recomp/tree/a78695ae5e1cf476cc422a941e19e82e92a71553).
The `.gitmodules` branch name `kzl` is not the selected source identity.
The renderer is `src/rt/gpu_d3d12/`, with `device.*`, `vertex.*`, `texture.*`,
`framebuffer.*`, `pipeline.*`, shaders and `tools/tests/d3d12_vertex_test.cpp`.

Reviewed declarations and implementation excerpts establish a real candidate
seam: `ged3d12_backend()` returns `GeBackend`; the existing `ge.c` performs
vertex decode/transform/lighting/assembly and supplies `GeVtx` draws. The D3D12
side captures an immutable draw/state stream, manages fenced resources and
submits GPU work. It is not a replacement CPU decoder or a complete OS.

The first integration experiment should preserve the existing working renderer
and compare a separate candidate build at this seam. It must include actual
CPU/MPEG writes, overlapping and partial VRAM writes, GPU-to-CPU reads,
render-to-texture/feedback and list completion. These are correctness effects,
not presentation-only details. The README describes callbacks for preserving
GPU-newer color data before CPU writes and retaining CPU-written movie uploads;
the prior PSPRecomp movie ownership regression must be reproduced here.

Start with bounded low-level GE lists and the already reached GoW movie/Attica
workloads; extend only consumed states. Declare pixel/numerical tolerances and
compare VRAM effects, resource lifetime, completion and callbacks as well as
images. A software renderer derived from the same code is useful corroboration;
record its ancestry and qualify the runnable low-level reference scope.
Shader compilation, a D3D12 triangle or an upstream screenshot alone does not
pass the contract. D3D12 is an eligible Windows optimization; retain a functioning
portable backend and gate Windows headers/dependencies accordingly.

Before executing the candidate, redirect TEMP/TMP, saves, captures and caches.
`pipeline.cpp` supports `SR_D3D12_PSO_CACHE` for the pipeline cache path; place
it on verified F:/G: storage. Record the actual hardware adapter versus WARP,
effective backend, scale and build identity. Performance measurements use the
hardware path, original guest time and fresh content rather than repeat presents.
`beads-tud.30.13` owns this experiment. The
[October 23 compile receipt](reference-results/KILLZONE-D3D12-COMPILE-20261023.json)
records root verification of ten pinned source/license files and successful
MSVC compilation of the genuine vertex-capture translation unit plus a header
probe. There is no linked adapter or device/packet execution. GoW's 40-byte
`GpuVertex` and full `GpuDraw` differ from Killzone's 44-byte `GeVtx` and
callbacks that read its `GeState`; a real integration needs an explicit state,
vertex and VRAM ownership bridge.

For the October 23 compile-only experiment, process cache overrides do not yet
establish safe GPU execution under the workspace storage rule. Microsoft's
[ShaderCacheControl documentation](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device9-shadercachecontrol)
requires developer mode, and its
[cache-kind documentation](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_shader_cache_kind_flags)
describes driver-managed controls as hints. Application PSO cache redirection
alone does not prove where all driver output goes. Keep device initialization
out of the compile experiment; qualify storage before a later GPU run.

## GoW: harvest behavior, not unchecked assumptions

The existing `rt_gpu.c` is an SDL3 Vulkan/D3D12 backend, already connected to
GoW's `GpuDraw`/40-byte vertices. A [separate packet adapter now compiles and
links](GOW_GPU_CONTRACT_BUILD_RESULTS.md), with unchanged software fallback
available as a separate implementation. This has lower bridge cost than the
Killzone interface; device execution, ownership/pixel comparison, cache storage
and measured benefit remain open. Its missing-texture fallback and unsupported
states are fenced in the test candidate, not accepted as game behavior.

The pinned GoW donor reports complete level-load tours and working movies,
audio and saving, while explicitly saying neither game has a complete
playthrough. Its source-written tour positions the player with `--warp` and
protects health with `--god`; that is level-load/rendering evidence, not a
natural progression or combat pass for our product.

Its phase-11 audit reports 199 CoO imports: 158 implemented handlers and 41
constant-return handlers. A constant result is not automatically fake success:
a synchronously completed operation or a coherent-memory implementation can
legitimately remove internal work when subsequent observations still agree.
Test that claim at the LLE boundary, including errors and intervening callbacks.
`rt_hle.c` also logs unknown calls with `-> 0`; unknown-success fallback does
not establish a contract and must become an explicit unsupported boundary in a
candidate until implemented. Do not import it as a progress mechanism.

Compare two bounded choices using the owned input: reuse a complete donor
runtime/profile, or adapt selected media/renderer/scheduler families into the
current runtime. Select by matched behavior, integration cost and measured
performance, not by code originality. No whole-runtime replacement is selected
by this catalog. Each running implementation keeps one authoritative guest
memory, allocator, UID and scheduler domain.

The shared source policy currently rejects external-oracle identifiers in
shipping sources, which would also reject retained donor copyright headers.
`beads-tud.30.17` must make licensed native component admission explicit while
keeping strict-target linkage isolated. Preserve attribution; do not erase it
to pass a purity scan. No source-policy/runtime change is claimed here.

## Investigation status

The October 23 Registry follow-up inspected Nakagawa's pinned `src/rt/hle.c`
and `hle_thread_selftest.c`. Open/Close provide a useful handle-store candidate,
but Open ignores RegParam fields and serves a modeled tree with an optional
JSON overlay; it does not parse the owned binary Registry files. The source
labels most errors and write behavior as project choices. Its 512-slot handles
can reuse a closed numeric value. Adapt useful operations into the existing
Kernel's memory/UID domain and compare the reached original caller; this source
review does not qualify those choices. The file declares GPL-2.0-or-later and
retains upstream notices; the catalog now hashes the selected implementation,
selftest, notice and repository license. The subsequent
[bounded Registry adaptation](REGISTRY_NATIVE_CONTRACT_RESULTS.md) adopts the
Open/Close boundary into the actual Kernel under GPL-3.0-or-later, preserving
all notices. Original handles alias zero; the donor's tagged independent slots
were replaced with a matching reference-count model. Two fresh 14-operation
pairs pass, while caller-class, tree, persistence and asynchronous scope remain
open. The strict core and default selected family do not link this candidate.

Eight top-level revisions and Killzone's runtime gitlink are pinned. Selected
documents, interfaces and implementation excerpts were downloaded and hashed
under `G:/Temp/Codex/psprecomp/donor-investigation-20261022/`; the source receipt
lists their exact origins and hashes. This is a source review, not an audit of
every file or license dependency, and no upstream binary or game was launched.
The current integration still uses the earlier frozen framework pin recorded
by its receipts; the catalog's upstream identities do not change that build.

Local reproduction remains open for the unintegrated components. The bounded
allocator comparison under `beads-tud.30.11` has passed on the retained and
exact-game dispatchers; its broader consumer/performance gates remain open. The separate
[delivery acceptance inventory](reference-results/NATIVE-DELIVERY-GATES-20261022.json)
records the required contract, performance, game and genuine-XMB outcomes;
PLAN owns their order. No hardware session, runtime gate or product gate passed
as a consequence of writing this catalog.
