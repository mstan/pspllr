# PSPLLR repository constitution

`PRINCIPLES.md` is the architectural authority and `DEBUG.md` is the
investigation contract. [PLAN.md](PLAN.md) is the sole active execution plan and burndown. This file
defines the working boundary for agents and contributors; it does not weaken
those documents.

## Project identity

PSPLLR owns the product/runtime; `psprecomp` remains a repository/tool identifier.
The framework statically recompiles PSP Allegrex software to C. The strict research
route runs the real recompiled PSP 6.61 firmware on a PSP-1000 machine model;
the LLE firmware is its operating system. A separate native product route may
stage a genuine VSH surface and explicit AOT/HLE service contracts for a chosen
pilot. The routes are selected at build/startup and never switch live. Production
guest CPU execution is AOT with explicitly recorded owner-accepted residual
interpretation where qualified (current MMX route99.839769%). Do not select a
JIT or hide fallback; strict AOT-only remains a diagnostic. Native HLE
is default, with explicit coherent opt-out to runnable LLE counterparts; current
missing counterparts remain unqualified. A
real NID dispatcher and implemented NID HLE services are valid product
components; fabricated success or a hidden fallback to host behavior is not.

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
- lowers a PSP syscall to a hidden host NID call on the strict route instead of
  entering the real COP0 exception path;
- makes a native product service without documenting its guest ownership,
  pointer, allocation, cache-visibility and memory-range contract;
- treats cached aliases, the two CPUs, or bus masters as coherent by default;
- free-runs either CPU past a cross-CPU visibility boundary;
- uses `printf`, ad hoc log files, pause/step, or arm-then-capture probes for
  runtime diagnosis;
- imports a donor implementation without its compatible component license,
  notices, pinned provenance and applicable source/build obligations, or links
  host HLE into strict firmware execution; GPL donor reuse in the explicit
  native product is permitted by the owner and PRINCIPLES.md;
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
for the end-to-end outcome. Native product milestones additionally require a
compile/link-time route identity, owned-input manifest, implemented service
tests and a comparison against a working original-firmware counterpart such as
the qualified external floor. A qualified external run does not claim native or
strict completion.
