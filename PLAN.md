# PSPrecomp — Plan of Record

Static recompilation of PSP software (MIPS Allegrex → C → native), LLE-first,
following the proven family architecture. psxrecomp is the reference core;
ndsrecomp, gcnrecomp, segagenesisrecomp, snesrecomp, n64lle, and cdirecomp
each contribute a proven subsystem design.

**Status: IMPLEMENTATION — foundation landed; P0 and M0 gates remain open.**
The strict/candidate cache models, locked machine-profile identity, initial
physical map, partial declarative ISA, pre-kernel PRX/corpus input boundary,
and an initial shared-decoder CPU/event executor exist. The executor binds 127
scalar/HI-LO/control/scalar-memory, same-agent `LL`/`SC` reservation, raw
COP1/VFPU transport, `SYSCALL`, `BREAK`,
and bounded Main-kernel `MFIC`/`MTIC`
instructions, models the tested delay-slot and COP0
address/bus/syscall/breakpoint/coprocessor-unusable paths,
maintains independent Main/ME timelines, and classifies 352,020 of 352,896
words across the 14-PRX CPU/FPU/VFPU census as executable. Raw `MFC1`/`MTC1`
and `LWC1`/`SWC1` transport moved 1,229 words
from unknown to executable; correcting the hardware-proven `SEB` low bit moved
105 more. Main-only raw `MFV`/`MTV`, `LVS`/`SVS`, and aligned transactional
`LVQ`/`SVQ` moved another 674, leaving 1,694 unknown. The separate four-word
`VWB.Q` family is now recognized-unimplemented, leaving 1,690 unknown. Raw
`MOV.S` copies then move 292 words directly between uninterpreted FPRs,
leaving 1,398 unknown. Hardware-pinned FCR reads, ignored FCR0 writes, and all
four BC1 forms move 52 more words, leaving 1,346 unknown; FCR31 writes remain
fail-closed until the floating-point exception path exists. Strict
recognized-unimplemented rows now isolate the five FCR31 writes, 42
boot-critical `MFIC/MTIC` words, and 364 partial-quad VFPU words. That leaves
351,546 executable, 415 explicitly gated, and 935 unknown without pretending
the missing interrupt-control or partial-fault semantics execute. Exact
`VPFXS`/`VPFXT`/`VPFXD` producers now move 68 more words into raw pending
architected state, leaving 351,614 executable and 867 unknown while consumers
remain fail-closed until apply/consume semantics land.
A recognition-only VFPU breadth tranche classifies the remaining 554
operator/immediate words and 17 control-move words without attaching executable
semantics. An exact scalar-COP1 tranche classifies the final 296 words across
observed single-precision arithmetic, unary, conversion, and FCC0 comparison
forms. Those scalar rows are shared by Main and ME but remain recognition-only
pending FCSR and exception semantics. That recognition tranche produced
351,614 executable, 1,282 explicitly gated, and zero unknown. Three reviewed
`HW-IRQ-002` hardware runs then promoted the 42 exact `MFIC/MTIC rd=0` words
for Main-core kernel execution and MTIC values 0/1. The current census is
352,020 executable, 876 explicitly gated, and zero unknown. The additional
364 words are word-aligned partial-quad VFPU loads/stores with hardware-pinned
lane mapping and atomic masked memory effects; byte-misalignment and rejected
memory/fault behavior remain fail-closed. Reset, user-mode, ME, and
non-boolean interrupt-control cases remain fail-closed.
Shared Main/ME `ADD`, `ADDI`, and `SUB` now enter guest arithmetic-overflow
ExcCode 12 before destination effects, including correct delay-slot EPC/BD and
nested-EXL behavior. Their explicit unsigned host formulas promote 98,547
locked-firmware words from metadata-only to executable. Exact zero-stype
`SYNC` now revokes runtime dispatch authority through a dedicated ordering
barrier before it retires, promoting another 1,027 words. This yielded
6,883,910 executable and 61,299 metadata-only in the broader firmware census
before interrupt-control promotion. The exact 44 MFIC and 174 MTIC firmware
words yield 6,884,128 executable and 171,625 recognized-unimplemented.
Partial-quad promotion moves another 27,862 firmware words, yielding 6,911,990
executable and 143,763 recognized-unimplemented;
the remaining metadata set was then exactly
16,639 `CACHE`, 22,101 `LL`, and 22,559 `SC` candidates; their selector and
cross-agent reservation behavior remained gated on `HW-CACHE-001` and
`HW-CPU-002`.
Two reviewed `HW-CPU-002-LLSC-001`/`-002` hardware runs then resolved the
same-agent `LL`/`SC` reservation case in aligned module-owned user RAM: LL
computes and faults exactly like `LW` before arming the reservation, and SC
consumes it and reports success/failure without unconditionally clearing it
on an intervening ordinary same-agent store. This promotes all 22,101 `LL`
and 22,559 `SC` firmware words from metadata-only to executable, yielding
6,956,650 executable and 143,763 recognized-unimplemented;
the remaining metadata set was exactly 16,639 `CACHE` candidates. Their
decoder readiness has since been promoted only to an executable fail-closed
ordering floor: each decoded `CACHE` first takes exactly one cache-operation
barrier, then faults unimplemented without retirement. Thus no selector,
cache-state, or cross-agent effect is claimed and the 16,639 firmware words
remain HW-gated for semantic completion under `HW-CACHE-001` and
`HW-CACHE-002`; this structural binding merely changes the firmware census to
6,973,289 executable, zero metadata-only, and 143,763
recognized-unimplemented. It does not identify candidate cache actions with
Allegrex selectors.
The generic CPU/scheduler interrupt-admission floor now latches Cause.IP,
applies Status IE/EXL/ERL/IM eligibility, and admits Main then ME at a
zero-cost pre-fetch barrier, including at zero instruction budget. Reviewed
`HW-IRQ-002` evidence now pins the Main-core kernel rd=0 latch for MTIC 0/1,
including immediate zero-spacing visibility and process-entry state 1. PSP
INTC routing/acknowledgement, reset and user-mode behavior, ME behavior,
non-boolean MTIC, and pending-IRQ ordering remain blocked.
Status-derived KSU/EXL/ERL privilege now rejects unsupported modes before CPU,
scheduler, memory, or cache effects. Exact shared CP0 rows read Status, Cause,
EPC, PSP EBase, and ErrorEPC; write EPC/ErrorEPC; and execute ERL-priority
`ERET`, including immediate post-return interrupt resampling. Count and
MTC0 Status/Cause/EBase remain gated on clock and PSP write-mask evidence.
Main-core `CFC0/CTC0` now recognize the exact all-index control-bank encoding
without executing it. The locked firmware and uOFW prove bulk context
save/restore, but not reset/special-field behavior; ME remains profile-gated.
Neither form occurs in the 14-PRX census, so the burndown totals are unchanged.
The byte/halfword tranche
moved exactly 10,803 words from
metadata-only to executable, and the hardware-derived unaligned word-merge
tranche moved 88 more. The SPECIAL3
bitfield/transform tranche moved another 777, and `BREAK` moved the final 977;
no decoded word remains metadata-only. `SYSCALL` occurs zero times in the exact
14-PRX census, so its executable binding left the word totals unchanged. The
loader now handles
canonical sectionless firmware ELFs and both ordinary-loadcore and early-reboot
`PT_PRX_RELOC2` type dialects. The locked-dump gate relocates all 288 6.61
PRXs, including SysMem's 2,952 and LoadCore's 1,341 reboot relocations against
independent byte hashes. Program-header module-info discovery now inventories
753 export libraries with 15,072 functions and 866 variables, and 2,868 import
libraries with 26,590 functions and 526 variables. A guest-only function
linker now enforces LoadCore's
name/version/NOLINK/privilege rules and writes direct, syscall, missing-NID,
and weak-unresolved stub shapes without a host NID service table. Its stateful
4096-slot guest syscall table derives its seed from explicit reboot `a3` and
reboot-entry COP0 Count inputs, while retaining an explicit seed for restored
or isolated state. A registry-owned live Count source is read at the two exact
allocation points; deterministic tooling may instead supply both samples.
This reproduces first-fit allocation, one to four padding entries, rotated
target placement, link-time target unmasking, and release coalescing without
clearing stale slots. Live allocations are bound to
their exact ordered export targets so malformed, cross-table, or released
handles reject before guest mutation. A stateful resident registry deep-copies
normalized export records, reproduces LoadCore's signed-byte 128-bucket hash,
newest-head-first collision order, existing-WEAK version admission, stable
generation-tagged unregister, and registry-owned syscall reservation lifetime.
Durable function clients are keyed by the guest import-table address, retain
their importer image, attach to resident-local intrusive chains, and preserve
LoadCore's global weak-unlinked queue. Registration retries queued clients and
migrates ordinary clients from older weak providers through the selected new
resident without reapplying normal version, NOLINK, or privilege gates.
Explicit unlink writes `JR RA; NOP`; release detaches and queues weak clients
before reporting an attached strong client in use, and does not fall back to an
older provider. The allocation-failure path also preserves firmware's observed
machine order: migrated clients can become orphaned after detachment and before
the new resident is installed. An optional owned semantic sink now reproduces
LoadCore's four cache-callback slots: ordinary links request data-only range or
all-cache maintenance, an initial weak queue requests instruction-plus-data
range maintenance, retry/migration requests instruction-plus-data range or
all-cache maintenance, and weak release emits range then the variable-bearing
all-cache call. Duplicate, rejected, failed, and explicit unlink paths emit
none, including firmware's surprising unflushed `JR RA; NOP` explicit unlink.
The locked
firmware potential-provider graph partitions all 26,590 imports into 14,817
unique direct, 3,835 unique syscall, 7,546 multi-provider direct, 366
multi-provider syscall, and
26 weak-unresolved routes with no strong unresolved functions. The real
ThreadMan-to-InterruptManager pair mutates 16 direct stubs and its grouped-HI/LO
variable program at distinct load bases. The variable linker now models 6.61's
type-2/5/6 programs, len>=7 effective count, soft-failure attachment, raw-count
cache decisions, migration accumulation, explicit-unlink leak, and
unconditional weak-release subtraction. A sealed pre-execution runtime adapter
now moves loaded images into authoritative `MachineMemory`, routes linker writes
through the main CPU D-cache, and lowers static/dynamic LoadCore callbacks.
One bounded shipping-core follow-on now crosses that adapter's former post-seal
wall for the exact source-owned no-import lifecycle fixture. An opaque one-shot
scheduler receipt binds the scheduler, authoritative memory epoch, and complete
Main/ME frontiers with no queued event or eligible interrupt; the trusted PRX
loader pins raw, loader-relocated, profile, entry, and per-segment identities;
and `MachineMemory` preflights every range/overlap/authority/cache-fault and
allocation before an atomic cache/data/instance-table transition. The native
core has no generated-artifact dependency; the real-PRX rejection lane is
explicitly opt-in and requires the separately generated and verified PSPDEV
fixture. This admits bytes and mints an instance/epoch only. The same opt-in
lane also executes the pinned framebuffer CPU writer to its named post-store
VRAM boundary under the authoritative scheduler/interpreter/memory path,
including exact CPU/cache/VRAM witnesses and explicit test-owned
writeback/drain samples. After that drain, the latched display-controller shell
now scans physical VRAM to a deterministic visible PPM
(`fnv1a64=0x69d734b58e2e70ee`) through a PSP guest-addressed framebuffer
request that accepts only linear VRAM aliases. A typed set-buffer boundary also
distinguishes immediate visibility from a pending next-frame latch; the
boundary is explicit, not a timed vblank implementation. A runtime-owned
display surface now scans authoritative `MachineMemory` physical VRAM through
that same boundary, including the opt-in framebuffer PRX visible-frame witness.
It also exposes immediate and pending guest-visible framebuffer query state,
including accepted address aliases, for a later `sceDisplayGetFrameBuf` import.
The same controller now tracks PSP LCD mode state, accepting only mode 0 at
480x272 per the local `setmode` pspautotest evidence.
An isolated runtime display import-service shim handles `sceDisplaySetFrameBuf`
and `sceDisplayGetFrameBuf` against that surface, exposes the same mode state
through `sceDisplaySetMode`/`sceDisplayGetMode`, and now services
`sceDisplayWaitVblankStart` by advancing the explicit frame boundary when a
pending framebuffer exists. It maps valid PSP ABI framebuffer/mode requests
into runtime display state and validates guest ABI output pointers before
writing query results.
The loader-interpreter session now has the minimal call-return primitive needed
for such services: exact pending import match, `$v0` publication, and return to
guest `$ra` without executing the unresolved stub. It also owns a display
surface and can route a pending supported `sceDisplay` Set/GetFrameBuf import
through the display service. It is not yet a generic service dispatcher or
ThreadMan lifecycle.
A real-display-PRX boundary probe now hash-pins local
`pspautotests/tests/display/display.prx` and `setframebuf.prx`, installs each
loaded image through the sealed `MemoryAdapter`, and executes module entry to
the first import boundary. Both fixtures expose the expected `sceDisplay`
Set/GetFrameBuf stubs, but execution reaches `ThreadManForUser:446D8DE6`
after 31 retired instructions first. Returning thread ID 1 from that exact
CreateThread ABI reaches `ThreadManForUser:F475845D` StartThread four
instructions later; launching the created `user_main` entry then reaches
`StdioForUser:172D316E` before display calls. The pinned harness now services
the minimum measured `common.c` frontiers after that point and proves the real
`setframebuf.prx` path reaches `sceDisplaySetMode` and
`sceDisplaySetFrameBuf(0x44000000, 512, 3, 1)`, with that SetFrameBuf routed
through `RuntimeDisplaySurface` into pending guest-visible framebuffer state.
Continuing after SetFrameBuf is now pinned through the first newlib stdio
frontier. The harness seeds only the minimal `_impure_ptr -> _reent ->
stdout/stderr FILE` graph needed by `test_begin()` and uses fd-like
`StdioForUser` returns for stdin/stdout/stderr. With the section-derived
small-data `$gp=0x08827118`, the real path gets past the former
`lw v0,-0x7ff4(gp)` / `lw v1,8(v0)` fault at
`0x0880542c..0x08805430` and reaches the first host-output
`freopen("host0:/__testoutput.txt", "wb", stdout)` import:
`IoFileMgrForUser:109F50BC` at `$ra=0x0880e098`. Servicing that first
host-output open with fd `3` reaches the next pinned PSPSDK heap frontier,
`SysMemUserForUser:237DBD4F` at `$ra=0x0880e29c`, with partition `2`, name
pointer `0x0881d304`, low allocation type `0`, and size `0x01500000`.
Returning block ID `0x100` then reaches `SysMemUserForUser:9D9A5BA1`
`sceKernelGetBlockHeadAddr` at `$ra=0x0880e2b4`; returning heap base
`0x08840000` carries the same real path to the second host-output
`freopen("host0:/__testerror.txt", "wb", stderr)` `sceIoOpen`. Returning fd
`4` then reaches `ThreadManForUser:94AA61EE` current-priority at
`$ra=0x08805500`; returning priority `0x20` reaches the real
`CreateThread("resched", 0x08804d70, 0x20, 0x1000)` boundary at
`$ra=0x0880552c`. Returning a distinct resched thread ID `3` now carries the
path through `sceKernelGetSystemTimeWide` (`ThreadManForUser:82BC5777`) at
`$ra=0x08804de0`, with the 64-bit return modeled in `$v0/$v1`, then through
`sceKernelTerminateThread(3)` and `sceKernelStartThread(3, 0, 0)` to the first
post-resched immediate framebuffer loop. That loop reaches and services
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 0)` at `$ra=0x088042f0`, followed
by `sceDisplayGetFrameBuf(..., sync=0)` at `$ra=0x08804314`, which writes back
the immediate framebuffer address, stride, and format from the runtime display
surface. Resuming from that query reaches the next timed-loop
`sceKernelGetSystemTimeWide` at `$ra=0x08804de0`, with returned framebuffer
values live in `a3=0x04000000`, `t0=512`, and `t1=3`.
That next cycle is now pinned through another `TerminateThread(3)` /
`StartThread(3, 0, 0)` pair into
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 1)` and
`sceDisplayGetFrameBuf(..., sync=1)`, both serviced against pending runtime
display state. Resuming from the pending query reaches the next timed-loop
`sceKernelGetSystemTimeWide` at `$ra=0x08804de0`, with `a1=0x0881ca40` and the
pending framebuffer values again live in `a3/t0/t1`. One more timed cycle now
reaches the real `setframebuf.cpp` invalid-sync case,
`sceDisplaySetFrameBuf(0x04000000, 512, 3, -1)` at `$ra=0x088042f0`; the
runtime display service intentionally rejects it with `0x80000107`, matching
the pspautotests expected transcript and preserving the valid framebuffer
state. The follow-up `sceDisplayGetFrameBuf(..., sync=-1)` at `$ra=0x08804314`
is also rejected with the same invalid-sync code while leaving the previous
query outputs intact; resuming from it reaches the failure-report timed-loop
`sceKernelGetSystemTimeWide` with `a2=0x80000107` and the prior framebuffer
values still live in `a3/t0/t1`. The second sync-mode invalid test repeats the
same `SetFrameBuf(-1)`/`GetFrameBuf(-1)` rejection pair, reaches another
failure-report timed-loop call with `a1=0x0881ca54`, and then arrives at the
pinned checkpoint transcript frontier: `sceIoWrite(1, 0x08840050, 0x10)` at
`$ra=0x0880e364`. Returning byte counts from that and the following transcript
writes (`0x3f`, `0x3d`, `0x3c`, `0x3b`, `0x1`) carries the real path through
one more timed ThreadMan cycle to the first Format-section display import:
`sceDisplaySetFrameBuf(0x04000000, 512, 0, 0)` at `$ra=0x088042f0`, matching
the `Immediate -> 565` case in the pspautotests source. The runtime service
rejects that immediate format-0 request with `0x80000107`, the follow-up
`sceDisplayGetFrameBuf(..., sync=0)` reports the preserved immediate state
`addr=0x04000000, bufw=512, fmt=3`, and the path reaches the next report-time
`sceKernelGetSystemTimeWide` at `$ra=0x08804de0` with `a1=0x0881ca60`.
The following cycle now reaches the `Latched -> 565` case:
`sceDisplaySetFrameBuf(0x04000000, 512, 0, 1)` at `$ra=0x088042f0`, with
`t0=1` and `t1=0x20` still live from the real path. The runtime display
service accepts that pending format-0 request, and the follow-up
`sceDisplayGetFrameBuf(..., sync=1)` reports
`addr=0x04000000, bufw=512, fmt=0`. The subsequent report-time call is pinned
at `$ra=0x08804de0` with `a0=0x0881c9a4`, `a1=0x0881ca74`,
`a2=0`, `a3=0x04000000`, `t0=512`, and `t1=0`; the harness treats that
frontier as the explicit frame-boundary latch. After it presents pending
format 0, the next `sceDisplaySetFrameBuf(0x04000000, 512, 0, 0)` immediate
call succeeds and its `sceDisplayGetFrameBuf(..., sync=0)` query reports
`fmt=0`. The following Format-section probe is pinned as
`sceDisplaySetFrameBuf(0x04000000, 512, 4, 1)` at `$ra=0x088042f0`; runtime
rejects the unsupported pending format with `0x80000107`, and
`sceDisplayGetFrameBuf(..., sync=1)` preserves the reported format-0 state.
The next probe repeats that unsupported-format path with
`sceDisplaySetFrameBuf(0x04000000, 512, -1, 1)`, preserving the same format-0
pending query and reaching the report-time import with `a1=0x0881cac0`. The
following path leaves the helper-callsite loop and reaches
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 1)` at `$ra=0x0880460c`, then
`sceDisplaySetFrameBuf(0x04000000, 512, 3, 0)` at `$ra=0x0880462c`; both are
serviced through the runtime display import service and restore ABGR8888 state
before the transcript returns to `sceIoWrite(1, 0x08840050, 0x0c)` and then
the following `sceIoWrite` transcript lengths `0x4a`, `0x44`, `0x52`,
`0x4e`, `0x4f`, and `0x1`. The harness then services the report-time
ThreadMan path, rejects the following narrow
`sceDisplaySetFrameBuf(0x04000000, 256, 3, sync)` probes for sync 0 and 1
with `0x80000104`, and confirms both GetFrameBuf queries preserve the
visible 512-wide ABGR8888 framebuffer. Servicing the pending narrow-report
`sceKernelGetSystemTimeWide` checkpoint and the resched Terminate/Start pair
returns to a repeated narrow immediate
`sceDisplaySetFrameBuf(0x04000000, 256, 3, 0)` frontier at
`$ra=0x088042f0`; the repeated Set/Get path is rejected the same way and
reaches report-time pointer `0x0881cb08`. Servicing that report exposes the
next edge case, a pending RGB565 request with stride `0xffffffc0`
(`sceDisplaySetFrameBuf(0x04000000, -64, 0, 1)`), which the runtime rejects
as invalid address while the query preserves the visible 512-wide ABGR8888
state and reaches the stack-backed report-time frontier.
Servicing that path exposes the sibling pending RGB565 stride `0xffffffff`
case (`sceDisplaySetFrameBuf(0x04000000, -1, 0, 1)`), which is rejected with
the same invalid-address result while preserving the visible ABGR8888 query
state and reaching the same stack-backed report-time shape.
The following serviced report reaches the pending RGB565 zero-stride case
(`sceDisplaySetFrameBuf(0x04000000, 0, 0, 1)`), which rejects as invalid size
and preserves the same visible ABGR8888 query state before the report-time
frontier. Servicing that path reaches the pending RGB565 stride-1 case, which
is classified the same way and preserves the same visible state. The next
measured stride is `0x10`, also rejected as invalid size while preserving the
visible ABGR8888 query state. Servicing that report reaches stride `0x20`,
which follows the same rejection/query/report shape. The next serviced report
reaches stride `0x40`, again preserving visible ABGR8888 state after the
invalid-size rejection.
Servicing that path reaches stride `0x60`, which follows the same
invalid-size rejection and visible-state preservation.
The next serviced report reaches stride `0x80`, again with the same
invalid-size rejection, fallback query state, and report-time shape.
Servicing that report reaches stride `0x1c0` (448), which remains below the
visible width and is classified the same way.
The next serviced report reaches stride `0x1e0` (480); this is accepted as
pending RGB565 state, and the sync=1 GetFrameBuf query reports
top `0x04000000`, stride `480`, and format `0`.
The same accepted pending RGB565 shape is now pinned for strides `0x200`
(512) and `0x300` (768), with each GetFrameBuf(sync=1) query reporting the
new stride and the following report-time import carrying it in `t0`.
Servicing the stride-768 report reaches and accepts stride `0x400` (1024)
with the same pending RGB565 query/report shape.
Servicing the stride-1024 report reaches and accepts stride `0x800` (2048)
with the same pending RGB565 query/report shape.
The following stride `0x1000` (4096) pending RGB565 request exceeds the VRAM
visible-frame extent, rejects with invalid address, and preserves the pending
stride-2048 RGB565 query state in the report-time registers.
The next measured stride jumps to `0x8000` (32768) and follows the same
invalid-address rejection while preserving that pending stride-2048 state.
The following measured stride `0x01000000` follows the same invalid-address
preserved-state path.
Servicing that report exits the large-stride loop into late-callsite
ABGR8888 restore calls at `$ra=0x08804770` (pending) and `$ra=0x08804790`
(immediate), then reaches `sceIoWrite(1, 0x08840050, 0x0c)`.
Returning the transcript byte counts pins the following 22-write burst
(`0x4a`, `0x48`, `0x56`, `0x48`, `0x47`, `0x46`, `0x46`, `0x47`, `0x47`,
`0x47`, `0x47`, `0x48`, `0x48`, `0x44`, `0x44`, `0x44`, `0x46`, `0x46`,
`0x4a`, `0x4b`, `0x4e`, `0x1`) and reaches
`sceKernelGetSystemTimeWide` at `$ra=0x08804de0` with `a0=0x0881cb38`.
Servicing that report-time path reaches
`sceDisplaySetFrameBuf(0x04088000, 512, 3, 0)`; runtime accepts the offset
VRAM ABGR8888 framebuffer, GetFrameBuf(sync=0) reports it, and the next
report-time import carries `a3=0x04088000`, `t0=512`, and `t1=3`.
Servicing that report then reaches the matching pending
`sceDisplaySetFrameBuf(0x04088000, 512, 3, 1)` path; GetFrameBuf(sync=1)
reports the same offset ABGR8888 state and returns to report-time with
`a1=0x0881cb5c`.
The next report cycle repeats the immediate offset ABGR8888 Set/GetFrameBuf
path and returns to report-time with `a1=0x0881cb70`.
Servicing that report reaches and accepts the shifted immediate offset
`sceDisplaySetFrameBuf(0x04088004, 512, 3, 0)`; GetFrameBuf(sync=0) reports
the shifted guest address and returns to report-time with `a1=0x0881cb94`.
Servicing that report reaches the next immediate offset
`sceDisplaySetFrameBuf(0x04088010, 512, 3, 0)`; GetFrameBuf(sync=0) reports
that exact guest address and returns to report-time with `a1=0x0881cbb0`.
The following restarted-thread display cycle accepts the guest-visible VRAM
alias `sceDisplaySetFrameBuf(0x44088000, 512, 3, 0)`; GetFrameBuf(sync=0)
preserves that alias and returns to report-time with `a1=0x0881cbc8`.
The next restarted-thread cycle rejects the main-RAM framebuffer request
`sceDisplaySetFrameBuf(0x08800000, 512, 3, 0)` with `0x80000103`, preserves
the `0x44088000` visible alias state, and returns to report-time with
`a1=0x0881cbe0`.
The following restarted-thread cycle rejects
`sceDisplaySetFrameBuf(0x00100000, 512, 3, 0)` the same way, preserves the
`0x44088000` visible alias state, and returns to report-time with
`a1=0x0881cbf4`.
The next restarted-thread cycle rejects
`sceDisplaySetFrameBuf(0x06800000, 512, 3, 0)` with the same preserved alias
state and returns to report-time with `a1=0x0881cc10`.
Servicing that report exits the restarted framebuffer-address probes and
reaches `sceIoWrite(1, 0x08840050, 0x0d)` at `$ra=0x0880e364`.
Returning that byte count reaches the next transcript write from the same
callsite, `sceIoWrite(1, 0x08840050, 0x48)`.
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
Servicing the TerminateThread/StartThread pair reaches and accepts
`sceDisplaySetFrameBuf(0, 512, 3, 0)`; GetFrameBuf(sync=0) reports top `0`,
stride `512`, format `3`, and returns to report-time with `a1=0x0881cc38`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches and accepts
pending `sceDisplaySetFrameBuf(0, 512, 3, 1)`; GetFrameBuf(sync=1) reports
top `0`, stride `512`, format `3`, and returns to report-time with
`a1=0x0881cc4c`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches late ABGR8888
restore calls at `$ra=0x08804978` (pending) and `$ra=0x08804998`
(immediate), then accepts `sceDisplaySetFrameBuf(0, 0, 3, 0)`;
GetFrameBuf(sync=0) reports top `0`, stride `0`, format `3`, and returns to
report-time with `a1=0x0881cc60`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches pending
`sceDisplaySetFrameBuf(0, 0, 3, 1)` at `$ra=0x088042f0`.
Servicing that pending display-off set reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x08804314`.
Servicing that query reports top `0`, stride `0`, format `3`, and returns to
report-time with `a1=0x0881cc88`.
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
Servicing that query reports top `0`, stride `0`, format `0`, and returns to
report-time with `a1=0x0881ccac`.
Servicing that report reaches the next rescheduler
`sceKernelTerminateThread(3)` frontier at `$ra=0x08804ecc`.
Servicing the following TerminateThread/StartThread pair reaches pending
`sceDisplaySetFrameBuf(0, 0, 0, 1)` at `$ra=0x088042f0`.
Servicing that pending display-off set reaches
`sceDisplayGetFrameBuf(..., sync=1)` at `$ra=0x08804314`.
Servicing that query reports top `0`, stride `0`, format `0`, and returns to
report-time with `a1=0x0881ccc4`.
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
Continuing past the debug-screen setup loop, timed vblank, and full
pspautotests transcript remains future work.
The scanout surface exposes raw 480x272 RGB bytes for future presenters, with
PPM kept as a deterministic test/export container; it now decodes PSP RGB565
format 0 and RGB5551 format 1 in addition to the existing ABGR8888 format 3
path.
Address-zero guest set-buffer requests now model the pspautotests-observed
display-off state, suppressing scanout immediately or at the explicit pending
frame boundary depending on sync mode.
It does not link residents, service arbitrary imports, create a module thread,
unload/reload, promote compiled code, execute guest LoadCore, complete M3,
boot, configure display MMIO, vblank/swap, or render.
The evidence-backed boot seed and live-Count consumption boundary are now
modeled and locked to reboot/LoadCore instructions. Cold-boot IPL `a3` and an
architectural Count clock/reset source are not yet present, so the runtime does
not fabricate either value from zero, wall time, or retired instructions.
The executor
now runs through an
AddressMap-backed 32 MiB Main-RAM path with functional
I/D caches and cached/uncached aliases. That path matches the independent P0
strict model for 100,000 randomized actions. A 31-instruction smoke slice of
the real prebuilt `icache.prx` compatibility corpus now covers taken and
annulled branch-likely paths and stops before executing the unbound
`sceKernelCreateThread` import stub, with its exact loader identity and guest
arguments asserted. A separate direct test-main slice reaches the exact
`sceKernelIcacheInvalidateRange` boundary in 11 instructions; it does not
bypass the missing thread services or dispatch that cache import. The
pspautotests inventory marks this test as not working on real PSP hardware, so
it is not used as a cache-hardware oracle. A separate executable hardware-order
probe preserves dirty D-cache isolation until D writeback/invalidate and then I
invalidate expose replacement code. P0 now has C-compiled per-access
inline sites
plus a provisional cooperative block lease that performs one generation
authorization for lexically dominated same-line accesses and terminally
deoptimizes before effects. ABI v4 retains the append-only v2 context prefix
and the nine exact v3 reasoned barriers, then adds a classify-before-begin
proof for complete guest virtual spans. The locked AddressMap admits only KU0
cached Main RAM for User/Kernel and K0 cached Main RAM for Kernel, canonicalizes
both to the same zero-based 32 MiB backing offsets, and rejects uncached,
non-RAM, wrapping, cross-line, and backing-overflow spans before token, cache,
memory, or CPU effects. Every semantic barrier advances a classification epoch;
begin and authorization revalidate caller-held proofs, so mutation or reuse
after mapping/privilege/event boundaries fails closed. Block begin binds the
dispatcher-supplied core explicitly,
and authorization binds the site CPU plus D- versus I-cache use. Barrier and
metric counters saturate and fail closed on semantic exhaustion. Event and interrupt
hooks can now reject before effects and retain their pending source for exact
retry. Directed probes distinguish both core-handoff directions from same-core
work, writeback from invalidate, every reason, malformed ownership, and a fixed
generated-C guest-call split that requires a fresh post-barrier authorization.
A narrow fixed-symbol benchmark demonstrates the expected crossover,
including a one-access loss and material code growth. Its provisional hybrid
therefore retains the per-access site for one static access and selects a lease
for four or sixteen proven same-line, barrier-free accesses under GCC. MSVC
reverses the one-access timing while preserving the longer-block lease wins, so
the policy is not portable evidence for an ABI freeze. P0 still requires
a general shipping dispatcher plus call/mapping/other-CPU barrier integration,
specialized uncached/scratchpad/VRAM/MMIO/boot-ROM paths, realistic emitted workloads, a
code-size budget, the remaining compiler/LTO/tcc matrix, and a
measurement-backed ABI choice. The crucible contracts do not freeze the ABI or
claim those shipping integrations. The production compiled-runtime path now
removes privilege, core, and canonical-address claims from generated C
entirely. `PspCompiledRuntime` captures its runtime-owned dispatch core at construction,
mints a nonzero invocation generation, snapshots the live
`CpuState::effective_privilege` and complete execution provenance at entry,
and rechecks all four before instruction, authorization, retirement, and leave
effects. An optional `Memory` capability now gives `PspCompiledRuntime`
exclusive opaque ownership of a `MachineMemory` dispatch. Hit-only store
authorization binds one resident Main-RAM D-cache line to the exact memory,
owner, invocation, core, effective privilege, set, way, tag, and nonwrapping
set generation. After each atomic scalar commit, the same opaque lease may
authorize another exact same-line span without a second set/tag search.
Unsupported spans and misses retain the authoritative generic store path;
stale, foreign, malformed, or conflicting authority exits before staged CPU
or memory effects. Generic and leased cached stores share byte writes,
dirtying, and per-byte cache-age behavior. Cache operations, device actions,
snapshots, scheduled events, and interrupt admission revoke production
ownership before their effects; rejected scheduler hooks leave their source
pending for exact retry. Runtime failure, clean leave, and destruction release
ownership, and rejected clean release is terminal rather than completion.
Unknown cores, invalid or drifting KSU/EXL/ERL, provenance/visibility drift,
counter exhaustion, and capability absence fail closed or retain the generic
path as appropriate. The same dispatch now has an additive read-only lease for
resident, aligned Main-RAM D-cache hits. It revalidates the exact memory,
opaque lease object, invocation, core, privilege, mapping, set, way, tag, and
generation before exposing a value, advances cache age exactly like the
generic byte path, and retains one authorization across a generated four-`LW`
same-line burst. Same-kind substituted authority rejects before fallback;
deliberate store-to-load or load-to-store transitions revoke and use the
generic path. Direct and `SingleMainCompiledDispatcher` execution of manifest
ID 202 match the interpreter across complete CPU and canonical cache/memory
checkpoints. This closes the generated-code parallel privilege/core ABI and
the first production scalar store/load leases for the compiled slice, but does
not freeze the ABI or provide general call/mapping/core-handoff barriers,
instruction-fetch leases, specialized non-RAM paths, or precise terminal
replay. M0
still requires scratchpad/VRAM/MMIO/boot-ROM memory behavior, an
evidence-pinned ME memory profile, complete CPU/COP state and ISA, devices, the
remaining scheduler boundaries, and execution of the authoritative corpus to
expected output. No P0 or M0 gate is claimed.
Three direct corpus execution lanes now select compiled immutable descriptors and
run through the authoritative interpreter, scheduler, PRX loader, and
`MachineMemory`. Bounded raw size/SHA, canonical post-relocation image SHA,
entry/formatter fingerprints, and exact per-fixture format addresses and bytes
establish identity; live formatter fingerprints are rechecked at every call.
Imports have priority, and malformed frontier, stale code/provenance, output,
host exception, and budget paths fail closed before transcript/CPU effects.
The stripped `lsu.prx` test-main still produces the preserved 1,835-byte oracle
plus one final LF in exactly 2,557 instructions. The sealed `cpu_alu.prx`
test-main reaches its sentinel in 106,273 instructions and 2,763 typed output
calls, matching its 33,489-byte, 83-line oracle exactly. The independent
`cpu_branch.prx` test-main reaches its sentinel in 191 instructions/cycles and
nine calls, matching its 239-byte oracle exactly without CRT, imports, or an
ISA rejection. These remain harness-assisted CPU/control/memory reachability
evidence, not full corpus execution and not an M0 claim.
The `cpu_branch` lane is also the first corpus case with a fixed complete-case
witness: its nine test-owned output boundaries pin ordinal, kind, PC, return
PC, and cycle; its terminal modeled CPU state and non-destructive canonical
memory/cache digest are pinned; and private rejection probes cover due events,
eligible interrupts, a post-admission live illegal instruction, and reordered
output frontiers. These checks establish deterministic local conformance only.
They do not turn the transcript into PSP service truth or the terminal witness
into hardware evidence, and the remaining M0 corpus and machine-profile gates
stay open.
The first pre-M1 compiled checkpoint now emits the exact six-word framebuffer
loop as a separately compiled C11 object. Three immutable fixture descriptors
admit only its normal entry and the taken/fallthrough delay-slot resumptions;
all instruction fetches, GPR accesses, stores, timing, budgets, content and
provenance guards, and retirement flow through the authoritative compiled
runtime over `CpuState` and `MachineMemory`. The full 783,360-instruction frame
matches the interpreter across complete current CPU/COP/FPU/VFPU state,
physical VRAM, and exact deterministic binary PPM scanout bytes. The compiled
PPM can be written explicitly as a validated artifact after the complete test
passes, while the registered no-argument test remains side-effect free.
Budget/event boundaries, both delay edges, first/interior stale
content, every provenance field, fetch/store faults and host exceptions, and
malformed delay state fail closed under MSVC and MinGW. This removes the
earlier test-owned state/store ABI, but remains an exact synthetic topology
with empty fixture identity, interpreter fallback for unregistered interior
entries, and no general dispatcher, exception/replay path, or final memory ABI.
It therefore does not change the 14-PRX instruction burndown and does not claim
M1 parity. The authoritative identity/lease follow-on likewise does not change
that burndown: a second exact generated artifact executes four contiguous
same-line `SW` instructions through one runtime-owned authorization and three
retained reuses. Instrumentation requires four lease commits and zero generic
stores, while a separate real-`MachineMemory` differential matches complete
CPU state, D-cache-visible values, dirty physical-backing isolation, and exact
retirement. Ownership, stale generation, malformed capability, release,
cache/device/snapshot, event/interrupt rejection-and-retry, budget, fault, host
exception, and delay-resumption probes pass all 28 registered tests under both
MinGW and MSVC. This is an architecturally valid compiled store block, not a
general compiled dispatcher, full cosim campaign, P0, M0, or M1 claim.
A sealed selection-only registry is the next dispatcher prerequisite. It owns
deep-copied artifact spans, integer implementation IDs, core/profile, complete
provenance, visibility epoch, and exact normal/delay frontiers; construction
sorts deterministically and rejects malformed spans, duplicate IDs/routes, and
same-identity overlap between distinct artifacts. Explicit aliases within one
artifact remain legal, including the framebuffer's taken and fallthrough
routes at the same delay-slot PC. Selection is allocation-free and
`noexcept`, rejects unknown CPU state before using `CpuState::profile()`, and
cannot store or invoke a generated function pointer. This checkpoint performs
no invocation and claims fallback only as a future dispatcher decision. In
particular, post-fetch compiled exits cannot yet be replayed by calling the
interpreter: the compiled fetch has already changed functional I-cache/LRU
state, so exact replay needs an opaque one-shot captured-fetch handoff.
The complete registered suite passes 29/29 under both MinGW and MSVC.
A versioned, data-only generated-program manifest now connects selection to
invocation without giving callable authority to the registry. The manifest
references the exact immutable `PspCompiledBlockV1` descriptors used at
entry; import deep-copies their artifact/core/provenance/span/frontier/ID
metadata, exact binding rejects drift, and a generated integer switch reports
unknown IDs distinctly. The first outer dispatcher is intentionally limited
to one runnable Main CPU with ME halted. At every frontier it pumps the
authoritative scheduler with budget zero, interprets exactly one instruction
only for safe pre-fetch registry nonmatches, invokes hits through a fresh
compiled runtime, and requires a fully quiescent memory/runtime handoff.
Block-complete, event-boundary, and exact budget exits redispatch. A fetch on
capable memory now retains an opaque one-shot success-or-failure ticket for
supported-instruction `INSTRUCTION_FETCH_FAULT`, exact `CONTENT_MISMATCH`,
equal-word `UNSUPPORTED_INSTRUCTION`, and equal-word
`CONTROL_IN_DELAY_SLOT` exits. Acceptance re-attests the reason-specific
outcome and complete `CpuState`, atomically consumes the ticket plus
dispatch/store authority, and executes the interpreter's shared fetch-failure
or post-fetch body without a second fetch or I-cache/LRU mutation. Replay
retires or faults before the next scheduler/event pump; unsupported memory and
pre-fetch decode/gate/likely rejects retain terminal behavior. The real generated
framebuffer manifest and switch now compose through this dispatcher and
`MachineMemory`
with full CPU-state and complete-VRAM interpreter parity. Adversarial probes
cover final-cycle event delivery, miss faults, malformed returns, fabricated
retirement, failed release, halted-ME mutation, and core handoff. Expanded
real-program cosim cuts the framebuffer block after its branch, then resumes
the exact taken/fallthrough delay aliases through generated IDs 102/103 on a
second dispatcher run. Generated ID 201 also carries the retained-lease store
burst through the outer dispatcher; matched writeback-invalidate and reload
prove all four dirty stores reach backing without collateral RAM/VRAM drift.
The captured-fetch rejection matrix binds owner, token, original state object,
every state/provenance value, address, actual/expected words, retirement, and
cycles; barriers, ordinary access, cached-store capability activity, malformed
attestation, double use, and destruction revoke or reject before replay.
Unknown actual words preserve interpreter `CpuFault` semantics, throwing replay
preserves the compiled cycle frontier, an equal captured `SYSCALL` preserves
exception state and event order, and a captured `JR` in a delay slot preserves
the zero-retirement control fault. Captured instruction-bus and address faults
preserve exact COP0, delay-slot, retirement, event, and compiled-prefix state;
the authoritative `MachineMemory` path also proves complete CPU/RAM/VRAM
parity. A real captured `SW` changes uncached VRAM with complete CPU/RAM/VRAM
parity. Both toolchains pass all 30 registered tests. This is not yet dual-core
dispatch, universal fetch-before-decode precedence, every post-fetch exit,
call/import/mapping barrier integration, dynamic shard promotion, full compiled
corpus cosim, or an M1 claim.
A cycle-keyed same-process checkpoint protocol now establishes the first
executable portion of the M1 cosim gate without claiming the full campaign. At
each strictly advancing frontier the interpreter must submit first, followed by
the compiled engine at the identical sequence and Main-CPU cycle. Comparison
covers complete
current Main/ME `CpuState` plus non-destructive canonical physical RAM, VRAM,
functional I/D-cache, and memory-control/profile state. Domain-separated
SHA-256 digests accelerate mismatch classification; exact retained canonical
bytes decide equality and localize the first physical or serialized difference,
including size drift.
The protocol latches its first divergence and rejects compiled-first,
out-of-order, repeated, mismatched-cycle, and malformed checkpoints. The four
required admission gates pass: known equal, injected register difference,
injected memory difference, and protocol/order failure. Quiescence probes also
prove observation rejects an open installation or live dispatch authority
without mutating or revoking it. Both MinGW and MSVC pass all 31
registered tests. Incremental dirty-memory hashing, an external shared schema
and coordinator, dual-core scheduling frontiers, the full compiled corpus, and
M1 remain open.
The first real hash-pinned compiled corpus block now covers the complete
eight-instruction `cpu_branch.prx` test-main entry block. Its fixed DEV_ORACLE
preparation path accepts only the artifact path and shares the corpus runner's
registered size/raw SHA-256, PRX relocation, complete canonical relocated-image
SHA-256, install/seal, initial state/provenance, and fingerprint checks. It
returns no caller-selected ID, address, extent, words, or policy. The shipping
C emitter decodes and canonically gates the block's `ADDIU`, four `SW`, `ADDU`,
relocated direct `JAL 0x08804340`, and architectural NOP delay slot, then emits
only existing compiled-runtime ABI calls plus an exact identity descriptor. A
separate DEV_ORACLE manifest/switch registers the span
`[0x0880463c,0x0880465c)` as implementation 301. Budget seven preserves
`ra=0x0880465c` at the exact JAL delay frontier; budget eight reaches
`0x08804340`. Both match the interpreter over complete current Main/ME CPU and
canonical RAM/VRAM/cache/control state, including distinct `a0`/`a1`/old-`fp`
stack stores with dirty-backing isolation. A live JAL replacement detects
actual `0x00000000` versus expected relocated `0x0e2010d0` after six retires
and replays it exactly. Both toolchains pass all 32 registered tests. The later
`test_jal` continuation, semihost boundary integration, whole 191-instruction/9-call
compiled transcript, general calls, full corpus cosim, and M1 remain open.
Compiled instruction entry now performs its single live fetch/capture and
exact content comparison before decoding, execution-gating, likely-control
rejection, or timing lookup. Protocol, dispatch identity/provenance, exact PC,
budget, exhausted-cycle, and due-event guards remain intentionally pre-fetch.
Consequently a live fetch fault outranks an invalid expected word, and a live
content mismatch outranks expected-word semantic admission. Capable memory can
hand equal unknown/gated/likely words or mismatched actual words to the
interpreter through the existing one-shot ticket without a second fetch;
noncapturing memory remains terminal after its one fetch. Ticket ownership is
recorded immediately so post-capture exceptions cannot leak dispatch authority.
Adversarial runtime/dispatcher probes cover unknown and metadata-only words,
throwing and failed fetches, captured mismatch replay, and a taken branch-likely
frontier while preserving zero-fetch budget/event/provenance rejection. Both
MinGW and MSVC pass all 32 registered tests. Remaining post-fetch body exits,
dual-core dispatch, calls/imports/mapping barriers, full corpus cosim, and M1
remain open.
The first post-fetch body replay now covers only an equal decoded `SW` whose
generated size and effective address exactly match the fetched encoding and
whose address is misaligned. Capable memory retains the fetch ticket through
side-effect-free GPR reads/staging; the runtime detects this AddressError before
any lease, classification, or data-memory call, discards staging, and hands the
word to the interpreter without a second instruction fetch. Normal and
delay-slot exceptions match complete CPU state, including BadVAddr, EPC/BD,
cycle-one event order, and canonical `MachineMemory` RAM/VRAM/cache/control
state. Mutated reason/detail/address/word attestations reject atomically, and a
wrong generated size or effective address cannot request replay. An aligned
store that
fails once is attempted exactly once and remains terminal, proving generic
store faults cannot be accidentally retried. Both MinGW and MSVC pass all 32
registered tests. Other data faults, remaining post-fetch body exits, precise
compiled guest exceptions, dual-core dispatch, general calls, full corpus
cosim, and M1 remain open.
The same hash-pinned preparation now projects a second fixed basic-block
prefix, the 11 instructions at `[0x08804340,0x0880436c)` from the `test_jal`
entry. One artifact manifest owns two sorted nonoverlapping spans and routes
implementations 301 and 302 without inventing a host-to-host call edge. The
emitter's narrow extension admits scalar `LW` through one combined
load-and-retire ABI operation and admits this block's linear `ADDIU` delay
slot. Cumulative budgets 14 and 15 isolate the cached `LW` transition; budgets
17, 18, and 19 match the interpreter before the second `JAL`, in its live delay
slot with `ra=0x0880436c`, and at `0x08804378` after
the delay overwrites `ra=2`. Comparison covers complete current Main/ME state
and canonical RAM/VRAM/cache/control state, including three dirty second-frame
stores and the `LW` observing cached `0xffffffff`. Live `LW`, JAL, and delay
mutations mismatch at their exact generated frontiers and replay the captured
words; the delay mutation sets `ra=3` after ten new retires. Misaligned `LW`
gains the same exact pre-memory AddressErrorLoad replay
discipline as `SW`; aligned and generic load failures remain terminal and are
never retried. This establishes 19 compiled prefix instructions across two
blocks. The target continuation, first output boundary, remaining calls and
returns, full 191-instruction transcript, general load/call lowering, full
corpus cosim, and M1 remain open.
The next exact continuation adds implementation 303 for the eight instructions
at `[0x08804378,0x08804398)`, bringing the compiled prefix to 27
instructions across three blocks. The emitter adds only canonical `LUI` and
the already scalar `ADDU` form in a JAL delay slot; relocation-pinned high/low
address materialization produces `a0=0x0881bb20`, cached `LW` produces `a1=2`,
and the final relocated JAL reaches the first output boundary at `0x08808028`.
Cumulative budgets 22, 23, 25, 26, and 27 match complete CPU and canonical
memory/cache state, including the dirty stack word changing to `2` while
backing remains zero. LUI, low ADDIU, JAL, and an observable delay-slot
mutation each mismatch and replay at the exact captured-fetch frontier. This
block stops before servicing the output boundary: it emits no transcript bytes
and claims no semihost integration. The output call, continuation at
`0x08804398`, remaining 164 instructions, later calls/returns, full compiled
transcript, and M1 remain open.
The first-output integration now gives the compiled dispatcher the same typed
instruction-boundary stop used by the interpreter, after due event and
interrupt admission but before selection, fetch, or generated execution.
The sealed DEV_ORACLE authority retains the exact loaded image, memory
installation, provenance, live output fingerprint, first format, 24-byte
extent, and return address. Once the boundary at `0x08808028` has actually
been observed, its one-shot service formats exactly 24 bytes from the pinned
first format and live guest arguments; the canonical state emits
`jal: ra order: 00000002\n`, sets `v0=24`, and resumes at `0x08804398`
without retiring an instruction or advancing cycle 27. Strong
interpreter/compiled checkpoints match CPU plus canonical memory/cache state
before service, after service, and after the first resumed instruction. Exact
budget exhaustion still wins when retirement 27 merely lands on the target;
a later zero-retire dispatch must observe the boundary before service is
authorized. The scheduler or dispatcher records a cycle-keyed exact-state, one-shot
observation receipt; direct predicate calls do not arm service, and rejected
service consumes the receipt. Snapshot failure rejects without terminating.
Boundaries are observed between compiled
invocations, not inside a generated multi-instruction block. This is a fixture-specific harness
bridge, not general semihost or import emulation. The continuation, remaining
164 instructions, later calls/returns, full compiled transcript, and M1 remain
open.
The next exact continuation adds implementation 304 for the five-instruction
`test_jal` epilogue at `[0x08804398,0x088043ac)`, bringing the prefix to 32
instructions across four blocks. The emitter admits a terminal canonical `JR`
without a generated link write, reads its live target before retirement, and
executes the linear `ADDIU` delay slot through the existing runtime ABI.
Cumulative budget 31 preserves the exact live delay frontier owned by
`0x088043a4`; budget 32 reaches caller PC `0x0880465c` with restored `fp` and
the delay-adjusted stack. Live mutations of both `LW`s, the `JR`, and delay
word replay from their exact captured-fetch frontiers. The word at
`0x088043a8` is both this block's delay slot and the future normal
`test_jalr` entry; future registration must distinguish those frontiers within
one artifact span rather than create overlapping spans. A split budget at
cycle 31 currently resumes that word through the exact interpreter floor; no
compiled delay-entry route is claimed. The next caller/callee
continuation, remaining 159 instructions, later outputs, full transcript, and
M1 remain open.
Implementations 305 and 306 now compile that caller/callee continuation.
Implementation 305 admits the exact two-word JAL/NOP block
`[0x0880465c,0x08804664)`, proving the transfer emitter does not require a
synthetic linear body. Implementation 306 owns the normal
`[0x088043a8,0x088043d8)` entry through terminal JALR and its `ra=2` delay
overwrite. The artifact uses three sorted merged spans, so the same
`0x088043a8` word can remain implementation 304's internal JR delay while its
normal frontier selects 306; a split cycle-31 delay still rejects selection
as `DelayFrontierMismatch` and uses the interpreter floor. JALR reads its
source before staging the decoded destination link, including an `rs==rd`
emitter probe. Cumulative cycles 33, 34, 40, 41, 44, 45, and 46 match complete
CPU and canonical memory/cache state. Caller-delay, cached-LW, relocated
LUI/low-ADDIU, JALR, and delay mutations replay exactly. This brings coverage
to 46 of 191 instructions. The target continuation at `0x088043e4`, second
output boundary, remaining 145 instructions, full transcript, and M1 remain
open.
Implementation 307 now owns the exact eight-word continuation
`[0x088043e4,0x08804404)` through the second formatted-output JAL delay.
Cycles 47 through 54 pin the incoming `ra=2`, cached third-frame store,
relocated second-format address, cached reload, live JAL delay frontier, and
normal output target. The third-frame cached word changes to `2` while its
physical backing remains zero. An exact budget that merely lands at
`0x08808028` cannot mint service authority; a subsequent zero-retire
boundary observation is required. The second one-shot service emits exactly
`jalr: ra order: 00000002\n`, sets `v0=25`, and resumes at
`0x08804404` without retirement or cycle advance. Wrong service endpoints,
state drift, and live fingerprint rejection consume their observation
receipt. A cycle-53 split uses one interpreter-floor delay instruction with
the sealed boundary installed and stops at cycle 54 before service. The
manifest now has seven entries and four sorted, nonoverlapping spans; it does
not claim the skipped `[0x088043d8,0x088043e4)` bytes. Complete CPU and
memory/cache checkpoints plus mutations of all eight words match the
interpreter. This brings coverage to 54 of 191 instructions. The continuation
at `0x08804404`, seven later output calls, remaining 137 instructions, full
transcript, and M1 remain open.
Implementations 308 and 309 now compile the 15-instruction dynamic
continuation from that resume through the third formatted output.
Implementation 308 owns `[0x08804404,0x08804420)`, stores and reloads the
second service's `v0=25`, materializes `0x08804428`, and performs a non-`ra`
JALR whose decoded `v0` link is `0x08804420`. Implementation 309 owns the
normal target `[0x08804428,0x08804448)`; its leading canonical NOP retires
without synthetic GPR effects, then the block stores the non-`ra` link,
reloads it as `a1`, and reaches the formatter through a terminal JAL delay.
The unexecuted link path `[0x08804420,0x08804428)` remains outside compiled
ownership. Exact cycles 55 through 69 pin both cached stores, the JALR
source-before-destination ordering, both delay frontiers, relocated format,
and output arguments. A cycle-60 split floors only the JALR delay before
normal implementation-309 selection; a cycle-68 split floors only the output
delay with the sealed boundary installed. The third one-shot service requires
the two earlier services plus a fresh cycle-69 receipt, emits exactly
`jalr: non-ra: 08804420\n`, sets `v0=23`, and resumes at
`0x08804448` without retirement. Exact-budget, wrong-endpoint, state,
fingerprint, format, duplicate, stale-provenance, fabricated-delay, skipped
route, and all-15-word mutation probes reject or replay exactly. The manifest
now has nine entries over five sorted nonoverlapping spans. Coverage is
69 of 191 instructions; six later outputs, the continuation at
`0x08804448`, remaining 122 instructions, full transcript, and M1 remain
open.
Implementations 310 and 311 compile the next 15-instruction continuation
through the fourth formatted output. Implementation 310 owns
`[0x08804448,0x08804464)`: it stores and reloads the third service's
`v0=23`, materializes `0x0880446c`, and executes `jalr v0,t1`. Its ADDIU
delay first observes the decoded `v0=0x08804464` link and then overwrites it
with `1`, while `ra` remains `0x08804448`. The skipped link path
`[0x08804464,0x0880446c)` remains unowned. Implementation 311 owns
`[0x0880446c,0x0880448c)`, restores `ra`, stores/reloads the ordered result,
materializes format `0x0881bb64`, and reaches the formatter through its JAL
delay. Cycles 70 through 84 pin the link-before-delay ordering, both split
frontiers, cached `23` then `1` with physical backing still zero, and exact
output arguments. The fourth one-shot service requires all three earlier
services plus a fresh cycle-84 receipt, emits exactly
`jalr: non-ra order: 00000001\n`, sets `v0=29`, and resumes at
`0x0880448c` without retirement. Exact-budget, ordering, wrong-endpoint,
identity, fingerprint, format, duplicate, stale-provenance, fabricated-delay,
skipped-route, and all-15-word mutation probes are fail-closed. The manifest
now has eleven entries over six sorted nonoverlapping spans. Coverage is
84 of 191 instructions; five later outputs, the continuation at
`0x0880448c`, remaining 107 instructions, full transcript, and M1 remain
open.
Implementations 312 and 313 compile the next 15-instruction continuation
through the fifth formatted output. Implementation 312 owns
`[0x0880448c,0x088044a8)`, stores and reloads the fourth service's `v0=29`,
materializes `0x088044b4`, and executes the aliasing `jalr t0,t0`. Generated
code must capture the old `t0` target before replacing that same register
with link `0x088044a8`; reversing the order would enter the skipped
three-word link path and produce the wrong result. That
`[0x088044a8,0x088044b4)` path remains unowned. Implementation 313 owns
`[0x088044b4,0x088044d4)`, sets the correct result `2`, restores `ra`,
stores/reloads the result, materializes format `0x0881bb80`, and reaches the
formatter through an ADDU delay that restores `sp=fp`. Cycles 85 through 99
pin source-before-link alias ordering, both split frontiers, cached `29` then
`2` with physical backing zero, and the unchanged `v0=0x08820000` across the
output delay. The fifth one-shot service requires all four earlier services
plus a fresh cycle-99 receipt, pins the fifth format pointer and `a1=2`,
and emits exactly
`jalr: rs/rd match: 00000002\n`, sets `v0=28`, and resumes at
`0x088044d4` without retirement. All-word mutation, exact-budget, hole,
receipt-ordering, identity, fingerprint, format, duplicate, provenance,
fabricated-delay, direct-chain, and cache/backing probes are fail-closed.
The manifest now has thirteen entries over seven sorted nonoverlapping spans.
Coverage is 99 of 191 instructions; four later outputs, the continuation at
`0x088044d4`, remaining 92 instructions, full transcript, and M1 remain
open.
Implementations 314 through 317 compile the next 26 dynamic instructions
through the sixth formatted output. ID314 owns
`[0x088044d4,0x088044e8)` and returns through a `JR`; its delay word at
`0x088044e4` restores the caller frame. ID315 owns the two-word caller at
`[0x08804664,0x0880466c)`, which calls that same `0x088044e4` address as a
normal entry. ID316 therefore owns the overlapping
`[0x088044e4,0x08804510)` projection as well: the dispatcher must reject its
normal entry while the PC carries ID314's delay context, then admit it after
ID315's delay lands normally. Its terminal `BLTZAL` reads signed `t0=-1`,
writes link `0x08804510` unconditionally, selects taken target
`0x0880451c`, and lets the delay overwrite `ra=2`. The untaken path
`[0x08804510,0x0880451c)` remains unowned. ID317 owns
`[0x0880451c,0x0880453c)` through an output delay that leaves
`v0=0xffffffff`. A fresh cycle-125 receipt authorizes the sixth one-shot
service only after the prior five services; it pins the sixth format and
`a1=2`, emits exactly `bltzal: ra order: 00000002\n` (27 bytes), writes
`v0=27`, and resumes at `0x0880453c` without retirement. The manifest has
seventeen entries over eight spans. Shared-entry, taken/untaken BLTZAL,
all-word mutation, exact-budget, split-delay, cache/backing, receipt, and
direct-chain probes are fail-closed. Coverage is 125 of 191 instructions;
three later outputs and 66 instructions remain open.
Implementations 318 and 319 compile the next 14 instructions through the
seventh output. ID318 owns `[0x0880453c,0x08804554)` and ends in the first
compiled `BLTZALL`. A dedicated atomic runtime operation guards and decodes
that exact instruction, derives its source, target, and link, then either
commits the taken delay frontier or annuls the delay on the untaken route;
ordinary compiled begin continues rejecting every likely control. The real
`t0=-1` route writes link `0x08804554`, executes the delay that overwrites
`ra=2`, and lands at ID319. A synthetic nonnegative route proves the same
unconditional link while skipping the delay fetch and retirement. The
untaken `[0x08804554,0x08804560)` path stays unowned. ID319 owns
`[0x08804560,0x08804580)` through the seventh output delay. A fresh
cycle-139 receipt authorizes the seventh service only after the prior six
services; it pins format `0x0881bbb4` and `a1=2`, emits exactly
`bltzall: ra order: 00000002\n` (28 bytes), writes `v0=28`, and resumes at
`0x08804580` without retirement. The manifest has nineteen entries over nine
spans. Likely taken/annul, mutated-delay asymmetry, all-word mutation, hole,
exact-budget, receipt, cache/backing, and direct-chain probes are fail-closed.
Coverage is 139 of 191 instructions; two outputs and 52 instructions remain
open.
Implementations 320 through 323 compile the next 26 instructions through the
eighth output. ID320 returns through a `JR` whose delay at `0x08804590` is
later ID322's normal entry; ID321's caller lands there normally, so registry
selection distinguishes the two contexts. ID322 ends in non-likely `BGEZAL`:
generated code captures the old source, writes `ra=PC+8` unconditionally,
selects the target for signed nonnegative input, and always executes its
ADDIU delay. The real `t0=0` route is taken and the delay overwrites `ra=2`;
the untaken `[0x088045bc,0x088045c8)` path remains unowned. ID323 owns
`[0x088045c8,0x088045e8)` through the eighth output delay. A fresh cycle-165
receipt, after the prior seven services, pins format `0x0881bbd0`,
`v0=0xffffffff`, `a1=2`, and `ra=0x088045e8`; it emits exactly
`bgezal: ra order: 00000002\n` (27 bytes), writes `v0=27`, and resumes at
`0x088045e8` without retirement. The manifest has twenty-three entries over
ten spans. Shared-entry, signed/alias, all-word mutation, exact-budget,
receipt, cache/backing, provenance, and direct-chain probes are fail-closed.
Coverage is 165 of 191 instructions; one output and 26 instructions remain
open.
Implementations 324 through 327 close the remaining dynamic route. ID324 owns
`[0x088045e8,0x08804600)` and terminates in taken `BGEZALL`; its exact-opcode
atomic runtime operation reads the signed source before the unconditional
`ra=PC+8` link, then either exposes the taken delay or atomically annuls it.
The real `t0=0` route executes the delay and overwrites `ra=2`; a synthetic
`rs==ra` negative route proves source-before-link selection and annul without a
delay fetch. The three-word untaken `[0x08804600,0x0880460c)` path remains
unowned. ID325 owns `[0x0880460c,0x0880462c)` through the ninth output delay.
A fresh cycle-179 receipt, after all eight prior services, pins
`v0=0x08820000`, format `0x0881bbe8`, `a1=2`, and `ra=0x0880462c`; it emits
exactly `bgezall: ra order: 00000002\n` (28 bytes), writes `v0=28`, and
resumes without retirement. ID326 returns through a delay at `0x0880463c`
that was also the initial ID301 entry, and ID327 owns the final main epilogue
through its `JR` delay. At cycle 191 the CPU reaches the aligned
`0x0badf00c` sentinel with `v0=0`, restored `sp`, and restored sentinel `ra`.
The manifest has twenty-seven entries over ten coalesced spans. All 26 final
live words, likely-link alias/annul behavior, holes, exact budgets, receipts,
provenance, fabricated delay state, direct invocation, and the complete
interpreter/compiled route are fail-closed. Dynamic `cpu_branch` coverage is
191 of 191 instructions with all nine output calls closed.

