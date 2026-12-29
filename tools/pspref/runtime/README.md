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

Host services come from the engine's pinned shared cores, exported unchanged
into `ext/` and built as `pspllr_shared_cores` (MIT sources only):
`recomp-image-core` reads UMD sectors from plain ISO and CISO v1/v2/ZISO images
(`Core/FileSystems/PspllrImageBlockDevice.h`; PSP ISO9660 stays in
`ISOFileSystem`), `recomp-input-core` owns controller selection, bindings and
focus blocking (`headless/PspllrInput.h` holds the PSP button profile),
`recomp-audio-core` delivers 44.1 kHz PSP mixer output to WASAPI or SDL3, and
`recomp-presentation-core` sizes the output rectangle and encodes diagnostic
PNGs. PSP audio synthesis/mixing and the GPU renderer stay in the runtime.
The launcher and Python tools admit images through the same reader, so a
compressed image and its plain ISO are the same disc.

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
the build: `NativeXmbAotShardNNN.cpp` hold the compiled groups (about 2 MiB of
source each, in generated order), `NativeXmbAotShared.h` declares them with the
shared state and inlined helpers, and `NativeXmbAot.inl` keeps the dispatch,
tables and single state definitions inside `MIPSTables.cpp`. No compiler process
needs the whole program, so each stays within the build's per-process limit.
Compiled loads and stores admit main RAM and, on the main CPU, VRAM and scratchpad:
the same plain memory and accessors the interpreter uses. Other addresses, unaligned
accesses and the Media Engine's own memory there go to the counted interpreter.
Guest instruction guards and transactional mod checks remain active; modified
instructions use the cached portable IR tier, with a counted interpreter fallback.
`0004-runtime-mod-plans.patch` connects plan activation and overlays to the
CPU/filesystem boundaries; the adapter is `Core/PspllrModPlan.cpp`.
See `docs/MOD-PLANS.md` for packages, guards and report fields.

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
