# Linux packages

A Linux build is packaged as one **AppImage**: a file the player marks executable and starts.

```sh
python3 tools/pspref/native_build.py --title game.toml --image game.iso --profile release \
  --output build/app --package build/Game-1.0.0-linux-x86_64.AppImage
```

`--package` takes `.AppImage` or `.run` (a self-extracting script, for systems without FUSE); the name says which. As on
Windows it takes only an optimized player build from clean, merged and pinned sources.

## What the build PC needs

Python 3.11 or newer, GCC 13 or newer, CMake, Ninja, ccache, make, binutils, squashfs-tools and the development packages of
OpenGL, X11 (with Xcursor, Xi, Xrandr, Xfixes, Xss), Wayland, xkbcommon, PulseAudio, ALSA, PipeWire, D-Bus, udev,
FreeType, HarfBuzz, fontconfig and FriBidi. The package's Python is the build PC's own, and its notices come from the
Debian or Ubuntu packages that own the files, so the build PC runs one of those.

A package needs the glibc of its build PC or a newer one: built on Ubuntu 24.04 that is glibc 2.39.

## What is in a package, and what is not

| From the package | From the player's system |
|---|---|
| The menu, the game, Python | glibc, the C++ runtime |
| SDL2, SDL3 and SDL3_ttf, built from pinned sources (`linux_dependencies.py`) | OpenGL and the graphics driver |
| FFmpeg, static, the decoders the Windows build has | X11 or Wayland, the audio service |
| Everything else the programs name | FreeType, HarfBuzz, fontconfig, zlib, expat |

The driver is loaded into the game together with what it needs. An older packaged copy of one of those libraries would be
found first and stop the driver, so `HOST_LIBRARIES` in `linux_package.py` lists what is never packaged, and
`linux_appimage.py` refuses a stage that breaks the list or names a library that is in neither column. A distribution's
SDL names every desktop library as a hard dependency; the one built here loads them on request, which the build checks.

## How it runs

- The image is mounted read-only. Profile, saves and logs are in `~/.local/share/pspllr/<target>/UserData`
  (`XDG_DATA_HOME` and `PSPLLR_PROFILE` are honoured).
- The mount ends with the first process. `AppRun` sets `PSPLLR_STAY=1`, and the menu's Python host then waits for the game
  after PLAY instead of ending. Ending the host ends the game.
- The packaged Python gets its libraries through `LD_LIBRARY_PATH`; `pspllr_launcher.py` puts the player's own value back
  before it starts anything. The menu and the game name their library folder themselves.
- Without FUSE: `APPIMAGE_EXTRACT_AND_RUN=1 ./Game.AppImage`.

## Licences

The loader at the start of every AppImage is the AppImage project's release file, pinned by hash. The texts for it and the
libraries inside it are in `tools/pspref/appimage/RUNTIME-NOTICES.txt` and in every package under `licenses/appimage`.
