# Allegrex CACHE 0x1B writeback-invalidate probe

Status: source-shape candidate. Do not execute on PSP hardware until root accepts the exact ELF/PRX/manifest/static-inspection tuple. Build in an isolated copy such as `../psp-probe-host/cache1b-hit-writeback-invalidate-20260907-01/source`; do not overwrite captured probe artifacts from CACHE1A or CACHE8.

## Evidence boundary

The current 6.61 boot run reaches SysMem/ExceptionMan startup at `PC=0x88000960`, raw word `0xbc9bffc0`, effective address `0x8801e72c`. The instruction is selector `0x1b` with operand formed as `a0 = target + 0x40`, then `cache 0x1b,-0x40(a0)`. This probe tests that exact reached instruction shape against an owned K0 Main RAM line.

Existing CACHE1A evidence proves selector `0x1a` dirty-hit writeback with retention and dirty-clear for the same owned-line experiment shape. It does not qualify selector `0x1b`; this probe keeps the same discriminator so selector `0x1b` can be compared without changing the surrounding cache setup.

## Matrix

Each row uses target line A, same-index control B at `A+0x2000`, and off-index dirty control C at `A+0x80`. The matrix is:

- target state: dirty hit, clean hit, or miss;
- target byte offset: `0x00`, `0x2c` (the reached within-line shape), or `0x3c`;
- repeat: two passes.

That is 18 rows. Every row executes the exact reached operand sequence twice:

```asm
lw      a0, ROW_OPERAND(row)
addiu   a0, a0, 64
.word   0xbc9bffc0        # cache 0x1b,-64(a0)
```

After saving the entry TagLo/TagHi values, the leaf writes zero to TagLo and TagHi before the selector-14 setup operations. It then issues two bounded selector-14 writeback-invalidate operations for the target set and two for the off-index C set, after an SDK D-cache writeback/invalidate outside the measured leaf. This keeps row preconditions independent without relying on the initial tag-register state or calling SDK services inside the measured window. The leaf writes zero to TagLo/TagHi again immediately before the measured selector-1B operations, then restores the saved entry values before returning.

## Observations recorded

For every row the raw record preserves full 64-byte A/B/C lines:

1. K1 backing before the first selector `0x1b`;
2. K1 backing after the first selector `0x1b`;
3. cached A read after K1 poison of A;
4. K1 backing after that cached read;
5. K1 backing after a second identical selector `0x1b`;
6. final cached reads of same-index B and off-index C before restoring TagLo/TagHi and IRQ.

The K1 poison phase distinguishes retention from invalidation/refill. If the first selector keeps A resident, the cached read returns the retained line instead of the poison backing. If it invalidates A, the cached read refills the poison backing. The second selector distinguishes whether a retained dirty line was cleaned by the first operation. Same-index B and off-index C are dirty controls. Their K1 backing observations alone show whether backing changed; the final cached B/C reads additionally distinguish resident dirty controls from silent invalidation/drop that leaves backing unchanged. Control changes should be preserved as measurements and reported as anomalies, not silently normalized away.

The probe does not test ME, user mode, uncached CACHE operands, nonzero TagLo/TagHi, external DMA, broader D-cache replacement policy, or unowned memory.

## Build and validation

The source-shape package expects the evidence worker to add the generated identity, inspector, normalizer, and host tests using the accepted CACHE1A/CACHE8 gates: logical-name-sorted source digests, exact linked leaf tuple, ELF/PRX initialized-section bridge, embedded identity checks, exclusive `host0:/psprecomp_cache1b_probe_v1.bin` output, row size 1368 bytes, total record size 24904 bytes, and artifact mutation tests.

From the isolated source copy with PSPDEV on PATH, use the explicit profile path so the flattened package does not depend on the repository-relative default:

```sh
make clean all
make inspect
python3 test_cache1b_probe.py
```