# SystemTime direct-rate probe

This kernel PRX is payload v2 for the SystemTime read tool. It keeps the v1 raw
format parseable, but the built module now writes only the new exclusive output
`host0:/psprecomp_systemtime_rate_v2.bin`.

The probe records repeated direct reads from `0xbc600000` without programming
SystemTime alarms or any SYSTIMER resource. Each row brackets the tested interval
with `sceKernelGetSystemTimeWide`, records firmware CPU/bus frequency queries,
and captures two direct samples. Each direct sample is `CP0 Count`, `lw
0xbc600000`, `CP0 Count`, then read-only Status, Cause, and interrupt-control
latch snapshots. The interval set is three repeats of busy-loop 1000, busy-loop
10000, `sceKernelDelayThread(1000)`, and `sceKernelDelayThread(10000)`.

The assembly helper contains the only direct SystemTime load. It contains no
`mtc0`, `mtic`, CACHE, LL/SC, or MMIO store. The C payload uses only ThreadMan,
Power, module identity, and host0 file APIs; it does not allocate or program any
timer. Host0 open/write/close failures are returned from `module_start`; a
complete raw record is required before the normalizer can report any rate
claim.

The normalizer preserves every raw row, including partial rows and operation
failures. It only marks multi-interval direct-rate evidence usable when the v2
record identity matches the manifest, all rows completed, no fatal stage is set,
frequency readings are positive and stable, all operation statuses are zero, and
multiple delay rows show direct `0xbc600000` deltas matching the enclosing
SystemTimeWide deltas within the recorded tolerance. It does not claim reset
epoch, exact syscall latency, alarm behavior, interrupt acknowledgement, or a
rate fitted from one interval.

Build from the source directory with the pinned PSPDEV toolchain:

```powershell
C:\Windows\System32\wsl.exe --cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/systemtime_read_probe --exec /usr/bin/env PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev PATH=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/bin:/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin make -B all inspect test PROFILE=../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
```

Do not stage or load it until static inspection has been independently reviewed.
