# CACHE4 enabled-latch V3 capture, 2026-09-08

The PSP-1000 V3 capture accepted all 64 rows with no anomalies. It loaded PRX
`b605118ec2fd585a86bad6c83e48819c1b284cd3912e4dfde58378b9aec25fea` as
UID `0x04083f69` and stopped/unloaded successfully. The raw record is
`F:\Projects\psprecomp\psp-probe-host\cache4-enabled-latch-20260908-03\capture-01\psprecomp_cache4_enabled_latch_v3.bin`,
12,324 bytes, SHA-256 `333e1f58c0d6b3a6f5ac8c23635538efb2c0c77d5ae1cd2ebfafb006484d926e`.

V3 selected non-aliasing offsets `0x0` and `0x40` after recording its actual
critical leaf. In every row, Status/Cause/MFIC before and after CACHE4 were
identical and the latch was enabled. One selector-4 invalidated exactly the
least-recently-used resident way selected by the bare index; two consecutive
selector-4 instructions invalidated both ways; the off-index control remained
stale. PSP version, module list and memory info were byte-identical before and
after unload.

This qualifies only Main kernel, no-LL, zero TagLo/TagHi, Config I-cache span
`0x4000`, 64-byte/128-set/2-way geometry, and bare aligned index operands. It
does not qualify general I-cache operations, interrupt delivery, or INTC/timer
semantics. V2's leaf-index conflict remains a preserved negative probe result.
