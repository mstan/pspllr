# Native CPU and HLE delivery burndown

Owner handoff, refreshed 2026-10-28. The owner activated the saved checkpoint
with a new October 28 goal; **work is active** under that authorization.
Consult PLAN for current execution status. Historical pause details below
preserve the earlier check-in rather than overriding the later authorization.
The existing filename is retained so earlier links and slash goals remain valid.
Saving this document does not authorize implementation, builds, tests, games,
hardware captures or subagents.
A subsequent owner instruction invoking this handoff authorizes its execution.

[PLAN.md](../../PLAN.md) remains the sole authoritative execution plan and
burndown. This document preserves the owner's requested opportunity list and
the scoped execution brief. On activation, reconcile the selected actions into
PLAN rather than maintaining a competing queue here. Track implementation and
evidence in central Beads.

## Workspace and preserved state

- Worktree: `F:\Projects\psprecomp\wt-native-services-20261020`.
- Branch: `strategy/native-services-20261020`.
- Saved implementation baseline: pushed commit `78253e4d37d2733fc88f57209fe9a6556d1726fa`.
- Inspect current state and preserve subsequent work. Do not reset the tree.
- Texture-color correction and its bounded comparison were integrated in
  `696d9e4`; natural ballista/floor/lower-room progression and the GPU controller
  route were integrated in `78253e4`.
- The three GoW QA files pending at the saved check-in have now received bounded
  review, with an additional inherited-environment correction in `run_route.py`.
  The [fresh Cyclops/menu result](../GOW_CYCLOPS_MENU_RESULTS.md) records actual
  execution, source provenance and remaining limits. These changes are host QA
  support, not a promoted performance implementation. Preserve later work.
- Preserve unrelated parked changes in `tools/pspref/sysmem/run_reference.py`,
  `tools/pspref/threadman/README.md`, `creation_fixture.py` and
  `vsh_creation_fixture.py`. They are not part of the texture-color package.
- Private evidence root:
  `G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022`.
  The prior checkpoint `RESUME_NATIVE_PROGRESS_78253e4.json` and the newer
  receipts listed below are retained there. Bulk evidence remains outside Git.

The current goal remains active and incomplete. Neither this handoff nor the
bounded QA/progression milestone closes product or general contract gates.

## Outcome and immediate scope

Deliver a responsive genuine PSP XMB and native *God of War: Chains of Olympus*
UCUS98653 through title and a defined basic-gameplay slice. The product target is
**native CPU plus performant native HLE**, backed by functioning, reproducible,
bounded LLE counterparts. LLE may be slow.

Existing GoW runs reach real title/difficulty selection, the opening movie,
Attica movement, attacks, enemy defeat and orb collection. Natural ballista,
burning-ship, floor-opening and lower-room progression now run. A later run
opens the lower-room door, reaches the Cyclops QTE, dies after a missed input
cue and returns through Restart From Last Checkpoint. These are useful actual
gameplay boundaries and justify focused work on the reached renderer,
synchronization, media and service contracts. They do not justify implementing
the entire speculative list. Two fresh five-minute gameplay routes and native
save/fresh-process reload remain unqualified. Movie/menu/tutorial/idle time
does not count as five minutes of active gameplay.

The owner's subsequent October 28 clarification and continuation replace the
previous ordering with eight delivery packages in **PLAN's Next execution**:
preserve checkpoint/measure current costs; accelerated native XMB; early human
XMB preview; accelerated native GoW; reached expensive/broken execution paths;
the defined GoW gameplay slice; scoped XMB completion; reviewed delivery.
XMB is the first visible handoff. Measure while developing contract comparisons;
do not require complete subsystem qualification before trying a candidate.
This handoff supplies context and conditional opportunities, not a second queue.

The current pushed baseline is `484af6e`. Preserve subsequent GoW GE prototype
changes (`ge_job.py`, `ge_translation_observe.py`, `GeJobCppReference.h`,
`cpp_job_reference.py`, `depth_layout_port.h`) and the four unrelated parked
SysMem/ThreadMan files. The compiled depth candidate is not yet validated.

The opportunity list below is a backlog, not a commitment to implement every
candidate. Larger speculative replacements must earn their place through
profiling or a reached defect. Do not require all opportunities before useful
gameplay or XMB delivery.

## Architecture and acceptance

- Latest owner ordering (October 28): final LLE correctness comparison remains
  required but is deferred for now. Current native HLE integration, performance
  work and human previews preserve combined-boundary inputs and required
  observable outputs without waiting for exhaustive reference qualification or
  iterating every internal step. Retain existing references, boundary/input
  evidence and explicit unqualified scope for the eventual comparison. This
  ordering overrides older comparison-first wording below; PLAN owns execution.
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
- Many LLE **subsystems** may also become one native HLE implementation. Choose
  the replacement boundary around remaining observers, not existing subsystem
  names. Internal interfaces can disappear; include dependent consumers where
  appropriate. Keep a runnable counterpart for the combined boundary.
