# PSPrecomp

PSPrecomp is a game-agnostic PSP static recompilation framework: Allegrex guest
code is decoded and emitted as C, then linked to a faithful low-level PSP
runtime. The baseline runs the user's real PSP 6.61 firmware for the PSP-1000;
it does not replace the kernel with per-service host calls.
The user also has a PSP-1000 running 6.60 ME-1.6 connected through PSPLink
3.2.1. Transport readiness is captured; semantic results remain barred until
a reviewed metadata payload pins the remaining profile fields. This device
does not silently stand in for 6.61 firmware-specific boot traces. It is not a
global blocker: unresolved hardware questions, software-only fallbacks, and
the exact ask-again trigger are tracked in `docs/HARDWARE_ORACLE.md`.

The current implementation begins with P0, the cache-coherency crucible, and
the M0 executable machine specification. `PLAN.md` is the plan of record.
`CLAUDE.md`, `PRINCIPLES.md`, and `DEBUG.md` define repository and investigation
rules.

## Build and verify on Windows

```powershell
.\build.ps1
```

The script selects one native MinGW CMake/CTest/Ninja installation, stops on the
first failing command, and treats an empty CTest inventory as an error. Override
the CMake executable with `-CMakePath` or `PSPRECOMP_CMAKE` only when all three
native tools live together.

The current scaffold defaults to `PSPRECOMP_FOUNDATION_ONLY=ON`: the complete
runtime and recompiler report `NOT_PRESENT` honestly while policy,
documentation, P0, and the partial M0 executable-specification components
build. Set `PSPRECOMP_BUILD_M0_SPEC=OFF` only for a deliberately reduced policy
or P0 build. Once the required full targets exist, `.\build.ps1 -Full` requires
`psprecomp-fw`, `psprecomp-game`, and `psp-runtime` and fails if any is absent.

