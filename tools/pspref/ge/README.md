# JPCSP software GE reference fixture

The original `run_reference.py` fixture runs tiny synthetic PSP GE packets
through the pinned JPCSP list executor and its original software renderer. It
records the fetched command order, list completion state, and resulting VRAM
words or framebuffer region hash. Its packets and vertices are generated
inline; no firmware, GoW files, disc images, or other game data are used.

The reference is pinned to JPCSP revision
`cd20cf312b358b4260f26f6754f9c62926c70ba6`, source archive SHA-256
`e9ccee62d314db6e5e869b002f6a0493f200f28fcac955340b4cf19a98462297`, and
`source/bin/jpcsp.jar` SHA-256
`cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d`.
The runner verifies the recorded archive identity in the build manifest and
hashes the actual JAR. It does not rehash the original archive. It compiles only this
adapter against that external pinned build; it does not copy or patch JPCSP
sources.

The executable boundary is JPCSP's real `VideoEngine.update()` and private
`executeList()` loop, which fetches each word through `PspGeList.readNextInstruction()`
and dispatches through public `VideoEngine.executeCommand(int)`. The software
backend is upstream `RESoftware`; its draw path reads vertex data from PSP
memory and rasterizes into PSP VRAM. The primary cases exercise a 2D sprite draw,
the same draw while the original `CLEAR` mode is active, a 2x2 32-bit
`TRXKICK` transfer with 16-pixel row strides and padding guards, and one
nearest-filtered, non-swizzled 8x8 ABGR8888 texture sprite. The texture fixture
uses a 16-word pitch, 16-byte alignment, varied texels, and sentinel row and
boundary guards. A fifth stride-2 transfer is retained only as a diagnostic
outside the pinned PSPSDK copy-image argument preconditions; it cannot establish
a donor defect. The runner records exact command words and names, final list
status, write counts, pixel samples, texture source/guard state, and hashes or
copied words.

The separate `GeRttContractFixture` and `run_rtt_reference.py` exercise a
two-list CPU-write/render-to-texture sequence over disjoint 512x512-word
(1 MiB) source and destination spans. The first list renders the source; after
that list reaches FINISH/END, the fixture writes an 8x8 varied ABGR8888 region
through ordinary ordered JPCSP `Memory.write32` calls. The second list samples
that source as a nearest-filtered, non-swizzled texture and writes a 6x6 region
to the destination. Both lists complete with status zero and set finished,
ended, and done. The fixture retains initial and intermediate/full final source
and destination dumps, the 36 destination texels and full-span guards. Root
reproduction confirmed that all five 1 MiB raw-span hashes match the earlier
worker reference after correcting the source-derived allocation addresses; see
[the RTT result](../../../docs/GE_RTT_REFERENCE_RESULTS.md) and its
[machine-readable receipt](../../../docs/reference-results/GE-RTT-REFERENCE-20261023.json).

This is a software-reference result only. The packet words, vertices,
sentinels, and CPU texel formula are authored in the GPL-3.0-only Java adapter
and mirror the synthetic inputs in `tools/gow_native/gpu_contract.c`; the
independent part is JPCSP's maintained GE interpreter and software renderer.
JPCSP directly mutates emulated VRAM, so the reference cannot call the donor's
`rt_ge_cpu_wrote` or establish PSP GPU ownership/coherence. It suppresses the
FINISH/sync callback bodies (only attempts and list status are observed), and
does not boot the PSP kernel. It is not a comparison against native GPU output.
The current native RTT binary captures only the destination 1 MiB span. The
runner accepts three explicit candidate spans for future comparisons, but this
result does not imply three-span or native GPU agreement. The positive
comparator probe used the reference destination file as its own candidate; a
one-byte mutation was rejected. Those probes verify comparator behavior only.

