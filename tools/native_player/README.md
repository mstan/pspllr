# Experimental native pilot player

This directory contains a bounded SDL2 player boundary for the Chains of
Olympus native pilot. It links one new host translation unit against the
already-built guarded donor objects under the private research directory. The
donor's generated guest, GE, file, audio and service code remains authoritative;
this pilot adds the SDL window, controller/keyboard translation and queued
audio boundary.

The default launch is an owner-facing normal window with normal audio. An
automated run must pass `--hidden --mute`; the test runner also selects SDL's
dummy video/audio drivers. `--hidden` and `--mute` are explicit controls and
are recorded in the receipt. The title is supplied as run metadata; the
example GoW invocation uses `God of War: Chains of Olympus`.

The software SDL renderer presents the RGBA frame captured from the donor's
EGL/GE renderer. The receipt counts only fresh guest captures as presents;
window expose redraws are recorded separately. It includes the actual SDL
caption, renderer readback, changed-pixel and distinct-frame counts, guest
vblanks/flips, input calls, and PCM queue statistics. Guarded donor stops are
reported as stops and are not converted into success.

The build imports the frozen candidate's host objects and archives and compiles
`player_main.cpp` plus the actual Kernel with the qualified allocator correction.
The correction fixes unknown/freed block-head lookup and aligned placement;
its source/object hashes are included in the build receipt. See the runnable
[paired contract](../pspref/sysmem/README.md). No generated units are rebuilt. Example commands from
PowerShell (use a private research output directory):

```powershell
$candidate = 'F:\Projects\psprecomp\research\donor-gow-20261020\native-donor-candidate'
$out = 'F:\Projects\psprecomp\research\native-player-20261020\build'
$env:TEMP = 'G:\Temp\Codex\psprecomp\native-player\tmp'
$env:TMP = $env:TEMP
$env:PSPRECOMP_WSL_SCRATCH = 'G:\Temp\Codex\psprecomp\native-player'
$module = 'F:\Projects\psprecomp\research\donor-gow-20261020\root\EBOOT.BIN'
$disc = 'F:\Projects\psprecomp\research\donor-gow-20261020\disc'
$ms = 'F:\Projects\psprecomp\research\donor-gow-20261020\ms0'
python tools/native_player/build_player.py build --candidate $candidate --output $out `
  --title 'God of War: Chains of Olympus' `
  --expected-elf-sha256 7498BED2471B920040108077A0141C7DD3126C0D1C98C3B529E3D274EA89D9A2
python tools/native_player/build_player.py test --candidate $candidate --output $out `
  --title 'God of War: Chains of Olympus' `
  --expected-elf-sha256 7498BED2471B920040108077A0141C7DD3126C0D1C98C3B529E3D274EA89D9A2 `
  --module $module --disc $disc --ms $ms --frames 1200 `
  --receipt 'F:\Projects\psprecomp\research\native-player-20261020\hidden-muted-receipt.json'
```

An optional MPEG frontend is enabled only when `--mpeg-build` names a
`native-mpeg-launcher-build.v1` receipt. The launcher verifies the
receipt's nine active source/header hashes, five role-based frontend objects,
two files from the pinned LGPL-only FFmpeg prefix before linking. If the
receipt includes a prior binary, its hash is verified as optional provenance;
the frontend receipt does not require a player binary. It also verifies every
imported artifact against the active source tree. This is a build-integrity check; it does not require a product
qualification status and does not claim movie or game completion. The optional
compile adds `PSPRECOMP_NATIVE_MPEG=1` and the `tools/native_mpeg` include path;
the default build does not see that frontend.

Movie builds require `--renderer-build` with a `native-ge-renderer-build.v2`
receipt. This replaces only the GE renderer object and exposes the explicit
CPU framebuffer write bridge. Ordinary GE transfers retain their donor path.
The builder verifies the pinned original renderer sources, active bridge
header, exact derived transformation and compiled object before linking. A
menu-only build can still use the original renderer without either receipt.

The WSL link cache is immutable and content-addressed. Existing entries are
hash-checked and reused; new entries are copied through a unique temporary
file and atomically published, so a concurrent link cannot consume a partial
archive. The compile object and linker output also stay in a unique F:/G:
workspace; the verified executable is published to the same drive's execution cache
and streamed to the private Windows proof directory. Corrupt cache collisions
stop the build.

For a deliberately frozen donor artifact set, mint a private receipt once:

```powershell
python tools/native_player/freeze_inputs.py `
  --candidate $candidate `
  --output 'F:\Projects\psprecomp\research\native-player-20261020\donor-link-inputs.json'
```

Pass that receipt to `build` with `--link-inputs`. It binds the candidate
manifest, donor/framework pins, source closure, and the exact 19 host-object
and archive digests. The builder uses those digests to select immutable
cache entries; a missing entry is copied and verified against the receipt.
Mutable candidate bytes cannot silently replace the selected artifact set.

This is a Linux/WSL research player. It is not a Windows release, a complete
firmware implementation, a game-playability claim, or a movie/audio timing
qualification. The private donor and privately supplied game files are not
part of this repository. The donor MIT and framework MIT notices, plus the
donor's applicable third-party notices, remain required for any redistribution;
SDL2 is discovered through `pkg-config` and its own license terms apply.