The M0 components currently include the locked profile and address map, a
partial declarative Allegrex table whose uncovered selectors are marked
`incomplete`, a pre-kernel PRX/corpus input boundary, and an initial
shared-decoder interpreter/event scheduler. One hundred fifteen scalar, HI/LO,
multiply/divide, control-flow, scalar-memory, raw COP1/VFPU transport,
VFPU prefix-producer, strict CP0/ERET, `SYSCALL`, and `BREAK` rows have explicit generated
execution bindings; every
other row still fails closed at the execution gate. The runtime Main-RAM
corpus census now classifies 351,614 of 352,896 words as executable; raw `MFC1`/`MTC1` and
`LWC1`/`SWC1` transport moved 1,229 words from unknown to executable and left
2,473 unknown, then correcting the hardware-proven `SEB` low bit moved 105
more and left 2,368 unknown. Main-only raw `MFV`/`MTV`, `LVS`/`SVS`, and
aligned transactional `LVQ`/`SVQ` then moved 674 words and left 1,694 unknown.
The distinct four-word `VWB.Q` family is recognized but remains unimplemented,
leaving 1,690 unknown and four recognized-unimplemented words.
Raw `MOV.S` copies add 292 executable words without host floating-point
semantics, leaving 1,398 unknown and the same four gated `VWB.Q` words.
Hardware-pinned FCR reads, ignored FCR0 writes, and `BC1F/T/FL/TL` move 52
more words to executable and leave 1,346 unknown. `CTC1 FCR31` remains
non-executable until floating-point exception code 15 and write-before-trap
ordering exist.
Strict decoding now classifies its five words, 42 boot-critical `MFIC/MTIC`
words, and 364 partial-quad VFPU words as recognized-unimplemented. The totals
therefore leave 415 explicitly gated. Exact `VPFXS`/`VPFXT`/`VPFXD`
producers move another 68 words into executable raw pending-prefix state,
leaving 351,614 executable and 867 unknown; no blocked family is counted as
runnable. Prefix consumers remain fail-closed until apply/consume semantics
land.
The scheduler now admits generic MIPS interrupt exceptions as a distinct
zero-cost boundary: due events settle first, Cause.IP is gated by
Status.IE/EXL/ERL/IM, and eligible Main/ME cores enter ExcCode 0 in stable
order without consuming an instruction or guest cycle. PSP INTC routing,
acknowledgement, and `MFIC/MTIC` state/latency remain deliberately unmodeled.
Status.KSU is now the sole privilege authority: EXL/ERL force effective kernel
mode while preserving the base KSU for return, and unsupported encodings reject
before fetch, scheduling, memory, or cache effects. Exact shared Main/ME CP0
rows read Status, Cause, EPC, PSP EBase, and ErrorEPC, write only EPC/ErrorEPC,
and execute full ERL-priority `ERET`. Count and PSP-specific Status/Cause/EBase
write masks remain execution-gated. Exact Main-core `CFC0/CTC0` encodings now
recognize all 32 control indices as non-executable. Locked 6.61 firmware plus
uOFW establish the family and its bulk context save/restore use, but not reset
values or special-register semantics; ME remains profile-gated. The 14-PRX
census contains neither form, so the burndown totals do not change.
The six
byte/halfword memory bindings moved exactly 10,803 words out of metadata-only
status, and the four hardware-oracled unaligned word merges moved another 88.
The SPECIAL3 bitfield and
scalar-transform bindings moved 777, and breakpoint-exception binding moved the
final 977 `BREAK` instances. No decoded word remains metadata-only. `SYSCALL`
has no words in this exact 14-PRX census, so its guest COP0 exception binding
did not affect those totals.
The PRX loader now accepts canonical sectionless firmware ELFs and explicitly
selected ordinary-loadcore or early-reboot `PT_PRX_RELOC2`, including signed
compressed offsets and unaligned destinations. Its optional locked-dump gate
relocates all 288 6.61 firmware PRXs and preserves the 44 no-entry sentinels.
Independent decoders pin SysMem's 2,952 and LoadCore's 1,341 reboot
relocations, exact relocated hashes at caller-selected bases, and module-info
inventories. Across all images the loader inventories 753 export libraries
(15,072 functions and 866 variables) plus 2,868 import libraries (26,590
functions and 526 variables). The guest-only function linker applies
LoadCore-compatible name/version/NOLINK/privilege selection and direct,
syscall, missing-NID, and weak-unresolved stub shapes without a host NID
service table. A stateful 4096-slot guest table now reproduces LoadCore's
Count-derived padding and rotation, first-fit allocation, target masking and
link-time unmasking, and non-clearing coalesced release. Typed reboot `a3` and
Count inputs derive the exact boot seed with 32-bit wrap; a live Count-source
path performs both later reads in firmware order, including on zero-function
and no-fit requests. Allocation handles are generation-safe and bound to the
exact ordered resident targets before any guest mutation. The resident registry
now owns stable normalized export copies,
uses LoadCore's exact signed-byte 128-bucket hash and head insertion, applies
existing-WEAK version rules, and releases registry-owned syscall reservations
through generation-tagged handles. Durable function clients now retain exact
guest import-table identities and importer ownership, attach to resident-local
chains, queue accepted weak misses, retry on matching registration, migrate
from upgraded weak providers, explicitly unlink to `JR RA; NOP`, and reproduce
weak-first partial release without older-provider fallback. The modeled
upgrade failure order can intentionally leave detached clients orphaned, as in
LoadCore. An owned nonthrowing sink now emits LoadCore's exact all, data-all,
range, and data-range callback families for each function-client lifecycle
path, including no callback on explicit unlink. Connecting those semantic calls
to runtime cache/translation state is now implemented by a pre-execution
installation context: attached PRXs relinquish their segment vectors, linker
writes enter the main CPU's cached `MachineMemory` view, and static-boot versus
dynamic callbacks lower to exact whole-cache or range operations. Variable
clients implement 6.61's zero-terminated type-2,
type-5, and type-6 relocation programs, including extended import records,
the distinct raw/effective variable counts, grouped-HI behavior, two-pass soft
failures, and the real ThreadMan/InterruptManager golden. Lifecycle integration
preserves the firmware's asymmetric behavior: migration adds without removing
the prior provider, explicit unlink leaves variable deltas intact, and weak
release subtracts the current provider even when a syscall link skipped the
corresponding add.
The complete potential-provider graph has no strong unresolved
function imports; 26 weak optional imports remain.
The runtime Main-RAM path now uses AddressMap translation, cached/uncached
aliases, physical device access,
and independent functional I/D cache state. It matches the independent P0
strict oracle over 100,000 randomized actions. The real prebuilt
`cpu/icache/icache.prx` smoke test executes 31 instructions through this path,
including three hardware-derived branch-likely decisions, and stops at the
unbound `ThreadManForUser:446D8DE6` CreateThread stub with its exact guest
arguments intact. The raw `jr ra; nop` import stub is not executed. The
pspautotests inventory explicitly lists this test as not working on real PSP
hardware, so it is an emulator/JIT compatibility corpus rather than a cache
hardware oracle. A separate direct test-main slice retires 11
instructions and stops at `UtilsForKernel:C2DF770E` with the exact
`sceKernelIcacheInvalidateRange(0x0881e384, 0x1000)` arguments; it deliberately
bypasses the unresolved thread services and does not dispatch the cache import.
An executable dynamic-code probe separately proves that I-cache invalidation
alone cannot expose a Main-CPU dirty D-cache write, while D-cache
writeback/invalidate followed by I-cache invalidation executes the replacement
instruction.
The memory path now also owns one 2 MiB physical VRAM backing. CPU and device
accesses share the primary and second linear views through the existing
cache-visibility contract; both swizzled views remain fail-closed. A narrow
software scanout converts a validated 480x272 ABGR8888 framebuffer to
deterministic binary PPM bytes. Its integration fixture retires a six-word
Allegrex loop for 783,360 instructions, writes all 130,560 pixels through the
uncached VRAM view, and checks every VRAM and scanout pixel against an exact
oracle. Its FNV value remains diagnostic only. This is an interpreter vertical
slice, not the M1 compiled tier or the M4a display-controller gate.
Scratchpad/MMIO/boot-ROM behavior, display MMIO/latching/timing, additional
pixel formats, the evidence-pinned ME memory profile,
VFPU control/prefix-consumer/arithmetic state, remaining ISA/COP state, devices, and
full expected-output execution are still absent, so the M0 exit gate remains
open.