- LLE owns exhaustive accuracy for its declared supported behavior; distinguish
  that requirement from the current scaffold's unproven scope. HLE matches the
  current LLE contract and follows corrections to it. Early human validation and
  candidate performance measurements do not wait for global qualification.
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
- The integrated native texture-color operation matches its runnable software
  reference in 2,097,152 cases. The old compiled GPU formulas produce 903,984
  differing channels. Scope excludes input conversion, interpolation, sampling,
  blending, framebuffer ownership, callbacks and whole-GE qualification.
- The fresh old/corrected GoW pair completes 6,001 callbacks in 30.922/30.969 host
  seconds and 30.46875/30.765625 process CPU seconds. This is neutral/inconclusive,
  not a proven win or regression, and not desktop frame/input/audio qualification.
  Preserve the earlier separated timing observations and their caveats.

## Saved checkpoint and subsequent progress

These October 28 observations supplement the committed results; they do not
close another product, general LLE or performance gate.

| Retained run | Actual outcome | Limit |
|---|---|---|
| `route-gpu-compact-door-20261028-01` | Completed 22,575 callbacks in 175.172 host seconds; shortened recorded idle/menu gaps, repeated natural lower-room progression | Did not open the door; callback count is not active gameplay duration |
| `route-gpu-paced-door-20261028-01` | Prototype stopped by request after the missing idle-hook registration was found | Rejected prototype; not a passing pacing or gameplay run |
| `route-gpu-paced-door-20261028-02` | Door opened, Cyclops/QTE appeared, death menu and checkpoint return observed in selected captures | Native scheduler budget stopped at 54,708 of 60,000 requested callbacks after 900.938 host seconds; status remains `scheduler_stopped` despite child exit 0 |

The last run reports no called unimplemented functions. It misses the Cyclops
Circle cue because the last acknowledged mash ends before the cue; this is not
evidence of a game implementation defect. Native save was not reached, and its
private `ms0` remained empty. The boot-time profile AUTOLOAD returned the
implemented no-data result; it does not establish save/write/reload support.
START opens PowerUp; SELECT Pause/Options still needs its separate check.

The optional QA limiter waits on host time at existing virtual deadlines after
an explicit threshold. It defaults off, clears an inherited limiter environment
variable and does not change guest clocks or skip work. The corrected run's
first 22,122 frame/time/primitive/vertex rows match the compact control before
the deliberate menu input. That is a bounded diagnostic comparison, not full
state or LLE equivalence. A sampled paced interval took about 1.50 host seconds
per guest second: performance is not qualified. The limiter cannot make a slow
implementation meet cadence.

At the saved check-in, the builder advertised `headless_realtime_supported`
unconditionally; deriving it from the actual SDL-enabled build remained open.
A non-SDL syntax-only check does not prove pacing support. The launcher also
had a post-run stop-reason metadata addition made after the older observed run;
its newer source hash must not be attributed to that older execution. Earlier
checks recorded 29 host methods and source-policy passes; the documentation-only
check-in did not rerun or broaden them.

Subsequent activation resolved that capability concern and ran the present
launcher with a frozen source set: [the fresh result](../GOW_CYCLOPS_MENU_RESULTS.md)
completes 48,000 callbacks, survives the Cyclops sequence, renders SELECT
Pause/Options and returns to gameplay. Attacks, death/checkpoint return and an
open chest lid are observed. Health gain, two active five-minute routes, saves,
general LLE and performance remain unqualified. Preserve the older incomplete
receipts above as historical evidence rather than replacing their outcomes.

