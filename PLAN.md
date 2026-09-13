# PSPRecomp: authoritative execution plan

Updated 2026-09-12. **This is the sole execution plan and burndown.** Central
Beads mirrors this queue under `beads-tud`; `beads-fv2s` owns first-frame acceptance.
Commands, hardware records and historical journals supply evidence, not competing priorities.

**Fable resumption (2026-09-12):** the owner authorized resumption with
Opus subagents for bounded work under Fable's adversarial review. The rejected
CACHE1B BFC probe draft was replaced, reviewed, run on the PSP-1000 and accepted
([record](docs/hardware-results/HW-CACHE1B-BFC-MISS-20260912.md)); the runtime
admits the four memlmd scratch lines as checked misses under the opt-in profile
`psp-1000-hw-cache1b-bfc-miss-20260912`
([integration](docs/reference-results/CACHE1B-BFC-INTEGRATION-20260912.json)).
`beads-tud.23.1` is resolved. Step 7 stays **1/4 (25%)**: the capture and
admission advance the boot 42 instructions to a Step 9 device stop and pass no
Step 7 gate.

**Owner-authorized method change (2026-09-12):** the boot has been advancing one
fail-closed stop at a time, each costing a full probe/review/admission cycle for
tens of instructions. The owner approved four changes: enumerate every device
and cache dependency between the current stop and the first firmware interrupt
enable in advance from the Jpcsp ordering trace and uofw source; model reached
devices at the device level with source-backed programming models instead of
one register per probe; batch hardware captures per enumerated group; and show
in this plan that Step 7's open gates are blocked by Step 9 boot-path devices.
The enumeration is committed as
[BOOT-GAP-ENUMERATION-20260912.md](docs/reference-results/BOOT-GAP-ENUMERATION-20260912.md).
Its central finding: no further module boundary lies between the current stop
and the Step 7 delivery gates. The first canonical interrupt is KIRK IRQ 24
inside `sceMemlmd.module_start`, not a timer or vblank, and memlmd blocks on an
event flag that only that interrupt's handler releases. The dependency queue is
five groups: A KIRK async interface + IRQ output (`beads-tud.25.8`, **resolved 2026-09-12**),
B INTC pending/dispatch, delivery and return (`beads-tud.23.3`, passes Step 7
gates 2 and 4), C SystemTime guest clock read (`beads-tud.23.4`, gate 3),
D `0xBC200000` CPU/bus frequency device (`beads-tud.25.9`), E remaining cache
selectors (`beads-tud.29.1`, reopens the Step 6 denominator when worked).
MTIC/Status.IE (`beads-tud.23.2`) was **measured 2026-09-12**: Allegrex `MTIC`/`MFIC`
and CP0 `Status` bit 0 are one bit, in both directions, visible to the next
instruction ([record](docs/hardware-results/HW-MTIC-STATUS-IE-20260912.md)).
Group B's delivery predicate is therefore `Status.IE && !EXL && !ERL &&
(Cause.IP & Status.IM)`; the runtime's separate latch must become a view of
`Status` bit 0 under an opt-in profile with a byte-identical profile-off control.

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

**Current stop:** the first canonical guest interrupt. With group A admitted
(`psp-1000-hw-kirk-async-irq-20260912`), memlmd's command-8 job completes and
KIRK asserts INTC bank-0 bit 24; when `sceKernelCpuResumeIntrWithSync` re-enables
the latch at PC `0x88025e7c` the runtime stops with
`guest_interrupt_delivery_required` (pending `0x01000000` & enable `0x01c80000`).
Two runs retire **20,647,468 instructions / 21,206,074 cycles** with **74 KIRK
jobs** and byte-identical report SHA-256
`7bd90d1688908add5bfe6349110cb6ab5a0ef33b3230bd4cea0615a2d3e1fc11`.
[Integration and command](docs/reference-results/KIRK-ASYNC-IRQ-INTEGRATION-20260912.json).
The profile-off control still stops at the KIRK `0xbde00020` store (`0x88059678`,
20,647,459 instructions, SHA `89f4e183…`), preserved in
[CACHE1B-BFC-INTEGRATION-20260912.json](docs/reference-results/CACHE1B-BFC-INTEGRATION-20260912.json).
This stop is Step 7 group B (`beads-tud.23.3`): INTC pending/dispatch, guest
handler entry through the real COP0 exception path, and `eret` return.

**Group A resolved (2026-09-12, `beads-tud.25.8`).** Three probe runs on the
PSP-1000 ([record](docs/hardware-results/HW-KIRK-ASYNC-IRQ-20260912.md))
established: start clears KIRK status; completion sets `0x01`; IRQ 24 asserts
iff `(status & arm pattern at 0x20) != 0` (arm `0x33`/`0x01` assert, arm `0`
and the polled no-arm path do not, so memlmd's InitSys self-test raised no
interrupt); the `0x28` acknowledge is a bitwise clear that drops the line; and
the KIRK register block is clock-gated by sysreg `0xBC100050` bit 7 (memlmd
wraps every command in that RMW). The runtime models the block ungated because
the reboot-era clock state is unmeasured (`HW-KIRK-BUSCLOCK-001`).

`beads-tud.25.7` is complete: the source-backed A00..B63 scratch range now
tracks byte knownness. Guest/device writes initialize bytes; unknown reads
reject, and the 400..9ff gap stays unmapped. Independent memory, DMA, boot and
launcher tests pass. The profile-off canonical replay still rejects the original
`SB` at `0x88058ce8`, after 20,643,520 instructions. The next cache admission
requires evidence for this operand/physical tag behaviour; do not assume a no-op.
`beads-tud.23.1` resolved that dependency on 2026-09-12: the reviewed
cache-only probe measured `0xbfc00a00` as a physical miss with no fill,
eviction, writeback or Status/Cause/latch change, and established that the
Allegrex D-cache tag holds address bits 31..13 including segment bits. Lines
A40/A80/AC0 and the enabled latch are stated inferences in the evidence string.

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
The raw instruction evidence for the Status.IE/latch coupling now exists
(`beads-tud.23.2`, [HW-MTIC-STATUS-IE-20260912](docs/hardware-results/HW-MTIC-STATUS-IE-20260912.md)):
`mtic` writes `Status` bit 0, `mtc0 Status` bit 0 is read back by `mfic`, and
the change is visible to the very next instruction. Every earlier
suspended-latch `0x88600` sample was this one bit.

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

Step 7's three open gates cannot pass until the canonical boot reaches
InterruptMan's interrupt enable and a real timer delivery; every stop between
here and there is a device or cache dependency owned by Step 9. Work the
enumerated queue in `docs/reference-results/BOOT-GAP-ENUMERATION-20260912.md`
by device group, not by individual stop. Group A (KIRK) is done. Group B is
next: a source-backed INTC pending/dispatch model (uofw `interruptman/start.S`
and Jpcsp agree on the bank layout), `Cause.IP2` from INTC pending & enable,
entry at `EBase` through the real COP0 exception path, the interrupt-stack
`CACHE 0x18` operand class, memlmd's handler, and `eret`; it passes Step 7
gates 2 and 4 if the canonical replay delivers and returns from KIRK IRQ 24.
`beads-tud.23.2` is measured and admitted: `Status.IE` is the latch, under
the opt-in profile `psp-1000-hw-mtic-status-ie-20260912`
([results](docs/MTIC_STATUS_IE_RESULTS.md),
[integration](docs/reference-results/MTIC-STATUS-IE-INTEGRATION-20260912.json));
the canonical handoff is now `build-step7-review/boot-mtic-status-ie-hw-01/handoff.txt`
and the honest stop is unchanged. Build group B's delivery on `Status.IE`
alone. Hardware captures alone do not complete the remaining three Step 7 gates.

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
   scratch extent dependency (`beads-tud.25.7`), the exact captured command-15 transaction and the CACHE1B BFC scratch operand (`beads-tud.23.1`) are resolved. The KIRK asynchronous interface (`beads-tud.25.8`) is hardware-qualified; the next reached dependency is guest interrupt delivery itself (`beads-tud.23.3`).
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
