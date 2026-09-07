# CP0 Count activity probe

This kernel PRX compares `sceKernelDelayThread(10000)` while no owned worker thread exists against the same delay while an owned lower-priority worker thread busy-loops. It writes one exclusive host0 record: `host0:/psprecomp_cp0_count_activity_v1.bin`.

The probe is read-only with respect to Count, Compare, clocks, and MMIO. It uses one literal raw `mfc0 Count` helper, `sceKernelGetSystemTimeWide`, read-only CPU/bus frequency queries, and ThreadMan services to create/start/wait/terminate/delete its own worker thread.

The worker is requested at numeric priority `parent_priority + 1`, which is lower scheduling priority than the caller under PSPSDK's priority convention. The caller records four baseline delay rows before creating the worker, then four worker-active delay rows, then sets an owned volatile stop flag and waits for only that thread to end. The worker also has a fixed 0x01000000-iteration budget so it can exit without relying solely on the parent. If wait/terminate/delete cannot prove that the owned thread is dead and deleted, the record marks cleanup incomplete and `module_stop` refuses unload while the owned UID remains live.

The normalizer preserves absolute Count and SystemTimeWide values. It records non-fatal anomalies for non-monotonic SystemTime brackets, non-positive signed frequency readings, frequency changes, failed delay status, worker iterations during baseline rows, missing worker progress during active rows, worker priority mismatches, and incomplete cleanup, max-budget worker exits, and unchanged/bad thread ownership. It does not assert a Count rate or halt/idle semantics.

Build from an isolated copy with the installed WSL PSPDEV toolchain:

```powershell
C:/Windows/System32/wsl.exe -d Ubuntu -- bash -lc 'cd /mnt/f/Projects/psprecomp/psp-probe-host/cp0-count-activity-20260907-01/source && export PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev && export PATH="$PSPDEV/bin:$PSPDEV/psp/bin:$PATH" && make clean all inspect test PROFILE=../../../psprecomp/docs/hardware-results/PSP-1000-660ME-20260728.profile.json'
```

The isolated package also needs sibling helper files under `../llsc_local/` and `../metadata_handshake/`, as listed in `SOURCES`.

Do not load this package on hardware until the linked ELF inspection has been independently reviewed.
