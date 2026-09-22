# PSPRecomp: authoritative execution plan

Updated 2026-09-21. **This is the sole execution plan and burndown.** Central
Beads mirrors this queue under `beads-tud`; `beads-fv2s` owns first-frame acceptance.
Evidence documents and historical journals do not define competing priorities.

## Goal and demonstrated position

Render the first real, repeatable XMB frame through the interpreter-first LLE
runtime. One documented command must display a recognizable guest-rendered menu
and save its framebuffer plus an input-identified report. Three canonical
repetitions must reproduce the defined firmware/frame checkpoint.
**PSPRecomp has no XMB frame yet.** Steps 1-5 are complete; Step 6 is 5/5.
The external reference has three qualified XMB boots and the same 59 ordered
observed module entries; that is reference evidence, not PSPRecomp completion.

**Group B now executes the first KIRK IRQ-24 handler and returns through guest
`eret`.** The interrupt enters at `0x88021440` with Status `0x8603`,
Cause `0x80000400`, EPC `0x88025e78`. At the interrupted memlmd caller's resume
(`0x88059688`), all 32 GPRs and HI/LO match entry, Status is `0x8601`, the
interrupt context is zero, and KIRK/INTC pending is clear. This is a source-backed
model with explicitly recorded inferences, not a new hardware delivery capture.
[Results](docs/INTERRUPT_DISPATCH_RESULTS.md) and
[integration evidence](docs/reference-results/INTERRUPT-DISPATCH-INTEGRATION-20260921.json).

**Current stop:** PC `0x88059670` writes zero to KIRK's destination register
`0xBDE00030` for command 17, whose 100-byte input is at `0x1FC00340` and which
produces no output buffer. The DMA pointer qualifier rejects zero; the report's
final PC is consequently the exception entry `0x88021440`.
Two root replays retire **20,663,807 instructions / 21,226,177 cycles**, report
SHA-256 `cea89cc103e7c52ed2e8e102f5c774a7f1bec66db7f9fb7812670874cd57a1fb`.
The new BFC buffer cache profile passes the 0x340/0x380 operations, while its
profile-off control preserves report `4e202e7f...` at the old cache stop.
[Buffer results](docs/MEMLMD_BFC_BUFFERS_RESULTS.md) record this separate slice.
The next demonstrated dependency is Step 9 `beads-tud.25.11`, KIRK command-17
null destination programming; it is not SystemTime yet. Audit existing capture
evidence before changing KIRK semantics or commissioning a probe.

The canonical handoff is
`build-step7-review/boot-memlmd-buffers-20260921-01/handoff.txt`, adding only the
buffer cache profile to `build-step7-review/boot-dispatch-01/handoff.txt`.
It retains the inherited exploratory control-23 seed with explicit evidence;
this supplies no measured reset value. The profile is
`interruptman-01g-interrupt-dispatch-v1`, requiring the INTC init, ExceptionMan,
InterruptMan and measured MTIC/Status.IE profiles. No new hardware session is
needed to finish this source-backed dispatch slice.

## Dependency groups and evidence

The owner-approved method is device-level modeling of reached programming
models, advance enumeration from firmware source/reference ordering, and
batched hardware captures for genuinely unresolved behavior. The
[enumeration](docs/reference-results/BOOT-GAP-ENUMERATION-20260912.md) remains
supporting research. New canonical dependencies take precedence over predictions.

| Group | State | Owning issue | Remaining boundary |
|---|---|---|---|
| A: KIRK asynchronous interface and IRQ 24 | Qualified reached subset | `beads-tud.25.8` closed | Phase 2/error paths and boot bus-clock state remain unmeasured |
| B: INTC delivery, firmware handler and return | Closed; gates 2 and 4 passed | `beads-tud.23.3` | No timer-deadline claim |
| BFC: memlmd 0x280/0x340 buffers | Checked-miss class replayed | `beads-tud.25.10` | Six source-bounded lines; mapped-byte knownness and old profile rejection preserved |
| KIRK command 17 destination programming | Current canonical blocker | `beads-tud.25.11` | Qualify null unused destination without weakening output-command DMA bounds |
| C: SystemTime clock read | Enumerated, not current stop | `beads-tud.23.4` | Epoch/startup-write effects; rate evidence already held |
| D: CPU/bus frequency device 0xBC200000 | Enumerated | `beads-tud.25.9` | Reached source-backed programming model and required capture |
| E: further CACHE selectors | Deferred until reached | `beads-tud.29.1` | Explain any reopening of Step 6's denominator |

