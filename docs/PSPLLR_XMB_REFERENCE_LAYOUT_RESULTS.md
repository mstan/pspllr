# Maintained XMB reference: Init-compatible module staging

October29,2026; Q1/F01 `beads-tud.30.17.7`.
[PLAN](../PLAN.md#next-execution) is the sole execution queue.
[Structured evidence](reference-results/PSPLLR-XMB-REFERENCE-LAYOUT-20261029.json).

The retained30-million-instruction stop was an invalid RAM-clearing range.
The last128 trace rows contain100 consecutive accepted zero stores, with
20 instruction words matching original SysMem `sceKernelMemset32`. Its saved
start is0x889b85b0, end0x88800000 and current cursor0x89e6ec00. The reconstructed
32-bit size is0xffe47a50. The cursor advances, but a larger watchdog cannot
make that range a legal contiguous RAM request.

## Original caller and corrected layout

The saved start equals the end of the61 packed original module wrappers.
Original6.61 Init selects cleanup around those buffers when the low byte of
`unknown24` is zero and the first buffer is below0x89000000. That path clears
from the maximum buffer end to0x88800000. The previous producer staged buffers
at0x88800000 and packed beyond that limit, producing the wrapped length.

The owned wrapped Init input decrypts to GZIP, then expands to the exact
12,194-byte original Init SHA256
`50e6f5ed11234ae3ea1e25ea00dd45ddc1b0a9bf5ced848cb66a66cf90bb83fe`.
Its actual LBU/LUI/ORI/SLTU/branch and cleanup operands establish the low-byte
test,0x88ffffff comparison and0x88800000 cleanup end. uOFW Init supports the
control-flow interpretation, but its older header uses0x88900000. The original
6.61 bytes select **0x89000000**; the earlier header-based draft was corrected
before any firmware replay. No hardware measurement is claimed.

The producer now defaults to0x89000000, selecting Init's existing alternate
cleanup path over[0x88600000,0x88800000). All packed buffers lie outside it and
inside mapped01g RAM. A new input guard rejects wrapping/out-of-RAM packing,
lower-buffer layouts that cannot fit Init's bounded cleanup, and alternate
layouts overlapping its unconditional cleanup. It uses the original low-byte
test for `unknown24`. Firmware instructions, CPU semantics, mapped RAM and
runtime rejection guards are unchanged. This correctness correction is the
normal producer default; there is no player option or silent success path.

## Actual verification and next reached boundary

The registered layout tests pass all seven new methods. They exercise actual
descriptor packing and preserved fixture bytes, the old wrapped range, lower
and upper boundaries, the low-byte field, erased-buffer/out-of-RAM rejection
and the constructor's rejection of the previous default. The existing complete
legacy derivation fixture remains skipped because its locked raw-producer tree
is unavailable. Full raw-producer regeneration remains unqualified.

For the actual reference run, a checked adapter rebinds the retained canonical
handoff:61 image addresses and their61 matching descriptor buffer-pointer words
move by0x00800000. All other records are byte-identical; all62 original input
paths, sizes and hashes match. No module bytes are rewritten. This typed input
adaptation is explicit and is not described as legacy producer regeneration.

The unchanged runtime SHA256
`1b26d260070e6dac8c77c106dfeee425088d6470a3b0d6d42650f8a6d4e8144d`
runs two fresh, muted, capacity-reserved30-million-instruction bounds. Both
reports match SHA256
`19af4a3fac61e9076d5ce26479369b219b50fdc5f9482dd10801374c612dbd34`.
They stop at23,223,222instructions/23,931,080cycles, PC0x8802f8d8,
word0x40826800: `mtc0_cause` is recognized but lacks executable semantics.
The attempted Cause value is0x80000200; the observed Cause is0x80000000 and
Status0x8600. This is the next actual unsupported boundary. The smaller retired
count reflects removal of the runaway clear; no performance win is inferred.

The private asset checker initially expected the decoder to decompress GZIP
automatically. Two new test fixtures also omitted required existing module-class
bits. The original checks/failures are retained and reproducible; correction
decompresses the existing output and supplies legal fixture flags. Production
class validation is unchanged. Successful decode/configuration is reused;
only the affected tests rerun before the two actual firmware runs.

Independent review and root reproduction pass. The exact frozen-index and
same-reviewer remote PR gates remain pending. There is no usable-kernel, owned-XMB-frame, family, HLE/LLE agreement
or product performance pass. MMX and optimization remain held. Preserve all
parked work, candidate52, source caches, donor XMB/GoW, saves/settings and owner
sessions. Private inputs, reports, source originals, tests and capacity receipts
remain under `mmx-native-20261028/xmb-reference-frontier-04`. No visible launch,
desktop/device control, new hardware probe or merge occurred.


## Independent original-code review

Eight deliberate cases execute the actual6.61 Init words on the unchanged
reference runtime with explicit synthetic caller state. They distinguish the
old pool, older-header cutoff, value just below the true cutoff, true cutoff,
high-only field bits and nonzero low-byte combinations. Actual fetched words,
branch-likely delay behavior and alternate cleanup arguments match. Each stops
before cleanup calls/scanning; this is bounded caller evidence, not complete
Init or kernel qualification.

The reviewer also verifies the122-record input delta, all62 original identities,
retained trace/report evidence, unchanged class guard/packer, seven registered
methods, explicit legacy skip and9parked/4held/35cache identities. Root executes
the same complete entry under a fresh capacity reservation. Its entire
deterministic result and stages are byte-identical to the reviewer's. All three
original root fixture failures plus the reviewer's initial CRLF/schema rejection
are retained and reproduced. No production finding, hidden source change, full
canonical rerun, hardware probe or additional qualification claim results.
