# SystemTime read probe plan, 2026-09-08

This is a prepared, read-only PSP-1000 probe for the next Step 7 uncertainty.
It is not built, staged, or loaded by this record.

The canonical firmware has already demonstrated five initialization stores to
the SystemTime MMIO block at `0xbc600000`. Those literal writes can be modeled
as a bounded startup profile without assigning a reset value or time behavior.
The next needed hardware evidence is the value and progression of the readable
clock at offset zero.

The smallest probe action is a kernel PRX which, with interrupts left in their
entry state and without any MMIO writes, records these raw 32-bit values in one
packed result structure:

1. CP0 Count, then `lw` from `0xbc600000`, then CP0 Count.
2. 64 `nop` instructions, then CP0 Count, then the second load, then CP0 Count.
3. 4,096 `nop` instructions, then CP0 Count, then the third load, then CP0 Count.
4. A final CP0 Count and a final load from `0xbc600000`.

The record must retain every raw field, Status, Cause, interrupt-control latch,
build identity and a structural checksum. It must make no writes to offsets
`0x00`, `0x04`, `0x08`, `0x0c`, or `0x10`; offset `0x04` is intentionally
excluded because changing an alarm can schedule a live interrupt. The loader
may unload only the returned module UID after saving the raw record and proving
PSPLink responsiveness.

This probe can establish monotonicity and a Count-to-SystemTime observed ratio
for its exact conditions. It cannot establish reset state, precise frequency,
alarm semantics, interrupt source routing, masks, acknowledgement, or delivery.