Resolved prerequisite records include
[MTIC/Status.IE](docs/hardware-results/HW-MTIC-STATUS-IE-20260912.md),
[KIRK IRQ/ack](docs/hardware-results/HW-KIRK-ASYNC-IRQ-20260912.md),
[CACHE1B BFC miss](docs/hardware-results/HW-CACHE1B-BFC-MISS-20260912.md),
and the [single command-15 tuple](docs/hardware-results/HW-KIRK-CMD15-CANONICAL-INPUT-20260911.md).
The A00 scratch range tracks byte knownness; it does not map the 0x400..0x9ff gap.
SystemTime live rate and SYSTIMER1 hardware API delivery/pending/ack captures
already exist. They do not establish reset epoch or canonical timer deadlines.
Group C's counter read alone cannot close Step 7 gate 3: that gate also requires
the reached timer deadlines and clock controls. Do not infer a free-running
device counter's time domain from Count's active-only behavior.

## Technical implementation burndown

Percentages count explicit canonical acceptance gates, **not effort or ETA**.
The [supporting gate checklist](docs/reference-results/XMB-IMPLEMENTATION-GATES-20260907.json)
defines each check. Update this table, that checklist and the corresponding
Beads issue together only when repeatable evidence passes a gate. New demonstrated
dependencies may change the checklist; explain any denominator change.

| Step | Implementation work | Passed gates | Progress | Beads |
|---:|---|---:|---:|---|
| 6 | CPU, CP0 and cache | 5/5 | 100% | `beads-tud.29` |
| 7 | Interrupts and timers | 3/4 | 75% | `beads-tud.23` |
| 8 | Firmware ThreadMan | 0/4 | 0% | `beads-tud.24` |
| 9 | Memory, DMA and system devices | 2/5 | 40% | `beads-tud.25` |
| 10 | Storage and configuration | 0/4 | 0% | `beads-tud.26` |
| 11 | Init and the VSH module chain | 1/4 | 25% | `beads-tud.10` |
| 12 | GE rendering | 0/5 | 0% | `beads-tud.27` |
| 13 | Display and capture | 0/3 | 0% | `beads-tud.28` |
| 14 | Repeatable PSPRecomp XMB | 0/3 | 0% | `beads-fv2s` |

`beads-tud.20` and `beads-tud.21` are complete. Step 6 is **5/5 (100%)**.
Newly reached interrupt-control and timer-delivery behavior is owned by Step 7.

## Next execution

1. **Complete:** group B is one reviewed slice: runtime guard, tests, launcher flags,
   source/hardware inference record, entry/resume/return checkpoints, repeated
   canonical reports and profile-off controls. Update this table, gate JSON and
   Beads together; push the code and durable tracker updates at integration.
2. **BFC class replayed:** the source-backed 0x280/0x340 buffer lines pass as
   checked misses. Mapping, synthetic initial-byte provenance, sparse A00
   knownness and residency checks are unchanged; no gate count increases.
3. Resolve `beads-tud.25.11`: check existing command-17 capture evidence for the
   unused zero destination written by memlmd. Preserve DMA bounds for commands
   that produce output and the measured IRQ/ack model. A new hardware capture
   is warranted only for behavior not established by the existing evidence.
4. Replay to the next honest stop. Work C then D if the canonical path reaches
   them; if it exposes a different dependency, enumerate that device class and
   record the changed order before implementation. No HLE, forced kernel state,
   GE/display work or speculative hardware probes to skip dependencies.

## Workflow and progress accounting

