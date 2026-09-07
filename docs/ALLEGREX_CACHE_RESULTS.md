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

## Focused canonical K0 CACHE18 capture, 2026-09-06

Probe `190908c` executed once on the connected PSP-1000, producing all 48
rows with no control anomalies. Root independently clean-built byte-identical
ELF/PRX/manifest/inspection artifacts, executed the exact ELF leaf across all
48 setup cases in a host plumbing audit, then independently unpacked every
captured observation. A second GPT-5.5 high review agreed on the data effects.

| Setup at T's index | Cached T after CACHE18 | Immediate backing effect |
|---|---|---|
| Clean T hit | Original T seed | None; later eviction proves T became dirty |
| Dirty T hit | Original dirty T | None |
| Two invalid ways, previously filled A then B | Retained dirty A, either touch order | None |
| One invalid way | Retained bytes of that invalid line | None |
| Two clean victims | Retained seed of oldest resident | None |
| Two dirty victims | Retained dirty bytes of oldest resident | Selected victim written back |

The tested instruction is exactly `0xbd78003f`, with base `anchor+5` and
effective address `T+4`, where `T=anchor+64`. A/B share T's cache index at
`T+0x2000` and `T+0x4000`. Touching A after A/B setup changes the selected
valid victim from A to B. With both invalid, A is retained in both cases;
logical first-invalid selection reproduces this, without assigning physical
hardware way numbers.

After immediate backing and cached-T observations, the leaf deliberately
changes all 64 backing bytes of T through K1. CACHE14 cleanup subsequently
overwrites that mutation with the retained cached bytes, demonstrating dirty
state independently of the immediate victim writeback. Off-index X remains
stale through CACHE18 and both indexed cleanup operations; separate SDK
cleanup writes its dirty value back. All 48 IRQ latches are 1/0/1. The linked
caller has one post-flush cached load, `lw a0,16(sp)`; the recorded address
`0x882f9688` conflicts with neither observed index.

Admission is bounded to Main kernel K0 Main RAM and the 64-byte, 128-set,
two-way profile. Other offsets within the addressed line and recency update
on a target hit are routine generalizations. Untouched initial invalid-line
bytes retain the runtime's existing storage initialization; their hardware
reset contents have not been measured. K1, user mode, Media Engine, live LL
reservations and other geometries remain outside this admission.

Raw 78,008-byte SHA-256:
`91d5d164c056add149dd2a81d861ce7c0e124fbf4ab9327302750490abc65002`.
The [lossless raw export](hardware-results/HW-CACHE-018-20260906.raw.json)
and [root review](hardware-results/HW-CACHE-018-20260906.review.json) preserve
the evidence. Normalized SHA-256:
`e2796aa35928df7864503f7af0e8d99731fe4dcff583e31b62be92866fa5d38d`.

Package: `F:/Projects/psprecomp/psp-probe-host/cache-create-dirty-20260906-01`.
Its `build_root.sh` reproduces the independent build; `source` and
`root-source` preserve exact source and artifacts. The accepted 5,614-byte PRX
SHA-256 is `2ca3dd778c9aeb35204e9cdb5337e1cf60282f965af42df8bf60b82c30a24758`.
`capture-01` retains load/unload, before/after module and memory logs, binary
capture and normalized output. UID `0x04064a5d` stopped and unloaded; module
and memory reports are byte-identical before and after, and PSPLink responds.
The existing USBHostFS served root was retained; old served files were
preserved in `allegrex-cache-20260906-03/served-history-order`.

Runtime admission is integrated in `03718ce`. Root independently reproduced
all 48 physical rows against `MachineMemory`, comparing every T/A/B word at
each observation phase and every X value. All 72 active regression tests pass.
The canonical producer advances to 8,767,567 instructions and stops at the
unimplemented CP0 register 24 read at `0x88600880`; the repeated report is
byte-identical. The [current command](BOOT_RECOVERY.md) binds both cache
profiles. No XMB frame has been produced.

## Isolated zero-tag I-cache selectors, 2026-09-06

Probe `470e1c8` completed 96 physical trials. Each trial warms two same-index
functions A/B, changes their backing instructions through K1, verifies both
still execute old instructions, then issues CACHE1, CACHE3, or their pair.
The matrix varies fill order, last touch, index `0x1400`/`0x1800`, operand
bit `0x2000` and repeat. Zero TagLo/TagHi and interrupt latch 1/0/1 are recorded.

