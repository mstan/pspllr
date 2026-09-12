# SYSTIMER3 post-store data-word capture, 2026-09-08

The reviewed `psprecomp-systimer3-poststore-read-v1` PRX was built and
statically inspected from frozen source, then loaded once on the PSP-1000 as
UID `0x04083F75`. Its leaf snapshots `0xbc500030`, `+8`, and `+c`; writes
`0x80000000`, `0xffffffff`, and `0xffffffff`; reads the data word; and restores
each snapshot with readback. It writes no CP0 Count, Status, or
interrupt-control latch values, and uses no CACHE or LL/SC. It stopped and
unloaded successfully.

The frozen PRX SHA-256 is
`de501e8ff50e9c1300c4662852a78280283f18d068c11048c73727e7898a0153`.
The critical leaf is 46 words, SHA-256
`451596a93c7e139a21e55330d83b4cbad815e140fc0575dcdf8c54fc914caef1`.
The static-inspection JSON SHA-256 is
`b22fda56faefe8f7314c6c24f467038b16175d7d08cff6559d7bd7c1afc5148b`.
The raw record is
`F:\Projects\psprecomp\psp-probe-host\systimer3-poststore-read-20260908-01\psprecomp_systimer3_poststore_read_v1.bin`,
332 bytes, SHA-256
`87f435b7ef4f809f1f605f83dc66bb61534931f3f37287e96d29294645b0ea21`.

The snapshot was data `0`, numerator `0xffffffff`, and denominator
`0xffffffff`. The post-store data-word read was `0`. All three restore
readbacks and final values matched the snapshots. Status (`0x00088601`), Cause
(`0x90000020`), and the interrupt-control latch (`1`) were unchanged.

This run did not record the PSP version, module-list, and memory-info baselines
used by the earlier SYSTIMER2 capture, so it does not make that broader
lifecycle claim. It qualifies only this exact SYSTIMER3 initialization sequence
and one data-word zero read in the recorded PSPLink kernel context. It does not
establish general timer rate, counter, prescaler, source, masking,
acknowledgement, or interrupt delivery behavior.
