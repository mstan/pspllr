# SYSTIMER1 pending/ack observation probe

This is a new, unexecuted Step 7 probe. It is bounded to a single firmware-owned
SYSTIMER allocation and only claims SYSTIMER1 evidence when `timer_id & 3 == 1`.
It is derived from the reviewed delivery-probe lifecycle but measures raw pending
and acknowledgement context rather than requiring callback delivery.

The payload uses SysTimerForKernel to allocate, install a handler, start, clear
handler, stop, and free the owned timer. Cleanup is still attempted for the owned
timer after restore/pre-start-latch failures before the RAM-only final record is
left behind. It does not call prescale APIs, does not
write Count, Compare, Status, Cause, latch, timer MMIO, or INTC MMIO directly,
and performs no I/O or blocking delay while the CPU interrupt latch is suspended.

The suspended region is exactly: install handler first, verify the pre-start
MFIC latch is enabled (`1`), suspend CPU IRQ latch, verify the observed latch is
`0`, call the source-backed nested-suspend `sceSTimerStartCount`, then run the
linked assembly poll loop. The poll loop reads only CP0 Count and `BC300004` until bank0
bit 16 is seen, a 1,000,000 Count elapsed budget expires, or a 1,000,000 loop
budget expires. It then captures pending/Cause/Status/MFIC snapshots, performs
exactly one `BC500014` baseTime read, re-samples, and only if bit 16 remains set
performs exactly one `BC500010` timerData read and re-samples. The probe
attempts CPU-latch restoration once on every suspended exit path, records before
and after MFIC snapshots, and only marks restoration complete when the observed
latch matches the original token. A failed restore remains inspectable, causes
`module_stop` to refuse unload, skips the post-restore callback wait, and skips
all host0 I/O. In that path the RAM record is still finalized with its structural
checksum so an external reviewer can inspect it without entering PSPLink I/O with
the CPU IRQ latch potentially disabled.

The probe refuses to arm if the pre-start latch is not `1`, if SYSTIMER1 bit 16
is already pending before start, or if the handler has already run before
suspension. The pre-start latch refusal also skips host0 I/O so the probe does
not deliberately enter PSPLink output while the original latch is disabled. It also records callback counts
before suspend, at pending capture, and before restore, so normalized pending/ack
claims require pre-handler evidence.

Raw pending/ack evidence is separate from delivery evidence. If the baseTime or
timerData read clears pending and prevents callback delivery, the raw record is
still useful; the normalizer must not require callback for pending/ack claims.
Callback Cause remains post-firmware context and is not a pre-ack IP2 proof.

Output is exclusive: `host0:/psprecomp_systimer1_pending_ack_v2.bin`.

Build and inspect from an isolated source copy:

```powershell
C:/Windows/System32/wsl.exe --cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/systimer_pending_ack_probe --exec /usr/bin/env PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev PATH=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/bin:/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin make -B all inspect test PROFILE=../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
```

Do not stage or load until independent review passes.