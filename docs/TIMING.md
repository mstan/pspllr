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
The current instruction-cost source charges one cycle for every executable row
in the bound slice documented by `EXECUTION_MODEL.md`; it is deterministic
scaffolding, not a PSP performance or device
timing claim. Shared-memory handoffs, backward-branch yields, device deadlines,
clock changes, and the complete cross-CPU resynchronization policy above remain
open.

Count/Compare, CPU-clock, device, display, and ME timing questions are queued
as `HW-TIME-001`, `HW-INTC-001`, `HW-ME-003`, `HW-DMA-001`,
`HW-DISPLAY-001`, `HW-AUDIO-001`, and `HW-SCHED-001` in
`HARDWARE_ORACLE.md`. Logical deterministic deadlines remain scaffolding and
must not be relabeled PSP timing while the hardware is being prepared.
