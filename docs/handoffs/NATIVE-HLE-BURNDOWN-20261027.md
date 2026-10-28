# Native CPU and HLE delivery burndown

Owner handoff, 2026-10-27. Work is **paused**. Saving this document does not
authorize implementation, builds, tests, games, hardware captures or subagents.
A subsequent owner instruction invoking this handoff authorizes its execution.

[PLAN.md](../../PLAN.md) remains the sole authoritative execution plan and
burndown. This document preserves the owner's requested opportunity list and
the scoped execution brief. On activation, reconcile the selected actions into
PLAN rather than maintaining a competing queue here. Track implementation and
evidence in central Beads.

## Workspace and preserved state

- Worktree: `F:\Projects\psprecomp\wt-native-services-20261020`.
- Branch: `strategy/native-services-20261020`.
- Implementation baseline at this check-in: pushed commit `2d94426`.
- Inspect current state and preserve subsequent work. Do not reset the tree.
- Pending texture-color changes are uncommitted: the GPU job, software-reference
  and GPU comparison tools, both-renderer route diagnostics, build selection,
  associated tests and GPL notices. Final checks and integration remain pending.
- Preserve unrelated parked changes in `tools/pspref/sysmem/run_reference.py`,
  `tools/pspref/threadman/README.md`, `creation_fixture.py` and
  `vsh_creation_fixture.py`. They are not part of the texture-color package.
- Private resume checkpoint:
  `G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\CHECKIN_NATIVE_HLE_20261027.json`.

The existing goal is paused, not completed. This documentation commit does not
close product or contract gates.

## Outcome and immediate scope

Deliver a responsive genuine PSP XMB and native *God of War: Chains of Olympus*
UCUS98653 through title and a defined basic-gameplay slice. The product target is
**native CPU plus performant native HLE**, backed by functioning, reproducible,
bounded LLE counterparts. LLE may be slow.

Existing GoW runs reach real title/difficulty selection, the opening movie and
Attica movement, attacks, enemy defeat, orb collection and pause/resume. This
justifies targeted engineering on the exercised route. Sustained natural
progression, two fresh five-minute gameplay routes, checkpoints and native
save/fresh-process reload remain unqualified. Movie/menu time does not count as
five minutes of gameplay.

The first useful sequence after authorization is:

1. Finish review, checks, documentation and integration of the pending
   texture-color correction. Preserve all positive and rejected evidence.
2. Qualify the reached GPU rendering and memory/completion boundaries while
   retaining the working portable renderer and independent reference fixtures.
3. Extend natural Attica gameplay through progression/checkpoint and native
   save/reload where reached. Advance this playable slice alongside focused
   correctness work; do not make unrelated graphics perfection a prerequisite.
4. Measure the built route at original simulation/content cadence, then choose
   additional native jobs from actual cost and reached failures.
5. Complete the two fresh five-minute routes and XMB interactive performance/
   remaining contract qualification. Record unavailable coverage honestly.

The opportunity list below is a backlog, not a commitment to implement every
candidate. Larger speculative replacements must earn their place through
profiling or a reached defect. Do not require all opportunities before useful
gameplay or XMB delivery.

## Architecture and acceptance

- Follow XboxLLE's interchangeable subsystem approach and the recent NDS/SNES
  native work: replace whole jobs, batch publication/device work, reuse valid
  results and avoid duplicate rendering. Compiling a donor service is a starting
  point; removing actual cost is the performance objective.
- Preserve static native CPU execution. The accepted approximately 0.15%
  interpreted XMB residual is fine; a runtime JIT is not a substitute for the
  static-native requirement.
- Many LLE instructions, calls or device interactions may become one native HLE
  operation. Match returns, required memory effects, errors, ownership/lifetime,
  callbacks, completion/wakeup order and relevant guest-visible time.
- Internal algorithms, private structures, polling and instruction histories
  need not match. Document and qualify permitted observable tolerances; do not
  invent a tolerance to hide a failure or require exact private state universally.
- Keep the bounded reference buildable and runnable. Exercise the actual adopted
  implementation and demonstrate that a meaningful mismatch is caught. A shared
  software function can qualify its declared operation but is not independent
  proof of the complete LLE device or service.
