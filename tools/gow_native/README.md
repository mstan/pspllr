# Exact-game native candidate

The [native texture-color result](../../docs/NATIVE_TEXTURE_COLOR_RESULTS.md)
adds a shared byte-domain GPU job and runnable original software-function
comparison. `gpu_texture_color_check.py --output <fresh-private-directory>` runs
both the native job and old-formula negative without booting a game. The game
builder defaults to the corrected job; GPU rendering remains experimental.
`run_route.py --renderer both --compare-at 1199` uses the donor's dual-renderer
diagnostic with an explicit whole-game build receipt and matching route config;
it is not an independent LLE or performance comparison.

This separately built candidate adapts the pinned GoW donor in
[the catalog](../../docs/DONOR_INVENTORY.md). It is a GPL experiment with one
allocator, object UID table, scheduler and guest-memory arena. It does not link
into the strict runtime or replace the retained MIT player/portable renderer.
The bounded allocator comparison passes; the full game, media, other services
and performance are still being qualified. See
[results](../../docs/GOW_EXACT_CANDIDATE_RESULTS.md).

Keep every input, generated translation, dependency, binary, save and capture
outside version control on F:/G:. Use an owned UCUS98653 revision 1.00 image.
The receipt records its identity; this repository supplies no game material.
The pinned donor is `DrummingBird1/gow-psp-recomp` at
`ef886b037bf936921835f563e03008dea87dfa3e`. Preserve its license and notices.
GPL terms are available in [the retained license](../../docs/licenses/GPL-3.0.txt).
The dependency closure has separate SDL, ATRAC, OpenH264, libchdr and libkirk
terms. These tools do not establish distribution clearance.

## Prepare and select the game profile

The current comparisons reuse the frozen MSVC Release build under the private
`gow-exact-candidate-20261022/upstream/build/cmake_full` tree. It uses VS 2022
x64, `GAME=UCUS98653_full`, `GOW_WINDOW=ON`, `SDL_STATIC=ON`, and dependencies
under the same G: task root. Downloads are pinned by the donor CMake manifests.
Never modify the frozen objects or generated files manually.

For a fresh checkout, prepare its runtime before building. This removes unknown
HLE calls' success fallback and fixes block-head/null and stale-UID behavior.
Preparation rejects an unexpected revision or pre-existing source modifications.
Use a new output for every invocation; set process-local paths before tools:

```powershell
$work = 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022'
$env:TEMP = "$work\tmp"
$env:TMP = $env:TEMP
$env:PYTHONDONTWRITEBYTECODE = '1'
python -X utf8 tools/gow_native/prepare_candidate.py --source "$work\upstream" `
  --output "$work\adaptation-new"
```

The preserved initial baseline was generated from `EBOOT.BIN`. The upstream
generator selects runtime bindings by the ELF basename, so that build had an
incorrect game identifier and omitted the existing coroutine replacement.
`build_profile.py` verifies the owned executable and pinned generator inputs,
copies the input to `UCUS98653_EBOOT.BIN`, runs the original generator into a
new private directory and checks the binding. It recompiles only the two
changed units and relinks without changing the baseline. This correction adds
no continuation aliases and bypasses no guest routine.

```powershell
python -X utf8 tools/gow_native/build_profile.py --source "$work\upstream" `
  --adaptation-receipt "$work\adaptation-01\receipt.json" `
  --elf $ownedDecryptedElf --output "$work\profile-new"
```

The private build receipt pins compiler commands, all direct object/library
hashes, generator/NID inputs and resulting executable. This incremental recipe
requires the recorded baseline/tlogs; it is not an arbitrary upstream binary
loader. A new baseline must be reviewed and frozen before reuse.

## Compare the actual dispatcher

Generate fresh references with the maintained
[original-firmware fixture](../pspref/sysmem/README.md), or use its frozen
`reference-05`/`reference-06` reports recorded in the public results.

```powershell
python -X utf8 tools/gow_native/sysmem_contract.py --source "$work\upstream" `
  --adaptation-receipt "$work\adaptation-01\receipt.json" `
  --reference-05 "$allocatorWork\reference-05\reference.json" `
  --reference-06 "$allocatorWork\reference-06\reference.json" `
  --profile-build "$work\profile-correct-01\receipt.json" `
  --output "$work\allocator-contract-new"
```

