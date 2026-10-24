# Native XMB entry lookup improvement

The indexed native build completes the same counter-disabled headless route in
13.49–13.69 host seconds, versus 44.76–44.97 for the previous native build.
The first comparable recorder-off pair is about 3.27 times faster. Process CPU
falls from roughly 58–59 seconds to 27–28 seconds. Normal desktop cadence,
fresh frames, latency and audio still need measurement.

The change replaces the large host switch used to find a compiled group with
an exact-address page index. All 123,122 entries still select the same 3,164
groups. The index contains 302 populated pages in a bounded 7,277-page window.
It does not fold address aliases. Missing/unaligned entries retain the existing
interpreter fallback. Every original instruction body, word/data guard and
timing boundary remains unchanged; no guest clock or completion is accelerated.
The original interpreter and previous native software-renderer builds remain
available.

Two fresh indexed routes match two retained interpreted references at all six
checkpoints each: complete 32 MiB main RAM, CPU/control registers, modeled time,
threads/modules and execution accounting. Native coverage remains exactly
99.849732% overall and 99.862146% during navigation. The existing 15-operation,
14-workarea original-firmware mutex comparison also matches on the new build.
That remains a functional slice; callback, contention and elapsed-time contracts
are not qualified by this optimization.

Both frontend builds pass with zero warnings/errors. The private checkout was
restored after the compatible build batch. An updated desktop preview is
prepared, with a normal window and normal audio defaults, at
`G:/Temp/Codex/psprecomp/xmb-native-hle-20261024/owner-xmb-indexed-preview-01/`.
It has not been opened, and the owner's earlier profile is preserved.

## Input and visible outcomes

The faster core exposed a harness problem: a host-time button hold can last
long enough in unpaced guest time to repeat. One apparently successful route's
`video-category.png` actually showed Music. That observation is rejected as the
intended single-step route; it is retained as a negative control.

The TCP `press_input` command now delegates to the existing controller API that
counts guest vblank samples and acknowledges after release. The final harness
uses four samples and observes actual native controller-frame down/up records.
An uncertain timed completion clears raw input and blocks further input in that
gateway until a fresh isolated core is started, preventing overlap with an
unconfirmed pending timed release. Cached health/history remain available.
Twenty-six transport checks pass, including these lifetime/error cases.

Three fresh final routes enter the empty Saved Data Utility, return to Game,
move once to Video and return to Game. Exact foreground masks in five reviewed
English/orange label regions match in all three. The Music observation fails
that check. This verifies these visible outcomes, not every pixel or the full
menu inventory. Three complete inventory sweeps and the 15-minute soak remain
open, as do service history, normal desktop performance and wider LLE contracts.

The [structured receipt](reference-results/XMB-NATIVE-DISPATCH-20261024.json)
pins the builds, comparisons, cost runs, failed observations, images, calibration,
transport checks and unopened preview.

## Reproduction

Use fresh private output directories and the retained owned inputs:

```powershell
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
python -X utf8 -B tools/pspref/xmb_live_overlay.py --source-root "$old/source-build/checkout" --base-overlay "$old/source-build/coverage-overlay-03/receipt.json" --indexed-dispatch --output <fresh-overlay>
python -X utf8 -B tools/pspref/xmb_build.py --source-root "$old/source-build/checkout" --overlay <fresh-overlay>/receipt.json --output <fresh-headless>
# Keep the overlay applied for a compatible desktop build, then restore it.
python -X utf8 -B tools/pspref/xmb_build.py --source-root "$old/source-build/checkout" --overlay <fresh-overlay>/receipt.json --frontend desktop --output <fresh-desktop>
python -X utf8 -B tools/pspref/xmb_live_overlay.py --source-root "$old/source-build/checkout" --restore-overlay <fresh-overlay>/receipt.json
python -X utf8 -B tools/pspref/xmb_leaf_observe.py --build-receipt <fresh-headless>/receipt.json --foundation-receipt "$old/interpreter-route-01/receipt.json" --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --profile --aot-state --rtc-reference "$old/coverage-reference-04/receipt.json" --metadata-input "$old/coverage-reference-06/input-metadata.json" --output <fresh-state-route>
python -X utf8 -B tools/pspref/xmb_aot_coverage_compare.py --reference "$old/coverage-reference-09/receipt.json" --candidate <fresh-state-route>/receipt.json --output <fresh-comparison>.json
```

Use the [cost probe](XMB_COST_DIAGNOSTIC_RESULTS.md) with recording on/off for
separate unpaused measurements. Run `xmb_debug_validate.py` for the TCP route;
then `xmb_navigation_visual_check.py --calibration <reviewed-calibration>.json
--candidate <route>/receipt.json --output <fresh-visual-check>.json` to check
visible labels. Calibration creation requires explicitly reviewed screenshots;
different languages, themes or layouts need another calibration. These masks
are not an admitted renderer pixel tolerance.
