# Pre-kernel SysMem/LoadCore handoff derivation evidence

This note records the current structural producer implemented by
`tools/boot/derive_boot_layout.py` and the opt-in runtime experiment exposed as
`tools/boot/run_boot.py --recipe reboot-producer`. The default runner recipe
remains `reboot-prefix`; the producer recipe is still marked pending root
acceptance.

## Locked local inputs

The helper validates these exact local inputs before emitting a recipe:

- `../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin`: size `77320`, SHA-256
  `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4`, entry
  `0x88600000`.
- `../dumps/firmware661/out/F0/kd/pspbtcnf.bin`: size `4048`, SHA-256
  `1054e8bb63f4caf0ec356388b1f381e2f88704a7610d1a46e92ea4c523e862ac`.
- `../dumps/firmware661/out/F0/kd/sysmem.prx`: size `87956`, SHA-256
  `8e91e1968d2608da5f752e47be72b92d54fac5274bb1dae2b54979340dde8af9`.
- `../dumps/firmware661/out/F0/kd/loadcore.prx`: size `36580`, SHA-256
  `a5604fdbf3e744e6c8e01bb647d513a6c80ec021e58f788e353ea93c082a809f`.

The `out/F0` PRX files are decrypted ELF files. They are useful for structural
ELF parsing and isolated PRX relocation tests, but they are not valid raw
module buffers for reboot's pre-decrypt `loadModule` consumer. The current
`reboot-producer` run intentionally keeps them as a negative regression so the
validator failure remains reproducible.

The current workspace also contains `../dumps/firmware661/DATA.PSAR`: size
`26849168`, SHA-256
`128dd3ef81f4ee09bf771222bae5027d90cea575deab38bd154c64c18a1a98c4`, first
16 bytes `d5ffd30469c2611022e6ecd83669925c`. This file does not start with
`PSAR`, has no literal `~PSP`, `~SCE`, or ELF magic in a direct byte scan, and
`refs/pspdecrypt/pspdecrypt.exe -e -O <out> ../dumps/firmware661/DATA.PSAR`
rejects it as an unknown input format. The valid PSAR payload starts at offset
`0x200`: size `26848656`, SHA-256
`0fdd5915d48a30a8b5d6f32bc343b5cc1c153c9fc8f03050cd641f9bac0189aa`, first
16 bytes `505341520300000070ad990101000000`.

The official Sony 6.61 updater URL is live:
`http://du01.psp.update.playstation.org/update/psp/image/us/2014_1212_6be8878f475ac5b1a499b95ab2f7d301/EBOOT.PBP`.
A temporary download was verified as PBP size `32580549`, MD5
`6be8878f475ac5b1a499b95ab2f7d301`, SHA-256
`dc23a6dabdaed40bbfaad811d1f170346b911ba9750478fe5928d9f10c94f552`, with
DATA.PSAR offset `0x577635`. That official PSAR section exactly matches local
`DATA.PSAR[0x200:]`.

The extraction path is now local and reproducible:

```text
refs/pspdecrypt/pspdecrypt.exe -e -O ../dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200 ../dumps/firmware661/DATA.from_0x200.PSAR
```

The extraction-only tree contains the legitimate pre-decrypt `~PSP` module
wrappers needed by this reboot boundary. `~SCE` is a recognized wrapper class,
but reboot's raw validator rejects it for this path. PSARDUMPER file tables are
present and identify the relevant numeric entries:
`00481,flash0:/kd/sysmem.prx` and `00314,flash0:/kd/loadcore.prx`.

The pspbtcnf header is parsed from the firmware file, not from an emulator
fixture: `magic=0x0f803001`, `devkit=0x06060110`, `mode_offset=0x40`,
`mode_count=7`, `module_offset=0x120`, `module_count=76`,
`string_offset=0xaa0`, `end_offset=0xfd0`.

