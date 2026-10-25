# Jpcsp oracle qualification

## Current reference status: 2026-09-07

Later [bounded Fat/Slim SysMem counterparts](XMB_SLIM_MODEL_RESULTS.md) select
the existing model-specific load-exec/reboot loader, with declared boot
parameters and validated model-specific input staging. They do not qualify
a complete Slim XMB boot or expand the full-boot result below to other models.
The later [kernel memory-edge counterpart](XMB_MEMORY_EDGE_RESULTS.md) uses the
same declared bootstrap, with legal public allocation setup for exact free-space
returns. It qualifies only the enumerated Fat allocation/lifetime slice; the
actual Slim memory-domain mismatch and full-boot limits remain explicit.
Original model/partition routines run through their instruction observer;
the earlier IPL/01g route remains available unchanged.

[PLAN.md](../PLAN.md) is the sole execution plan and comparative burndown.
This document supplies external reference commands and qualification evidence. The pinned source now boots the real 01g IPL and firmware to a
recognizable XMB locally. Three instrumented repetitions now reproduce the
same 59 observed firmware module entries in the same order and save nine
framebuffer images. This is a Jpcsp reference result, not PSPRecomp rendering.

| Item | Verified result |
|---|---|
| Source | `cd20cf312b358b4260f26f6754f9c62926c70ba6`, exported using `git archive` |
| Build | Ant 1.10.15, Temurin OpenJDK 17.0.19+10, Java 8 target; exit 0 in 12.09 seconds |
| Workspace | `../jpcsp-reference/20260907-02/source` |
| Build evidence | `../jpcsp-reference/20260907-02/build-manifest.json` and `build.log` |
| Final JAR SHA-256 | `cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d` |
| Successful local XMB boot | `run-boot-06/reference-window.png`: Game / Saved Data Utility, category icons, wallpaper and clock; independently inspected |
| Ordered reference trace | `qualification-d-01..03`: 59 matching ordered firmware module entries, 468 common / 476 union MMIO keys, 28 handler groups |
| Frame capture | Three 480×272 PNGs per run; root visually confirmed the final XMB frame from every run |
| Instrumented JAR SHA-256 | `7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270` |

The repository retains a [machine-readable reference record](reference-results/JPCSP-20260907.json)
with build/dependency identities, reviewed source hashes and the current
PSPRecomp execution anchor. It contains no firmware or key bytes.

Ant dependencies were downloaded from Maven Central with published checksum
verification and recorded SHA-256 identities. Because an exported source tree
has no `.git`, upstream's build embedded its failed `git describe` diagnostic
in the generated title resource. Root replaced only that generated resource
with the verified full source revision and recorded both JAR hashes and the
exact update command. No emulator source or firmware behavior was patched.
The original build establishes JDK17 compilation, not JDK8 parity. Subsequent
local boots also demonstrate working NVIDIA OpenGL presentation.

### Input staging and actual NAND readback

User-authorized copies now live in
`../jpcsp-reference/20260907-02/inputs-01/`:

- `flash0-decrypted`: all 407 existing decrypted 6.61 files, 51,684,253 bytes.
- `flash0-wrapped`: all 404 wrapped extraction files, 28,912,848 bytes.
- Three IPL source copies, each 126,976 bytes and SHA-256
  `e2d97ec2594e7f91ba93f90a93c6b75a56a66f69be1b6e5df5ca0fc4dc2bab59`.
- `nand.ipl.bin`: the IPL payload placed in the Jpcsp NAND IPL-area layout,
  442,368 bytes, SHA-256
  `4b9d860246dbcb9b3e14034a4ca5c4d629dfbf2bad8cf5f8512fbdf9b01e542f`.
- `hardware-660me-flash1-02/flash1`: 11 files / 628,976 bytes read from the
  connected PSP. A second device-to-host copy matches every file. These are
  session-identified 6.60 ME-1.6 configuration files, kept separate from the
  6.61 OFW profile. No writes were made to PSP media or registers.

Root verified every local source/copy hash, repeated IPL-table entries, layout
holes and payload. Jpcsp's unmodified `ExtractNandIPL` recovers all original
IPL bytes plus the expected final block padding. A separately compiled
headless checker then invoked the actual `sceNand.hleNandReadPages` consumer
for all 248 payload pages, comparing against the original linear extraction:
exit 0, identical SHA-256. Flipping one payload byte in a separate test image
causes exit 1 and a mismatch. Results are in `nand-readback-02/result.json` and
`nand-readback-03/result.json` beside `inputs-01`.

This is a validated IPL-area staging file, not a full physical NAND dump.
The exact `00001_files_table.bin` selection contains 312 flash0 files,
20,501,648 bytes, and no missing files. Eleven table paths are directories.
The initial suffix-only selection exceeded the FAT allocation capacity.
The original 6.61 extraction's F1 is empty and F2 is absent. The physical
6.60 configuration is available as separate evidence, not silently substituted.

PSPRecomp's canonical path has been running the actual `reboot_01g.bin` at
`0x88600000` with an explicit pre-kernel handoff and module inputs. It has
not been cold-booting a full NAND image. Its BFC/CP0 compatibility seeds retain
their documented assumptions. The existence of IPL files on disk does not
mean the interpreter has executed those earlier boot stages.

Jpcsp's pinned selector chooses PREIPL with a model-specific 4 KiB image;
otherwise it chooses IPL and reads `nand.ipl.bin` from its working directory.
Supplying pre-IPL changes the entry point; it does not supply NAND contents.