The first pre-M1 compiled checkpoint emits that exact six-word loop as a real
C11 object with immutable normal, delay-taken, and delay-fallthrough artifact
entries. Generated code no longer owns a parallel CPU layout or memory
callback: it performs checked calls into the compiled runtime, which stages and
retires effects against authoritative `CpuState`, `MachineMemory`, instruction
timing, budgets, content, and provenance. The complete frame matches the
interpreter across current CPU/COP/FPU/VFPU state, physical VRAM, and exact
deterministic binary PPM scanout bytes. The differential executable optionally
writes the compiled PPM only after every rejection probe passes; its no-argument
CTest remains side-effect free. Rejection tests cover internal budget/event
fallback, both delay resumptions, stale
content and provenance, fetch/store faults and host exceptions, and malformed
delay state under MSVC and MinGW. The artifact still recognizes only this
synthetic `SW` + three `ADDIU` + `BNE` + NOP topology, uses empty fixture
identity, and lacks a general dispatcher, compiled guest exceptions, exact
replay, or the final P0 memory ABI. This does not change the interpreter census
or claim M1.

The next pre-M1 checkpoint gives that compiled runtime its first production
cached-store block lease. `MachineMemory` grants exclusive opaque dispatch
ownership and hit-only authorization for one already-resident Main-RAM D-cache
line, bound to the live core, effective privilege, invocation, exact cache
identity, and nonwrapping generation. A separately generated four-`SW` C block
is required to use one authorization, three same-line reuses, four atomic lease
commits, and zero generic stores; a real-memory differential matches the
interpreter's complete CPU state, D-cache values, dirty-backing isolation, and
retirement. Cache/device/snapshot and scheduler event/interrupt barriers revoke
before effects, including rejected-hook exact retry. MinGW and MSVC each pass
all 28 registered tests. This still lacks the general dispatcher, precise
replay, call/mapping/core-handoff barriers, load/fetch leases, specialized
region paths, and full compiled corpus cosim, so P0, M0, and M1 remain open.

Dispatch discovery now also has a sealed, selection-only registry. It owns
deep-copied artifact spans and exact core/control/provenance keys, returns only
stable integer implementation IDs, permits explicit same-artifact delay-entry
aliases, and rejects ambiguous cross-artifact overlap. It intentionally does
not invoke generated code yet. Registry misses can later use the interpreter
floor before fetch; post-fetch compiled exits remain structured and unreplayed
until a one-shot captured-fetch handoff preserves exact I-cache/LRU behavior.
The resulting 29-test registered suite passes under both MinGW and MSVC.

