# Native contract and Nakagawa reassessment

Reviewed 2026-10-22 under `beads-tud.30.11`. This records findings and candidate
dispositions; [PLAN.md](../PLAN.md) remains the sole execution plan. This review
does not pass a runtime, subsystem-comparison or product gate.

## Decision and Xbox precedent

The owner permits HLE/native implementations of any bounded routine family or
subsystem, including many-to-one replacements of original guest work, provided a
functioning LLE counterpart remains available and the observable contract is
compared. Permissive licensing is preferred when capability and integration
cost are comparable. GPL is acceptable for useful reuse with its obligations.

The local XboxLLE material was read directly:

- `F:/Projects/recomp-template/HLE.md`, especially sections 1-4: build-selected
  implementations, internal freedom and a working bounded reference; no live
  switching, instruction-history equality or cross-build snapshot obligation.
- `F:/Projects/xboxlle/xboxlle/PRINCIPLES.md`, sections 0-2 and 8-9: harvest
  substantial proven implementations; own integration and observable contracts;
  shared code can share bugs, and hardware resolves concrete uncertainties.
- `F:/Projects/xboxlle/xboxlle/docs/GOAL-AOT-DASHBOARD.md`, acceptance and
  interchangeable-subsystem sections: dashboard completion does not gate Blinx;
  compare logical effects and measure actual content cadence.
- `F:/Projects/xboxlle/xboxlle/pilots/native-title/README.md`, experimental
  scheduler: `tools/native_scheduler_reference.py` executes unmodified,
  hash-bound original-kernel instructions for priority/FIFO/readiness cases.
  Phobos informed the native scheduler, while donor timeout escapes were
  excluded. Actual-title checks separately exposed remaining cadence limits.
- `F:/Projects/xboxlle/xboxlle/docs/BLINX-BURNDOWN.md`: bounded LLE register/
  memory tests and original emitters informed graphics fixes; real callback
  sequences, writes, pixels and gameplay intervals tested the consumer.

The transferable method is: identify the reached boundary, execute a bounded
original/reference case, adapt an existing implementation, compare the caller's
outcomes, then reproduce the actual consumer and measure its benefit. Full
firmware completion and a new emulator implementation are not prerequisites.

## Pinned upstream review