This executes actual registered `rt_hle` SysMem handlers and their allocator,
not a reimplementation in the harness. Positive UIDs are opaque; mappings
remain after free so stale references reach the real reused-slot case. Both
positive comparisons must pass. The deliberately wrong head result and a
one-object variant restoring the upstream UID-reuse bug must both fail.
Source/build identity checks prevent mixing unrelated objects. RtCtx has no
CP0 state, so the fixture does not claim native CP0 equivalence.

The bounded coroutine counterpart executes the original owned routine through
our strict interpreter; it does not require a full firmware boot:

```powershell
python -X utf8 tools/gow_native/coroutine_lle.py `
  --image "$work\profile-correct-01\gen\image.bin" `
  --image-sha256 32edfaf9a10cd3e8a03eb2bc7b47db6f9f267afe9b2528653d3855aed0741eeb `
  --routine-start 0x08A157B8 --routine-end 0x08A158A0 `
  --max-instructions 58 --output "$work\coroutine-lle-new"
```

It requires the existing `build-native-services` CPU/ISA archives and records
their identities. Three transfers use synthetic legal frames and source-backed
call continuations. They do not pretend to be captured gameplay contexts or
execute the callers between transfers. LLE execution alone is not an HLE pass.

The actual Kernel/fiber counterpart compares normal and deeper-yield-stack
cases, replays the unpatched mismatch and rejects injected register/frame writes:

```powershell
python -X utf8 tools/gow_native/coroutine_native.py `
  --output "$work\coroutine-native-new"
```

The current fixture requires the frozen `coroutine-lle-04` report and verifies
its execution hash. It first reproduces that result with the maintained strict
harness, then derives only the deeper legal input. Its selected whole-game
executable corrects the actual `rt_coro.c` helper by saving the source-frame
pointer in `$t0`, matching original instruction `0x08A1581C`. Original helper,
corrected helper and corrected whole-game executables are separate builds.

## Reproduce an input route

The October 25 owner goal resumes bounded, muted headless GoW implementation
and validation after the finite XMB sweep closure, now recorded at `ef4d957`.
Visible owner-facing launches still need an explicit handoff request. Preserve
private profiles, bounded resource budgets and all earlier stop evidence.

```powershell
python -X utf8 tools/gow_native/run_route.py `
  --exe "$work\profile-correct-01\gow-profile.exe" `
  --image "$work\profile-correct-01\gen\image.bin" `
  --disc "$work\disc\UCUS98653.iso" `
  --build-receipt "$work\profile-correct-01\receipt.json" `
  --config "$work\route-configs\combat-probe-01.json" `
  --output "$work\route-new"
