# Cache visibility contract

Physical RAM is the bus-master truth. Main and ME each have independent
functional I-cache and D-cache state. CPU cached aliases, uncached aliases, DMA,
GE, and KIRK are visibility agents; they do not share an automatically coherent
host value.

## Required value behavior

- A cached write updates the owning D-cache line and marks it dirty. Physical
  RAM and device reads remain unchanged until writeback or dirty eviction.
- D invalidate discards a line without accidental writeback. D
  writeback-invalidate orders the writeback before invalidation.
- A device write changes physical RAM. A CPU with a valid cached copy continues
  to read the stale line until its cache operation invalidates it.
- D writeback and I invalidate are distinct stages. Instruction fetch continues
  to see its prior instruction-visible content until the I-side operation.
- Main and ME may cache the same physical line independently. Cached and
  uncached aliases on one CPU may return different bytes.
- Partial-line writes and eviction resolve through complete line data, never a
  page/range epoch approximation.

Line geometry and replacement policy are explicit profile inputs. The current
Main profile is inferred from uOFW and uses a prototype LRU policy; it remains
provisional until `HW-CACHE-001` records qualified hardware evidence. Natural
eviction is part of the functional model even though cycle-accurate replacement
timing is outside M0.

The pspautotests `cpu/icache` program is explicitly listed by that corpus as
not working on real PSP hardware: it invalidates I-cache before copying code
and omits the D-cache writeback required by the hardware path. It is retained
as an emulator/JIT compatibility test, not evidence for making I-cache
invalidation write back dirty D-cache lines. Hardware dynamic-code acceptance
uses copy, D writeback/invalidate, I invalidate, then execute.

## Current runtime slice

The shipping M0 memory target implements this value contract for locked 01g
Main RAM: one 32 MiB physical backing, AddressMap-selected cached and uncached
aliases, device bypass, and separate Main/ME I/D cache structures. Directed
tests cover stale aliases, D writeback/invalidate ordering, D-to-I visibility,
cross-CPU staleness, and dirty conflict eviction. A tool-side adapter matches
the independent P0 strict model for 100,000 randomized actions and final
drained RAM. ME access is disabled by default because its geometry and
replacement policy remain unpinned; the independence tests explicitly opt into
a provisional test profile. Scratchpad, VRAM transforms, MMIO, boot ROM, and
device scheduling remain outside this slice.

## Acceleration boundary

Physical generations, instruction-visibility epochs, dirty summaries, and
range dependencies accelerate lookup, shard invalidation, and provenance. They
do not determine cached load values. The P0 strict model remains authoritative;
an optimized path must match every visible observation or deoptimize before it
can differ.

Compiled access paths may hoist line lookup, use per-set guards, split distinct
physical regions, and use cache-aware bulk helpers. Cross-line accesses and
uncertain claims leave the fast path without changing semantics. The final
load/store ABI is not frozen until P0 measurements select it.

The crucible candidate's crossing-scalar deopt is a structural guard example:
it records one exact pending action, makes no cache/RAM/LRU mutation, and
permits only that action's one generic replay. It does not turn the provisional
ME profile or prototype LRU policy into hardware truth; those remain P0
evidence gaps rather than accesses that can be safely "deopted" under an
assumed profile.

The provisional emitted ABI v4 also experiments with a cooperative block lease:
authorization checks one already-resident line generation, after which only
lexically dominated accesses may use the copied mapping. This is sound only
while the runtime grants exclusive cooperative-dispatch ownership. Every call,
event check, cache or mapping operation, device action, and other-CPU action is
a barrier that must end the active lease before effects. A failed authorization
or access terminally exits the generated block; the dispatcher synchronizes
complete guest CPU state and replays the faulting instruction exactly once.
Before block begin, a pure classification step proves the entire original
guest virtual span through the authoritative `AddressMap`. Only cached KU0
Main RAM (`0x08000000..0x09ffffff`) for User or Kernel and cached K0 Main RAM
(`0x88000000..0x89ffffff`) for Kernel are eligible. Both canonicalize to the
same zero-based 32 MiB backing offsets. Uncached aliases, non-RAM regions,
privilege/segment faults, wrapping spans, and cross-line spans leave the fast
path without creating or revoking a token or changing cache evidence. Block
begin and authorization revalidate the proof against a barrier-advanced epoch,
so mutated or stale proofs fail closed. Begin binds Main or ME from the
dispatcher; authorization must match that core,
the site CPU, and the D-cache/data or I-cache/fetch access class.

The C ABI gives dispatcher exit, guest call, scheduled event, interrupt
admission, cache operation, mapping mutation, device action, core handoff, and
slow path distinct reasoned barriers and saturating evidence counters. Active
leases record their owning core, so Main-to-ME and ME-to-Main revoke exactly
once while same-core work does not invent a handoff. A fixed generated-C
workload proves that a guest-call barrier terminally ends one lexical lease
segment and a second dominated access requires a fresh begin and authorization.