[Nakagawa Recomp](https://github.com/Jstar269/nakagawa-recomp/tree/42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e)
was pinned to `42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e`, committed
2026-10-22T17:37:29Z. Thirteen selected source/document files were downloaded
and hashed, totaling 2,954,484 bytes. Raw files, GitHub commit/tree metadata and
`upstream-files.json` are private at
`G:/Temp/Codex/psprecomp/nakagawa-reassessment-20261022/`.
Both drives were healthy; sampled disk queue lengths were F: 1 / G: 0, with
about 478 GB / 8.95 TB free respectively. This is a placement observation, not
a sustained disk benchmark. TEMP/TMP and Python cache output used G:.

No upstream code was copied into production and no Nakagawa build or game run
was performed. Its compatibility/performance claims remain upstream reports.

| Candidate | Source finding | Disposition for PSPRecomp |
|---|---|---|
| SysMem allocator | `src/rt/hle.c:2792-2857` explicitly routes High as Low, ignores aligned-placement alignment, ignores partition and substitutes 16 for size zero; invalid-free result is a generic error | Useful comparison and negative cases. Do not replace the current allocator with this body unchanged |
| Scheduler and object services | `src/rt/hle_thread_selftest.c` links real handlers/scheduler; compatibility and HLE inventory describe supported waits, wakeups and partial/error limitations | Review and reproduce the reached synchronization family against real-firmware outcomes; adapt a complete family if its integration cost is lower |
| PRX loader and runtime placement | `src/rt/prx_loader.c` and fidelity architecture describe real image relocation, import/export binding and guest lifecycle; lifecycle/stack placement limitations remain recorded | Candidate for a bounded sectionless PAF/common-util/VSH experiment, using existing PSPRecomp parsing where it already works |
| CPU/AOT/interpreter | `src/rt/cpu_lle.c:179-191` still leaves interrupt polling without delivery; synthetic vector/INTC defaults are explicitly identified | Additional implementation/corroboration candidate, not an independently qualified PSP firmware floor |
| Fixtures and evidence inventory | `docs/HLE_AND_WORKAROUND_INVENTORY.md` reports 539 registrations including four fake-success and 45 controlled-unsupported registrations; independence model says some verification needs external traces | Reuse bounded test ideas or compatibly licensed fixtures; inspect reached handler bodies. Registration counts and declarations are not conformance |
| GE/media/player | Working public demos and commercial-title progress are reported; renderer/media surfaces retain documented gaps | Compare a reached deficiency or measured bottleneck before replacement. Preserve the current GoW menu/movie/Attica route |

Pinned sources:
[allocator](https://github.com/Jstar269/nakagawa-recomp/blob/42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e/src/rt/hle.c#L2792),
[CPU helper](https://github.com/Jstar269/nakagawa-recomp/blob/42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e/src/rt/cpu_lle.c#L179),
[loader](https://github.com/Jstar269/nakagawa-recomp/blob/42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e/src/rt/prx_loader.c),
[compatibility](https://github.com/Jstar269/nakagawa-recomp/blob/42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e/docs/COMPATIBILITY.md),
[inventory](https://github.com/Jstar269/nakagawa-recomp/blob/42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e/docs/HLE_AND_WORKAROUND_INVENTORY.md),
[independence](https://github.com/Jstar269/nakagawa-recomp/blob/42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e/docs/provenance/INDEPENDENCE_MODEL.md).

## What establishes interchangeability

The comparison starts from equivalent legal caller state and the same request
sequence. It checks returns, output memory, valid address relationships,
ownership/lifetime, errors, callbacks, completion/wakeup order and meaningful
guest time at specified observation points. A sequence of LLE polls, register
writes and instructions may become one native operation. An intermediate
observation available to another thread/device must still have compatible
effects; batching cannot erase an observable callback or prematurely free a
buffer. Private metadata and instruction counts need not match.

UIDs may be consistently renamed where their representation is opaque. Address
normalization must preserve required placement, alignment, aliasing, overlap
and pointer arithmetic; it must not hide incorrect allocation behavior. Compare
free-space changes against each equivalent heap's baseline, with reservations
and allocator metadata explicitly accounted for. Error codes and unchanged
output bytes on rejected calls are compared without masking a disagreement.
Numerical/presentation/time tolerances are explicit per case. Persistent game
save correctness is separate from disposable, build-specific snapshots.

The first native target is the GoW pilot's actual registered `Kernel` methods
in the frozen donor's `PSPRecomp/profiles/web/host/kernel.cpp` (registrations at
288-292; allocation/accounting implementations begin at 1461). The retained
generated archive links `host:kernel.cpp.o` under the frozen link-input receipt.
The standalone `NativeServices` tests do not qualify this live allocator.
One process keeps one authoritative memory/allocator/UID/scheduler domain.

The existing [qualified external firmware reference](JPCSP_ORACLE.md) is the
first execution candidate. It has real firmware/XMB execution evidence, but its
observer identifies twelve HLE helper trampolines and native replacements.
The new case must therefore show the selected SysMem calls executing original
firmware and record substitutions affecting that case. An ordinary HLE call in
an emulator, source-derived expected values, or shared codec output does not
establish the required LLE counterpart. If this coverage is missing, implement
only the bounded reference driver/entry and dependencies actually required;
retain the gap until it runs. Existing full-boot evidence alone cannot pass it.

## Reuse and delivery decisions

Keep the working permissive donor route while comparing targeted candidates.
Adopt a larger GPL subsystem when its demonstrated behavior and integration
benefit justify it; a full fork is eligible if a scoped experiment establishes
that it solves more than it regresses. No rewrite is required for originality.
No whole-runtime change has been selected by this source review.

The upstream [notice](https://github.com/Jstar269/nakagawa-recomp/blob/42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e/NOTICE.md)
declares GPL-3.0-or-later overall, with inherited GPL-2.0-or-later, LGPL and
other per-file terms, and some GPL-3.0-only crypto/container imports. Preserve
the exact adopted component's revision, terms, notices and modifications.
Distribution requires compatible combined terms and corresponding-source/build
materials for that artifact; this review does not automatically relicense every
existing component or declare a release compliant. Firmware, keys and game
inputs remain private and excluded.

The next executable deliverable remains one allocation/lifetime comparison
command, matched receipts and a detected injected mismatch under
`beads-tud.30.11`. Scheduler/synchronization, media, combat/save/reload and VSH
consume the resulting contracts in the order recorded in PLAN. No comparison
case, game result or strict gate has advanced from this documentation review.
