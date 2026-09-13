# Interpreter KIRK device: commands 8 and 11

> Historical research/contract record: frontier and next-step statements below describe the investigation at that time. [PLAN.md](../PLAN.md) is the sole current execution plan; [BOOT_RECOVERY.md](BOOT_RECOVERY.md) records the latest canonical checkpoint. Preserve the technical evidence without treating it as a live work queue.

The bounded native device implements the first transaction predicted by the
6.61 reboot producer. Actual firmware execution still stops at CACHE 0x14
before MMIO. Its register sequence is taken from the original reboot helper
at 0x88600b10 and uOFW's KIRK ROM model; the crypto derivation is recorded in
[KIRK_PERSONALIZATION_RESEARCH.md](KIRK_PERSONALIZATION_RESEARCH.md).

Command 8 admits the reached unsigned header: little-endian
words `[5, 0, 0, 0x100, 0xd0]`, followed by 208 ciphertext bytes. Unknown
commands, registers, header forms and unsupported accesses stop at the model
boundary. They do not return successful firmware-service results.

At physical base 0x1de00000, firmware programs command at +0x10, source at
+0x2c, destination at +0x30, and starts phase 1 by writing 1 to +0x0c. The
device snapshots physical RAM input and schedules completion at the start
instruction's retired-cycle timestamp plus an explicitly supplied positive
latency. Completion writes 208 output bytes at the physical destination,
publishes phase pattern 1 at +0x1c and valid result 0 at +0x14. Acknowledging
the exact phase pattern at +0x28 clears phase and result validity. Result reads
before completion reject. Command 11 additionally requires its own explicit
latency and evidence. It reads a four-byte little-endian length, snapshots that
many following physical bytes and writes the 20-byte SHA-1 result at scheduled
completion. Zero length completes with result 16 and no destination write.
Source/destination programming requires a RAM address; the full command-specific
DMA span is validated at start, before scheduling or output mutation.

The source and destination may overlap. Input snapshotting and atomic output
publication are explicit functional model assumptions; DMA burst timing and
hardware cycle latency have not been measured. Dirty CPU cache lines remain
invisible to DMA, and DMA writes do not invalidate cached CPU values. No hidden
cache flush or successful CACHE implementation is introduced.

The device requires explicit mesh material/identity, latency/evidence, and an
initialized idle CPU-interface assumption. It does **not** model the sysreg
clock gate that hardware applies to this register block; see
"Unresolved: the KIRK block is clock-gated on hardware" below. It binds once to its owning memory.
Its scheduler hook accepts only Main-to-Main scheduled-event barriers and the
exact pending event; unrelated interrupt admission rejects. The device's own
phase-completion interrupt output is separate from that hook and is described
below. Unknown, busy,
malformed and overflowing requests preserve device state. A completion-write
failure preserves the pending record, latches a fatal model error, and rejects
subsequent accesses. With static 01g RAM extents and start-time span validation,
that failure requires an internal memory invariant to have broken.

The v2 checkpoint includes configuration identity, binding validity, register state,
pending input/output and deadline, fatal state, and the last completed
transaction. The boot JSON exposes phase/result validity, pending transaction,
fatal state, and input/output hashes without extra guest memory reads. Generic
transaction reports identify the command and its result. The legacy command-8
report is present only when the latest completed transaction was command 8.

## Register map

Complete CPU-visible map from `refs/uofw/src/kd/memlmd/memlmd_02.c:16-26`, with
bit values from `refs/uofw/include/common/hardware.h:61-95`. Physical base
`0x1de00000`, guest-visible `0xBDE00000`.

