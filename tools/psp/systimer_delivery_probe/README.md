# SYSTIMER1 firmware-delivery probe

This kernel PRX asks the firmware-owned `SysTimerForKernel` service to allocate
one timer. It makes a SYSTIMER1 claim only when `timer_id & 3 == 1`; otherwise
it records the raw allocation result, performs cleanup, and makes no source-1
claim. The previous reviewed hardware run produced timer index 1 after the
timer0-negative probe cleaned up safely, so this v4 payload is intentionally
bound to that owned instance and does not touch firmware-owned timer0. For
timer 1 it sets one bounded compare callback, starts counting,
spins for a bounded wait, and records the first and last callback's raw
arguments plus read-only Status, Cause, and interrupt-latch context.

The source basis is uOFW `src/kd/systimer/systimer.c`: `g_timerCB.SYSTMR[1]`
uses `HW_TIMER_1` and `SCE_SYSTIMER1_INT`. In the PSP interrupt numbering used
by this Step 7 work, that is SYSTIMER1 interrupt 16. This probe only qualifies
that exact allocated instance. It does not infer SYSTIMER0 delivery, any other
timer instance, scheduler rate, or cross-instance behavior.

It neither accesses timer/INTC MMIO nor writes CP0 Count, Status, Cause, or the
interrupt latch. The callback captures those three CPU values with read-only
instructions. Every exit after a successful allocation attempts cleanup in
this order: clear handler, stop, free. The raw record retains each return value
and both cleanup masks. A callback returns zero so firmware requests a single
bounded delivery; module-start cleanup still owns the resource.

Failure records remain evidence, not delivery claims. The payload initializes
unattempted API return fields with `0x80000000`, preserves the first failing
stage/result, and keeps cleanup return values separate from callback
observations. The normalizer only sets `delivery_observed` when the record is
structurally valid, the allocated timer is SYSTIMER1, setup succeeds, the
callback timer ID and common pointer match the allocation and record, exactly
one callback is observed, cleanup completes, and host0 open evidence is
consistent. Callback Cause may already reflect firmware acknowledgement or
handler-side state by the time the probe reads it, so it is retained as
context rather than an acknowledgement timing claim.

`module_stop` refuses unload unless the lifecycle state proves no timer or
callback can remain retained and the host0 write path did not report failure.
The host lifecycle test compiles the module code with mocked firmware APIs and
checks allocation failure, setup failure, each cleanup failure, I/O failure,
callbacks during start/wait, and stop refusal.

The normal PSPSDK `pspsystimer.h` declarations use legacy NIDs and a no-argument
callback. This probe deliberately uses uOFW-compatible local declarations.
`systimer_660.nidmap`, sourced from the uOFW 6.60/6.61 export table, remaps the
linked PSPSDK stubs. The static inspector checks the final ELF **and PRX** for
the five current SysTimer NIDs, exact read-only callback context instructions,
record object size, import call counts, and every legacy NID before execution.

Build and inspect from an isolated source copy:

```powershell
C:/Windows/System32/wsl.exe --cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/systimer_delivery_probe --exec /usr/bin/env PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev PATH=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/bin:/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin make -B all inspect test PROFILE=../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
```

Do not stage or load it until static inspection is independently reviewed and
PSPLink hostfs is responsive. The host must preserve the raw exclusive record
`host0:/psprecomp_systimer1_delivery_v1.bin` before normalizing it.
