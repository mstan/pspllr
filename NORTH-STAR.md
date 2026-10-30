# PSPLLR north star: bounded reference, substantial reuse, useful delivery

Owner correction, October30,2026. Read this before resuming PSPLLR.
[PLAN.md](PLAN.md#next-execution) is the sole execution queue. This file records
the architectural direction and the failure mode that must not recur.

## The bottleneck we created

We turned a maintained LLE correctness floor into a requirement to complete our
own firmware/kernel bootstrap before advancing an owned XMB or closing any useful
service contract. Serial pre-kernel opcode/cache repairs and their review receipts
advanced a research frontier while the ten broad product families stayed open.
The owner explicitly rejected that dependency chain after days at zero families.
Those repairs remain evidence; they are not the product critical path by default.

## The XboxLLR method to follow

1. Establish enough runnable LLE scaffolding for a named caller contract. Reuse
   the original firmware cases and reference packages we already have.
2. Admit pinned external references for their demonstrated scope. XboxLLR uses
   xemu and bounded original-kernel execution; it permits external evidence while
   the in-tree reference catches up. PSP already has qualified Jpcsp boot and
   original-firmware service cases. Inspect substitutions and shared ancestry.
3. Borrow/adopt complete useful implementations through PSPLLR-owned integration.
   Prefer an established machine/service foundation over rediscovering its device
   behavior one unsupported operation at a time. Preserve licenses and limits.
4. Compare observable inputs, results, memory, ownership, errors, callbacks,
   completion/order and relevant guest time. Exercise the actual native consumer
   promptly. Expand LLE when a concrete mismatch requires it.
5. Complete and maintain the required build-selected LLE counterparts alongside
   native/HLE delivery. External comparison alone is not our final LLE build;
   native success alone is not LLE/HLE qualification. Missing required processing
   remains a named gap, without turning unrelated boot perfection into a gate.

The current XboxLLR precedent is the architecture worktree at c80cbbc3bdb4222f146b0daf972b909f7411636d,
especially NORTH-STAR, PRINCIPLES, the Blinx qualification closure and bounded
original-kernel scheduler/file cases. It separates runnable scaffolds, independent
evidence, actual consumer execution and final family closure. It does not waive
the functioning LLE floor. The retained source audit is recorded in
[the route-reset receipt](docs/reference-results/PSPLLR-XBOX-METHOD-RESET-20261030.json).

## Requirements that stay in force

PSPLLR owns the runtime domain, execution policy and presentation. Native AOT and
native HLE are the intended normal path. Preserve the accepted MMX route's
99.839769% AOT /0.160231% interpreted residual, with JIT/IR disabled. Maintained
LLE implementations are selected at build time; no live switching or duplicate
production execution is required. Substantial licensed PPSSPP reuse is acceptable.
One authoritative memory/UID/kernel/scheduler domain exists in each run.

PPSSPP's HLE/interpreter/software renderer is not automatically an LLE reference.
Jpcsp's boot does not qualify every substituted service. Shared implementation
agreement is not independent proof. No fabricated success, identity, readiness,
device completion or captured-frame substitution. Hardware uncertainty is scoped
to the behavior it affects; no universal new hardware probe is introduced.

## Execution discipline

Work useful bounded XMB slices first, then Maverick Hunter X slices, serially.
Get the working adopted XMB foundation behind the owned entry and compare reached
contracts using admitted reference packages. Do not require an independently
written complete PSP firmware boot before this work. Keep full strict boot as
separate accuracy research unless a named consumer contract demonstrably needs it.

Before another strict-frontier repair, state which required consumer observation
it unlocks and why an existing qualified external/adopted counterpart cannot
provide that bounded floor. If it cannot answer that, it is not the next item.
Reassess the foundation instead of automatically queueing the next opcode.

Review one coherent consumer/contract change, reuse unchanged evidence and retain
meaningful rejection controls. Preserve the owner's serial validation/PR/remote
verification workflow; do not manufacture tiny opcode-sized product milestones.
Report native functionality, runnable reference coverage, paired agreement and
consumer/performance acceptance separately. The provisional ten-family inventory
is not an effort percentage and must not erase already passed bounded contracts.

Preserve parked work, saves, builds and owner sessions. No unsolicited visible
launches, desktop control, hardware probes, merges or strategy-branch pushes.
