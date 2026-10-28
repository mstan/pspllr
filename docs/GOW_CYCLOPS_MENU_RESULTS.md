# Native GoW: Cyclops progression and Pause/Options

The October 28 fresh owned UCUS98653 process opens the lower-room door,
survives the Cyclops Circle sequence and advances naturally to the first large
creature encounter. SELECT opens the actual Pause menu, Options renders and
normal controls return to gameplay. Attacks produce hit feedback and visible
boss-health changes. Later death and Restart From Last Checkpoint return to
the lower room. A final capture shows the green chest's lid open; health gain
is not qualified. No content warp, success-state edit or movie bypass is used.

The process completes **48,000 callbacks**, exit 0, with `frame limit reached`
and no called unimplemented functions. Its first 22,575 frame/guest-time/
primitive/vertex rows exactly match the previous compact control. Those are
bounded observable checks, not a full-state or independent LLE comparison.

[PLAN.md](../PLAN.md) remains authoritative. [The structured receipt](reference-results/GOW-CYCLOPS-MENU-20261028.json)
pins the executable, source freeze, route, actual input, command receipts,
selected reviewed images and raw report. The earlier missed-cue/death and
budget-stopped attempts remain retained; this run does not relabel them.

## Host QA changes

The controller builder adds an optional headless host limiter at existing
virtual deadlines. It reuses host wall/virtual anchors and never changes guest
clocks, invents completion or skips work. The default remains unpaced. Its
capability receipt now derives from the actual SDL compile definition instead
of claiming support for every build. The portable host remains available.

`live_controller.py run --headless-realtime-after-ms <threshold>` requires an
explicit capable build and a threshold from 0 through 3,600,000 milliseconds.
Both route launchers remove an inherited limiter variable; only an explicit
live QA request sets it. This prevents silent contamination of ordinary runs.
Stop reasons are retained, and the regression check rejects a zero-exit native
budget stop as a completed route. A real incapable-build request rejects before
creating an output directory or game process.

The actual SDL game build changes only the host object, retaining 131 of 132
whole-game inputs. Native CPU, coroutine, memory, allocator, UID, scheduler and
renderer objects remain selected from the verified game closure. Its derived
host C is identical to the earlier corrected pacing build. The present launcher
and dependencies were frozen during this run, before any later edits.

All 29 host methods, native stubs/purity policies and the current derived C's
non-SDL GCC syntax check pass. The last check does not qualify a Linux game
build, a non-SDL limiter or cross-platform runtime behavior. The final long
Circle hold crossed normal game termination and exceeded its controller-command
deadline; it is not counted as a completed held-input request or a game fault.

## Costs and remaining acceptance

| Whole exploratory run | Observation |
|---|---:|
| Host duration | 645.359 s |
| All-thread process CPU | 444.6875 s |
| Average share of this 16-logical-CPU host | 4.31% |
| GE wall time, including waits | 309.231 s |
| Presentation wall time | 55.131 s |

These are raw workload costs, with QA pacing, captures, movie/menu/inspection
time and retries. There is no matched optimization A/B, fresh-frame or
interactive-performance pass. Low average CPU use does not prove cadence.
The existing report records 38,600 clipped audio samples and a 114.7 ms channel
dropout; audio/A-V acceptance remains open. The movie decodes 1,794 pictures
and 1,292 audio frames with zero reported decode failures, which alone does not
qualify media lifetime or A/V.

Two fresh five-minute **active** gameplay routes remain unqualified. No native
Save Altar is reached; private `ms0` remains empty, with zero saves written or
loaded. Save/fresh-process reload, wider renderer ownership/completion and
reached HLE/LLE contracts remain open. Earlier bounded reference fixtures stay
available; this host/input change does not promote the experimental GPU renderer.

Next reuse the compact route and actual input, heal through the ordinary chest
before the encounter, and qualify a defined active slice without long menu or
observer gaps. Select any further native job from measured built-route cost and
run its bounded counterpart rather than starting another unrelated harness.

## Reproduction

With the retained owned inputs and receipts, rebuild using
`build_controller.py --gpu-game-build` as documented in the
[native runner README](../tools/gow_native/README.md). Use a fresh directory and
pin its actual executable hash in a copy of the recorded route configuration.
The retained run uses these additional `live_controller.py run` arguments:

```text
--renderer gpu --max-frames 48000 --wall-ms 720000 --frames-every 60 --ge-threads 2 --headless-realtime-after-ms 390000
```

The initial route is `route-configs/gpu-cyclops-20261028-01.json` under the
private evidence root in the structured receipt. Subsequent live commands are
recorded with acknowledgments; `input-recorded.txt` is the actual game-read
witness. A new process must replay the recorded controls, not merely run the
initial prefix and assume it exercised the later menus and encounter.

## Recorded-input replay

The following work removes that manual reconstruction step. The public runner
now accepts `--replay-receipt <terminal-live-route/receipt.json>` and copies the
verified `input-recorded.txt` bytes, including the actually observed RTC. It
keeps within-frame timestamps rather than rounding them into display frames.
It verifies the owned image/disc, source artifact digest and closed record end;
guest-time skip and unrecorded directives reject. It also rejects a running
source. A closed recording from a failed run remains usable to test a fix, with
the source failure explicitly retained. Candidate binaries may differ and both
binary identities are recorded. Restricting replay to the same passing binary
would prevent the intended regression and native-job comparisons.

Two fresh 6,001-callback prefix processes complete normally: one uses the same
host build and the final implementation uses the earlier GPU host build. Both
match all 6,001 common frame/time/primitive/vertex rows, all 50 common PNG files
and all 90 clipped input segments exactly. The second run executes the final
replay implementation; the first retains its earlier producer snapshot. The
[replay receipt](reference-results/GOW-RECORDING-REPLAY-20261028.json) records
those versions and the real failed-source admission check. Copying timestamps
is tested with a sub-frame host fixture; the actual game prefixes use whole
display-frame changes. These are input-path checks against the same native game,
not independent LLE, original-speed or five-minute gameplay qualification.

All 33 Windows host methods and the 18 applicable Linux route/replay methods
pass. A first source audit could not establish authority after a Windows
temporary-file sharing failure. The same unchanged policies pass with direct
native Git and process-local G: temporary files; the abandoned owned C: files
were removed. No policy was weakened.

A separate fresh 48,000-callback navigation run removes the observed ballista
tutorial delay and reaches the lower room. Subsequent chest positioning does
not establish healing; that coverage remains unverified. Preserve its raw
controls/outcome and defer further positioning work. Use the replay path to
compare a complete exercised GE job with the retained low-level reference and
evaluate native whole jobs. The original full gameplay, save, LLE and
performance requirements remain open.
