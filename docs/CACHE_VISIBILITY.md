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

Line geometry and replacement policy are pinned by evidence. Natural eviction
is part of functional behavior even though cycle-accurate replacement timing is
outside M0.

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

The provisional emitted ABI also experiments with a cooperative block lease:
authorization checks one already-resident line generation, after which only
lexically dominated accesses may use the copied mapping. This is sound only
while the runtime grants exclusive cooperative-dispatch ownership. Every call,
event check, cache or mapping operation, device action, and other-CPU action is
a barrier that must end the active lease before effects. A failed authorization
or access terminally exits the generated block; the dispatcher synchronizes
complete guest CPU state and replays the faulting instruction exactly once.
A narrow integration test now proves that scheduled-event delivery revokes an
active lease before the event hook observes state. This experiment does not
yet prove virtual-alias classification, dispatcher/call/cache/mapping and
other-CPU barriers, region handling, or the final ABI.

The PSP-1000 probe queue for cache geometry, replacement, alias visibility,
dynamic code, and Main/ME handoffs is maintained as `HW-CACHE-001` and
`HW-CACHE-002` in
`HARDWARE_ORACLE.md`.
Production ME memory and a frozen emitted ABI remain fail-closed until their
listed evidence thresholds are met; unrelated cache work continues meanwhile.
