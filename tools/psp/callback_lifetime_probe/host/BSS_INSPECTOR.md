# Callback probe BSS inspector

`bss_layout.c` includes the existing host test translation unit with its test
`main` renamed. Its JSON offsets and sizes come from `sizeof` and `offsetof`
on the actual `CallbackProbeRecord`, `CallbackCommonState`, and
`CallbackEvent` declarations. It does not carry a second handwritten record
layout. `bss_inspector.py` pins the C/assembly/exports and host layout inputs,
then checks the matching frozen ELF and PRX hashes before parsing them.

The inspector is offline and host-only. Its self-test uses synthetic BSS bytes
and synthetic module addresses. A passing self-test says only that this parser
accepts its constructed positive fixture and rejects its listed corruptions;
it is not a PSP callback result or hardware qualification.

## Frozen artifact mapping

The pinned ELF has an exact `.bss` section `[0x14d8, 0x25e4)`, 0x110c bytes
(4364). It contains the six lifetime flags, the 0x4b0-byte common object, and
the 0xc44-byte record contiguously. Their addresses and order are read from
the ELF symbol table; the checker verifies that their full union equals the
`.bss` section. C-derived record and common offsets come from the layout
generator.

The pinned PRX has one `PT_LOAD`: `p_vaddr=0`, `p_filesz=0x14d8`,
`p_memsz=0x25e4`, flags `0x5`. PSPLink `modinfo` does not report a segment
count, so the metadata contract requires exactly `Segment 0`, its size to be
0x25e4, and `TextAddr == Segment 0 Addr`. Loaded symbol addresses are mapped
as `Segment 0 Addr + ELF st_value`; the ELF's separate load-segment headers
are not used as PSPLink module bases. The raw BSS read starts at
`Segment 0 Addr + 0x14d8` and is exactly 4364 bytes.

## Inspect input contract

Supply two raw BSS files and two JSON metadata files, each taken immediately
before/after its corresponding read. Metadata must explicitly include:

- `schema: 1`;
- `artifact.elf_sha256` and `artifact.prx_sha256` matching the pinned files;
- module UID, name `psprecomp_cbprobe`, `text.address`, `text.size`,
  `data_size`, `bss_size`, and exactly one segment with `index: 0`,
  `address` (PSPLink `Segment 0 Addr`), and `size` (PSPLink `Segment 0 Size`);
- `module.bss.address` equal to `Segment 0 Addr + 0x14d8`, and its size equal
  to 4364;
- `capture.method: "psplink_savemem"`, numeric `exit_code: 0`, an empty
  `diagnostics` array, the requested address and size, and the measured
  `bytes_written` count.

Integer fields accept JSON integers or strings such as `"0x08804000"`. The
two reads must have equal byte lengths and identical contents. The before and
after metadata must agree on artifact hashes, module UID/name, text range,
data/BSS sizes, BSS mapping, and Segment 0 identity. PSPLink may return a
success status while reporting an open/write or range-clamp problem, so a
zero exit code alone is insufficient: the diagnostics must be empty and the
actual file length and `bytes_written` must both be 4364.

The reader then checks the record magic/schema/size/checksum; positive module,
owner-thread, and callback UIDs; all six private lifetime flags and successful
owner/callback retirement results; zero active callbacks and overflow; count
bounds; record/live-common event-ring and guard equality; and
`callback_common_after` against the live common header. The
record callback entry must equal the pinned ELF callback symbol relocated by
the stable Segment 0 base and lie inside the captured text and module ranges.
The record's callback common pointer must equal the relocated owned common
symbol and lie inside BSS/module ranges. The event's raw callback A2 value is
preserved in the output as an observation only: the assembly records that
argument but deliberately does not trust or dereference it. No A2 identity
expectation has been qualified. This is a snapshot/layout consistency check;
it cannot prove that PSPLink captured the declared bytes faithfully or that
ThreadMan executed the callback.

After receiving real captures, run the reader with explicit paths:

