# SYSTIMER0 post-store data-word capture, 2026-09-08

The reviewed `psprecomp-systimer0-poststore-read-v1` PRX was built and
statically inspected from frozen source, then loaded once on the PSP-1000 as
UID `0x0405EF31`. Its leaf captures the original 32-bit SYSTIMER0 words at
`0xbc500000`, `+8`, and `+c`; writes the reached firmware values
`0x80000000`, `0xffffffff`, and `0xffffffff`; reads the data word; then
restores and reads back each original word. It writes no CP0 Count, Status, or
interrupt-control latch values, and contains no CACHE or LL/SC instructions.
It stopped and unloaded successfully.

The frozen PRX SHA-256 is
`edbbe28d0e0642546e514a746ba72487164cb0f05477ca7aa147b67827aaec53`.
The critical leaf is 52 words, SHA-256
`35de053e9901149293b87fe52cd60e69a3ed8b5c0401844bd8c58e8281ed0216`.
The static-inspection JSON SHA-256 is
`c4d3a8b813a1e15be9d61608a738f3b23cbff8fb6ec28d5a5a15862099ac5b6c`.
The raw record is
`F:\Projects\psprecomp\psp-probe-host\systimer0-poststore-read-20260908-01\psprecomp_systimer0_poststore_read_v1.bin`,
324 bytes, SHA-256
`d0c10ae8a1706e0c9406996c9dc0c98875b08ec8d80c184b494f12ef95ccc46c`.

The original words were `0x00000000`, `0x00000001`, and `0x00000030`. The
post-store data-word read was `0x00000000`. Restoration attempted those exact
original words; every immediate readback and every final value matched them.
Status (`0x00088601`), Cause (`0x90000020`), and the interrupt-control latch
(`1`) were unchanged. PSP version, module-list, and memory-info responses were
byte-identical before load and after unload.

This qualifies one zero data-word read after the exact observed three-store
sequence in the recorded PSPLink kernel context. It does not establish a reset
state, free-running counter, rate, prescaler semantics, clock controls, source
routing, masking, acknowledgement, or guest interrupt delivery. The runtime
therefore uses a versioned one-shot profile that permits exactly that sequence
and one read; all broader timer behavior remains fail-closed.
