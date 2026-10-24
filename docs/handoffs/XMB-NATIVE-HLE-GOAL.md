# Native XMB performance, LLE contracts and debug tooling

Owner goal brief. `PLAN.md` remains the sole execution plan and burndown;
reconcile this authorized scope into it when the goal is activated.

Make PSPRecomp's working native + HLE XMB responsive, remotely debuggable and
systematically tested, while advancing runnable LLE scaffolding and matching
HLE contracts.

Work in `F:\Projects\psprecomp\wt-native-services-20261020` on
`strategy/native-services-20261020`. Implementation baseline: `5d2e595`.
Inspect current state and preserve subsequent work and parked WIP. Track
implementation and evidence in central Beads.

Preserve the working native XMB and its qualified CPU coverage. The accepted
approximately 0.15% interpreter fallback is fine. Native CPU + performant HLE
is the product goal; borrowed HLE must match runnable LLE contracts. Full cold
boot and exhaustive ISA coverage are not prerequisites.

## 1. Establish an honest performance baseline

Benchmark the current native desktop implementation with instruction profiling
disabled, normal guest clocks and native resolution. Measure time to interactive
menu, fresh-frame cadence, p50/p95/p99 frame times, input-to-visible-response
latency, audio underruns and host CPU/GPU/I/O costs. Separate repeated presents
from fresh frames and guest progress. Establish the expected menu cadence from
reference evidence. Keep instrumented correctness captures separate from
performance measurements.

## 2. Add a PSXRecomp-style TCP debug interface

Inspect `F:\Projects\psxrecomp\psxrecomp\docs\TCP_COMMANDS.md` and its
server/client implementation. Expose a configurable localhost JSON-over-newline
server with request IDs, structured errors and a scriptable client. Reuse the
existing XMB WebSocket debugger internally where useful; do not build another
CPU/kernel implementation. Respect component licenses and attribution when
adapting source.

Support health/build identity, guest progress, native/fallback accounting,
frame/presentation history, input press/release, screenshots, thread/module
state, reached service history and crash/hang diagnostics. Use bounded ring
buffers, bounded requests and nonblocking serving. Preserve useful history
before a failure. Measure instrumentation overhead; avoid continuous
per-instruction recording during normal performance runs. Input overrides must
release reliably.

## 3. Improve performance without weakening correctness

Profile first, then fix the dominant measured costs in batches. Investigate the
existing accelerated renderer: earlier D3D11 results suggest substantial
savings, but timing, pixels and VRAM ownership remain unresolved. Preserve
software rendering and the all-interpreted CPU reference.

Retain static native execution. Do not substitute runtime JIT, faster guest
clocks, skipped work or fabricated completion for a performance improvement.

## 4. Qualify the reached LLE/HLE contracts

Inventory the load-bearing borrowed HLE families exercised by the menu.
Prioritize those implicated by profiling or failures, especially
scheduling/waits/callbacks and GE completion/framebuffer ownership, then reached
I/O, Registry/RTC, controller and audio behavior.

Maintain runnable bounded LLE counterparts. Compare returns, memory effects,
errors, ownership/lifetime, callbacks, completion/wakeup ordering and relevant
guest-visible time. Many LLE operations may match one HLE operation; internal
algorithms and instruction histories need not match. Document tolerances and
reference dependencies. Catch injected mismatches. Apply comparisons to the
actual adopted implementation, not only detached models. Track unqualified
scope explicitly.

Keep build-selected implementations and one authoritative
memory/allocator/UID/scheduler domain per running implementation. Separate slow
reference processes are allowed; a second competing kernel in the product is
not required.

## 5. Automate XMB functional and stability coverage

Build an inventory of reachable categories, locally available items, settings
and utilities. Exercise entry, navigation, cancellation, return, repeated
transitions and supported error/empty states through the debug interface using
disposable private profiles.

Verify visible outcomes and continued progress, not merely accepted input
packets. Complete three fresh inventory sweeps and a bounded 15-minute soak.
Detect crashes, hangs, stuck inputs, runaway CPU and resource growth; preserve
first-failure evidence and fix reproducible defects. Report passed, failed,
unavailable and unverified cases honestly. A finite menu sweep does not prove
that every function can never crash.

## Deliverables

- Reproducible benchmarks and measured performance improvements.
- Working TCP server/client and automated menu traversal.
- Runnable LLE references, matching HLE cases and rejection evidence.
- Structured receipts, visual evidence, updated contract/coverage burndown and
  reviewed commits pushed.
- An updated owner preview with normal window/audio defaults.

Work serially without subagents. Keep GoW and hardware probes paused. Automated
runs must be muted and must not interfere with the owner's current window.
Preserve user settings, saves and profiles; use isolated fixtures for testing.
Respect storage/search rules, retain needed evidence and clean disposable
outputs.

Proceed through implementation and validation. Another research-only plan does
not satisfy this goal. Close issues only for their validated scope.
