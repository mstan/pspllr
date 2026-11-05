# PSP shared launcher host

The launcher uses shared recomp-ui `ccc186e097b362555292b157ffd303abcea26fbf`.
Only an exported private dependency copy gets the authored PSP SystemProfile,
wave/translucent skin, vector PSP button glyphs and host System card. Shared
panels, picker, keyboard/controller navigation, Audio and Mods provider remain
the real common implementation. No console UI fork or backend switch exists.

Prepare/build (external output directories, SDL2 SDK, C/C++17 toolchain):

```text
python tools/pspref/pspllr_launcher.py prepare --source <pinned-recomp-ui-checkout> --output <private-prepared-ui>
cmake -S tools/pspref/psp_launcher -B <private-launcher-build> -DPSPLLR_UI_SOURCE=<private-prepared-ui> -DSDL2_DIR=<SDL2-cmake-config-directory>
cmake --build <private-launcher-build>
```

For a title-owned cover, add `--cover-asset <title-assets/boxart.jpg>` to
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
python tools/pspref/pspllr_launcher.py run --launcher <pspllr_launcher.exe> --runtime <PSPLLR.exe> --target mhx-ulus10068-v1.01 --profile <new-private-profile> --image <owned-USA-v1.01.iso>
python tools/pspref/pspllr_launcher.py run --launcher <pspllr_launcher.exe> --runtime <XMB-PSPLLR.exe> --target xmb --profile <new-private-profile> --nand <admitted-NAND-source>
```

Release0.2.0 also opens directly with no arguments. The package-root menu uses
`launcher-target.txt` (`xmb` or `mhx-ulus10068-v1.01`), `native/PSPLLR.exe`
(Linux: `native/PSPLLR`), `tools/pspref/pspllr_launcher.py`, `assets/` and
the bundled `python/pythonw.exe` (Linux: `python/bin/python3`). It starts the
same typed bridge in isolated mode, without a shell or system Python lookup.
Windows uses the GUI subsystem. The original catalog/result/validate protocol
remains available for automation.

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
an existing private NAND is preserved. MHX can use an empty native NAND or copy
an explicitly chosen initial source. A selected Memory Stick folder is native
persistent storage; no import/clear/erase control is offered.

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

Finite Python controls (no window/compiler/game):

```text
python tools/pspref/psp_launcher/test_launcher.py
```

Set `PSPLLR_TEST_UI_SOURCE` to the pinned shared checkout for the actual source
constructor/mutant control. The quit/persistence process fixture is explicitly
a driver double. A compiled UI handoff, real navigation, persisted choices and
actual XMB/MHX consumption still require the root's serial runtime checks;
source/host controls alone do not close M2 or any enhancement outcome.
