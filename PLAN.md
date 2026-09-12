# PSPRecomp: authoritative execution plan

Updated 2026-09-12. **This is the sole execution plan and burndown.** Central
Beads mirrors this queue under `beads-tud`; `beads-fv2s` owns first-frame acceptance.
Commands, hardware records and historical journals supply evidence, not competing priorities.

**Fable transfer (2026-09-12):** implementation checkpoint `9c96cf5` is committed
and pushed on `recovery/interpreter-firmware-boot`. The owner authorized packaging
the current work and next steps for a new coordinator; this packaging does not
resume implementation. Read the [context-free handoff](docs/handoffs/FABLE-STEP7-20260912.md)
for local inputs, reproduction commands, unfinished work and review contracts.
It is a checkpoint companion to this plan, not another execution queue.

**Owner-requested pause (2026-09-11):** commit and push this checkpoint, then
perform no further work until the owner authorizes resumption. All workers are
paused; the accepted SYSTIMER1 probe is unloaded. Step 7 stays **1/4 (25%)**.
`beads-tud.23.1` has an unfinished, unreviewed cache-probe draft: `main.c` was
partly rewritten, while assembly/parser/tests still contain the rejected
candidate and disagree with its layout. **Do not build or load that draft.**
The rejected complete candidate is preserved locally under
`build-step7-review/rejected-cache1b-bfc-root-01`.
`beads-tud.23.2` records the MTIC/Status.IE question; no dedicated probe or
runtime change has started. The imported API source uses MFIC/MTIC, while the
older Status IM entry record combines a pre-disable latch with a post-disable
Status read. Confirm raw coupling before changing the CPU model. The canonical
stop remains CACHE1B at BFC00A00, 20,647,417 instructions / 21,206,019 cycles.

## Goal and demonstrated position

**Execution focus when resumed: step 7, interrupts and timers.** The owner's
designated coordinator takes over; work solo unless the owner authorizes
subagents for the current task. Preserve adversarial review and independent
validation. No stubs or HLE; reach the
next canonical firmware failure and take only the demonstrated dependency
needed to resolve it.

Render the first real, repeatable XMB frame through the interpreter-first LLE
runtime. One documented PSPRecomp command must display a recognizable
guest-rendered menu and save its framebuffer image plus an input-identified
execution report. Three canonical repetitions must reproduce the defined
firmware/frame checkpoint. Synthetic graphics checks are intermediate evidence.

**Steps 1-5 of the agreed sequence are complete.** The foundation/reference
checkpoints include the now-demonstrated steps 4-5: three external Jpcsp firmware
boots, nine captured frames and the same 59 observed firmware module entries in
order (`beads-tud.22`). Broad legacy CPU/cache/benchmark epics are not thereby complete.

**PSPRecomp has no XMB frame yet.** The canonical pre-kernel handoff runs
real reboot, SysMem, LoadCore, InterruptMan, SysTimer and early memlmd firmware.
Step 6 is complete. Step 7 retains the reached firmware-owned CP0/INTC state,
SystemTime startup writes and all four qualified SysTimer initialization prefixes.
It has not yet delivered or returned from an interrupt in canonical emulation.

**Current stop:** the firmware cache helper at PC `0x88000960`, instruction
`0xbc9bffc0` (`CACHE 0x1b,-64(a0)`), operating on the uncached scratch address
`0xbfc00a00`. Two runs retire **20,647,417 instructions / 21,206,019 cycles**
and complete **73 KIRK jobs**, with byte-identical report SHA-256
`017118501fe1ed696413890ef0c1739530006447130dde383715b55f1fd3e652`.
[Integration and command](docs/reference-results/MEMLMD-SCRATCH-INTEGRATION-20260911.json).

`beads-tud.25.7` is complete: the source-backed A00..B63 scratch range now
tracks byte knownness. Guest/device writes initialize bytes; unknown reads
reject, and the 400..9ff gap stays unmapped. Independent memory, DMA, boot and
launcher tests pass. The profile-off canonical replay still rejects the original
`SB` at `0x88058ce8`, after 20,643,520 instructions. The next cache admission
requires evidence for this operand/physical tag behaviour; do not assume a no-op.
`beads-tud.23.1` owns that reached dependency. A bounded direct BFC cache-only
probe draft is paused with owned Main RAM controls as its intended contract;
no BFC scalar access or unqualified foreign-line writeback is authorized by
that experiment.

**Command 15 is past the critical path** for the captured canonical tuple
(`beads-tud.25.6`, closed). The actual 28-byte physical input was all zero;
the PSP supplied the matching output. An explicit single-use profile preserves
normal DMA/scheduled completion and records opaque completed RNG state.
It supplies no general RNG algorithm, cold-reset seed or later RNG permission.
The default without that profile still rejects the start.
[Capture, limits and provenance](docs/hardware-results/HW-KIRK-CMD15-CANONICAL-INPUT-20260911.md).
The prior report's KIRK job count was **72**, correcting the stale 32 in older prose.

**Hardware delivery evidence:** the reviewed firmware-API probe captured one
real SYSTIMER1 callback, with successful cleanup and unload. The timer0-only
attempt safely declined the allocated timer1. [Record and limitations](docs/hardware-results/HW-SYSTIMER1-DELIVERY-20260911.md).
This proves hardware API delivery, not raw MMIO rate/acknowledgement or a
canonical emulator gate. The internal SYSTIMER0 pending-latch scaffold still
supplies no source arm, clock, MMIO acknowledgement or delivery.

