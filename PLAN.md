# PSPRecomp: authoritative execution plan

Updated 2026-09-08. **This is the sole execution plan and burndown.** Central
Beads mirrors this queue under `beads-tud`; `beads-fv2s` owns first-frame acceptance.
Commands, hardware records and historical journals supply evidence, not competing priorities.

## Goal and demonstrated position

**Active execution focus: finish all of step 6.** Use Astra only for
coordination and adversarial review, with GPT-5.5 high workers. No stubs or
HLE; work on other steps only when demonstrated dependencies require them to
complete step 6. Its final gate still includes CPU behavior reached through
the first real XMB frame; do not redefine it around the current frontier.

Render the first real, repeatable XMB frame through the interpreter-first LLE
runtime. One documented PSPRecomp command must display a recognizable
guest-rendered menu and save its framebuffer image plus an input-identified
execution report. Three canonical repetitions must reproduce the defined
firmware/frame checkpoint. Synthetic graphics checks are intermediate evidence.

**Steps 1-5 of the agreed sequence are complete.** The foundation/reference
checkpoints include the now-demonstrated steps 4-5: three external Jpcsp firmware
boots, nine captured frames and the same 59 observed firmware module entries in
order (`beads-tud.22`). Broad legacy CPU/cache/benchmark epics are not thereby complete.

**PSPRecomp has no XMB frame yet.** Its canonical pre-kernel handoff executes
real reboot, SysMem, LoadCore and early kernel firmware and completes 32 KIRK
jobs. Both InterruptMan Status writes and immediate readback now execute under
the measured opt-in profile. The next rejection is `MTC0 zero,Count` at
`0x88023f00`, after **13,780,433 instructions / 14,084,801 Main active cycles**.
Final Status is `0x8400`, Cause zero, with no Status readback hazard or LL.

Astra independently reproduced the normal build, nine focused/regression
CTests and both Status frontier CTests. Two public Status-on runs have identical
report and identity bytes; profile-off reproduces the original report exactly.
See [Status integration evidence](docs/reference-results/STATUS-IM-INTEGRATION-20260908.json).
Status integration is committed in `888dc66`, its hardware probe/evidence in
`fbbb414`, and CACHE8 integration in `089bf68`. The probe restored Status/Cause/IRQ and unloaded, but
its stable 256-byte kernel-free-memory cleanup delta remains unresolved.

## Technical implementation burndown

Percentages count explicit canonical acceptance gates, **not effort or ETA**.
The [supporting gate checklist](docs/reference-results/XMB-IMPLEMENTATION-GATES-20260907.json)
defines each check. Update this table, that checklist and the corresponding
Beads issue together only when repeatable evidence passes a gate. New demonstrated
dependencies may change the checklist; explain any denominator change.

| Step | Implementation work | Passed gates | Progress | Beads |
|---:|---|---:|---:|---|
| 6 | CPU, CP0 and cache | 4/5 | 80% | `beads-tud.29` |
| 7 | Interrupts and timers | 1/4 | 25% | `beads-tud.23` |
| 8 | Firmware ThreadMan | 0/4 | 0% | `beads-tud.24` |
| 9 | Memory, DMA and system devices | 1/5 | 20% | `beads-tud.25` |
| 10 | Storage and configuration | 0/4 | 0% | `beads-tud.26` |
| 11 | Init and the VSH module chain | 1/4 | 25% | `beads-tud.10` |
| 12 | GE rendering | 0/5 | 0% | `beads-tud.27` |
| 13 | Display and capture | 0/3 | 0% | `beads-tud.28` |
| 14 | Repeatable PSPRecomp XMB | 0/3 | 0% | `beads-fv2s` |

`beads-tud.20` and `beads-tud.21` are complete. Step 6 is **4/5 (80%)**;
remaining CPU behavior through the first real XMB is still open.

## Next execution

1. Resolve `beads-tud.29`: implement the reached Count write and required
   Compare/timer state without dropping timer side effects or inventing reset
   values. Preserve the active-cycle domain and record unresolved equality,
   write-crossing and initial-state questions; qualify them only when needed.
   The draft is not accepted. A clean native rebuild resolved stale objects
   compiled against the previous CPU-state layout; the initial scheduling
   failure was a build artifact. Independent replay now stops at the earlier
   no-op Status write `0x880186e4` after 12,804,950 instructions: the new profile
   explicitly carries unknown initial timer pending state. Qualify this reached
   Status dependency with the bounded pending-timer probe before relaxing its
   no-pending-interrupt guard. The probe is being prepared; it has not run.
2. Advance guest interrupt delivery and timers (`beads-tud.23`), then firmware
   scheduling, waits and context switches (`beads-tud.24`). Follow actual reached
   accesses through devices/storage and the Init/VSH chain only as required to
   complete step 6. Defer independent GE/display work until such a dependency
   is demonstrated; canonical integration earns gate credit.

The table is a work sequence, not a requirement to complete all CPU behavior
through XMB before starting devices. In Beads, step 7 depends on the concrete
Status issue (now complete) and step 8 on step 7. The first-frame task tracks the Init/VSH epic
and has completion dependencies on the other concrete workstreams.

## Execution and fidelity rules

- Astra orchestrates and adversarially reviews bounded **GPT-5.5 high** workers
  (Terra-named). Independently inspect their changes and reproduce their tests
  and original rejection probes before accepting or committing delegated work.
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
