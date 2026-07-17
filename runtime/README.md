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
effects. `MachineMemory` can optionally classify cached Main-RAM spans through
the live `CpuState` and `AddressMap`; the runtime revalidates an eligible
staged store before still committing it through the authoritative generic
memory operation. No cache-line pointer or production lease is exposed yet.
The generated framebuffer fixture now uses this boundary directly and matches
the interpreter across the complete current CPU state and physical VRAM. It is
not yet a general dispatcher: artifact identity is fixture-only, internal
linear exits fall back to the interpreter, and precise guest exception entry,
event delivery, exact replay, and the final P0 memory ABI remain open.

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
