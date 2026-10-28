# Native GPU texture-color operation

The native GoW renderer now uses a shared integer texture-color job in its
fragment shader. Its byte-domain output matches the original maintained portable
software function in **2,097,152 cases**. The old compiled floating-point formulas
produce **903,984 differing channels** on those same inputs. This closes a bounded
arithmetic mismatch; the whole renderer remains experimental.

[PLAN.md](../PLAN.md) owns execution. Central `beads-tud.30.13` and `.30.16`
track renderer and performance work under campaign `beads-2wy8.1`. The
[structured receipt](reference-results/NATIVE-TEXTURE-COLOR-20261027.json)
pins sources, raw comparisons, actual game captures, build closure and costs.

## What changed and what the reference establishes

The shared `uint4` job preserves primitive-color boosts, integer division/shift,
BLEND rounding, alpha selection, color doubling and the unknown-code ADD aliases.
Values above 255 survive until later color stages. Both the actual fragment
shader and a separate GPU compute caller compile the same HLSL function.

The reference extracts the original portable `GetTextureFunctionOutput` body
verbatim from the pinned maintained software GE source, using scalar vector
carriers and its original enum values. It executes as a standalone C++ program.
The source, enum and license match the pinned Git content, with recorded Windows
checkout line-ending differences. Original attribution and licenses are retained
in [the component notice](licenses/GPU-TEXTURE-COLOR-NOTICE.md).

The input set covers all eight function codes, both alpha modes, both doubling
modes and every primary-red/texture-red byte pair. Other channels are bijective
transforms and environment values are selected dependent combinations. This is
not exhaustive coverage of all independent color/environment tuples. Native and
reference raw outputs are separate files; the native GPU must produce the same
unclamped integer channels. A separately compiled old-formula GPU job supplies
the meaningful negative. The final checker freezes its producers with its data.

This is a runnable software-device arithmetic counterpart with shared ancestry.
It is not independent proof of the whole LLE device. Input interpolation,
sampling, float-to-byte conversion, fog, blending, framebuffer ownership,
callbacks and completion remain outside this comparison. No hardware capture
or game boot occurs in the standalone batch.

The experimental game builder selects the corrected operation by default;
`--texture-color float` retains the old formulas for diagnosis. A build guard
checks the admitted comparison, raw outputs and exact HLSL body. Changing the
actual HLSL boost from +1 to +2 is rejected before building. GPU rendering itself
remains an explicit experimental selection; portable software remains available.

## Actual game behavior and cost

The corrected public-source game build reaches real title/difficulty selection,
the opening and Attica. All nine retained corrected-route images were reviewed:
the character moves and attacks, enemies are present and red-orb gains are
visible. This is the existing short route, not two five-minute gameplay passes.

Across the three common software/game captures, mean RGB channel error improves:

| Capture | Old GPU formula | Integer job |
|---|---:|---:|
| Title, callback 1199 | 5.487 | 2.832 |
| Difficulty, callback 1259 | 1.929 | 1.302 |
| Attica tutorial, callback 4500 | 3.527 | 1.597 |

All three images still differ in RGB. No output tolerance is admitted by this
change. These diagnostic comparisons do not establish guest-visible memory,
alpha/stencil, ownership or callback equivalence. The donor's existing
`--renderer both` path supplies a useful same-frame diagnostic, but shares decoded
GE and guest memory; it is not an independent LLE run or a performance workload.
The runner requires one to four explicit comparison indices and rejects
GPU-only comparisons or missing requested output.

A fresh same-host/settings pair after both shader profiles had run completes
the identical 6,001-row frame/guest-time/primitive/vertex sequence:

| Texture-color package | Host seconds | Process CPU seconds |
|---|---:|---:|
| Old floating formulas | 30.922 | 30.468750 |
| Native integer job | 30.969 | 30.765625 |

Wall cost changes by about +0.15% and CPU by +0.97% in that pair. The result is
**neutral/inconclusive**, not a proven speedup or regression. Earlier separated
25.781/37.265-second observations remain retained; their cause is not established.
Driver cache state was not controlled. These muted/headless unpaced callback
workloads are not fresh-frame, desktop latency, audio or product-performance
qualification, and supply no result for XMB or other games.

The final guarded-default build recompiles only the two renderer objects and
retains the other 130 whole-game inputs. Its renderer source, shader and headers
are byte-identical to the already-executed corrected build; object/executable
hashes differ. The final guarded binary is build-verified here and awaits the
next natural-progression run. SPIR-V executes on Vulkan. DXIL compiles but D3D12
remains unqualified. A changed old Windows SDK compiler hash was rejected; both
formats now use the existing pinned Vulkan SDK compiler, without silently
repinning the changed executable.

## Reproduction and remaining work

With the retained private donor/toolchain inputs available, run the original
software function and actual GPU jobs into a fresh directory:

```powershell
python -X utf8 -B tools/gow_native/gpu_texture_color_check.py --output G:/Temp/Codex/psprecomp/ge-triangles-20261023/texture-color-fresh
python -X utf8 -B tools/gow_native/build_gpu_game.py --packet-build G:/Temp/Codex/psprecomp/ge-triangles-20261023/root-gpu-20261027/receipt.json --reference G:/Temp/Codex/psprecomp/ge-triangles-20261023/root-java-20261027/receipt.json --output G:/Temp/Codex/psprecomp/gow-exact-candidate-20261022/gpu-game-build-color-fresh
```

The maintained build admission binds its recorded reference receipt; a fresh
comparison is additional evidence rather than permission to silently change the
admitted shader. The game builder does not launch a game. A route configuration
must bind its actual executable hash. See [the existing GPU route](GOW_NATIVE_GPU_RESULTS.md)
and native runner documentation for headless/muted execution.

The 27 host methods pass, including dual-renderer preflight rejection and owned
process lifecycle checks. The obsolete C:-TEMP rejection in those small
self-cleaning tests is removed to match the owner's current storage policy.
Raw positive/negative batches, frozen producers, builds, captures, profiles and
failed compiler diagnostics remain active private evidence. No owned assets,
generated game source, shader binaries or executable enter the repository.

Next advance natural gameplay/progression while addressing reached GPU
ownership/completion and remaining rendering contracts. This operation does not
close whole-GE, product performance, extended gameplay or XMB gates.
