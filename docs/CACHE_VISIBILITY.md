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
