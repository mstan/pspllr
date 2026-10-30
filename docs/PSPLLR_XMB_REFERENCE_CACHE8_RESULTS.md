# Maintained XMB reference: CACHE8 with interrupts enabled

October29,2026; Q1/F01 `beads-tud.30.17.7`.
[PLAN](../PLAN.md#next-execution) is the sole execution queue.
[Structured evidence](reference-results/PSPLLR-XMB-REFERENCE-CACHE8-20261029.json).

The interpreter-first original-firmware route passes the reached CACHE8
rejection and reaches its30-million-instruction budget. This is a bounded
reference repair. Independent validation and root reproduction pass; the exact
remote PR gate remains pending. It establishes no
usable kernel, PSPLLR-owned XMB frame, completed family, HLE/LLE agreement or
native performance pass. MMX and optimization remain held.

## Caller contract and evidence limits

The retained route stopped atPC `0x88000f60`, word `0xbc88ffc0`, operand
`0x88067ac0`, with a valid enabled interrupt latch and Status.IE set. Config
is0x480, TagLo/TagHi are zero and no exception is pending. The former measured
CACHE8 profiles deliberately require disabled interrupts.

Pinned uOFW SysMem `start.S:1190-1218` implements the short instruction-cache
range path using CACHE8 without disabling interrupts. Its long indexed path
explicitly saves/disables the latch at1221-1223. That source supports the
enabled caller as a functional inference. The retained aligned/unaligned
CACHE8 hardware captures establish matching-line invalidation, cold-miss
no-fill, peer-line preservation and dirty-data preservation **with interrupts
disabled**. They are not physical enabled-CACHE8 measurements. The separate
measured MTIC/Status.IE model supplies the latch/Status relationship; it does
not establish CACHE8 interrupt delivery or timing. No new hardware probe ran.

The new explicit `psp-1000-src-cache8-enabled-latch-20261029` reference model
admits this caller while retaining Main/kernel, no-live-LL, Config0x480, zero
tags, pinned geometry, measured offsets0/0x28/0x3c, full-line K0 Main-RAM mapping
and protection checks. It requires the measured MTIC/Status.IE profile and
agreement between the valid latch and Status.IE. The operation neither changes
CPU interrupt state nor acknowledges an interrupt. Cache effects use the
existing containing-line implementation. Both old profiles keep their disabled
latch rejection. This reference model selection does not change product HLE
defaults or introduce live switching.

Enabled CACHE8 effects remain source inferred. Pending interrupt delivery,
exact timing, other offsets and the guest6.61 hardware correspondence remain
unqualified. A caller admitted by this model is not a newly measured hardware
case. The original measured profiles remain available without this inference.

## Actual verification

Fresh MinGW Release runtime SHA256
`1b26d260070e6dac8c77c106dfeee425088d6470a3b0d6d42650f8a6d4e8144d` builds. Registered memory/KIRK suites pass. CLI65methods pass64,
with one unchanged missing legacy producer fixture skip. New checks cover
enabled hit/miss behavior, three supported offsets, same-index/off-index peers,
dirty-D/backing and CPU/IRQ-state preservation, caller/address rejections,
disabled behavior and distinct old/new policy identity. A guest self-modifying
code case changes the observed result from16 to32 after CACHE8 while keeping
interrupts enabled; old profiles reject that caller. Missing MTIC profile rejects.

The real Python launcher emits the selected identity/evidence and rejects the
missing prerequisite without changing existing output. Only legacy producer
preparation is explicitly stubbed; PowerShell guard/forwarding checks are static.
Full raw firmware producer regeneration remains unqualified.

All62 canonical image identities match. Only the CACHE8 profile value changes
between manifests. The actual old-profile run retains the previous byte-exact
report `f1826cc00ae2270eb6c663ab06dd6fc0ab6f53f14e0d9f7b8f6da623b9f1f904`.
Two new-profile reports are byte-identical at `c594de7c1d3560e85689da3c2c5b7d34a3798c2c6687727a7d2977ef1329b852`, reaching
30,000,000instructions/31,385,936cycles and stopping at the instruction budget,
PC `0x880088e8`, without a first failure. `boot_complete` remains false. No
new rejection frontier is inferred from a budget stop.

The initial verification runner expected rejection/exit2 and consequently
failed on the actual budget/exit3. Its argv, stdout/stderr, actual child exit
and report are retained. Corrected postprocessing reproduces that assertion,
retains the already passing suites/first replay, verifies the old report, and
runs only the second fresh30-million-instruction repeat. Production source and
binary are unchanged by this runner correction.

Nine parked WIP files, four held candidate52 tools and all35 donor-cache sources
match their checkpoints. The remote strategy branch stays atb18b39a5. Donor XMB,
GoW, builds, saves/settings and unopened owner preview remain preserved. Work
is serial, CPU-only and capacity reserved, without visible launch or device use.

## Reproduction and remaining gate

Use [PR12's retained canonical inputs](PSPLLR_XMB_REFERENCE_CACHE_RESULTS.md),
changing only:

```text
cache8_profile "psp-1000-src-cache8-enabled-latch-20261029"
```

Retain its measured MTIC/Status.IE and all other CPU/device/input records. Run
`psp-runtime --handoff <handoff> --output-dir <fresh-private-output> --budget
30000000`. Expected bounded termination is instruction-budget/exit3. Jobs,
source/binary identities, raw reports and retained runner failure are under
`mmx-native-20261028/xmb-reference-cache8-03`. The same-reviewer exact remote PR gate and root reproduction remain
required before the reviewer directs ONE next PLAN item. Q1/F01 stays open.


## Independent review and root reproduction

The independent validator passes11 focused production-library cases, the three
new CLI methods, all8 source/19 retained artifact/62image identities, manifest
delta, preserved work and raw report checks. Its cases add success revocation
of compiled dispatch/fetch authority, mismatch/invalid-latch/config/tag/geometry
guards, unsupported selector and full-line protection rejection. Rejections
preserve cache/CPU state and previously granted access; successful invalidation
revokes stale access. Root runs the single complete validation entry under the
same declared capacity budget, reproducing every control and byte-identical
deterministic receipt, fixture output and original failure readbacks.

Two initial reviewer fixtures assumed that snapshots could be taken during
active dispatch and that accepting a fetch ticket left dispatch authority
available. Both original fixtures and their actual failures are retained and
reproduced; corrected fixtures respect quiescent observation and atomic token
consumption. Together with the retained root budget-exit assertion, these are
three harness failures, with no production defect or hidden source change.
The first root capacity request declined before launch; the unchanged job and
budget then ran successfully. Actual owned12-path staged stubs/purity and diff
checks pass. Exact frozen-index review and same-reviewer remote PR/root gate
remain required; no next PLAN item is authorized by this initial pass.
