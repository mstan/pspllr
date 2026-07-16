# Debugging execution contract

This is the required loop for behavioral investigations. During the early
foundation, structured test artifacts are the inspection surface. Once the TCP
server exists, runtime inspection goes through the commands documented in
`TCP.md`.

## Before investigating

1. Record the executable, source revision, generated-tree identity, machine
   profile digest, firmware/game digest, CPU profile, and configuration.
2. Check `dispatch_misses.log` and `last_run_report.json`. An unexplained miss
   is handled before a later symptom.
3. Validate the first output of each instrument against a known case or second
   source.
4. State the target behavior and which oracle is authoritative for it.
5. Establish a shared architectural checkpoint. Frame numbers are not a valid
   cross-engine or cross-CPU synchronization guarantee.

## Find the first divergence

1. Query comparable structured state from native and oracle processes.
2. Compare named fields and defined memory ranges; use strong dirty-memory
   hashes only as locators, then inspect actual bytes.
3. Walk historical rings backward to the first unequal observation.
4. Decide whether the value is **wrong** or the behavior is **missing**.
5. For a wrong value, trace the first writer, including PC, call/edge path,
   agent, cached or uncached view, cache line state, writeback/invalidate
   sequence, and visibility epoch.
6. For missing behavior, census the producing control-flow path: discovery,
   dispatch candidates, scheduled event, IRQ, module binding, callback, or
   cross-CPU handoff. There is no bad writer when the producer never ran.
7. Classify the root cause and change its owning subsystem. Never patch
   generated C or inject final state into the consumer.

## PSP state comparison order

At a CPU checkpoint compare:

- PC, next PC, delay-slot state, 32 GPRs, HI/LO, and LL/SC reservation;
- COP0 Status, Cause, EPC, ErrorEPC, EBase, privilege, interrupt, and syscall
  state;
- COP1 registers and FCSR, including rounding and exception state;
- main-only VFPU registers, control registers, and prefix state, or ME VME
  state as appropriate;
- pending exception, retired cycles, next event deadline, and scheduler owner;
- relevant I/D cache tags, valid/dirty state, line bytes, physical generation,
  and instruction-visibility epoch;
- dirty memory ranges and device-visible buffers.

At a system checkpoint compare ordered IRQ, DMA/KIRK, module, cache-operation,
MMIO, GE, and main/ME handoff records before comparing later framebuffer or
audio output.

## Cache divergence decision tree

- CPU and device disagree before writeback: this may be correct. Verify the
  dirty line and physical bytes.
- CPU remains stale after a device write: this may be correct. Verify whether
  the CPU still owns a valid cached line and whether invalidate occurred.
- I-fetch sees old code after a D-side write: verify D writeback and I
  invalidate as separate ordered operations.
- Main and ME disagree: inspect both cache instances and the scheduler boundary;
  never force coherence.
- Strict and optimized models disagree: the optimized path loses authority.
  Minimize the trace, record the first observation, and either correct it or
  deoptimize before that observation.

## Exception and delay-slot divergence

Record the faulting instruction, branch instruction, branch outcome, delay-slot
execution/annulment, EPC, Cause.BD, Status.EXL, vector selection, and retired
cycle ownership. Compare at the instruction boundary preceding exception entry.
Do not infer exception state from the eventual handler symptom.

## Dual-CPU divergence

Do not pause and alternate CPU steps. Let both CPUs run under the one scheduler,
then query the always-on handoff, cache, IRQ, and event rings. Align on the last
shared boundary observed by both agents: mailbox/FIFO action, shared-memory
handoff, cache maintenance, interrupt transition, or mutually visible I/O.

## Required finding record

Every accepted diagnosis states:

1. target behavior;
2. native and oracle identities;
3. architectural sync point;
4. expected and actual structured state;
5. first divergent sequence/cycle/instruction;
6. writer or missing producer with provenance;
7. root-cause classification;
8. class-level correction and sibling audit;
9. deterministic re-test and the relevant `PLAN.md` gate.

When existing evidence cannot decide the target behavior, the finding also
records the stable `docs/HARDWARE_ORACLE.md` ID and state. A live capture is
accepted only after the queue's identity, handshake, and review requirements.

If the TCP surface cannot provide one of these fields, extend and validate the
surface before continuing. If visible state is involved, capture the screenshot
through TCP and inspect its pixels before describing it.
