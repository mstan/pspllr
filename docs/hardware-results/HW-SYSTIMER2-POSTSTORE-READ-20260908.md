# SYSTIMER2 post-store data-word capture, 2026-09-08

The reviewed `psprecomp-systimer2-poststore-read-v1` PRX was built and
statically inspected from frozen source, then loaded once on the PSP-1000 as
UID `0x0405EF5F`. Its leaf snapshots `0xbc500020`, `+8`, and `+c`; writes
`0x80000000`, `0xffffffff`, and `0xffffffff`; reads the data word; and restores
each snapshot with readback. It writes no CP0 Count, Status, or
interrupt-control latch values, and uses no CACHE or LL/SC. It stopped and
unloaded successfully.

The frozen PRX SHA-256 is
`0efcb31a499ff683337d07519c7828c0db3a59f6f3e8f75b05202e911389a6f1`.
The critical leaf is 46 words, SHA-256
`30b3ccd3ce5e716dbf19a339910c3f890003eaac1b1c7a0cb3f5241371f3c573`.
The static-inspection JSON SHA-256 is
`4430c42683bcd9e5548e7492374edaa6f15ef5c58827af74f1c76cc463224570`.
The raw record is
`F:\Projects\psprecomp\psp-probe-host\systimer2-poststore-read-20260908-01\psprecomp_systimer2_poststore_read_v1.bin`,
332 bytes, SHA-256
`ada942612df1f665176a2ee6a0684a0fdfd232c1fe94718b66ea8ecfa229c0e2`.

The snapshot was data `0`, numerator `0xffffffff`, and denominator
`0xffffffff`. The post-store data-word read was `0`. All three restore
readbacks and final values matched the snapshots. Status (`0x00088601`), Cause
(`0x90000020`), and the interrupt-control latch (`1`) were unchanged. PSP
version, module-list, and memory-info responses were byte-identical before
load and after unload.

This qualifies the exact SYSTIMER2 initialization sequence and one data-word
zero read in the recorded PSPLink kernel context. It does not establish general
timer rate, counter, prescaler, source, masking, acknowledgement, or interrupt
delivery behavior.
