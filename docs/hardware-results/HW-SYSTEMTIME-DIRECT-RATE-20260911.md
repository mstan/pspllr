# PSP-1000 direct SystemTime interval capture

The owned PSP completed the reviewed `psprecomp-systemtime-rate-v2` probe under
PSPLink 3.2.1. All twelve intervals show direct `0xbc600000` progression matching
`sceKernelGetSystemTimeWide` microsecond deltas within **0–2 ticks**. CPU/bus
frequency queries remained 222/111 MHz throughout.

| Interval | Direct deltas, three repetitions | API microseconds |
|---|---|---|
| Busy 1,000 iterations | 24, 23, 23 | 25, 24, 25 |
| Busy 10,000 iterations | 226, 227, 227 | 228, 227, 227 |
| Delay 1,000 microseconds | 1033, 1030, 1023 | 1034, 1032, 1025 |
| Delay 10,000 microseconds | 10024, 10027, 10033 | 10025, 10029, 10034 |

The [lossless normalized record](HW-SYSTEMTIME-DIRECT-RATE-20260911.json)
includes every raw byte. The first direct sample was `0xf2a2fe30`; it is a live
observation, not a cold-reset or canonical handoff seed. The parser's broad
acceptance tolerance is explicitly 5% or 100 microseconds; the table reports
the actual, much smaller observed differences. Neither establishes exact
physical instruction timing, counter reset/write semantics, alarm behaviour,
acknowledgement, or interrupt delivery.

Root independently inspected C and linked instructions, rebuilt with the
pinned Linux PSPDEV toolchain through WSL, and reproduced the static inspection
and host rejection tests. The probe performs only read-only CP0/MMIO samples,
firmware clock queries, bounded busy/delay intervals, and exclusive host0 output.
It never writes Count, Compare, Status, the interrupt latch or device registers.

| Artifact | SHA-256 |
|---|---|
| Raw, 1700 bytes | `3fd3889a02c869ef8d3bbf4823ce32d81786b5a2871ccdb7e78a35213f29877e` |
| Loaded PRX | `84bc349ff902a53188721131dd463831415a0a92441f64916b96792b2008c2f4` |
| Linked ELF | `509726ac162237adb45a0ae2489ee5db1f118dc6a3b7f5122871dfd8f85bf8ac` |
| Source bundle | `fb5d92284334db796ca50a7c934138f24eaadaeb56dcf19e0d2a2d725ef06170` |
| Device profile | `f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b` |

Frozen sources, binaries, manifest, raw capture and PSPLink logs are under
`F:\Projects\psprecomp\psp-probe-host\step7-20260911-01`, using the
`systemtime-*` names. UID `0x04083f5f` was stopped/unloaded successfully.
Pre/postflight version, module list and memory report bytes match exactly.
The raw snapshot predates write/close return values; those original sentinel
fields remain untouched, and successful shell load/cleanup is separate evidence.

Luna xhigh reviewed the host parser. Root required a second pass for missing
manifest qualification, lossless failed records and input/output alias
protection, then independently verified the corrections. This is one bounded
comparison, not an overall model quality or cost ranking.

Root also inspected the owned 6.61 `threadman.prx`, SHA-256
`0efde0b4fb4ba52e3efc997c5d4d60922e324abe412148620e7b06917d447ddd`.
At file offsets `0x113d8..0x113e4`, firmware reads `BC600000` and saves the
value in a relocated data word. At `0x11464..0x11470`, another routine loads
that data word and writes it to `BC600000`. Code VMAs are file offsets minus
`0xc0`; root's disassembly is preserved as
`build-step7-review/systemtime-source-pair-root.txt`.
This is a firmware save/restore pattern, supporting investigation of counter
reload semantics. It does not measure the hardware write effect or establish
that the earlier startup zero write resets the counter. No live capture value
has been substituted for that unresolved startup behaviour.
