# PSPrecomp repository constitution

`PRINCIPLES.md` is the architectural authority and `DEBUG.md` is the
investigation contract. [PLAN.md](PLAN.md) is the sole active execution plan and burndown. This file
defines the working boundary for agents and contributors; it does not weaken
those documents.

## Project identity

PSPrecomp statically recompiles PSP Allegrex software to C and runs the real
recompiled PSP 6.61 firmware on a PSP-1000 machine model. The LLE firmware is
the operating system. A per-NID HLE shell is not an acceptable route to a
milestone.

The framework repository is game-agnostic. Commercial game facts live in thin
sibling repositories and enter the framework through declared specifications,
never title checks in shared code.

## Non-negotiable failures

A change is invalid if it:

- invents behavior instead of transcribing a specification or measuring an
  oracle;
- edits `generated/` instead of its producer;
- adds an unfinished implementation path or silently accepts an unknown
  instruction, address, MMIO operation, or dispatch target;
- lowers a PSP syscall to a host NID call instead of entering the real COP0
  exception path;
- treats cached aliases, the two CPUs, or bus masters as coherent by default;
- free-runs either CPU past a cross-CPU visibility boundary;
- uses `printf`, ad hoc log files, pause/step, or arm-then-capture probes for
  runtime diagnosis;
- links PPSSPP, JPCSP, or another GPL oracle into shipping targets;
- commits firmware, game content, keys, post-decryption snapshots, or derived
  native artifacts;
- claims visible state without first capturing and inspecting a screenshot
  through the debug surface.

When one occurs, stop and return to `DEBUG.md` at the first unsupported
assumption.

## Source boundaries

- `recompiler/`: C++17 analysis, decoding, discovery, PRX templates, and the
  single C emitter. Public tools are `psprecomp-fw` and `psprecomp-game`.
- `runtime/`: C99/C++17 `psp-runtime`, machine state, devices, interpreter,
  scheduler, dispatch, and observability.
- `tools/`: regeneration, validation, developer-only oracle frontends, and the
  P0 crucible. Oracle processes stay outside shipping dependency graphs.
- `generated/`: ignored build output. Only its policy README is tracked.
- `docs/`: architectural contracts. A behavior change is incomplete until its
  contract changes with it.
- `tests/`: CTest entry points and deterministic corpora. Tests may consume
  local ignored dumps but may not copy them into the source or build tree.

## Required work loop

1. Confirm the machine profile and exact input digests.
2. Validate the first result from every new tool against a known case or a
   second source.
3. Make the smallest class-level change in the proper source subsystem.
4. On Windows run `build.ps1`; it selects a native toolchain and stops on the
   first configure, build, policy, or test failure.
5. If invoking CMake elsewhere, build and run CTest with `--no-tests=error`;
   policy is a dependency of every registered first-party target.
6. Regenerate derived code when its producer changes; never patch the result.
7. After every runtime execution, inspect `dispatch_misses.log` and the
   post-mortem report before debugging a later symptom.
8. For a behavioral claim, compare at a shared architectural checkpoint and
   record the first divergence, writer/producer, classification, and oracle.
9. If available evidence cannot decide a PSP behavior, add or update its stable
   `docs/HARDWARE_ORACLE.md` queue item and keep the affected scope fail-closed;
   do not repeatedly ask for hardware or block unrelated work.

## Generated and runtime-compiled code

Generated C is evidence, not authority. Build-time output is sharded and
written only when changed. Runtime native shards are compiled in an isolated
worker, activated only at deterministic dispatch boundaries, and regenerated
from manifests rather than loading persisted native blobs. Exact live bytes
must match before activation.

Unknown executed code falls to the shared-decoder interpreter only where the
plan explicitly permits the interpreter floor. Unknown instructions fail with
structured context. A dispatch miss is a coverage lead, not permission to
manufacture a result.

## Completion standard

An implementation is complete only when the root cause or specification is
identified, the relevant bug class is covered, the build and policy gates pass,
and a deterministic test exercises the behavior. Milestone completion requires
the exact observable gate in `PLAN.md`; intermediate counters do not substitute
for the end-to-end outcome.