External donor intake is governed by `docs/UPSTREAM_ADOPTION.md`. The
`sp00nznet/psprecomp` review is pinned there; no donor source code is currently
incorporated. Diagnostics, vectors, and host-only ideas may accelerate later
work only through a documented, license-aware, adversarial admission record.
Guest-visible HLE cannot compromise the LLE-first floor.

The next burndown is breadth, not another hand-written fixture tail. Preserve
this complete route as the rejection oracle while generalizing its
load/store/control lowering across the M0 CPU-class corpus, closing the
remaining CPU/COP/profile and scheduler-boundary gaps, and freezing the
production memory ABI from P0 evidence. M1 then requires the same corpus
through generated code with the full four-gate cosim campaign. KIRK/bootstrap,
the real kernel chain, and VSH/XMB remain later M1.5/M2/M4e gates; none may be
short-circuited with donor HLE.
A separate deterministic topology census now prevents mnemonic incidence from
being mistaken for block coverage. Over the same 352,896 raw `.text` words,
the proposed body/terminal/safe-delay grammar admits 74,546 syntactic
candidate spans totaling 243,139 words (68.8982%). It consumes every rejected
or out-of-scope control together with its architectural delay, suppressing
20,246 body-like delay words that a naive scan would restart from. The earlier
158,693 load/store/control incidence is therefore prioritization data only.
These candidates still lack authoritative relocated targets, entries, and
reachability; none is registered as compiled code from this scan.
As the first breadth prerequisite, ordinary transfer-block `LW` and `SW`
lowering now makes one exact runtime call per instruction. The runtime guards
the live word and derives both register indices, signed displacement,
effective address, value, and fixed width internally; generated transfer-block
C no longer supplies memory operands. An exact-helper call on another
ordinarily admitted opcode quiesces, while attested pre-memory misalignment
and live fetch/content/gate failures retain only the existing captured-fetch
replay authority. The framebuffer and fixed
store-burst checkpoints retain their older narrow staged ABI and are not
silently counted as generalized memory lowering.
The matching exact non-likely control ABI now owns `J`, `JAL`, `JR`, `JALR`,
`BEQ`, and `BNE`, deriving comparisons, targets, fallthrough, and links from
the guarded live word and runtime state. A separate exact likely-branch ABI
owns only `BEQL` and `BNEL`: taken execution exposes the architectural delay
frontier, while not-taken execution atomically annuls the delay without
fetching it. `emit_main_block_c` fully validates one to 128 words before
producing source and admits a nonempty linear body, or an optional body
followed by one admitted terminal control and a safe NOP/`ADDIU`/`ADDU` delay.
Generated C passes no memory or control operands and conditionally executes a
likely delay only from the runtime decision. A compiled mixed body exercises
every linear class plus taken `BEQ` against the interpreter, and its
seven-retire split preserves the exact control-to-delay frontier for
interpreter resumption. Direct generated-C probes cover both outcomes of
`BEQL`/`BNEL`, a missing annulled delay, a one-budget taken frontier, and a
mutated taken delay. A generated manifest
binds implementation ID 901 to that exact descriptor, and the production
registry/outer dispatcher select and execute it once with the same complete
result. This is still one explicit synthetic registration, not discovery,
relocated-target registration, or reachable corpus coverage.
The first D6 discovery boundary now preserves each loaded `PT_LOAD`'s file
extent, flags, and original program-header index after relocation and memory
attachment. An evidence-only PRX catalog admits only the non-sentinel module
entry and export-function addresses, merging equal PCs while retaining sorted
deep-copied origins and explicit core/profile identity. Misalignment,
non-executable or BSS-only roots, wrapping/overlapping segments, and export
cardinality failures reject atomically. Original program-header indices are
required and globally unique across every loaded segment, including
zero-length segments. It performs no decoding, CFG walk, inference, emission,
or registry mutation.
One bounded offline consumer now re-catalogs that evidence and plans the
shortest supported Main block ending in a terminal plus safe delay, up to 128
words. It shares the exact `emit_main_block_c` validation path, binds the
selected entry back to its executable segment metadata, rejects fabricated or
stale root metadata, and never reads attached live memory. A shared streaming
`relocated-image-v1` canonicalizer binds the whole offline relocated segment
image, including BSS: a blank caller digest is filled, while a stale nonempty
digest rejects before exposing a request. Segmentless, overlapping, wrapping,
duplicate-base, and attached representations reject; zero-length segments
retain an explicit canonical record. Synthetic eight-word and real
`cpu_branch.prx` ELF module-entry nine-word requests emit byte-identically to
direct requests. The separate corpus harness `test_main` at `0x0880463c` is
not entry-catalog authority.
Reversible `prx-module-v1`, `prx-ptload-v1`, and `prx-root-v1` encodings now
bind the remaining catalog-derived request identity: arbitrary name bytes,
full segment evidence, PC/core/profile, and every sorted merged origin.
Blank derived fields fill, exact values pass, and stale module/segment/edge
values reject atomically. Symbol naming remains build policy, while the last
executable writer and instruction-visibility epoch remain required external
attestations because offline bytes cannot establish them.
The same shared validation now exposes exact terminal evidence and classifies
one unconsumed outgoing frontier. Static jump/call/branch targets and link
continuations are queued only with complete executable file-backed segment
evidence; equal PCs merge deterministic edge origins, while BSS, RW,
outside-image, and register-indirect targets remain explicit unresolved
evidence. The real module-entry `BEQ` produces exact queue candidates
`0x088040d0` and `0x088040f0`. Recursive successor planning, indirect-target
resolution, aliases, attached/runtime-visible capture, registration, and
reachable coverage remain open.
One fail-closed consumer can now revalidate the complete parent and consume
exactly one structural static candidate. It derives a bounded
`prx-child-v2` identity that includes a domain-separated SHA-256 reference to
the canonical parent edge plus the segment,
deduplicates self-loops, stops parent-overlapping
entries/spans for future block splitting, and returns the child's frontier
without consuming it. The real `0x088040d0` fallthrough plans as an exact
`JAL` child. The `0x088040f0` taken route now plans its exact four-word `BEQL`
child and returns, without consuming, the likely-taken `0x08804104` and
annul-fallthrough `0x08804100` candidates. Other likely controls, multi-child
worklists, recursive walking, block splitting, indirect resolution, aliases,
attached/runtime-visible capture, registration, and reachable coverage remain
open beyond the exact cohort below.
One further bounded consumer now handles that exact two-candidate frontier
under the D6 overlapping-alias rule. Natural planning yields host
`[0x08804100,0x08804114)` and the exact interior suffix
`[0x08804104,0x08804114)` with one shared `BEQL` terminal and outgoing
frontier. It returns one `prx-alias-group-v2` owning request and two
`prx-alias-entry-v2` wrapper identities; the interior address never becomes a
hard cap, split, or independent owner. The public one-child seam now detects
this geometry in either request direction and returns `RequiresAliasGroup`;
the same grouped rule is available for direct root frontiers as well as
root-to-child frontiers. Canonical `LUI` is now a safe general delay form, so
the next natural blocks at `0x08804114` and `0x08804118` both pass through
`BEQ 0x08804120` plus delay `LUI 0x08804124` and expose `0x08804128` and
`0x08804130`. A bounded nested-group consumer revalidates the complete
root-to-child-to-group chain, rejects either independent one-child ownership
attempt, and owns those two entries as another exact suffix-sharing host.
Its outgoing `0x08804128`/`0x08804130` frontier remains unconsumed.
A replayable graph-wide authority now supersedes further depth-specific
consumers. Each append revalidates the root and every topologically earlier
child/group while rebuilding global spans, symbols, and pending candidates.
It consumes `0x08804128`/`0x08804130` as the next exact suffix group
`[0x08804128,0x08804140)`, including a guarded generated-C/interpreter
differential for `SLL a3,v0,10`, and reaches the
`0x08804140`/`0x0880416c` frontier. The `0x08804140` call host owns
`[0x08804140,0x08804154)`; the `0x0880416c` sibling's jump to interior
`0x08804144` is rejected by ordinary append in either order rather than
minted as a second owner. The host-first atomic transaction now appends that
sibling and consumes its edge as a word-offset-one
`prx-existing-alias-v2` wrapper without changing or re-owning the host bytes.
The graph has since advanced to 146 nodes with four stable-ID backward owner
expansions, explicit self/prefix/cross-owner aliases, and 29 exact-entry
convergences that consume duplicate source edges without minting owners. The
bounded v2 edge references eliminate the exponential ancestry growth exposed
by this walk; the real `0x0880be84` and `0x0880bcc0` overlap edges are now
declared wrappers rather than duplicate owners. The
expanded bounded emitter surface covers the newly encountered integer,
byte/halfword memory, signed-branch, and likely/non-likely memory-delay forms
through compiled-C/interpreter differentials. The retained frontier reaches
the nested formatting, mask/report worker, initialization, and output-loop
dispatch paths through `0x0880bda4`, entirely from offline PRX evidence.
The graph now deterministically becomes 147 compiled owner artifacts with
canonical wrappers and globally sequential nonzero implementation IDs.
Every artifact emits one shared C body, exact entry descriptors, and wrapper
functions; the complete graph also emits one data-only manifest and
integer-only invocation switch byte-identically on repeat. Generated C11
host/suffix/terminal differentials and adversarial owner/ID/offset/symbol/
successor mutations gate that seam. JR/JALR exits now conservatively enumerate
only already compiled same-generation entries; exact post-delay frontier
matching selects the live register target and unknown targets miss without
mutation. Recursive worklist completion, discovery of unknown indirect
targets, and reachable compiled execution remain open. A
replayed successor-plan pass now
partitions every consumed static edge and resolves its final shared target
identity/offset, including owner expansions and aliases. The runtime seals
those source/target implementation pairs, now imported from a versioned
generated successor manifest, to one immutable registry and the
outer dispatcher performs provenance-only handoff after quiescent block
completion; exact two-block compiled redispatch and unchanged missing-binding
fallback are covered. No new physical-PSP observation is required for this
tranche.
A replayed one-action worklist driver now selects the lowest pending
source/PC and atomically handles exact-entry convergence, ordinary children,
complete two-entry suffix groups, existing/incoming aliases, backward owner
expansion, and borrowed delay words when their full evidence is present. It
never guesses at unsupported grammar or ownership. The former source-118
boundary at `0x08807f54` now appends the prospective owner and captures every
pending interior entry in the same transaction. A bounded progressive driver
retains the ordered action trace and returns an exactly resumable graph; direct
eight-action execution and two four-action runs emit byte-identical compiled
programs while advancing the retained graph from 147 to 155 nodes.
Traversal is now efficient: the one-action ladder is factored into `apply_*`
transaction functions that mutate a live `GraphReplayState` in place, and
`run_rooted_discovery_worklist` replays the supplied graph exactly once at
entry (preserving its fail-closed authoritative-root/tamper check) instead of
re-replaying the whole graph before every action, iterating the same shared
helpers replay itself uses. A committed 96-action test proves this
incremental path byte-identical, action-trace-identical, and repeat/resume
deterministic against the pre-existing one-action-at-a-time driver threaded by
hand. A temporary deep probe from the 146-node checkpoint measured the result:
2,109 incremental actions (146 to 1,634 nodes) completed in 16.3 seconds versus
roughly 2,800 seconds for the prior full-replay-per-action driver to merely
reach 2,000 nodes on the same fixture. The next action is now replayably
probed at source node 1591, candidate `0x088079e8`: its two-entry suffix group
derives and atomically stores the complete existing-owner/incoming-alias
bindings before adding the group. Replay recomputes those bindings from the
loaded PRX and rejects missing or mutated stored evidence without graph
output. The probe covers the one-action reference, repeat, and split-resume
equivalence across this boundary. Exact `LWL`, `LWR`, `SWL`, and `SWR`
lowering then carried the general Main block parser across the whole unaligned
word-copy idiom at `0x08807e6c`..`0x08807e7c`, so the terminal-bounded
candidate window at `0x08807e5c` is accepted rather than refused. `SWL`/`SWR`
were not reachable by reusing the existing store path: `psprecomp_compiled_store`
admits only naturally aligned 1-, 2-, and 4-byte stores and otherwise raises
the architectural misaligned-store address error, which `SWL`/`SWR` must not
take, so they stage under a second internal exact-partial store contract that
admits the 3-byte width and imposes no natural alignment. Both contracts share
one staging body; the aligned-scalar contract is unchanged.

