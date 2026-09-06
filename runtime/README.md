# Runtime

**Current entry point (2026-09-05):** `runtime/src/boot/boot_main.cpp` builds
the SHIPPING `psp-runtime` executable. It executes the locked raw reboot entry
through the interpreter. The first reached `MTC0 Status` at `0x88600018` is now
admitted only as the bounded reboot-mask tranche documented in
[CP0_STATUS](../docs/CP0_STATUS.md); the next expected controlled boot stop is
the configured boundary after that write, `0x8860001c`. See
[BOOT_RECOVERY](../docs/BOOT_RECOVERY.md) for its manifest, reports and
runtime-only build. The component history below predates this executable;
statements about an absent top-level runtime are historical. It still does not
establish kernel boot, timed display, GE or XMB.

This directory owns the C99/C++17 `psp-runtime` target. The runtime holds the
locked machine profile, physical memory, independent main/ME cache state, CPU
contexts, interpreter floor, compiled dispatch, event scheduler, devices, and
the always-on debug surface.

Kernel behavior comes from recompiled guest firmware. Syscalls remain COP0
exceptions. Device agents access physical memory through the cache-visibility
contract rather than a coherent host view. Both CPUs run on one guest-cycle
ruler and synchronize at every cross-CPU boundary.

Shipping dependency graphs exclude developer oracle implementations. Every
first-party compiled target links `psprecomp::warnings`.

The currently buildable M0 CPU library is deliberately narrower than the
future `psp-runtime`: it provides CPU state, a fail-closed interpreter for 125
generated execution bindings, and a deterministic two-timeline scheduled-event
loop. Its initial shipping memory target provides one 32 MiB Main-RAM backing
and one 2 MiB VRAM backing, AddressMap-driven cached/uncached aliases, physical
device access, and separate functional I/D caches. VRAM currently exposes only
the primary and second linear views over the same bytes; the swizzled views
reject before effects. The default refuses ME access because ME geometry and
replacement evidence are not pinned; tests opt into a visibly provisional ME
profile only to prove structural independence. Scratchpad, MMIO, boot ROM,
display-controller registers/timing, complete CPU state/ISA, dispatch, and all
other resynchronization barriers are still outstanding.

`runtime/src/runtime` contains an opt-in DEV_ORACLE lifecycle/topology probe.
It owns a locked profile, memory, both CPU contexts, scheduler, interpreter,
watchdog, and deterministic shutdown while executing one hash-pinned
three-instruction generated input. It is test-only: it provides no loader,
firmware boot, imports, display output, or shipping runtime claim, and does
not advance M0.

The same directory also contains a separate DEV_ORACLE loader/interpreter
session for one real, manifest-pinned `pspautotests` PRX entry. It verifies raw
size/SHA-256, parses and relocates the PRX, verifies canonical relocated-image
identity, attaches and seals it through `MemoryAdapter`, records complete CPU
provenance, and runs until the first inventoried import boundary without
servicing that import. It is host-side loader integration, not guest LoadCore
execution: it does not boot firmware, start a thread, implement an import,
claim M0, create `psp-runtime`, or produce display/render output.

