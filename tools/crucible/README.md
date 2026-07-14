# P0 cache-coherency crucible

This standalone C++17 harness implements the value semantics required by
`PLAN.md` D3 and section 5. It differentially compares two independent models:

- `StrictModel`: explicit set/way lookup and byte-wise accesses.
- `CandidateModel`: contiguous cache storage with scalar same-line and hot-line
  fast paths.

## Geometry and policy status

The default main-CPU profile is 16 KiB, 64-byte lines, 128 sets, and two ways.
The local uOFW evidence is `refs/uofw/src/kd/sysmem/start.S`: the L1 maintenance
loops step by 64 bytes and operate on two tag banks (`TAG_LO` and `TAG_HI`),
with the index loop reaching 8 KiB for the 16 KiB configuration. The directed
three-conflict test therefore uses an 8 KiB stride. A legacy 64-set/four-way
sensitivity profile runs the identical trace and intentionally produces a
different bus-visible outcome.

ME geometry is a separate profile field and is explicitly marked unpinned. Its
default currently mirrors the main geometry only so P0 can exercise two CPUs;
that is not a hardware claim.

Deterministic LRU is a configurable policy selection used by the prototype. It
is not claimed to be the PSP hardware replacement algorithm. Additional policy
implementations and hardware evidence are required before replacement behavior
can be considered authoritative.

RAM sizes must be an exact multiple of every configured cache line size. Both
models reject unsupported tail-line configurations rather than silently
performing an out-of-bounds fill or writeback.

## Coverage and limits

DMA and GE access physical RAM directly. The traces exercise cached and
uncached CPU aliases, D-cache writeback/invalidate/writeback-invalidate,
independent I-cache invalidation, partial-line overlap, main/ME separation,
conflict eviction, and accesses crossing a line. Every observation and every
intermediate physical-RAM state is compared. At trace termination each model
independently emits a non-mutating canonical snapshot of Main/ME I/D valid
state, tags, dirty state, line data, and relative replacement metadata. The
checker compares those snapshots and physical RAM without repairing or
draining either model. A test-only corrupting wrapper proves a stale-clean
internal divergence is rejected by this terminal check.

Delay-slot/interrupt ordering is not modeled here. A no-op marker cannot prove
that contract, so that coverage is explicitly deferred to the M0 CPU/event
executor and is excluded from the P0 pass claim.

The benchmark has seven workload shapes: memcpy, memset, context save/restore,
relocation, GE list construction/fetch, audio rings, and main/ME mailboxes. Each
workload passes a differential precheck before timing. Timing alternates model
order and reports the median of multiple fresh-model samples. These virtual
harness measurements cannot freeze the emitted load/store ABI. P0 still needs
an actual compiled inline-accessor prototype, including block-local hoisting,
generation guards, line-crossing exits, and realistic emitted-code workloads.

Build and run:

```sh
cmake -S tools/crucible -B build/crucible -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/crucible
ctest --test-dir build/crucible --output-on-failure
build/crucible/psp-cache-crucible-bench
```

Standalone and integrated builds compile all three targets with warnings as
errors. In the root build the targets also register as first-party shipping
targets with the repository policy gate.
