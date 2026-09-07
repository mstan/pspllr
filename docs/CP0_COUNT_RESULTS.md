# CP0 Count hardware results

`HW-CP0-COUNT-001-20260907` captures read-only CP0 Count behavior on the current PSP-1000 CFW clock setting. The lossless raw export is [HW-CP0-COUNT-001-20260907.raw.json](hardware-results/HW-CP0-COUNT-001-20260907.raw.json), and the independent decoded review is [HW-CP0-COUNT-001-20260907.review.json](hardware-results/HW-CP0-COUNT-001-20260907.review.json).

The captured binary record is `../psp-probe-host/cp0-count-20260907-01/capture-01/psprecomp_cp0_count_v1.bin`, size `3104`, SHA-256 `509c6bb9bccef5e123d3a5c90c36d72b9b5c7a88951517c84ab5b0b19a3a44c8`. The probe module loaded as UID `0x04064A7D` and unloaded with status `0`; pre/post module lists, memory info, and PSPLink version logs are byte-identical.

The linked PRX was `psprecomp_cp0_count.prx`, SHA-256 `28a8ac1031c08626decda5e361b9c4d63df60a7406499c1b2e9720420036caab`. Static inspection found 15 literal `mfc0 Count` words, no `mtc0`, no `CACHE`, and no LL/SC instructions. The imported Count64 wrapper is the PSPSDK/CFW-resolved `InterruptManagerForKernel` NID `0x35634A64`; this result does not assert that this is the exact uOFW 6.60 export spelling.

The power-frequency queries reported `222 MHz` CPU and `111 MHz` bus at the start, end, and every sandwich/interval frequency query. The normalizer reported no timing-quality anomalies.

Raw Count spacing observations:

| Explicit NOPs between Count reads | Observed deltas |
| --- | --- |
| 0 | `1` for all 16 adjacent deltas |
| 1 | `2` for all 16 adjacent deltas |
| 4 | `5` for all 16 adjacent deltas |
| 16 | first row `68, 69`; remaining rows `17, 17` |

The first 16-NOP row has larger deltas; cold instruction fetch or preemption are possible explanations, not isolated causes. Spacing rows run with interrupts enabled, so these rows qualify monotonic spacing behavior but do not prove a complete no-interrupt timing table.

Syscall sandwich observations:

| Wrapper | Raw Count delta range | SystemTimeWide outer delta range |
| --- | ---: | ---: |
| `sceKernelGetCpuClockCounter` | `23..157` | `0..2 us` |
| `sceKernelGetCpuClockCounterWide` | `86..281` | `1..2 us` |
| `sceKernelGetSystemTimeWide` | `145..149` | `1..2 us` |

The outer SystemTime bracket is wider than the raw Count bracket. These rows bound the syscall relationships and preserve absolute values; they are not exact call-latency calibration.

Interval observations:

| Interval | Count deltas | SystemTimeWide deltas |
| --- | --- | --- |
| Busy loop 1000 | `5001, 5001, 5001, 5001` | `24, 24, 24, 24 us` |
| Busy loop 10000 | `50001, 50001, 50001, 50001` | `228, 227, 227, 227 us` |
| DelayThread 1000 us | `11640, 7689, 31113, 7189` | `1032, 1025, 1029, 1023 us` |
| DelayThread 10000 us | `75563, 15173, 15892, 39650` | `10160, 10024, 10024, 10031 us` |

The delay rows contradict an always-on elapsed-time model such as `222 Count ticks per microsecond` while the current thread is sleeping. They do not by themselves prove exact halt gating, scheduler-idle behavior, timer interrupt behavior, or Count behavior under clock changes.

Root independently forced a byte-identical build, reviewed the linked caller and every sampling leaf, reproduced host fixtures and three linked-ELF mutation rejections, and decoded every raw header/row/tail field. All owned raw-export bytes and artifact/transport hashes match the external capture.

The initial capture left Count unbound in the firmware runtime. It requires separating CPU clock progress from elapsed scheduler time; the original one-cycle instruction-cost scaffold fails the measured busy-loop timing. A complete timing model is not established by this capture. It does not qualify Count reset state, `MTC0 Count`, `Compare`, timer IRQs, user/ME perspectives, or writes to power/clock controls.

## Activity during another runnable thread

`HW-CP0-COUNT-ACTIVITY-001-20260907` extends the first Count capture with a scheduler activity comparison. The lossless raw export is [HW-CP0-COUNT-ACTIVITY-001-20260907.raw.json](hardware-results/HW-CP0-COUNT-ACTIVITY-001-20260907.raw.json), and the decoded review is [HW-CP0-COUNT-ACTIVITY-001-20260907.review.json](hardware-results/HW-CP0-COUNT-ACTIVITY-001-20260907.review.json).

The captured binary record is `../psp-probe-host/cp0-count-activity-20260907-01/capture-01/psprecomp_cp0_count_activity_v1.bin`, size `1024`, SHA-256 `5329208d05e10245e8530bfa35fee36fac8c07473d8d404c3839fe21d0f92888`. The probe module loaded as UID `0x04064A11`. Static inspection pinned a `4088` byte PT_LOAD extent, one literal `mfc0 Count`, no `mtc0`, no `CACHE`, and no LL/SC instructions. The linked PRX SHA-256 was `13b07b2e0501b0b3972db81ae55fcb7a78b63ec3a06daaf4d21766590fe0d454`.

The transport has one correction worth preserving. The initial `modunld` command returned `0x80020138` because the module had not been stopped. The corrected `modstun` stop-and-unload command returned `0`; the final clean module list, memory info, and PSPLink version snapshots match the original pre-load snapshots byte-for-byte. The intermediate `after-*` snapshots belong to the pre-corrected unload state and are not used as the clean postcondition.

The power-frequency queries again reported `222 MHz` CPU and `111 MHz` bus. The caller priority was `32`; the owned worker was created as UID `0x0405CD1B` at priority `33`, one numeric level lower than the caller. Cleanup used the normal wait/delete path: wait status `0`, delete status `0`, no terminate call, stop flag `1`, worker exit reason `0`, and the `0x01000000` iteration budget was not exhausted.

DelayThread activity comparison:

| Mode | Count deltas over four 10 ms delays | SystemTimeWide deltas | Worker iteration deltas |
| --- | --- | --- | --- |
| No owned worker | `19709, 45646, 15924, 38899` | `10034, 10030, 10025, 10031 us` | `0, 0, 0, 0` |
| Owned lower-priority worker runnable | `2215548, 2213641, 2214523, 2213617` | `10030, 10021, 10025, 10020 us` | `144629, 147085, 145769, 147100` |

The active-worker Count ratios are `220.89..220.92` ticks per outer microsecond, near the queried `222 MHz` CPU clock. The no-worker DelayThread rows remain much lower and variable. This supports a global Main CPU activity model for Count over a current-thread-only model: Count advances while another Main thread runs during the caller's sleep.

This result does not establish exact halt or idle gating, a complete instruction timing table, reset value, `MTC0 Count`, Compare, timer IRQs, rollover, user/ME behavior, clock changes, or other clock frequencies. Interrupts remain enabled and kernel services bracket the intervals, so this is scheduler activity evidence rather than a no-interrupt cycle calibration.

The current opt-in runtime integration and its explicit functional timing/seed limits are documented in [BOOT_RECOVERY.md](BOOT_RECOVERY.md#latest-checkpoint-exceptionmanager-control-initialization-2026-09-07) and [TIMING.md](TIMING.md).
