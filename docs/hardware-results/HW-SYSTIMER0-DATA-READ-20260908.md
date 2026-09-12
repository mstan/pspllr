# SYSTIMER0 data-word read capture, 2026-09-08

The reviewed `psprecomp-systimer0-data-read-v1` PRX was built and statically
inspected from the frozen capture source, then loaded once on the PSP-1000 as
UID `0x0405EF1D`. Its leaf contains four `lw` reads from `0xbc500000`, no
SYSTIMER0 stores, no Count writes, no interrupt-latch writes, and no CACHE or
LL/SC operations. It stopped and unloaded successfully.

The frozen PRX SHA-256 is
`1675f67b9f534c9735e3c01de5f17b291897f09745c2be5c8c52c349610a53ae`.
The static-inspection JSON SHA-256 is
`64d82d186b614a5cd7b34c9c34afc9e24e527d4a89e614d608ab6453292c4d5d`.
The raw record is
`F:\Projects\psprecomp\psp-probe-host\systimer0-data-read-20260908-01\psprecomp_systimer0_data_read_v1.bin`,
332 bytes, SHA-256
`c12a52bc87bb8078c05e0e13e78bb2b720573cb01eae25f1739a34d56d5879f4`.
PSP version, module-list, and memory-info responses were byte-identical before
load and after unload.

All four reads returned `0x00000000`: an immediate read, reads after 64 and
4,096 NOPs, and a final read. Their Count brackets were 38, 85, and 37 ticks.
Status (`0x00088601`), Cause (`0x90000020`), and the interrupt-control latch
(enabled) were unchanged.

This establishes an observed zero at the SYSTIMER0 data word under the recorded
PSPLink kernel context. It does not establish reset state, the value after the
firmware's initialization stores, counter behavior, frequency, prescaler
semantics, source routing, masking, acknowledgement, or interrupt delivery.
This record does not by itself establish post-store behavior. That behavior is
separately measured by the exact write/read/restore capture in
[HW-SYSTIMER0-POSTSTORE-READ-20260908.md](HW-SYSTIMER0-POSTSTORE-READ-20260908.md).
