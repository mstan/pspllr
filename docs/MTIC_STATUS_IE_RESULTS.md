# MFIC/MTIC and CP0 Status.IE: one bit, 2026-09-12

Status: measured on PSP-1000 hardware and admitted in the runtime under the
opt-in profile `psp-1000-hw-mtic-status-ie-20260912`. No XMB exists.

## Hardware answer

[HW-MTIC-STATUS-IE-20260912](hardware-results/HW-MTIC-STATUS-IE-20260912.md)
(`HW-MTIC-STATUS-IE-001`, `beads-tud.23.2`): twelve rows on PSP-1000 / 6.60 ME
at a PSPLink idle prompt, Main kernel, `Config 0x480`, entry `Status
0x00088601`, `Cause 0x90000020`, latch 1.

| operation | Status bit 0 | MFIC |
|---|---|---|
| `mtic $zero,$0` | 1 -> 0 | 1 -> 0 |
| `mtic 1,$0` | 0 -> 1 | 0 -> 1 |
| `mtc0 Status` clearing bit 0, latch untouched | 1 -> 0 | 1 -> 0 |
| `mtc0 Status` restoring bit 0 | 0 -> 1 | 0 -> 1 |
| `mtc0 Status` setting bit 0 under a suspended latch | 0 -> 1 | 0 -> 1 |
| `mtc0 Status` clearing it again | 1 -> 0 | 1 -> 0 |

Every value was identical in the read that is the very next instruction after
the operation and eight NOPs later, in both Status-first and MFIC-first read
orders, in both reads of every sample and in both repetitions (108/108
Status.IE == MFIC pairs). Every earlier suspended-latch `0x00088600` sample in
the KIRK, CACHE and SYSTIMER captures was this one bit.

## Runtime model

Without the profile the runtime keeps the HW-IRQ-002 separate latch
(`interrupt_control_valid` / `interrupt_control_enabled`) and Status bit 0
is untouched by MTIC; every prior replay is byte-identical.

With `mtic_status_ie_profile "psp-1000-hw-mtic-status-ie-20260912"` in the
handoff (`Cop0InterruptLatchProfile::StatusIeIsLatch`):

* `mtic rt,$0` writes CP0 Status bit 0 with `rt & 1` and sets the latch
  mirror to the same value; no CP0 readback hazard is raised.
* `mfic rt,$0` returns Status bit 0. The MFC0 Status readback hazard does not
  gate it: hardware showed the value at zero distance after an MTC0 Status.
* every admitted `MTC0 Status` form (reboot mask, InterruptMan IM forms) keeps
  the mirror equal to Status bit 0 after the write.
* a mirror that disagrees with Status bit 0 at an MFIC/MTIC is an
  `InvalidCpuState` fault, never repaired.
* the handoff must seed `interrupt_control` equal to `status & 1`; the parser
  rejects a missing or disagreeing seed.
* the compiled tier stages the same Status bit-0 write with the latch mirror
  and commits both together; the cosim checkpoint compares the profile field.
* the delivery predicate `interrupt_requested_known` is unchanged in code and
  reduces to `Status.IE && !EXL && !ERL && (Cause.IP & Status.IM)` because
  the mirror equals Status.IE.

## Canonical replay

[MTIC-STATUS-IE-INTEGRATION-20260912.json](reference-results/MTIC-STATUS-IE-INTEGRATION-20260912.json):
the KIRK handoff plus the one profile line stops at the same
`guest_interrupt_delivery_required` at PC `0x88025e7c` after 20,647,468
instructions, twice byte-identical (report `a3ffc41c…`). Against the
profile-off control (`7bd90d16…`, unchanged) the only differences are the
profile fields, the handoff digest, and CP0 Status bit 0 reading 1 wherever
the latch is enabled - `0x00008601` at the stop, matching hardware's
`0x00088601` behind an enabled latch. No GPR, memory or device field differs.

## Limits

Measured `mtic` inputs 0/1 and Status writes that differ from the read value
in bit 0 only, with `EXL = ERL = 0` and `Cause.IP = 0`. Delivery through
`Cause.IP2`, `EBase` entry, the handler and `eret` are group B
(`beads-tud.23.3`). User mode, the Media Engine, reset state and the
PSP-1000 6.60 vs guest 6.61 boundary remain open. Passes no Step 7 gate.