| Sequence | A/B after the operation | Physical trials |
|---|---|---|
| CACHE1 | Both execute new instructions (32/32) | 32 |
| CACHE3 | Both execute old instructions (16/16) | 32 |
| CACHE1; CACHE3 | Both execute new instructions (32/32) | 32 |

Root independently reproduced the ELF, PRX, manifest and inspection hashes,
audited the actual linked caller and leaf, and checked every field of every
raw row. The instruction-level plumbing audit ran 384 modeled trials; these
models checked probe control flow and ownership, not PSP cache semantics.
Two GPT-5.5 high read-only reviews agree on the observations and limitations.

This capture does not distinguish indexed from global CACHE1 invalidation:
it lacks an off-index I-cache control. CACHE3's unchanged fetch results do not
prove a general no-op. An additive probe will observe an off-index stale
function and add full K0/K1 operands. No I-cache policy is admitted from this
record alone, and no firmware loop or PC is bypassed.

The first attempt stopped safely at its runtime geometry guard, before the
experimental leaf: the relocated leaf overlapped index `0x1000`. SDK setup
had run; no experimental CACHE1/CACHE3 observation was made. That capture is
preserved as a rejection. Moving the target to `0x1400` allowed the second
capture while retaining every guard. Both attempts stopped/unloaded cleanly,
and before/after module and memory reports were byte-identical.

Accepted raw size 13,720, SHA-256
`87cab9a6449ade8aa56111915acf8c75b40710d25cf366a29522d004635491fa`:
[lossless owned raw export](hardware-results/HW-ICACHE-001-20260906.raw.json),
[root review](hardware-results/HW-ICACHE-001-20260906.review.json).
Normalized SHA-256:
`68617394100564dd365ccbe551ebd630f80b718836c3d0cab7c61ed3ae792d41`.
Package `../psp-probe-host/icache-index-zero-20260906-01` retains
`source-capture02`, `root-source-capture02`, `build_root_capture02.sh`, and
`capture-02` with UID `0x04064a05` and lifecycle logs. Its PRX SHA-256 is
`53f0cbc715907ea34c0ffe8ee2af2f5eba5f2470fd83ce599083678170fc4777`.

The CPU's explicit register-24 read (`3fe638b`) and zero tag writes (`f9c9396`)
now reach CACHE1 at `0x886008b8` after 8,767,581 instructions. The
[canonical command](BOOT_RECOVERY.md) repeats its report byte for byte.
No kernel handoff or framebuffer exists yet.

## Off-index control and operand forms

The additive payload v2 completed 192 physical trials. It adds C at A+128,
warms and mutates it with A/B, verifies it is stale, and observes it first
after each experimental operation. C stays stale in every trial. This
distinguishes indexed CACHE1 effects from global I-cache invalidation in the
tested setup.

| Sequence and operand | C | A/B | Trials |
|---|---|---|---|
| CACHE1 or pair; bare low/high index or K0 A | Old | New/New | 96 |
| CACHE1 or pair; K1 A | Old | Old/Old | 32 |
| CACHE3 alone; all four operand forms | Old | Old/Old | 64 |

The CACHE3 result includes a full K0 target address: it does not support
naming this selector a hit-invalidate operation. Its exact zero-tag,
bare-index execution can retain the observed I-cache state under an explicit
profile. Nonzero tag writes, invalid-line inspection, tag/lock operations and
broader selector semantics remain unsupported. CACHE1 can invalidate both
valid ways at the selected index while preserving other indices and D-cache
state. The first runtime implementation is restricted to the reached aligned
bare operands; measured K0/K1 results are retained as evidence for later work.

Root reproduced the clean build and every artifact hash, independently
checked the actual linked caller and critical leaf, executed 768 modeled
plumbing trials, and unpacked all 41 words of each physical row. A second
GPT-5.5 high raw/source review agreed. The module unloaded successfully, and
pre/post module and memory logs are byte-identical; PSPLink remains responsive.

Raw size 31,768, SHA-256
`7b37fc73b985f958b0e02fc93f72115d030be8ff120ac1211291812a91e5af25`:
[lossless owned raw export](hardware-results/HW-ICACHE-002-20260906.raw.json),
[root review](hardware-results/HW-ICACHE-002-20260906.review.json).
Normalized SHA-256:
`a3d3797e2d52c47a0f8a2b5299b2cb0328b5a1048449f64722f95d251f567df7`.
The same package preserves `source-capture03`, `root-source-capture03`,
`build_root_capture03.sh`, and `capture-03` (UID `0x04064a19`). Its PRX SHA-256
is `fa78d3e7a59176329d964f33cad86e28066e14837aa5b5b8b441919bb529a891`.

