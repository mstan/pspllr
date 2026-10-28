# Actual GoW GE job capture and replay

October 28, 2026. `beads-tud.30.13` remains open. This package makes one actual
Attica rendering job reproducible without repeatedly running the opening. It
does not establish independent renderer agreement or product performance.
[Structured evidence](reference-results/GOW-GE-JOB-20261028.json).

The completed, muted/headless software route reaches 4,502 display callbacks in
163.891 seconds and captures job 4,505 at list `0x084801f0`: 80,442 command
fetches, 12,066 PRIMs, 2,420 CALL/RET pairs and 348 transfers. No capture error,
stall or runaway is recorded. Inputs/outputs include 32 MiB main RAM, 2 MiB VRAM,
2,708 bytes of GE command/matrix/palette/address state and 20 bytes of retained
texture-coordinate/normal attributes. No guest state is seeded to advance play.
The command observer uses a bounded memory ring and writes it after the job.

The native offline replayer loads those inputs and executes the original native
GE/software renderer. Three runs, including the final reviewed build, reproduce
all final GE state, vertex attributes, RAM and VRAM byte for byte. Child execution
costs 0.213–0.246 seconds, excluding Python validation. The ordinary game-opening
route and this isolated job are different workloads; this measures reduced
debugging turnaround, not improved simulation/content cadence or game CPU cost.
An actual public CLI fault flips VRAM byte 573,440 after execution: comparison
rejects exactly that byte while the other three spans retain their matches.
This is a comparator negative, not an injected renderer implementation defect.

The original independent Java GE interpreter and software rasterizer also run
the entire list through FINISH/END. Final RAM matches exactly, but VRAM rejects.
Two identical queued-reference runs produce different VRAM hashes. The optional
serial adapter calls the original rasterizer's prepare/render methods directly;
it changes host scheduling only, with no callback/timing qualification. Its two
runs reproduce the same VRAM hash and both differ from native in 696,086 bytes.
The first difference is at VRAM byte 573,441. No tolerance is accepted.

Captured-frame inspection shows the same Attica/tutorial composition with large
scene artifacts in the reference. This does not identify which implementation
is correct. Native replay verifies sufficient native starting state for this
job; the reference's state translation and raster implementation remain separate
possible causes. A software emulator is not a hardware measurement. Raw fetch
histories differ because the original interpreter looks ahead; matching private
instruction history is not required and does not decide the memory comparison.

The reference imports command values through original command handlers, uploads
captured matrices and indices, restores vertex/index addresses, palette contents
and retained UV/normal attributes, and uses the caller's observed per-list
offset reset. CPU-only initialization mirrors original `VideoEngine.start()`
buffer allocation/dirty flags without starting its optional window/GL-context
thread. The Java process uses private settings/cache/temp locations and a fixed
processor limit. Callback bodies are suppressed and attempts recorded. The
adapter does not qualify delivery, ownership, guest time or service returns.

The game capture retains 130 of the 132 base objects/resources; only the GE
observer and read-only renderer-state export are rebuilt. The separate offline
replayer retains 129 and replaces main, GE and the renderer export/restore seam.
It has its own receipt schema and cannot be accepted as a game/packet build by
the product runners. No guest CPU, HLE dispatcher or GPU device runs during
offline replay. The final capture-mode build is compile/link validated; the
actual capture used the earlier build with the same three derived source hashes.
Failed link/setup attempts are preserved rather than reclassified as passes.

Reproduce from `F:\Projects\psprecomp\wt-native-services-20261020` with the retained
owned inputs and pinned donor/reference directories. Select fresh output names:

```powershell
$python = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$q = 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022'
& $python -X utf8 -B tools/gow_native/ge_job.py --replay --output "$q/ge-job-replay-build-rerun"
& $python -X utf8 -B tools/gow_native/replay_ge_job.py --build-receipt "$q/ge-job-replay-build-rerun/receipt.json" --capture "$q/route-ge-job-software-20261028-01" --output "$q/ge-job-replay-rerun"
& $python -X utf8 -B tools/gow_native/replay_ge_job.py --build-receipt "$q/ge-job-replay-build-rerun/receipt.json" --capture "$q/route-ge-job-software-20261028-01" --output "$q/ge-job-negative-rerun" --inject-post-byte 573440
& $python -X utf8 -B tools/pspref/ge/job_reference.py --capture "$q/route-ge-job-software-20261028-01" --output "$q/ge-job-reference-rerun" --scheduling serial --timeout 120
```

Expected exits: native replay 0; injected negative 1; current independent
comparison 1 with `contract_pass: false`. The native replay needs no ISO or
original opening run; captured private game memory remains a required input.

For another reached job, build the observer with
`ge_job.py --ordinal <1..60000> --output <fresh-private-directory>` and use
`run_route.py` with its receipt, the owned image/disc, an explicitly bounded
route configuration and `--renderer soft`. A capture build rejects GPU/both
modes because CPU VRAM is not authoritative for an arbitrary GPU-owned state.
Do not treat a later job as covered merely because this one replayed.

Five comparator/capture test methods and 19 route methods pass, including
overflow/truncation, changed executable, failed route, missing END/completion,
GPU-state rejection and byte/size mismatch cases. Native stubs and purity gates
pass with their original code and 60-second Git bound. Two earlier stubs attempts
timed out reading index objects. A separate diagnostic read completed all 1,197
objects (about 19 MB) in 227.672 seconds; after that read, both original audits
passed. The diagnostic's longer bound does not replace either audit. All failed
attempts remain recorded. A changed-worktree-only check also found no violation
but was explicitly insufficient to qualify either repository gate.
The four parked ThreadMan/SysMem files retain their previous hashes. Firmware,
game assets, binaries and raw memory stay outside Git. The GPL development
adapters retain declared licensing; this package changes no shipping dependency.

Retain the named capture/build/replay/reference directories under the private
GoW evidence root while this mismatch remains active. They contain bounded
raw memory and source/build evidence, not owner saves. Compact disposable
classes/temp/build scratch after resolving the comparison and retaining the
required raw records/hashes. No hardware, visible windows or subagents were used.