Mode id `2` scans 76 module-table records with mask `0x1`. That mask selects
61 descriptors for VSH boot. The dummy anchor rows are present in the table but
are not selected by the VSH mask.

## Boundary choice

A direct jump to `sysmem.prx` entry is not a complete handoff by itself. uOFW's
`reboot/elf.c` shows that SysMem is called from reboot's `loadModule(type=0)`
and returns to reboot. Reboot then writes `loadCoreOpt+0x30`, copies SysMem's
`threadConf->loadCoreAddr` into descriptor 1 `+0x0c`, and calls
`loadModule(type=1)` for LoadCore.

The structural recipe therefore uses the earlier local reboot producer boundary:

- entry: `0x88605088`
- `a0`: generated reboot-info address
- `a1`: `boot_random = u32(reboot_a3 + CP0 Count)`
- stack pointer seed: `0x887fffc0`
- return address: none required on the success path, because the producer enters
  LoadCore and does not return. The SysMem callback return is handled by the
  real nested reboot frames created after this boundary.

This avoids the artificial entry-prefix boundary while preserving the firmware
caller relationship between SysMem and LoadCore. The recipe remains
`structural_pending_runtime_boundary_input_installation`; validating raw inputs
does not prove that explicit seeds match hardware, and the runtime experiment
must report the next concrete interpreter frontier before root can accept the
producer.

## Raw reboot BSS derivation

The BSS clear range is decoded from local reboot instructions, including
signed `addiu` immediates:

```text
0x8860298c  3c048861  lui   a0, 0x8861
0x88602990  24842e40  addiu a0, a0, 0x2e40      ; start 0x88612e40
0x88602994  3c028864  lui   v0, 0x8864
0x88602998  244299a1  addiu v0, v0, -0x665f     ; end 0x886399a1
0x8860299c  00443023  subu  a2, v0, a0          ; size 0x26b61
```

The earlier `0x886499a1` value was an unsigned-immediate decode bug. The test
now independently decodes the raw instruction pair and fails if the signed end
address regresses.

## Reboot store map captured by the helper

The helper records all 0x80 bytes of `sysMemOpt` and `loadCoreOpt` as words.
The significant `sysMemOpt` fields before the SysMem callback are:

| Offset | Value source |
| --- | --- |
| `+0x00` | zero from reboot `memset` |
| `+0x04` | `reboot_info+0x00` memory base |
| `+0x08` | zero from reboot `memset` |
| `+0x0c` | constant `3` |
| `+0x10` | constant `6` |
| `+0x14` | `reboot_info+0x2c` model |
| `+0x18` | `reboot_info+0x3c` boot mode |
| `+0x3c` | `reboot_info+0x40 | dips_mask_lo` |
| `+0x40` | `reboot_info+0x44 | dips_mask_hi` |
| `+0x44` | `reboot_info+0x50` cpTime |
| `+0x48` | `reboot_info+0x1c` protect count |
| `+0x4c` | `reboot_info+0x20` protect table pointer |
| `+0x50` | local reboot `putCharToUart4`, `0x88604e84` |
| `+0x54` | descriptor 1 raw size, LoadCore `36580` |
| `+0x58` | local `loadCoreOpt` address, `0x886134f0` |
| `+0x60` | `reboot_info+0x04` memory size |
| `+0x64` | `boot_random` |

`loadCoreOpt` is zero before the SysMem callback. After SysMem returns, reboot
writes `loadCoreOpt+0x30 = boot_random`; LoadCore import-table callback fields
are produced by reboot's LoadCore `loadModule(type=1)` path.

`reboot_info+0x38` points to `0x88613370`, the caller-supplied config-string
destination loaded at raw `0x88604fb8..0x88604fc8`. The pspbtcnf parser copies
the selected mode string there and stores that pointer at `reboot_info+0x38`;
for the locked local table the effective selected string is `/kd/sysmem.prx`
from the string pool after its leading sentinel NUL.

