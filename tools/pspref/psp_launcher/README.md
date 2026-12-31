# PSP shared launcher host

The launcher uses a pinned shared recomp-ui source export without rewriting
its source. Shared UI owns the PSP profile, wave theme, button glyphs and
generic keyboard/install behavior. Its optional host-controls interface edits
PSP-owned storage and input selections; the engine owns persistence and session
translation. Other console profiles retain their existing behavior.

The menu program reads no disc image itself. It asks the Python host that started
it, over its standard streams (`run_menu` in `pspllr_launcher.py`): `check` for a
file the player picks, `prepare` on Play. For an ISO, `check` compares the whole
image once and remembers it. For a CSO, ZSO, CHD or a ZIP with one disc image it
compares the size and the disc id, and `prepare` makes the plain ISO in
`UserData/Image` with a progress bar and Cancel (`pspllr_image.py`). The copy is
kept only when its SHA-256 matches the title. The picked file is never changed.

A game's saves are in one place, `UserData/memstick/PSP/SAVEDATA`, behind the Save
row of the Game card (`pspllr_saves.py`). Import takes a save folder, a folder with
several, or a copied memory stick, and only saves whose name begins with the
title's disc id. A replaced save, and what Clear takes away, moves to
`PSP/SAVEDATA-backup/<date>`; nothing is deleted. A Memory Stick folder set in an
older version has the title's saves copied over on the next start and is left as it is.

Prepare/build (external output directories, SDL2 SDK, C/C++17 toolchain):

```text
python tools/pspref/pspllr_launcher.py prepare --source <pinned-recomp-ui-checkout> --output <private-prepared-ui>
cmake -S tools/pspref/psp_launcher -B <private-launcher-build> -DPSPLLR_UI_SOURCE=<private-prepared-ui> -DSDL2_DIR=<SDL2-cmake-config-directory>
cmake --build <private-launcher-build>
```

For a title-owned cover, add `--descriptor <game.toml>` and
`--cover-asset <title-assets/boxart.jpg>` to
prepare. Its adjacent `README.md` provenance is required and retained; both
files are pinned in the prepared source. Existing shared asset staging and
`GameInfo.boxart_path` display it for MHX. The engine downloads no artwork and
XMB does not display the title cover.

The previously documented MinGW SDK is `C:/msys64/mingw64/lib/cmake/SDL2`,
with explicit `C:/msys64/mingw64/bin/gcc.exe` and `g++.exe`. MSVC needs an
ABI-matching SDL2 SDK. The shared UI also links native OpenGL. No package or
toolchain is downloaded automatically. Prepared-source verification runs at
configure time and fails on a changed file/pin. Preserve notices and complete
matching shared/host source in the resulting private package.

Run the thin host bridge with a separately built native consumer:

```text
python tools/pspref/pspllr_launcher.py run --launcher <pspllr_launcher.exe> --runtime <PSPLLR.exe> --target <game-target> --descriptor <game.toml> --profile <new-private-profile> --image <owned-game.iso>
python tools/pspref/pspllr_launcher.py run --launcher <pspllr_launcher.exe> --runtime <XMB-PSPLLR.exe> --target xmb --profile <new-private-profile> --nand <admitted-NAND-source>
```

Standalone packages open directly with no arguments. The package-root menu uses
`launcher-target.txt` (the descriptor target) and normalized `title.json` for a game, `native/PSPLLR.exe`
(Linux: `native/PSPLLR`), `tools/pspref/pspllr_launcher.py`, `assets/` and
the bundled `python/pythonw.exe` (Linux: `python/bin/python3`). It starts the
same typed bridge in isolated mode, without a shell or system Python lookup.
Windows uses the GUI subsystem. The catalog v2/result v1/validate protocol remains available for automation.
The game manifest owns title/disc/input admission, native-save namespace, title
mods and hook/cover provenance. The engine owns the XMB descriptor. Normalized
JSON carries that metadata into packages; no game identity registry is embedded
in the engine. Native ELF and title hook admission remain independently guarded.

Windows player data is portable under package-root `UserData`. Linux uses
`${XDG_DATA_HOME:-$HOME/.local/share}/pspllr/<target>/UserData`, outside the
read-only AppImage. `PSPLLR_PROFILE` explicitly selects another profile.
Existing saves/settings are retained; bootstrap diagnostics append to
`logs/launcher-bootstrap.log`. Source checkouts still reject profiles inside
Git. Missing bundled inputs produce a startup error before launching a game.

Known local inputs may be prefilled with `--local-inputs <private.json>` holding
only optional `image`/`nand` paths. Machine paths are never committed. The exact
admitted ISO/VSH fingerprint gates PLAY and is checked again before the native
entry. XMB copies flash0/flash1 into the new private NAND only on initial play;
an existing private NAND is preserved. That title is the console's firmware; a
game takes its disc image and nothing else, and the menu shows it no firmware,
NAND or Memory Stick entry. Its flash0 and flash1 are empty folders of the profile.

Player choices live in `launcher-state.json` outside Git, including mod enable
states, explicit option values, input source/XInput index, exact SDL device
GUID/path and its display name, native storage paths
and audio. Closing the launcher retains edits and starts no game. PLAY resolves
through `pspllr_mods.resolve_selection`, writes `pspllr.mod-selection.v1` and
passes its absolute path as session `mod_config`. The window is always resizable,
while quality defaults remain IR1/SSAA1. Fresh MHX profiles enable widescreen
with Fit to screen; explicit saved Off/aspect choices are preserved. The old saved resize-mod row is retired without
resetting other explicit choices. No duplicate Display
quality/aspect controls appear. Unsupported remapping, sample-rate, skip-launcher and backend
controls are hidden. The normal dashboard Controller card and its Configure
page list connected SDL controllers by their actual names. Selection persists
both GUID and device path; another pad cannot silently replace a disconnected
selection. Keyboard, Automatic and legacy explicit XInput choices remain
available. Button mappings are fixed, not an unused remap editor.
Normal owner launches use real window/audio; unattended
qualification remains root-owned and must be muted/hidden explicitly.
The bridge's `--unattended` requires an existing shared `LNG_SCRIPT`, enables
`LNG_TEST_HIDDEN`/dummy audio and zeros native output volume without changing
the persisted player volume. It is separate from normal owner launch behavior.
The packaged menu accepts the same explicit `--unattended` switch for this
hidden/muted end-to-end qualification. A normal no-argument launch never sets it.
In that explicit mode, `PSPLLR_REVIEW_PORT` exposes the same loopback debugger
as `--review-port`, and `PSPLLR_REVIEW_PRESS` supplies the existing runtime input
timeline as `--press`. They still require the real menu's Play action. Normal
player launches ignore these variables. There is no automatic run cutoff;
close the owned run through `pspllr.session.close` after observing its picture.
Startup and exit path reports are written under the profile's `Launches` folder,
alongside `native.log`. These do not depend on diagnostic recording, which is
off by default and remains a visible mod on consumers that support it.

Finite Python controls (no window/compiler/game):

```text
python tools/pspref/psp_launcher/test_launcher.py
```

Set `PSPLLR_TEST_UI_SOURCE` to the pinned shared checkout for the actual source
constructor/mutant control. The quit/persistence process fixture is explicitly
a driver double. A compiled UI handoff, real navigation, persisted choices and
actual XMB/MHX consumption still require the root's serial runtime checks;
source/host controls alone do not close M2 or any enhancement outcome.
