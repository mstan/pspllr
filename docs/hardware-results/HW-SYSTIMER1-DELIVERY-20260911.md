# Owned SYSTIMER1 firmware delivery, 2026-09-11

The independently reviewed and rebuilt payload v4 PRX
`af87e4322aaccd7e9462f80939feb153112e2956ffb4ecbc313d773aae72eea0`
allocated timer ID `0x00d48d3d`, instance 1, through SysTimerForKernel.
It configured compare 65535, received exactly one callback with count 65899,
cleared the handler, stopped the timer, and freed it. All API results were zero.
The raw callback context is Status `0x00088601`, Cause `0x90000000`, and
interrupt latch 1. Cause is sampled inside the firmware callback, after
possible acknowledgement; this is not a direct IP2 or acknowledgement measurement.

The 392-byte raw record SHA-256 is
`3cb7e626db9cd82ae6def8f2e9a424561de3dfb62b2b3099cb103ee21b076c62`.
The [lossless normalized record](HW-SYSTIMER1-DELIVERY-20260911.json) retains
every raw byte, callback arguments, signed return values, and cleanup masks.
The owned module UID `0x04083f37` stopped/unloaded successfully. Module list,
memory totals, and PSPLink version were identical before/after this invocation.

uOFW `src/kd/systimer/systimer.c:g_timerCB.SYSTMR[1]` selects `HW_TIMER_1`
and `SCE_SYSTIMER1_INT`; `include/interruptman.h` assigns interrupt 16.
The probe imports the actual firmware timer APIs, with current 6.60/6.61 NIDs.
It performs no direct timer/INTC MMIO and no Count, Status, Cause or latch writes.
Host lifecycle tests exercise the actual module source with mocked firmware
and I/O failures; failed cleanup or output prevents module-stop acceptance.

The initial timer0-only v3 attempt received instance 1 and correctly declined
to arm it. Raw SHA-256
`f58452dd34f1a4ab0ce43961acfaed5ef29e1641ccbc4bf57122545b2187615a`
and module UID `0x04083f23` are preserved separately. Cleanup and unload
succeeded. That initial invocation was followed by 256 fewer free kernel
bytes, with unchanged maximum free block and other partitions; the cause is
unresolved. No foreign timer/resource was freed and no PSP reset was attempted.
The subsequent timer1 and KIRK invocations did not reduce the free totals further.

All frozen sources, binaries, raw records and launch/pre/postflight logs are at
`F:\Projects\psprecomp\psp-probe-host\step7-20260911-01`.
USB hostfs must run with the served directory as its working directory and
root argument `.`; the Windows absolute path argument did not map correctly
in this Cygwin build. PSPLink clients use port 10000.

This proves API-owned SYSTIMER1 callback delivery and successful firmware
cleanup on the PSP. It establishes no timer frequency, reset epoch, raw
register acknowledgement sequence, SYSTIMER0 behavior, or canonical PSPRecomp
interrupt-delivery gate.
