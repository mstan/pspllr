# SYSTIMER0 data read probe

This kernel PRX records four raw reads from the SYSTIMER0 data word at
`0xbc500000`, bracketed by CP0 Count reads. The leaf does not write MMIO,
Count, the interrupt-control latch, or Status. It retains the raw entry and
final Status, Cause, and MFIC latch values in a FNV-1a checksummed record;
normalization reports those observations without altering them.

The leaf sequence is `Count, lw 0xbc500000, Count`; the same triple after 64
NOPs; the same triple after 4,096 NOPs; then `Count, lw 0xbc500000`. Its only
stores use the supplied record pointer. It writes one exclusive raw record to
`host0:/psprecomp_systimer0_data_read_v1.bin` and owns no persistent resource.

The static inspector accepts only four `lw $t2,0($t1)` instructions and the
sole `lui $t1,0xbc50` construction. It rejects every other load, any store
outside the record pointer, CP0 writes, interrupt-control writes, CACHE, and
LL/SC. The host fixtures mutate each of those constraints, corrupt the address,
checksum, delays, and source digest, and require rejection. Source identity is
the SHA-256 of sorted logical source names and contents, so it is stable across
checkout paths and source-argument ordering.

Build from an isolated source copy with PSPDEV:

```powershell
C:/Windows/System32/wsl.exe -- bash -lc 'export PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev; export PATH="$PSPDEV/bin:$PSPDEV/psp/bin:$PATH"; cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/systimer0_data_read_probe; make -B all inspect test PROFILE=../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json'
```

Do not stage or load the PRX. Static inspection is evidence about the build,
not a hardware result.
