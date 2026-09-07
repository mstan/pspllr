# Physical Allegrex cache observations

The PSP-1000 running the recorded 6.60 ME-1.6 / PSPLink 3.2.1 profile completed
the reviewed v3 probe. The [raw record](hardware-results/HW-CACHE-001-20260906.raw.json)
preserves all 100,592 original bytes as hexadecimal chunks, SHA-256
`154c2394ca8ac5b41eb613c0b969ff64b3c149389dfe91927e0abda8a233c851`.
The [root integrity review](hardware-results/HW-CACHE-001-20260906.review.json)
binds the payload, source, instruction sequence and profile identities.

All 378 rows completed: 24 I-cache, 24 D-cache whole-loop, 240 indexed-way,
18 hit-calibration and 72 CACHE18 rows. Root independently unpacked the raw
header, footer and control records; every leaf observed interrupts disabled and
restored the entry latch. The exact loaded UID `0x04064a2f` unloaded successfully.
PSPLink remained responsive; module lists and free-memory reports matched
before and after, including restoration of the user-buffer allocation.

Preserved host logs and normalized output are in
`F:/Projects/psprecomp/psp-probe-host/allegrex-cache-20260906-03/capture-01`.
The package's frozen normalizer reproduces the normalized JSON, SHA-256
`6c4d808a46c3e0fa33e5163e987cb622718eb7106fcfc5b51b3930f56c4128c3`.

## CACHE14: demonstrated effects and remaining choice

All 144 paired rows satisfy their initial dirty-cache/stale-backing conditions.
One indexed CACHE14 operation writes back one tested resident and leaves the
off-index control untouched. For separations `0x2000`, `0x4000` and `0x8000`,
two consecutive operations at the same index write back both resident lines.
At separation `0x1000`, the second line belongs to a different index and remains
dirty. The `0x1000` triple cases similarly pair A with C rather than B.

The whole-loop tests agree: an index span of `0x1000` misses the target at offset
`0x1000` in both repeats; the `0x2000` and larger spans cover every tested offset.
The original reboot at `0x88600b30` uses two CACHE14 instructions per 64-byte
index and derives a `0x2000` bound from the explicit Config value `0x480`.

The 72 triple rows at larger separations fail the intended three-dirty-resident
precondition. Their raw observations are retained, but they do not prove three
resident ways or permit treating earlier writeback as the CACHE14 effect.

This evidence rules out flushing all ways on each instruction and rules out
using the existing virtual-address/tag-hit maintenance helper unchanged. It
does not distinguish LRU selection from physical-way/allocation order, or show
whether a single operation may select an invalid way. A focused follow-up varies
initial fill order, last cached touch, index operand and single/two-resident
states. Runtime admission waits for that distinction; no firmware-PC shortcut
is part of the implementation plan.

## CACHE18 observations

All 72 rows preserve immediate target backing and neighboring backing sentinels.
Resident dirty bytes remain visible through cached reads. In K0 clean refill
rows, cached seed bytes survive a subsequent uncached mutation and the separate
SDK cleanup writes those seed bytes back. That is consistent with marking
retained contents dirty; immediate backing alone cannot establish dirty state.

K0 cold-intended rows return prior contents rather than the newly seeded backing.
Allocation without filling, retaining invalid-way data, is a candidate explanation;
the capture does not prove that the setup was contaminated. K1 clean/cold cleanup
observations differ and require further qualification.

These rows use an aligned base with encoded displacement 63. The isolated KL4E
stop used base `0xa8100005`, effective address `0xa8100044`. That exact operand
shape, cold allocation and victim behavior remain unresolved. No CACHE18
implementation is accepted from this record alone.

The capture advances the hardware evidence. Canonical firmware execution still
stops at CACHE14 after 4,128 steps; no XMB image has been produced.
