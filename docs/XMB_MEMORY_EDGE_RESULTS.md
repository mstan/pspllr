# Original partition-2 fixed-address edges

The bounded kernel caller exposes two differences: fixed-address suffix
allocation in the PSP-1000 implementation, and the separate Slim memory-domain
selection. The fix matches two fresh actual adopted callers against two fresh
originals, including exact free-space returns. The 35-call allocator regression
and a short native XMB route also pass. Slim/default qualification remains open
under `beads-tud.30.15.6`. [Structured evidence](reference-results/XMB-MEMORY-EDGES-20261025.json)
pins the compared reports, implementation and retained failures.

The qualified Fat originals and earlier Fat/Slim discovery runs execute 24 calls after original
SysMem initialization, before the first InterruptMan initializer. The declared
load-exec/reboot inputs and compatibility staging retain the
[bounded reference dependencies](XMB_SLIM_MODEL_RESULTS.md). The reference
interprets every tested instruction, including delay slots, and compares its
RAM word. Host syscalls, emulator opcodes and execution outside the admitted
kernel code range reject. Each qualified Fat run executes 17,121 tested
instructions plus 1,566 in four legal setup calls. Earlier full-budget Fat
discovery executes 16,913; Slim discovery executes 16,901.

The calls allocate the final 4 KiB page, access its first/last words, reject an
overlap, free/reuse the page and check stale handles, double and unknown free.
They then request 8 KiB at the last page, try subsequent edge/rounding/outside
addresses and observe free-space effects. The final successful block remains
live until process termination. Access beyond the exercised page is unqualified.

An authored kernel SDK caller invokes actual adopted SysMem handlers through
ordinary imports. It performs no heap shaping, private state reconstruction or
debugger RAM/register writes. Original published 6.60 kernel NIDs map to the
adopted legacy kernel NIDs explicitly:

| Operation | Original export | Adopted import |
|---|---|---|
| Allocate | `7158ce7e` | `237dbd4f` |
| Free | `c1a26c6f` | `b6d61d02` |
| Head | `f12a62f7` | `9d9a5ba1` |
| Partition free total | `0115b0f8` | `9697cd32` |
| Partition largest free | `13f4a0de` | `e6581468` |

This qualifies the operation, not arbitrary import-version mapping. The SDK
program uses interpreter fallback in the actual native XMB executable; it adds
no native CPU coverage. Kernel attributes, saved registers/GP/K1, report guards,
live caller identity and ordered guest timestamps are observed. Original CP0
preservation is checked; adopted CP0 is not independently paired.

Opaque positive UIDs normalize bijectively, preserving distinct lifetimes;
the valid name pointer relocates. Original initialization and the SDK runtime
own different pre-existing blocks. The observed SDK free extent is
`0x017c6c00` bytes. The original caller legally reserves the `0x39400`-byte low
prefix, observes its head and verifies total/max through actual original APIs.
Both now have the same single free extent; no private heap/cache state is seeded.
All exercised query returns, heads, errors, remaining arguments and owned-page
payload effects match exactly. Private objects/structures, volatile registers
and exact elapsed time need not match. The earlier delta-only discovery pairs
are retained separately and are not the final exact-return qualification.

Original firmware accepts the 8 KiB request at the final 4 KiB page and consumes
the 4 KiB suffix. The old Fat implementation rejects it: comparison catches the
return and two accounting differences. The pinned
[uOFW interpretation](https://github.com/uofw/uofw/blob/28306bb5bd4fcdcc0c1d469bf1f3bdb885dde3e9/src/kd/sysmem/memory.c)
corroborates checking size against the whole free segment before splitting at
the requested address. An assumed out-of-bounds rejection would be incorrect
for this exercised original behavior.

`xmb_memory_edges.py` adapts the existing partition-2 fixed-address constructor.
When the rounded request is smaller than the original free segment, it consumes
at most that segment's remaining suffix. The same allocator/UID domain owns the
block. Other placement kinds, native CPU bodies, clocks and portable renderer
are unchanged. New delivery overlays select the correction by default; the
legacy selection is a reproduction control.

Two fresh actual kernel callers pass the final comparison. Eight authored
memory-report test methods reject corrupt/incomplete reports and original
witnesses, changed returns/UID relationships, memory/ABI/argument/time effects,
incorrect starting budgets and invalid public preludes. These are report guards,
not linked faulty-HLE builds. The actual old implementation remains a failing
return/accounting control. The older 35-call/seven-payload comparison passes
unchanged. Five reviewed native captures show Game/Saved Data Utility, its
genuine empty view, return, Video/Memory Stick and return to Game. Four input
pulses are released; deliberate owned-process loss is a diagnostic harness check.

The existing generic-ELF Slim heap exceeds the declared 48 MiB partition. Its
actual comparison catches that budget and largest/free accounting differences.
This remains a failure. The early original geometry is not final retail XMB
qualification; do not force a smaller heap or promote a default to pass a test.

Only the enumerated synchronous kernel/partition-2 cases are covered. General
fixed requests, exact whole-extent allocation, other partitions, user permission,
malformed pointers, exhaustion, callbacks/wakeup ordering, complete write
footprints and hardware accuracy remain open. No game, hardware, visible window
or owner profile is used. Full Slim boot, product performance, sweeps and soak
remain separate work.

```powershell
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
# 0x017c6c00 is this frozen SDK caller's observed initial public free extent.
python -X utf8 -B tools/pspref/model/run_reference.py --model 0 --entry-stage loadexec --boundary sysmem-ready --memory-cases --memory-free-bytes 0x017c6c00 --output <fresh-original>
tools/pspref/model/build_adopted_model.ps1 -MemoryCases -Output <fresh-sdk>
python -X utf8 -B tools/pspref/model/run_adopted.py --model 0 --memory-cases --build-receipt <candidate-build-receipt> --guest-receipt <fresh-sdk>/receipt.json --reference <fresh-original>/reference.json --reference-run <fresh-original>/receipt.json --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --output <fresh-comparison>
python -X utf8 -B tools/pspref/model/memory_comparison_test.py -v
# Model 1 with its own original reproduces the unqualified Slim profile.
```

Use fresh directories and preserve failures. The parked SysMem work is untouched;
reference bases come from immutable Git history. Attribution remains in the
[notice](../tools/pspref/model/NOTICE.md).

## Incremental developer builds

`xmb_live_overlay.py --update-overlay <applied-receipt>` first validates the
exact prior source set. It writes only changed bytes, preserving unchanged
source timestamps. A wrong prior overlay rejects before creating the new output
or changing source bytes/timestamps. The successful unchanged update preserves
all fifteen files. Its warm no-op build takes 5.031 seconds versus 471.344 for
the full build step and produces a byte-identical executable. Source generation
and provenance validation still add time (the tested update takes 144 seconds).
This demonstrates reuse of the native CPU build, not a product runtime speedup
or a benchmark of an actual changed-code incremental build.

The private source cache retains the validated `memory-edge-overlay-02` for
ongoing incremental work. Use the same base selection and `--indexed-dispatch
--service-history` when composing its successor. To restore pristine sources:

```powershell
python -X utf8 -B tools/pspref/xmb_live_overlay.py --source-root <private-source-cache> --restore-overlay <work>/memory-edge-overlay-02/receipt.json
```

Only exact validated overlay paths are restored/removed; unrelated edits cause
validation to reject. The working source repository's parked WIP is preserved.
Three additional retirement tests verify that a failed Git read preserves a
tracked source, tracked/generated paths use the proper restore/remove operation,
and paths outside the cache reject.
