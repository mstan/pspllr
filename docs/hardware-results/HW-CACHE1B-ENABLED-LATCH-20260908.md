# CACHE1B enabled-latch physical result, 2026-09-08

Status: accepted narrow compatibility result. This record qualifies only the
reached `CACHE 0x1B,-64(a0)` form when the PSP interrupt-control latch is
explicitly known and enabled. It does not qualify CACHE4, interrupt delivery,
or timer behavior.

## Capture

The V4 probe was loaded through PSPLink 3.2.1 on the connected PSP-1000 running
6.60 ME. It executes six rows: dirty hit, clean hit and miss at operand offset
`0x2c`, each twice. It never writes Count. The V4 assembly reads the interrupt
latch with `MFIC` into `$v0` and uses 20-NOP settling windows around every
Status/Cause/latch sample. Each row preserves raw observations; normalization
does not repair a recorded tail or validation failure.

| Item | Value |
|---|---|
| Probe | `psprecomp-cache1b-enabled-latch-v4` |
| Raw capture | `../psp-probe-host/cache1b-enabled-latch-20260908-03/capture-01/psprecomp_cache1b_enabled_latch_v4.bin` |
| SHA-256 | `a8db86d28d2fe118db2019f863a3acbbc2df99009c0307a913a89e1f60379963` |
| Module UID | `0x04083F37`, exact stop/unload succeeded |
| Record | 8,776 bytes; six rows; zero normalizer anomalies |
| Source package | `tools/psp/cache_1b_enabled_latch_probe/` |

All entry, per-cache and exit samples agree: `Status=0x00088601`,
`Cause=0x90000020`, latch=`1`. The normalizer classifies dirty hits as
writeback-invalidate and clean hits/misses as invalidate-or-no-fill. PSP version,
module-list and memory reports are identical before and after unloading.

## Rejected candidates

V2 (`cache1b-enabled-latch-20260908-01`) and V3
(`cache1b-enabled-latch-20260908-02`) are retained only as test-design
rejections. Their apparent latch values came from a destination/register hazard
rather than a valid per-window MFIC observation. They do not support a cache
semantic claim.

## Runtime consequence and limit

The runtime now admits selector `0x1B` only when interrupt-control state is
explicitly valid; its enabled value no longer rejects the instruction. Root
rebuilt the native runtime, passed the machine-memory policy test, and replayed
the canonical handoff. It advanced from the former `0x88000960` CACHE1B stop
by 3,442 instructions / 3,722 cycles to `0x8801e4ac`, raw word `0xbc640000`
(`CACHE 0x04,0(v1)`), at 18,261,208 retired instructions and 18,733,744 cycles.
That CACHE4 operation still correctly rejects because its enabled-latch behavior
has no accepted state-recording capture. The older CACHE4 enabled-latch attempt
is negative evidence only: [HW-CACHE4-ENABLED-LATCH-20260908.md](HW-CACHE4-ENABLED-LATCH-20260908.md).
