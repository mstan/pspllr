# Runtime source provenance

The player build fetches PPSSPP from `https://github.com/hrydgard/ppsspp.git`
at `31e94fcf68e55d4794e436236dfcde10c817c0fb`, including pinned recursive
dependencies through HTTPS. This adopted source already contains the runtime
foundation used by the supported consumers. Its working tree stays clean.

`native_source.py` exports canonical Git blobs into the machine cache and applies
`patches/0001-owned-host.patch`. `0002-game-services.patch` preserves the existing
disc-consumer service and diagnostic adapters. Both patches contain licensed
host code, with the upstream copyright notices retained. Title-specific hook
bodies and generated guest code are excluded. Shared persistence and diagnostics
sources come from the engine's pinned submodules. Runtime plan transactions
use the pinned recomp-mod-core API, exported unchanged. Engine-owned headers are in
this directory. CMake configures the owned build/mod templates, without rewriting
upstream source text. Changed source gets a fresh timestamp when consumers
switch; unchanged source and object cache entries are reused.
Title callbacks use the engine's small typed interface and compile from a
title-owned translation unit, keeping platform headers inside that unit.
`0003-shader-translation-lifetime.patch` gives both consumers the standard
shader-translator initialization/shutdown lifetime, including SSAA shaders.
`0005-debugger-log-broadcast.patch` sends runtime warnings and errors to the existing
debugger log broadcast from process start when a session has a debugger port;
sessions without one keep logging off.
`0006-frame-wait-accounting.patch` separates the paced sleep and the present call from
busy time in the always-on frame record, and serves its 16,384-frame ring through the
debugger event `pspllr.frame.times`. Busy time is wall minus control and paced sleep.
`0007-vsgn-swizzle-lanes.patch` fills all four compare lanes in the donor's `vsgn`. It left
the lanes past the vector size uninitialised, so an S prefix that names one gave a result
that depended on the host stack.
`0008-silent-debugger-server.patch` stops debugger sessions from announcing themselves. The
donor's web server sent the machine's local address and port to `report.ppsspp.org` at start
and every nine minutes, a helper for its remote disc sharing.
`0012-review-listener.patch` connects the debug server described below to the main loop.
`0013-closed-font-library-state.patch` lets a state load whatever a font library can look like when
it is saved. One without memory (still opening, refused by the title's allocator, or closed) has no
fonts yet, or none any more, whatever count the title asked for; the donor wrote that and then
refused it, and with it the whole state. Any other disagreement is still refused
(`tools/pspref/font_state_test.py`).
`0014-sprite-edges.patch` keeps 2D pictures to their own texels when they are rendered above the
console's resolution. A sprite drawn texel for pixel reads nothing else on the console; larger, its
outer half texel blended with whatever lies next to it in the texture, a line along every picture cut
from an atlas. The rule is on the vertices (`GPU/Common/PspllrSpriteEdges.h`), so all backends show the
same, and off at 1x (`tools/pspref/sprite_edges_test.py`).
`0015-wide-scene.patch` places 2D over a widened 3D scene, draw by draw, for titles that describe
their screen in a data file (`docs/WIDE-SCENE.md`, `Core/PspllrWideScene.h`).
`0017-audio-level-record.patch` adds an always-on record of loud sound: one row for each
synthesizer or output-mixer block that holds a sample at or past the 16-bit limit, saying
whether it was already full in the source or was made by the sum. The debugger event is
`pspllr.audio.levels`; the ring holds 4,096 rows. A synthesizer in raw output mode has
no sum to record and leaves no row.
`0018-synthesizer-in-guest-time.patch` fixes `bSeparateSASThread` to false. The donor default
mixes on a host thread that writes guest memory outside guest time, so the guest's output
mixer could read a stale first block: audible steps, and different sound on every run.
`0019-nan-results.patch` makes the interpreter take NaN results from `Core/MIPS/PspllrFloat.h`, as the
generated code does: the host decides neither the sign nor which operand comes through.
`0022-renderer-choice.patch` lets a session start with any renderer of the build in the owned window
(`docs/RENDERERS.md`, `headless/PspllrRenderers.h`).

## Pads and keys

`PspllrInput.h` (in patch 0001) turns SDL pads, XInput pads and the keyboard into what the console
reads. Device snapshots keep SDL's sign, positive Y is down; `__CtrlSetAnalogXY` takes positive Y as up.
The title then reads 0 for full up and left, 255 for full down and right, 128 at rest.
The debugger event `pspllr.pad.send` (`buttons`: SDL button bits, `x`, `y`: SDL axis values) gives an
unattended session a pad that takes the same route; other sessions refuse it. `input.analog.send` sets the
console's stick directly and says nothing about this route. `tools/pspref/host_pad_test.py` plays all of
them to the byte a title reads.

## Debug server of developer builds

`headless/PspllrDebugServer.*` is the one server inside the process ([TCP.md](../../../TCP.md), "Review
sessions"). It carries the QA panel's protocol (recomp-qa-panel, PROTOCOL.md v1) and the engine's own
commands, for every title. Listener, discovery file and JSON reader are the pinned
recomp-diagnostics-core ones, compiled unchanged; that core has no hook for an engine's own commands
yet, so `PspllrDebugServer.cpp` includes its `review_server.cpp` and takes over the one registration.
`Server::Register` adds a further command or ring. `headless/PspllrReview.h` binds it to the session,
`headless/PspllrReviewInput.h` lists controllers.

`native_build.py` compiles it into every build except a player package (`--package`), and
`native_package.py` refuses to package a build that has it. A build that has it opens no socket
unless the panel's environment asks for a review session.

`tools/pspref/debug_server_test.py` runs all of it around a small stand-in guest
(`tests/pspref/debug_server_contract.cpp`), including the lines the patch adds to the main loop.

## System dialogs

The keyboard and the save-data, message, network, sign-in, web page and data install dialogs are the
engine's own, for every title.
They share `Core/Dialog/PspllrDialog.*`: fonts, shapes, text, and the parts that lie over a title's
screen (dimming, heading, button prompts, notices with answers). It draws through a three-call
canvas with no emulator types; `PspllrDialogGe.*` is that canvas over the GE and loads the packaged
fonts. The rendering tests use a software canvas instead (`tools/pspref/dialog_canvas.h`).
A title influences the dialogs only through its sceUtility request. Nothing is taken from the
console's firmware: shapes are computed, wording is our own, text is drawn from the packaged fonts.

### Save-data and message dialogs

`0010-owned-save-dialog.patch` replaces what the donor draws and asks in `PSPSaveDialog` and
`PSPMsgDialog`. `Core/Dialog/PspllrSave.*` holds what each button does on each screen, the wording and
the picture; `Core/Dialog/PspllrMessage.*` the message's wording and picture. Opening, reading and
writing the memory stick, result codes, delays and fades stay the donor's code. A saved state is the
donor's plus our two members: why a save failed, and the animation's place.
`tools/pspref/dialog_test.py` plays the donor's button handling and ours side by side and requires
the same results, and checks that the rest of the save dialog is unchanged.

Covered: load, save, delete, the three lists, their waiting, finished, failed and no-data screens.
Modes without a dialog (AUTOLOAD, AUTOSAVE, AUTODELETE, SIZES, LIST, FILES, GETSIZE and the raw data
modes) show nothing, as before. The 6.61 module for the automatic modes does not import the
console's drawing toolkit, which supports that.

Positions, sizes and levels were measured on two captures of the console's own dialog published in
PPSSPP's tracker (issues 11711, list in English, and 9632, question in Japanese). The waiting,
finished, failed, no-data and empty-entry screens follow the same rules without a capture. No
capture of the message dialog was found: its background uses the levels the donor's authors noted,
and the rest follows the save dialog. `dialog_test.py` holds our text to the captures' positions.
Where the captures are silent the donor's layout stands (neighbours in the list, the grey box of an
entry without an icon, the message dialog's rules and background) or the choice is ours: the plus and
warning signs, the turning mark, scroll bar, wrapping widths, and hours without a leading zero, as the
captures write months and days. The 6.61 resource files were decoded for comparison only: no number,
image or string of ours comes from them.

Known differences from the console: the title's background picture (PIC1) and sounds are not played
back, wording differs, a failed save names its reason, and circle and cross both close a finished
load (kept from the donor). Japanese and English wording exists besides French, Spanish, German,
Italian, Dutch, Portuguese, Russian and Korean, which no native speaker has reviewed. Both Chinese
languages show English, because the fonts lack simplified Chinese.

### Network, sign-in, web page and data install dialogs

`0023-owned-system-dialogs.patch` replaces what the donor draws in these four;
`Core/Dialog/PspllrSystem.*` holds their wording and picture. What they do, their buttons, scrolling and
result codes stay the donor's. No capture of the
console's own was found: they follow the save and message dialogs. The wording is ours, in the same
languages and with the same limits.

With them nothing uses the donor's `font_atlas` and `ppge_atlas` any more. They are neither loaded
nor packaged, and a build removes them from an older package folder.

### Date order

The save dialog writes dates in the console's date setting. `0024-date-order.patch` starts a console
set to Japanese with the year first, as a Japanese console has it, unless the settings say otherwise.
Other languages keep the donor's order. The order follows the console's language, not that of a
translation.

### On-screen keyboard

`0009-owned-osk.patch` replaces the donor's utility keyboard for every title. The engine owns
`Core/Dialog/PspllrOsk.h` (pages, editing, conversion, result; no emulator types),
`Core/Dialog/PspllrOskDraw.*` (the picture) and `assets/osk`
(licence texts; `osk_assets.py` fetches the fonts and dictionary by digest into the build
cache). The patch connects them to `PSPOskDialog` and gives `PPGeDraw` one primitive, a cached
coverage mask. A title influences the keyboard only through its
sceUtility request: language, field language, input types, lines, length, limit, description,
initial text and the button swap. `tools/pspref/osk_test.py` runs all of it without a title.

The 12-key page is measured in the two printed captures in Sony's public manuals (PSP-3000
Japanese, page 26, in colour; PSP-E1000 English, page 20, in grey): key centres and sizes, the
text field, rule and mode box, where the marks stand and how large they are, the keys' colours,
shading and shadows, and the focused key. The marks themselves are drawn here as plain shapes.
Those manuals are also the source for Enter and Cancel acting on unsettled text first, R settling,
and Triangle converting. `osk_test.py` pins the positions.

What the manuals do not show is this keyboard's own design and deliberately unlike the console's:
the full page (a computer's ANSI, KS X 5002 or Russian key order in twelve columns that go on from
the small keys', with lamps on Shift and Caps Lock), the buttons page, the question before
cancelling, the list of written forms, the labels of the accented and web pages, and the order of
the marks on the first and last pads. Letters sit as on a telephone. All wording is ours; only
single common words coincide with the console's.

The console's typeface is FTT-NewRodin (Fontworks), which may not be redistributed; the packaged
fonts were the closest of the freely licensed candidates measured against it.

The result rules were read from the 6.61 `osk_plugin` module. Accepting copies the text into
the title's buffer, always terminated, with field result CHANGED even for unchanged text.
Cancelling writes an empty string and CANCELLED. The buffer is written once, at the end.

Known differences from the console: no word prediction and no input history key, no Japanese
full page with romaji input, no 12-key Korean page, no Chinese page or wording (the fonts lack
simplified Chinese; English is shown), and the clock and battery are not drawn. The focused
key's glow is steady, while it varies between the published pictures. The first
focused key and the extra web shortcuts are ours; SELECT steps through the pages in the order of
the English manual's table (page 21).

## Shared cores

Host services come from the engine's pinned shared cores, exported unchanged
into `ext/` and built as `pspllr_shared_cores` (MIT sources only):
`recomp-input-core` owns controller selection, bindings and
focus blocking (`headless/PspllrInput.h` holds the PSP button profile),
`recomp-audio-core` delivers 44.1 kHz PSP mixer output to WASAPI or SDL3, and
`recomp-presentation-core` sizes the output rectangle and encodes diagnostic
PNGs. PSP audio synthesis/mixing and the GPU renderer stay in the runtime.

The runtime works on the plain ISO only and refuses a session with a compressed
one. `tools/pspref/pspllr_image.py` makes the plain ISO, for the launcher and the
build alike, with the Python reader of `recomp-image-core` and, for a CHD, the program
`tools/pspref/chd` over the donor's `ext/libchdr` (BSD-3-Clause, its notices are
among the runtime's). The launcher passes
the image's size and time of change (`image_record`), so `Core/PspllrImage.h`
hashes the image only when it changed since.

The instruction decoder/emitter is vendored under
`tools/pspref/third_party/allegrex-compiler`, with its GPL licence and hashes
verified against `DrummingBird1/gow-psp-recomp` commit
`ef886b037bf936921835f563e03008dea87dfa3e`. Only `recomp/allegrex.py`,
`recomp/emitc.py` and its licence are used; no compiler fetch or donor game data.
The generated native runtime combines GPL-2.0-or-later PPSSPP with GPL-3.0
compiler expressions and is distributed under GPL-3.0-only with component notices.

The offline input loader builds PPSSPP's PRX decryption/KIRK and decompression
code and this engine's PRX parser/relocator. It never executes guest code.
Coverage guides contain only symbol addresses and compilation extents, with no
instructions, ROM data or captured RAM. Original ISO/NAND bytes are read-only
inputs; extracted modules, relocated images and generated C++ stay in the cache.
`aot_units.py` splits the generated C++ into bounded translation units before
the build: `NativeXmbAotShardXXXXXXXX.cpp` hold the compiled groups of one guest address
range (at most about 2 MiB of source), `NativeXmbAotShared.h` declares the shared
state and inlined helpers, and `NativeXmbAot.inl` keeps the dispatch, tables and
single state definitions inside `MIPSTables.cpp`. No compiler process needs the
whole program, so each stays within the build's per-process limit. A shard names
nothing that depends on the rest of the program, so a change of the guide
compiles only the shards it touches.
Compiled loads and stores admit main RAM and, on the main CPU, VRAM and scratchpad:
the same plain memory and accessors the interpreter uses. Other addresses, unaligned
accesses and the Media Engine's own memory there go to the counted interpreter.
Guest instruction guards and transactional mod checks remain active; modified
instructions use the cached portable IR tier, with a counted interpreter fallback.
`0004-runtime-mod-plans.patch` connects plan activation and overlays to the
CPU/filesystem boundaries; the adapter is `Core/PspllrModPlan.cpp`.
See `docs/MOD-PLANS.md` for packages, guards and report fields.
`0005-visual-remix.patch` adds the present-time hook of the optional Visual
Remix adapter (`Core/PspllrRemix.cpp`, `Core/PspllrRemixHost.cpp`). Its lines
compile only with `PSPLLR_ENABLE_VISUAL_REMIX`; the adapter sources and the
MIT recomp-remix-api are exported only for such a build. See
`docs/VISUAL_REMIX.md`.

The native pipeline installs movie sources from `tools/pspref/movie`, the same
authoritative files used by the legacy generator. They are not duplicated in
the host patch series. Linux adaptation operates on that source map before
writing changed files into the build export.

`-SourceArchive` produces corresponding source from the prepared runtime and
committed engine/title recipe. Do not include the input-generation cache in a
release. Original images and firmware files are not player package contents.

## Linux quick builds

The same tracked pipeline builds native Linux packages:

```sh
python3 -B engine/tools/pspref/native_build.py --title game.toml --image /path/to/original.iso --cache /path/to/shared-cache --output /path/to/package --jobs 2
```

Install a C/C++ toolchain, CMake, Ninja, ccache, pkg-config, Python 3.11 or
newer, and development packages for SDL3/SDL3_ttf, SDL2 (shared launcher),
FFmpeg, OpenGL/GLEW, PNG, JPEG and zlib. The default toolchain prefix is
`/usr`; `--toolchain` selects another prefix. Packages use the host Python 3
installation and system shared libraries. They are development packages,
not self-contained Linux releases.

Staging removes executable debug records on both platforms, including assembler
records that do not honor C/C++ prefix maps. The build cache retains its symbols.

The owned SDL3/OpenGL/audio host is prepared by `pspllr_linux.py` in the build
export. Patch transport and touched text files use LF on Linux; Windows source
preparation is unchanged. Neither platform patches a dependency checkout.