`runtime/src/display` contains the first display vertical slices: a pure,
deterministic 480x272 RGB565/ABGR8888-to-binary-PPM scanout with strict stride
and bounds validation, plus a status-returning controller shell that can
configure and latch validated framebuffer descriptors. Tests scan out physical
VRAM through the latched descriptor and prove dirty CPU D-cache writes remain
invisible until explicit writeback/drain. A separate test executes a tiny
Allegrex framebuffer writer through the interpreter and scans out its physical
VRAM result. The controller also accepts a guest-style framebuffer top address
for PSP linear VRAM aliases and converts it to the same descriptor boundary;
swizzled mirrors and non-VRAM addresses fail closed. A typed set-buffer mode
now separates immediate scanout visibility from a pending next-frame latch, but
the boundary remains explicit and untimed. `RuntimeDisplaySurface` owns that
controller for runtime harnesses and scans `MachineMemory` physical VRAM
without exposing mutable VRAM authority. It also forwards guest-visible
immediate and pending framebuffer query state, preserving accepted aliases for
a future display import. The same surface forwards PSP LCD mode state,
accepting only mode 0 at 480x272. A separate display import-service shim
handles `sceDisplaySetMode`, `sceDisplayGetMode`,
`sceDisplayWaitVblankStart`, `sceDisplaySetFrameBuf`, and
`sceDisplayGetFrameBuf` over this state, mapping valid PSP ABI requests into
the surface and writing query outputs after validating the output pointers.
The vblank wait advances only the explicit frame boundary; it is not connected
to automatic generic dispatch or timed vblank emulation. The
loader-interpreter session
can now service an exact
pending import boundary by publishing a PSP return value and resuming at guest
`$ra` without executing the unresolved stub, and can route pending supported
`sceDisplay` Set/GetFrameBuf imports through this display service. A pinned
real `setframebuf.prx` DEV_ORACLE harness now reaches its debug-screen
`sceDisplaySetMode` and pending `sceDisplaySetFrameBuf` imports from the
created `user_main` thread and routes them into this surface. Continuing after
that point is pinned with a minimal modeled newlib `_impure_ptr`/FILE graph:
the real path advances past the former stdio dereference fault and reaches the
first `freopen()` host-output `sceIoOpen` import. Servicing that open with a
fd-like handle reaches the PSPSDK heap allocation and block-head imports, and
then the second host-output `sceIoOpen` for stderr. The harness also pins the
following current-priority import and `CreateThread("resched")` ABI, returns a
deterministic `sceKernelGetSystemTimeWide` value in `$v0/$v1`, acknowledges the
resched helper terminate/start imports, and reaches the first post-resched
immediate `sceDisplaySetFrameBuf`/`sceDisplayGetFrameBuf` loop through the real
display import service. The next pinned frontier is the timed-loop
`sceKernelGetSystemTimeWide` with the queried framebuffer address, stride, and
format live in guest registers. One more timed cycle is also pinned through the
sync=1 pending `sceDisplaySetFrameBuf`/`sceDisplayGetFrameBuf` pair and back to
the following timed-loop `sceKernelGetSystemTimeWide`. The next real
`setframebuf.cpp` sync `-1` call is classified as an expected invalid-sync
failure and rejected with the PSP display error while preserving display state.
Its follow-up `sceDisplayGetFrameBuf(..., sync=-1)` is rejected the same way,
leaving previous query outputs intact before the path returns to the
failure-report timed-loop import. The second sync-mode invalid test repeats
that pair and now reaches the next checkpoint `sceIoWrite` frontier; transcript
output remains explicit and byte-counted. Servicing the measured transcript
write burst reaches the first Format-section `sceDisplaySetFrameBuf` import
with format 0 and immediate sync, which is rejected with the expected PSP
display error while `sceDisplayGetFrameBuf` still reports the previous
framebuffer state. The next Format-section cycle reaches the pending
`sceDisplaySetFrameBuf(0x04000000, 512, 0, 1)` case, accepts it, and confirms
`sceDisplayGetFrameBuf(..., sync=1)` reports `fmt=0`. The following
report-time frontier is used as the explicit frame boundary; after presenting
that pending state, the next immediate format-0 Set/Get pair succeeds and
reports visible `fmt=0`. The next pending unsupported-format probe
(`fmt=4`, `sync=1`) is rejected with the expected display error while the
sync=1 query preserves format 0. The following pending `fmt=-1` probe is
classified the same way and reaches the next report-time frontier. The next
real display frontiers restore ABGR8888 through pending then immediate
`sceDisplaySetFrameBuf` calls at the newer callsites before reaching another
transcript `sceIoWrite` checkpoint, the next measured transcript writes, and
the report-time path that leads into the narrow 256-stride SetFrameBuf cases.
Those immediate and pending narrow requests now reject with invalid-size while
their GetFrameBuf queries preserve the visible 512-wide ABGR8888 state; after
the pending narrow report-time path, the next measured frontier repeats the
narrow immediate SetFrameBuf tuple, then reaches a pending RGB565
negative-stride request that rejects as invalid address while preserving the
visible ABGR8888 query state. The sibling stride `-1` pending RGB565 request
is classified the same way, and the following zero-stride pending RGB565
request rejects as invalid size. The following stride-1 pending RGB565 request
is classified the same way, followed by the same invalid-size classification
for strides `0x10`, `0x20`, `0x40`, `0x60`, and `0x80`.
Stride `0x1c0` is also rejected as invalid size because it remains narrower
than the PSP visible width. Stride `0x1e0` is the first accepted width in
that loop and records pending RGB565 state; the following accepted pending
RGB565 strides `0x200` and `0x300` are pinned through their GetFrameBuf
queries and report-time register state. The next accepted stride `0x400`
follows the same path, as does stride `0x800`. The following stride `0x1000`
is rejected as an out-of-range VRAM extent while preserving the previous
pending query state. The next measured stride `0x8000` follows that same
invalid-address preserved-state path, as does stride `0x01000000`.
After that report, the real path restores ABGR8888 through later pending and
immediate SetFrameBuf callsites, services the next 22 transcript writes, and
reaches another report-time `sceKernelGetSystemTimeWide` import. Servicing it
accepts an offset VRAM ABGR8888 framebuffer at `0x04088000` and reports that
state through GetFrameBuf(sync=0). The following pending sync=1 request for
the same offset framebuffer is accepted and reported the same way.
The following immediate offset Set/Get pair is also pinned through report time.
The next measured shifted offset address `0x04088004` is accepted and reported
without canonicalizing away the guest-visible address.
Servicing that report reaches the next immediate offset address `0x04088010`,
which is accepted and reported through GetFrameBuf(sync=0) with the exact
guest-visible address before report time resumes at `a1=0x0881cbb0`.
The following restarted-thread cycle accepts the guest-visible VRAM mirror
address `0x44088000` and reports that exact alias through GetFrameBuf(sync=0)
before report time resumes at `a1=0x0881cbc8`.
The next restarted-thread cycle rejects the main-RAM framebuffer address
`0x08800000` with `0x80000103`, preserving the visible `0x44088000` alias
state through GetFrameBuf(sync=0) before report time resumes at
`a1=0x0881cbe0`.
The following restarted-thread cycle rejects `0x00100000` with the same
`0x80000103` result, preserving the visible alias state before report time
resumes at `a1=0x0881cbf4`.
The next restarted-thread cycle rejects `0x06800000` with the same preserved
alias state before report time resumes at `a1=0x0881cc10`.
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
This is not a real ThreadMan lifecycle, file system, SysMem allocator, vblank
scheduler, or complete stdio implementation.
For the XMB-adjacent path, the runtime now has a read-only Flash0 host-path
router for `flash0:/vsh/resource/...` and `flash0:/font/...`. The VSH inventory
test uses it to read real 6.61 `topmenu_plugin.rco` and `ltn0.pgf` assets and
rejects unsupported devices, unsupported Flash0 folders, traversal, and missing
files.
The first non-interactive XMB visual probe currently stops before any frame is
latched: `vshmain.prx` reaches the first `scePaf` import boundary after 67
instructions, and the debug presenter reports `NoLatchedFramebuffer`. This
pins the first visual failure without claiming an XMB boot.
Linking `vshmain.prx`'s `scePaf` imports to local `paf.prx` advances that
frontier into PAF itself: the probe now stops after 75 instructions at PAF's
`ThreadManForUser` import index 31 / NID `0x19cff145`, still with no latched
frame.
The test-owned PAF service path now gets past that lightweight-mutex creation
and one interrupt suspend, then stops at PAF's `Kernel_Library` import index 0 /
NID `0xa089eca4` (`sceKernelMemset`). No XMB frame is latched yet.
Scanout now exposes raw visible RGB frames directly and decodes PSP RGB565
format 0, RGB5551 format 1, and ABGR8888 format 3, with binary PPM export
derived from the same bytes. A minimal debug presenter can also emit that
latched RGB frame as a standard top-down 24-bit BMP diagnostic so the current
480x272 surface can be inspected directly. The exact
generated six-word compiled slice now produces byte-identical PPM output and
can export that validated artifact on explicit request. This does not claim a
window presenter, display MMIO registers, vblank/hblank timing, general
compiled corpus parity, or GE rasterization.

