# Allegrex CACHE 0x1B enabled-latch writeback-invalidate probe (v4)

Status: source-shape candidate. Do not execute on PSP hardware until root accepts the exact ELF/PRX/manifest/static-inspection tuple. Build in an isolated copy; do not overwrite captured probe artifacts from CACHE1A, CACHE1B v1, or CACHE8.

## Evidence boundary

The current qualified 6.61 boot run reaches SysMem startup at `PC=0x88000960`, raw word `0xbc9bffc0`, effective address `0x8804d590`. The instruction is selector `0x1b` with operand formed as `a0 = target + 0x40`, then `cache 0x1b,-0x40(a0)`. This probe tests that exact reached within-line shape, `target + 0x2c`, against an owned K0 Main RAM line while retaining the PSP interrupt-control latch enabled.

Existing CACHE1A evidence proves selector `0x1a` dirty-hit writeback with retention and dirty-clear for the same owned-line experiment shape. It does not qualify selector `0x1b`; this probe keeps the same discriminator so selector `0x1b` can be compared without changing the surrounding cache setup.

## Matrix

Each row uses target line A, same-index control B at `A+0x2000`, and off-index dirty control C at `A+0x80`. The matrix is:

- target state: dirty hit, clean hit, or miss;
- target byte offset: `0x2c` (the reached within-line shape);
- repeat: two passes.

That is six rows. Every row executes the exact reached operand sequence twice:

```asm
lw      a0, ROW_OPERAND(row)
addiu   a0, a0, 64
.word   0xbc9bffc0        # cache 0x1b,-64(a0)
```

After saving the entry TagLo/TagHi values, the leaf writes zero to TagLo and TagHi before the selector-14 setup operations. It then issues two bounded selector-14 writeback-invalidate operations for the target set and two for the off-index C set, after an SDK D-cache writeback/invalidate outside the measured leaf. This keeps row preconditions independent without relying on the initial tag-register state or calling SDK services inside the measured window. The leaf writes zero to TagLo/TagHi again immediately before the measured selector-1B operations, then restores the saved entry values before returning. It never executes MTIC or otherwise changes the interrupt-control latch.

## Observations recorded

For every row the raw record preserves full 64-byte A/B/C lines:

1. K1 backing before the first selector `0x1b`;
2. K1 backing after the first selector `0x1b`;
3. cached A read after K1 poison of A;
4. K1 backing after that cached read;
5. K1 backing after a second identical selector `0x1b`;
6. final cached reads of same-index B and off-index C before restoring TagLo/TagHi and sampling the unchanged latch at exit.

The K1 poison phase distinguishes retention from invalidation/refill. If the first selector keeps A resident, the cached read returns the retained line instead of the poison backing. If it invalidates A, the cached read refills the poison backing. The second selector distinguishes whether a retained dirty line was cleaned by the first operation. Same-index B and off-index C are dirty controls. Their K1 backing observations alone show whether backing changed; the final cached B/C reads additionally distinguish resident dirty controls from silent invalidation/drop that leaves backing unchanged. Control changes should be preserved as measurements and reported as anomalies, not silently normalized away.

For each CACHE instruction, the leaf serializes Status, Cause, and MFIC observations with the 20-NOP settling discipline from the accepted IRQ probe before storing each value, then executes the raw word and repeats the sequence before `sync`. The normalizer accepts a row only if entry, setup, exit, and all four window MFIC samples equal one, and all four Status/Cause/MFIC triplets are identical. It records the raw triplets in normalized output without imposing a synthetic Status or Cause value.

The probe does not test ME, user mode, uncached CACHE operands, nonzero TagLo/TagHi, external DMA, broader D-cache replacement policy, or unowned memory. A handler that restores indistinguishable Status/Cause/latch state remains a residual limitation.

## Build and validation

The source-shape package uses logical-name-sorted source digests, an exact linked leaf tuple, ELF/PRX initialized-section bridge, embedded identity checks, exclusive `host0:/psprecomp_cache1b_enabled_latch_v4.bin` output, row size 1416 bytes, total record size 8776 bytes, and artifact mutation tests. The rejected v2/v3 raw records are retained externally as test-design failures; they are not CACHE evidence.

From the isolated source copy with PSPDEV on PATH, use the explicit profile path so the flattened package does not depend on the repository-relative default:

```sh
make clean all
make inspect
python3 test_cache1b_probe.py
```
