# Nintendo Switch preview

This is a development target for PSPLLR native game consumers. Hardware
gameplay has not been verified. The XMB, compressed image conversion and
desktop launcher subprocesses are outside this target.

Use a recursive engine checkout with the standard PSPLLR host toolchain.
Install devkitA64, libnx and the Switch SDL2 and OpenGL portlibs. Use the
same shared cache as a desktop build, including the pinned recomp-ui Git
repository under `ui/source`. Code generation uses the original disc image
and the consumer's normal descriptor, coverage and hooks.

```powershell
python tools/pspref/native_build.py --switch-devkitpro C:/devkitPro --title <game.toml> --image <original.iso> --profile release --output <folder>
```

The developer builds the PSP code on the host. The target toolchain builds
FFmpeg, the runtime and the in-process recomp-ui launcher. Only the Switch
export receives `runtime.patch`. The platform core supplies the NRO package
rule, SDL lifecycle and controller discovery. PSPLLR supplies the PSP session,
input mapping, audio conversion, and OpenGL swap callback.

Copy the entire output directory to its own folder under `/switch` on the SD
card. Keep the original ISO separate. Use full application mode in the
Homebrew Menu, select the matching ISO and press Play. Use the same folder
for updates and retain `profiles` for settings, saves and diagnostics.
On a first run, check picture, controls, audio, saving, and clean exit.
A linked NRO alone does not establish any of these.

The preview uses plain ISO input and the compiled-in title options. It does
not yet expose the desktop host's external mod-plan picker or save importer.
