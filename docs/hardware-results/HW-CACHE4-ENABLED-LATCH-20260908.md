# CACHE4 enabled-latch negative capture, 2026-09-08

This is a rejected control experiment, not a CACHE4 behavior qualification.

The isolated `psprecomp-cache4-enabled-latch-v1` package preserved the entry
interrupt latch at `1` throughout its CACHE4 window (rather than the accepted
probe's `1/0/1` window). Root rebuilt the PRX twice from source, passed static
inspection and host fixtures, and captured it on the connected PSP-1000 via
PSPLink 3.2.1. The raw record is
`../psp-probe-host/cache4-enabled-latch-20260908-01/capture-01/psprecomp_cache4_enabled_latch_v1.bin`,
SHA-256 `2ad4007cf3c571650d8ee9a67d9ba06c25d190f25f772dda2d16ba24b4bb7bbf`.
Its UID `0x04083F7B` was stopped/unloaded successfully; version, module list,
and memory reports matched before and after.

The normalizer deliberately rejected row 40 because off-index control C did
not remain stale. The package did not record Status/Cause/pending-source state,
so it cannot distinguish cache behavior from interrupt-time interference. No
runtime admission changed as a result. A revised probe must retain Status,
Cause and source state and retry/reject interrupted rows before it can answer
the required CACHE1B enabled-latch question.