| Offset | Name (source) | R/W | Model coverage |
|---|---|---|---|
| `0x00` / `0x04` | `HW_KIRK_SIGNATURE` / `HW_KIRK_VERSION` (`hardware.h:61-62`) | R | rejected; never touched on the canonical path |
| `0x08` | `KIRK_SET/GET_INCOMPLETE_PROCESSING_ERROR` (`memlmd_02.c:16-17`) | R/W | write `1` admitted **only under the async profile** and only after a completed command with a nonzero result (`memlmd_02.c:1053`, `:1100`, `:1119`; `memlmd.c:2318-2319`). Readback rejected: the resume-path reset idiom at `memlmd.c:1875-1883` writes `1` and polls until it changes, and when hardware clears it is unmeasured |
| `0x0C` | `KIRK_SET_PROCESSING_PHASE` (`memlmd_02.c:18`), `HW_KIRK_START_PHASE1/2` (`hardware.h:64-66`) | W | `1` starts phase 1. `2` is dispatched per `memlmd.c:2288-2296`: it requires the completed status to have carried `NEEDPHASE2`, which the model never produces, so it always rejects with that message. What phase 2 computes is unmodelled |
| `0x10` | `KIRK_SET_COMMAND` (`memlmd_02.c:19`) | W | commands 1, 7, 8, 11, 15, 17 |
| `0x14` | `KIRK_GET_PROCESSING_RESULT` (`memlmd_02.c:20`) | R | admitted once a completion has published a result |
| `0x1C` | `KIRK_GET_PROCESSING_STATUS_PATTERN` (`memlmd_02.c:21`) | R | a bit field: `PHASE1_FINISH 0x01`, `PHASE2_FINISH 0x02`, `NEEDPHASE2 0x10` (`hardware.h:88-90`). The model still only ever sets `0x01`. The error states the firmware tests for (`& 0x22`, `& 0x20`) are unmodelled |
| `0x20` | `KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN` (`memlmd_02.c:22`) | W | async profile only. Admits `0x33` and `2` — the only two words the firmware writes (`memlmd.c:2241`, `:2289`) — in the idle, unarmed state, after command/source/destination and before the start |
| `0x24` | `KIRK_SET_END_ASYNC_PROCESSING_PATTERN` (`memlmd_02.c:23`) | W | async profile only. Admits the armed word again, only after the completion has been acknowledged (`memlmd.c:2263-2265`, `:2307-2309`) |
| `0x28` | `KIRK_SET_END_PROCESSING_PATTERN` (`memlmd_02.c:24`) | W | acknowledges the status word the firmware just read (`memlmd_02.c:858-861`; `memlmd.c:2144-2149`). Measured bitwise: `status &= ~value`; see below |
| `0x2C` / `0x30` | `KIRK_SET_SOURCE_ADDR` / `KIRK_SET_DEST_ADDR` (`memlmd_02.c:25-26`) | W | physical RAM addresses, span-validated at start |

## The asynchronous sequence

01g `sub_000019E0` (`memlmd.c:2206-2333`, the clean-C twin is `SemaphoreAsync`,
`memlmd_02.c:1062-1125`) runs, with interrupts suspended across the programming
window:

```
0x10 = command ; 0x2C = source ; 0x30 = destination ; 0x20 = 0x33 ; 0x0C = 1
  -> resume interrupts, block on the event flag
  <- KIRK completion raises IRQ 24; the handler reads 0x14 and 0x1C,
     writes 0x28 = status, sync, sets the event flag
0x24 = 0x33 ; then on status & 0x10 the same shape again with the pattern 2
```

The device models this as a stage machine: `Idle -> Armed` (`0x20`) `-> Started`
(`0x0C`) `-> Completed` (scheduled completion) `-> Acknowledged` (`0x28`) `->
Idle` (`0x24`). Every out-of-order write rejects and leaves the device
unchanged. The 01g polling helper (`sub_00001868`, `memlmd.c:2082-2204`) never
writes `0x20`, so it runs the same device with the stage pinned at `Idle`.

## Interrupt output

The device drives INTC bank 0 bit 24 (`memlmd_02.c:34` `KIRK_INTERRUPT 0x18`;
`InitSys` registers and enables it at `memlmd_02.c:954-1006`). It reaches the
interrupt controller through `memory::DeviceInterruptSink`, which owns the raw
pending latch. Raising a line is a device-internal operation: reading the
pending banks back through `0xBC300000/04/10/14/20/24` is a separate admission
and is still rejected.