The guest set-buffer path also accepts address zero as an explicit display-off
state, matching the local `pspautotests/tests/display/setframebuf` evidence.
Immediate OFF suppresses scanout immediately; next-frame OFF waits for the
explicit frame boundary. Unsupported nonzero framebuffer addresses still fail
closed without changing the visible frame.

`runtime/src/dispatch` contains the first compiled-runtime checkpoint. Its
versioned C ABI owns authoritative `CpuState`, `Memory`, instruction timing,
budgets, immutable entry/provenance checks, per-instruction content guards,
staged scalar writes/stores, delay-frontier retirement, and structured exits.
Generated C supplies no privilege, core, or canonical-memory identity. The
runtime captures its dispatcher core and per-entry invocation generation,
snapshots live effective privilege and provenance, and rejects drift before
effects. `MachineMemory` now grants exclusive opaque dispatch ownership and a
hit-only cached-store lease bound to the exact owner, invocation, live CPU
identity, resident line, set/way/tag, and nonwrapping generation. Same-line
stores retain and revalidate that authorization; generic and leased commits
share authoritative dirty/LRU behavior. Cache/device/snapshot and scheduler
event/interrupt barriers revoke before effects. The generated framebuffer and
four-store fixtures use this boundary directly and match the interpreter over
complete current CPU state plus VRAM or D-cache/backing visibility.