The local address `0x88613570` is reboot's two-record `ElfInfo` workspace used
by `loadModule`, not the boot-module descriptor table. The generated
boot-module descriptor table lives at the address stored in `reboot_info+0x10`.
This distinction matters because `loadModule` computes its `ElfInfo` workspace
as `0x88613570 + type * 0xc0` while it reads boot-module descriptors from
`reboot_info.startAddr + type * 0x20`.

For LoadCore, fields written after the SysMem return are split by producer:

- SysMem, as guest code, fills the `SysMemThreadConfig` pointed to by
  `sysMemOpt+0x58`, including export-library pointers, allocation callbacks,
  `initThreadStack`, `Kprintf`, and `loadCoreAddr`.
- Reboot writes `loadCoreOpt+0x30 = boot_random`.
- Reboot's `loadModule(type=1)` then writes static callback fields and parsed
  LoadCore import-table fields before jumping to LoadCore:
  `+0x4c = 0x88613570`, `+0x50 = 0x88613630`,
  `+0x54 = 0x88601844`, `+0x58 = 0x88601858`,
  `+0x5c = 0x8860178c`, `+0x64 = 0x88600d3c`,
  `+0x68 = 0x88601620`. `+0x40/+0x44` come from parsing LoadCore's import
  table into reboot `ElfInfo`, so the helper records them as guest-produced by
  the firmware loader path.

## Boundary prerequisite audit

Entering at `0x88605088` skips the earlier pspbtcnf load path, so these inputs
must exist before the native runtime executes that boundary:

- Reboot image installed at `0x88600000` and reboot BSS zeroed over
  `[0x88612e40, 0x886399a1)`.
- `a0 = reboot_info`, `a1 = boot_random`, and stack pointer `0x887fffc0`.
- DIP mask globals read by `0x886050fc..0x88605108`:
  `0x88630ef8 = dips_mask_lo`, `0x88630efc = dips_mask_hi`. Zero is only the
  BSS default for the path where reboot did not take its `0x40000000` flag case.
- Failure/reset-path globals:
  `0x88630f04 = reboot_info`, `0x88630f08 = 0`.
- Loader callback globals written by the pspbtcnf path before this boundary:

  | Global | Value |
  | --- | --- |
  | `0x88612b88` | `0x88600d3c` |
  | `0x88612b8c` | `0x88601620` |
  | `0x88612b90` | `0x8860178c` |
  | `0x88612b94` | `0x88601844` |
  | `0x88612b98` | `0x88601858` |

- Boot-module descriptors at `reboot_info+0x10`, with descriptor `+0x04/+0x08`
  pointing to pre-decrypt Flash0 module wrapper bytes installed at their
  planned buffer addresses. The current `out/F0` files are decrypted ELF and
  are retained only as a known-negative regression for this boundary.

## Native runtime records

For the `0x88605088` producer path, the helper's native integration records are
limited to raw reboot installation, generated structural state, and Flash0
module buffers. The current module-buffer records point at decrypted ELF files
only to reproduce the known validator rejection. They deliberately do not
install pre-relocated SysMem or LoadCore output, because real reboot code
should run `loadModule` and may overwrite those destinations.

The producer install set is:

```text
raw_image                 reboot_01g.bin at 0x88600000
raw_image                 61 selected current out/F0 ELF module buffers at descriptor addresses
seed32                    reboot_info, copied config string at 0x88613370, cleared pspbtcnf buffer, descriptors, DIP/reset/callback globals
interrupt_control         explicit exploratory disabled seed (`0`), not a hardware reset claim
```

To run the same producer with recovered pre-decrypt wrapper bytes, pass the
extraction-only Flash0 profile explicitly. Admission is hash-bound to
`profiles/01g-661-predecrypt.json`: the helper validates the local `DATA.PSAR`
payload hash, the `pspdecrypt.exe` hash, the locked decrypted profile digest, and
every selected pspbtcnf module's source index, size, recognized wrapper magic,
and SHA-256. It does not trust editable `PROFILE_PARITY.json` booleans. Custom
module roots are accepted only when those selected files are byte-identical to
the pinned inventory.