The output exists only under the async profile; without it the device has no
interrupt output at all, exactly as before.

## Measured semantics (HW-KIRK-ASYNC-IRQ-001)

The three behaviours that were unqualified when this model was first written
are now measured on a PSP-1000 / 6.60 ME, Main kernel, interrupt latch
suspended, KIRK bus clock enabled: probe `psprecomp-kirk-async-irq-v3`, raw
SHA-256 `6e2b898322595e9b8f6e837f2fc0c6bcf96c266b52d32011904f0a951298a4ec`,
PRX SHA-256 `abc49d99aa2f80a016e6349a538e957b518dac33af4f7504f1a59215189d891c`,
12 rows, zero anomalies, unambiguous completion timing, all 17 hypotheses true,
clean unload. The model has no policy knobs left; the profile *is* the
qualification.

| Behaviour | Measured result | Model |
|---|---|---|
| Start | Writing `1` to `0x0C` clears `0x1C` to `0` — every row sampled `0x1C == 0` between the start and the completion (hypothesis `h14`). Completion publishes status `0x01` and result `0` | `0x0C = 1` sets the status pattern to 0 and drops result validity; completion sets `PHASE1_FINISH` and the result |
| IRQ 24 assertion (Q1) | Asserts at completion **iff `(status & arm_pattern) != 0`**: arm `0x33` asserts, arm `0x01` asserts, arm `0x00` does not, and the polled shape with no `0x20` write at all does not. INTC bank-0 raw **and** masked pending bit 24 with `Cause.IP2` (Cause `0x90000420`) | the line follows that predicate, re-evaluated at completion, after every `0x20`/`0x24` write and after every `0x28` write |
| `0x28` acknowledgement (Q7) | **Bitwise**: writing `0x10` while the status is `0x01` left the status at `0x01` and the pending bit set; a following write of `0x01` cleared both; the superset `0x33` cleared both. The "ack requires an exact match" reading is **disproved** | `status &= ~value`; a mask that shares no bit is admitted and changes nothing, and the interrupt line simply follows the predicate above |
| `0x24` end-async | Writing `0x33`, `0` or `1` after the acknowledgement changed nothing observable | admitted in the acknowledged stage as a no-op that returns the interface to idle; the source-backed order and value check is kept, so only the armed word is admitted |

**Q8 is resolved: there was no earlier divergence.** The 01g polling helper
(`sub_00001868`, `memlmd.c:2082-2204`) never writes `0x20`, and a polled
completion with no arm pattern raises no interrupt. The `InitSys` self-test
(`sceUtilsBufferCopyByPolling(buf, buf, 0xF)`, `memlmd_02.c:1002`, immediately
after `sceKernelEnableIntr(24)` at `memlmd.c:1884-1885`) therefore takes no
interrupt on hardware either, even though that path does **not** hold the
interrupt latch suspended across its poll-and-acknowledge (`sub_00001868`
contains no `sceKernelCpuSuspendIntr`, unlike the async `sub_000019E0` at
`memlmd.c:2235` and `BusClock` at `memlmd.c:1793`). PSPRecomp's earlier polled
KIRK jobs did not silently diverge. This closes Q1, Q7 and Q8 of
[BOOT-GAP-ENUMERATION-20260912.md](reference-results/BOOT-GAP-ENUMERATION-20260912.md).

### Limits of the capture

- The vehicle was **SHA-1 command `0x0B`** with a 64-byte input and a verified
  digest. Applying the same semantics to command 8 is an explicit
  **same-interface generalization**, inferred from memlmd driving every command
  through one register sequence that takes the command only as an argument
  (`memlmd.c:2206-2333`). It is not measured per command.
- The probe armed `0x00` and `0x01` at `0x20`; the model still admits only the
  two words the firmware writes there (`0x33` and `2`), so the
  no-overlap case is exercised in tests with the phase-2 arm `2` against the
  phase-1 status `0x01`.
- The **interrupt line** was measured; guest **delivery** was not. Phase-2
  computation, the `0x1C` error bits `0x20`/`0x22` and the `0x08` readback stay
  unmodelled.