```powershell
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -B -X utf8 `
  tools/psp/callback_lifetime_probe/host/bss_inspector.py inspect `
  --layout G:\Temp\Codex\psprecomp\<task>\layout\layout.json `
  --elf G:\Temp\Codex\psprecomp\callback-lifetime-public-20261023\root-01\psp\callback_lifetime_probe.elf `
  --prx G:\Temp\Codex\psprecomp\callback-lifetime-public-20261023\root-01\psp\callback_lifetime_probe.prx `
  --bss-before G:\Temp\Codex\psprecomp\<task>\capture\bss-before.bin `
  --bss-after G:\Temp\Codex\psprecomp\<task>\capture\bss-after.bin `
  --module-before G:\Temp\Codex\psprecomp\<task>\capture\module-before.json `
  --module-after G:\Temp\Codex\psprecomp\<task>\capture\module-after.json
```

No capture files are included here. No PSPLink command, staging, or hardware
operation is performed by these host tools.

## Reproducible host-only self-test

Use a fresh G: scratch directory. The generator's output directory must not
exist before invocation; both the compiler binary and generated JSON stay on
G:. The generator creates dedicated home, temporary, XDG cache/data/config/
state, and Windows-profile directories under that output and redirects its
compiler process there before invoking GCC. The Python command uses the
absolute Python 3.12 interpreter and disables bytecode output.

```powershell
$scratch = 'G:\Temp\Codex\psprecomp\callback-bss-inspector-repro-01'
$src = '/mnt/f/Projects/psprecomp/wt-native-services-20261020/tools/psp/callback_lifetime_probe/host'
$out = '/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/layout'
New-Item -ItemType Directory -Path $scratch | Out-Null
foreach ($leaf in @('home','tmp','cache','data','config','state','appdata','localappdata','profile')) {
  New-Item -ItemType Directory -Path (Join-Path $scratch $leaf) | Out-Null
}
$env:TEMP = "$scratch\tmp"
$env:TMP = $env:TEMP
$env:TMPDIR = $env:TEMP
$env:HOME = "$scratch\home"
$env:APPDATA = "$scratch\appdata"
$env:LOCALAPPDATA = "$scratch\localappdata"
$env:USERPROFILE = "$scratch\profile"
$env:XDG_CACHE_HOME = "$scratch\cache"
$env:XDG_DATA_HOME = "$scratch\data"
$env:XDG_CONFIG_HOME = "$scratch\config"
$env:XDG_STATE_HOME = "$scratch\state"
wsl.exe --cd /mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01 --exec /usr/bin/env `
  HOME=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/home `
  TMPDIR=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/tmp `
  TEMP=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/tmp `
  TMP=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/tmp `
  XDG_CACHE_HOME=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/cache `
  XDG_DATA_HOME=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/data `
  XDG_CONFIG_HOME=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/config `
  XDG_STATE_HOME=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/state `
  APPDATA=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/appdata `
  LOCALAPPDATA=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/localappdata `
  USERPROFILE=/mnt/g/Temp/Codex/psprecomp/callback-bss-inspector-repro-01/profile `
  BSS_LAYOUT_OUTPUT_DIR=$out /bin/sh "$src/generate_bss_layout.sh"
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -B -X utf8 `
  tools/psp/callback_lifetime_probe/host/bss_inspector.py selftest `
  --layout G:\Temp\Codex\psprecomp\callback-bss-inspector-repro-01\layout\layout.json `
  --elf G:\Temp\Codex\psprecomp\callback-lifetime-public-20261023\root-01\psp\callback_lifetime_probe.elf `
  --prx G:\Temp\Codex\psprecomp\callback-lifetime-public-20261023\root-01\psp\callback_lifetime_probe.prx
```

The self-test prints one structured JSON result with the source/tool/layout
and ELF/PRX hashes, an accepted baseline fixture, an accepted fixture variant
that preserves an unqualified raw A2 observation, and the rejected negative
case names. Do not interpret it as real callback-event coverage.
