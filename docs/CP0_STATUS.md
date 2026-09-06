# CP0 Status bounded reboot-mask tranche

This note records the exact `MTC0 Status` behavior admitted by the CPU
interpreter while `HW-CP0-001` remains open.

## Admitted operation

The interpreter accepts only this runtime shape:

- executing on the Main core;
- raw `Status.KSU` bits are `0` before the write and remain `0` after it;
- the instruction is not in a branch delay slot;
- no LL reservation is valid;
- `Cause.IP[7:0]` has no pending bit set;
- the requested value is exactly `old_status & 0xffbffff9`.

On retirement, the interpreter writes that requested Status word, updates
`pending_exception` from the resulting `EXL|ERL` bits, advances linearly, and
marks CP0 Status readback timing as unqualified only if the Status value
actually changed. It does not clear LL state and does not jump.

The raw reboot sequence reaches this exact instruction at `0x88600018`:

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
guarded form without creating a readback hazard or granting arbitrary no-op
CP0 writes.

## Evidence basis

The MIPS32 privileged-resource architecture defines CP0 access as available in
kernel mode, defines Status as a required read/write register, and defines
`BEV`, `ERL`, `EXL`, and `IE` as Status fields. The ISA definition of `MTC0`
is the register transfer from a GPR to a CP0 register; implementation-specific
or reserved Status details are not filled in from that generic statement.

The accepted mask clears `BEV`, `ERL`, and `EXL` and preserves the rest. In the
guarded context above, there are no pending interrupt bits, no live LL
reservation, no delay-slot EPC/BD interaction, and no raw KSU transition. That
lets the interpreter implement only the source-backed register update and the
already-modeled `pending_exception == (Status.EXL || Status.ERL)` invariant.

## Open limits

`HW-CP0-001` still owns:

- arbitrary Status bit writability and masks;
- Status writes on the Media Engine;
- writes with raw `KSU != 0` before or after;
- writes in a delay slot;
- writes with a live LL reservation;
- writes while a previous `MTC0 Status` still has an unresolved local readback
  hazard;
- writes while any `Cause.IP` bit is pending;
- interrupt acknowledgement/delivery ordering after Status changes;
- the Allegrex mechanism that clears CP0 Status readback hazards.

The MIPS32 hazard section classifies `MTC0 Status` changes to interrupt-state
fields as hazards; the generic MIPS Release 2 answer is an explicit EHB
mechanism, while Release 1 has no architectural bound. That is MIPS evidence,
not a claim that Allegrex implements EHB or that Allegrex `SYNC` is an EHB
substitute. Therefore any later `MFC0 Status` while the local hazard marker is
set fails closed until a hardware-backed or primary-source clear path is added.
Exception entry does not clear this local marker; no current primary source
qualifies exception entry as an Allegrex Status readback-hazard boundary.

This implementation is an architectural/source-supported acceptance of the
pre-kernel reboot handoff write. It is not a hardware resolution of
`HW-CP0-001`, and emulator agreement must not be used to broaden it.

Primary references:

- MIPS32 Privileged Resource Architecture, revision 2.50: CP0 usability in
  kernel/debug mode; Status register field definitions; Status `BEV`, `ERL`,
  `EXL`, and `IE`; CP0 interrupt-state hazards and EHB.
- MIPS32 Instruction Set, revision 6.06: `MTC0` transfers a GPR value to a CP0
  register and leaves implementation-specific CP0 register behavior to the
  privileged-resource definition.
- `refs/uofw/src/reboot/main.c`: reboot handoff Status mask
  `mfc0("Status") & 0xFFBFFFF9`.