Raw update wrappers also require forward signcheck personalization before
reboot consumes them. In runs 03/04, command 8 changed the boot-configuration
tag into an invalid value, causing a firmware panic and BREAK to vector zero.
Runs 05/06 use private copies of all 216 `~PSP` wrappers personalized for
Jpcsp's zero-AES-key command-8 implementation; the other 96 files are unchanged.
This is explicitly an emulator compatibility identity, not a PSP hardware key.
Root verified the transform through Jpcsp's actual Java CMD8 consumer for all
216 wrappers, and a separate one-byte mutation fails validation. The physical
6.60 ME flash1 copy is an explicit compatibility input to the 6.61 boot.

Run 06 displays the full XMB using the unmodified emulator source, working
OpenGL, private flash mappings, and `--reboot --run`. Its launch manifest records
the input hashes and arguments. Run 05's broad diagnostic logging is unsuitable
for routine capture; subsequent trace collection uses bounded instrumentation.

### Reproduce the reference XMB and evidence

From the PSPRecomp repository, with this qualified private workspace present:

```powershell
& 'C:/Users/Matthew/AppData/Local/Programs/Python/Python312/python.exe' ./tools/reference/run_jpcsp_reference.py --reference-root ../jpcsp-reference/20260907-02 --prefix xmb-replay --runs 3 --seconds 75
```

Choose an unused prefix for another run. The command verifies the instrumented
JAR and personalized flash0 identities, creates private writable copies, boots
each visible Jpcsp window, captures at 30/45/60 seconds, closes that owned window,
and saves `launch.json`, `report.json`, `trace.jsonl`, logs and `frames/*.png`.
The saved images are read from the presented OpenGL framebuffer in the GL
rendering thread, not captured from the desktop or synthesized by the host.
They are not raw VRAM dumps.

The three qualified runs are `qualification-d-01`, `qualification-d-02` and
`qualification-d-03`. All exit zero with three images each and no trace errors.
`comparison.json` verifies artifact hashes, event sequence integrity, the
identical 59-entry firmware order and MMIO overlap. Minor rendering artifacts
remain visible in the reference; the menu is unambiguous. Frame hashes and
MMIO counts differ with RTC, animation and host scheduling, so this does not
claim pixel-identical or cycle-identical emulation.

The module observer reads bounded guest LoadCore records and labels observed
indirect module entries separately from HLE manager events. It begins at
InterruptMan and is not a complete instruction or module-call census. MMIO
aggregation excludes RAM overlays, caps distinct keys at 4096, and records
first-event PC/value plus counts. Twelve installed HLE helper trampolines are
identified. Native code replacements are preserved in `boot.log` and counted
in the comparison report. HLE logger names alone do not establish host service
replacement: Jpcsp can use HLE metadata to log real firmware function entries.

Root rejected the first delegated observer because querying Jpcsp's general
symbol resolver during relocation polluted its diagnostic cache and caused
invalid reads. Root replaced it with a separate bounded guest-memory observer.
Root and worker review also caught GL pixel-pack state in capture; the accepted
readback saves/restores row length, alignment and skip state. The final build
was independently built and executed three times after these corrections.

Use the trace to order implementation dependencies, not as PSP hardware truth.
The 75-second window includes menu idle, so an observed peripheral access does
not prove every feature of that peripheral is necessary for the first frame.
Simulated pre-IPL calls, native code replacements and emulator device behavior
remain explicit reference assumptions. The broader `beads-tud.7` also requests
a separately selected HLE CPU autotest; that remains outside this completed
XMB boot/comparative-burndown task and keeps the broader issue open.

### License versus project policy

Jpcsp's inspected source headers specify GPL-3.0-or-later. Its license allows
running, studying and privately modifying the emulator. We can inspect its
device state machines, instrument an external copy, compare traces and use
factual behavior as input to independently authored PSPRecomp code. Merely
using Jpcsp does not automatically put PSPRecomp under the GPL.

Copying or translating protected implementation code is a different reuse
route: distribution of a derivative/combined work can require GPL licensing,
corresponding source and notices. Translating Java to C++ does not by itself
remove those obligations. The applicable terms depend on the actual reused
components and how they are combined and distributed.

`PRINCIPLES.md` currently excludes GPL emulator linkage from shipping targets
and calls for independently authored framework code. That is our project
policy, not a GPL prohibition on reuse. This task does not change the shipping
license policy. Source reference, external instrumentation and comparison are
available immediately; a GPL-compatible implementation-reuse strategy is a
separate project licensing choice.

Sources: [Jpcsp license](https://github.com/jpcsp/jpcsp/blob/cd20cf312b358b4260f26f6754f9c62926c70ba6/COPYING),
[representative source grant](https://github.com/jpcsp/jpcsp/blob/cd20cf312b358b4260f26f6754f9c62926c70ba6/src/jpcsp/memory/mmio/MMIOHandlerNand.java),
[GNU GPLv3](https://www.gnu.org/licenses/gpl-3.0.html), and
[GNU licensing FAQ](https://www.gnu.org/licenses/gpl-faq.en.html).

## Historical assessment

The superseded pre-XMB qualification proposal is [archived](history/JPCSP_QUALIFICATION_PRE_XMB_20260907.md). Its old frontier and proposed execution order are not current.
