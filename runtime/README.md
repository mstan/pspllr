# Runtime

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
future `psp-runtime`: it provides CPU state, a fail-closed interpreter for 119
generated execution bindings, and a deterministic two-timeline scheduled-event
loop. Its initial shipping memory target provides one 32 MiB Main-RAM backing
and one 2 MiB VRAM backing, AddressMap-driven cached/uncached aliases, physical
device access, and separate functional I/D caches. VRAM currently exposes only
the primary and second linear views over the same bytes; the swizzled views
reject before effects. The default refuses ME access because ME geometry and
replacement evidence are not pinned; tests opt into a visibly provisional ME
profile only to prove structural independence. Scratchpad, MMIO, boot ROM,
display-controller state/timing, complete CPU state/ISA, dispatch, and all
other resynchronization barriers are still outstanding.

`runtime/src/display` contains the first display vertical slice: a pure,
deterministic 480x272 ABGR8888-to-binary-PPM scanout with strict stride and
bounds validation. A test executes a tiny Allegrex framebuffer writer through
the interpreter and scans out its physical VRAM result. The exact generated
six-word compiled slice now produces byte-identical PPM output and can export
that validated artifact on explicit request. This does not claim a window
presenter, display MMIO, vblank timing, general compiled corpus parity, or GE
rasterization.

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
