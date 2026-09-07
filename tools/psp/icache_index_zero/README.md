# Allegrex I-cache zero-tag index probe

Status: source-ready package; do not execute on PSP hardware until root accepts the exact ELF/PRX/manifest/static-inspection tuple. Build in an isolated copy such as `../psp-probe-host/icache-index-zero-20260906-01/source`; do not overwrite unrelated probe artifacts.

## Evidence boundary

This probe targets PSP-1000 Main CPU kernel mode under the pinned 6.60 ME-1.6 / PSPLink 3.2.1 profile. It measures only the exact zero-TagLo/zero-TagHi indexed I-cache sequence needed by the current 6.61 `reboot_01g.bin` frontier after `MFC0 $24` falls through to the L1 I-cache path.

Local uOFW `src/reboot/hw.c` `sub_0928`, `src/kd/sysmem/start.S` `sceKernelL1IcacheInvalidateAll`, and `src/preipl/loader.S` `sceKernelL1IcacheInvalidateAll` save or control the interrupt latch as appropriate, write zero to CP0 TagLo and TagHi, then issue selector `0x01` and selector `0x03` at 64-byte index steps. This is paired firmware-sequence evidence only. The probe does not assume selector `0x01` or `0x03` is a way selector and does not import emulator behavior.

The accepted v3 cache probe measured the full paired loop. This replacement isolates selector `1`, selector `3`, and `1;3` at one owned index with the address `0x2000` bit varied, so root can distinguish zero-tag store-tag/data behavior from a simple paired-loop outcome.

Capture-01 of this probe package loaded and unloaded safely but executed no experimental CACHE leaf: raw size 13720, SHA-256 `3ec47da932f7e4a18eadfa96e7c96ca427dd5e2bc89edf853d30d24b2191326c`, `completed_rows=0`, `fatal_stage=2`, guard `0xd0`. The recorded leaf range `0x88230f1c..0x88231154` collided with target offset `0x1000`; the chosen aligned window `0x88234000` and owned storage `0x88232900..0x8823a900` were otherwise valid. This is a safe runtime-guard rejection record, not cache-selector behavior evidence.

Capture-02 completed all 96 rows with no anomalies. It showed selector `1` and `1_then_3` exposing new A/B instructions in every tested row, while selector `3` alone preserved stale A/B instructions in every tested row. Capture-02 had no off-index I-cache control, so it did not distinguish indexed selector `1` effects from broader/global invalidation.

## Safety design

The owned executable storage is 32 KiB. At runtime the probe rounds the actual relocated K0 storage address up to an 8 KiB-aligned owned window and records both the storage bounds and chosen window, so it does not depend on the PRX loader preserving ELF symbol alignment. Each generated function has a 64-byte first line made of sixteen `addiu v0,v0,N` instructions, followed by a separate off-index 64-byte return line containing `jr ra; nop`. If a selector clears any part of the first line, execution falls through to the return line and records an accumulator value from 0 to 32 instead of hanging.

Rows use two target offsets, `0x1400` and `0x1800`. For each row, A and B differ by `0x2000`, so they share the low set index while varying the address bit used by the firmware-sized 16 KiB I-cache span. C is at A+128, uses a different target index, is warmed before A/B, is mutated through K1 with A/B, is verified stale before the CACHE operation, and is observed first after the CACHE operation. The row matrix is:

- selector mode: `1`, `3`, `1_then_3`;
- operand: bare low index, bare low index plus `0x2000`, full K0 A address, full K1 A address;
- fill order: A then B, B then A;
- post-mutation touch: none, A;
- target offset: `0x1400`, `0x1800`;
- repeat: two passes.

Before a row executes any CACHE instruction, C validates the relocated critical leaf instruction-line indexes against both row operands and validates the generated return-line indexes are off-target. If the guard fails, the row is not executed and `fatal_stage` records the failure. The assembly leaf does not allocate, call SDK services, or access files. It uses only K1 pointers for row records and code mutation/observation, saves/restores TagLo/TagHi and the interrupt latch, and does not write nonzero TagLo/TagHi except restoring the exact entry values.

SDK `sceKernelDcacheWBinvAll` and `sceKernelIcacheClearAll` are used outside the critical leaf to establish initial executable visibility and to clean up between rows. The host output path is exclusive `host0:/psprecomp_icache_index_zero_v2.bin`; no flash, memory-stick, thread, allocation, or permanent storage operation is used.

## Build and validation

On a PSP SDK build host, from an isolated source copy:

```sh
make clean all
make inspect
python test_icache_index_zero.py
```

The static inspector checks imports, module identity, object size/alignment, exact critical sequence words, runtime-collision guard presence, forbidden storage strings, PT_LOAD footprint, manifest identity, and raw output name. The normalizer fails closed on row count, identity, coordinate drift, pointer/index invariants, stale preconditions, control restoration, and digest mismatch. Fixtures are synthetic parser/inspector checks; they are not hardware evidence.
