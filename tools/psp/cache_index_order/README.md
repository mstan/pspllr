# CACHE 0x14 index-order discriminant probe

Status: source/build package for root review only. Do not run on PSP hardware until root accepts the exact PRX, manifest, static-inspection JSON, and runbook staging.

This package is a focused follow-up to the v3 `tools/psp/allegrex_cache_probe` capture. That capture supports indexed `CACHE 0x14` writeback+invalidate for one resident line per instruction, but it does not prove which resident line is selected when two same-index lines are present. This probe records the missing order discriminant without adding runtime semantics.

## Matrix

The payload writes one exclusive host file: `host0:/psprecomp_cache_index_order_v1.bin`.

The fixed 33,080-byte record contains 216 rows:

- 4 initial fill orders: A-only, B-only, A then B, B then A;
- 3 extra touches after initial writes: none, cached read A, cached read B;
- 3 `CACHE 0x14` operands: bare low index bits, K0 A address, K0 B address;
- 3 offsets: 0, 64, 4096;
- 2 repeats.

For each row, A and B are separated by `0x2000`, giving the same low index bits under the current Main D-cache geometry. X is A+64 and is an off-index dirty control. The C code seeds A/B/X through uncached aliases after `sceKernelDcacheWBinvAll`. The assembly leaf disables interrupts, dirties A/B according to the row order, dirties X, applies the optional cached touch, records uncached backing before, after the first literal `cache 0x14,0($a1)`, and after the second identical literal. It performs no cached readback between the two `CACHE 0x14` instructions.

Touching A or B when that line was absent intentionally records a clean fill. The normalizer keeps those rows but labels the initial dirty mask so review can distinguish clean-fill observations from dirty resident-line selection.

The leaf also records `sp+4` after the final SDK flush. The caller currently performs one cached stack load before entering the leaf, so the normalizer flags rows where that stack probe address shares A/B or X index bits. Those rows remain raw observations, but they should not be used as single-resident invalid-way evidence without review.

## Scope limits

The probe does not admit emulator semantics. It records whether selection follows first-valid, last-written, touched/LRU, fixed physical way, operand address, or another pattern. It does not test Media Engine behavior, reset cache state, user mode, alternate geometries, or other selectors.

## Build and inspection

Build in a copied source tree, not by overwriting reviewed hardware artifacts. The reviewed isolated package path is:

`F:/Projects/psprecomp/psp-probe-host/cache-index-order-20260906-01/source/tools/psp/cache_index_order`

Use the PSPDEV toolchain at `F:/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev` from WSL:

```sh
make clean all
make inspect
python3 test_cache_index_order.py
```

The accepted static inspection must report the literal 85-word leaf, exactly two `0xBCB40000` CACHE instructions, no COP0 instructions, five MFIC/MTIC instructions, `record` size 33,080, `data_buffer` size 16,384, and PT_LOAD extent below 128 KiB.

Normalize a future hardware capture with:

```sh
python3 normalize_cache_index_order.py \
  psprecomp_cache_index_order_v1.bin \
  --manifest psprecomp_cache_index_order.manifest.json \
  --output normalized-cache-index-order.json
```