python -X utf8 -m unittest discover -s tools/gow_native -p 'test*.py' -v
```

Routes run software rendering, hidden and muted, with isolated native saves
and cache/temp paths. The JSON configuration explicitly forbids cheats,
fast-forward, movie skipping and content bypass. It records every input and
capture frame. An exact requested frame-limit stop is normal; unexpected
scheduler stops fail even if the process exits zero. Never count presents,
vblanks or step budgets as fresh game frames or a performance pass. Review the
actual pictures and progression; a completed input script alone passes no
gameplay acceptance gate.

The [native GPU candidate](../../docs/GOW_NATIVE_GPU_RESULTS.md) has a separate
whole-game build recipe in `build_gpu_game.py`. Select its pinned receipt and
pass `--renderer gpu` for the Vulkan candidate. The runner rejects packet-only
or unrelated builds before creating a route. `--renderer soft` remains the
default. These diagnostics do not promote general GE/LLE or product performance.

The wrappers explicitly set `RT_GE_THREADS=2`; `--ge-threads 1..32` selects a
different software renderer budget. The pinned Windows donor otherwise uses
every logical processor. This controls GE workers including the calling thread,
not total process CPU, and does not establish original-cadence performance.
Receipts record the effective budget. The original executable stays unchanged.

Future Windows route and live-controller receipts also record `host_process_cpu`:
final kernel/user CPU time across the owned process's threads, OS process lifetime,
average cores used and average CPU percentage normalized over all host logical
processors. Collection uses the retained process handle, never a receipt PID.
It excludes descendant processes and reports an explicit unavailable measurement
on unsupported hosts. This is an average over the entire process, including
startup and I/O, not peak utilization or an isolated gameplay interval. System
clock changes and processor hot-plugging can affect its lifetime/ending-topology
denominator. It does not establish game cadence or qualify performance. The
[bounded check](../../docs/reference-results/GOW-HOST-CPU-ACCOUNTING-20261023.json)
uses authored CPU-loop and sleeping children; no game was launched.

To cancel a future running route without selecting or killing an arbitrary PID:

```powershell
python -X utf8 tools/gow_native/run_route.py --stop-session "$work\route-new\receipt.json"
python -X utf8 tools/gow_native/live_controller.py stop --session "$work\route-live-new\receipt.json"
```

Each command publishes a stop request bound to the unique current session.
Only its parent runner terminates/reaps its own child. A stopped receipt records
`stopped_by_request`; a partial performance CSV remains untouched and is marked
`invalid_or_incomplete`. It cannot qualify performance. Historical receipts
without a session token are deliberately unsupported by this stop mechanism.

## Bounded pixel and GE checks without a game launch

The separate [GPU packet build](../../docs/GOW_GPU_CONTRACT_BUILD_RESULTS.md)
now links against the existing exact-donor SDL3 backend. Its builder compiles
only and never initializes a device. GPU execution and driver-cache storage
remain unqualified; the combined CPU-write/RTT/readback case is observations-only
until it has an independent pixel comparison. Preserve the software checks below.

```powershell
python -X utf8 tools/gow_native/renderer_candidate.py `
  --coroutine-receipt "$work\coroutine-native-root-review-02\receipt.json" `
  --output "$work\renderer-new"
python -X utf8 tools/pspref/ge/run_reference.py `
  --output 'G:\Temp\Codex\psprecomp\ge-contract-20261022\new-reference' `
  --timeout-seconds 30
python -X utf8 tools/gow_native/ge_contract.py `
  --reference-receipt 'G:\Temp\Codex\psprecomp\ge-contract-20261022\new-reference\receipt.json' `
  --renderer-receipt "$work\renderer-new\receipt.json" `
  --output "$work\ge-contract-native-new"
```

All output directories must be fresh. Omit `--renderer-receipt` to check the
unchanged portable renderer. The pixel tool builds a candidate with the matched
game profile/coroutine objects, but launches only its standalone correctness
corpus and short single-threaded kernel benchmark. The GE adapter executes
synthetic packets through the actual native dispatcher. Neither launches a game
or GPU. The [results](../../docs/GE_NATIVE_CONTRACT_RESULTS.md) distinguish the
four supported packet matches, the unsupported stride-2 diagnostic, the kernel
measurement and the remaining product gates.

## Live exploratory input and replay evidence

The optional Windows QA channel supplies normal buttons and analog values at
the existing host latch. It acknowledges consumed samples, supports a bounded
hold in guest latch counts and uses the original `--record-input` recorder.
It changes no guest memory, clock, success flag or content position. A channel
build requires the matched coroutine correction. Build inputs and link response
are hashed; the baseline is preserved.

