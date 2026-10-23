# PPSSPP XMB foundation experiment

The pinned upstream Windows headless runner renders our owned 6.61 XMB with
the Allegrex **interpreter** and portable software renderer. Three fresh
profiles exercise Game -> Saved Data Utility -> Game -> Video -> Game through
ordinary controller input. The empty utility shows "There is no data." An idle
control stays on Game at the corresponding observation times. Root inspected
the actual captures. This is a working donor foundation, not completion of
PSPRecomp's native XMB or its LLE/HLE and performance acceptance gates.

Revision: `31e94fcf68e55d4794e436236dfcde10c817c0fb`. The executable is the
`Windows x64 build` artifact (ID `12511535336`) from upstream
[workflow run 39973288740](https://github.com/hrydgard/ppsspp/actions/runs/39973288740).
Its SHA-256 is `c16c74cfb4e5bb7215bf6fdac5944cfb89ede5226d8924cd77126c084eccb386`.
Root downloaded and pinned the matching source and reviewed the interpreter,
CLI, module loader and bridge/Chkreg paths. This run used the upstream binary;
root has not yet reproduced its source build.

The [structured receipt](reference-results/PPSSPP-XMB-FOUNDATION-20261023.json)
pins the source/archive provenance, runs, images and review. No executable,
firmware, registry contents or screenshots are distributed in this repository.

A separate debugger observation at 12,000,000 emulated microseconds records
19 loaded modules, including VSH, PAF, the bridge and common GUI/util. The
reported guest clock is 222MHz. An earlier observation caught the initial
stepping broadcast at only2,138us and was rejected; the accepted snapshot
checks both the requested time and the stopped CPU state. Loading a module
does not qualify all of its code or APIs. This observation uses read-only
module/thread queries and a run-until-time request, with no register overrides.

## What actually ran

Each fresh profile receives all 407 hash-checked owned decrypted flash0 files,
plus private copies of the two owned flash1 registry files. Original files are
checked again after execution. The runner does not open or mount a game.
Function replacements and the vertex decoder JIT are disabled. The requested
main CPU is the instruction interpreter; the pinned CLI passes that selection
to `CoreParameter`, whose interpreter branch calls `MIPSInterpret_RunUntil`.
This does not make the inherited HLE kernel or devices original hardware.

The script requests Cross at emulated second 8, Circle at 12, Left at 16 and
Right at 20, with screenshots at 6/10/14/18/22. Each run stops at 24 emulated
seconds with exit 0 and 1,380 reported flips across 23 complete sample seconds.
The first capture at second 6 still shows the animated startup/loading screen;
its historical `game-before.png` filename is not a menu-ready assertion.
The idle control omits those presses. Captures show the utility and Video only
in the input runs. The clock and animated background vary; pixel identity is
not an acceptance criterion for this exploration.

All runs are headless and muted, below normal host priority, with process
affinity limited to four logical CPUs. The runner records all-thread CPU time
and wall time. Headless runs are unpaced: their flip counts and speed do not
qualify original-cadence performance, fresh content cadence, audio or latency.
No GoW playtest or PSP hardware was used.

## Reproduce

Use a fresh scratch directory and the owned input manifest/flash1 paths. The
following downloads only upstream source and binaries, never firmware:

```powershell
$task = 'G:\Temp\Codex\psprecomp\xmb-foundation-reproduce'
New-Item -ItemType Directory -Path $task -ErrorAction Stop | Out-Null
$env:TEMP = Join-Path $task 'tmp'
$env:TMP = $env:TEMP
New-Item -ItemType Directory -Path $env:TEMP | Out-Null
$rev = '31e94fcf68e55d4794e436236dfcde10c817c0fb'
Invoke-WebRequest "https://codeload.github.com/hrydgard/ppsspp/zip/$rev" `
  -OutFile "$task\source.zip"
# Expected source.zip SHA-256:
# 6811dca59c5b43e5875496bf5014e5c52a024b1d6791d23e90704395d373e05b
Expand-Archive -LiteralPath "$task\source.zip" -DestinationPath $task
& 'C:\Program Files\GitHub CLI\gh.exe' run download 39973288740 `
  --repo hrydgard/ppsspp --name 'Windows x64 build' --dir "$task\official-build"

& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B `
  tools/pspref/xmb_foundation.py `
  --installation "$task\official-build" --source-root "$task\ppsspp-$rev" `
  --input-manifest '<owned-inputs>\input-manifest.json' `
  --flash1-root '<owned-flash1>' --output "$task\route-01"
```

Repeat with fresh `route-02` and `route-03` directories. Use `--route idle`
for the control. The fixed executable/source/manifest hashes reject unexpected
inputs before process creation. `observations_complete` means captures and
the bounded run completed; visual/input review remains required. The runner
also offers `--cpu jit` for a separate future core comparison; that mode was
not exercised by this experiment and is not our static AOT implementation.

## Adoption boundary

The pinned source actually loads VSH's bridge, PAF, common GUI/util and other
firmware modules. Its bridge HLE surface intercepts only three host operations;
the remaining bridge exports can execute firmware. This is a useful complete
starting point for the XboxLLE interpreted-to-native method. Preserve that
working core's memory, allocator, UID, scheduler and device authority in one
separate build while introducing native code. Avoid a second Kernel domain.

The donor is not a perfect oracle. Its Chkreg PSCode provider writes a fixed
eight-byte code. Its kernel-module preloading approximates boot order, and
upstream [XMB implementation notes](https://www.ppsspp.org/docs/development/ppsspp-internals/vsh/)
identify driver paths relying on omitted kernel functions. These remain
explicit qualification gaps; their presence in a booting donor does not
validate them for PSPRecomp. Jpcsp remains the fallback and a source of bounded
original-firmware counterparts. The [certificate audit](VSH_PSCODE_SOURCE_AUDIT.md)
and the existing native consumer's `61001D64` stop remain valid.

Next, reproduce the headless source build and establish a native-function
dispatch seam inside that same core. Keep one all-interpreted reference build
and one fixed build with a small owned firmware function compiled natively;
compare returns, memory, context, continuation, scheduling and guest-visible
time, including an injected mismatch. Uncompiled owned code remains interpreted
under the selected build. Expand the compiled map after each comparison.
The existing donor JIT can help diagnose CPU behavior; it does not establish
static recompilation or matching HLE contracts.

The upstream project declares GPL-2.0-or-later, with separate component terms.
The authored Python runner is MIT. Any adopted/redistributed core needs its
component notices and corresponding source/build obligations preserved. This
experiment does not grant release clearance. PLAN.md owns the next execution;
GoW and the eight parked WIP files remain untouched.
