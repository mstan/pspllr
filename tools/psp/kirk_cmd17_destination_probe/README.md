# KIRK command-17 destination probe

This kernel PRX captures the official semaphore
`sceUtilsBufferCopyWithRange` API boundary for command 17. It uses the public
synthetic valid ECDSA vector already covered by `tests/m0/kirk_ecdsa_test.cpp`.
Each of two repetitions runs four rows:

| Row | Input | Destination |
| --- | --- | --- |
| valid-null | canonical vector | literal `NULL`, size `0` |
| valid-owned | canonical vector | owned aligned payload, size `100` |
| mismatch-null | digest byte `0x28` toggled | literal `NULL`, size `0` |
| mismatch-owned | digest byte `0x28` toggled | owned aligned payload, size `100` |

The source and output buffers are each 256 bytes with a 64-byte prefix and a
guard suffix around the 100-byte service span. The raw record preserves every
before/after buffer and every exact API return in one exclusive
`host0:/psprecomp_kirk_cmd17_destination_v1.bin` record. The output file is
reserved before the first service call, so a duplicate capture refuses before
any KIRK work. It is closed on every write path, and the complete trailer is
written only after all eight calls finish.

The normalizer takes the frozen manifest alongside the raw record and requires
valid vectors to return API result `0`, digest
mismatches to return API result `5` consistently, and all source/output guard
bytes to remain unchanged. It does not treat a higher caller error mapping as
the API result. The API call establishes the firmware transport boundary and
does not measure raw KIRK register behavior or prove that a raw destination
register value is independently accepted.

The package performs only normal cache maintenance for its owned buffers. It
does not access raw KIRK or memory-controller MMIO, clocks, flash, or storage
other than the one exclusive host0 record. `module_stop` is a no-op success;
the host lifecycle test verifies reserve-before-call ordering, close, and
clean unload.

Build, inspect, and run host checks from PowerShell through the pinned WSL
devkit environment:

```powershell
wsl.exe --cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/kirk_cmd17_destination_probe --exec /usr/bin/env PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev PATH=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/bin:/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /usr/bin/make -B all inspect test
```

The generated PRX and raw record remain local build/evidence products. This
package does not stage, load, or run the module on hardware.