The default packet addresses are source-derived for the selected UCUS98653
profile, not observed from a GPU run. Its generated `module_info.c` sets
`RT_IMAGE_BASE=0x08804000` and `RT_IMAGE_SIZE=0x0036CA7C`; the sum
`0x08B70A7C` is passed to `rt_hle_init`. `k_mem_init` rounds the heap start to
`0x08B70B00`, then the fixture's first four 0x100-byte `k_alloc` blocks produce
list/vertex addresses `0x08B70B00`, `0x08B70C00`, `0x08B70D00`, and
`0x08B70E00`.

Texture fixture legality follows PSPSDK's `src/gu/sceGuTexImage.c` at the
same pinned commit used for the transfer contract:
[pinned source](https://github.com/pspdev/pspsdk/blob/6ef2b21dc440ef8d4125f000301faaa2a470975e/src/gu/sceGuTexImage.c).
Its `GU_DEBUG` preconditions require a 16-byte-aligned texture pointer,
power-of-two width and height in 1..512, and buffer width in 1..1024. This case
uses an 8x8 image, 16-word pitch, and 16-byte-aligned pointer. `GU_NEAREST` is
value zero in the pinned [PSPSDK GU header](https://github.com/pspdev/pspsdk/blob/6ef2b21dc440ef8d4125f000301faaa2a470975e/src/gu/pspgu.h).
These open-source SDK contracts support fixture legality only; they do not
establish Sony SDK or hardware behavior.

The pinned source anchors are `source/src/jpcsp/graphics/VideoEngine.java`
(`update` at 788, `executeList` at 1199, its list fetch/dispatch at 1230–1240,
and public `executeCommand` at 1514), `source/src/jpcsp/graphics/RE/software/RESoftware.java`
(software backend declaration at 38–40, sprite raster dispatch at 113–125, and
software vertex reads at 314–331), and
`source/src/jpcsp/graphics/VideoEngineUtilities.java` (software-mode early
return from GPU-to-memory copy at 296–304). The bounded source index used for
this investigation was the pinned `source/src/jpcsp/graphics` tree; there is no
separate GE index file in the reference archive.

The process runs with `java.awt.headless=true` and sets both JPCSP display and
GE rendering to `RESoftware`. It deliberately does not call `VideoEngine.start()`:
on Windows that method starts `VideoEngineThread`, whose shared-context setup
creates a WGL context. JPCSP's static module bootstrap still constructs its
hidden AWT GL canvas object, but this fixture never attaches it to a window,
creates a GL context, or invokes the hardware renderer. All settings, Java
preferences, temporary data, and logs go to the private G: run directory.

JPCSP's `FINISH` and `END` commands set the original list's finished, ended,
and done status. The fixture observes the finish and sync callback boundaries
but overrides their bodies: the original callback maps are populated by the
PSP kernel boot path, which this bounded reference intentionally does not run.
Therefore callback behavior, firmware/kernel services, and hardware GE
behavior remain outside this result. A passed receipt qualifies only these
synthetic software-renderer observations; it is not a product LLE contract or
renderer-candidate acceptance.

JPCSP is GPL-3.0-or-later software. The RTT adapter and matching GoW GPU packet
fixture are GPL-3.0-only. Their packet inputs are authored here; the adapter
loads the separately pinned external JPCSP build and copies or patches no
JPCSP source or binary.

Run the original packet corpus with Python 3.12 and the pinned JDK 17 from a
worktree:

```powershell
py -3.12 tools/pspref/ge/run_reference.py `
  --task-root 'G:\Temp\Codex\psprecomp\ge-contract-extension-20261023' `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output 'G:\Temp\Codex\psprecomp\ge-contract-extension-20261023\reference-rerun-01' `
  --case all
```

The output directory must be fresh and a child of
the G:-local `--task-root`. It contains the structured
`receipt.json`, one JSON observation per case, and retained JVM stdout/stderr.

Run the RTT reference separately with the native Python 3.12 executable. Keep
Python settings, caches, Java settings, and outputs on G:; the Java runner also
places its temporary files and preferences under each output directory.

```powershell
$task = 'G:\Temp\Codex\psprecomp\ge-rtt-20261023'
$env:TEMP = Join-Path $task 'tmp'
$env:TMP = $env:TEMP
$env:APPDATA = Join-Path $task 'appdata'
$env:LOCALAPPDATA = Join-Path $task 'localappdata'
$env:USERPROFILE = Join-Path $task 'userprofile'
$env:XDG_CACHE_HOME = Join-Path $task 'cache'
$env:XDG_CONFIG_HOME = Join-Path $task 'config'
$env:XDG_DATA_HOME = Join-Path $task 'data'
$env:PYTHONPYCACHEPREFIX = Join-Path $task 'pycache'
$env:PYTHONDONTWRITEBYTECODE = '1'
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 `
  tools/pspref/ge/run_rtt_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --task-root $task `
  --output (Join-Path $task 'reference-rerun-01')
```

The output directory must be fresh and under the G: task root. It contains
`receipt.json`, the observation, five full raw spans, and retained JVM logs.
This command runs only the headless JPCSP software GE reference; it does not
launch the GoW executable or initialize a GPU.

## Partial-write preservation case

The separate partial-write case leaves first-draw pixels outside a 4x4 CPU
patch. It reuses the legacy runner helpers and preserves the original case.
Use the same G: process-local environment redirects shown above, then run:

```powershell
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B `
  tools/pspref/ge/run_partial_reference.py `
  --task-root 'G:\Temp\Codex\psprecomp\ge-rtt-partial-20261023' `
  --output 'G:\Temp\Codex\psprecomp\ge-rtt-partial-20261023\reference-rerun-01'
```

A future candidate comparison accepts `--candidate-destination <raw-file>`;
add the two source-span options for a three-span comparison. A destination-only
comparison is reported as partial coverage. Software self-comparison does not
qualify a native GPU.

To build the optional GPU packet candidate, pass the existing five-case corpus
receipt plus the new partial-write receipt. This command compiles and links;
it does not launch a GPU or game:

```powershell
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B `
  tools/gow_native/gpu_contract.py `
  --reference-receipt 'G:\Temp\Codex\psprecomp\ge-contract-20261022\root-review-03\receipt.json' `
  --rtt-case cpu-write-rtt-partial-preserve `
  --partial-rtt-reference-receipt 'G:\Temp\Codex\psprecomp\ge-rtt-partial-20261023\root-public-reference-01\receipt.json' `
  --output 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\gpu-contract-build-partial-rerun-01'
```

The default selector remains `cpu-write-rtt-readback`. The optional case has a
separate source, object and receipt identity. See the [result and scope](../../../docs/GE_RTT_PARTIAL_RESULTS.md).

## Actual game job replay

`job_reference.py --capture <completed-capture-route> --output <fresh-G-directory>`
imports the actual game's pre-job RAM, VRAM, command/matrix/palette state and
retained vertex attributes into the same pinned original GE/software renderer.
It initializes only the original CPU buffers, without its optional GL thread or
a desktop window. Callback bodies, guest time, kernel service ownership and GPU
coherence are outside this boundary. State translation is explicit fixture code
and remains unqualified where the two outputs disagree.

`--scheduling queued` retains original host-worker scheduling. The observed full
Attica job is not repeatable on that path. `--scheduling serial` calls the
original prepare/raster methods immediately, retaining opcode/pixel algorithms
and guest order, with no timing claim. Its two repeated outputs agree with one
another and still reject the native VRAM output. Exit 0 requires completed-list
observations and exact final RAM/VRAM agreement; a successful JVM alone cannot
pass. Fetch read-ahead/history differences are diagnostic, not contract gates.

`GeJobReference.java` is a GPL-3.0-only development adapter for the retained
GPL-3.0-or-later Jpcsp implementation (including gid15's software renderer).
No JAR, captured game data or renderer is added to shipping targets. The separate
native replay and complete commands are in the
[whole-job result](../../../docs/GOW_GE_JOB_RESULTS.md).
