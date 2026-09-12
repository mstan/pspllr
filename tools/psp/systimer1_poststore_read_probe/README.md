# SYSTIMER1 post-store data-read probe

This kernel PRX snapshots SYSTIMER1 at `0xbc500010`, `+8`, and `+c`; writes the
firmware initialization prefix `0x80000000`, `0xffffffff`, `0xffffffff`; reads
its data word; then restores each snapshot and immediately reads it back. It
finally reads the data word. The record retains raw entry/final CP0 Status,
Cause, and MFIC latch values and has a FNV-1a structural checksum.

The reviewed leaf makes exactly six MMIO stores: the three initialization
stores and the three snapshot restores. It does not write Count, Status, the
interrupt-control latch, or any other CP0 register, and uses no CACHE or LL/SC.
Static inspection rejects all unapproved loads/stores and output paths. It
writes one exclusive raw record to
`host0:/psprecomp_systimer1_poststore_read_v1.bin` and owns no persistent
resource.

Build from an isolated source copy with PSPDEV:

```powershell
C:/Windows/System32/wsl.exe -- bash -lc 'export PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev; export PATH="$PSPDEV/bin:$PSPDEV/psp/bin:$PATH"; cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/systimer1_poststore_read_probe; make -B all inspect test PROFILE=../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json'
```

Do not stage or load the PRX. Static inspection is evidence about the build,
not a hardware result.