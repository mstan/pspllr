# Allegrex CACHE 0x1A writeback-retention probe

Status: source-ready candidate. Do not execute on PSP hardware until root accepts the exact ELF/PRX/manifest/static-inspection tuple. Build in an isolated copy such as `../psp-probe-host/cache1a-hit-writeback-20260907-01/source`; do not overwrite captured probe artifacts.

## Evidence boundary

The current 6.61 boot run reaches ExceptionMan at `PC=0x88021d88`, raw word `0xbcfa0000`, selector `0x1a`, operand inside the `syscallHandler` line. Local uOFW `src/kd/exceptionman/exceptions.c` calls `pspCache(0x1A, &syscallHandler)` while building the exception table, and `src/kd/sysmem/start.S` names selector `0x1A` in `sceKernelL1DcacheWritebackRange`. Those sources identify the reached selector and likely routine class; they do not prove retention, miss, or dirty-bit effects.

Existing `HW-CACHE-001-20260906` rows show selector `0x1A` writes back a dirty hit line, but the prior row then read through a cached alias after backing already matched the cached bytes. That capture cannot distinguish retained-valid from invalidated-refill behavior.

## Matrix

Each row uses target line A, same-index control B at `A+0x2000`, and off-index dirty control C at `A+0x80`. The matrix is:

- target state: dirty hit, clean hit, or miss;
- target byte offset: `0x00`, `0x28` (the reached ExceptionMan within-line shape), or `0x3c`;
- repeat: two passes.

That is 18 rows. Every row executes two literal `cache 0x1A,0($t4)` operations against the same K0 target operand. Before setup, the leaf issues two bounded selector-14 writeback-invalidate operations for the target set and two for the off-index C set, after an SDK D-cache writeback/invalidate outside the measured leaf. This keeps row preconditions independent without calling SDK services inside the measured window.

## Observations recorded

For every row the raw record preserves full 64-byte A/B/C lines:

1. K1 backing before the first selector `0x1A`;
2. K1 backing after the first selector `0x1A`;
3. cached A read after K1 poison of A;
4. K1 backing after that cached read;
5. K1 backing after a second identical selector `0x1A`.

The K1 poison phase is the retention discriminator. If the first selector keeps A resident, the cached read returns the retained line instead of the poison backing. The second selector distinguishes whether the first operation cleared the dirty bit: a dirty retained line overwrites the poison on the second operation, while a clean retained line leaves the poison in backing. Same-index B and off-index C are dirty controls; changes there are reported as anomalies, not accepted semantics.

The probe does not test ME, user mode, uncached CACHE operands, nonzero TagLo/TagHi, external DMA, or full D-cache replacement policy.

## Build and validation

From the isolated source copy with PSPDEV on PATH, use the explicit profile path so the flattened package does not depend on the repository-relative default:

```sh
make clean all
make inspect
python3 test_cache1a_probe.py
```

The static inspector checks module identity, imports, exclusive `host0:/psprecomp_cache1a_probe_v1.bin` output, PT_LOAD footprint under 128 KiB, object extents, and exact critical-leaf instruction surface. The normalizer validates coordinates, aliases, line relationships, interrupt restore, guard flags, manifest binding, and explicit control anomalies while preserving raw line observations.
