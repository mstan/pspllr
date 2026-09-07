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

Count remains unbound in the firmware runtime. Integration must distinguish CPU clock progress from elapsed scheduler time; the current one-cycle instruction-cost scaffold also fails the measured busy-loop timing. A complete timing model is not established by this capture. It does not qualify Count reset state, `MTC0 Count`, `Compare`, timer IRQs, user/ME perspectives, or writes to power/clock controls.