The same directory also contains a sealed compiled registry, a versioned
data-only generated-program manifest, and the first outer dispatcher. Registry
selection deep-copies and deterministically sorts artifact spans, integer IDs,
exact control frontiers, and full provenance while storing no callable. The
manifest is derived from the same immutable block descriptors used at runtime
entry and exact binding rejects any artifact/core/provenance/span/frontier/ID
drift. Generated code owns the integer invocation switch. The outer dispatcher
currently admits one runnable Main CPU with ME halted: it pumps scheduler
boundaries before fetch, interprets one instruction for safe registry
nonmatches, uses a fresh compiled runtime for hits, and requires complete
quiescence before continuation. Selected post-fetch compiled exits use an
opaque one-shot captured-fetch handoff to finish the interpreter's shared
fetch-failure or post-fetch body without a second fetch. This is therefore not
yet general dual-core dispatch: remaining post-fetch replay, compiled guest
exception entry,
call/import/mapping/core-handoff barriers, dynamic promotion, and the final P0
memory ABI remain open.

Static and known-entry register-indirect edges can cross distinct compiled
provenance identities without weakening registry selection.
`CompiledSuccessorBindings` deep-copies an
exact source-ID/target-ID table from one validated registry, rejects missing,
ambiguous, cross-core, or cross-generation edges at construction, and matches
the complete resulting target entry frontier at block completion. A hit
replaces only `CpuState::provenance` with the registry-owned target identity;
a miss changes nothing and retains interpreter fallback. The outer dispatcher
applies this only after the compiled runtime is fully quiescent. Directed tests
run two adjacent blocks with distinct edge identities compiled-to-compiled,
then prove that omitting the binding executes the second instruction through
the interpreter without provenance mutation. Generated programs may publish
the pairs through `PspCompiledSuccessorManifestV1`; import requires the exact
ABI/size, null-only empty representation, zero reserved fields, nonzero IDs,
and strict source/target ordering before deep-copying the data. The generated
shared-body fixture imports both its program and successor manifests, executes
a suffix wrapper, and performs the provenance-only handoff to its next
artifact through the outer dispatcher.
For JR/JALR, generated planning may enumerate same-generation compiled entry
frontiers, but runtime binding still uses only the register-produced live
frontier; no target PC is predicted or installed by the table.

Within that selected-instruction path, the compiled runtime now always performs
the one live fetch and exact word comparison before decode, execution gate,
likely-control rejection, or timing lookup. A retained ticket is owned before
any post-fetch semantic work, so faults, mismatches, unsupported equal words,
and cleanup cannot double-fetch or leak dispatch authority. Protocol,
identity/provenance, PC, budget, exhausted-cycle, and due-event checks remain
pre-fetch by design. `SYNC` is deliberately unsupported by the generic
compiled begin/linear-retire pair until a dedicated barrier ABI exists;
captured dispatcher fallback executes its already-fetched body through the
interpreter.

The ordinary Main transfer-block path now has exact guarded `LW` and `SW`
operations that own each complete lowered scalar memory instruction. They
derive both register indices, the signed displacement, effective address,
transferred value, and fixed four-byte width from the live word retained by
the runtime; generated transfer-block C supplies only the PC and expected
word. The captured ticket survives an attested misaligned access until the
AddressError exit, before any data-memory access, so replay preserves exact
normal/delay exception state. Aligned accesses abandon the ticket before
memory work, so generic data faults, host failures, and protocol/authority
exits remain terminal and are never retried. Calling an exact memory operation
for another ordinarily admitted opcode abandons its ticket and quiesces rather
than retaining generated-code protocol authority; fetch, content, decode, and
gate rejections keep their existing precedence. The older framebuffer and fixed
store-burst checkpoints still use their deliberately narrow staged memory ABI;
this slice does not retroactively generalize those emitters.

