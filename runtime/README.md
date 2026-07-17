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
the interpreter and scans out its physical VRAM result. This does not claim a
window presenter, display MMIO, vblank timing, GE rasterization, or compiled
recompiler parity.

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

The same directory also contains a sealed selection-only compiled registry.
It deep-copies and deterministically sorts artifact spans, integer
implementation IDs, exact control frontiers, and full provenance. Explicit
same-artifact delay aliases are legal; malformed or ambiguous cross-artifact
registrations reject atomically. It stores no callable and performs no
invocation yet. The runtime is therefore not a general dispatcher: precise
post-fetch replay, compiled guest exception entry, call/mapping/core-handoff
barriers, and the final P0 memory ABI remain open.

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