The present chart counts unequal acceptance gates, so its percentages are not
an ETA or a fraction of all remaining engineering. Do not sum closed issues or
instruction-count increases into a completion percentage. Track the latest
verified frontier, the next demonstrated dependency, and remaining uncertainty
alongside the gate table. A gate is bounded to its documented reached class;
new requirements can reopen it with an explicit explanation.

Keep implementation work in progress to one dependency slice. Delegate bounded
independent tests/review to the owner's authorized Luna xhigh agents; the root
coordinator checks source claims, reviews diffs, and reproduces tests and original
rejection cases. A worker's passing test claim does not replace root review.

During iteration run changed targets and the affected tests. At integration,
run the focused suite once with `ctest -j 4 --output-on-failure`; the baseline
35 tests took 142 seconds here versus the prior serial 517-second record.
Repeat only for new changes, failures or unresolved concerns. Independent
canonical cases may run concurrently; guest scheduling remains deterministic.

Use `tools/boot/verify_replays.py` with the integration record's `replay_cases`
to run the canonical pair, checkpoints and negative controls into a new evidence
directory. It rejects incomplete `starting` reports, wrong terminal exits,
stop/PC/hash mismatches and nonempty dispatch-miss records. Preserve earlier
artifacts. Query parsed report/ring fields, not full JSON dumps or new log-file
debugging. Update all three progress mirrors before handing off a slice.

## Execution and fidelity rules

- Work solo by default, using the owner's designated coordinator. If delegation
  is explicitly authorized, assign bounded independent work, inspect the actual
  changes and reproduce tests and original rejection probes before acceptance.
- Firmware owns exceptions, syscalls, threads, synchronization and module
  lifecycle. Preserve physical memory, cache aliases and bus-master visibility.
  Admit only behavior supported by evidence; record unresolved assumptions.
- Advance the next demonstrated canonical failure. Hardware uncertainty holds
  its specific behavior; continue independent useful work while a probe waits.
- Keep compilation coverage, performance, full cold-IPL implementation and
  unrelated hardware completeness off the first-frame critical path. The
  previous host-service VSH/PAF harness is historical dependency research.
- Architecture and investigation contracts remain in [PRINCIPLES.md](PRINCIPLES.md),
  [CLAUDE.md](CLAUDE.md) and [DEBUG.md](DEBUG.md). They do not define another queue.

## Explicit assumptions and evidence

The current entry is a pre-kernel handoff, not a proven full cold NAND boot.
Upstream BFC seed provenance, reset/handoff fields, DDR permissions outside
qualified Main/kernel and KIRK perspectives, functional Count timing and the
inactive ME assumption remain bounded, unresolved inputs. Step 9 owns reached
handoff/device dependencies; step 6 owns CPU/cache questions and step 7 timer
delivery. Full hardware behavior is not inferred from a successful Jpcsp run.

Jpcsp uses simulated pre-IPL, native substitutions and simplified hardware.
Its staged flash1 comes from the owned PSP's 6.60 ME environment alongside
the 6.61 firmware reference; its compatibility inputs do not qualify hardware
reset state. The complete dynamic substitution census remains deferred under
`beads-tud.7`; the validated XMB reference subset is closed separately.

- [Canonical PSPRecomp command, inputs and checkpoint reports](docs/BOOT_RECOVERY.md)
- [Reached Status evidence](docs/CP0_STATUS.md) and [CACHE8 evidence](docs/CACHE8_UNALIGNED_RESULTS.md)
- [External reference command and qualification](docs/JPCSP_ORACLE.md)
- [Machine-readable reference identity/results](docs/reference-results/JPCSP-20260907.json)
- [Superseded plan and chronological evidence](docs/history/PLAN_PRE_XMB_CONSOLIDATION_20260907.md)

## After first-frame acceptance

XMB navigation, application/homebrew launch and return, then Maverick Hunter X
loader/title/gameplay. Later HLE and compiled optimization must retain a
forceable, validated LLE basis. Legacy unfinished work remains deferred in
Beads; it re-enters the queue only through an explicit update to this plan or
a newly demonstrated canonical dependency.
