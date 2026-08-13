# P0 cache-coherency crucible

This standalone C++17 harness implements the value semantics required by
`PLAN.md` D3 and section 5. It compares three implementations against the
independent strict oracle:

- `StrictModel`: explicit set/way lookup and byte-wise accesses.
- `CandidateModel`: contiguous cache storage with scalar same-line and hot-line
  fast paths. A crossing cached scalar reports a transactional structural
  deopt before cache effects, then replays exactly once through the
  candidate's generic path; it never uses the strict oracle as a fallback.
- `EmittedModel`: a C-compatible typed load/store ABI with emitter-owned site
  state, per-set generation guards, inline hits, and slow replay/deoptimization.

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

RAM sizes must be an exact multiple of every configured cache line size. All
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

Candidate deopt means only that its narrow structural fast-path proof did not
cover an access (currently a scalar crossing a configured line), not that the
PSP's cache geometry or replacement behavior is known. A pending deopt permits
only one matching generic replay; a different access, a second replay, or a
mutating drain fails closed. The strict model remains the differential oracle,
not a production-shaped fallback.

The Crucible's strict/candidate traces cover structural `CacheOperation`
visibility/deoptimization behavior only; they do not instantiate a CPU
instruction delay slot or scheduler IRQ frontier. Those CPU-ordering proofs
live in the M0 interpreter/runtime and captured-dispatcher tests: due events
and eligible interrupts preempt before a CACHE barrier, while ordinary and
delay-slot CACHE replay takes one pre-effect barrier and faults without
retirement. This division does not assign an Allegrex CACHE selector or any
hardware cache-state/cross-agent behavior; those semantics remain HW-gated and
are excluded from the P0 pass claim.

The contextual virtual-model benchmark has seven workload shapes: memcpy,
memset, context save/restore, relocation, GE list construction/fetch, audio
rings, and main/ME mailboxes. Each workload passes a differential precheck
before timing. Those measurements remain useful for comparing model data
structures, but cannot select an emitted load/store ABI.

The separate exploratory emitted benchmark compiles real C workload functions
for load-fed memcpy, memset, context save/restore, and relocation. It compares
a direct-memory floor, a noinline helper ABI, and the typed inline site cache.
It performs correctness/control prechecks, then reports 21 interleaved samples
calibrated to at least 100 ms with median, MAD, p10/p90, counters, and compiler
flags. The inline variant retains the last resolved line per emitted access
site, but deliberately still runs the complete guard at every access. It is
not block-level guard hoisting, and its output is provisional rather than an
ABI decision.

The provisional block-lease benchmark adds fixed C symbols for exactly 1, 4,
and 16 static accesses. One generation authorization dominates same-line lease
uses under a no-intervening-event contract. Its GCC Release measurements show
that a lease loses at one access and wins at four and sixteen, so a separate
fixed-symbol hybrid selects the site for one access and the lease for four and
sixteen. Strict equivalence, cold/stale/conflict/crossing rejection controls,
and path-specific counters gate every timed variant. This is compile-time
selection evidence, not a final ABI decision.

MSVC 19.41 passes the same semantic controls and standalone differential suite,
but its Release timing reverses the one-access result: the lease is modestly
faster there too. The hybrid intentionally retains the GCC-derived choice so
the benchmark exposes, rather than launders, the toolchain disagreement.

## Reproducible evidence matrix

`run_evidence_matrix.py` is the pinned v1 recorder for the semantic rejection
suites plus the three throughput/deoptimization benchmarks. It records exact
commands, output hashes, configured compiler, `.text` and artifact byte sizes,
and the producers' 21-sample median/MAD/p10/p90 noise contract. It deliberately
records confidence intervals as **not computed**: the current producers do not
emit them, and the runner must not manufacture precision from summary output.

The active-toolchain target is evidence collection only; its JSON report is
written beneath the build tree. In the integrated root build,
`psp-cache-evidence-matrix-complete` additionally requires both MinGW and MSVC
coverage and fails closed after writing a report which names a missing
developer-shell/toolchain blocker. Neither target can freeze or select an ABI.
The fast `psp-cache-evidence-matrix-contract` CTest is CI-labelled and validates
the source-owned schema/parser; the actual benchmark CTest is disabled by
default because it requires a Release build and several seconds of controlled
measurement.

The emitted semantic suite differentially checks 100,000 randomized actions
across randomized block partitions and directed generation, ownership, LRU,
cross-line, CPU/cache independence, and fail-closed probes. A separate C99
target proves that the public inline header compiles and executes as C.

Provisional ABI v4 preserves the v2 context prefix and v3 nine-reason barrier
tail, then appends a guest-span classifier. Classification runs before block
begin and accepts only privilege-valid cached KU0/K0 Main RAM according to the
authoritative `AddressMap`; it canonicalizes legal aliases to the zero-based
RAM backing and rejects uncached/non-RAM, wrapping, cross-line, and overflow
spans without token or cache effects. Begin binds the dispatching core, and
authorization requires the matching site CPU and D/I access class. It records
active lease-core ownership, saturates diagnostic counters, and fails closed
on token, revocation, or reason-counter exhaustion.
Every semantic barrier advances the classification epoch; begin and
authorization revalidate proof fields, preventing mutation or reuse across a
mapping, privilege, event, or handoff boundary. Canonical-offset helpers are
compiled only into explicit crucible/backend translation units; generated C
uses the classified site or block surface.
The semantic matrix distinguishes both core-handoff directions from same-core
work, cache writeback from invalidate, device/slow/mapping/dispatcher paths,
and malformed or duplicate ownership. A fixed C guest-call split proves that
dominated lease access cannot continue across a barrier without a new
begin+authorize segment. Scheduler tests cover successful and rejected/retried
event and interrupt barriers before effects.

A tool-side adapter also drives the shipping Main-RAM memory target through
100,000 randomized strict-model actions, comparing every read/fetch observation
and the final drained physical RAM. Runtime code has no dependency on this
developer oracle; the dependency points from this crucible into runtime.

P0 remains open. Scheduled events and interrupt admission now integrate the
reasoned barrier contract; the other reasons are crucible-side executable
contracts, not yet complete shipping integrations. Before an ABI can be frozen
the provisional block lease still needs shipping dispatcher/call/mapping,
device and other-CPU integration, specialized
scratchpad/VRAM/MMIO/uncached paths, GE/audio/ME emitted workloads,
authoritative `CpuState::effective_privilege` and core wiring,
hot/miss/reject/deopt timing splits, confidence intervals,
code-size/register-pressure review, LTO and non-LTO measurements, and the
shipping tcc path.

Build and run:

```sh
cmake -S tools/crucible -B build/crucible -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/crucible
ctest --test-dir build/crucible --output-on-failure
build/crucible/psp-cache-crucible-bench
build/crucible/psp-cache-emitted-bench
build/crucible/psp-cache-block-lease-bench

# Integrated root build: policy-classified evidence target.
cmake -S . -B build/root -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/root --target psp-cache-evidence-matrix
```

Standalone and integrated builds compile all targets with warnings as
errors. In the root build the targets also register as first-party shipping
targets with the repository policy gate.
