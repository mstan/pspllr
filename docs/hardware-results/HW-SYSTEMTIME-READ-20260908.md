# SystemTime read capture, 2026-09-08

The reviewed `psprecomp-systemtime-read-v1` PRX was built and statically
inspected from the frozen capture source, then loaded once on the PSP-1000
as UID `0x04083F07`. Its leaf contains four `lw` reads from `0xbc600000`, no
SystemTime stores, no Count writes, no interrupt-latch writes, and no CACHE or
LL/SC operations. It stopped/unloaded successfully.

The raw record is
`F:\Projects\psprecomp\psp-probe-host\systemtime-read-20260908-01\psprecomp_systemtime_read_v1.bin`,
332 bytes, SHA-256
`08157e5c760edb90f4a708b3303997286a6b32863061b627650b1a0f77b1cf3f`.
The frozen PRX SHA-256 is
`936cf1e248baa26c3a490c34ac89462bdfb69ee46a57f5a34b0934bf3ba7082d`.
PSP version, module list, and memory-info responses were byte-identical before
load and after unload.

SystemTime values were `0x1c476d55`, `0x1c476d56`, `0x1c476dac`, and
`0x1c476dac`: non-decreasing, with observed deltas 1, 86, and 0. The first and
third brackets covered 37 Count ticks; the 4,096-NOP interval covered 18,848
Count ticks and advanced SystemTime by 86. Status (`0x00088601`), Cause
(`0x90000020`), and the interrupt-control latch (enabled) were unchanged.

This establishes a live, monotonic read at offset zero under these conditions.
It does not establish reset value, exact frequency, alarm behavior, interrupt
source routing, masking, acknowledgement, delivery, or a generic register
model. The raw record and normalized JSON retain the complete observation for
the guest-clock design.
