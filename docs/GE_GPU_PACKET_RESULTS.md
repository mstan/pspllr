# Native GPU packet comparison

The original GoW GPU packet baseline runs bounded, headless Vulkan packets on
this host. Plain/clear sprites and the valid stride-16 transfer match; its
textured sprite and partial-write render-to-texture case fail the independent
pixel comparison. A newer [build-selected rectangle candidate](GE_THROUGH_RECT_RESULTS.md)
now matches both failed cases, the retained cases and two UV controls, with
separate sampler/fallback rejection controls. Both remain experimental; the
working portable renderer stays in place. The baseline history follows.

The first GPU execution exposed two fixture errors: thread start cleared its
packet-address registers, and the fixture mistook successful queue ID1 for an
error. Both adapters now install inputs after start and accept nonnegative
queue IDs. Packet arrays, vertices, source texels and the independent Java
renderer are unchanged. The refreshed software reference retains all five
previous 1MiB span hashes and still rejects its one-byte corruption.

The corrected RTT run issues two GPU draws, including one render-target texture
sample. Its 16 CPU-written pixels and 32 retained GPU source pixels are exact,
and source/destination guard checks pass. Its full 1MiB destination differs at
byte4104: pixel(2,2) is `0x5A000305`, while software produces `0x5A1E2024`.
The ordinary textured sprite also selects source texel(0,0) at its first
pixel where software selects(1,1); all36 changed pixels differ. The precise
cause was localized to the interpolation/sampling boundary; the newer bounded
candidate follows the software contract explicitly. Stride-2 transfer also differs and remains an
unsupported diagnostic outside contract acceptance.

A [boundary diagnostic](reference-results/GE-TEXTURE-BOUNDARY-20261023.json)
changes only the synthetic UV inputs to .25/6.25 and .75/6.75. Root reproduced
both complete 4,096-byte framebuffer matches and the unchanged .5/6.5 baseline
rejection. All 133 other link inputs, including the renderer, remain unchanged.
This localizes the observed sensitivity to integer texture-coordinate
boundaries in this packet; it does not establish the PSP tie rule or justify
changing production sampling by itself. The original baseline remains failed;
the newer source-derived candidate has separate comparison evidence.

The diagnostic builds reused the installed Visual Studio vcpkg root with a
process-local `VCPKG_ROOT`. Its verified matching version marker bypasses the
initializer's bootstrap branch. No installation or global setting was needed;
this avoids repeating the earlier toolchain setup stalls.

The [public runner](../tools/gow_native/run_gpu_contract.py) compares actual
bytes and input/guard/completion observations, records child process CPU time,
and exits1 for these real mismatches even though each child fixture exits0.
Its declared GPU identity and software-job-count differences cannot waive
pixels, packets, guard errors or draw counts. Twelve offline corruptions are
rejected. An independent read-only review reproduced the raw-output findings.
The [structured receipt](reference-results/GE-GPU-PACKETS-20261023.json) pins
all runs, fixes, inputs, comparisons and review records.

These are bounded device packet comparisons against maintained software GE.
They execute no original firmware or PSP hardware. RTT covers the full
destination and64 reported source pixels; full native source spans, callback
bodies and asynchronous queue lifetime are not compared. The subsecond run
times include device startup and establish no game FPS, input/audio latency
or whole-process gameplay CPU result. No renderer or product gate is closed.

The owner permits C: cache/scratch use, with F:/G: preferred. Test profiles and
outputs remain onG:; driver-owned cache redirection is unproven. Full game
playtests remain suspended and PSP hardware is not used.

From the worktree root, reproduce against the reviewed private build with a
fresh output directory (exit1 is the expected retained-baseline result):

```powershell
$env:TEMP = 'G:\Temp\Codex\psprecomp\native-resume-20261023\tmp'
$env:TMP = $env:TEMP
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B `
  tools/gow_native/run_gpu_contract.py `
  --build-receipt G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\gpu-contract-build-partial-final-gpu-root-01\receipt.json `
  --output G:\Temp\Codex\psprecomp\gpu-packets-20261023\repro-01
```

Use `--case sprite`, `clear-sprite` or `transfer-stride16` for a passing bounded
case. Build commands remain in the [GE reference README](../tools/pspref/ge/README.md#partial-write-preservation-case);
use the current reference runner and a fresh reference receipt after an adapter change.