The opt-in runtime policy now matches all 96 applicable bare-index rows in
root's independent MachineMemory replay (`build-recovery/icache-hardware-replay-root.cpp`).
The replay executes every generated instruction fetch and compares C/A/B warm,
stale, last-touch and post-operation results. Both selectors revoke host
dispatch/fetch authority; selector 1 invalidates both valid ways at the selected
index, while selector 3 preserves guest-visible cache state. All guards precede
effects. Focused tests also preserve a valid dirty D-cache line and reject
unqualified aliases, states and geometry without cache/backing mutation.

The real producer consequently reaches SysMem's `0xbc100040` read at
`0x8800a4dc` after 8,769,345 steps. Eight focused regression tests passed after
root's normal build, including all original rejection frontiers. The canonical
report repeats byte for byte; the command and hashes are in
[BOOT_RECOVERY.md](BOOT_RECOVERY.md). This advances firmware execution, but does
not establish reset-state inputs or complete kernel boot/XMB.

## LoadCore CACHE4 capture, 2026-09-07

Probe `psprecomp-cache4-index-v1` completed 64 physical trials for the reached
LoadCore selector4 loop shape. Each row warms A/B at the same I-cache index and
C at an off-index address with interrupts disabled, mutates backing code
through K1, verifies stale execution, zeroes TagLo/TagHi, and executes either
one or two literal `CACHE 4` instructions with bare aligned operands. The matrix covers
fill order A/B and B/A, optional last touch of A, offsets `0x1400` and `0x1800`,
the `+0x2000` index counterpart, and two repeats. Runtime admission landed in
`de049c9` as opt-in `psp-1000-hw-cache4-20260907`.

| Sequence | Touch | A/B after operation | C after operation | Trials |
|---|---|---|---|---|
| single CACHE4 | none | New/old | Old | 16 |
| single CACHE4 | A | Old/new | Old | 16 |
| double CACHE4 | none | New/new | Old | 16 |
| double CACHE4 | A | New/new | Old | 16 |

The bounded observation is that a single selector4 operation invalidates one
least-recent valid resident I-cache line in the selected set, while two
selector4 operations invalidate both resident A/B lines. The off-index C line
stays stale in all rows. This applies only to the captured Main/kernel,
zero-TagLo/TagHi, interrupt-disabled, Config `0x480`, bare-index setup. It does
not qualify nonzero tags, K0/K1 operands as a runtime admission, other cache
geometries, user/ME behavior, reset state, or unrelated I-cache operations.

Root independently forced a byte-identical rebuild, reviewed the linked leaf
`0x6e4..0x978` and caller, reproduced host tests, and manually decoded the
header, digests, all 64 rows, coordinates, aliases, layout, flags
`0x1fd`/`0x1fe`, interrupt latch `1/0/1`, stale controls and tail. A second
GPT-5.5 high review independently checked the frozen source. UID `0x04064a69`
unloaded with status zero; pre/post module and memory logs are byte-identical,
and PSPLink responds.

Raw size 10,776, SHA-256
`e749f102a372b06df2075b5c11c9b8b3197445bc5ed69f45c8677eb8a46eccc4`:
[lossless owned raw export](hardware-results/HW-ICACHE-CACHE4-001-20260907.raw.json),
[root review](hardware-results/HW-ICACHE-CACHE4-001-20260907.review.json).
Normalized SHA-256:
`33c916b98f6ac7f72e96ad40007648732abbc1feda12e8d3ab7647317f868044`.
Package `../psp-probe-host/cache4-index-20260907-01` retains `source`,
`root-source` and `capture-01`. Its PRX SHA-256 is
`f291f8c6a137b2256bee651086fe20b8ae0aa104b1222b234a7f4de25aaff650`.

The runtime invalidates only the oldest valid resident, preserves tag/data/age
and all D-cache/backing state, and revokes instruction dispatch authority.
It requires Main/kernel, no LL reservation, interrupts explicitly disabled,
valid zero TagLo/TagHi, Config I-span `0x4000`, 64-byte lines, 128 sets, two ways,
and bare aligned operands `0x0000..0x3fc0`. Empty sets have no line effect.
Other conditions remain rejected. Optional profile/checkpoint/report fields
leave the profile-absent behavior intact.

Root reproduced all 64 raw hardware rows against the runtime, including
warm/stale/touch and off-index controls, reviewed the implementation and its
rejection tests, then passed the full build and 78 active CTests. The real
firmware now passes this loop and reaches CP0 Count at `0x8801d8cc` after
12,794,644 instructions. See [the canonical command](BOOT_RECOVERY.md).
