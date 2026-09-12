# SYSTIMER0 post-store read probe

This kernel PRX is a bounded measurement package for the SYSTIMER0 block at
`0xbc500000`. Its leaf captures raw entry Status, Cause, and interrupt latch;
reads the original 32-bit words at `+0`, `+8`, and `+c`; performs the firmware
sequence `sw 0x80000000,+0; sw -1,+8; sw -1,+c`; then reads `+0`.

The leaf restores each captured original raw word to its matching address before
it can return. It records the three write constants, the post-store read, each
restoration value attempted, its immediate readback, all three values after the
restoration sequence, and raw final Status, Cause, and interrupt latch. It does
not write CP0 Count, Status, or the interrupt latch.

The static inspector requires the complete ordered store stream: exact record
stores, the three firmware stores only to `0xbc500000/+8/+c`, and the three
restoration stores only to those same addresses using the original-value
registers. It rejects other loads or stores, CP0 writes, interrupt-control
writes, CACHE, LL/SC, alternate control transfers, and output paths other than
one exclusive `host0:` raw file.

Build and inspect from WSL with PSPDEV:

```powershell
C:/Windows/System32/wsl.exe -- bash -lc 'export PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev; export PATH="$PSPDEV/bin:$PSPDEV/psp/bin:$PATH"; cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/systimer0_poststore_read_probe; make -B all inspect test PROFILE=../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json'
```

Do not stage or load the PRX. Static inspection proves the reviewed instruction
sequence in this build; it is not a hardware result. Restoration is guaranteed
only along the leaf's normal, straight-line return path. A hardware exception,
power loss, reset, or an external agent changing the block during execution can
prevent restoration or make readbacks differ. The raw record is written only
after the leaf returns, so those failures can also leave no record.