```powershell
python -X utf8 tools/gow_native/build_controller.py --source "$work\upstream" `
  --adaptation-receipt "$work\adaptation-01\receipt.json" `
  --profile-build "$work\profile-correct-01\receipt.json" `
  --coroutine-contract "$work\coroutine-native-root-review-02\receipt.json" `
  --output "$work\controller-build-new"
python -X utf8 tools/gow_native/live_controller.py run `
  --build-receipt "$work\controller-build-new\receipt.json" `
  --image "$work\profile-correct-01\gen\image.bin" `
  --disc "$work\disc\UCUS98653.iso" --output "$work\route-live-new"
```

While that bounded hidden/muted process runs, use a separate shell:

```powershell
python -X utf8 tools/gow_native/live_controller.py state `
  --session "$work\route-live-new\receipt.json" `
  --buttons square --hold-samples 5 --release-ms 150 --repeats 10
python -X utf8 tools/gow_native/live_controller.py state `
  --session "$work\route-live-new\receipt.json" --lx 128 --ly 0 --hold-samples 60
```

Commands are serialized by the operator. With neither hold option, `state`
explicitly sets a held sample until the next command; `--buttons none` with
centered axes releases it. Holds and releases wait for acknowledgements and
commands have a bounded deadline. The original recording is the evidence of
what the game read; wall-time publication alone is insufficient. Headless
execution is unpaced, so exploratory host timings do not qualify performance.

The mapping is an aligned scalar sample plus acknowledgement/count words.
[Windows documents aligned 32-bit scalar accesses as atomic](https://learn.microsoft.com/en-us/windows/win32/sync/interlocked-variable-access).
The native receiver uses interlocked operations. It rejects an unavailable
declared mapping and rejects windowed channel use, preserving SDL's existing
keyboard/movie-skip filtering. The portable implementation retains script input
and rejects a declared unsupported channel. `controller_probe.c` exercises
sample merging, release, acknowledgement, failure and resource lifetime; both
Windows and Linux fallback builds are part of the recorded QA. This is an
exploratory input tool, not an owner playtest or latency qualification.

The [natural progression result](../../docs/GOW_NATURAL_PROGRESSION_RESULTS.md)
adds `build_controller.py --gpu-game-build <whole-game-receipt>` and
`live_controller.py run --renderer gpu`. The combined build retains 131 of the
GPU game's 132 inputs and changes only the existing host-input object. Both
runners pin Vulkan explicitly; the initial omitted-driver startup stall is
retained as a stopped attempt. GPU selection remains experimental, while the
portable scripted/software route stays available. These tools do not establish
desktop performance or replace the remaining LLE contract comparisons.

For bounded live QA, an SDL-capable controller build also supports
`run --headless-realtime-after-ms <guest-ms>`. This optional host wait is off by
default and does not change guest time or skip work. The threshold must be
0..3,600,000; an incapable build rejects before process creation. Ordinary
launches clear an inherited limiter. Both unpaced throughput and these QA-paced
runs remain insufficient to qualify product performance. See the
[Cyclops/menu results](../../docs/GOW_CYCLOPS_MENU_RESULTS.md) for the actual
fresh route and its remaining acceptance gaps. Finish bounded input holds before
the route ends; a requested hold cannot complete after the game has exited.

Use `run --replay-receipt <prior-live-route/receipt.json>` to replay the actual
recorded input with its observed RTC and exact within-frame timestamps. This
replaces `--initial-route-config`; all other owned-input/build arguments remain
required. Source and target must use the same owned image and disc. Candidate
binaries may differ: both binary identities and the source outcome are retained.
A terminal failed run can supply a closed recording for a regression case; that
does not turn its outcome into a pass. Running sources, changed bytes, missing
record endings, guest-time skip directives and another display cadence reject.
`--max-frames` can select a bounded prefix, identified explicitly in the receipt.
Each process still starts with a new empty private `ms0`.

The [real replay checks](../../docs/GOW_CYCLOPS_MENU_RESULTS.md#recorded-input-replay)
match all 6,001 common frame/time/primitive/vertex rows and 50 PNGs in both a
same-build replay and a cross-build replay. They qualify the tested input path,
not an independent LLE comparison, five minutes of active play or performance.
