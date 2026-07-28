# Bounded PSP cross-thread LL/SC probe

`HW-CPU-002-LLSC-002` asks one narrow question: after a parent user thread
executes `ll` on aligned module-owned RAM, what does `sc` report after either
one user syscall or a deterministic handoff to one higher-priority user
worker? It does not test aliases, faults, interrupt handlers, kernel code,
cache operations, DMA, ME/GE access, or multiple simultaneous workers.

The seven cases are rotated over 32 trials:

1. direct `ll; sc`;
2. `ll; sceKernelGetThreadId; sc`;
3. worker handoff with no worker access to the target test words;
4. worker `lw 0(target)`;
5. worker `sw 0(target)`;
6. worker `sw 4(target)`;
7. worker `sw 4096(target)`.

The direct, syscall-only, and handoff assembly windows are post-link audited.
Frames and the fifth argument load occur before `ll`. The syscall window has
exactly one call to the reviewed GetThreadId stub. The handoff window has
exactly one call to `cross_thread_handoff`.

## Synchronization and lifecycle contract

The module requires a legal user parent priority in `0x09..0x77`, creates
zero-count request/done semaphores, and creates a worker at the current
thread's priority minus one (`0x08..0x76`, numerically higher). On start the worker
records its UID/priority, signals readiness, and immediately blocks on the
request semaphore before the lower-priority parent can resume. Each request
records request signal, worker wait, monotonically rotated generation, worker
done signal, and parent done wait. Every wait has a five-second timeout.

After all trials the parent sends STOP, waits for its acknowledgement, waits
finitely for thread end, queries exit status, deletes the exact worker UID,
and deletes both semaphores. A failed normal wait uses only an exact recorded
worker-UID terminate/wait/delete fallback. Partially-created resources are
deleted when no worker can still reference them. The normalizer accepts
semantic evidence only when the normal (non-terminate) lifecycle and every
deletion are exactly successful.

## Build and static inspection

Build only in a clean copied source tree with the PSP SDK:

```sh
make
python3 inspect_llsc_probe.py \
  --elf psprecomp_llsc_xthread.elf \
  --prx psprecomp_llsc_xthread.prx \
  --manifest psprecomp_llsc_xthread.manifest.json \
  --profile ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json \
  main.c llsc_sequences.S exports.exp Makefile generate_build_id.py \
  inspect_llsc_probe.py normalize_llsc_probe.py aggregate_llsc_runs.py \
  README.md ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json \
  ../metadata_handshake/inspect_metadata_handshake.py \
  ../llsc_local/inspect_llsc_probe.py ../llsc_local/generate_build_id.py
```

Preserve the PRX, ELF, manifest, inspection JSON, exact source bundle and
their SHA-256 values before any hardware run. Do not run a PRX that does not
pass the inspector.

## Preservation-first hardware runbook

Do not reset, power-cycle, relaunch PSPLink, or use PSP storage. Serve a
directory containing only the accepted PRX as
`host0:/psprecomp_llsc_xthread.prx`. Before each run preserve PSPLink `ver`
and module-list output. Start exactly once and preserve the exact launch line
and UID. The result is exclusively created as
`host0:/psprecomp_llsc_xthread_v1.bin`; never overwrite or rename an earlier
capture.

Before issuing `modstun`, normalize the new raw file and inspect
`lifecycle.lifecycle_gate_passed`. **Do not issue `modstun`, and do not
authorize unload, unless it is true.** That gate proves the helper ended and
was deleted and both semaphores were deleted. If false, preserve all evidence
and stop for expert review; do not reset or guess at cleanup.

For an eligible capture, stop/unload only the exact UID from its launch line.
Preserve the zero-status cleanup line, prove module absence, then preserve a
postflight `ver`. Supply the exact launch and cleanup bytes to normalization:

```sh
python3 normalize_llsc_probe.py capture.bin \
  --expect-source-sha256 SOURCE \
  --expect-sequence-sha256 SEQUENCE \
  --expect-profile-sha256 PROFILE \
  --run-id 1 --launch-log launch.stdout.log \
  --cleanup-log cleanup.stdout.log --output normalized.json
```

Repeat three times with distinct module, worker, request-semaphore, and
done-semaphore UIDs and distinct raw files. Aggregate without voting:

```sh
python3 aggregate_llsc_runs.py run-1.json run-2.json run-3.json \
  --output aggregate.json
```

Worker-store interpretation is eligible only if all 96 direct,
syscall-only, handoff-control, and same-word-worker-load observations are
anomaly-free SC successes and all three store cases are independently
unanimous. Even then, the result is limited to these exact user-thread,
module-RAM, semaphore-mediated sequences.
