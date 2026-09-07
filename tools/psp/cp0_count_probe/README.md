# CP0 Count probe

This kernel PRX records read-only observations for the Allegrex CP0 Count register. It does not write Count, Compare, clocks, or raw MMIO registers, and it writes exactly one exclusive host0 record: `host0:/psprecomp_cp0_count_v1.bin`.

The payload records:

- current CPU and bus frequency readings before and after the run;
- raw `mfc0 Count` triples with 0, 1, 4, and 16 explicit NOPs between reads;
- Count bracketing around `sceKernelGetCpuClockCounter`, `sceKernelGetCpuClockCounterWide`, and `sceKernelGetSystemTimeWide`;
- Count and SystemTimeWide intervals around busy loops and `sceKernelDelayThread(1000/10000)`.

The normalizer preserves absolute Count and SystemTimeWide values, derives unsigned deltas, and records non-fatal anomalies for non-monotonic SystemTime brackets, non-positive or changing frequency readings, and wrapper values outside their enclosing brackets. It does not assert a PSP Count rate. The SystemTime bracket around each syscall sandwich is wider than the raw Count bracket, and the busy-loop leaf overwrites `raw_before` after the outer SystemTime sample, so interval ratios are bounded observations rather than exact calibration. Spacing rows run with interrupts enabled; preemption and cold fetch can increase deltas.

Build from an isolated copy with the installed WSL PSPDEV toolchain:

```powershell
C:/Windows/System32/wsl.exe -d Ubuntu -- bash -lc 'cd /mnt/f/Projects/psprecomp/psp-probe-host/cp0-count-20260907-01/source && export PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev && export PATH="$PSPDEV/bin:$PSPDEV/psp/bin:$PATH" && make clean all inspect test PROFILE=../../../psprecomp/docs/hardware-results/PSP-1000-660ME-20260728.profile.json'
```

The isolated package also needs the sibling helper files copied under `../llsc_local/` and `../metadata_handshake/`, as listed in `SOURCES`; the package at `psp-probe-host/cp0-count-20260907-01` includes those helpers.

Do not load this package on hardware until the linked ELF inspection has been independently reviewed.

The Count64 wrapper is the linked PSPSDK/CFW-resolved InterruptManagerForKernel import (0x35634A64 in this package). This probe records that compatibility path; it does not assert that this NID is the exact uOFW 6.60 export spelling.
