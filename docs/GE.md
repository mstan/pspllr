# Graphics Engine contract

The GE is a bus master over physical RAM/VRAM. It never reads a CPU's private
dirty D-cache line. Display-list commands and textures become visible through
the same cache contract as DMA and KIRK.

The control plane owns list fetch, BASE/OFFSET address formation,
JUMP/CALL/RET, SIGNAL/FINISH/END, stall addresses, interrupts, transfers, and
clears. The display controller independently owns scanout and vblank/hblank
timing. VRAM mirror behavior is part of the physical map rather than a host
renderer convenience.

Conformance is staged: CPU framebuffer scanout, list/control behavior,
untextured primitive state, then complete software rasterization. Exact
framebuffer hashes from hardware microtests gate defined stages. Native GPU
acceleration is a later optimization and remains checked against the software
path.

GE dump replay is a permanent interface. One captured command stream and its
defined input buffers can run against the PSPrecomp software GE, an independent
software renderer, and hardware-derived expected buffers. Ring records include
fetch address, command, list state, physical generation, cycle, and interrupt
effects.

Hardware microtests for command edges, VRAM mirrors, GE interrupts, and display
timing are queued as `HW-MEM-001`, `HW-GE-001`, `HW-GE-002`, and
`HW-DISPLAY-001` in
`HARDWARE_ORACLE.md`. Software GE structure, replay,
renderer comparison, and test-owned display-list construction do not wait for
the device; only uncovered or disputed semantics do.