One parallel exact Main control operation owns non-likely `J`, `JAL`, `JR`,
`JALR`, `BEQ`, and `BNE`. It derives the comparison, direct/indirect target,
fallthrough, and link from the guarded live word and current CPU state, with
JALR source captured before a possibly aliasing link write. Success commits
the architectural delay frontier atomically; generated general-block C
supplies no condition, destination, or link. Unaligned indirect targets remain
deferred until after the delay, matching the interpreter.

`runtime/src/cosim` contains the first cycle-keyed same-process checkpoint
protocol. It compares complete current Main/ME CPU state and a non-destructive
canonical `MachineMemory` observation after the interpreter and compiled engine
reach the same sequence and Main-CPU cycle. The memory snapshot covers physical
RAM, VRAM, every configured functional cache, and profile/control identity;
domain-separated SHA-256 digests accelerate mismatch classification, while the
checkpoint retains exact bytes for equality and localization. The protocol is
deliberately fail-closed and latches its first divergence.
Incremental dirty-memory hashing, external schema transport/coordinator work,
dual-core frontiers, and full compiled corpus cosim remain open.

`runtime/src/loadcore` provides the pre-execution bridge from relocated PRX
images to that memory model. It validates physical aliases across every image,
transfers segment ownership into `MachineMemory`, seals before execution, and
routes subsequent LoadCore linker writes through the main CPU's kernel cached
view. Its cache sink distinguishes static boot slots from dynamic range slots,
uses direct whole-cache primitives for `all` calls, preserves D-only callback
semantics, and latches impossible callback faults before later dispatch.

The same shipping-core area now has one narrower post-seal admission primitive:
an opaque, one-shot scheduler receipt binds the exact `MachineMemory` and
unchanged Main/ME CPU frontier with no queued event or eligible interrupt.
Only the trusted no-import lifecycle-fixture loader may mint its sealed request;
`MachineMemory` records raw, relocated, profile, segment, instance, and epoch
identity only after all range/overlap/authority/cache-fault checks pass. This
is not ResidentRegistry linking, guest LoadCore, an import service, module
thread lifecycle, unload/reload, compilation promotion, M3 completion, boot,
display, or render. Its real-fixture test is opt-in and requires a locally
generated-and-verified PSPDEV artifact; ordinary native tests do not consume
an ignored prebuilt PRX.

The explicit fixture lane additionally enters those recorded no-import
instances through the shared scheduler and interpreter. The lifecycle module
accepts only the recorded instance/epoch and six retired instructions of the
fixed `module_start`, checks its authoritative BSS `LIFE` word, and pins the
complete terminal CPU state and memory digest. The framebuffer writer accepts
only its recorded instance/epoch, reaches the named post-store VRAM boundary
at the pinned retirement count, and records exact CPU/cache/VRAM plus
test-owned writeback/drain witnesses. These are bounded execution probes, not
guest LoadCore, imports, thread lifecycle, M3, display MMIO, display-buffer
latching, vblank/swap, or render.

`runtime/src/corpus` is a developer-oracle-only, harness-assisted corpus lane.
An immutable registry owns exact artifact identity, relocated-image digest,
live code fingerprints, entries, and fixture-specific output policies. LSU
reaches its sentinel with the preserved expected-plus-final-LF mismatch;
`cpu_alu` reaches its sentinel in 106,273 instructions, makes 2,763 typed
output calls, and matches its 33,489-byte, 83-line oracle exactly; and
`cpu_branch` reaches its sentinel in 191 instructions and matches its 239-byte
oracle exactly. None of the lanes emulates imports, CRT, or kernel services, and the
runner is excluded from shipping closures. This advances CPU/control/memory
corpus coverage but does not satisfy the full M0 corpus gate.

The complete `cpu_branch` run additionally pins all nine test-owned output
frontiers (ordinal, kind, PC, return PC, and cycle), the complete modeled
terminal CPU state, and a non-destructive canonical memory/cache digest.
Private rejection probes inject a due event, an eligible interrupt, a live
illegal instruction after successful admission, and an out-of-order output
frontier. These are local DEV_ORACLE conformance witnesses, not real-PSP
terminal state or PSP service evidence.

