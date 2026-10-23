# PSP callback lifetime probe

This is a source-only, authored user-mode PSP PRX probe. It creates one
ordinary `PSP_THREAD_ATTR_USER` owner thread and invokes the real
`ThreadManForUser` callback imports from that owner. The probe records the
results and callback events; it does not contain expected-success values or
assume callback coalescing/delivery behavior. Its read-only query export
returns a guarded copied snapshot after the one-shot module-start sequence.

The callback entry is MIPS assembly. It records raw `a0/a1/a2`, GP, SP, RA and
callee-saved registers, but never dereferences raw `a2`; all writes use the
probe-owned linked event ring. The assembly uses an 80-byte, 16-byte-aligned
frame and reserves the first 16 bytes as outgoing-argument space. Both C and
assembly are built with `-mabi=eabi -G0`.

## Build

The PSP build needs a PSPSDK/pspdev toolchain. Outputs must go in a fresh
directory outside this package. On this machine, the pinned toolchain is on F:
and the example output and all writable home/cache/temp paths are on G:. The
command uses WSL without a login shell and does not use `/home` or `/tmp` for
writable data:

```powershell
$repo = '/mnt/f/Projects/psprecomp/wt-native-services-20261020'
$src = "$repo/tools/psp/callback_lifetime_probe"
$scratch = 'G:\Temp\Codex\psprecomp\callback-lifetime-package-build-01'
$build = '/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/out'
$toolchain = '/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev'
New-Item -ItemType Directory -Path $scratch, "$scratch\home", "$scratch\tmp", "$scratch\cache", "$scratch\data", "$scratch\appdata", "$scratch\localappdata", "$scratch\profile" | Out-Null
$env:TEMP = "$scratch\tmp"
$env:TMP = $env:TEMP
wsl.exe --cd /mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01 --exec /usr/bin/env `
  HOME=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/home `
  TMPDIR=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/tmp `
  TEMP=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/tmp `
  TMP=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/tmp `
  XDG_CACHE_HOME=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/cache `
  XDG_DATA_HOME=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/data `
  APPDATA=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/appdata `
  LOCALAPPDATA=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/localappdata `
  USERPROFILE=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-package-build-01/profile `
  make -f "$src/Makefile" SOURCE_DIR="$src" BUILD_DIR="$build" PSPDEV="$toolchain"
```

The caller should create the G: home/temp/cache/data directories before the
build. `Makefile` rejects a missing output directory argument and any output
directory inside the source package. The build produces an ELF and PRX only
in `BUILD_DIR`; it does not stage, load, or execute them.

## Host lifecycle checks

The host shim compiles the actual `callback_probe.c` and supplies controlled
PSP API stubs. It exercises eight lifecycle/query safety cases, including
thread-start failure, successful retirement, unresolved join, and refusing
unload while owned work remains live. It does not assemble or execute the PSP
callback trampoline and does not establish PSP callback API behavior.

Use a new absolute G: directory on every invocation; the runner refuses an
existing destination so it cannot overwrite prior evidence:

```powershell
# Keep the Windows TEMP/TMP settings from the build example above.
wsl.exe --cd /mnt/g/Temp/Codex/psprecomp --exec /usr/bin/env `
  HOST_BUILD_DIR=/mnt/g/Temp/Codex/psprecomp/callback-lifetime-host-01 `
  /bin/sh /mnt/f/Projects/psprecomp/wt-native-services-20261020/tools/psp/callback_lifetime_probe/host/run_host_test.sh
```

The host runner sets its compiler's home, temp and XDG paths inside that fresh
output directory before compiling.

## Scope and limitations

The probe currently has private build and host-shim evidence only; this source
package contains no generated binaries or private receipts. No emulator, PSP,
staging, USB, or hardware run was performed, so it does not qualify callback
behavior or claim capture readiness. Stale callback UID behavior is
deliberately unattempted to avoid accidentally querying or deleting a recycled
global UID.

The query export is read-only, but a safe query-client transport has not been
qualified. PSPLink is absent in the current environment; there is no direct
remote API call, static memory-read procedure, writable arm command, console
output, or file logging in this package. Any future capture needs a reviewed
user-mode query caller and review of the exact frozen source/ELF/PRX identities.

PSPSDK pins and the limited role of its signatures/layouts are recorded in
`sdk-pins.json` and `THIRD_PARTY_NOTICES.md`. The authored package is MIT
licensed in `LICENSE-MIT`; the retained PSPSDK notice applies to the selected
declaration/layout references.