```text
tools/boot/run_boot.py --recipe reboot-producer --module-input encrypted
```

The first two selected wrapper identities are:

- SysMem `/kd/sysmem.prx`: size `42592`, SHA-256
  `4eafd5dbc4c1e671074fb80eb00098d62b0b03f6e2b9b22e466bb88f3db0b8d4`, first
  16 bytes `7e505350071001021101200000000000`.
- LoadCore `/kd/loadcore.prx`: size `19264`, SHA-256
  `cc3793cba954bbf25ba4e1caa00f14daa4e048204ffcadb17c0be2fa99a5f581`, first
  16 bytes `7e505350073001021101200000000000`.

The default decrypted-ELF runtime frontier remains a negative input-contract
result, not a reset MMIO requirement. With the decrypted ELF SysMem buffer at
descriptor 0, reboot's validator sees magic `0x464c457f` where it expects
`~PSP`, returns `0x80020148`, branches through the reset path at
`0x886055b8`, and then faults on the reset-control load from `0xbc100040` at PC
`0x886056d0` after 468 retired instructions. Runtime work must not advance this
by adding reset MMIO or faking success.

The recovered wrapper run proves wrapper format and source provenance only. With
an explicit Config seed `0x480`, the observed interpreter frontier is the
pre-KIRK `CACHE` instruction at `0x88600b30` after 4,128 retired instructions.
Root's static trace identifies the following crypto contract as KIRK CMD8 after
the `0x88601620` callback unsign-check path. Current local `libkirk` does not
implement CMD5/8, and JPCSP's dummy-zero-key CMD8 behavior is not hardware
authority. Until cache behavior and the per-console/device-personalization
contract are derived from firmware or a clean explicit seed model, this boundary
must not claim canonical crypto validity or synthesize CMD8 success. A proven
post-crypto boundary remains an alternative if it preserves the real SysMem
return path.

The helper also emits isolated-debug PRX records using the manifest line root
implemented for runtime integration:

```text
prx ADDRESS RAW_SIZE RAW_SHA256 "original-path" "evidence" reboot FLAT_SEGMENT_SHA256
```

`FLAT_SEGMENT_SHA256` is the SHA-256 of the flat concatenation of
`psprecomp::baremetal::PrxImage::load` segment byte vectors in segment order.
For the locked inputs, the expected flat relocated segment hashes are:

- SysMem at `0x88000000`: `135a2fc7c745ab6d04b056a75daa156f766d4d67819de06642d56493c2dd8e58`
- LoadCore at `0x88020000`: `6dc5211aaa0f0b2d20759223c1965405273f840cd9a62529c36546420f6b8fdf`

The runtime should record its own canonical relocated-image identity separately,
including segment addresses, sizes, and per-segment hashes. The helper writes no
relocated firmware copies and no module-buffer copies. The PRX records are not
part of the producer recipe's install set.

## External seeds

The helper records typed explicit seeds for values that are not derived from the
local firmware files: DIP switch words, DIP mask globals, `cpTime`, `reboot_a3`,
and CP0 Count at the producer boundary. Defaults are zero except for
profile-derived 01g memory base/size and model id. Nonempty protect entries are
rejected for this boundary until the reboot `sub_4f48` / `sub_28d0` protect
stride-normalization path is derived.

`tools/boot/run_boot.py --recipe reboot-producer` currently emits 62 raw image
records and 2,597 `seed32` records for the locked local firmware. A baseline
run without `interrupt_control` stops at `MFIC` PC `0x88603b00`. The default
producer run emits `interrupt_control 0` and reproduces the known raw-ELF
negative frontier described above.