The complete `lsu` run carries the same kind of local witness: all 60 typed
helper frontiers, full modeled terminal CPU state, and canonical
memory/cache digest are pinned. Its fixed pre-effect probes exercise a due
event, eligible interrupt, post-preflight live illegal instruction, and
out-of-order first receipt. This is harness-assisted CPU/memory coverage,
not a PSP service, display, firmware, hardware-oracle, or M0 claim.

That registry now also exposes one fixed DEV_ORACLE preparation for the first
compiled `cpu_branch` block. It shares the normal raw/canonical identity,
relocation, installation, provenance, and fingerprint preflight and returns
only the exact eight relocated entry words plus sealed memory and initial CPU
states. The initial generated call block reaches the same JAL delay and target
frontiers as the interpreter with complete canonical cache/memory parity.

The fixed preparation and generated manifest now include the next 11-word
`test_jal` entry block as implementation 302, sharing the exact artifact
identity with implementation 301. Its exact `LW` operation owns data access
and linear retirement without forwarding generated address or destination
claims. Together the blocks cover the first 19 executed instructions; the
second JAL delay frontier exposes its nominal link before the delay writes
`ra=2`, and execution returns to dispatch at `0x08804378`. Misaligned scalar
loads may replay only when the retained fetch and exact AddressErrorLoad
effective address attest before any data-memory access. Other load faults are
terminal.

Implementation 303 adds the eight-instruction continuation at
`0x08804378..0x08804398`. Existing scalar write/store/load/retire operations
execute its relocated LUI/low ADDIU setup, cached argument load, output JAL,
and ADDU delay slot. The three-block prefix reaches `0x08808028` after 27
instructions with `a0=0x0881bb20`, `a1=2`, and `ra=0x08804398`. It does not
invoke the corpus runner's typed output boundary; the remaining 164
instructions and all semihost output remain interpreted.

The dispatcher now accepts an optional interpreter-compatible instruction
boundary and reports a dedicated boundary stop only after event, interrupt,
topology, and exact-budget precedence checks. The fixed corpus preparation
seals the actual loaded image and memory installation with its provenance,
live output fingerprint, first format, fixed 24-byte extent, and resume PC.
After the first boundary has been observed, one-shot service formats exactly
24 bytes from the registered format and live guest arguments, sets `v0=24`,
and resumes at `0x08804398` without a guest retirement. The optional boundary
is observed between compiled invocations, not inside a generated block.
Only the scheduler and compiled dispatcher can mint the cycle-keyed exact-state
observation receipt; direct predicate calls cannot arm it, and every service
attempt consumes it. Snapshot failure leaves no receipt. This
remains a DEV_ORACLE fixture bridge rather than a shipping semihost ABI; later
calls and, at that frontier, the remaining 164 instructions are uncompiled.

Implementation 304 compiles the five-word return block
`0x08804398..0x088043ac`. It restores `ra`/`fp` through authoritative cached
loads, retires a register-indirect `JR`, and executes the stack-adjusting delay
slot before returning to the caller at cumulative cycle 32. The generated
transfer reads the live register target and never writes a link. The shared
word at `0x088043a8` will require a distinct normal-entry route when the
`test_jalr` callee lands; an exact-budget delay resumption currently uses the
interpreter floor, and overlapping artifact spans remain invalid. Later
calls and, at that frontier, the remaining 159 instructions are uncompiled.

The normal `test_jalr` route now lands through implementation 305's two-word
caller and implementation 306's 12-word callee entry. Merged artifact spans
distinguish the shared normal/delay frontier without overlap. The JALR path
captures its register target before the link write, preserves the cycle-45
delay state, and reaches `0x088043e4` with `ra=2` at cycle 46. The new cached
frame remains dirty and isolated from physical backing. The next 145
instructions remain uncompiled.

Implementation 307 extends the same route through the eight-word
`0x088043e4..0x08804404` second-output call. The cached third-frame result is
stored and reloaded without leaking to backing memory, and the terminal JAL
lands at `0x08808028` on cycle 54. A fresh exact-state receipt authorizes only
the pinned 25-byte `jalr: ra order: 00000002\n` service and resume at
`0x08804404`; wrong endpoints and rejected validation consume the receipt.
Coverage is 54 of 191 instructions, with 137 remaining.

