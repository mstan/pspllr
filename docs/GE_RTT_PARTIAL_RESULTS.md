# Partial CPU-write RTT contract case

The new `cpu-write-rtt-partial-preserve` case passes the independent software GE
reference. Root reproduced the run and its corrupted-pixel rejection, then
compiled and linked the selected native GPU candidate without executing it.
This prepares a GPU comparison; no native GPU behavior or performance is qualified.

The first list colors a 6x6 source region. An ordered 4x4 CPU write replaces
16 source pixels, overlapping four of those colored pixels. The second list
samples that source into a separate target. All five 1 MiB spans match the
expected patterns: 32 first-draw source pixels survive outside the CPU patch.
Within the destination's 8x8 observation window there are 9 CPU-derived,
21 retained-draw, 6 source-background and 28 untouched destination pixels.
The two packet arrays match the retained full-overwrite case exactly.

The [Java fixture](../tools/pspref/ge/GeRttPartialPreserveFixture.java) uses the
pinned maintained software GE interpreter and renderer. Its authored input data
mirrors [the native adapter](../tools/gow_native/gpu_contract_partial.c); the
output implementation is independent. The [runner](../tools/pspref/ge/run_partial_reference.py)
reuses the legacy environment, identity and comparison helpers. The legacy C
adapter, Java fixture, runner and raw records remain unchanged.

Root's CLI corruption case exits 1 at byte 6164 (`0xff` versus `0xfe`). Six
additional rejection cases catch a wrong case, changed helper identity,
duplicate span name, wrong span path, wrong count, and modified raw pixels even
when their recorded digest is updated. The builder recomputes the full source
and destination patterns, checks actual file sizes/paths/hashes, and verifies
the one-byte mutation before building the selected case.

The root MSVC build compiles six objects and links successfully. Its 134
explicit object/resource inputs are hash-checked; 128 match the retained build
by path and digest. The five common generated runtime/GE sources are unchanged,
while their rebuilt object hashes differ; no bit-identical rebuild is claimed.
The partial adapter changes. All 132 baseline direct object/resource inputs
remain identical. The response records named platform/static libraries, but
this 134-input audit does not hash those libraries.

Software GE mutates emulated VRAM directly and cannot establish GPU ownership,
cache coherence or `rt_ge_cpu_wrote` behavior. Callback bodies are suppressed;
ordered completion is not asynchronous queue/lifetime qualification. The native
fixture currently dumps only the destination span. The GPU binary remains
unexecuted while driver-cache placement is unqualified. Full game playtests
remain owner-suspended. There is still no native XMB frame, and no product or
performance gate changes.

The [structured result](reference-results/GE-RTT-PARTIAL-20261023.json) pins all
sources, both reference runs, raw spans, rejection receipts and the root build.
Reproduction commands are in the [GE README](../tools/pspref/ge/README.md#partial-write-preservation-case).