Root independently reproduced memory/KIRK tests, all 46 boot-runtime cases,
capture/launcher host tests and firmware layout derivation. Step 7 remains
**1/4 gates (25%)**. The reviewed direct SystemTime capture now shows all
12 intervals matching firmware microseconds within 0-2 ticks, with successful
unload and unchanged postflight checks. [Evidence and limits](docs/hardware-results/HW-SYSTEMTIME-DIRECT-RATE-20260911.md).
Counter epoch/startup effects and canonical source/mask/acknowledgement,
deadline and interrupt-return execution remain required.

The corrected SYSTIMER1 pending/ack probe now physically observes INTC bit 16
and Cause.IP2 asserting before the handler, both clearing after the timer-data
read, and a later callback. Cleanup/unload and unchanged postflight checks pass.
[Record, rejected first capture and limits](docs/hardware-results/HW-SYSTIMER1-PENDING-ACK-20260911.md).
An API-level Status.IE/latch transition still requires raw instruction
evidence before any CPU-model change. The first BFC cache probe candidate was
rejected before hardware because its leaf violated the cache-only contract;
the replacement remains incomplete and paused in `beads-tud.23.1`.

## Technical implementation burndown

Percentages count explicit canonical acceptance gates, **not effort or ETA**.
The [supporting gate checklist](docs/reference-results/XMB-IMPLEMENTATION-GATES-20260907.json)
defines each check. Update this table, that checklist and the corresponding
Beads issue together only when repeatable evidence passes a gate. New demonstrated
dependencies may change the checklist; explain any denominator change.

| Step | Implementation work | Passed gates | Progress | Beads |
|---:|---|---:|---:|---|
| 6 | CPU, CP0 and cache | 5/5 | 100% | `beads-tud.29` |
| 7 | Interrupts and timers | 1/4 | 25% | `beads-tud.23` |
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

On owner-authorized resumption, reproduce the current canonical stop once, then
finish and review the bounded CACHE1B BFC experiment (`beads-tud.23.1`) before
any hardware load or runtime admission. The [handoff](docs/handoffs/FABLE-STEP7-20260912.md)
records why the existing draft was rejected and the required replacement
contract. Keep the separate MTIC/Status.IE uncertainty (`beads-tud.23.2`) explicit;
then integrate only qualified timer behavior into actual guest delivery/return.
Hardware captures alone do not complete the remaining three Step 7 gates.

1. **Complete:** `beads-tud.29` executes the hardware-qualified pending-timer
   Status forms, Count write and Compare write without inventing initial timer
   state. The PSP-1000 capture is preserved in
   [HW-CP0-STATUS-PENDING-TIMER-20260908.json](docs/hardware-results/HW-CP0-STATUS-PENDING-TIMER-20260908.json).
2. Resolve `beads-tud.23`: connect SystemTime guest-clock reads, source
   assertion, masks, acknowledgement and guest delivery. The CTC0
   control12/control16/control8 storage and SystemTime startup writes advance
   the path but do not by themselves pass a timer-delivery acceptance gate.
   The CACHE1B and CACHE4 enabled-latch captures are complete and their narrow
   admissions advance canonical firmware. Firmware-source-backed INTC bank-0
   state now preserves the `sub_10A8` required bits and guest-owned 4..24
   field. The SYSTIMER0 data-word read at `0xbc500000` (Step 9) is
   hardware-qualified after the exact source-backed three-store prefix by a
   PSP-1000 write/read/restore capture
   ([SYSTIMER0 post-store evidence](docs/hardware-results/HW-SYSTIMER0-POSTSTORE-READ-20260908.md)).
   The versioned profile admits only that one sequence and one zero read. The
   corresponding SYSTIMER1, SYSTIMER2 and SYSTIMER3 write/read profiles are now
   hardware-qualified and accepted in the repeated root29 replay. The low-I/O
   sysreg `0xbc100050` now has a source-bounded retained-storage model; the
   scratch extent dependency (`beads-tud.25.7`) and exact captured command-15 transaction are resolved. The next reached dependency is CACHE1B at the uncached BFC00A00 operand.
   Do not generalize
   timer evidence across instances without source and hardware evidence. The
   `tools/psp/systimer_delivery_probe` payload v4 now measures the available,
   firmware-allocated SYSTIMER1 only (`timer_id & 3 == 1`); its successful
   callback record is preserved. Do not reuse the timer0-only v3 build or infer
   raw acknowledgement/rate behavior from the API callback. Step 7 continues with source
   assertion/mask/acknowledgement and guest interrupt delivery. The reviewed
   read-only PSP-1000 capture establishes a live, non-decreasing offset-0
   read ([SystemTime read evidence](docs/hardware-results/HW-SYSTEMTIME-READ-20260908.md)),
   but no reset epoch, alarm, or delivery behavior. The new multi-interval
   direct rate capture is complete. Qualify startup-write/epoch handling before
   integrating a guest-clock read profile; never invent a cold-reset seed.


The table is a work sequence, not a requirement to complete all CPU behavior
through XMB before starting devices. In Beads, step 7 depends on the concrete
Status issue (now complete) and step 8 on step 7. The first-frame task tracks the Init/VSH epic
and has completion dependencies on the other concrete workstreams.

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
