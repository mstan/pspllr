# SYSTIMER1 post-store data-word capture, 2026-09-08

The reviewed `psprecomp-systimer1-poststore-read-v1` PRX was built and
statically inspected from frozen source, then loaded once on the PSP-1000 as
UID `0x0405EF45`. Its leaf snapshots `0xbc500010`, `+8`, and `+c`; writes
`0x80000000`, `0xffffffff`, and `0xffffffff`; reads the data word; and restores
each snapshot with readback. It writes no CP0 Count, Status, or
interrupt-control latch values, and uses no CACHE or LL/SC. It stopped and
unloaded successfully.

The frozen PRX SHA-256 is
`b2fcf580917600535cc45c87049b60ed2523f429112c0dc7792fe97d905564ef`.
The critical leaf is 46 words, SHA-256
`fc043d63c2008d158e3a33eb293eb6665805a117843bc464516dd2ea6b6570ac`.
The static-inspection JSON SHA-256 is
`50541b3714f23511451d64aa6685f9ede26597eda991fc625caf23c973c04fca`.
The raw record is
`F:\Projects\psprecomp\psp-probe-host\systimer1-poststore-read-20260908-01\psprecomp_systimer1_poststore_read_v1.bin`,
332 bytes, SHA-256
`1ea6b52ba4967dac1069d5450142730ad26523f5337b7b35ae0e51a658d4fda6`.

The snapshot was data `0`, numerator `0xffffffff`, and denominator
`0xffffffff`. The post-store data-word read was `0`. All three restore
readbacks and final values matched the snapshots. Status (`0x00088601`), Cause
(`0x90000020`), and the interrupt-control latch (`1`) were unchanged. PSP
version, module-list, and memory-info responses were byte-identical before
load and after unload.

This qualifies the exact SYSTIMER1 initialization sequence and one data-word
zero read in the recorded PSPLink kernel context. It does not establish general
timer rate, counter, prescaler, source, masking, acknowledgement, or interrupt
delivery behavior.
