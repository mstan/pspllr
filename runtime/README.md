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
future `psp-runtime`: it provides CPU state, a fail-closed interpreter for 115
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

Within that selected-instruction path, the compiled runtime now always performs
the one live fetch and exact word comparison before decode, execution gate,
likely-control rejection, or timing lookup. A retained ticket is owned before
any post-fetch semantic work, so faults, mismatches, unsupported equal words,
and cleanup cannot double-fetch or leak dispatch authority. Protocol,
identity/provenance, PC, budget, exhausted-cycle, and due-event checks remain
pre-fetch by design.

The first eligible generated-body exit is an attested misaligned `SW`. Its
captured ticket survives only pure register reads/staging, and only when the
generated size/address equals the fetched instruction's live effective address.
The AddressError exit occurs before any memory capability or data access; replay
discards staging and preserves exact normal/delay exception state. Aligned
stores abandon the ticket before memory work, so generic store faults, host
failures, and protocol/authority exits remain terminal and are never retried.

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
`cpu_branch` reaches its sentinel in 191 instructions and matches its 239-byte
oracle exactly. Neither lane emulates imports, CRT, or kernel services, and the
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
identity with implementation 301. A combined `LW` data access and linear
retirement preserves cache-access ordering without forwarding a test-owned
value. Together the blocks cover the first 19 executed instructions; the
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
is observed between compiled invocations, not inside a generated block. This
remains a DEV_ORACLE fixture bridge rather than a shipping semihost ABI; later
calls and the remaining 164 instructions remain uncompiled.
