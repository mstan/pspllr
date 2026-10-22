# Experimental native MPEG frontend

`build_frontend.py` compiles five translation units against the frozen donor
headers and previously qualified LGPL-only FFmpeg prefix. It emits an object
build receipt for `tools/native_player/build_player.py --mpeg-build`. It does
not link generated game code or declare playback qualified.

From PowerShell, using native Python and a fresh private output directory:

```powershell
python tools/native_mpeg/build_frontend.py `
  --overlay-root '<private-candidate>\overlay\PSPRecomp' `
  --ffmpeg-prefix /mnt/g/Temp/Codex/psprecomp/codec-9.0.2/prefix-min `
  --output-dir '<private-evidence>\frontend-build'
```

The default receipt is `native-mpeg-launcher-build.v1.json` inside the output
directory. It records all nine source/header hashes, five object hashes, two
codec archive hashes, compiler commands and parser test commands. Source
hashes must remain unchanged across compilation. Outputs and receipts inside
the source worktree, or overwriting existing evidence, are rejected.

Set process-local `TEMP`/`TMP` and `PSPRECOMP_WSL_SCRATCH` to F:/G: paths before
launching. The frontend redirects WSL temporary files and caches as well.
The codec prefix is required and must reside on F:/G:. Recreate the pinned
minimal dependency with `tools/native_video/build_dependency.py --archive
<private-ffmpeg-9.0.2.tar.xz> --output <new-F-or-G-directory>`; it verifies the
previously signature-qualified archive hash and preserves build/configuration
and library identities. A WSL `/tmp` installation is not a durable input.

Run the receipt's `validation_commands` in WSL before accepting a build. The
parser/packing checks stay active under `NDEBUG`. The audio parser can also be
run with the privately owned opening PMF to check all 1,292 actual units and
482 timestamp associations. No movie, fixture, object or codec archive belongs
in this directory.

This is a bounded primary-stream frontend. Unsupported paths stop explicitly;
it is not complete sceMpeg compatibility. See [scope and inferences](../../docs/NATIVE_MPEG.md)
and [dependency notices](../../docs/licenses/README.md). The statically linked
LGPL dependencies still require source, notices and relinking/replacement
material before distribution.

The current frozen object receipt is
`research/native-mpeg-20261020/root-public-build-20261020-04/native-mpeg-launcher-build.v1.json`.
It includes the caller-visible ring-consumption correction, renderer cache
notification after decoded writes, the framebuffer write observer, and bounded
output-buffer evidence. The four Release parser/packing/audio commands passed
independently against build 04, which was also exercised through real guest
movie calls. The player also requires the
separate CPU framebuffer renderer receipt for visible movie output.
