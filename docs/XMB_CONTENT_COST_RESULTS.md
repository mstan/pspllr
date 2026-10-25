# Bounded XMB content and run-loop observations

The native XMB now has an opt-in report that separates changed displayed RGB
images from repeated render boundaries. It compares all 480 × 272 RGB pixels
against the preceding available image. Alpha and stride padding do not count.
The first available image, and the first image after a missing readback, establish
a baseline rather than counting as changes. No hash is used to decide equality;
the reported FNV fingerprints are diagnostic identifiers, not cryptographic
proof or a substitute for the exact comparator.

The report retains at most 4,096 rows and records unavailable images and overflow.
The checker refuses overflow, missing steady-state readbacks, altered clocks,
noncausal/regressing timestamps, impossible pixel counts and stale comparison
baselines. Each row records guest and host time, input state, flips/vblanks,
changed pixels and observation cost. The process writes one bounded structured
report at shutdown; it does not write per-frame logs.

This is a headless diagnostic. Animated background changes do not establish
semantic input response. Changed images do not establish host presents, desktop
frame pacing, audio quality, original hardware cadence or GE ownership. Those
acceptance checks remain open. The current software renderer, guest clocks,
HLE services and static CPU instruction bodies are preserved.

## Measurement and limits

Three fresh instrumented runs each retain 1,470 render-boundary observations.
After eight seconds of guest-time warmup, each has 961 changed images and three
repeats, without an unavailable readback. Ten earlier unavailable observations
are recorded explicitly. The changed-image guest intervals have a 16.683 ms
median and 16.684 ms p99 in all three runs. This establishes the observed guest
content cadence on this route, not an independently measured PSP hardware rate.

| Fresh pair | Report off: host / process CPU seconds | Report on: host / process CPU seconds |
|---|---|---|
| 1 | 21.884 / 31.422 | 21.089 / 31.594 |
| 2 | 15.887 / 28.063 | 18.084 / 30.078 |
| 3 | 19.874 / 30.828 | 20.300 / 30.406 |

With the observer on, post-warmup guest throughput is 1.18–1.35 guest seconds
per host second. Changed-image host intervals have medians of 11.87–13.00 ms,
p95 of 16.57–21.84 ms and p99 of 23.34–35.48 ms. These intervals include observer
cost and host scheduling variability; they do not establish smooth desktop
presentation. The host is a Ryzen 7 9800X3D, with the fixture restricted to four
of 16 logical CPUs (`0xF`). No GPU performance measurement is claimed.

The full-route observer costs 1.10–1.23 host seconds directly, with per-boundary
median 0.74–0.80 ms. Host duration also varies substantially in the off controls,
so this three-pair sample does not establish a reliable aggregate percentage
overhead. Run-loop wall intervals total 16.67–19.57 seconds, while frame
housekeeping totals less than 0.01 seconds per run. Further profiling should
split the CPU/software-GE work inside that loop. Changing frame housekeeping
is not supported as the next performance fix by these observations.

The frozen build changes only the existing headless harness and adds one
diagnostic header. All other 14 selected overlay files are byte-identical to
the prior memory-edge build. The native CPU remains the qualified indexed
implementation, with the accepted interpreter fallback. The diagnostic is off
by default and allocates its image/history storage only when requested.

Fresh muted runs use the same owned inputs, observed RTC, filesystem metadata,
222 MHz guest clock, software renderer, native resolution and guest-time button
schedule. Instruction counters, the live register ring and service history are
off. Paired runs use the same executable with the content report off or on.
Output paths and mutable profiles are isolated for every run.

Run-loop wall time covers `PSP_RunLoopFor` calls after the first render boundary;
it excludes initial debugger waiting/startup and includes guest CPU, software GE
and waits. It is not exclusive CPU attribution. Frame housekeeping is timed
separately. Observer conversion/comparison time is reported directly and remains
included in host intervals and whole-process costs; it is not subtracted to
invent unobserved frame timings.

The [structured receipt](reference-results/XMB-CONTENT-COST-20261025.json)
records the fresh runs, intervals, observer costs, source closure and reviewed
scope. Authored native
cases cover identical images, the last displayed pixel, stride padding, multiple
channel changes and baseline invalidation; receipt mutations exercise rejection
paths. These are diagnostic tests, not a new HLE/LLE qualification.

## Reproduction

Keep the exact validated overlay applied to the private source cache for a
compatible incremental build. Supply fresh output directories:

```powershell
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
$work = 'G:/Temp/Codex/psprecomp/xmb-native-hle-20261024'
python -X utf8 -B tools/pspref/xmb_live_overlay.py --source-root "$old/source-build/checkout" --base-overlay "$old/source-build/coverage-overlay-03/receipt.json" --indexed-dispatch --service-history --content-observations --update-overlay "$work/memory-edge-overlay-02/receipt.json" --output <fresh-overlay>
python -X utf8 -B tools/pspref/xmb_build.py --source-root "$old/source-build/checkout" --overlay <fresh-overlay>/receipt.json --output <fresh-build>
python -X utf8 -B tools/pspref/xmb_cost_probe.py --build-receipt <fresh-build>/receipt.json --foundation-receipt "$old/interpreter-route-01/receipt.json" --rtc-reference "$old/coverage-reference-04/receipt.json" --metadata-input "$old/coverage-reference-06/input-metadata.json" --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --recording off --services off --content-observations --output <fresh-on-run>
# Repeat without --content-observations for a fresh observer-off control.
python -X utf8 -B tools/pspref/xmb_content_report_test.py
```

The `--update-overlay` argument must name the overlay actually applied to the
cache, rather than an older checkpoint. Freeze the producer and every selected
input before comparing results. The bounded report capability is selected at
build time; the runner rejects a request against a build without it. Its
process-local output environment is cleared in the off control.

The combined adapter follows the existing GPL-3.0-only XMB experiment and
preserves the pinned donor's component terms. No firmware, executable, dump,
key or generated recompiler output is distributed in this change. Retain the
private build, frozen producers, profiles and reports while their evidence is
active; remove them together after replacement, preserving native saves and
owner profiles. God of War, hardware captures and owner-facing launches remain
paused.
