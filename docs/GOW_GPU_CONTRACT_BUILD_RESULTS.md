# GoW GPU packet adapter: built, unexecuted

The pinned GoW donor already provides an SDL3 GPU backend for Vulkan and
Direct3D 12. Its GE path supplies the existing `GpuDraw` and 40-byte `GpuVertex`
interface directly. This avoids the state/vertex bridge required by Killzone's
backend, but does not establish correctness or a performance benefit.

The root reproduced compilation of six adapter/runtime objects and linking of
a separate executable. All 132 baseline link inputs were checked against the
frozen profile map; missing/stale entries and a changed hash were rejected.
The link selects the corrected UCUS98653 profile objects. The
[build receipt](reference-results/GOW-GPU-CONTRACT-BUILD-20261023.json) pins
sources, derived objects, link inputs and the independent root review.

The executable contains the existing synthetic GE packets through the actual
`rt_hle` enqueue path, selecting GPU drawing without software rasterization.
Four packets have existing matching reference evidence; the stride-2 transfer
remains diagnostic-only. A separate observations-only case constructs two
disjoint VRAM targets, publishes a CPU write through `rt_ge_cpu_wrote`, samples
the source target and reads both targets back through `rt_gpu_sync_span`.
It retains full guards and a 1 MiB destination dump. That sequence does not
invoke a GE transfer. A separate [JPCSP software-GE reference](GE_RTT_REFERENCE_RESULTS.md)
now interprets the same authored packet/vertex/sentinel/CPU-write inputs with
the maintained software interpreter and retains five full 1 MiB spans. This
does not compare native GPU pixels: the current native binary captures only
the destination span, and it was not executed for that reference. The
reference's positive comparator probe compared its destination file with
itself; a one-byte mutation was rejected. Those are comparator checks, not
native pixel evidence. The runner supports three explicit candidate spans for
future comparisons, but this result contains no three-span/native agreement.
Exit zero from the native observations-only case still means dispatch/guard
observations completed, not pixel qualification.

The packet inputs are authored in a GPL-3.0-only adapter and mirror
`tools/gow_native/gpu_contract.c`; the independent implementation is JPCSP's
maintained GE interpreter/software renderer. The software reference performs
ordered JPCSP `Memory.write32` calls between completed lists, directly mutates
emulated VRAM, and cannot execute `rt_ge_cpu_wrote` or establish GPU cache
coherence. It observes FINISH/END status and callback attempts but suppresses
callback bodies because it does not boot the PSP kernel. Its addresses are
derived from the selected UCUS98653 profile constants and donor allocator, not
observed on a GPU run. No performance claim follows.

Derived guards reject the packet states outside this small corpus. Missing
textures are rejected after the donor's actual texture lookup instead of
silently becoming untextured draws. The original software renderer and game
route remain available. There is no per-state software fallback claim.

Reproduce the build only, using non-C: `TEMP`/`TMP`:

```powershell
python -X utf8 tools/gow_native/gpu_contract.py `
  --reference-receipt 'G:\Temp\Codex\psprecomp\ge-contract-20261022\root-review-03\receipt.json' `
  --output 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\gpu-contract-build-new'
```

No native GPU contract executable or GPU device was run for this evidence; the
headless JPCSP software reference was run separately. Driver-cache storage is
still unqualified under the workspace rule. Microsoft's
[ShaderCacheControl](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device9-shadercachecontrol)
requires developer mode, which is not enabled here. Vulkan's
[internal-cache control](https://docs.vulkan.org/refpages/latest/refpages/source/VkDevicePipelineBinaryInternalCacheControlKHR.html)
is conditional on an implementation property and must be supplied when creating
the device; it has not been integrated or tested in this SDL build. Process
environment overrides alone do not qualify the driver's storage behavior.

This is a private GPL-3.0 experiment with the existing donor notices and
[license](licenses/GPL-3.0.txt). Strict runtime targets do not link it. Neither
game/XMB acceptance nor a CPU/GPU performance gate is closed by this build.
