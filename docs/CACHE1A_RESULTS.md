# CACHE 0x1A writeback-retention capture, 2026-09-07

Probe `psprecomp-cache1a-writeback-retention-v1` ran on the connected PSP-1000 under the recorded 6.60 ME-1.6 / PSPLink 3.2.1 profile. The probe targets the selector reached by the current 6.61 boot path in ExceptionMan: raw instruction `0xbcfa0000` at `PC=0x88021d88`, a `CACHE 0x1A` operation against the containing line of `syscallHandler`.

The capture package is `F:/Projects/psprecomp/psp-probe-host/cache1a-hit-writeback-20260907-01/capture-01`. The raw 22,600-byte record has SHA-256 `432f3083ec08ba6aeb90d06f5a8aa677928e0ddc9fdb7556078596da72d030d5`; the normalized JSON has SHA-256 `d7a939f7ae5a93a078fafdbbb8514a1cf3d55627a532e719572d12b4bec298ee`.

The [lossless raw export](hardware-results/HW-CACHE-01A-20260907.raw.json) preserves every byte as hexadecimal chunks. The [review JSON](hardware-results/HW-CACHE-01A-20260907.root-review.json) records an independent struct decode, artifact hashes, transport hashes, and the row-by-row checks.

## Probe shape

Each row uses target line A, same-index dirty control B at `A+0x2000`, and off-index dirty control C at `A+0x80`. The matrix covers:

- target state: dirty hit, clean hit, miss;
- target byte offset: `0x00`, `0x28`, `0x3c`;
- repeat count: two.

All 18 rows completed. Every row saved TagLo/TagHi as zero, observed interrupt latch `1/0/1`, and preserved B/C controls through both selector `0x1A` operations.

## Observed effects

| Target state | Rows | First `0x1A` backing effect | K1 poison + cached read | Second `0x1A` backing effect |
|---|---:|---|---|---|
| Dirty hit | 6 | Target dirty line is written back | Cached read returns retained dirty line | Poison remains in backing, showing the first writeback cleared dirty state |
| Clean hit | 6 | No backing change | Cached read returns retained seed line | Poison remains in backing |
| Miss | 6 | No backing change | Cached read returns poison backing | Poison remains in backing |

This qualifies the bounded effect needed for the reached path: Main-kernel K0 selector `0x1A` writes back a dirty hit line, retains the target line, clears dirty state, retains a clean hit line, and does not fill on miss under the measured zero-tag conditions. The measured offsets include `0x28`, the reached ExceptionMan within-line shape.

## Provenance and limits

Root rebuilt the final source twice byte-identically and captured with module UID `0x04064a29`. `modstun` stop/unload succeeded, pre/post module and memory logs are byte-identical, and PSPLink responded before and after. The final root-source ELF SHA-256 is `0fe70a11c0edc1f2f22086b3dc90f699e4fdbf72da0d2b3ad5e20503ae036c81`; PRX SHA-256 is `3e2ecb1506e4ec81322e9276338e2905d1ed86ed6e45a36703abd8c6ccc2b1a2`.

The result does not qualify LRU age behavior for selector `0x1A`, replacement selection, user mode, Media Engine, live LL reservations, DMA interactions, K1 CACHE operands, nonzero TagLo/TagHi, or other cache geometries/selectors. It is hardware evidence only; no runtime implementation or XMB progress is claimed here.