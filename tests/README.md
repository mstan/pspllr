# Tests

CTest is the common entry point for unit, differential, conformance, and policy
tests. `test_source_policy.py` creates temporary Git repositories and attacks
root validation, topology, ignored/force-staged files, index-only blobs,
symlinks, binary disguises, and unfinished implementation patterns.
`test_cmake_configuration.py` proves clean target-role closure succeeds while
direct/transitive developer-oracle and unclassified imported-binary closure,
full-mode missing components, and in-source builds fail at configure time.

`m0/` exercises the locked profile projection, valid Allegrex address
segments and VRAM views, partial ISA generation/profile/readiness gates, the
PRX/corpus input boundary, and an AddressMap-differential emitted-lease gate
for cached KU0/K0 Main RAM. It executes synthetic framebuffer and four-store
bursts through narrowly generated C11 artifacts using the authoritative
compiled runtime. The framebuffer path verifies complete CPU-state and VRAM
parity plus exact ABGR8888 scanout output. The display-controller test latches
validated ABGR8888, RGB565, and RGB5551 descriptors over physical VRAM, pins guest-addressed linear
VRAM aliases plus immediate/next-frame set-buffer visibility, and proves CPU
dirty-cache writes stay invisible until explicit drain. The runtime display
surface test repeats those visibility rules through a `MachineMemory`-owned
frame boundary used by the opt-in framebuffer PRX scanout path, and checks raw
RGB visible-frame bytes against the PPM payload. It also pins address-zero
guest set-buffer requests as display OFF while preserving fail-closed handling
for unsupported nonzero framebuffer addresses. These tests now also pin
guest-visible immediate and pending framebuffer query state, including accepted
address aliases and pending-to-visible promotion, plus PSP LCD mode 0 at
480x272 as the only accepted display mode state. The same surface test covers
the minimal debug presenter, which emits a latched PSP-size RGB frame as a
directly viewable top-down 24-bit BMP diagnostic while propagating unlatched
scanout status. The display import-service
test covers the isolated `sceDisplaySetMode`, `sceDisplayGetMode`,
`sceDisplayWaitVblankStart`, `sceDisplaySetFrameBuf`, and
`sceDisplayGetFrameBuf` shims over that state, including immediate and pending
set-buffer requests, display OFF, accepted aliases, pending-frame
presentation, idle vblank waits, and invalid
mode/sync/import/output-pointer fail-closed paths. The
loader-interpreter session test now also pins exact pending-import servicing:
unmatched requests preserve `BoundaryPending`, while matched requests publish
`$v0` and resume at guest `$ra` without executing the unresolved stub. It also
pins the display dispatcher rejection path for the current non-display
ThreadMan boundary, while the supported display paths remain covered by the
display import-service test. The display PRX boundary test hash-pins real
local pspautotests `display.prx` and `setframebuf.prx`, verifies their
`sceDisplay` Set/GetFrameBuf import inventory, and proves module entry stops
at the unhandled `ThreadManForUser:446D8DE6` boundary before either fixture can
execute display calls. It also validates the exact CreateThread ABI and proves
that a strict thread-id return advances to the measured
`ThreadManForUser:F475845D` StartThread boundary. It then launches the created
`user_main` context, services the pinned common-harness frontiers, and proves
the real `setframebuf.prx` debug-screen path drives runtime display state via
actual `sceDisplaySetMode` and pending `sceDisplaySetFrameBuf` ABI calls. The
same harness now seeds the minimal newlib `_impure_ptr -> _reent ->
stdout/stderr FILE` state needed by `test_begin()`, returns fd-like
StdioForUser values, and proves the path advances past the former stdio
dereference fault to the first `freopen()` host-output `sceIoOpen` import with
pinned PC/RA/register/path evidence. It also services that open with fd `3`
and pins the PSPSDK heap allocation, block-head lookup, and second stderr
`freopen()` `sceIoOpen` boundaries, then pins the current-priority import and
real `CreateThread("resched")` ABI. It now also services the resched helper's
wide system-time return, terminate/start imports, and the first post-resched
immediate `sceDisplaySetFrameBuf`/`sceDisplayGetFrameBuf` pair against runtime
display state, then pins the next timed-loop `sceKernelGetSystemTimeWide`
boundary with the queried framebuffer values live in registers. It also covers
the next sync=1 pending Set/GetFrameBuf cycle and pins the following timed-loop
frontier, then classifies the real sync `-1` SetFrameBuf call as the expected
invalid-sync rejection. The follow-up sync `-1` GetFrameBuf rejection is also
pinned, including the next failure-report timed-loop import and live register
state. The repeated sync-mode invalid case is covered the same way, stopping at
the following `sceIoWrite` transcript frontier before the Format section. The
test now services the measured transcript write burst with byte-count returns
and pins the first Format-section `sceDisplaySetFrameBuf(0x04000000,512,0,0)`
boundary, its rejected immediate-format result, and the preserved-state
`sceDisplayGetFrameBuf` query that follows. It then reaches the
`Latched -> 565` case, services
`sceDisplaySetFrameBuf(0x04000000,512,0,1)`, and verifies
`sceDisplayGetFrameBuf(..., sync=1)` writes `fmt=0`. The following
report-time frontier now presents that pending state, allowing the next
immediate format-0 Set/Get pair to succeed and report `fmt=0`. It also pins
the following pending unsupported-format probe
`sceDisplaySetFrameBuf(0x04000000,512,4,1)`, its rejected result, and the
preserved format-0 `GetFrameBuf(sync=1)` query. The next pending `fmt=-1`
case is also rejected, preserves `fmt=0`, and reaches the following
report-time import. The path then restores ABGR8888 through pending and
immediate SetFrameBuf calls at the later callsites and reaches a pinned
`sceIoWrite(1, 0x08840050, 0x0c)` transcript checkpoint followed by the next
`sceIoWrite` lengths `0x4a`, `0x44`, `0x52`, `0x4e`, `0x4f`, and `0x1`.
It then services the report-time path and proves both immediate and pending
`sceDisplaySetFrameBuf(0x04000000,256,3,sync)` narrow-stride probes reject
with `0x80000104` while their GetFrameBuf queries preserve the visible
512-wide ABGR8888 state. Servicing the pending narrow report-time path
returns to a repeated narrow immediate SetFrameBuf frontier at
`$ra=0x088042f0`; the repeated Set/Get path is rejected the same way, then
the next pending RGB565 negative-stride request
`sceDisplaySetFrameBuf(0x04000000,-64,0,1)` rejects with `0x80000103` while
its query preserves visible ABGR8888 state; the sibling stride `-1` pending
RGB565 request is classified the same way and reaches the same stack-backed
report-time shape. The following pending RGB565 zero-stride request rejects
with `0x80000104` and also preserves the visible ABGR8888 query state; the
following stride-1 pending RGB565 request is classified the same way. The next
measured stride is `0x10`, also rejected as invalid size while preserving the
visible ABGR8888 query state. Servicing that report reaches stride `0x20`,
which follows the same rejection/query/report shape. The next serviced report
reaches stride `0x40`, again preserving visible ABGR8888 state after the
invalid-size rejection. Servicing that path reaches stride `0x60`, with the
same rejection and visible-state preservation. The next serviced report
reaches stride `0x80`, again with the same rejection/query/report shape. The
next serviced report reaches stride `0x1c0` (448), also rejected as invalid
size while preserving visible ABGR8888 state. The following stride `0x1e0`
(480) request is accepted as pending RGB565 state, and GetFrameBuf(sync=1)
reports top `0x04000000`, stride `480`, and format `0`. The same accepted
shape is now pinned for strides `0x200` (512) and `0x300` (768), with each
report-time import carrying the new stride in `t0`. Servicing the stride-768
report reaches and accepts stride `0x400` (1024) with the same query/report
shape. Servicing the stride-1024 report reaches and accepts stride `0x800`
(2048) with the same query/report shape. The following stride `0x1000` (4096)
pending RGB565 request rejects as invalid address because the visible frame no
longer fits in VRAM; its query preserves the pending stride-2048 RGB565 state.
The next measured stride is `0x8000` (32768) and follows the same
invalid-address preserved-state path. The following measured stride
`0x01000000` is rejected the same way.
Servicing that report reaches late-callsite pending and immediate ABGR8888
restore SetFrameBuf calls, then returns to a pinned `sceIoWrite` transcript
frontier. Returning byte counts through the following 22-write transcript burst
reaches the next `sceKernelGetSystemTimeWide` import with `a0=0x0881cb38`.
Servicing that report reaches and accepts an offset ABGR8888 immediate
framebuffer at `0x04088000`; its GetFrameBuf(sync=0) query reports the offset
address, stride 512, and format 3 before the next report-time import.
The following pending offset ABGR8888 Set/Get pair is accepted as well, with
GetFrameBuf(sync=1) reporting the same offset address, stride, and format.
The next cycle repeats the immediate offset ABGR8888 Set/Get pair and reaches
another success report-time import.
The following shifted immediate offset address `0x04088004` is accepted and
reported by GetFrameBuf(sync=0), preserving the exact guest address.
Servicing that report reaches and accepts the next immediate offset address
`0x04088010`; GetFrameBuf(sync=0) again reports the exact guest address,
stride 512, and format 3 before report time resumes at `a1=0x0881cbb0`.
The next restarted-thread cycle accepts the guest-visible VRAM alias
`0x44088000` and reports that exact alias through GetFrameBuf(sync=0) before
resuming report time at `a1=0x0881cbc8`.
The following restarted-thread cycle rejects the main-RAM framebuffer address
`0x08800000` with `0x80000103`, and its GetFrameBuf(sync=0) query preserves
the visible `0x44088000` alias state before report time resumes at
`a1=0x0881cbe0`.
The next restarted-thread cycle rejects `0x00100000` with the same
`0x80000103` result, preserves the visible alias state, and resumes report
time at `a1=0x0881cbf4`.
The following restarted-thread cycle rejects `0x06800000` the same way,
preserving the visible alias state before report time resumes at
`a1=0x0881cc10`.
Servicing that report exits the restarted framebuffer-address probe loop and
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
Servicing that time import reaches `sceKernelTerminateThread(3)` at
`$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches and accepts
`sceDisplaySetFrameBuf(0, 512, 3, 0)`; GetFrameBuf(sync=0) reports top `0`,
stride `512`, and format `3` before report time resumes at `a1=0x0881cc38`.
Servicing that report reaches the next `sceKernelTerminateThread(3)` frontier
at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches and accepts
pending `sceDisplaySetFrameBuf(0, 512, 3, 1)`; GetFrameBuf(sync=1) reports
top `0`, stride `512`, and format `3` before report time resumes at
`a1=0x0881cc4c`.
Servicing that report reaches the next `sceKernelTerminateThread(3)` frontier
at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches late ABGR8888
restore calls at `$ra=0x08804978` (pending) and `$ra=0x08804998`
(immediate), then accepts `sceDisplaySetFrameBuf(0, 0, 3, 0)`;
GetFrameBuf(sync=0) reports top `0`, stride `0`, and format `3` before report
time resumes at `a1=0x0881cc60`.
Servicing that report reaches the next `sceKernelTerminateThread(3)` frontier
at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches pending
`sceDisplaySetFrameBuf(0, 0, 3, 1)` at `$ra=0x088042f0`.
Servicing that pending display-off set reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x08804314`.
Servicing that query reports top `0`, stride `0`, and format `3` before report
time resumes at `a1=0x0881cc88`.
Servicing that report reaches the next `sceKernelTerminateThread(3)` frontier
at `$ra=0x08804ecc`.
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
Servicing that report reaches the next `sceKernelTerminateThread(3)` frontier
at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches pending
`sceDisplaySetFrameBuf(0, 0, 0, 1)` at `$ra=0x088042f0`.
Servicing that pending display-off set reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x08804314`.
Servicing that query reports top `0`, stride `0`, and format `0` before report
time resumes at `a1=0x0881ccc4`.
Servicing that report reaches the next `sceKernelTerminateThread(3)` frontier
at `$ra=0x08804ecc`.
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
`psprecomp-vshmain-inventory` is the first M4e VSH/XMB-adjacent probe. It
does not execute VSH code or claim an XMB boot; it seals the local 6.61
`F0/vsh/module/vshmain.prx` raw identity and parser inventory before runtime
admission work. The test pins the raw size/SHA, loadcore REL2 dialect, entry
`0x088135f0`, module name `vsh_module`, 40 import libraries, 501 function NIDs,
7 variable NIDs, and the anonymous plus `vsh` export tables. The bounded
admission probe attaches the relocated image and stops after 67 instructions at
the first VSH import boundary: `scePaf` index 3, NID `0x03b20f85`, stub PC
`0x08843010`, return address `0x0880adf0`. The same test seals `paf.prx` as
that boundary's first provider dependency: raw size/SHA, loadcore REL2 dialect,
entry `0x08837f04`, module `scePaf_Module`, 18 import libraries, 2 export
libraries, and an `scePaf` export table containing 1,078 function NIDs, 24
variable NIDs, and the first VSH boundary NID.
The same M4e probe now routes real `flash0:` asset reads through the runtime
Flash0 host-path helper. It accepts only `flash0:/vsh/resource/...` and
`flash0:/font/...`, pins the local 6.61 `topmenu_plugin.rco` and `ltn0.pgf`
identities, and fails closed for unsupported devices, unsupported Flash0
folders, traversal, and missing files.
The first non-interactive XMB visual probe is deliberately a precise no-frame
failure: after relocating and admitting `vshmain.prx`, execution reaches the
same first `scePaf` boundary after 67 instructions and the debug presenter
reports `NoLatchedFramebuffer`. This is the current visual blocker, not an XMB
boot.
The follow-up provider probe links `vshmain.prx`'s `scePaf` imports directly to
the local `paf.prx` export table before admission, then runs PAF
`module_start(0, NULL)` in the shared memory image before VSH uses its exports.
That PAF lifecycle path now covers system-time setup, total-memory sizing, two
FPL create/try-allocate pairs backed by guest RAM, interrupt-protected memset,
resume, and four `sceKernelCreateLwMutex` frontiers. With that resident PAF
state in place, the linked VSH path advances past the old loader/bootstrap
`DataBusError`.
The same linked probe now gets through VSH pool setup, conservative
`sceVshBridge` success returns, SDK/compiler version registration, VSH thread
creation/start, the launched worker thread handoff, cache writeback, the first
GE enqueue/list-sync/draw-sync sequence, a system config read for `exh_mode`, a
neutral controller poll, power/RTC callback registration, event-flag setup, the
`vshChkregGetPsCode` output query, a missing `flash1:/registry/init.dat`
fallback, registry open/category-open setup, the typed
`/REGISTRY/category_version` metadata/value read, registry close, post-registry
CommonUtil/VshBridge cleanup, a failed `flash1:/registry` `sceIoMkdir`
persistence fallback, and a PAF-side VshBridge status query followed by several
suspend/memset/resume setup blocks, PAF event-flag/semaphore setup, LwMutex
lock/unlock setup, and PAF `/DATA/FONT` registry metadata probes for
`path_name` and `num_fonts`. The current clean no-frame frontier is a PAF
zero-PC stop after those font-registry metadata probes.
This establishes that the registry `category_version` transaction and the first
post-registry PAF bridge/status setup are no longer the immediate blockers; the
next boot prerequisite is resolving the null object/function-pointer path that
appears after the PAF font-registry setup before the first asset or
display-producing boundary.
The
compiled
framebuffer test
executable accepts an optional PPM path, written from compiled VRAM only after
all later rejection probes succeed; argument-free CTest writes nothing. The
store burst requires one
authorization, three retained-lease reuses, four authoritative commits, and
zero generic-store fallbacks while preserving exact interpreter D-cache and
backing-memory visibility. Compiled-runtime rejection probes also prove that
generated C supplies no privilege/core identity and that live core, effective
privilege, execution provenance, invocation generation, cache identity, and
scheduler boundaries remain authoritative. A sealed selection-only registry
then checks exact identity/frontier routing, explicit delay-entry aliases,
deterministic deep-copy ownership, and atomic rejection of malformed or
ambiguous registrations without storing a callable. The generated framebuffer
fixture also publishes a data-only manifest and an integer switch; a
single-Main outer dispatcher imports that manifest, pumps
scheduler boundaries, mixes compiled hits with exact one-instruction safe
misses, and matches the interpreter over full CPU state and complete VRAM.
Rejection probes cover miss faults, final-cycle events, malformed/fabricated
compiled results, failed authority release, legacy post-fetch no-replay,
captured fetch-fault, content-mismatch, equal-word unsupported-control, and
delay-control replay, halted-ME mutation, and core handoff. The captured path
proves one fetch, exact reason/outcome/full-state binding, stale/foreign and double-use
rejection, access/lease/barrier revocation, event ordering, replay fault and
host-exception accounting, exact instruction-bus/address, `SYSCALL`, and
delay-slot `JR` semantics, plus authoritative `MachineMemory` fetch-fault and a
non-vacuous uncached-VRAM store with complete CPU/RAM/VRAM parity. Separate
budgeted runs prove exact generated
taken/fallthrough delay aliases; the generated store burst also proves dirty
D-cache writeback, invalidation, reload, and backing-memory parity through the
outer dispatcher. A cycle-keyed cosim test submits the interpreter before the
compiled engine and compares complete current Main/ME CPU state plus canonical
physical RAM, VRAM, functional caches, and memory-control/profile state. It
exercises all four admission gates, first-failure latching, byte/address or
serialized-offset localization, and non-destructive quiescence rejection. The
DEV_ORACLE corpus test also runs immutable LSU, `cpu_alu`, and `cpu_branch`
test-main fixtures, preserving LSU's raw oracle mismatch while requiring
byte-exact ALU and branch output plus adversarial identity, grammar, static
string, boundary, budget, provenance, and fault rejection. The ALU fixture
retires 106,273 instructions and matches 33,489 bytes across 2,763 typed output
calls. A separate DEV_ORACLE target
derives the first eight-word `cpu_branch` block from that same registry, emits
and dispatches a real C object, and compares the seven-retire delay frontier and
eight-retire call target against the interpreter over complete CPU and canonical
memory/cache state. It also rejects stale provenance, distinguishes all stack
store sources, and replays a live relocated-JAL content mismatch exactly. They
remain
executable-specification vertical slices, not a claim that incremental cosim,
external checkpoint transport, general post-fetch replay, general dual-core
dispatch, the complete M0 corpus, a production compiled tier, or an M4a display
controller exists.

The shipping compiled-runtime/dispatcher probes now require the single live
fetch and exact comparison to precede decode, gate, likely-control, and timing
admission. They cross invalid expected words with mapped mismatch, missing, and
throwing fetches; replay equal unknown and taken likely words through a one-shot
capture; and preserve zero-fetch protocol/provenance/budget/event rejection.

That dispatcher test also replays an exactly attested pre-memory misaligned
`SW` in normal and delay-slot state. It compares complete interpreter CPU and
canonical `MachineMemory` state, cycle-one event observation, zero data-store
attempts, staged-write discard, captureless fallback, and mutated exit fields.
A wrong generated address or size is barred from replay, while an aligned
fail-once store proves generic data faults make one attempt and remain terminal.

The real-program target now registers two exact `cpu_branch` spans. Strong
cycle-keyed comparison covers cumulative budgets 14/15/17/18/19 through the
11-instruction `test_jal` entry prefix, including cached `LW`, three additional
dirty stores, the live second-JAL delay frontier, and the delay's `ra=2` result.
Direct invocation proves IDs 301 then 302 retire exactly 8 then 11
instructions. Live `LW`, JAL, and delay mutations prove content mismatch plus
single-fetch replay at each new semantic/control frontier; the delay immediate
mutation to `3` preserves the staged JAL state. Shipping dispatcher probes
also cover normal and delay-slot misaligned `LW`, exact AddressErrorLoad
attestation, wrong generated addresses, mutated exit records, and
capture-unavailable terminal behavior with zero data-load calls. A retained-
capture aligned BusError probe makes exactly one load, abandons the ticket, and
stays terminal without replay.

The third generated `cpu_branch` span adds implementation 303 and stops at the
first output boundary after 27 cumulative instructions. Strong checkpoints at
22/23/25/26/27 cover the dirty cached result store, relocated LUI/low ADDIU,
cached argument load, JAL delay frontier, and target. Live mutations of each
new relocation/control frontier replay exactly; the delay mutation changes
`sp` observably. Sequential direct invocation proves IDs 301, 302, and 303
retire 8, 11, and 8 instructions without crossing into output service.

The compiled dispatcher integration now stops at that same typed boundary and
the sealed corpus authority formats the canonical first 24-byte line once
before resuming at `0x08804398`. Tests preserve event/interrupt/topology/budget
precedence, reject service before actual observation, and compare full CPU and
canonical memory/cache state with the interpreter before service, after
service, and after the first resumed instruction. Identity, live-code, format,
call-frontier, retained-memory, move-lifetime, and duplicate-service rejection
probes remain transcript/CPU atomic; modeled cache metadata is compared where
the validation path performs memory reads.

The output observation is now dispatcher/scheduler-minted and bound to the
exact CPU state and scheduler cycle. Direct boundary invocation, stale state/cycle, failed-service
reuse, and duplicate-service probes reject. Implementation 304 then compiles
the five-word `test_jal` return epilogue through its `JR` delay slot. Strong
cycle-31/32 checkpoints, sequential direct invocation, stale provenance, and
live mutations of both loads, `JR`, and the delay word cover the first
register-indirect generated return. A cycle-31 split-budget probe separately
pins the current one-instruction interpreter floor for the unregistered delay
frontier.

Implementations 305 and 306 extend that differential through the caller JAL
and `test_jalr` JALR delay, reaching cycle 46. Tests pin merged nonoverlapping
span ownership, normal-versus-delay selection at shared PC `0x088043a8`,
target-before-link ordering including an `rs==rd` emitter alias, exact
cycle frontiers, third-frame cache/backing isolation, direct invocation,
stale provenance, and live caller-delay/LW/relocation/JALR/delay replays.

Implementation 307 extends the differential through the second output call at
cycle 54. Tests pin all eight relocated words and their mutation replay
frontiers, the cached `2`/backing-zero third-frame state, the cycle-53 JAL
delay, one-instruction split handoff with the sealed boundary installed,
exact-budget receipt denial, zero-retire observation, and the exact 25-byte
second service. Reciprocal wrong-service, state-drift, live-fingerprint,
duplicate, and stale-provenance probes prove receipts cannot be reused.
Coverage is 54 of 191 instructions.

Implementations 308 and 309 extend the differential through the non-`ra` JALR
and third output at cycle 69. Tests cover all 15 new words, both canonical
NOPs, the explicitly unowned link path, both split delay frontiers, normal
target selection, cached-link/backing isolation, exact-budget receipt denial,
ordered third service, direct invocation, stale provenance, fabricated delay
state, and reciprocal wrong-service receipt consumption. Coverage is
69 of 191 instructions.

Implementations 310 and 311 extend the differential through the ordered
non-`ra` JALR and fourth output at cycle 84. Tests cover all 15 new words,
the explicitly unowned second link path, link-before-delay overwrite
semantics, both split delay frontiers, cached `23` then `1` with backing
zero, exact-budget receipt denial, ordered fourth service, direct invocation,
stale provenance, fabricated delay state, and wrong-service receipt
consumption. Coverage is 84 of 191 instructions.

Implementations 312 and 313 extend the differential through `jalr t0,t0`
and the fifth output at cycle 99. Tests pin old-target/new-link alias ordering
in both emitted source and CPU state, all three unowned link-path words, all
15 owned-word mismatch replays, both split delay floors, cached `29` then
`2` with backing zero, the ADDU output delay, exact-budget receipt denial,
ordered fifth service, direct invocation, stale provenance, fabricated delay
state, and wrong-service receipt consumption. Coverage is 99 of 191
instructions.

Implementations 314 through 317 extend the differential through a returned
caller, a dual-context `0x088044e4` entry, taken `BLTZAL`, and the sixth
output at cycle 125. Tests distinguish the ID314 delay frontier from ID316's
later normal entry, stage the shared-word ID316 mutation only after ID314 and
ID315, and probe both taken and untaken BLTZAL destinations with unconditional
linking. All 26 dynamic words, the three-word untaken hole, split delay
floors, dirty-frame/backing isolation, exact-budget receipt denial, ordered
sixth service, provenance, fabricated entry state, and direct invocation are
checked. Coverage is 125 of 191 instructions.

Implementations 318 and 319 extend the differential through taken `BLTZALL`
and the seventh output at cycle 139. Runtime tests prove exact-opcode atomic
fetch/decode, unconditional linking, taken delay execution, untaken annul
without a delay fetch, budget and event precedence, and mutated-delay
asymmetry. Corpus tests cover all 14 dynamic guards, the three-word untaken
hole, split delay floors, exact-budget receipt denial, ordered seventh
service, cache/backing isolation, provenance, fabricated state, and direct
IDs 301 through 319. Coverage is 139 of 191 instructions.

Implementations 320 through 323 extend the differential through a returned
caller, dual-context `0x08804590`, taken non-likely `BGEZAL`, and the eighth
output at cycle 165. Tests pin source-before-link signed selection, delay
execution on both outcomes, the three-word untaken hole, all 26 dynamic
guards including a staged second-context mutation, split interpreter floors,
the fifth dirty frame/backing isolation, exact-budget receipt denial, ordered
eighth service, provenance, fabricated state, and direct IDs 301 through 323.
Coverage is 165 of 191 instructions.

Implementations 324 through 327 complete the differential route through taken
`BGEZALL`, the ninth output at cycle 179, both return epilogues, and the
cycle-191 sentinel. Runtime and emitter tests cover exact-opcode atomic
fetch/decode, source-before-link aliasing, unconditional link, taken delay,
untaken annul without delay fetch, and mutated-delay asymmetry. Corpus tests
cover every one of the final 26 live words, the three-word untaken hole,
shared `0x0880463c` contexts, exact-budget receipt denial, ordered ninth
service, final stack/register restoration, provenance, fabricated state, and
direct IDs 301 through 327. Coverage is 191 of 191 instructions with all nine
output calls closed.

The block-topology census independently locks the next breadth grammar against
all 352,896 words in the 14-PRX corpus. It admits 74,546 deterministic
candidate spans totaling 243,139 words while proving that rejected and
out-of-scope delayed controls consume 29,655 delay words. The report is a
syntactic upper bound only; it explicitly does not turn raw stripped `.text`
membership into compiled entries, relocated targets, reachability, or
executable coverage.

The bounded general Main emitter has a compiled-C differential independent of
the fixture-specific `cpu_branch` route. Its eight-word mixed block combines
`LUI`/`ADDIU`, exact guarded `SW`/`LW`, `ADDU`, taken `BEQ`, and an
`ADDIU` delay. The generated C is compiled as C11 and matches the interpreter
over complete CPU state and scalar memory. A seven-retire budget stops after
the branch with exact delay ownership; one interpreter step resumes the
guarded delay and reaches the same final state. Its generated manifest also
binds one integer implementation ID to the exact descriptor; the production
registry and outer Main dispatcher select that ordinary entry and reach the
same eight-instruction result.
Direct generated-C differentials also cover taken and annulled `BEQL` and
`BNEL`. The annulled route succeeds with no mapped delay word, while the taken
route pins exact delay-budget and mutated-delay exits after one retired branch.
An exact real-shape `BEQ 0x08804120` plus `LUI 0x08804124` differential covers
both branch outcomes, the decoded high-half GPR write, and live delay-word
mismatch after the branch has retired.

A separate short DEV_ORACLE bridge exercises the same general emitter against
the authoritative first `cpu_branch.prx` entry without replacing or running
the legacy 27-block route. Corpus preparation supplies the hash-checked PRX,
eight relocated words, immutable identity, initial CPU state, and canonical
memory/cache image. The bridge compiles the emitted source as C11 and compares
the exact seven-retire JAL-to-delay frontier and eight-retire target frontier
with the interpreter through complete cosim checkpoints. Focused live-JAL and
visibility-epoch probes reject at the guarded word or block entry without
crossing their respective authority boundaries.

The PRX entry-catalog test establishes the discovery input boundary without
walking a CFG. Module-entry and export-function roots merge deterministically
by PC only after alignment, executable file-backed `PT_LOAD`, segment extent,
globally unique program-header identity, and export-cardinality validation.
Synthetic RX/RW/BSS, wrap, overlap, duplicate program-header identity,
relocation-base, duplicate-origin, sentinel, core/profile, deep-copy, and
attached-segment ownership cases prove malformed authority returns no partial
catalog. A real `cpu_branch.prx` spot check pins the relocated module entry to
executable program-header evidence.
The rooted planner then re-catalogs the same offline image and selects only
the shortest emitter-supported terminal-plus-delay prefix. Tests pin a
synthetic eight-word block and the real nine-word ELF module-entry block,
byte-identical direct/planned emission, fabricated and stale root metadata,
missing/unsafe terminals, file and 128-word bounds, invalid caller identity,
and zero reads from attached live memory. Canonical identity tests retain the
locked `cpu_branch.prx` relocated digest, prove segment-order invariance and
address/size/byte/BSS sensitivity, explicitly encode zero-length segments,
and reject segmentless, duplicate-base, overlapping, wrapping, or attached
images. Rooted planning derives a blank whole-image digest, accepts an exact
one, and rejects stale identity or mutation outside the selected block without
returning a request. Reversible root-identity tests pin arbitrary bytes,
optional absent/present-empty libraries, merged-origin ordering/deduplication,
and the exact synthetic v1 strings. Blank module/segment/edge fields derive;
exact fields pass; each stale field rejects without a partial request or
frontier. Terminal-frontier tests cover every admitted control,
signed/wrapping branches, `PC+4` jump-region selection, equal-PC merges,
link/no-link register calls, explicit delay-address targets, deterministic
provenance, and RX/file/BSS/RW/outside resolution. The real module entry pins
canonical module/PT_LOAD/root labels and the exact `BEQ` candidates at
`0x088040d0` and `0x088040f0`. This does not authorize the separate
corpus-harness `test_main`. That root-plan path does not consume a queue, walk
a CFG, register code, or read attached bytes.

The one-child tests then revalidate the complete parent and exact candidate
before consuming a single static edge. They cover bounded `prx-child-v2`
identity, byte-identical direct emission, parent/candidate mutation,
cross-provenance rejection, invalid/reused symbols, self-loop deduplication,
delay/body/backward overlap handling, parent-exclusive-end admission,
unsupported child atomicity, and an unconsumed child frontier. The natural
module-entry fallthrough at `0x088040d0` plans as its exact `JAL` child; the
taken `0x088040f0` route now plans the exact four-word `BEQL` child and returns
likely-specific candidates at `0x08804100` (annul fallthrough) and
`0x08804104` (taken). Neither child frontier is consumed.
Synthetic root-level siblings pin the public seam as well: both independent
one-child requests return `RequiresAliasGroup`, while the direct rooted-group
API revalidates the parent and produces one host plus exact entry offsets.
Stale root evidence fails without exposing a partial request or frontier.
The bounded alias-group test then revalidates that entire chain and consumes
exactly those two candidates as one host `[0x08804100,0x08804114)` with an
interior entry at `0x08804104`. It pins the five relocated host words, exact
suffix offset, shared `BEQL` terminal/frontier, reversible group and entry
identities, symbol-map order invariance, and atomic root/parent/candidate/
symbol rejection. This is planning evidence only; no grouped C or registry
claim is made.
The next exact frontier repeats the alias geometry at `0x08804114` and
`0x08804118`. Both grouped-parent one-child attempts reject; nested grouping
pins the five-word host through `BEQ 0x08804120` and `LUI 0x08804124`, suffix
offset one, and the unconsumed `0x08804128`/`0x08804130` frontier. Mutated
parent-group evidence fails atomically.

Graph-wide discovery tests then replay the root, child, and both earlier alias
groups before consuming `0x08804128`/`0x08804130` as a third suffix-sharing
cohort. They pin the six relocated words, the interior offset of two words,
the nonzero `SLL a3,v0,10` lowering and compiled/interpreter differential,
the `BEQL` plus `LUI` delay, and its
`0x08804140`/`0x0880416c` frontier. The `0x08804140` call host is admitted,
but adding the `0x0880416c` sibling is rejected because its `0x08804144`
target enters the call host's undeclared interior. Reversing the append order
is rejected when the call host would capture that already-pending entry.
The host-first atomic resolution path then retains the call host bytes,
appends the `0x0880416c` child, and consumes `0x08804144` as a word-offset-one
`prx-existing-alias-v2` wrapper. Mutated earlier nodes or wrapper evidence,
reused candidates, stale edge evidence, and cross-sibling symbol reuse all
fail without exposing a partial graph.

The same graph test now advances the hash-pinned `cpu_branch.prx` corpus to
146 nodes. It exercises four backward owner expansions with stable node IDs,
prefix-interior alias admission in the expansion transaction, self and
cross-owner wrappers (including `0x0880be84` and `0x0880bcc0`), and 29
exact-entry convergence records. A graph-wide edge-size assertion rejects
the former exponential ancestry encoding. Mutated expansion offsets and
convergence owners fail graph replay atomically. The
newly admitted real blocks drive generated-C/interpreter differentials for
`SLTI`, `SLTIU`, `ANDI`, `SLLV`, `OR`, `EXT`, `SEB`, `NOR`, `SRL`, `LH`,
`SB`, `BLTZ`, `BGEZ`, and `BGTZ`, plus likely and non-likely exact memory
delays. Discovery reaches the output-loop dispatch at `0x0880bda4`; shared
body/wrapper emission, registry construction, indirect resolution, and
end-to-end rendering remain outside this test. A successor-plan pass now
partitions every consumed versus pending queue edge, pins representative
self/cross-owner/converged/expanded targets and word offsets, and rejects a
mutated convergence owner. Runtime registry tests reject missing, ambiguous,
cross-core, and cross-generation implementation bindings; dispatcher tests
prove exact two-block compiled redispatch across distinct edge provenance and
unchanged interpreter fallback when the binding is absent.

Platform conformance suites join this directory as their implementations land;
their milestone authority remains the exit gates in `PLAN.md`.
Reviewed, lawful PSP captures from `../docs/HARDWARE_ORACLE.md` become
normalized deterministic vectors here; raw console output and secret-bearing
material never do.