Implementations 308 and 309 carry the post-second-output route through a
non-`ra` JALR and the third output call. The JALR writes its link to `v0`,
not `ra`; its skipped link path remains outside the five artifact spans.
The normal target begins with a true linear NOP and reaches the formatter at
cycle 69 with cached `a1=0x08804420` while physical backing remains zero.
The ordered third service emits the pinned 23-byte non-`ra` line and resumes
at `0x08804448`. Coverage is 69 of 191 instructions, with 122 remaining.

Implementations 310 and 311 extend the same frame through the ordered
non-`ra` JALR and fourth output. The JALR source is captured before its
decoded `v0` link write, and the ADDIU delay then overwrites that link with
one. The normal target stores and reloads one while the dirty frame remains
isolated from backing memory. A fresh cycle-84 receipt authorizes only the
pinned 29-byte `jalr: non-ra order: 00000001\n` service and resume at
`0x0880448c`. Coverage is 84 of 191 instructions, with 107 remaining.

Implementations 312 and 313 extend the frame through `jalr t0,t0` and the
fifth output. The runtime-visible transfer captures the old `t0` target
before writing its link to the same GPR, skips the unowned link path, and
stores/reloads result two from the dirty frame. The output delay restores
`sp=fp` without changing `v0`. A fresh cycle-99 receipt authorizes only the
pinned fifth format with `a1=2`, exact 28-byte
`jalr: rs/rd match: 00000002\n` service, and resume at
`0x088044d4`. Coverage is 99 of 191 instructions, with 92 remaining.

Implementations 314 through 317 extend the runtime through the sixth output.
The word at `0x088044e4` first retires as ID314's `JR` delay and later as
ID316's normal entry after ID315 returns through the caller. Delay-context
selection fails closed instead of aliasing that normal entry. ID316 reads
signed `t0`, stages the `BLTZAL` link unconditionally, selects taken target or
fallthrough dynamically, and executes the delay before handoff; the real route
is taken and its delay overwrites `ra=2`. The untaken three-word path remains
unowned. A fresh cycle-125 receipt authorizes only the pinned sixth format
with `a1=2`, exact 27-byte `bltzal: ra order: 00000002\n` service, and
resume at `0x0880453c`. Coverage is 125 of 191 instructions, with 66
remaining.

Implementations 318 and 319 extend the runtime through the seventh output.
ID318 uses an exact-BLTZALL atomic operation that owns guarded fetch/decode,
unconditional linking, and the taken-delay versus untaken-annul state change.
Ordinary instruction begin still rejects every likely control. Generated code
executes its ADDIU delay only when the helper reports the taken path; a
nonnegative synthetic probe confirms the delay is not fetched or retired.
The three-word untaken path remains unowned. A fresh cycle-139 receipt
authorizes only the pinned seventh format with `a1=2`, exact 28-byte
`bltzall: ra order: 00000002\n` service, and resume at `0x08804580`.
Coverage is 139 of 191 instructions, with 52 remaining.

Implementations 320 through 323 extend the runtime through the eighth output.
The shared `0x08804590` word executes first as a `JR` delay and later as a
normal ID322 entry. No runtime ABI addition is required for terminal
non-likely `BGEZAL`: the ordinary guarded begin/read/staged-link/delayed-retire
operations capture the source before the unconditional link, select the
nonnegative route, and execute the delay on either outcome. The real route is
taken and the delay overwrites `ra=2`; the three-word untaken path remains
unowned. A fresh cycle-165 receipt authorizes only the pinned eighth format
with `v0=0xffffffff`, `a1=2`, exact 27-byte
`bgezal: ra order: 00000002\n` service, and resume at `0x088045e8`.
Coverage is 165 of 191 instructions, with 26 remaining.

Implementations 324 through 327 close the remaining route. The compiled
runtime now has an exact `BGEZALL` atomic operation parallel to `BLTZALL`: it
guards branch fetch/decode, reads the old source, writes the unconditional
link, and commits either taken-delay or untaken-annul state without exposing a
partial likely branch. The real route takes its delay and writes `ra=2`; the
three-word untaken hole remains unowned. Cycle 179 authorizes only the ninth
pinned format with `v0=0x08820000`, `a1=2`, exact 28-byte
`bgezall: ra order: 00000002\n` service, and resume at `0x0880462c`.
The final nested and main returns reach the return sentinel at cycle 191.
Coverage is 191 of 191 instructions and all nine output calls are closed over
ten spans and twenty-seven generated entries.
