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
