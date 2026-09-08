# CP0 Status bounded reboot-mask and InterruptMan IM tranche

This note records the exact `MTC0 Status` behavior admitted by the CPU
interpreter while broader `HW-CP0-001` Status behavior remains open.

## Accepted InterruptMan mask and readback profile, 2026-09-08

The opt-in `interruptman-main-cp0-status-im-v1` profile is accepted for the
actual 6.61 InterruptMan Status path. Root independently ran the public
Status-on checkpoint twice from source revision
`fbbb4142d0157f2ea1ff8811b0913d35a08bf40b` with dirty working-tree state; both
runs produced identical report and identity bytes. Report SHA-256:
`87f1f1dd0ec5326b9d58622b3cc7987d36300eb3c336e1f6791100bc79eb83b0`.
Execution identity SHA-256:
`e3e086d2e91d7f877c3d9960ecc221cb704e394c179af9da5e33e9e70313946a`. Native
runtime SHA-256:
`3d0b56d13f5e9171d5663fe9548fd8c3391e0fa7c536bed6571a602faca916de`.

The first accepted real 6.61 Status write is `MTC0 a3,Status` at `0x88023ef4`,
word `0x40876000`, requesting `(old & 0xffff00ff) | 0x400`. The actual
InterruptMan PRX SHA-256 is
`0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f`; loaded
text begins at `0x88022d00`, from file offset `0xc0`. Root verified file
offsets `0x12a8..0x12b4`: `40086000`, `7c087a04`, `35070400`, `40876000`. The
second word is `INS t0,zero,8,8`, clearing the IM byte; the request is therefore
the mask-and-OR form above, not an OR-only operation.

The following JAL calls `sceKernelEnableIntr(67)`. On its nonzero-handler path,
actual module-relative offsets `0x1964/0x1968/0x196c` are `MFC0 t7,Status`,
`OR t6,t7,s0`, and `MTC0 t6,Status`, with `s0=0x8000`. That second accepted
write is the observed first Status value OR `0x8000`.

The hardware basis is [CP0_STATUS_IM_RESULTS.md](CP0_STATUS_IM_RESULTS.md) and
[HW-CP0-STATUS-IM-20260908.json](hardware-results/HW-CP0-STATUS-IM-20260908.json):
raw size 704, SHA-256
`da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a`. The probe
measured only Status IM-byte data-path readback under an explicit disabled IRQ
latch, with entry Status `0x00088600`, Cause `0x90000020`, and IRQ latch `1`.
All rows prepared IM-zero (`0x00080000`), observed the init write
(`0x00080400`), then observed the enable write (`0x00088400`) with immediate and
4-NOP `MFC0 Status` readback. Final Status, Cause, and IRQ latch were restored.
The probe did not write Count, Compare, MMIO, cache, LL state, or arbitrary
kernel memory.

With the accepted profile enabled, the public boot now reaches `MTC0 zero,Count`
at `0x88023f00`, word `0x40804800`, after **13,780,433 retired instructions /
14,084,801 Main active cycles**. Main Status is `0x00008400`, Cause is
`0x00000000`, the Status readback hazard marker is clear, LL is invalid, and the
interrupt-control latch is valid and disabled. All 32 KIRK transactions
complete. The next reached issue is Count writes and required Compare/timer
behavior (`beads-tud.29`); full step 6 is still unfinished.

The runtime integration record will be
`docs/reference-results/STATUS-IM-INTEGRATION-20260908.json`. Root is still
validating the C++ tests, so this note records the accepted public checkpoint and
hardware evidence without claiming full test-suite completion.

## Historical/profile-off boundary

Without `-StatusImProfile`, the earlier profile-off run in
`build-recovery/boot-status-final-off-root-v2` still reproduces report SHA-256
`377dabdeb41dbeb078dc3a7ba70f52d50fdd3d9ef5316df4ac6a6b894ce4c33a` and stops
at `MTC0 a3,Status` at `0x88023ef4`. That boundary is retained as historical
regression evidence; it is no longer the current Status-on frontier.

## Admitted operations

The default/profile-off interpreter path still accepts only the pre-kernel
reboot handoff write:

- executing on the Main core;
- raw `Status.KSU` bits are `0` before the write and remain `0` after it;
- the instruction is not in a branch delay slot;
- no LL reservation is valid;
- `Cause.IP[7:0]` has no pending bit set;
- the requested value is exactly `old_status & 0xffbffff9`.

That raw reboot sequence reaches this exact instruction at `0x88600018`:

```text
mfc0  k0,Status
lui   k1,0xffbf
ori   k1,k1,0xfff9
and   k0,k0,k1
li    k1,0
or    k0,k0,k1
mtc0  k0,Status
```

uOFW's reboot source expresses the same operation as
`mtc0(mfc0("Status") & 0xFFBFFFF9, "Status")`. With the current synthetic
handoff seed `Status=0`, the write request is also `0`, so it satisfies the
guarded form without creating a readback hazard or granting arbitrary no-op CP0
writes.

With `-StatusImProfile interruptman-main-cp0-status-im-v1`, the interpreter also
accepts the two source-backed InterruptMan IM-byte forms on the Main core:

- `MTC0 a3,Status` for `(old & 0xffff00ff) | 0x400` at `0x88023ef4`;
- `MTC0 t6,Status` for `old | 0x8000` in the `sceKernelEnableIntr(67)` path.

Both forms remain bounded by the captured profile: kernel mode, no branch delay
slot, no live LL, no pending exception/IP bit, and a valid disabled
interrupt-control latch. The accepted readback scope is only the measured
Status data path at immediate and 4-NOP spacing for those IM-byte transitions.
It does not admit arbitrary Status masks or imply an IRQ-delivery rule.

On retirement, the interpreter writes the requested Status word, updates
`pending_exception` from the resulting `EXL|ERL` bits, advances linearly, and
uses the accepted profile evidence to avoid carrying a stale local Status
readback hazard for the measured IM-byte forms. It does not clear LL state and
does not jump.

## Evidence basis

The MIPS32 privileged-resource architecture defines CP0 access as available in
kernel mode, defines Status as a required read/write register, and defines
`BEV`, `ERL`, `EXL`, and `IE` as Status fields. The ISA definition of `MTC0` is
the register transfer from a GPR to a CP0 register; implementation-specific or
reserved Status details are not filled in from that generic statement.

The reboot handoff mask clears `BEV`, `ERL`, and `EXL` and preserves the rest.
The Status IM profile is based on actual PSP-1000 hardware rows for the two
InterruptMan-owned IM-byte transitions and on the real 6.61 caller/callee source
path that reaches them. In the guarded contexts above, there are no pending
interrupt bits, no live LL reservation, no delay-slot EPC/BD interaction, and no
raw KSU transition.

Primary references:

- [CP0_STATUS_IM_RESULTS.md](CP0_STATUS_IM_RESULTS.md): accepted Status IM
  capture summary and limits.
- [HW-CP0-STATUS-IM-20260908.json](hardware-results/HW-CP0-STATUS-IM-20260908.json):
  lossless raw hardware result record, raw SHA-256
  `da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a`.
- MIPS32 Privileged Resource Architecture, revision 2.50: CP0 usability in
  kernel/debug mode; Status register field definitions; Status `BEV`, `ERL`,
  `EXL`, and `IE`; CP0 interrupt-state hazards and EHB.
- MIPS32 Instruction Set, revision 6.06: `MTC0` transfers a GPR value to a CP0
  register and leaves implementation-specific CP0 register behavior to the
  privileged-resource definition.
- `refs/uofw/src/reboot/main.c`: reboot handoff Status mask
  `mfc0("Status") & 0xFFBFFFF9`.
- `refs/uofw/src/kd/interruptman/interruptman.c` and
  `refs/uofw/src/kd/interruptman/start.S`: InterruptMan Status IM source path,
  interrupt 67 setup, and Count/Compare follow-on path.

## Open limits

`HW-CP0-001` still owns broader Status behavior:

- arbitrary Status bit writability and masks;
- Status writes on the Media Engine;
- writes with raw `KSU != 0` before or after;
- writes in a delay slot;
- writes with a live LL reservation;
- writes while a previous unprofiled `MTC0 Status` still has unresolved local
  readback timing;
- writes while any `Cause.IP` bit is pending;
- interrupt acknowledgement/delivery ordering after Status changes;
- readback spacings and hazard-clear mechanisms outside the measured immediate
  and 4-NOP IM-byte rows.

The MIPS32 hazard section classifies `MTC0 Status` changes to interrupt-state
fields as hazards; the generic MIPS Release 2 answer is an explicit EHB
mechanism, while Release 1 has no architectural bound. That is MIPS evidence,
not a claim that Allegrex implements EHB or that Allegrex `SYNC` is an EHB
substitute. Emulator agreement must not be used to broaden the accepted profile.

Count writes, Compare, and timer interrupt behavior are outside this Status
profile and are the next reached runtime dependency.
