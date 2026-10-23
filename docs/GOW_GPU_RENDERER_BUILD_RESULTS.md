# Unexecuted GoW GPU renderer candidate

A separate actual-game executable now builds with the rectangle sampling fix
that passed the bounded Vulkan packets. Root independently rebuilt it and
reviewed the emitted link response. Neither game executable was launched;
gameplay, renderer selection/defaults and performance remain unqualified.
Full game playtests remain suspended.

The public builder derives from the pinned donor's unmodified runtime sources.
It reuses the qualified rectangle transformation and removes its packet-only
counter declaration/call. It adds no substitute counter or success stub. The
injected vertex metadata, eligibility/grouping logic, vertex header and HLSL
match the packet derivation. This is equivalence of that functional patch,
not of the complete instrumented packet and game backends.

The link retains 130 of the previous corrected game candidate's 132 direct
object/resource inputs. Only `rt_gesoft` and `rt_gpu`, the two vertex ABI
consumers, are rebuilt. The actual game main/core, all 107 AOT objects,
corrected game profile and coroutine remain selected. The new derivation does
not carry the prior separate software pixel-kernel optimization; that working
candidate remains available unchanged. Four SPIR-V/DXIL shaders compile and
are embedded. This build does not execute either graphics backend.

The receipt also resolves and hashes all 33 explicit library arguments. Their
names/flags are retained, but the historical base did not hash those archives;
this does not establish their historical byte identity. No transitive linker
dependency census is claimed. The donor's startup `--renderer soft|gpu|both`
choices remain; this is a build-selected patch candidate, not adoption of GPU
as the default. There is one inherited Kernel/memory/scheduler domain.

Root confirmed the actual 132-input response, retained entry/AOT identities and
33 library tokens/hashes. The packet runner rejects the GAME receipt before
process creation; three malformed counter-removal cases also reject. The
[structured receipt](reference-results/GOW-GPU-RENDERER-BUILD-20261023.json)
pins both builds, source derivation and independent review. Binary hashes differ
between output locations; no byte-identical executable claim is made.

Build only, from the worktree root, using a fresh output directory that does
not yet exist:

```powershell
$env:TEMP = 'G:\Temp\Codex\psprecomp\native-resume-20261023\tmp'
$env:TMP = $env:TEMP
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B `
  tools/gow_native/gpu_renderer_candidate.py `
  --output 'G:\Temp\Codex\psprecomp\gpu-renderer-game-candidate-20261023\fresh-build'
```

The helper redirects its toolchain environment to G:, compiles and links, and
emits a GAME-specific receipt. It has no execution step. GPL donor attribution
and distribution obligations remain as recorded in the donor inventory; owned
game content and generated artifacts stay outside version control.
