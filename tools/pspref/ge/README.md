# JPCSP software GE reference fixture

This fixture runs tiny synthetic PSP GE packets through the pinned JPCSP list
executor and its original software renderer. It records the fetched command
order, list completion state, and resulting VRAM words or framebuffer region
hash. The packets and vertices are generated inline; no firmware, GoW files,
disc images, or other game data are used.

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

JPCSP is GPL-3.0-or-later software. This repository addition contains only a
small adapter and runner that load the separately pinned external JPCSP build;
JPCSP source code and binaries are not copied into this repository.

Run with Python 3.12 and the pinned JDK 17 from a worktree:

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