- The device is PSP-1000 / 6.60 ME while the guest is 6.61; that boundary is
  recorded in the evidence record.

### Unresolved: the KIRK block is clock-gated on hardware, and this model is ungated

**KIRK accesses are modelled as ungated; hardware gates them on `0xBC100050`
bit 7; the reboot-era clock state is unmeasured.** This is an explicit
assumption, not a claim.

On the PSP-1000 the KIRK register block is clock-gated by sysreg `0xBC100050`
bit `0x80`. memlmd wraps every command in `sub_00001498(128, 1)` /
`sub_00001498(128, 0)` — the read-modify-write at
`refs/uofw/src/kd/memlmd/memlmd.c:1791-1799`, called by all four transport
entry points at `memlmd.c:2345-2383`; the clean-C twin is
`BusClock(KIRK_BUS_CLOCK, ...)` at `memlmd_02.c:872-949` with
`KIRK_BUS_CLOCK (1 << 7)` at `memlmd_02.c:29-33`. A PSP-1000 probe (v2, raw
`ad451236…`, 12 rows) captured the gated block directly: register writes are
inert, reads return latched values, `0x1C` is stuck at `1`, `0x14` reads `1`
(`KIRK_NOT_ENABLED` semantics), and no DMA occurs.

The runtime models `0xBC100050` as retained storage under
`bus_clock_profile "memlmd-01g-bus-clock-storage-v1"` with an **explicit zero
compatibility seed**, described in its own evidence string as "not hardware
reset state". A gating check therefore cannot be added without first answering
the reset/handoff-state question, because the seed decides whether the
pre-kernel reboot's KIRK work was gated:

- The pre-kernel reboot producer's own KIRK jobs run with the modelled bit
  **clear**. In `build-step7-review/boot-kirk-async-01/last_run_report.json`
  the run stops at retired 4,913 with `kirk_runtime.delivered_events = 1` while
  `bus_clock_mask` is still `0x00000000` and no `0xBC100050` access has
  occurred. All 73 completed jobs of the canonical replay begin here. A gating
  check against the current seed would reject them.
- memlmd itself **does** perform the `|= 0x80` RMW before its command-8
  sequence. In `build-step7-review/boot-cache1b-bfc-01/last_run_report.json`
  the trace records an admitted load of `0xbc100050` returning `0x00000000` at
  PC `0x880590bc` (sequence 20,647,348) and an admitted store of `0x00000080`
  at PC `0x880590d8` (sequence 20,647,355) — 111 instructions before the stop
  at `0x88059678` — and the report ends with `bus_clock_mask "0x00000080"`.
  Those two PCs are the body of `sub_00001498` at reboot base `0x88059098`.

So gating would not change the memlmd async path, only the earlier
reboot-producer path, and only depending on an unmeasured reset value. Tracked
as `HW-KIRK-BUSCLOCK-001` in
[HARDWARE_ORACLE.md](HARDWARE_ORACLE.md). No behaviour change has been made.

The opt-in identity is `psp-1000-hw-kirk-async-irq-20260912`
(`kirk_async_profile` in the handoff, `--kirk-async-profile` /
`-KirkAsyncProfile` at the launchers; it requires the InterruptMan INTC init
profile, because the interrupt output needs the bank-0 latch). It supersedes the
source-only `psp-1000-src-kirk-async-20260912` identity, which is removed rather
than aliased. Tracked as `beads-tud.25.8`.

## Device tests

Root reproduced device tests for known AES output, scheduled completion,
in-place input/output overlap, source mutation after start, stale cache behavior,
overflow rejection, missing/incorrect event hooks, interrupt rejection, and
deterministic checkpoints. The native CLI test independently stages the input
with guest instructions and verifies the complete output hash and guest reads;
repeated reports match. A further guest sequence runs command 11 over bytes
produced by command 8 and verifies the SHA-1 output; its zero-length variant
checks result 16 and the absence of an output write. These are synthetic
mechanism tests, not XMB evidence.