Exact recorded-input replay now supports candidate binaries and closed failed
sources without changing their original outcomes. Two actual 6,001-callback
prefix runs each match all 6,001 common counter/time rows and 50 common PNGs;
the final implementation is exercised across different host builds. See the
[replay result](../GOW_CYCLOPS_MENU_RESULTS.md#recorded-input-replay). This does
not close a five-minute gameplay, independent LLE or performance gate. The
shortened ballista route reaches the lower room; healing remains unverified.

Receipt SHA-256 identities under the private evidence root:

| Relative receipt | SHA-256 |
|---|---|
| `route-gpu-compact-door-20261028-01/receipt.json` | `5c300225fef21e3103bbf22b6e800d2964ad2439695f132c5e86c6b7ce2b85bb` |
| `route-gpu-paced-door-20261028-01/receipt.json` | `300ff90c86098f8d5457852977d3107093e32d6178fbd4628815e8a88243f1e7` |
| `route-gpu-paced-door-20261028-02/receipt.json` | `41fa2b06c33b767c9d10a01d291fa7034149b43002b0e1acae6211129dacfacd` |
| `controller-gpu-paced-build-20261028-02/receipt.json` | `915c3c563cf445688540769be4d719a531fe6a33cad8d0920d637fbf8f86e41c` |

The last build's executable SHA-256 is
`5c2b4cd61ccba50d170e1a1432cac45240abb2468a7c645064fc6f1d933c69db`.
Retain these raw runs, source/build receipts, actual input, command
acknowledgments and selected captures for the next comparison. Clean obsolete
agent-created builds after their evidence is preserved; do not delete private
saves, owned assets or useful active evidence.

## Full opportunity list

**October28 superseding direction:** [PLAN's current ledger](../../PLAN.md#burndown-chart-and-full-catalog-ledger)
owns execution, row statuses and the added PSPLLR ownership/AOT-only/native-HLE
opt-out/runnable-LLE-floor packages. The MMX preview is a modified donor app,
not standalone owned-runtime delivery. Work the optimization catalog before
further gameplay exploration; keep GoW-specific rows parked and unfinished.
Older accepted-residual and GoW-next-action prose is historical. Substantial
licensed donor reuse is permitted; preserve actual behavior and attribution.

"Measured" identifies an existing cost/result. "Candidate" identifies a
hypothesis requiring attribution. Completion is defined by behavior and the
relevant performance gate, not source counts or successful compilation.

| # | Opportunity | Position and completion target |
|---|---|---|
| 1 | Texture-color correction | Integrated in `696d9e4` for its bounded byte-operation scope. Retain runnable reference and old-formula rejection; do not redo the completed package. Cost is neutral/inconclusive. |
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
| 25 | GoW natural progression | Ballista/floor/lower-room and survived Cyclops progression observed. Two fresh five-minute active routes with movement, attacks, defeat and progression/checkpoints remain open. Warps cannot satisfy bypassed checks. |
| 26 | GoW pause/failure/persistent saves | START PowerUp and SELECT Pause/Options returns plus death/checkpoint return observed. Native save and fresh-process reload where reached remain open. Preserve owner saves. |
| 27 | GoW complete media experience | Resolve opening stream-tail accounting, natural transition, audio quality and A/V. Keep the real movie path. |
| 28 | XMB Camera | Resolve the no-entry outcome or establish correct reference-backed missing-device behavior. Physical-camera operation is separate coverage. |
| 29 | XMB browser/guides | Address Browser, Online Instruction Manuals, Internet Radio About and RSS Channel Guide. Distinguish local launch/error/cancel behavior from external availability. |
| 30 | XMB networking/cancellation | Resolve the observed 8002013A paths and provider behavior. Restoring retired services or account login is not implied. |
| 31 | Deeper XMB functions/persistence | Exercise selected setting changes/restarts and available photo, music, video, storage and utilities beyond first entry. Use disposable fixtures for destructive actions. |
| 32 | PSP model coverage | Qualify coherent 1000/2000 memory domains, then reached 3000/Go/Street differences. Choose a qualified later-model default while retaining the 1000 profile. |
| 33 | Existing remote debug surface | Finish bounded health, screenshots, input, service/completion history and failure retention through current infrastructure; reliable release and measured overhead. |
| 34 | Selective donor reuse | Prioritize exact-game GoW. Revisit Killzone D3D12 for a demonstrated need; use Yakumo, LCS/Jessica, Tekken and Nakagawa for reached gaps. |
| 35 | Reproducible builds/references | Exact actual-input/observed-RTC replay now matches two real-game prefixes, including different host binaries. Keep source outcomes and prefix scope explicit; extend supported build/reference recipes without competing runtime domains. |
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

One additional source-only lead is preserved for catalog reconciliation on
resumption: [Olympus](https://github.com/arnaldolima1/gow-chains-of-olympus-pc/tree/0a374068769b13d11886af3f11acb1c84407ea7a),
parent `0a374068769b13d11886af3f11acb1c84407ea7a`, PortableKit gitlink
`73a6d93474ad5ad90e4f073b6e6e465588833e48`. Its frozen parent/runtime license
files say MIT, but component/transitive review is unfinished. Private source
receipts are at `G:\Temp\Codex\psprecomp\donor-olympus-20261028\receipt.json`.
Nothing was adopted or built. Its EU input profile differs from owned US
UCUS98653, Windows support is unqualified, and reported performance with
frameskip is not our acceptance evidence. Do not copy disabled writeback or
movie shortcuts. Its command-fetch window optimization also targets a cost
already avoided by the current local inline RAM fetch; skip a redundant port.

## Burndown order and workflow improvements

The revised eight-package order in PLAN supersedes the earlier gameplay-first
selection table. The numbered opportunities above remain conditional inputs:
select accelerated native XMB and early owner validation first, then the reached
GoW graphics/gameplay route, additional measured or broken execution paths,
scoped XMB completion and delivery. Neither consumer's complete qualification
blocks useful work on the other. Do not create a separate issue per internal
subsystem when one combined native replacement owns the external contract.

Reuse the compact route and existing references instead of replaying movie,
idle and observer delays for each small change. Batch compatible native jobs
and checks; investigate only enough to choose an implementation. Distinguish a
configured budget stop, missed test input, pre-existing defect and new
regression before changing runtime code. Keep observer captures proportionate
and separate QA pacing from performance measurement. Use matched per-game
samples and reassess after two unsuccessful optimization experiments. Do not
count a larger function inventory, more documents or callback totals as product
completion, and do not turn this opportunity catalog into 37 mandatory gates.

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
- [Integrated texture-color comparison](../NATIVE_TEXTURE_COLOR_RESULTS.md).
- [Natural GoW progression](../GOW_NATURAL_PROGRESSION_RESULTS.md).
- [Cyclops progression and actual Pause/Options](../GOW_CYCLOPS_MENU_RESULTS.md).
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