The next dispatcher slice adds a versioned data-only generated manifest and a
generated integer-ID invocation switch. Manifest import and binding require
the exact artifact, core, provenance, spans, entry frontiers, and IDs used by
the runtime entry descriptors; the registry itself remains pointer- and
callable-free. A single-Main outer dispatcher now pumps scheduler boundaries,
uses one authoritative interpreter instruction only for safe pre-fetch
nonmatches, invokes compiled hits with fresh runtime authority, and rejects
any continuation that is malformed or not fully quiescent. The actual emitted
framebuffer manifest/switch runs through this path over `MachineMemory` with
full CPU-state and complete-VRAM parity. Fetches on capable memory now retain
one opaque success-or-failure ticket for supported-instruction fetch faults,
exact content mismatches, equal-word unsupported controls, and equal-word
controls encountered in a delay slot. The dispatcher completes the accepted
outcome through the interpreter's shared fetch-failure or post-fetch body
without fetching twice.
Acceptance atomically validates the exact output, owner/token, original full
`CpuState`, address, provenance, retirement, and cycle frontier before
releasing dispatch/store authority. Replay happens before the next event pump;
unsupported memory and pre-fetch decode/gate/likely rejects remain terminal.
Rejection probes cover stale/foreign state, malformed output, intervening
access/lease/barriers, double use, replay faults, and a throwing replay after
an earlier compiled retirement. Captured instruction-bus/address faults,
`SYSCALL`, and delay-slot `JR` probes preserve exact exception/fault accounting
and event order. Authoritative `MachineMemory` fetch-fault parity and a real
captured `SW` both compare complete CPU/RAM/VRAM state. The 30-test registered
suite passes under MinGW and MSVC; dual-CPU handoff, universal
fetch-before-decode precedence, remaining post-fetch replay,
calls/imports/mapping barriers, dynamic shards, and full compiled corpus cosim
remain open.

The first cycle-keyed same-process cosimulation checkpoint now compares the
interpreter before the compiled engine at each exact Main-CPU cycle frontier.
It covers complete current Main/ME CPU state and a non-destructive canonical
snapshot of physical RAM, VRAM, all configured functional cache state, and
memory-control/profile identity. Domain-separated SHA-256 digests accelerate
mismatch classification, while exact retained canonical bytes decide equality
and identify the first differing physical address or serialized cache/control
offset. Known-equal, injected
register, injected memory, and protocol-order gates are all exercised;
the first failure latches. Both toolchains pass all 31 registered tests. This
is the initial in-process checkpoint contract, not yet incremental dirty-memory
hashing, an external coordinator/schema transport, full compiled corpus cosim,
or an M1 claim.

The first real hash-pinned compiled corpus block now comes from
`cpu_branch.prx`, not a synthetic word array. A DEV_ORACLE preparation seam
accepts only the artifact path, verifies the registry's exact size/raw SHA-256,
loads and relocates the PRX, pins the complete canonical relocated-image
SHA-256, installs/seals `MachineMemory`, and returns only the registered
eight-word test-main block and exact initial provenance. The shipping emitter
lowers its decoded `ADDIU`/`SW`/`ADDU` body, relocated `JAL 0x08804340`, and
architectural NOP delay slot through the existing compiled-runtime ABI. At
budget seven, compiled and interpreter states agree on the live delay frontier
and link register; at budget eight they agree at the call target across complete
CPU and canonical RAM/VRAM/cache/control state. Distinct input registers prove
all four dirty stack stores, and a live relocated-JAL mutation proves exact
captured-fetch replay. Both toolchains pass all 32 registered tests. This is one
real basic block, not the full 191-instruction/9-output-call compiled fixture,
general call dispatch, full corpus cosim, or M1.

Selected compiled instructions now fetch/capture and compare the live word
before semantic decode, execution gating, likely-control rejection, or timing
lookup. Fetch faults therefore beat malformed expected words, and live content
mismatches beat expected-word decode decisions. With capable memory, the
existing one-shot handoff replays the exact fetched outcome without a second
I-cache access, including equal unknown/gated/likely words; without capture,
the post-fetch semantic exit remains terminal. Entry identity/provenance,
budget, exhausted-cycle, and due-event checks deliberately remain pre-fetch.
Both toolchains pass all 32 tests, including explicit precedence, ticket
cleanup, and branch-likely replay probes. This closes universal semantic
fetch-before-decode ordering, not general post-fetch replay, dual-core
dispatch, call/import/mapping barriers, full corpus cosim, or M1.

The captured handoff now reaches one generated-body fault: a misaligned `SW`
detected before any data-memory access. Replay is admitted only when the store
size and effective address exactly match the fetched instruction and live base
register. Staged generated writes are discarded, the interpreter consumes the
retained word without another fetch, and normal/delay-slot exception state plus
canonical cache/memory state matches exactly. Captureless memory remains
terminal. A fail-once aligned-store probe makes exactly one store attempt and
never replays, so this is not a claim for generic data faults or arbitrary body
rollback. Both toolchains continue to pass all 32 registered tests.