- Use build-selected implementations and one authoritative memory, allocator,
  UID and scheduler domain per running implementation. Separate slow reference
  processes are sufficient; continuous dual execution is unnecessary.
- HLE performance must meet the selected original simulation/content cadence.
  Distinguish fresh images, presents, guest vblanks and simulation progress.
  Faster guest clocks, repeated presents or fabricated completion cannot pass.
- Qualify optimizations per affected game. Neutral/inconclusive results are
  acceptable; reproducible regression in one game cannot be offset by another.
  Use central campaign `beads-2wy8.1`; label the package each game received.
- Use bounded, matched before/after samples; expand only for a concrete unresolved
  finding. Reuse existing evidence. After two unsuccessful experiments, reassess
  the approach rather than accumulating more tuning.
- Keep portable implementations and the working game route available. Preserve
  attribution; prefer permissive reuse when comparable, with GPL acceptable
  subject to its applicable source/distribution obligations.

## Established foundation

- Genuine XMB boots and navigates; the earlier measured startup/navigation route
  has 99.84973% static native CPU coverage. Expanded-menu coverage is unmeasured.
- Three finite 78-case sweeps are reviewed: 73 scoped first-boundary/error-return
  outcomes and five declared no-entry failures per sweep. A separate
  930.828-second soak passes. Deeper features and whole-product gates stay open.
- Selected allocator, mutex and Registry boundaries have bounded reference pairs.
- Native GoW reaches the opening gameplay slice. GPU rendering demonstrates a
  large reduction in rendering cost, while general correctness and interactive
  product performance remain open.
- The pending native texture-color operation matches its runnable software
  reference in 2,097,152 cases. The old compiled GPU formulas produce 903,984
  differing channels. Scope excludes input conversion, interpolation, sampling,
  blending, framebuffer ownership, callbacks and whole-GE qualification.
- The fresh old/corrected GoW pair completes 6,001 callbacks in 30.922/30.969 host
  seconds and 30.46875/30.765625 process CPU seconds. This is neutral/inconclusive,
  not a proven win or regression, and not desktop frame/input/audio qualification.
  Preserve the earlier separated timing observations and their caveats.

## Full opportunity list

"Measured" identifies an existing cost/result. "Candidate" identifies a
hypothesis requiring attribution. Completion is defined by behavior and the
relevant performance gate, not source counts or successful compilation.

