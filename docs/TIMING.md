# Timing and scheduler contract

One monotonic guest-cycle ruler orders both CPUs and all devices. Interpreter
and compiled code charge the same per-instruction cost source, including
delay-slot ownership. Host wall time and compiler-worker completion do not
choose guest-visible ordering.

Devices publish event deadlines for timers, DMA, KIRK, GE list progress,
display scanout, audio, and interrupts. Timer values derive from the shared
cycle state. CPU clock changes are machine state. Display pacing derives from
the display device rather than a host instruction counter.

Main and ME execute cooperatively under one scheduler. A shared-memory
handoff, mailbox/interrupt crossing, cache-maintenance operation, or mutually
observed I/O is a resynchronization boundary. Backward branches provide bounded
preemption opportunities. Neither CPU free-runs past a boundary, and frame
numbers never synchronize the two.

Runtime native shards enter service only at deterministic dispatch boundaries.
Two runs with different host compile latency therefore expose identical guest
promotion sequence and timing. Always-on scheduler and handoff rings carry the
cycle ruler used for comparisons.

## Current implementation boundary

The initial cooperative scheduler keeps independent retired timelines for
Main and ME and chooses the least-advanced runnable core, with Main winning
ties. Scheduled events are ordered by deadline and insertion sequence,
delivered at instruction boundaries, and may wake halted cores. A causal
horizon rejects events scheduled before any already-retired CPU timeline, and
event delivery requires a semantic hook so it cannot silently disappear.
An optional pre-instruction boundary can stop a selected core before effects;
the bare-metal PRX harness uses it to halt on unresolved import stubs.
The default instruction-cost source charges one cycle per executable row.
The opt-in interpreter profile `psp-1000-main-active-count-functional-v1`
charges a retired, taken backward Main BNE three cycles and all other rows
one. This reproduces the captured Count/NOP spacing and busy-loop `5*N+1`
delta; assigning those costs to other firmware execution is an explicit
functional extrapolation, not a complete PSP timing or performance claim.

CP0 Count has a separate Main active-cycle accumulator. Main CPU work advances
it across guest thread switches; elapsed event/idle catch-up and ME work do
not. [Physical Count/activity captures](CP0_COUNT_RESULTS.md) support this
separation at the queried 222/111 MHz CPU/bus setting. They do not establish
exact HALT gating, arbitrary instruction costs, or clock-change behavior.
The scheduler still uses the common elapsed guest-cycle ruler for ordering;
Count is projected from the explicit active domain, never host wall time.

Admission requires a named profile, explicit 32-bit seed, and seed provenance.
Epoch zero denotes the supplied handoff input, not a measured reset. Clock
profile, timing profile and active-cycle progress remain bound across resumed
runs; omitted/replaced bindings and rollbacks reject before CPU effects.
Checkpoint comparison includes active state and the Count clock profile.
Count-bound compiled dispatch rejects until compiled accounting is qualified.

Shared-memory handoffs, backward-branch yields, device deadlines, clock changes,
and the complete cross-CPU resynchronization policy above remain open.

Count/Compare, CPU-clock, device, display, and ME timing questions are queued
as `HW-TIME-001`, `HW-INTC-001`, `HW-ME-003`, `HW-DMA-001`,
`HW-DISPLAY-001`, `HW-AUDIO-001`, and `HW-SCHED-001` in
`HARDWARE_ORACLE.md`. Logical deterministic deadlines remain scaffolding and
must not be relabeled PSP timing while the hardware is being prepared.
