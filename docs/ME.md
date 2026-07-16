# Media Engine contract

The Media Engine is a second Allegrex-class CPU, not a duplicate main-core
instance. It shares decoder infrastructure, emitter structure, interpreter
semantics, and scheduler API while selecting a distinct profile.

The ME profile includes COP1, VME registers, ME-specific operations, exception
vectors, reset/boot/halt behavior, interrupt state, local 2 MiB eDRAM, its own
memory view, and independent I/D caches. It excludes the main CPU's VFPU. The
firmware image copied by the main CPU is runtime-materialized code and enters
the standard visibility, capture, dispatch, and shard pipeline.

Main/ME communication is ordered by the common scheduler. Shared RAM does not
become coherent at a mailbox action: the required writeback/invalidate sequence
still determines visibility. Mailbox, shared-memory, interrupt, and observed
I/O transitions enter the always-on handoff ring and force a scheduler
resynchronization boundary.

ME timing gaps are settled by hardware traces when existing corpora and
independent emulators disagree. Sparse documentation never justifies cloning
main-core behavior without evidence.

The user's PSP-1000 can later settle reset, local-memory, cache, mailbox,
interrupt, and timing questions. `HARDWARE_ORACLE.md` records them as
`HW-ME-001`, `HW-ME-002`, and `HW-ME-003`, plus
their blocker thresholds. Until then the distinct profile, scheduler seams,
firmware discovery, and fail-closed memory/device boundaries continue without
inventing Main-core equivalence.