The real `cpu_branch` compiled prefix now continues through the exact
11-instruction `test_jal` entry block at `0x08804340..0x0880436c`, for 19
compiled instructions across two independently registered guest blocks. Its
three stack stores, cached `LW`, relocated `JAL`, and non-NOP `ADDIU` delay
slot match the interpreter at cumulative budgets 14, 15, 17, 18, and 19 over
complete CPU and canonical memory/cache state. The delay slot intentionally overwrites
the architectural link with `ra=2`; a live mutation to `ra=3` proves exact
captured-word replay after ten new compiled retires; live `LW` and JAL
mutations localize their earlier replay frontiers. The combined scalar-LW
runtime operation also permits only the precisely attested pre-memory
misaligned AddressErrorLoad path to replay. This does not compile the target at
`0x08804378`, the first output call, the remaining 172 instructions, general
calls/delay slots/loads, or M1.

An eight-instruction third block now continues from `0x08804378` through the
JAL delay slot at `0x08804394`, reaching the first output boundary at
`0x08808028` after 27 cumulative retires. Exact relocated `LUI`/low-ADDIU
address materialization, the cached `a1=2` load, and the linear `ADDU` delay
slot use the existing runtime operations. Strong checkpoints at budgets
22/23/25/26/27 and live LUI/ADDIU/JAL/delay mutations match the interpreter.
The block deliberately stops at the boundary: no output bytes or semihost call
are serviced by the compiled dispatcher, and 164 fixture instructions remain.

The next dispatcher/corpus integration services that exact first boundary
without broadening it into a caller-controlled host policy. Due events,
interrupts, topology checks, and exact budget exhaustion retain precedence;
an observed `0x08808028` boundary then formats 24 bytes from the pinned first
format and live arguments. The canonical state emits
`jal: ra order: 00000002\n` once and resumes at `0x08804398` with
`v0=24` at the unchanged cumulative cycle 27. Full CPU and canonical
memory/cache cosim matches before service, after service, and after one resumed
instruction. The remaining 164 instructions and later output calls are still
open.

P0 currently includes an emitted C ABI prototype with per-access guarded
sites and a provisional cooperative block lease. The lease authorizes an
already-resident cache span once, then permits lexically dominated accesses
while the dispatcher guarantees that no device, CPU, cache, scheduler, or
mapping event can intervene. Its narrow Release benchmark uses fixed C symbols
with 1, 4, and 16 static accesses and strict fail-closed controls. GCC results
show a crossover: the lease loses for one access and wins for four and sixteen,
while growing the measured fixed symbols by about 1.6x in aggregate. This
now drives a provisional compile-time hybrid: one access retains its site;
four and sixteen proven same-line, barrier-free accesses use the lease. The
hybrid has separate fixed C symbols and strict/fail-closed controls. Scheduled
event delivery now has a tested lease-revocation barrier, but that narrow path
is not an ABI selection: dispatcher/call/cache/mapping/other-CPU barriers,
region paths, real emitted workloads, code-size budgeting, and the
compiler/toolchain matrix remain open.

The independent MSVC Release run passes the same controls but reverses the
one-access timing: its lease is modestly faster there as well as at four and
sixteen accesses. The GCC-derived hybrid remains deliberately visible in that
lane to expose this disagreement; toolchain-aware selection and the code-size
budget must be resolved before the ABI can be frozen.

Every build runs the unfinished-code lint and clean-room purity audit.
First-party targets link `psprecomp::warnings`; vendored code does not inherit
that warning contract.

The script deliberately does not use the devkitPro MSYS CMake earlier on
`PATH`; that executable rewrites source paths for its POSIX environment and
cannot drive the native MinGW/Ninja pair correctly.

## Repository boundaries

- `recompiler/`: `psprecomp-fw` and `psprecomp-game`, shared decoder, discovery,
  PRX templates, and C emission.
- `runtime/`: `psp-runtime`, machine state, CPU engines, scheduler, memory,
  devices, dispatch, and observability.
- `tools/`: deterministic developer tools, P0 crucible, regeneration,
  cosimulation coordinator, and external oracle frontends.
- `docs/`: stable architecture contracts.
- `tests/`: CTest integration and policy/conformance tests.
- `generated/`: ignored products of the user's local firmware/game inputs.

Firmware, games, keys, emulator source trees, and other restricted inputs stay
outside this Git repository as described by `PLAN.md` D14.
