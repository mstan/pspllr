# PSP CP0 Status reboot-mask probe

This `HW-CP0-001` kernel PRX measures only the exact first reached reboot
operation: `Status := entry_status & 0xffbffff9`. It reads Status, derives
that value from the entry read, writes it once, reads it, restores the exact
entry value, reads it, and restores the entry value again. Observations stay
in registers until both restores have occurred. It does not write arbitrary
Status values or perform a per-bit sweep.

A capture only describes bits active in that entry Status value and exercised
by this exact transformation. It does not prove writability of unexercised
bits or qualify arbitrary `MTC0 Status` writes. A mismatched final restore is
recorded as `capture_rejected_restore_mismatch` and blocks acceptance.

The four NOPs after each write only provide a fixed observation interval; they
do not prove that every transient Status effect has ended. The payload makes
no conclusion about an interrupt pending or delivered during that interval.
It installs no exception handler, so an unexpected privilege or instruction
trap may produce no record and must be treated as a failed run, not evidence.

The payload writes exactly one exclusive result file:
`host0:/psprecomp_cp0_status_v1.bin`. It does not access `ms0:`, `ef0:`,
flash, idstorage, MMIO, cache instructions, LL/SC, MFIC/MTIC, ERET, SYSCALL,
or BREAK. The module is intentionally kernel-mode because the reached reboot
instruction is privileged. This package does not establish user privilege,
ERET/exception ordering, LLbit ordering, reset values, or semantics of any
Status write other than this one read-modify-write.

Build with `make all`, then inspect the artifacts before any live invocation:

```
python inspect_cp0_status_probe.py --elf psprecomp_cp0_status.elf --prx psprecomp_cp0_status.prx --manifest psprecomp_cp0_status.manifest.json --profile ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json --output static-inspection.json main.c status_sequence.S exports.exp Makefile generate_build_id.py inspect_cp0_status_probe.py normalize_cp0_status_probe.py test_cp0_status_probe.py README.md ../llsc_local/inspect_llsc_probe.py ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
python test_cp0_status_probe.py
```

The post-link inspector pins the module identity, imports, record size,
exclusive output path, exact Status sequence, exact `0xffbffff9` mask, and
the absence of all other privileged instruction surfaces.

For a live run, follow the preservation-first PSPLink procedure in
`docs/HARDWARE_ORACLE.md`: read-only `ver`, `pwd`, plain `ls`, and `modlist`
preflight; one load; copy and normalize the output before cleanup; stop and
unload only the returned UID; then confirm both probe absence and a responsive
`ver`. Do not reset, reboot, relaunch PSPLink, or attempt recovery after a
failed load. A completed record is evidence only for this exact kernel-mode
operation on its recorded profile.