| # | Opportunity | Position and completion target |
|---|---|---|
| 1 | Pending texture-color correction | Implemented, uncommitted. Finish review, remaining checks, documentation and commit; retain bounded reference and old-formula rejection. Cost is neutral/inconclusive. |
| 2 | Existing GoW GPU renderer | Largest measured GoW opportunity. Resolve reached rendering, memory visibility and completion effects. Preserve portable software rendering. |
| 3 | Accelerated XMB rendering | Earlier D3D11 diagnostic CPU cost is much lower. Qualify framebuffer ownership, completion and relevant output differences before promotion. |
| 4 | Actual interactive performance | Establish normal-clock fresh frames, frame-time tails, semantic input latency, audio/A-V, startup and CPU/GPU/I/O costs. Headless throughput is supporting evidence. |
| 5 | Guest progress versus presentation | Find repeated presents, duplicate images and unnecessary conversions; remove redundant host work while retaining guest captures and timing. |
| 6 | Remaining native run-loop attribution | XMB run-loop cost dominates; housekeeping is tiny. Separate CPU, GE, services and waits only enough to select a substantial next change. |
| 7 | Larger static native CPU regions | Candidate: reduce dispatch, state publication and handoffs across connected regions. Preserve exceptions, interrupts, callbacks and mutable code. |
| 8 | Direct linking and target resolution | Candidate: extend successful indexed dispatch where remaining lookup cost is material. Preserve validation/invalidation; do not chase accepted fallback for its own sake. |
| 9 | RAM access and code-write tracking | Candidate: specialize safe ordinary RAM and coalesce redundant checks. Retain MMIO, alias, alignment, code-write and cache-maintenance semantics. |
| 10 | Whole mathematical jobs | Candidate: use attributed matrix, transform, skinning or related VFPU families for native kernels. Compare aliasing, rounding and caller results. |
| 11 | GE batching and decoded-command reuse | Candidate: batch submissions and reuse unchanged decoded lists with complete content/generation/state identities; preserve live effects and continuation. |
| 12 | Geometry and resource-result reuse | Candidate: cache transformed geometry, decoded textures or pipelines using complete dependencies and lifetime invalidation. |
| 13 | Duplicate rasterization/readback | Candidate: produce the authoritative image once and materialize secondary images when needed; preserve framebuffer access, feedback and captures. |
| 14 | Transfer/conversion batching | Candidate: consolidate uploads, copies and codec-buffer conversions while preserving overlap, partial writes, visibility and ownership. |
| 15 | Event-driven scheduling/device advancement | Candidate: advance between meaningful events instead of unobservable polling/ticks. Preserve callback, interrupt, wakeup, timeout and guest-time contracts. |
| 16 | Native audio jobs | Candidate: batch decode, mix, resample and submission where material; preserve progression, buffers, underflow behavior and A/V. |
| 17 | File/media I/O services | Candidate: coherent buffering, read-ahead and host batching for reached assets; preserve bytes, offsets, EOF, errors, cancellation and completion. |
| 18 | Production diagnostic overhead | Keep expensive histories, full-memory hashes and image comparisons off when disabled. Retain cheap health counters and explicit diagnostic modes. |
| 19 | Synchronization contracts | Extend uncontended results to reached contended waits, wakeups, timeouts, cancellation, callbacks, thread exit and object destruction. |
| 20 | GE ownership/completion contracts | Compare CPU/MPEG writes, overlap, GPU-newer data, framebuffer aliases, render-to-texture, readback, list lifetime and callbacks. |
| 21 | Media/audio lifecycle contracts | Compare initialization, buffer ownership, stream tails, natural completion, cancellation, errors and A/V behavior. Codec fixtures alone are insufficient. |
| 22 | Memory/object lifetime contracts | Extend the partition-2 slice only as exercised: allocator families, alignment, exhaustion, invalid pointers, stale handles and destruction. |
| 23 | File/device service contracts | Compare actual bytes, position, errors and asynchronous completion for reached XMB/GoW APIs. |
| 24 | Remaining providers and CPU boundaries | Qualify reached Registry types/persistence, RTC, Power, controller and module lifecycles. Extend CPU/ABI cases for exposed gaps. |
| 25 | GoW natural progression | Two fresh five-minute gameplay routes with movement, attacks, enemy defeat and natural progression/checkpoints. Warps cannot satisfy bypassed checks. |
| 26 | GoW pause/failure/persistent saves | Validate pause/resume, reached death/retry, native save and fresh-process reload where available. Preserve owner saves. |
| 27 | GoW complete media experience | Resolve opening stream-tail accounting, natural transition, audio quality and A/V. Keep the real movie path. |
| 28 | XMB Camera | Resolve the no-entry outcome or establish correct reference-backed missing-device behavior. Physical-camera operation is separate coverage. |
| 29 | XMB browser/guides | Address Browser, Online Instruction Manuals, Internet Radio About and RSS Channel Guide. Distinguish local launch/error/cancel behavior from external availability. |
| 30 | XMB networking/cancellation | Resolve the observed 8002013A paths and provider behavior. Restoring retired services or account login is not implied. |
| 31 | Deeper XMB functions/persistence | Exercise selected setting changes/restarts and available photo, music, video, storage and utilities beyond first entry. Use disposable fixtures for destructive actions. |
| 32 | PSP model coverage | Qualify coherent 1000/2000 memory domains, then reached 3000/Go/Street differences. Choose a qualified later-model default while retaining the 1000 profile. |
| 33 | Existing remote debug surface | Finish bounded health, screenshots, input, service/completion history and failure retention through current infrastructure; reliable release and measured overhead. |
| 34 | Selective donor reuse | Prioritize exact-game GoW. Revisit Killzone D3D12 for a demonstrated need; use Yakumo, LCS/Jessica, Tekken and Nakagawa for reached gaps. |
| 35 | Reproducible builds/references | Consolidate supported recipes, frozen dependencies and reference commands; reduce repeated setup without losing provenance or adding competing runtime domains. |
| 36 | Portable/licensed delivery | Preserve portable builds, gate optimized dependencies, retain notices and applicable source materials, prepare one current deliverable. |
| 37 | Owner handoff | After technical qualification, provide requested normal-window/audio previews and concise remaining checks, retain acceptance and finish reviewed delivery. |