The current pre-M4a implementation owns a 2 MiB VRAM backing with primary and
second linear views, while both swizzled views reject before effects. A narrow
RGB565/RGB5551/ABGR8888 scanout turns the 480x272 visible area into deterministic
binary PPM bytes, and a controller shell now latches validated framebuffer
descriptors before scanning physical VRAM. Tests prove dirty CPU D-cache writes
do not appear in that display-visible backing until explicit writeback/drain.
The controller accepts only guest framebuffer requests that resolve to linear
VRAM aliases and models immediate versus pending next-frame set-buffer
visibility at an explicit boundary. Runtime harnesses use the same controller
through a `MachineMemory`-backed display surface instead of open-coded physical
VRAM views. That surface also exposes immediate and pending guest-visible
framebuffer query state for a future display import and tracks PSP LCD mode 0
at 480x272. A narrow runtime import-service shim handles
`sceDisplaySetMode`, `sceDisplayGetMode`, `sceDisplayWaitVblankStart`,
`sceDisplaySetFrameBuf`, and `sceDisplayGetFrameBuf` against that state. The
vblank wait advances only the explicit frame boundary, not timed vblank
emulation. The
loader-interpreter session can now service an exact pending import and resume
to guest `$ra`, and can route pending supported `sceDisplay` Set/GetFrameBuf
imports through the display service. A pinned real `setframebuf.prx` harness
now reaches SetMode/SetFrameBuf from the created user thread and applies the
pending framebuffer request to runtime display state. A minimal modeled
newlib `_impure_ptr`/FILE graph now carries the same path past the former
stdio dereference fault to the first host-output `sceIoOpen` from
`freopen()`, and fd-like open/allocation results carry it through the PSPSDK
heap allocation and block-head imports to the second stderr `freopen()`.
The same narrow harness now pins the following current-priority import and
`CreateThread("resched")` ABI, models the resched helper's wide system-time
return, acknowledges terminate/start imports, and reaches the first
post-resched immediate `sceDisplaySetFrameBuf`/`sceDisplayGetFrameBuf` loop
through runtime display state. The next pinned frontier is the timed-loop
system-time call carrying the queried framebuffer values in registers, and the
following sync=1 pending Set/GetFrameBuf cycle is now covered the same way.
The subsequent sync `-1` SetFrameBuf call is an expected pspautotests rejection
and is not treated as a visual framebuffer transition; the follow-up sync `-1`
GetFrameBuf rejection is pinned before the failure-report timed-loop import.
The repeated sync-mode invalid case now reaches the transcript `sceIoWrite`
frontier that precedes the Format-section display cases. Returning measured
write counts through that transcript burst reaches the first Format-section
`sceDisplaySetFrameBuf` boundary with format 0 and immediate sync, rejects it
as expected, and confirms the follow-up framebuffer query preserves the visible
ABGR8888 state. The next Format-section display cycle accepts
`sceDisplaySetFrameBuf(0x04000000, 512, 0, 1)` as pending RGB565 state and
confirms the sync=1 query reports format 0. The following report-time frontier
is modeled as the explicit frame boundary, after which the next immediate
format-0 Set/Get pair succeeds and reports visible RGB565 state. The next
pending unsupported-format probe (`fmt=4`) is rejected while preserving that
format-0 query state, and the following pending `fmt=-1` case is classified
the same way. The next real display calls restore ABGR8888 through pending and
immediate SetFrameBuf paths before the transcript reaches another `sceIoWrite`
checkpoint, the following measured write burst, and the report-time path into
the narrow 256-stride SetFrameBuf cases. Those sync 0 and sync 1 requests now
reject as invalid-size while GetFrameBuf preserves the visible 512-wide
ABGR8888 state. The pending narrow report-time path now returns to a repeated
narrow immediate SetFrameBuf frontier at the same call site, followed by a
pending RGB565 negative-stride request that rejects as invalid address and
preserves the visible ABGR8888 query state. The sibling stride `-1` pending
RGB565 request is classified the same way, and the following zero-stride
pending RGB565 request rejects as invalid size. The following stride-1
pending RGB565 request is classified the same way, followed by the same
invalid-size classification for strides `0x10`, `0x20`, `0x40`, `0x60`, and
`0x80`.
Stride `0x1c0` is also rejected as invalid size because it remains narrower
than the PSP visible width. Stride `0x1e0` is the first accepted width in
that loop and records pending RGB565 state; strides `0x200` and `0x300` now
follow the same accepted GetFrameBuf/report-time path. Stride `0x400` is
accepted the same way, followed by stride `0x800`. Stride `0x1000` is the
next measured out-of-range VRAM extent and preserves the previous pending
state after rejection; strides `0x8000` and `0x01000000` follow the same path.
The following measured path restores ABGR8888 through later pending/immediate
SetFrameBuf callsites, then services another transcript burst before the next
report-time import. The next display path accepts and reports an offset VRAM
ABGR8888 framebuffer at `0x04088000` for both immediate and pending sync.
The following immediate repeat is pinned through the same report-time path.
The shifted offset address `0x04088004` is accepted and reported as the
guest-visible framebuffer address.
Servicing that report reaches the next immediate offset address `0x04088010`,
which is accepted and reported as the exact guest-visible framebuffer address
before report time resumes at `a1=0x0881cbb0`.
The following restarted-thread cycle accepts the guest-visible VRAM mirror
address `0x44088000`, reports that exact alias through GetFrameBuf(sync=0),
and resumes report time at `a1=0x0881cbc8`.
The next restarted-thread cycle rejects the main-RAM framebuffer address
`0x08800000` with `0x80000103`, preserves the `0x44088000` alias state through
GetFrameBuf(sync=0), and resumes report time at `a1=0x0881cbe0`.
The following restarted-thread cycle rejects `0x00100000` with the same
`0x80000103` result, preserves the visible alias state, and resumes report
time at `a1=0x0881cbf4`.
The next restarted-thread cycle rejects `0x06800000` with the same preserved
alias state and resumes report time at `a1=0x0881cc10`.
Servicing that report exits the restarted framebuffer-address probes and
reaches `sceIoWrite(1, 0x08840050, 0x0d)` at `$ra=0x0880e364`.
Returning that byte count reaches the next same-callsite transcript write with
length `0x48`.
Returning the `0x48` byte count reaches the next same-callsite transcript
write with length `0x46`.
Returning the `0x46` byte count reaches the next same-callsite transcript
write with length `0x54`.
Returning the `0x54` byte count reaches the next same-callsite transcript
write with length `0x4d`.
Returning the `0x4d` byte count reaches the next same-callsite transcript
write with length `0x4b`.
Returning that `0x4b` byte count reaches another same-callsite transcript
write with length `0x4b`.
Returning the repeated `0x4b` byte count reaches the next same-callsite
transcript write with length `0x4a`.
Returning the `0x4a` byte count reaches the next same-callsite transcript
write with length `0x51`.
Returning the `0x51` byte count drains the restarted-probe transcript tail
through write lengths `0x4e` and `0x1`, then reaches
`sceKernelGetSystemTimeWide` at `$ra=0x08804de0` with `a0=0x0881cc28`.
Servicing that time import reaches the rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches and accepts
`sceDisplaySetFrameBuf(0, 512, 3, 0)`; GetFrameBuf(sync=0) reports top `0`,
stride `512`, and format `3` before report time resumes at `a1=0x0881cc38`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches and accepts
pending `sceDisplaySetFrameBuf(0, 512, 3, 1)`; GetFrameBuf(sync=1) reports
top `0`, stride `512`, and format `3` before report time resumes at
`a1=0x0881cc4c`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches late ABGR8888
restore calls at `$ra=0x08804978` (pending) and `$ra=0x08804998`
(immediate), then accepts `sceDisplaySetFrameBuf(0, 0, 3, 0)`;
GetFrameBuf(sync=0) reports top `0`, stride `0`, and format `3` before report
time resumes at `a1=0x0881cc60`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches pending
`sceDisplaySetFrameBuf(0, 0, 3, 1)` at `$ra=0x088042f0`.
Servicing that pending display-off set reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x08804314`.
Servicing that query reports top `0`, stride `0`, and format `3` before report
time resumes at `a1=0x0881cc88`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches pending
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 1)` at `$ra=0x088049f8`.
Servicing that pending restore reaches immediate
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 0)` at `$ra=0x08804a18`.
Servicing that immediate restore reaches
`sceDisplaySetFrameBuf(0, 0, 0, 0)` at `$ra=0x088042f0`.
Servicing that display-off set reaches
`sceDisplayGetFrameBuf(..., sync=0)` at `$ra=0x08804314`.
Servicing that query reports top `0`, stride `0`, and format `0` before report
time resumes at `a1=0x0881ccac`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches pending
`sceDisplaySetFrameBuf(0, 0, 0, 1)` at `$ra=0x088042f0`.
Servicing that pending display-off set reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x08804314`.
Servicing that query reports top `0`, stride `0`, and format `0` before report
time resumes at `a1=0x0881ccc4`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches pending
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 1)` at `$ra=0x08804a78`.
Servicing that pending restore reaches immediate
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 0)` at `$ra=0x08804a98`.
Servicing that immediate restore reaches
`sceDisplayWaitVblankStart` at `$ra=0x08804aa0`.
Servicing that vblank wait presents the pending frame boundary and reaches
`sceIoWrite(1, 0x08840050, 0x11)` at `$ra=0x0880e364`.
Returning that byte count reaches the next same-callsite transcript write with
length `0x46`.
Returning the `0x46` byte count reaches the next same-callsite transcript
write with length `0x44`.
Returning the `0x44` byte count reaches the next same-callsite transcript
write with length `0x57`.
Returning the `0x57` byte count reaches the next same-callsite transcript
write with length `0x55`.
Returning the `0x55` byte count reaches the next same-callsite transcript
write with length `0x47`.
Returning the `0x47` byte count reaches the next same-callsite transcript
write with length `0x45`.
Returning the `0x45` byte count reaches the next same-callsite transcript
write with length `0x1`.
Returning the `0x1` byte count exits the post-vblank transcript write burst
and reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at `$ra=0x08804de0`.
Returning the harness system time reaches `ThreadManForUser:616403BA`
TerminateThread for the resched thread at `$ra=0x08804ecc`.
Returning success from TerminateThread reaches `ThreadManForUser:F475845D`
StartThread for the same resched thread at `$ra=0x08804f78`.
Returning success from StartThread reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x088043c4`.
Servicing that query reports visible top `0x04000000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning the harness time there reaches `ThreadManForUser:616403BA`
TerminateThread for the resched thread at `$ra=0x08804ecc`.
Returning success from that TerminateThread reaches `ThreadManForUser:F475845D`
StartThread for the resched thread at `$ra=0x08804f78`.
Returning success from that StartThread reaches
`sceDisplayGetFrameBuf(..., sync=0)` at `$ra=0x08804408`.
Servicing that query again reports visible top `0x04000000`, stride `512`,
format `3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning the harness time, TerminateThread success, and StartThread success
there reaches pending `sceDisplaySetFrameBuf(0x04000000, 256, 1, 1)` at
`$ra=0x088042f0`.
Servicing that RGB5551 request rejects the narrow stride as invalid size,
preserves the visible ABGR8888 query state, and reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x08804314`.
Servicing that query reports visible top `0x04000000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time, TerminateThread success, and StartThread success there
reaches `sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x088043c4`.
Servicing that query reports visible top `0x04000000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time, TerminateThread success, and StartThread success there
reaches `sceDisplayGetFrameBuf(..., sync=0)` at `$ra=0x08804408`.
Servicing that query reports visible top `0x04000000`, stride `512`, format
`3`, then the following time/ThreadMan cycle reaches pending
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 1)` at `$ra=0x08804b18`.
Servicing that pending ABGR8888 restore reaches immediate
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 0)` at `$ra=0x08804b38`.
Servicing that immediate restore reaches `sceDisplayWaitVblankStart` at
`$ra=0x08804b40`.
Servicing that vblank reaches `sceIoWrite(1, 0x08840050, 0x24)` at
`$ra=0x0880e364`.
Returning that byte count reaches `sceIoWrite(1, 0x08840050, 0x3d)` at the
same callsite.
Returning `0x3d` reaches `sceIoWrite(1, 0x08840050, 0x3f)` at the same
callsite.
Returning `0x3f` reaches `sceIoWrite(1, 0x08840050, 0x58)` at the same
callsite.
Returning `0x58` reaches `sceIoWrite(1, 0x08840050, 0x3c)` at the same
callsite.
Returning `0x3c` reaches `sceIoWrite(1, 0x08840050, 0x3e)` at the same
callsite.
Returning `0x3e` reaches `sceIoWrite(1, 0x08840050, 0x1)` at the same
callsite.
Returning `0x1` reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time reaches `ThreadManForUser:616403BA` TerminateThread at
`$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceDisplayGetFrameBuf(..., sync=1)` at
`$ra=0x088043c4`.
Servicing that query reports visible top `0x04000000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceDisplayGetFrameBuf(..., sync=0)` at
`$ra=0x08804408`.
Servicing that query reports visible top `0x04000000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches pending
`sceDisplaySetFrameBuf(0x04088000, 512, 3, 1)` at `$ra=0x088042f0`.
Servicing that pending offset ABGR8888 set reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x08804314`.
Servicing that query reports pending top `0x04088000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceDisplayGetFrameBuf(..., sync=1)` at
`$ra=0x088043c4`.
Servicing that query reports pending top `0x04088000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceDisplayGetFrameBuf(..., sync=0)` at
`$ra=0x08804408`.
Servicing that query reports visible top `0x04000000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceDisplayWaitVblankStart` at
`$ra=0x08804ba0`.
Servicing that vblank wait reaches `sceDisplayGetFrameBuf(..., sync=1)` at
`$ra=0x088043c4`.
Servicing that query reports visible top `0x04088000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceDisplayGetFrameBuf(..., sync=0)` at
`$ra=0x08804408`.
Servicing that query reports visible top `0x04088000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceIoWrite(1, 0x08840050, 0x1e)` at
`$ra=0x0880e364`.
Returning `0x1e` reaches `sceIoWrite(1, 0x08840050, 0x3d)` at the same
callsite.
Returning `0x3d` reaches `sceIoWrite(1, 0x08840050, 0x3f)` at the same
callsite.
Returning `0x3f` reaches `sceIoWrite(1, 0x08840050, 0x53)` at the same
callsite.
Returning `0x53` reaches `sceIoWrite(1, 0x08840050, 0x3c)` at the same
callsite.
Returning `0x3c` reaches `sceIoWrite(1, 0x08840050, 0x3e)` at the same
callsite.
Returning `0x3e` reaches `sceIoWrite(1, 0x08840050, 0x43)` at the same
callsite.
Returning `0x43` reaches `sceIoWrite(1, 0x08840050, 0x45)` at the same
callsite.
Returning `0x45` reaches `sceIoWrite(1, 0x08840050, 0x1)` at the same
callsite.
Returning `0x1` exits the transcript burst and reaches
`ThreadManForUser:82BC5777` GetSystemTimeWide at `$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceDisplaySetFrameBuf(0, 512, 3, 1)` at
`$ra=0x08804bd8`.
Servicing that display-off call reaches `sceDisplaySetFrameBuf(0, 512, 3, 0)`
at `$ra=0x08804bf0`.
Servicing the sync=0 display-off call reaches
`sceDisplaySetFrameBuf(0x04000000, 512, 0, 0)` at `$ra=0x088042f0`.
Servicing that immediate RGB565 call rejects with `0x80000107` and reaches
`sceDisplayGetFrameBuf(..., sync=0)` at `$ra=0x08804314`.
Servicing that query reports display off (`top=0`, stride `512`, format `3`)
and reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at `$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 0)` at `$ra=0x088042f0`.
Servicing that immediate ABGR8888 call succeeds and reaches
`sceDisplayGetFrameBuf(..., sync=0)` at `$ra=0x08804314`.
Servicing that query reports visible top `0x04000000`, stride `512`, format
`3`, then reaches `ThreadManForUser:82BC5777` GetSystemTimeWide at
`$ra=0x08804de0`.
Returning harness time there reaches `ThreadManForUser:616403BA`
TerminateThread at `$ra=0x08804ecc`.
Returning success reaches `ThreadManForUser:F475845D` StartThread at
`$ra=0x08804f78`.
Returning StartThread success reaches `sceIoWrite(1, 0x08840050, 0x0f)` at
`$ra=0x0880e364`.
Returning that byte count reaches `sceIoWrite(1, 0x08840050, 0x54)` at the
same callsite.
Returning `0x54` reaches `sceIoWrite(1, 0x08840050, 0x4f)` at the same
callsite.
Returning `0x4f` reaches `sceIoClose(3)` at `$ra=0x08817388`.
Returning success reaches `sceIoClose(4)` at the same callsite.
Returning success from that close reaches `sceIoOpen(0x09fbfaf8, 0x602, 0x1b6)`
at `$ra=0x0880e098`.
Returning fd `3` reaches `sceIoGetstat(0x09fbfa28, 0x09fbf9d0)` at
`$ra=0x0881835c`.
Returning success reaches `sceIoLseek(3, -1, 0)` at `$ra=0x0880df18`.
Returning `-1` reaches `sceIoWrite(3, 0x08840610, 0x1)` at
`$ra=0x0880e364`.
Returning `0x1` reaches `sceIoClose(3)` at `$ra=0x08817388`.
Returning success reaches `LoadExecForUser:sceKernelExitGame` at
`$ra=0x08805624`.
Generic import dispatch, file I/O/SysMem/
ThreadMan semantics, display MMIO, and vblank timing remain absent. Scanout
exposes raw RGB visible-frame bytes directly for ABGR8888, RGB565, and
RGB5551; PPM remains a deterministic export wrapper over that payload.
Address-zero guest set-buffer requests are modeled as explicit display OFF,
matching the local pspautotests display evidence.
The integration fixture fills that buffer by executing guest Allegrex stores
through the interpreter; the exact six-word compiled slice now matches the
resulting PPM byte-for-byte and can export it after validation. Display
registers, vblank/hblank timing, remaining pixel formats, GE commands, and a
native window presenter remain unimplemented, so this checkpoint does not
satisfy M4a.
