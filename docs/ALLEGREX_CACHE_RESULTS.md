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

This initial evidence rules out flushing all ways on each instruction and rules out
using the existing virtual-address/tag-hit maintenance helper unchanged. It
does not distinguish LRU selection from physical-way/allocation order, or show
whether a single operation may select an invalid way. A focused follow-up varies
initial fill order, last cached touch, index operand and single/two-resident
states. Runtime admission waits for that distinction; no firmware-PC shortcut
is part of the implementation plan.

### Focused selection capture

The [reviewed focused probe](ALLEGREX_CACHE_INDEX_ORDER_CAPTURE.md), built from
commit `310054d`, completed all 216 rows on the same connected PSP. Its
[lossless raw export](hardware-results/HW-CACHE-001-ORDER-20260906.raw.json)
preserves 33,080 bytes, SHA-256
`056f4186f9cc09980b6a6e6623cd043a9ec8e87732b95ce49525b92f440e5e4a`.
Root independently unpacked the record and checked all controls, original
stale backing, off-index sentinels and stack-index exclusions. Every row passed.
UID `0x04064a47` stopped/unloaded; before/after module and memory reports match.

| Initial dirty fill order | No extra touch | Last read A | Last read B |
|---|---|---|---|
| A then B | A first | B first | A first |
| B then A | B first | B first | A first |

The second operation writes back the remaining dirty resident. A single dirty
A or B is written back on the first operation, including when the other way
is invalid. All three operands (bare index, K0 A and K0 B), offsets and repeats
agree. Touching an absent other line intentionally adds a clean, newer resident.

These observations support selecting the oldest valid resident in the indexed
set, writing it back if dirty, then invalidating only that line. Invalid ways
are skipped. Root and a second GPT-5.5 high review independently agree on this
selection rule. The earlier v3 refill observations support invalidation of
the dirty selected resident. Empty-set no effect and invalidation of a selected
clean line are routine generalizations, explicitly not direct focused-probe
observations. Media Engine, other geometries/selectors and K1 operands remain
outside this admission. Implement the instruction itself and execute the real
firmware loop; no firmware-PC pattern matching is required.

Logs and normalized output remain in
`F:/Projects/psprecomp/psp-probe-host/cache-index-order-20260906-01/capture-01`.
Normalized SHA-256 is
`8333b98a01016613177b5b61408837b0a6019c875a084a8b37912316ef39e989`.
Repository raw exports use JSON hexadecimal chunks to satisfy source hygiene;
concatenating and hex-decoding the chunks reproduces the original captured
bytes and hashes. The original binary captures remain in their host packages.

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

The focused CACHE14 evidence is admitted in `a29833a`. Root replayed all 216
rows against the runtime: 432 CACHE14 operations match the hardware backing
and touch observations. All 71 active regression tests passed, followed by the
new canonical frontier regression. The real firmware now completes eight
KIRK transactions and stops at CACHE18 after 32,359 steps, with actual K0 base
`0x88000005`, EA `0x88000044`. That cached operand supersedes the earlier
isolated K1 diagnostic as the critical-path target. No XMB image exists yet.