With that idiom admitted, the rooted worklist reaches **executed static
completion**: every frontier candidate on every node is consumed. Continued
from the `deep_group_incremental` checkpoint it reports `Complete` after 840
actions at 2,187 graph nodes; run in one pass from the committed 146-node
`graph_deep_converged` checkpoint it reports `Complete` after 2,949 actions at
the same 2,187 nodes, both strictly inside their budgets. The committed
regression asserts those two paths are the same closure: the single run's
action trace is exactly the concatenation of the 2,108-action prefix, the one
incremental action, and the 840 continued actions, and both emit byte-identical
C. It separately pins the bounded six-action crossing as repeat- and
split/resume-deterministic. The complete graph also plans and emits a compiled
program successfully.

`catalog_prx_entries` yields exactly one root for that image, the module entry
`0x088040ac`, and the regression pins that count, so the closure covers every
root the catalog yields for `cpu_branch.prx`. It is measured by execution, and
it is still not whole-firmware discovery closure and not a milestone gate.

Admitting `INS` alongside the already-supported `EXT` closed one non-COP0
obstruction the firmware sweep found, moving completed roots from 48 to 49.
Closing the sweep's root accounting then exposed a population it had been
discarding: of 169 roots, 49 complete, 44 do not plan, 68 stop at `CFC0 $13`,
and **8 stop elsewhere — 7 at `SYNC` and 1 at `MFC0` from COP0 register 22**.
A corpus-wide root-plan census then reprioritised the whole tranche. Across
all 286 loadable Flash0 modules there are 12,951 catalog roots, of which
12,505 root blocks plan successfully (96.6%). Of the 446 that do not, the
COP1 family is the largest group by far, against `CFC0`'s 46, so the next
largest lever is floating point, not COP0. That census is now the retained
`psprecomp-root-plan-census` tool and attributes each blocked root to the
**ISA row** that blocked it rather than to a major opcode. Re-measuring at
that resolution corrected the earlier figure: the `COP1` op-`0x11` bucket of
159 decomposes into 153 executable rows plus 6 that are decoder-recognition
only, so the family is **352 admissible roots, not 358**. It likewise split
the earlier `MFC0` bucket of 6 into 4 admissible executable rows and 2
genuinely hardware-queued ones, and closed a two-root accounting gap the
first census had left unlisted.
Exact Main `LWC1` and `SWC1` are now admitted, which covers 199 of those
roots — the single largest group. Contrary to the earlier note this needed
**no ABI extension**: every executable COP1 row is register transport,
control, or a branch, so the runtime derives all operands from the live word
and no FPR value crosses the compiled boundary. The rows that would have
needed value transport are exactly the recognition-only arithmetic rows,
which are not admissible at all. `Status.CU1` is checked before any address
or transfer effect, and a disabled COP1 returns a distinct terminal
coprocessor-unusable exit rather than entering a guest exception the compiled
tier does not own.
The COP1 transport rows — `MFC1`, `MTC1`, `MOV.S`, the pinned `CFC1` control
reads, and `CTC1` to FCR0 — are now admitted as well, as one guarded transport
operation, confirming that prediction: still no ABI extension.
Re-measuring the corpus after both tranches corrected what the 352 figure
meant. Blocked roots fall **446 to 190** and planned roots rise 12,505 to
12,761, a gain of **256**, not 352. The census attributes each root to its
*first* blocking row only, so 352 counted roots whose first blocker was an
admissible COP1 row, not roots that a COP1 admission would fully unblock. The
96-root remainder advanced past its transport or memory blocker and stopped at
a *later* recognition-only single-precision row: `CLT.S` 27, `CVT.S.W` 21,
`MUL.S` 20, `CLE.S` 12, `C.EQ.S` 6, `ADD.S` 4, `DIV.S` 4, `SUB.S` 4, and
`NEG.S` 2, which is exactly the 96 by which those buckets grew. Accounting is
complete with zero unattributed roots at both measurements.
The consequence is a reprioritisation. The largest remaining blocked group is
now that recognition-only single-precision arithmetic family at 100 roots, and
it is **not** admissible — it has no measured semantics, so admitting it would
invent behavior, and it needs a specification or an oracle rather than an
emitter change.
`ABS.S`/`NEG.S` are subsequently promoted to executable ISA readiness and
interpreter semantics (`cop1_sign_v1`, pure sign-bit bit-ops; NaN operands
fail closed per `HW-FPU-002`), but this is an interpreter-only slice: the C
emitter's block grammar admits no scalar-arithmetic row, so the two `NEG.S`
first-blocker roots identified above stay blocked. Re-measuring after the
promotion confirms exactly that: total/planned/blocked/unattributed hold at
12,951/12,783/168/0, and the root-plan census's per-mnemonic breakdown now
reports those 2 roots under readiness `executable` (mnemonic `negs`) instead
of `recognized-unimplemented` — a reattribution of the same still-blocked
roots to their new ISA readiness label, not new unblocking. `ABS.S` contributes
no first-blocker roots in this corpus, so its 15 corpus words do not appear in
the blocked breakdown at all. Emitter admission of the sign-bit family (or the
rest of scalar arithmetic) remains future work.
The 16 `C.cond.S` compares (functions `0x30`-`0x3F`) are the second promoted
scalar-COP1 slice, `cop1_compare_v1`: they write only `FCC0` (`fcr31` bit 23)
from a predicate table transcribed row-for-row against
`pspautotests/tests/cpu/fpu/fpu.expected`'s `testCompare` matrix, and unlike
`ABS.S`/`NEG.S` take no NaN gate at all — NaN operands are corpus-represented
for compares. This is again interpreter-only: the C emitter's block grammar
admits no scalar-COP1-compare row, so the `CLT.S` 27, `CLE.S` 12, and
`C.EQ.S` 6 first-blocker roots identified above stay blocked exactly as
before. Re-measuring after the promotion confirms total/planned/blocked/
unattributed hold at 12,951/12,783/168/0, and the root-plan census's
per-mnemonic breakdown now reports those 45 roots under readiness
`executable` (mnemonics `clts`, `cles`, `ceqs`) instead of
`recognized-unimplemented` — the same reattribution pattern `NEG.S` showed,
not new unblocking. Firmware word census moves from
executable 6,957,164 to 6,959,975 and recognized_unimplemented 143,249 to
140,438 (+/-2,811 = ceqs 629 + cults 2 + cngls 1 + clts 1,618 + cles 561);
metadata_only and unknown are unchanged. Emitter admission of the compare
family (or the rest of scalar arithmetic) remains future work.
`TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S`/`CVT.W.S`/`CVT.S.W` are the third promoted
scalar-COP1 slice, `cop1_convert_v1`: bit-exact W.S/S.W conversion between a
raw single-precision word and a raw signed-32-bit integer word, with the
saturation/rounding table for the four W.S rows transcribed row-for-row from
`fpu.expected`'s `testConvert` corpus (28 values) and `CVT.W.S` alone reading
its rounding mode from `fcr31` bits 1..0 (verified against `fpu.c`'s
`cvtws()`, which writes its `rm` argument straight into those bits via
`ctc1`); `CVT.S.W` is spec transcription from the MIPS IV `CVT.fmt`
description, not a corpus measurement. This is again interpreter-only: the C
emitter's block grammar admits no scalar-COP1-convert row, so the `CVT.S.W`
21 first-blocker roots identified above stay blocked exactly as before,
reattributed from `recognized-unimplemented` to `executable`;
`TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S` contribute no first-blocker roots in this
corpus (like `ABS.S`), so their words do not appear in the blocked breakdown
at all. Re-measuring after the promotion confirms
total/planned/blocked/unattributed hold at 12,951/12,783/168/0. Firmware
word census moves from executable 6,959,975 to 6,965,337 and
recognized_unimplemented 140,438 to 135,076 (+5,362 = truncws 1,728 + ceilws
3 + floorws 10 + cvtws 0 + cvtsw 3,621); metadata_only and unknown are
unchanged. 14-PRX corpus: executable +46 (truncws 15 + ceilws 1 + floorws 1
+ cvtws 1 + cvtsw 28). Emitter admission of the convert family (or the rest
of scalar arithmetic) remains future work.
`ADD.S`/`SUB.S`/`MUL.S`/`DIV.S`/`SQRT.S` (functions `0x00`-`0x04`) are the
fourth and final promoted scalar-COP1 slice, `cop1_arith_v1`, closing the
scalar-arithmetic plan: every scalar COP1 row except `CTC1`-to-FCR31 is now
executable. Each op is bit-exact IEEE-754 single arithmetic
(`runtime/src/cpu/fpu_math.hpp`'s `add_s`/`sub_s`/`mul_s`/`div_s`/`sqrt_s`),
transcribed against `fpu.expected`'s full `add.s`/`sub.s`/`mul.s`/`div.s`/
`sqrt.s` cross-product (1,626 rows including the rounding-mode and
flush-to-zero sections) via an offline standalone harness before any
production wiring, 0 mismatches. Every corpus-unrepresented operand class
(NaN for all five; both-infinite for add/sub; `0*inf` for mul; divisor-zero
or `inf/inf` for div; non-positive for sqrt) fails closed exactly like the
prior three slices, plus a new fail-closed class for an overflowing result
exponent (`HW-FPU-003`) since the corpus's largest operand magnitude never
drives one. This is again interpreter-only: the C emitter's block grammar
admits no scalar-COP1-arithmetic row, so the `MUL.S` 20, `ADD.S` 4, `DIV.S` 4,
and `SUB.S` 4 first-blocker roots identified above (32 roots total) stay
blocked exactly as before, reattributed from `recognized-unimplemented` to
`executable`; `SQRT.S` contributes no first-blocker roots in this corpus
(like `ABS.S`/`TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S`), so its words do not appear
in the blocked breakdown at all. Re-measuring after the promotion confirms
total/planned/blocked/unattributed hold at 12,951/12,783/168/0. Firmware word
census moves from executable 6,965,337 to 6,983,559 and
recognized_unimplemented 135,076 to 116,854 (+18,222 = adds 6,090 + subs
3,045 + muls 7,807 + divs 1,260 + sqrts 20); metadata_only and unknown are
unchanged. 14-PRX corpus: executable +203 (adds 49 + subs 56 + muls 80 +
divs 16 + sqrts 2). Emitter admission of the arithmetic family — the last
remaining scalar COP1 gap — remains future work.
`CTC1`-to-FCR31 (`cop1_control_v1`) is a fifth scalar-COP1 slice and a
PARTIAL admission: the corpus-proven write mask (`fcr.expected`'s
`updatefcr31` sequence; RM `1..0`, flags `6..2`, enables `11..7`, cause
`16..12`, `FCC0` bit `23`, `FS` bit `24` all propagate exactly as written,
every other bit reads back as zero) always executes as a full-register
overwrite, but a write that would leave any exception-enable bit (`11..7`)
nonzero fails closed with `UnimplementedInstruction` instead, because no
`fcr.c` row ever arms an enable and then triggers the corresponding
floating-point exception — the write-before-floating-point-exception path
stays corpus-unrepresented (`HW-FPU-001`). This is again interpreter-only:
the emitter's `cop1_transport_row()` membership list still omits
`CTC1`-to-FCR31 (only the pinned `CFC1` reads and `CTC1`-to-FCR0 are listed),
so the two `CTC1`-to-FCR31 first-blocker roots identified earlier stay
blocked, reattributed from `recognized-unimplemented` to `executable`.
Re-measuring after the promotion confirms total/planned/blocked/unattributed
hold at 12,951/12,783/168/0. Firmware word census moves from executable
6,983,559 to 6,983,574 and recognized_unimplemented 116,854 to 116,839
(+/-15, the firmware's full `ctc1_fcr31` word count). The later `CACHE`
ordering-floor reattribution adds 16,639 executable-ready but still
zero-retirement words, yielding the current firmware census 7,000,213
executable, zero metadata_only, 116,839 recognized_unimplemented, and
unchanged unknown. 14-PRX corpus: `ctc1_fcr31`'s 5 words were already
counted as executable-family COP1-control words before this slice (the
14-PRX census pins `cfc1_fcr0`/`cfc1_fcr25`-`28`/`cfc1_fcr31`/`ctc1_fcr0`/
`ctc1_fcr31` together), so the corpus's readiness totals move only insofar
as `ctc1_fcr31` itself reattributes from `recognized_unimplemented` to
`executable` (580 to 575 recognized-unimplemented, 352316 to 352321
executable, total unchanged at 352896). Emitter admission of CTC1-to-FCR31
and the rest of scalar COP1 remains future work; the write-before-
floating-point-exception path (an enabled exception actually firing) remains
a separate, still-open gap under `HW-FPU-001`.
`SYNC` is then admitted as a third terminal class, the barrier terminal, on an
explicit decision to state the stop in the grammar rather than let it happen
implicitly. Its barrier revokes the block's own dispatch authority, so its
guarded operation is the block epilogue: it retires inline and closes the block
itself, because both the ordinary block exit and the shared commit path
revalidate the authority the barrier surrendered. The barrier fires before
retirement so a rejected barrier retires nothing, matching the interpreter.
Blocked roots fall **190 to 175** and planned roots rise to 12,776 — 98.6 %.
`SYNC` falls from 16 roots to 1; the survivor is a `SYNC` in a branch delay slot,
refused deliberately because a barrier that revokes authority while a transfer is
still pending is an unspecified contract. Within `threadman.prx` the seven roots
that previously stopped at `SYNC` now complete, moving completed roots 49 to 56
and leaving a residual of one, the hardware-queued `MFC0` rd=22.
Admitting it also exposed that the block grammar is not the only gate. The
grammar accepted `SYNC` at once and the emission tests proved it, yet every root
stayed blocked: the rooted planner asks for terminal transfer evidence through
`plan_main_block_prefix`, a switch `emit_main_block_c` never exercises, and
`SYNC` fell through it to a default rejection. The count moved only once the
barrier terminal had evidence and a `BarrierFallthrough` discovery edge. The
corpus census found what a green emission test could not.
A final scalar tranche then admits `ROTR` and `WSBW` as inline arithmetic and
the five executable COP0 control reads — `MFC0` from Status, Cause, EPC, EBase,
and ErrorEPC — as one guarded operation. `Status.CU0` gates User execution only,
so privilege is decided before the bit is consulted; a refused read takes the
same terminal coprocessor-unusable exit with detail 0. The `MTC0` writes to EPC
and ErrorEPC are executable but deliberately excluded: staging a COP0 write to
retire atomically needs a pending-COP0 path that does not exist, which is new
machinery rather than a transcription.
Blocked roots fall **175 to 170** — 12,781 planned, 98.7 %. The tranche cleared
eight roots across four rows and revealed three blockers hidden behind them: one
more `CACHE`, one `CTC0`, and one `MTC0` Status. Both new rows are COP0 writes
and stay fail-closed, which is the first-blocker caveat reproducing in the small.
Trapping `ADD` and `SUB` then close the arithmetic question, taking blocked roots
**170 to 168** at 12,783 planned. They are admitted as a guarded operation that
declines on signed overflow rather than entering the guest exception: the
captured fetch is retained and the dispatcher replays the instruction through the
interpreter, so architectural entry stays in one place instead of being
transcribed into the compiled tier a second time. Its attestation clause
re-derives the overflow from the live word and register file rather than trusting
the exit record, and a refused replay escalates to a protocol violation because
the outstanding capture leaves the runtime non-quiescent. Mutation testing shows
that re-derivation is defence in depth rather than the sole barrier: with the
attested-reason check present, no externally reachable input rejects on it alone.
The executable remainder is 9 roots and none is a plain admission. `BREAK` 6 is
`BREAK` in a **branch delay slot**, where the grammar refuses any non-linear
control instruction; the runtime already sets `EPC` to the owning branch and
`Cause.BD`, so this is a block-shape decision rather than missing machinery.
The 2 roots previously filed under `SLL` were a
**census misattribution**: window exhaustion rejects with a literal zero word,
which decodes to the canonical all-zero `SLL`, so a window-length problem was
being reported as an instruction problem. They are now bucketed as
`<window-exhausted>`. One is a real complete function in `lowio.prx` whose
terminal sits 9 words past the 128-word window — and raising the window alone
would not help, because the emitter independently bounds a block at 128
instructions, so the block bound is the lever. The other is ~17,000 zero words,
a placeholder body no window size fixes. `SYNC` 1 is the delay-slot case refused
by design. Behind them sit `CFC0` 46 and `CACHE` 7, hardware-queued.
The scalar-COP1 compiled-lowering tranche then admits every executable
scalar-COP1 family into the general Main block grammar: `ABS.S`/`NEG.S`, all
sixteen `C.cond.S` predicates, `TRUNC.W.S`/`CEIL.W.S`/`FLOOR.W.S`/`CVT.W.S`/
`CVT.S.W`, `ADD.S`/`SUB.S`/`MUL.S`/`DIV.S`/`SQRT.S`, and `CTC1`-to-FCR31. The
emitter's single membership predicate (body admission, delay admission, and
emission alike) and the guarded transport operation's admitted list moved in
lockstep; every operand derives from the validated live word and `CpuState`, so
— exactly like the transports — no ABI extension was needed and no FPR or FCR
value crosses the compiled boundary. Scalar results call the interpreter's own
measured `fpu_math.hpp` helpers with the transcribed rounding/saturation tables.
Corpus-unrepresented operand classes decline instead of retiring — NaN unary
operands (`HW-FPU-002`), the per-op arithmetic gates (`HW-FPU-002`), an
overflow-producing result value (`HW-FPU-003`), and an enable-arming
`CTC1`-to-FCR31 write (`HW-FPU-001`) — retaining the captured fetch for
equal-word interpreter replay, the same decline contract as trapping `ADD`/
`SUB`. Blocked roots fall **168 to 115** — 12,836 planned, zero unattributed at
both measurements. Every previously attributed scalar-COP1 first-blocker group
cleared; 53 roots advanced past their floating-point blocker to the next gate.
The re-measured attribution is `cfc0` 46, `bc1t` 27, `bc1f` 18, `cache` 7,
delay-slot `break` 6, `bc1fl` 4, `<window-exhausted>` 2, and one each of an
undecoded lowio word (`0x4003b000`), `ctc0`, `mfc0_count`, `mtc0_status`, and
delay-slot `sync`. The dominant remaining actionable class is therefore the
executable `BC1F/T/FL/TL` branch family at 49 roots — branches need the
terminal/delay and likely-annul lowering rather than this transport shape;
`cfc0`/`cache` stay hardware-queued under `HW-COP0CTL-001`/`HW-CACHE-001`.
The COP1-branch terminal tranche then admits all four executable `BC1` forms:
`BC1F`/`BC1T` lower through the guarded non-likely control operation and
`BC1FL`/`BC1TL` through the guarded likely-branch operation with the atomic
taken/annul delay contract of `BEQL`/`BNEL`. Both derive the FCC0 condition
(tf polarity) and signed target from the live word, and `Status.CU1` gates
them before any condition read or control effect, declining to the terminal
coprocessor-unusable exit so guest exception entry stays in the interpreter.
Discovery classifies their static successors like the integer branches, with
likely-specific annul-fallthrough provenance. Blocked roots fall **115 to 66**
— 12,885 planned, zero unattributed at both measurements — with all 49
BC1-attributed roots clearing and no new first-blocker class exposed: the
remainder is hardware-queued (`cfc0` 46, `cache` 7, `ctc0` 1, `mfc0_count` 1,
`mtc0_status` 1), block-shape/window decisions parked in section 8 (delay-slot
`break` 6, delay-slot `sync` 1, `<window-exhausted>` 2), and one undecoded
lowio word (`0x4003b000`). No plain instruction-lowering admission remains on
this frontier.
The COP0 control-bank tranche then admits the two software-pinned rows:
CFC0/CTC0 execute for control index 13 only -- uOFW's COP0_CTRL_IS_INTERRUPT,
which firmware maintains itself as an interrupt-context counter, proving a
plain read/write latch with no hardware side effects for that index while the
other 31 indices fail closed at execution and stay grammar-rejected so census
attribution keeps pointing at HW-COP0CTL-001 -- and a new exact MFC0-from-
register-22 row returns CPU ID (0 = Main, 1 = ME) per uOFW's COP0_STATE_CPUID,
corroborated by pspsdk's `0x4000B000` plain-module check. CTC0 writes stage
like HI/LO for all-or-nothing retirement; both directions lower through one
guarded control-bank call behind the CU0 User gate; threadman.prx plans 169/
169 roots with 104 full closures. Blocked roots fall **66 to 20** -- planned
12,931, zero unattributed at both measurements. The remainder is exactly the
non-lowering population: hardware-gated rows (`cache` 7 under HW-CACHE-001,
non-13 `cfc0`/`ctc0` indices 2 and `mtc0_status`/`mfc0_count` 2 under
HW-COP0CTL-001/HW-CP0-001/HW-TIME-001) and the parked section-8 block-shape
decisions (delay-slot `break` 6, delay-slot `sync` 1, `<window-exhausted>` 2).
The two parked section-8 decisions are then resolved. SYSCALL/BREAK become
legal branch delay slots -- the exception enters with EPC at the owning branch
and Cause.BD set, which the interpreter and the dedicated exception operation
already derive from the live frontier, so only the grammar shape was missing;
under a likely branch the exception stays inside the taken-delay guard, and
SYNC remains refused as a delay by design because a barrier revoking dispatch
authority mid-transfer is an unspecified contract. The general Main block
bound moves from 128 to 256 instructions across all seven literal copies
(emitter constant and message, prefix-planner growth cap and needs-more-words
arithmetic, rooted planner root and child windows, Python census constant),
with the emitter and planner bounds moving together as the recorded decision
requires. threadman closures rise 105 to 105+; blocked roots fall **14 to 13**
-- planned 12,938, zero unattributed -- clearing exactly the one real root the
earlier measurement predicted (its terminal sits nine words past 128); the
surviving `<window-exhausted>` entry is the ~17k-zero-word placeholder body no
bound reaches. Every remaining blocked root is now hardware-gated or refused
by recorded design: the census frontier holds no further instruction-lowering
or block-shape admission.
Within `threadman.prx` specifically, `SYNC` was the largest remaining actionable
group and was a compiled-ABI question rather than a hardware one: executable in
the interpreter, but rejected by the generic compiled begin/retire ABI because a
zero-stype `SYNC` revokes compiled dispatch authority before linear retirement.
The dedicated barrier operation described above resolves it; the generic ABI
still rejects `SYNC`, which is now the point rather than a limitation, since only
the barrier-aware epilogue may retire one. Real firmware is a separate, now-measured frontier. Loaded through the
loadcore REL2 dialect at the `0x88000000` kernel base, `threadman.prx`
catalogs 169 roots; from its first root the worklist advances 4 actions to 4
nodes and stops with `RequiresPolicy` at `0x880011ec` word `0x40456800`. That
word is `CFC0` (COP0, `rs == 2`, `rt = 5`, `rd = 13`), which the ISA table
admits as recognized-but-not-executable because its valid indices, read-only
and reset-defined fields, and Main-versus-ME semantics are unresolved hardware
behavior, already queued as `HW-COP0CTL-001`. So the next discovery boundary on
firmware is a hardware-evidence question, not an instruction-lowering one, and
it is pinned as a gated regression rather than guessed. The M0 observable gate
is unaffected.
Historical design review, 2026-07-15: checkpoint after the 2026-07-13 full
family-repo exploration and two-round external
design review in the ChatGPT "Recomp" project (Extra High reasoning, sourced
against uOFW, JPCSP, PPSSPP, pspautotests, PSP loader docs). The review's
verdict: LLE-first direction sound; plan rewritten around five corrections —
functional cache visibility, explicit machine profile, segment-vector
relocation, a distinct ME CPU profile, and split boot/GE milestones. Those are
structural, not cleanup: they determine whether failures remain diagnosable.

---

## 0. Executive summary

- **LLE-first.** We recompile the real PSP firmware (one blessed version from
  the user's own dump) and let games reach the OS through the real, recompiled
  kernel. `sceKernelCreateThread` is recompiled MIPS writing real TCBs into
  guest kernel RAM. No per-NID sceKernel HLE baseline. This applies the
  family's hardest-won lesson (xboxrecomp `ARCHITECTURE-REVIEW.md`: HLE-first
  failed twice on PSX at the kernel interface; cdirecomp proves the
  recompile-the-OS model end-to-end on OS-9).
- **Functional cache visibility is a first-class subsystem from M0.** The
  PSP's cached/uncached aliases, two CPUs, and DMA/GE/KIRK bus masters are
  NOT immediately coherent; kernel and games rely on explicit
  writeback/invalidate. A line-accurate D-cache model (per CPU) is the
  authoritative value model; epochs/ranges are only an acceleration layer.
  This is the plan's single riskiest performance assumption and is de-risked
  by a dedicated prototype (P0, §5) before the load/store ABI is designed.
- **PRX module loading is the overlay problem**, solved with the family's
  shipped machinery (psxrecomp overlay system, gcnrecomp `DYNAMIC-CODE.md`):
  content-keyed multi-candidate dispatch, per-block byte-range dependencies,
  relocation-neutral module templates specialized per loaded instance,
  `static → gcc → tcc → interpreter` tiering with an isolated compiler worker.
- **Decoders seed coverage; the interpreter floor grows it.** One Allegrex
  decoder (two CPU profiles: main, ME) shared by recompiler, validator, and
  interpreter. Coverage seeds from module export/import metadata, NID
  databases, uOFW, and SDK signatures — routed through one classifier with a
  three-tier authority model. Dispatch misses run on the interpreter floor,
  which harvests validated basic blocks and edges into next-regen seeds under
  a PROMOTE / AUTHORIZE / INVESTIGATE triage.
- **Dual CPU from day one.** Main Allegrex + Media Engine (a distinct CPU
  profile, not a clone) on one event scheduler, resync at every cross-CPU
  boundary (ndsrecomp rules).
- **Observability is always-on ring buffers + a TCP JSON debug server**;
  never printf, never arm-then-capture. Interpreter-vs-compiled cosim with
  fault-injection gates is built at M1, not after the first wedge.
- **Game-agnostic.** Milestones key to firmware/system bring-up under one
  hard-locked machine profile; per-game repos begin only at M5.

---

## 1. Lineage — what we inherit, and from where

| Source | What PSPrecomp takes |
|---|---|
| `psxrecomp` (core reference, `F:\Projects\psxrecomp\psxrecomp`) | Repo topology (shared core framework + thin per-game repos); recompiler/runtime split; PC→block execution model; `_full.c`/`_dispatch.c` output shape; seed-driven BFS discovery with StrictTranslator hard-fail; `switch`-on-live-register jump tables with `call_by_address` default; dirty-RAM interpreter scope; overlay capture/compile/dispatch; codegen-hash cache invalidation; TCP debug server + ring doctrine; faithful-timing plan; CLAUDE.md constitution (no stubs, never edit generated code, no printf, two independent oracle processes, three sources of truth) |
| `recomp-template` | PRINCIPLES.md constitution; DISCOVERY-ALIASING.md (MIPS boundary evidence, interior-entry → overlapping alias, one classifier, orphans stay interpreted); DIFFERENTIAL-COSIMULATION.md (five requirements, four validation gates, minimal protocol); DIVERGENCE-INSTRUMENTS.md (three-ring stack); ENHANCEMENTS.md (opt-in, byte-identical off); platform-folder house style and naming conventions |
| `ndsrecomp` | Dual-CPU scheduler rules: two cores, one scheduler, resync at every cross-CPU boundary, never sync by frame, never pause/step to compare; per-CPU call-return stacks; preempt at backward branches; firmware symbol-import pipeline from a reassembly/decomp |
| `gcnrecomp` | `docs/DYNAMIC-CODE.md`: Layer A/B split; identity is content not address; capture from execution-time visible bytes; the CALL CONTRACT (never surface a call as bare `pc = target`); next-dispatch-only promotion; libtcc in-process backend concepts; "recompiled boot ROM runs the native system menu" milestone template |
| `segagenesisrecomp` | Interpreter floor reuses the recompiler's own decoder (parity by construction); stack-neutral framed-capsule entry; miss-driven coverage harvesting; two-pairing cosim split (recompiler-vs-interpreter bit-exact; runner-vs-oracle visible-surface) with documented blind spots; dev-only oracle licensing separation enforced by build audit; per-game facts only through spec/layout tables |
| `snesrecomp` | `psprecomp.pin` per-game framework pinning with annotated changelog; runtime tripwires; stub-lint as a hard build gate; community-RE ingest for boundaries; PROMOTE/AUTHORIZE/INVESTIGATE triage ("no laundering a mis-execution into trusted AOT"); shared `cosim_state.c` in both sides; post-mortem JSON surviving crash and exit |
| `n64lle` | Cosim gate discipline (compiled tier trusted only after lockstep proof); boot-handoff posture (synthesize via clean-room transform over the user's own dump bytes; full LLE boot as opt-in validation oracle); "transcribe, don't approximate" with citations; anti-tamper auto-pass computing honest values |
| `n64recomp` | `COVERAGE.md` as the MIPS decoder checklist (LL/SC, SYNC/CACHE, traps, FPU rounding/FCSR, alias-ID hazards); `FRAGMENT_TIERS.md` shadow-diff promotion gate; re-JIT-from-manifest (never blob-reload) persistence |
| `cdirecomp` | Recompile-the-OS model: kernel state lives in guest RAM written by recompiled kernel code; syscalls dispatch into the recompiled kernel; module inventory with header parity as a boot gate |
| `xboxrecomp` | The postmortem: HLE-first + game-first fails at the kernel interface; independent oracle before frame debugging; one-question-one-file doc discipline |
| External (PSP ecosystem) | **uOFW** (6.60 kernel decompilation: names, structures, boot chain, loader semantics — annotation authority, not execution authority); **pspautotests** (hardware-derived expected outputs; first-class test input); **JPCSP LLE** (documented 6.61 firmware boot incl. optional pre-IPL — boot-sequence/MMIO-ordering oracle); **PPSSPP** (visible-surface oracle + VFPU hardware-test corpus); **PSPLink + real hardware** (the tie-breaking oracle); libkirk lineage (clean-room crypto) |
| Retired approaches (do not re-tread) | sljit second-native-codegen (psxrecomp: retired for bundled tcc); in-process statically-linked emulator oracle (snesrecomp: retired for external frontend); whole-RAM frame diffs vs a timing-dissimilar oracle (snesrecomp: too confounded); seeding interior addresses as function entries (template: broke shipped games); interpreter-as-primary-engine (psxrecomp v1–v3); JPCSP-style no-op D-cache (insufficient for a recompiler whose code cache depends on instruction visibility) |

---

## 2. Platform brief — what PSP is, from a recompiler's seat

**CPU (main): Allegrex** — MIPS32r2-generation core, 32-bit little-endian,
1–333 MHz software-set. Standard MIPS32 base + Allegrex extras (`ins`/`ext`,
`seb`/`seh`, `wsbh`, `bitrev`, `clz`/`clo`, `min`/`max`, `madd`/`msub`,
`rotr`/`rotrv`), branch-likely forms, **no TLB** (fixed segment translation —
n64lle's TLB/ERET burden does not apply). COP0 exceptions/interrupts with
EPC/Cause.BD/EXL/EBase semantics and a syscall-table control register;
kernel/user privilege split. LL/SC reservation.

**Caches — NOT optional modeling.** 16 KB I-cache + 16 KB D-cache per CPU
(main and ME each have their own). Cached (0x8…), uncached (0xA…), and user
segment views alias the same physical memory but are **not coherent**: dirty
D-cache lines are invisible to DMA/GE/KIRK/ME until written back; device
writes are invisible through valid cached lines until invalidated; I-fetch
does not see D-side writes until the I-cache maintenance runs. Firmware and
games contain explicit `cache` maintenance loops and depend on these
semantics — including the deterministic "stale read" behaviors. See D3.

**FPU (COP1)** — single-precision, 32 FPRs, faithful FCSR rounding/flush
semantics required (games change rounding modes at runtime).

**VFPU (COP2, main CPU only)** — 128 single-precision registers as 4×4
matrices; per-operand prefix modifiers (`vpfxs`/`vpfxt`/`vpfxd`) that are
**architected state** (an interrupt can land between a prefix producer and
its consumer); transcendentals with non-IEEE hardware-table results, still
being reverse-engineered (PPSSPP hardware-test corpus is the best source and
is explicitly incomplete). Per-thread lazy VFPU context save/restore.

**Media Engine (ME)** — a second Allegrex-class core with a **distinct CPU
profile**: COP1 yes, VFPU no, three ME-specific instructions
(`mtvme`/`mfvme` + debug), a VME register bank, its own interrupt/reset
behavior, its own caches, 2 MB local eDRAM, attached media hardware. Firmware
boots it with a code image copied by the main CPU. Shares recompiler
infrastructure (decoder framework, emitter, interpreter, scheduler API) but
needs its own decoder profile, context layout, exception vectors, memory
view, and reset path.

**GE (Graphics Engine)** — fixed-function display-list GPU: list fetch with
BASE/OFFSET, JUMP/CALL/RET, SIGNAL/FINISH/END, stall address, interrupts;
reads command lists and textures from physical RAM/VRAM (not through CPU
caches); renders into 2 MB VRAM eDRAM (0x04000000, with non-trivial mirror
mappings). Display controller scans out independently at ~59.94 Hz.

**Memory map (physical):** 16 KB scratchpad @ 0x00010000; 2 MB VRAM @
0x04000000; main RAM @ 0x08000000 (32 MB on 01g: kernel low 8 MB, user
24 MB; later models 64 MB — out of scope, see D0); MMIO @ 0x1C000000+;
boot ROM @ 0x1FC00000.

**Kernel & modules** — the OS is a set of **PRX modules** (relocatable ELF
with `.rodata.sceModuleInfo`, `.lib.ent`/`.lib.stub` export/import tables,
NID-hashed symbols). The loader supports nonstandard relocation sections
**and the compressed `PT_PRX_RELOC2` format**; relocations reference an
address segment and an offset/base segment (a segment-base *vector*, not one
scalar), with HI16/LO16 carry/pairing semantics. User→kernel crossings are
real `syscall` COP0 exceptions through the guest syscall table; the loader
patches import stubs at link time. Boot: pre-IPL ROM → IPL → loadcore loads
the early kernel chain through `init.prx`; Init then consumes the model's
`pspbtcnf` boot profile and loads everything else. Firmware modules on
flash0 are KIRK-encrypted; PRX decryption has multiple tag/format-dependent
paths.

**Crypto: KIRK** — hardware crypto engine (AES, SHA-1, ECDSA, key
derivation) with DMA and interrupts, used for module decryption, savedata,
UMD auth. Clean-room implementations exist (libkirk lineage). A device in
the runtime; decryption runs over the user's own dump bytes.

**Other devices** — system timers, interrupt controller, DMACplus, audio
output channels, UMD drive (ISO9660 via real fs drivers), Memory Stick
(real fatms driver over a host-backed image), power/RTC/GPIO/display
controller. Wi-Fi/USB-host: device-level "not present" states.

**What makes PSP easier than its size suggests:** no TLB; one ISA family
across both cores; flat address space (no banking); unusually rich external
ground truth (uOFW decompilation, NID databases, pspautotests with
hardware-derived expectations, JPCSP's documented LLE boot, PSPSDK, 20 years
of homebrew RE); cheap real hardware with a debug channel (PSPLink).

**What makes it hard:** cross-agent cache visibility (CPU↔DMA↔GE↔ME) — the
#1 diagnosability risk; firmware scale (uOFW's core-through-Init milestone
alone is substantial and incomplete); loader/linker mutation (compressed
relocations, patched stubs); the ME's sparse documentation; GE correctness
scope; VFPU undefined/edge behavior; model-specific bootstrap state.

---

## 3. Core architectural decisions

Each decision names its precedent. These are commitments, not options.

### D0. One hard-locked machine profile
```
model_generation        = 01g (PSP-1000)
firmware_version        = 6.61 (exactly one)
ram_size                = 32 MiB
flash0_manifest_digest  = required (user's dump)
preipl_digest           = optional (opt-in full-boot validation)
idstorage_profile       = explicit (synthetic or dumped)
```
No simultaneous 6.60/6.61, no multi-model claims until this profile passes
M5. **Every cache key, artifact identity, and oracle trace carries the
machine-profile digest.** Model/firmware breadth is the first scope cut and
the last feature added.

### D1. LLE-first: the recompiled firmware IS the OS
Kernel modules from the user's own 6.61 dump are decrypted (through the
runtime KIRK device, over the user's bytes) and statically recompiled like
any guest code. Kernel state lives in guest RAM written by recompiled kernel
code (cdirecomp model). There is no per-NID HLE shim layer in the baseline.

**Boot handoff — named honestly: an HLE bootstrap around an LLE kernel.**
Default boot synthesizes the IPL→kernel handoff state via a clean-room
transform over the user's own firmware files. Every seeded item is
explicitly listed, provenanced, model/firmware-versioned, and forbidden from
containing post-decryption kernel snapshots. The full pre-IPL/IPL/NAND boot
is an opt-in validation path (JPCSP precedent: optional 4 KB pre-IPL dump
per hardware generation). **M1.5 gate:** the synthetic handoff must satisfy
its manifest-backed checkpoint contract (CPU/COP0, loadcore-relevant RAM,
interrupt controller, clocks, KIRK state, and module input buffers). When the
optional full-boot inputs become available, that path must converge on the
same checkpoint before it can be called validated; their absence does not
block the default path.

A faithful HLE tier MAY later sit on top exactly as psxrecomp's
`bios_hle.c` does (real guest structures, always-falls-through,
oracle-checked, off-switch = byte-identical build) — only after the LLE
baseline works, never to reach a milestone.

### D2. Execution model: PC→block dispatch, three tiers
psxrecomp's model (MIPS is PC-keyed and JIT-friendly; snesrecomp's
host-stack model explicitly rejected). Tier order at every dispatch:

1. **Static (AOT)** — firmware boot set + observed-layout game modules.
2. **Native shard** — runtime-materialized code compiled in the background
   by gcc (dev) / bundled tcc (shipping, toolchain-free). **The compiler
   runs in an isolated worker process** (resource/time limits, read-only
   input, temp output, validation, atomic rename into cache, W^X mapping in
   the runtime — guest-derived bytes drive a native compiler; that is a
   security and determinism boundary). Promotion happens **only at
   deterministic dispatch boundaries**; background completion time must
   never change guest-visible timing.
3. **Interpreter** — the correctness floor for runtime-materialized code not
   yet covered. Loud on anything unimplemented. Worst case slow, never wrong.

**Artifact identity is BLAKE3** (or SHA-256) over: exact code bytes, entry
PC relative to module, segment layout, CPU profile, relocation manifest,
import-binding epoch, emitter version, compiler+flags, runtime ABI, machine
profile. CRC only as a quick rejection filter; an exact byte comparison
precedes every activation of persisted native code. Persistence is
re-compile-from-manifest, never blob reload (n64recomp lesson).

One C emitter, no second native codegen (sljit retirement lesson).
`Compiled ≠ Registered, Emitted ≠ Callable`. The cross-engine **call
contract** (gcnrecomp §6) carries the full state a crossing needs:
pc / next_pc / delay-slot state; HI/LO; LL/SC reservation; COP0 incl. EPC,
ErrorEPC, Cause, Status, EBase, syscall state; COP1 + FCSR; VFPU registers
+ control/prefix state; VME registers (ME); pending exception; retired
cycles + next event deadline; cache-state handle. A bare `cpu->pc = target`
surface for a call is a forbidden pattern.

### D3. Memory: line-accurate functional cache visibility (the load-bearing decision)
"One backing store per physical region" holds only for physical RAM itself.
The authoritative visibility model, per external review and uOFW-documented
firmware behavior:

```
Physical RAM
├── Main CPU D-cache   (line data + tag + valid + dirty)
├── Main CPU I-cache   (visibility state)
├── ME   D-cache       (line data + tag + valid + dirty)
├── ME   I-cache       (visibility state)
├── Uncached aliases   → physical RAM directly
└── DMA / GE / KIRK / bus masters → physical RAM directly
```

Required semantics (cycle-accurate replacement timing NOT required):
- Dirty D-lines invisible to devices until writeback (explicit op or
  eviction); invalidate without unintended writeback; writeback-invalidate
  ordering.
- Device writes invisible through valid cached lines until invalidate —
  including the deterministic "stale read after DMA without invalidate,"
  which is correct hardware behavior the model must NOT repair.
- Executable writes invisible to I-fetch until I-cache maintenance;
  D-writeback and I-invalidate are distinct stages for generated/relocated
  code.
- Separate cache state per CPU (main vs ME can cache the same line
  independently); mixed cached/uncached aliases to one address can return
  different values on the same CPU.
- Partial-line multi-agent writes resolve by line data, not coarse epochs.
- Natural dirty eviction exists (geometry/replacement pinned by hardware
  microtests; an infinite sparse line map is a stopgap only).

**Epochs/ranges are an acceleration layer only** — stale-shard discovery,
dirty-page summaries, native-code invalidation, provenance — never the value
model for an individual cached load. JPCSP's no-op D-cache is explicitly
NOT a precedent for us: our code cache depends on instruction visibility.

Fast path: compiled loads/stores go through an inlined line-tag check with
block-local lookup hoisting, per-set generation guards, distinct compiled
paths for scratchpad/VRAM/MMIO/uncached, cache-aware bulk helpers for
memcpy/memset idioms, block-level slow-path exit on line-crossing access.
An optional later "protocol-fast" mode may relax the model per-region but
never replaces the strict model as correctness oracle. **Performance of
this design is validated by prototype P0 (§5) before the load/store ABI is
frozen.**

The store path also carries: line-dirty marking, physical-generation bumps
at writeback/DMA, instruction-visibility epoch bumps at I-cache ops, watch
rings — faithful and boring (PRINCIPLES: never hide control-flow bugs in
accessors).

### D4. PRX modules: relocation-neutral templates, specialized instances
The real kernel loader runs (D1); load, relocation, and stub patching are
guest writes. The recompiler side is a two-stage design:

```
Original PRX
  → ModuleTemplate (relocation-neutral, durable):
      decoded instructions, CFG + entries, symbolic relocation expressions,
      segment-relative per-block byte dependencies, import/export metadata,
      template hash
  → ModuleInstance (created by the real loader at runtime):
      segment_base[N] + sizes, relocation result, import-binding epoch,
      text-visibility epoch, post-relocation bytes
  → layout-specialized native artifact (validated against exact
      post-relocation instruction bytes at activation)
```

- **`PT_PRX_RELOC2` (compressed relocations) is first-class from day one**;
  HI16/LO16 resolution reproduces loader ordering and carry/pairing
  semantics. One scalar load base is NOT sound — segments relocate as a
  vector.
- **Three mutation classes with separate epochs:** relocation →
  import/export linking + syscall-stub patching → true self-modification.
  A module is never blacklisted for loader-patched stubs; only pages that
  keep changing after a stable linked epoch blacklist to the interpreter.
- **Layer B (AOT) is a guarded specialization, primary for:** the
  boot-critical kernel set and boot-hot modules under the locked profile
  (canonical addresses observed from the canonical boot trace), and the
  game's own EBOOT/PRXs at their observed layout. Activation requires exact
  match on machine profile, module identity, segment-base vector,
  post-relocation bytes, binding epoch, CPU profile, codegen ABI. Mismatch →
  re-specialize from the template or fall to the interpreter.
  **Firmware-wide AOT is a cache-prewarming step** over the canonical boot
  trace, not a correctness dependency on addresses.
- **Layer A (runtime)**: capture the bytes **visible to that CPU's
  instruction fetch at first dispatch** (not DMA-landing bytes; relocation
  happens after landing — gcnrecomp's documented bug), keyed by content;
  multi-candidate chains per PC; per-block byte-range + visibility-epoch
  dependencies (reachable-range CRC alone can miss late-discovered indirect
  paths); background shard compile; next-dispatch promotion. DMA that
  changes physical executable memory invalidates the native-code dependency
  graph even before any cache op.

### D5. Syscalls remain guest exceptions
A `syscall` instruction is never lowered to `call_nid(...)`. The compiled
tier enters the real COP0 exception path — syscall code, EPC, Cause.BD for
delay slots, EXL/BEV/EBase, privilege and interrupt state, the guest syscall
table, the real kernel dispatcher and wrappers — which eventually reaches
the recompiled kernel export. (JPCSP's LLE path models exactly this;
transcribe the semantics.) Exceptions and interrupts are deliverable at
instruction boundaries in every tier.

### D6. Discovery: three-tier entry authority, one classifier
All entry sources route through ONE classifier (template DISCOVERY-ALIASING),
with authority tiers:

- **Authoritative:** module entry; exported functions (`.lib.ent`); patched
  import targets; observed hardware/kernel vectors.
- **High-confidence inferred:** direct `jal` targets; relocation-backed
  function pointers; validated SDK signature matches.
- **Speculative:** prologue patterns; post-epilogue gaps; unproven
  jump-table elements. (Never walk roots; never registered without further
  evidence.)

Module metadata is authoritative for exports/imports/metadata — NOT for all
function boundaries (text segments also contain stubs, linking structures,
embedded data). NID databases, uOFW names, and FLIRT signatures are
annotation/inference sources, never execution authority. Interior entries
become overlapping aliases (grouped shared-body emission) and are legal
block roots — execution never depends on the function classifier. Jump
tables emit `switch` on the live register with `call_by_address` default.
MIPS boundary evidence transfers verbatim from the template (`jr $ra` at
A−8, `addiu sp,sp,-N` prologue not in a delay slot, region starts).

**Decoder gates (three levels):** (1) static inventory — every undecodable
word in executable segments recorded, tolerated as possible embedded data
when no authoritative edge reaches it; (2) authoritative-CFG — every
instruction reachable from authoritative/high-confidence edges decodes with
zero holes; (3) runtime — an unknown executed instruction is an immediate
fatal diagnostic (PC, module+segment, raw word, edge provenance, CPU
profile, post-relocation digest, last executable-memory writer, I-visibility
epoch). Canonical round-trip: word → decoded → canonical re-encoding, with
alias normalization. A second decoder (PPSSPP/JPCSP) used for differential
audit only.

### D7. Interpreter floor + coverage feedback
The floor reuses the recompiler's decoder per CPU profile (parity by
construction) and mirrors emitter semantics per-op. Stack-neutral
framed-capsule entry. On a dispatch miss it executes the missed code and
**harvests exact basic blocks and outgoing edges** (validated
independently — NOT "balanced call subtrees": PSP callbacks, exceptions,
tail calls, scheduler switches, and nonlocal exits make subtree balance
brittle). Clean, validated blocks feed PROMOTE; targets that already exist
elsewhere need AUTHORIZE; bailed/unsafe executions go to INVESTIGATE and
are never auto-promoted. `dispatch_misses.log` + `dispatch_miss_info` over
TCP, checked after every run. Misses are leads; resolution flows back
through the D6 classifier.

### D8. Dual CPU: main + ME, one scheduler, two profiles
ndsrecomp's rules verbatim: one event scheduler; resync at every cross-CPU
boundary (shared-RAM handoff, mailbox/interrupt crossings, any observed
I/O); never sync by frame; never pause/step to compare (rings + the shared
cycle ruler); per-CPU call-return state; cooperative preemption at backward
branches. The ME is a **distinct CPU profile** (D2/D6 tables): shared
decoder framework/emitter/interpreter/scheduler API; its own decode profile
(`mtvme`/`mfvme`/debug ops, VME register bank, no VFPU), context layout,
exception vectors, caches (D3), memory view, reset path. The ME firmware
image is runtime-materialized code through the standard D4 pipeline — no
special recompilation path. ME bring-up may need a skeleton before M5 if
the stock boot profile initializes ME hardware.

### D9. VFPU/FPU: architected prefix state; transcribe the hardware
- Prefix state (`vpfxs/t/d`) is **architected state at all times** — the
  normal path reads/writes the VFPU control registers in the CPU context.
  Folding a prefix into its consumer is an optimization legal only when the
  translator proves producer and consumer share one compiled block with no
  intervening branch/exception/debug/cosim boundary (PPSSPP's JIT flushes
  "uneaten prefixes" at block exits — same conclusion). Interrupts land
  between the pair; plan for it.
- Per-thread lazy VFPU context ownership/save-restore modeled; initial
  matrix contents not assumed defined.
- Transcendentals: hardware-test-derived helpers with **versioned** result
  tables/algorithms — the PPSSPP corpus is the best source and explicitly
  incomplete; undefined bits masked only where hardware tests prove them
  undefined. New hardware test vectors via PSPLink when gaps surface.
- Scalar COP1: bit-faithful helper layer, explicit FCSR rounding and
  NaN/zero/denormal handling, rounding-mode changes tracked, **no
  -ffast-math anywhere in guest math**.
- Scalar-faithful C first; SSE lowering later, cosim-gated (M7).

### D10. Timing: one guest-cycle ruler, event-deadline devices
psxrecomp's FAITHFUL_TIMING_PLAN adopted at design time: one shared
per-instruction cycle-cost function for compiled tier AND interpreter
(byte-identical charges); exact block totals with delay-slot ownership;
devices on scheduled event deadlines (GE list/DMA completion, timer match,
vblank ~59.94 Hz); timers computed on demand from the global cycle counter;
222/333 MHz switching is device state. Recompiled code yields into the
scheduler at real kernel sync points; frame pacing derives from the display
device, never instruction counts (segagenesisrecomp busy-wait-parking
lesson). Cache-maintenance operations are scheduling and visibility
boundaries (D3).

### D11. Sharded generated code (build-time AND runtime)
Firmware + game text is far too large for single-TU emission (the
segagenesisrecomp scaling gap, fixed up front):
- **Build-time:** one TU per module (large modules split at function
  boundaries into ~1–2 MB TUs), unified dispatch TU, layout TU; parallel
  compilation; `write_if_changed`; `-Wa,-mbig-obj` on MinGW.
- **Runtime:** Layer A shards per captured region through the isolated
  compiler worker (D2), cache keyed
  `cache/<game>/<compiler>/<arch-abi>/cg<N>_<hash>/…` with the machine
  profile in the key; coverage manifests (portable, contributable) separate
  from derived binaries.
- **Codegen-hash staleness guard everywhere:** emitter sources hashed into
  recompiler binary and runtime; shard builds refuse a stale recompiler;
  cache paths carry the hash.

### D12. Observability: always-on rings, TCP JSON, tripwires, no printf
- TCP JSON debug server (dedicated I/O thread, serve budget) on **4390
  native / 4391 oracle** (`debug.ini`-configurable; family port registry;
  n64lle port-collision note heeded).
- Always-on rings from boot: frame ring; **syscall + module-event ring**
  (every syscall dispatch and module load/relocate/link/unload with NID
  resolution — the PSP analog of the BIOS-call ring); MMIO ring; IRQ-raise
  choke-point ring (`raise_irq(source, detail)`); **ME↔main handoff ring**;
  **cache-op/visibility-epoch ring**; dispatch-miss ring; last-writer
  provenance on watched words. Probes query windows; nothing arms at probe
  time; pause/step never used to sync observers.
- Reverse-debug tiers (`rdb_*`, regen-gated, zero-cost off).
- Runtime tripwires (snesrecomp): shard content claims vs live bytes,
  prefix-state claims (D9), kernel-structure invariants, cache-epoch claims.
- Post-mortem `last_run_report.json` surviving exit/crash/watchdog.
- Screenshot through the debug surface before asserting any visible state.

### D13. Oracles: five instruments, blind spots documented
| Instrument | Trust it for | Blind to |
|---|---|---|
| Interpreter-vs-compiled cosim (cycle-keyed lockstep, shared `cosim_state.c`, four gates incl. fault injection; built at M1) | our two CPU engines agreeing | PSP hardware correctness |
| PPSSPP via `pspref` frontend (dev-only, GPL-separated) | user-visible API behavior, GE streams, frames, audio | kernel RAM/layout/timing (HLE fiction) |
| JPCSP LLE, after `docs/JPCSP_ORACLE.md` qualification | boot sequence, MMIO-ordering leads, module topology | final hardware truth, cache/timing, or unmarked HLE substitutions (mixed LLE/HLE, esp. ME codecs) |
| uOFW | names, structures, control-flow hypotheses | completeness/exact behavior |
| Real PSP over PSPLink | ISA, caches, VFPU, GE, kernel semantics, timing — the tie-breaker | easy whole-system introspection |

- **Oracle posture — emulator-first, hardware-triggered.** Independence is
  satisfied from day one by two independently-authored emulators run as
  local processes (PPSSPP; JPCSP, Java present). Hardware-derived ground truth
  for represented cases is frozen into the corpora in hand (pspautotests
  `.expected` + PPSSPP VFPU tables). Live PSP hardware is the tie-breaker for
  uncovered cases and emulator disagreements; some of those are current
  CPU/interrupt questions, while others are later ME/cache/GE/timing work.
  `docs/HARDWARE_ORACLE.md` is the sole readiness, queue, blocking-scope, and
  ask-again status source. The independence
  trap still applies to cosim: interpreter-vs-compiled agreement proves the
  two engines match, NOT that they are right — a qualified external oracle
  is what catches a shared error.
- **pspautotests is a first-class input** (hardware-derived expected
  outputs — 433 `.expected` files, payloads prebuilt as `.prx`); its
  CPU-class payloads run in a bare-metal harness pre-kernel (see M0), then
  through compiled/cosim at M1.
- **Jpcsp is fetched, not yet qualified.** Its built-in headless autotest path
  is HLE, fixed to firmware 6.30, whole-suite-only, and always exits zero; its
  separate 6.61 reboot/LLE path is experimental, mixed with HLE substitution,
  and lacks a structured repeatable trace contract. `docs/JPCSP_ORACLE.md`
  defines the required pinned build, provenance ledger, bounded comparison,
  and repeatability experiment. No Jpcsp observation closes a hardware row.
- The hardware oracle is a **protocol, not ad-hoc tracing**: test_id,
  machine+firmware digests, input seed, ordered event records, defined
  register fields/memory ranges, framebuffer/audio hashes, undefined-field
  mask.
- PPSSPP comparison is narrow: test-owned buffers, relocated module bytes,
  import/export resolution, GE command streams, explicit API outputs,
  frame/audio streams — never arbitrary user RAM by write order.
- Cosim hard gate is **structured field comparison + strong incremental
  hash over dirty memory**; FNV only as a quick diagnostic checksum.
- GE dump replay is a permanent test interface: one captured command stream
  runs against hardware-derived buffers, our SW GE, and PPSSPP SoftGPU.

### D14. Licensing & clean-room posture
- Firmware is Sony's: never committed, never shipped. The repo carries
  transforms; the user supplies their own dump. No post-decryption kernel
  snapshots anywhere in the repo (D1).
- KIRK/crypto: clean-room lineage only; no console-unique keys.
- PPSSPP (GPL), JPCSP (GPL), any emulator oracle: dev-only external
  processes, zero linkage into shipping binaries, enforced by CMake target
  separation + a purity audit script.
- Anti-tamper/security checks may auto-pass while computing honest values
  (n64lle sanctioned exception), each instance documented.
- Recompiled output is a build artifact of the user's own dump; release
  repos ship no game or firmware bytes.

---

## 4. What we will NOT do

- **No HLE-first.** No per-NID sceKernel shims as baseline; no
  `call_nid()` syscall lowering. (xboxrecomp + psxrecomp v1–v3 postmortems.)
- **No stubs, ever.** Stub-lint is a hard build gate from M0.
- **No second native codegen** (sljit-class). One C emitter; tcc is the
  toolchain-free tier.
- **No hand-edits to generated code.** Fix the recompiler; regenerate.
- **No printf/log-file debugging.** TCP commands and rings only.
- **No interior addresses as walk roots.** Aliases only (but legal block
  roots at runtime).
- **No coherent-by-default memory.** The stale-read idioms are correct
  behavior; the model must not repair them.
- **No in-process runtime compilation.** Isolated worker only.
- **No whole-RAM diffs vs HLE oracles; no full-state-hash-only cosim gates.**
- **No arm-then-capture probes; no pause/step cross-CPU sync.** Rings.
- **No multi-model / multi-firmware until M5 passes on the locked profile.**
- **No Wi-Fi/IR/USB-host emulation.** Device-level "not present."
- **No game-specific hacks in the shared engine.** `game.toml`/spec tables.

---

## 5. P0 — the de-risk prototype (before any ABI freeze)

**The single riskiest assumption:** that exact PSP cache visibility can be
made cheap enough for every recompiled memory access (or safely compressed
into choke points). It underlies relocation, code discovery, native-code
invalidation, DMA/KIRK/GE visibility, ME handoff, self-modifying code,
cosim comparison, and scheduler boundaries — and has no working precedent
(JPCSP no-ops it).

**P0: cache-coherency crucible** — a standalone harness with: main-CPU and
ME executors (cached/uncached), physical RAM, a strict line-accurate
reference cache, a candidate optimized fast-path cache, synthetic DMA and
GE-fetch agents, a cache-op executor, a randomized trace generator, and a
per-observation differential checker. Trace coverage: cached write → device
read before/after writeback; device write → cached read before/after
invalidate; dirty-line vs device-write overlap; main+ME caching the same
line; mixed cached/uncached same-address; partial-line multi-agent writes;
conflict/capacity eviction; D-writeback with absent/delayed I-invalidate;
executable DMA landing then dispatch; cache ops in delay slots/adjacent to
interrupts. Pass criterion: the fast path matches the strict model on every
architecturally visible observation, or detects ambiguity and deoptimizes
before a differing observation. Benchmarks on realistic kernel idioms
(memcpy/memset, context save/restore, relocation loops, GE list building,
audio rings, ME mailboxes). **The emitted load/store ABI is designed from
P0's winner.** Runner-up risk (MMIO/bootstrap breadth for real Init) is
tractable — JPCSP demonstrates firmware boot; P0 has no precedent.

---

## 6. Milestones (game-agnostic, hard exit gates)

No partial credit. Every gate is observable through the debug surface.

- **P0 — Cache crucible** (§5; may overlap M0). *Gate: fast-path cache
  model differentially proven against the strict model; load/store ABI
  chosen from measurements.*
- **M0 — Machine profile + executable specification.** Locked 01g/6.61
  profile (D0); physical memory map; functional I/D caches + uncached
  aliases (D3); COP0 exceptions, delay slots, LL/SC; main and ME ISA
  profiles; strict decoder with the three-level gate (D6); bare-metal test
  harness. *Gate: interpreter passes the CPU-class hardware corpus —
  pspautotests cpu_alu, lsu, fpu, raw vfpu, and hardware-valid dynamic-code
  sequences — plus custom CP0/delay-slot/cache-visibility/LLSC suites. The
  pspautotests icache case is a separate emulator/JIT compatibility gate
  because its inventory says it does not work on a real PSP. All
  authoritative-CFG and executed firmware instructions decode holelessly;
  embedded data inventoried, not misclassified.*
- **M1 — Recompiler parity.** The same corpus through the compiled tier;
  interpreter/compiled cycle-keyed lockstep (structured field diff +
  incremental dirty-memory hash); delay-slot exception tests; FCSR + VFPU
  prefix tests; cache-visibility tests; fault injection. No firmware boot
  dependency. *Gate: all four cosim validation gates pass; zero divergence
  over the corpus.*
- **M1.5 — Bootstrap + KIRK.** KIRK command/DMA/interrupt tests; PRX
  tag/layout/decompression corpus (multiple decryption paths — "KIRK works"
  ≠ one AES command); dump manifest tooling; synthetic handoff checkpoint
  contract and, when optional inputs are present, full-boot differential (D1).
  *Gate: the synthetic path reaches the manifest-backed checkpoint; an
  enabled full-boot path also matches it field-for-field.*
- **M2a — Core kernel.** The early chain (sysmem, loadcore, exceptionman,
  interruptman, threadman, dmacman, systimer, iofilemgr, memlmd,
  modulemgr → init entry — the uOFW milestone chain; exact set derived from
  the dump's pspbtcnf, never hardcoded). *Gate: idle thread scheduled;
  timer interrupt raised and serviced; real syscall exception round-trip;
  zero unexplained dispatch misses on the defined trace.* (pspautotests:
  intr/threads/sysmem/timers families.)
- **M2b — Real Init profile.** Real Init parses the dump's boot
  configuration; every requested module loads or fails exactly as hardware
  (validated vs qualified, repeatable JPCSP-LLE boot traces + PSPLink; see
  `docs/JPCSP_ORACLE.md`). No VSH rendering
  requirement. *Gate: module load/fail sequence matches the oracle traces.*
- **M3 — Real PRX lifecycle.** Homebrew PRX (plain ELF first) through the
  real loader: relocation (incl. PT_PRX_RELOC2) + stub linking validated;
  start/stop/unload/reload; same-address-different-content reuse; runtime
  capture → isolated-worker shard compile → next-dispatch promotion;
  mutation/quiescence tests. *Gate: loader/module pspautotests pass; floor
  coverage log empty on second run of the homebrew.*
- **M4a — Display.** Display controller, scanout, vblank/hblank timing,
  CPU-written framebuffer, swap. *Gate: framebuffer-blit homebrew renders;
  display pspautotests pass.*
- **M4b — GE control plane.** List fetch, BASE/OFFSET, JUMP/CALL/RET,
  SIGNAL/FINISH/END, stall, interrupts, block/image transfer, clears.
  *Gate: GE list/callback/transfer tests pass; GE dump replay harness live.*
- **M4c — Primitive conformance.** Untextured primitives, viewport/scissor,
  clipping, depth/stencil. *Gate: exact framebuffer hashes vs hardware
  microtests.*
- **M4d — Full software GE.** Textures/swizzle, CLUT, filtering,
  blending/logic ops, fog/lighting, patches. *Gate: remaining gpu test
  categories; dump replay parity vs hardware buffers.*
- **M4e — Real VSH/XMB integration.** The locked profile's real VSH chain,
  fonts/resources, Memory Stick view, controller path, display/GE path, and
  menu-audio path run before any commercial-title milestone. Inventory every
  reachable first-party XMB category, settings page, and bundled applet;
  unsupported network/peripheral surfaces fail explicitly rather than hanging
  or silently succeeding. *Gate: cold boot reaches an interactive XMB; the
  inventory has no unexplained dispatch/device miss; repeated navigation,
  settings changes, applet enter/exit, and suspend/resume remain deterministic;
  the reference host sustains native display cadence without visible slowdown,
  audio underrun, or glitch.*

### M4e XMB Bring-up Checklist (2026-08-13)

Current local inputs are sufficient to start XMB/VSH inventory work:
`F:\Projects\psprecomp\dumps\firmware661\out\F0\vsh\module` contains
`vshmain.prx`, `paf.prx`, `pafmini.prx`, `common_gui.prx`, and plugin PRXs;
`F:\Projects\psprecomp\dumps\firmware661\out\F0\vsh\resource` contains the
topmenu/system/plugin RCO resources; and `F0\font` contains PGF/BWFON font
assets. The 2026-08-13 M4a display PRX boundary now reaches the clean terminal
`LoadExecForUser:sceKernelExitGame` frontier after presenting and reporting the
visible framebuffer, so the next work should move to VSH inventory instead of
extending that completed homebrew transcript.

- [x] Add a sealed VSH manifest/inventory test for `F0\vsh\module\vshmain.prx`
      and its first-order VSH dependencies, using raw-size/SHA/import/export
      checks before execution. The first probe pins `vshmain.prx` at
      397,158 bytes, SHA-256
      `dd283103f78db14a8bd08c8aa03ecc01807850baed54fb77b3c38ba7ffff712f`,
      entry `0x088135f0`, module `vsh_module`, 40 import libraries
      (501 function NIDs, 7 variable NIDs), and 2 export libraries.
- [x] Build the first bounded VSH admission probe: relocate `vshmain.prx` and
      stop at its first import or unsupported relocation/device boundary with a
      precise module/NID/register report. The first execution stop is
      `scePaf` import index 3, NID `0x03b20f85`, after 67 instructions at
      stub PC `0x08843010`, with `$ra=0x0880adf0`, `$a0=0x08860c44`, and
      `$a1=0x0884aae0`.
- [x] Seal the first provider dependency for that boundary. `paf.prx` is
      pinned at 1,744,980 bytes, SHA-256
      `699413b667199732af0b3cc2379ea65df0c4e2daa7727c6d1bbb757df0160417`,
      entry `0x08837f04`, module `scePaf_Module`, 18 import libraries, and 2
      export libraries; its `scePaf` export table has 1,078 function NIDs, 24
      variable NIDs, and includes the first `vshmain.prx` boundary NID
      `0x03b20f85`.
- [x] Add explicit host-file routing for `flash0:/vsh/resource` and
      `flash0:/font` reads, failing closed for missing/unsupported paths rather
      than synthesizing resources. The `psprecomp::runtime-flash0-host-path`
      helper resolves only those read-only Flash0 subtrees, and
      `psprecomp-vshmain-inventory` pins the local 6.61
      `topmenu_plugin.rco`/`ltn0.pgf` identities.
- [x] Add a minimal debug presenter over
      `RuntimeDisplaySurface::scanout_latched_rgb` so a latched 480x272 frame
      can be inspected directly instead of only exporting PPM/RGB bytes. The
      presenter emits a deterministic top-down 24-bit BMP diagnostic over the
      latched RGB frame and propagates display scanout status fail-closed.
- [x] Keep the first XMB visual probe non-interactive: one VSH frame or a
      precise first visual failure is enough before controller navigation,
      menu audio, suspend/resume, and full cold-boot cadence. The current probe
      pins the precise no-frame failure: `vshmain.prx` stops after 67
      instructions at `scePaf` import index 3 / NID `0x03b20f85`, and the
      debug presenter reports `NoLatchedFramebuffer`.
- [x] Advance the first provider frontier by linking `vshmain.prx`'s `scePaf`
      imports to the local `paf.prx` `scePaf` export table. With PAF loaded at
      `0x08900000`, the old VSH boundary is bypassed and execution now stops
      after 75 instructions at PAF's `ThreadManForUser` import index 31 / NID
      `0x19cff145`, still with `NoLatchedFramebuffer`.
- [x] Service the first PAF ThreadMan boundary enough to continue provider
      bring-up. The probe models `sceKernelCreateLwMutex` by filling the
      documented lightweight-mutex workarea and returning success, then models
      `sceKernelCpuSuspendIntr` by returning a prior interrupt state. The next
      pinned no-frame frontier is PAF's `Kernel_Library` import index 0 / NID
      `0xa089eca4` (`sceKernelMemset`) after 30 more instructions.
- **M5a — Commercial loader gate.** Encrypted commercial EBOOT accepted,
  real decryption path, user entry reached, first syscall completes.
- **M5b — First rendered commercial frame.** A title not requiring full ME
  media before rendering. *Gate: first in-game frame matches PPSSPP
  visible-surface + GE dump replay.* Thin per-game repos
  (`game.toml`, seeds, `psprecomp.pin`) begin here.
- **M6a — ME foundation.** Reset/boot/halt/interrupts; ME firmware
  execution through the standard pipeline; ME-specific opcodes; main↔ME
  visibility + cache-maintenance tests; mailbox/event scheduling. (Skeleton
  earlier if the boot profile initializes ME hardware.)
- **M6b — Audio + media.** Audio hardware, SAS, Atrac, MPEG, ME-assisted
  codec paths. *Gate: audio-stream hashes; in-game BGM + an FMV correct in
  a commercial title.*
- **M7 — Optimization.** VFPU SSE lowering (cosim-gated), native GE
  backend, larger scheduler quanta, cache fast paths, shipping runtime
  compilation. *Gate: sustained full-speed gameplay at native timing;
  dispatch misses zero across a full session.*

### Scope-cut policy when the schedule slips
**Cut first:** multi-model; 6.60+6.61 duality; full pre-IPL/NAND as default
boot; shipping runtime compilation (keep interpreter tail); GE rasterization
beyond the test subset; full ME codecs; peripheral breadth outside the defined
XMB inventory.
**Never cut:** functional cache visibility; exception/delay-slot
correctness; real loader/linker behavior; native-cache validation;
interpreter/compiled cosim; deterministic scheduler boundaries;
hardware-test automation.

---

## 7. Repo layout & conventions

```
F:\Projects\psprecomp\                  workspace root
  psprecomp\                            core framework (this repo)
    PLAN.md                             this document
    CLAUDE.md  PRINCIPLES.md  DEBUG.md  TCP.md        (constitution, M0)
    recompiler\                         C++ CLI: psprecomp-fw / psprecomp-game
    runtime\                            C99/C++17 engine + runtime.cmake
    generated\                          firmware output (gitignored)
    tools\                              regen, cosim coordinator, miss collectors,
                                        pspref frontend, hw-oracle protocol,
                                        purity audit, crucible (P0)
    docs\                               EXECUTION_MODEL, CACHE_VISIBILITY,
                                        DYNAMIC-CODE (PRX), TIMING, COSIM_ORACLE,
                                        VFPU, ME, GE, BOOT_HANDOFF
  <Game>Recomp\                         thin per-game repos (from M5b)
    game.toml  seeds\  psprecomp.pin  CMakeLists.txt
```

Naming (family registry): recompiler tools `psprecomp-fw`/`psprecomp-game`;
runtime target `psp-runtime`; oracle frontend `pspref`; cosim target
`psp-cosim`, guard `PSP_COSIM`, coordinator `tools/psp_cosim.py`;
reverse-debug guard `PSPRECOMP_REVERSE_DEBUG`; ports 4390/4391; miss log
`dispatch_misses.log`. A `PSP/` folder is contributed back to
`recomp-template` (CLAUDE.md, PRINCIPLES.md, DEBUG.md, TCP.md +
`DIFFERENTIAL-COSIM-PROPOSAL.md` in the house skeleton) once M2a proves the
shapes.

---

## 8. Remaining risks & open questions

### Parked 2026-08-01 — verified state, with 2026-08-09 burndown updates

Measured or read directly, not inferred. Recorded here because a later reader
would otherwise have to rediscover each one.

- **P0 is open, and the shipping memory ABI is not its output.** The crucible's
  own README states "P0 remains open" and lists eleven items required "before an
  ABI can be frozen". Its ABI-comparison benchmarks (`psp-cache-crucible-bench`,
  `psp-cache-emitted-bench`, `psp-cache-block-lease-bench`) are `add_executable`
  only, registered with **no** `add_test`, so the numbers meant to *choose* the
  ABI are run by hand and can rot without failing a build. The crucible labels
  its own result "compile-time selection evidence, not a final ABI decision",
  and provisionally favours a block-lease design. The ABI in
  `compiled_runtime.h` today is the one-guarded-call-per-access baseline those
  benchmarks measure *against*. The admission tranches below added rows under
  that ABI; they did not freeze it. §5's claim that the ABI "is designed from
  P0's winner" describes intended sequencing that has not happened.
- **One P0 trace class remains absent, and candidate ambiguity coverage is
  narrow.** The 2026-08-09 slice added transactional, pre-effect deoptimization
  for crossing cached scalars, exact one-replay enforcement, nonzero randomized
  differential coverage, and visible benchmark counters. This proves the
  structural fast-path guard inside the configured model; it does not resolve
  provisional geometry/replacement behavior or freeze the ABI. Crucible
  strict/candidate traces cover structural `CacheOperation` visibility and
  deoptimization, not CPU delay-slot or IRQ scheduling; the M0
  interpreter/runtime/captured-dispatcher tests now cover those frontiers
  (one pre-effect barrier, zero CACHE retirement, due-event/eligible-IRQ
  precedence). None of this identifies a CACHE selector or resolves hardware
  cache-state/cross-agent semantics.
- **There is no production build yet, and that is deliberate rather than
  broken.** `recompiler/CMakeLists.txt` and `runtime/CMakeLists.txt` do not
  exist, so the `psprecomp-fw`, `psprecomp-game`, and `psp-runtime` targets the
  root `CMakeLists.txt` requires are absent. This is staged, not rotted: the root
  file checks for each subdirectory file *before* adding it and fails with a
  named `FATAL_ERROR` if full mode is requested without it, and `build.ps1`
  defaults to `PSPRECOMP_FOUNDATION_ONLY=ON`, which is why everything builds and
  the suite passes without touching that path. The project still consists of
  foundation libraries plus tests, with no machine boot loop. A 2026-08-09
  DEV_ORACLE topology probe now owns a locked profile, memory, CPU contexts,
  scheduler, interpreter, watchdog, and non-destructive report for one exact
  three-word sealed input. A separate DEV_ORACLE host-loader session now pins
  the real `icache.prx` raw and canonical relocated identities independently,
  transfers its loaded image through the sealed `MemoryAdapter`, and retires
  31 instructions before the exact unserviced `ThreadManForUser` CreateThread
  import. Its inspection API exposes copied metadata only, and unhandled
  scheduler events reject before effects. These close lifecycle and real-PRX
  pre-execution seams. A separate shipping-core primitive now authenticates and
  atomically admits the source-owned no-import lifecycle PRX into already-sealed
  memory at a scheduler-certified quiescent frontier, recording a fresh module
  instance/epoch. It still does not execute that module or provide resident
  linking, imports, module threads, guest LoadCore, unload/reload, compiled
  promotion, the missing loader-owned `psp-runtime`, or production target
  topology.
- **The first generated-manifest dispatcher bridge now runs, but remains
  test-scoped.** The 2026-08-09 opt-in corpus route imports the generated,
  versioned `cpu_branch` manifest through the data-only registry, verifies it
  against the SHA-256-pinned prepared artifact, and drives
  `SingleMainCompiledDispatcher` beside the interpreter through all nine sealed
  output services. Cycle-keyed checkpoints, exact post-service comparisons,
  identity rejection, budget boundaries, and a faulty-adapter divergence are
  tested. This completes the smallest pre-M1 integration experiment; it is not
  a production machine loop, general manifest discovery path, or whole-corpus
  M1 parity claim. Generated execution is still reached through the corpus
  harness, and broader compiled-tier admission remains open.
- **Trapping ADD/SUB landed, replay verified** (merged from
  `wip/trapping-arith-replay`). The interim failure was a fixture gap rather than
  a defect, and is worth remembering as a diagnostic pattern: the captured fetch
  is only attempted while dispatch is claimed, so a fixture that enabled capture
  without enabling dispatch skipped capture *silently*, the guarded operation
  correctly took its no-capture terminal branch, and the attestation correctly
  refused a capture it had never been handed. Three components each behaving
  correctly produced a failure that looked like a defect in the newest one.
  The attestation's overflow re-derivation is defence in depth, not the sole
  barrier: mutation testing shows removing it survives, because the
  attested-reason check already blocks every externally reachable path.
- **Two decisions await a human.** `BREAK` in a branch delay slot is a
  block-shape question, not missing machinery — the runtime already sets `EPC` to
  the owning branch and `Cause.BD`. The 128-instruction block bound blocks one
  real, complete function whose terminal sits nine words past it; the window and
  the bound must move together.
  Both were resolved on 2026-08-21: delay-slot SYSCALL/BREAK are admitted by the
  general grammar (SYNC stays refused as a delay by design), and the bound moved
  to 256 across all seven literal copies, clearing the one predicted root.
- **The 128 bound, costed.** It is six independent literal copies, not one shared
  constant: `c_emitter.cpp` at the `kMaximumInstructionCount` definition, its
  rejection message, the prefix planner's growth cap and its `needs_more_words`
  arithmetic; `rooted_block_planner.cpp` in both the root and child window
  computations; and `tools/baremetal/block_topology_census.py` in Python, which
  cannot share the C++ constant. It is **not** ABI-visible — neither
  `PspCompiledBlockV1` nor `PspCompiledExitV1` carries an instruction count — so
  this is a constant change, not a struct bump. Nothing in the emitter is sized
  per-instruction, so there is no overflow risk; generated functions simply get
  proportionally longer. Three tests pin it, including whole-corpus aggregate
  counts in the Python census test that must be regenerated rather than
  hand-edited. Measured payoff: **exactly one additional plannable root**, since
  the only other window-exhausted root is a placeholder blob no bound reaches.
  Recorded so the decision is made against the real number rather than an
  intuition that it unlocks a class of functions.

1. **P0 outcome unknown** — if no fast path survives the crucible, the
   fallback is region-scoped strict modeling (scratchpad/kernel RAM strict,
   user RAM protocol-fast with deopt guards); that trade is decided by
   measurement, not assumption.
2. **MMIO breadth before M2b** — the amount of device modeling real Init
   demands is discovered, not known; JPCSP-LLE traces bound it. Mitigation:
   M2a is deliberately pre-Init.
3. **VFPU spec gaps** — the corpus is incomplete; budget a PSPLink
   test-vector campaign when M1 prefix/denormal tests surface holes.
4. **GE remains the long pole after M4b** — M4c/M4d are the elastic phases;
   scope-cut policy applies (test-subset rasterization first).
5. **ME documentation sparsity** — real-hardware traces are the only
   trustworthy oracle for ME timing; keep ME work behind the standard
   pipeline so fidelity is incremental.
6. **Savedata/DRM per-console material** — n64lle sanctioned exception
   (auto-pass computing honest values), each instance documented.
7. **64 MB models / PSP Go / 6.60** — explicitly deferred (D0).

---

## 9. Reading list

- Family: `psxrecomp/psxrecomp` — `docs/EXECUTION_MODEL.md`,
  `docs/ARCHITECTURE.md`, `CLAUDE.md`, `docs/overlay-recompilation-design.md`,
  `docs/internal/COSIM_ORACLE.md`, `docs/internal/FAITHFUL_TIMING_PLAN.md`,
  `TCP_COMMANDS.md`; workspace `SLJIT.md` (retirement reasoning);
  `recomp-template` — `PRINCIPLES.md`, `DISCOVERY-ALIASING.md`,
  `DIFFERENTIAL-COSIMULATION.md`, `DIVERGENCE-INSTRUMENTS.md`,
  `ENHANCEMENTS.md`, `NES/` (house style);
  `gcnrecomp/docs/DYNAMIC-CODE.md`; `n64recomp` `COVERAGE.md` +
  `FRAGMENT_TIERS.md`; `ndsrecomp` `PRINCIPLES.md` +
  `docs/scheduler_design.md` + `docs/dispatch_architecture.md`;
  `segagenesisrecomp` `COSIM.md` + `m68k_interp.h`; `snesrecomp`
  `docs/MULTI_TIER.md` + `docs/TRIPWIRES.md`; `n64lle` `HANDOFF.md` +
  `docs/COSIM_PROTOCOL.md`; `xboxrecomp/ARCHITECTURE-REVIEW.md`;
  `cdirecomp` (OS-9 module/syscall model).
- External: uOFW (6.60 kernel decompilation + loader/loadcore docs);
  pspautotests (esp. cpu/, kernel/, gpu/ trees); JPCSP source (LLE boot,
  syscall exception model, ME notes); PPSSPP (VFPU hardware-test docs, JIT
  prefix handling, SoftGPU as comparison target); PSPSDK headers + NID
  databases; libkirk lineage; PSPLink.

---

## Appendix A — review provenance

External design review conducted 2026-07-13 in the ChatGPT "Recomp" project
(two rounds, Extra High reasoning, web/GitHub-sourced). Round 1 identified
the five structural corrections (cache visibility, machine profile,
segment-vector relocation, ME profile, syscalls-as-exceptions) plus the
milestone restructure and the JPCSP-LLE/pspautotests oracle additions.
Round 2 froze: line-accurate cache as the authoritative model with epochs
as acceleration only (P0 crucible mandated before ABI freeze); the M0
pspautotests gate and three-level decoder gate; the
template-plus-specialized-instance Layer B architecture with firmware-wide
AOT as cache prewarming; and named the fast-cache assumption as the
project's single riskiest, to be prototyped first.

---

## Appendix B — Required inputs (Bill of Materials)

Everything the project consumes end-to-end, by source. Three classes:
**[USER]** you must supply (physical/legal blocker — never committed);
**[FETCH]** open-source, gathered into gitignored `refs/`;
**[MAKE]** written or generated by us. Status as of 2026-07-13.

### B.1 User-supplied blockers — the only things that gate progress

- [x] **6.61 firmware — SATISFIED via the official Sony updater** (preferred
      over a console `flash0` dump: version-exact, model-agnostic, publicly
      distributed). Source: `661.PBP` = "PSP™ Update ver 6.61" updater
      (verified via PARAM.SFO). Extracted 2026-07-13 with `pspdecrypt` (see
      B.2) to `dumps/firmware661/out/` (gitignored, 456 files / 54 MB):
  - [x] `F0/kd/*.prx` — 188 kernel modules. Boot-critical set all present
        (sysmem, loadcore, exceptionman, interruptman, threadman, dmacman,
        systimer, iofilemgr, `memlmd_01g`, modulemgr, init, `loadexec_01g`),
        plus `ge.prx`, `me_wrapper.prx`, UMD stack (isofs/umd9660/umdman/
        umdcache), media (mpeg*/sc_sascore/libatrac3plus).
  - [x] `F0/kd/pspbtcnf.bin` — 01g boot config (+ per-model 02g–11g
        variants). The M2 module list is derived from this, not hardcoded.
  - [x] `PSARDUMPER/kkeys_nandipl_01g.bin` — per-model NAND IPL keys
        (bonus; supports the opt-in full-boot path).
  - NOTE: the updater ships all models' per-model modules
        (`display_01g`…`_11g`, `codec_01g`…, `memlmd_01g`…); we select the
        `_01g` variants per D0. VSH/font/data dirs are present but empty in
        the updater (user-config; synthesized, not needed for LLE boot).
        Firmware bytes remain gitignored (D14).
- [ ] **[USER, DEFERRED to M5] One commercial UMD dump (ISO/CSO)** — a
      well-behaved title that renders before requiring full ME media
      playback (M5b gate). Provides the encrypted `EBOOT.BIN`, ISO9660 fs,
      `PARAM.SFO`. **Gated behind the full firmware stack** (its EBOOT is
      KIRK-decrypted and loaded by the recompiled kernel loader — needs
      M2 kernel boot + M3 loader + M4 GE first), so it is NOT an early
      dependency. The first headline milestones (P0→M4) use only firmware +
      homebrew; the project is explicitly fine with no commercial game
      until M5. Place under `dumps/games/` (gitignored) when the time comes.
- [ ] **[USER, AVAILABLE AFTER PREPARATION] Real PSP-1000 + PSPLink** — the
      physical device is confirmed and its XMB reports 6.60 ME-1.6. That CFW
      now connects through PSPLink 3.2.1 and `libusb0`; the transport record is
      captured, while a known-payload PRX round trip and exact profile digest
      remain pending. It is not an exact 6.61 firmware boot oracle or a global
      blocker. Existing corpora and independent emulators permit work on
      represented surfaces, but do not waive hardware gates for uncovered
      semantics. `docs/HARDWARE_ORACLE.md` remains authoritative.
- [ ] **[USER, optional] Pre-IPL dump (~4 KB, 01g) + NAND/IPL** — only for
      the opt-in full-boot validation path (M1.5). Default synthetic handoff
      does not require it.

### B.2 Open-source references — fetched into `refs/` (gitignored)

- [x] **[FETCH] uofw** — `refs/uofw` (11 MB). 6.60 kernel decompilation +
      `src/{ipl,kd,kirk,preipl}` — boot chain, kernel modules, KIRK, and
      pre-IPL notes all present. Discovery/boot-chain annotation. (M0/M2)
- [x] **[FETCH] pspautotests** — `refs/pspautotests` (153 MB). M0 CPU corpus
      confirmed present: `tests/cpu/{cpu_alu,fpu,lsu,vfpu,icache,crash}`;
      kernel/gpu trees for later. First-class gate input. (M0–M4)
- [x] **[FETCH] pspsdk** — `refs/pspsdk` (7 MB). SDK headers, NID names,
      homebrew samples (source for M3/M4 test binaries once a toolchain
      exists).
- [x] **[FETCH] ppsspp** — `refs/ppsspp` (145 MB, no submodules).
      Visible-surface oracle source, `Core/MIPS/MIPS*VFPU.*` +
      JIT prefix handling, SoftGPU as GE comparison. GPL, dev-only, never
      linked into a shipping build. (M1/M4/M5)
- [x] **[FETCH] jpcsp** — `refs/jpcsp` (243 MB). LLE boot-trace oracle:
      documented 6.61 firmware boot, syscall-exception model, ME notes.
      GPL, dev-only. (M1.5/M2)
- [x] **[FETCH] pspdecrypt** — `refs/pspdecrypt`, built to
      `pspdecrypt.exe` (gcc/MinGW, `-lz -lcrypto`). Decrypts PRX/PSAR/PBP/IPL
      and extracts firmware updaters; used to produce the B.1 firmware tree.
      **Bundles `libkirk`** (AES/SHA-1/ECDSA/bn/ec/kirk_engine + amctrl) —
      the clean-room KIRK reference the B.4 [MAKE] item builds on.
- [ ] **[FETCH] NID → name database** — sourced from uofw/ppsspp/jpcsp/pspsdk
      trees above (no single canonical repo; assembled at M0).
- [ ] **[FETCH] PSP hardware documentation** — PSP developer wiki / PSP-SPX
      equivalents (memory map, cache geometry, GE registers). Reference,
      not a build input.

### B.3 Toolchains — installed on the dev machine

- [x] **host C/C++**: gcc (MinGW), cmake, ninja, make, git — present.
- [ ] **tcc (TinyCC)** — the toolchain-free shard tier (D2/D11). Build or
      vendor; bundled beside shipping binaries. Absent — to install.
- [x] **pspdev / PSP toolchain (mips-allegrex gcc + PSPSDK)** — an exact
      Linux/amd64 `pspdev/pspdev:v20260701` container manifest and its PSPDEV /
      PSPSDK source revisions are pinned in
      `tools/psp/m4a_fixtures/toolchain.lock.json`. The source-owned
      no-import lifecycle and CPU framebuffer-writer fixtures reproduce under
      that digest without installing a host toolchain. This provides build
      tooling; it does not provide display MMIO/timing, PSP service behavior,
      or a rendered frame.
- [ ] **rabbitizer** (MIPS disassembler) — decoder-parity differential
      audit (family uses it). Absent — vendor into `recompiler/lib/`.
- [ ] **Ghidra + MIPS** — RE/annotation (template `GHIDRA.MD`). Absent —
      optional, install when hand-RE is needed.

### B.4 Written / generated by us — no external dependency

- [ ] **[MAKE] Clean-room KIRK implementation** — AES/SHA-1/ECDSA/key-derive
      device. **Reference in hand:** `refs/pspdecrypt/libkirk` (draan
      lineage) already decrypts 6.61; the runtime KIRK device adapts it as a
      scheduled MMIO device (D3 cache-visible, interrupts, DMA). Public
      command keys baked in; no console-unique keys, no committed keys (D14).
      (M1.5)
- [ ] **[MAKE] Bare-metal test harness** — extracts pspautotests CPU
      payloads to run pre-kernel (M0), then through compiled/cosim (M1).
- [ ] **[MAKE] Homebrew test binaries** — hello-world PRX (M3),
      framebuffer-blit (M4a), GE cube (M4b): buildable with pspdev or
      downloadable prebuilt. No licensing issue. Source-owned no-import
      lifecycle and CPU-only framebuffer-write seeds now build reproducibly;
      the framebuffer seed also executes through the opt-in admission lane to
      its post-store VRAM boundary with cache/VRAM witness coverage and a
      latched deterministic PPM over physical VRAM. It still neither performs
      nor claims a display-buffer swap. Import execution and the display/GE
      fixtures remain open.
- [ ] **[MAKE] Memory Stick image** — a host directory / FAT image standing
      in for the stick (savedata). Generated, not obtained.
- [ ] **[MAKE] The recompiler + runtime + P0 crucible** — this project.

### B.5 Legal / sensitivity note (D14)

Never committed to any repo: firmware bytes, decryption keys (incl. public
KIRK keys — kept in code, not as data files), and game content. `.gitignore`
excludes `dumps/`, `*.prx/*.bin/*.iso/*.cso/*.pbp`, `flash0*`, key/idstorage
patterns, and `refs/`. The user supplies all dumps locally; the repo carries
only transforms and code.

**Net blockers on the critical path (updated 2026-07-16):**
- ~~firmware~~ — **SATISFIED** (6.61 updater extracted; → M1.5 unblocked).
- real PSP + PSPLink — **PHYSICALLY AVAILABLE; PREPARATION PENDING.** It is
  not a global blocker. Exact rows or gates wait only at the thresholds in
  `docs/HARDWARE_ORACLE.md`; unrelated work continues.
- ~~commercial UMD~~ — **DEFERRED to M5** (gated behind full firmware boot).
- **No global external blocker prevents continued P0→M4 work.** Named
  hardware-specific acceptance gates remain. All of B.2 is fetched;
  the pspautotests conformance payloads are prebuilt (no toolchain needed
  to *run* them). B.3/B.4 are install/build tasks; the pspdev toolchain is
  needed only to *build new* homebrew (M3/M4), and many samples are
  downloadable prebuilt.