Scheduler event delivery and interrupt admission now accept or reject their
semantic hook before effects. Rejection leaves the event or interrupt pending
at the same guest frontier; exact retry succeeds after the barrier is repaired.
Cache writeback revokes without changing mapping generation, while invalidate
also prevents stale reauthorization. The crucible models every remaining
reason before its modeled effects. The AddressMap-differential classifier is
now executable. The production compiled-runtime store boundary no longer
accepts privilege, core, canonical address, cache geometry, or a cache-line
pointer from generated C. It captures a runtime-owned dispatch core and
invocation generation, snapshots live effective privilege and execution
provenance, and presents only opaque exact-object capabilities to
`MachineMemory`. A successful dispatch is exclusive. Store authorization is
pure and hit-only: it binds an already resident cached Main-RAM line to the
exact memory, owner, invocation, token, core, privilege, set, way, tag, and
nonwrapping set generation. Commit retranslates the guest span and revalidates
all of that authority before the single cache effect. The same opaque lease
object is retained after commit, so later same-line stores revalidate and reuse
the authorized line without a new set/tag scan. Generic and leased commits
share byte writes, dirtying, and per-byte LRU aging. Cross-line, uncached,
non-RAM, nonresident, and exhausted cases use the generic path without filling
during authorization; foreign, stale, malformed, or conflicting authority
fails terminally before staged architectural effects.

The same provisional mechanism now has an additive read-only data-load
counterpart for aligned resident cached Main-RAM spans. A successful read
revalidates the exact dispatch/map/set/way/tag/generation proof before
returning a value and advances cache age per byte exactly as the generic hit;
it never fills, dirties, or writes back. Unsupported, cross-line, uncached,
non-RAM, nonresident, or mixed store/load proof cases take the generic load;
forged, stale, and revoked authority is terminal before a destination GPR is
staged. A generated four-`LW` proof artifact checks one authorization and
three reuses against complete interpreter CPU and memory checkpoints. This is
an internal profile-agnostic ABI experiment, not evidence for cache geometry,
replacement, CACHE selectors, ME, VRAM, or MMIO behavior.

Production cache operations, device reads/writes, snapshots, scheduled events,
and interrupt admission now revoke dispatch ownership before their effects.
Scheduler-hook rejection keeps the event or interrupt pending and exact retry
delivers it. Failure, clean leave, and destruction release ownership; clean
release rejection is itself terminal. A generated four-`SW` artifact requires
one authorization, three retained reuses, four lease commits, and zero generic
stores, while its real-`MachineMemory` differential checks complete CPU state,
D-cache values, dirty physical-backing isolation, and exact retirement on
MinGW and MSVC. The single-Main dispatcher now has a narrow
captured-instruction capability for supported-instruction fetch faults,
successful content mismatches, equal-word unsupported controls, and equal-word
controls in a delay slot. `MachineMemory` performs the fetch once, retains the
complete success-or-failure outcome, and atomically validates and revokes the
ticket, dispatch, and retained/outstanding store authority before interpreter
fetch-failure or post-fetch execution. Ordinary CPU/device/cache
access, snapshots, barriers, and cached-store capability activity revoke a
pending ticket. A general dispatcher, guest-call/mapping/core-handoff barriers,
instruction-fetch leases and broader data-load coverage, broader post-fetch
outcomes, specialized non-Main-RAM paths, and the final measurement-backed ABI
remain open. P0 is not claimed.

Semantic admission of every selected compiled instruction now occurs after its
single live fetch/capture and exact content check. Equal compiled-admissible
words abandon the ticket before compiled effects. Equal semantic exits such as
unsupported/likely controls retain it, as do content mismatches, for exact
replay. Protocol, provenance, budget, cycle, and event admission remain
pre-fetch, and generic memory without capture retains a terminal post-fetch
exit.

For the narrow misaligned-`SW` replay, the ticket may survive generated GPR
staging only because the runtime verifies the fetched encoding's exact size and
effective address and exits before a D-cache lease, classification, or store.
Successful retirement and every aligned store abandon capture first. Exact
MachineMemory comparison proves the interpreter's single I-cache transition and
no D-cache/backing change; generic data faults remain non-replayable.

Scalar compiled `LW` uses one combined load-and-retire operation. An aligned
load abandons the captured instruction ticket before its data-cache access; a
generic failure is terminal because the cache effect cannot be replayed or
rolled back. Only an exactly derived misaligned address can retain the ticket:
AddressErrorLoad is detected before any data load, then the interpreter consumes
the captured instruction without another I-cache access. In the second
`cpu_branch` block, the aligned `LW` observes the preceding dirty cached
`0xffffffff` store while physical backing remains zero, and the complete
canonical cache snapshot matches the interpreter.

The third block writes `2` back to that same dirty cached stack word and later
loads it as the output argument. Exact cycle-keyed checkpoints cover the store
and later load ages as part of the canonical cache snapshot while device-visible
backing remains zero. No special forwarding path is used.

The PSP-1000 probe queue for cache geometry, replacement, alias visibility,
dynamic code, and Main/ME handoffs is maintained as `HW-CACHE-001` and
`HW-CACHE-002` in
`HARDWARE_ORACLE.md`.
Production ME memory and a frozen emitted ABI remain fail-closed until their
listed evidence thresholds are met; unrelated cache work continues meanwhile.