## Donor and precedent selection

[DONOR_INVENTORY.md](../DONOR_INVENTORY.md) owns pinned candidates and component
license findings. Prefer demonstrated behavior, low integration cost and measured
benefit over accumulating alternative implementations. Shared ancestry is not
independent corroboration.

- Exact-game GoW is the first renderer/kernel/media reuse candidate because its
  actual native route is already running.
- Killzone's pinned D3D12 backend remains an alternative for a demonstrated gap;
  compile evidence is not a qualified integrated backend.
- Yakumo, Jessica/LCS, Tekken and Nakagawa remain useful reached-service donors.
- NDS engine `52f2414`, `docs/native-services-20261026.md`: native execution,
  reduced code-write work, complete math/submission jobs and per-title selection.
- SNES engine `5ac4b98`, `docs/PERFORMANCE.md`: event-driven native audio timing,
  deferred independent image materialization, shared raster jobs and per-game
  cost qualification. Reuse the method; PSP needs its own behavior and costs.

## Tracking and evidence

Use the existing central hierarchy; do not create a parallel backlog:

- `beads-tud.30`: native delivery parent.
- `.30.11`: shared allocation/lifetime contracts; `.30.14`: synchronization/providers.
- `.30.13`: GE/renderer; `.30.10`: media; `.30.16`: product performance.
- `beads-yge2.2`: GoW playable slice.
- `.30.15`: XMB; `.15.2` finite sweep already closed for its bounded scope;
  `.15.7` Camera, `.15.8` browser/guides, `.15.9` networking remain open.
- `.30.15.6`: model memory/default; `.30.17`: native integration/licensing.
- `beads-2wy8.1`: optimization campaign; use its campaign label and per-game rows.

Retain reproducible commands, source/binary identities, selected package/settings,
raw samples and meaningful rejection evidence. Update PLAN and Beads at actual
milestones. Close issues only for validated scope. Keep remaining contract,
functional and performance coverage explicit.

Existing results:

- [Native GoW GPU](../GOW_NATIVE_GPU_RESULTS.md).
- [Finite XMB sweeps](../XMB_MENU_SWEEP_RESULTS.md).
- [XMB content/cost limits](../XMB_CONTENT_COST_RESULTS.md).
- [Native delivery checklist](../reference-results/NATIVE-DELIVERY-GATES-20261022.json).

## Boundaries and deferred work

Work serially. No subagents or new PSP hardware captures are authorized by this
handoff. Use bounded muted/headless automation with disposable profiles; do not
control the desktop or launch owner-facing windows without an explicit handoff
request. Hardware remains an oracle when an unresolved ambiguity eventually
justifies a separately authorized capture.

Check storage readiness/load before substantial work. C: is permitted, with
bounded use and cleanup; prefer other drives when practical. Follow bounded
search and native Windows cleanup rules. Preserve owner profiles, native saves,
inputs and active raw evidence. Track retained temporary data and cleanup needs.
Never edit generated output or commit firmware, keys, game assets or binaries.

Defer accepted residual CPU coverage, full cold firmware boot as a delivery
prerequisite, exhaustive unrelated ISA/kernel/device work, tiny raster experiments
without a concrete question, speculative backend/game expansion and repeated
completed sweeps or broad benchmark matrices. Strict firmware research remains
preserved separately; it does not block a bounded replacement reference.

Execution ends with reviewed implementation and pushed commits, updated evidence,
a qualified playable GoW slice and responsive genuine XMB, subject to explicitly
recorded external prerequisites and requested owner handoffs. Another
research-only plan does not satisfy the resumed goal.
