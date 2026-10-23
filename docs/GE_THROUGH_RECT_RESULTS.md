# Bounded GPU rectangle sampling

The build-selected Vulkan candidate now matches the previously failing textured
sprite and partial-write render-to-texture packets. Root rebuilt the public
derivation and reproduced seven passing cases and two expected rejection
controls. This qualifies the recorded packets, not a game renderer or its
performance. Full game playtests remain suspended; no PSP hardware was used.

| Root case | Compared output | Result |
|---|---:|---|
| Plain sprite / clear sprite | 4,096 bytes each | Exact |
| Valid stride-16 transfer | 128 bytes | Exact |
| Textured sprite, .5/6.5 UVs | 4,096 bytes | Exact |
| .25/6.25 and .75/6.75 controls | 4,096 bytes each | Exact |
| Partial CPU-write / target sampling / readback | 1,048,576-byte destination | Exact |
| Analytic path disabled | 4,096 bytes | Old pixel mismatch rejected |
| Shader dimension mismatch injected | 4,096 bytes | Original sampler selected; mismatch rejected |

The RTT run retains all 16 CPU patch pixels and 32 earlier GPU pixels outside
the patch, with source/destination guards intact. It issues two GPU draws,
including one target-texture draw. The ordinary texture and RTT cases each
record one eligible analytic metadata batch and zero guard errors. Both
rejection controls exit0 inside the fixture and exit1 in the comparison wrapper;
success of a child process cannot waive the pixel comparison.

The [public builder](../tools/gow_native/gpu_through_rect.py) carries raw PSP
fixed-16 rectangle endpoints, raw texture coordinates and logical dimensions
as flat vertex data. The shader follows the retained software rectangle's
orientation, operation order and nearest texel selection. It uses integer
texture loads for eligible rectangles. There is no epsilon or fixture-specific
coordinate adjustment. The independent maintained software GE supplies the
observed contract; this does not establish an unmeasured hardware tie rule.

Eligibility requires through mode, nearest min/mag filters, no projection or
mips, destination scale1 and no aspect squeeze. Unreplaced decoded textures
must have matching physical and logical dimensions. Target snapshots also need
source scale1 and exact dimensions. A shader `GetDimensions` check falls back
to the original sampler if dimensions differ. Other primitive/mode paths retain
their original sampler.

Root review corrected a quadratic metadata scan and a mutation-order error:
each contiguous six-vertex sprite is now validated before any member changes.
Root also caught and corrected a link error before execution. The final build
retains the authenticated packet-test main/core objects, changes four of134
link inputs and preserves the other130 exactly. It rebuilds both C consumers of
the expanded88-byte vertex ABI and generates matching SPIR-V and DXIL shaders.
Only Vulkan/SPIR-V ran, on an RTX3080Ti; D3D12 remains unqualified.

The [structured receipt](reference-results/GE-THROUGH-RECT-GPU-20261023.json)
pins the public source, independent references, builds, nine root runs, raw
outputs and costs. The prior baseline's real mismatches remain preserved in
[the original packet results](GE_GPU_PACKET_RESULTS.md). GPL source/notice and
release obligations remain applicable; no generated shader, executable, game
image or firmware is committed.

From the worktree root, build into a fresh directory. The builder compiles and
links only; it does not run a game or GPU:

```powershell
$env:TEMP = 'G:\Temp\Codex\psprecomp\native-resume-20261023\tmp'
$env:TMP = $env:TEMP
$py = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
& $py -X utf8 -B tools/gow_native/gpu_through_rect.py `
  --base-build-receipt 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\gpu-contract-build-partial-final-gpu-root-01\receipt.json' `
  --mode exact --output 'G:\Temp\Codex\psprecomp\gpu-sprite-public\repro-build-01'
& $py -X utf8 -B tools/gow_native/run_gpu_contract.py `
  --build-receipt 'G:\Temp\Codex\psprecomp\gpu-sprite-public\repro-build-01\receipt.json' `
  --case textured-sprite --output 'G:\Temp\Codex\psprecomp\gpu-sprite-public\repro-texture-01'
```

Run `sprite`, `clear-sprite`, `transfer-stride16` and `rtt-partial` separately
with fresh output directories for the remaining supported baseline cases.
`--mode sample-control` and `--mode dimension-fallback` build diagnostic
variants; their textured-sprite comparison must exit1. UV controls use
`--uv-endpoints uv025` or `uv075`, plus `--uv-reference-receipt` pointing to the
corresponding frozen independent reference under
`G:\Temp\Codex\psprecomp\gpu-review-20261023\reference-runs\uv025-all\receipt.json`
or `uv075-all\receipt.json`.

Coverage remains limited to these zero-offset, scale1 packets. Broader
ownership, callback/queue lifetime, general GE,
movie/Attica regression and original-cadence performance remain open. Packet
startup timings cannot establish game CPU use or fresh-frame speed. The working
portable renderer remains available and unchanged.

## Final full source comparison

The [source-span extension](../tools/gow_native/gpu_source_span.py) now compares
the complete 1 MiB final source as well as the 1 MiB destination in the partial
CPU-write RTT case. Both match the independent software reference in two fresh,
muted Vulkan runs. This checks every byte at the final boundary instead of
relying on 64 sampled source words and native guard predicates.

It adds serialization only after the two existing final sync calls. There is
no extra readback before the CPU patch, and no packet, CPU-write notification
or ordering change. An intermediate readback would drain GPU work and could
hide the coherence behavior being tested. The build replaces only the partial
adapter object, retaining 133 of 134 direct input paths/hashes, including the
authenticated bounded main/core. The actual game candidate remains unlaunched.

Root tightened the runtime validator to require the known frozen base, exact
two-edit adapter derivation and actual response input set. Eight malformed
receipt/source cases reject before process creation. Four source-byte
mutations and truncation/append cases reject; the public offline command exits
1 for a source corruption at byte 65,536 while the unchanged destination
matches. The [structured receipt](reference-results/GE-FINAL-SOURCE-SPAN-GPU-20261023.json)
pins both runs, raw spans, build and independent review. This does not qualify
asynchronous queues, callback delivery, other ownership sequences or game
performance. No PSP hardware was used.

Reuse the same `$py` and G: temporary environment above. These are separate
build and bounded packet commands; each output must be fresh:

```powershell
& $py -X utf8 -B tools/gow_native/gpu_source_span.py build `
  --output 'G:\Temp\Codex\psprecomp\gpu-source-span-20261023\repro-build-01'
& $py -X utf8 -B tools/gow_native/gpu_source_span.py run `
  --build-receipt 'G:\Temp\Codex\psprecomp\gpu-source-span-20261023\repro-build-01\receipt.json' `
  --output 'G:\Temp\Codex\psprecomp\gpu-source-span-20261023\repro-run-01'
```
