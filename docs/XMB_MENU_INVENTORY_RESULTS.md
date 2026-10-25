# XMB menu inventory and supervised traversal

The native XMB fixture exposes eight categories, 35 top-level entries and 46
Settings controls/modes. The [reviewed catalog](../tools/pspref/xmb_menu_inventory.json)
records listing and execution separately. This is the selected owned-firmware,
English/orange, empty-private-Memory-Stick configuration; model, region and
development-mode identity still need original-firmware contract qualification.
Debug Settings and Connected Display are observed menus, not evidence of retail
PSP-1000 hardware equivalence.

**Model follow-up:** these historical inventory captures configured model 0,
while the inherited kernel getter returned 1. The
[configured-model correction](XMB_MODEL_IDENTITY_RESULTS.md) qualifies the
reached getter for the PSP-1000 fixture and rechecks a short Game/Video route;
it does not retroactively make this list a retail 1000 inventory. Retain the
observations and recheck model-dependent entries under each qualified profile.

The corrected model-0 fixture shows Sound Settings directly below Power Save
Settings, with Connected Display absent. The historical twelve-submenu route
therefore rejects its selected-item guard on this fixture. Its first stability
attempt stopped safely after 98.14 host seconds; that is not a soak pass.
Use the separate [model-0 route](../tools/pspref/xmb_menu_settings_fat_actions.json)
for eleven Settings submenus. New session receipts declare the configured model;
a model-specific route rejects a mismatched or undeclared model before opening
the TCP client or sending input. This checks selection, not whole-model hardware
equivalence. The historical manifest and failed captures remain preserved.

The [corrected-model sweep follow-up](XMB_MENU_SWEEP_RESULTS.md) now reviews
33 actual top-level entries and 42 Settings control/mode boundaries. Its
first-boundary/cancel evidence and explicit initialization errors supersede
the historical listing for this model-0 fixture. Three fresh full sweeps remain
open; no whole-model, provider or performance qualification follows from it.

The twelve Settings submenus enter and return to their selected parents in
three fresh isolated processes: 36 visits and 108 actual screenshots. Their
44 scrollable controls and the two visible Network modes were reviewed in actual
native-resolution captures. Selecting a row is not proof that changing its value,
persisting it, launching its utility or performing its device operation works.
No format, restore, download, update, host USB connection or external network
operation was performed. System Update was opened only to method selection; USB
Connection was opened only to its mode screen.

The empty Photo, Music, Video, Saved Data and Game views open and return. Digital
Comics, Music Unlimited and SensMe show missing-software dialogs and return.
Camera and Online Instruction Manuals have no recognized visible entry after
bounded observation, so remain unverified. The later
[wizard/error follow-up](XMB_MENU_CANCEL_RESULTS.md) passes LocationFree's guarded
confirmation/cancel/return and Game Sharing's disabled-wireless error/return.
The latter displays FFFFFFFF rather than the earlier 80410B10; networking/error
semantics are not qualified. Skype modules load but its visible entry remains
unverified. The remaining eight listed Network/PlayStation Network entries are
unexercised. Three complete inventory sweeps have not passed.

| Top-level result | Entries |
|---|---:|
| Settings selection/submenu/mode entry and return observed | 14 |
| Missing-software dialog and return observed | 3 |
| Empty-content view and return observed | 5 |
| Wizard with confirmed cancellation and parent return | 1 |
| Disabled-wireless connection-error screen and return | 1 |
| No recognized entry, unverified | 3 |
| Listed, entry not exercised | 8 |

Only the twelve Settings submenus have the three fresh repetitions in this
milestone. This original checkpoint listed all 46 child controls without
exercising their operations. Subsequent [Slideshow Speed testing](REGISTRY_ADOPTED_WRITE_RESULTS.md)
now passes editing/reopening/cancelling and fresh-process persistence in two
independent pairs, backed by bounded original/adopted API comparisons. The other 45 controls remain
listed, unexercised operations; scrolling is not editing/utility coverage.

## Runner and evidence boundaries

`xmb_debug_validate.py --session-seconds` supervises one fresh, muted headless
native process and its PID/path-bound localhost gateway. Once the menu is
running it writes `session-ready.json`. `xmb_menu_driver.py` can attach to that
fixture, send four-vblank input pulses and retain actual PNGs, controller down/up
witnesses, causal capture timestamps, raw OCR and first-failure context. The
supervisor samples guest progress, CPU time, private memory, working set and
handles at approximately one-second intervals. Unexpected process loss, stale
observations, CPU stops, uncertain input and 15 seconds without guest-time
progress reject the session. New runs also alarm on private-memory growth above
64 MiB or handle growth above 32 from the first sample after 60 seconds; these
are bounded alarms, not a proof of no leaks. Native processes retain the existing
four-logical-CPU affinity limit.

Thirteen authored supervisor scenarios pass, including CPU/transport loss,
stale/missing observations, stalled guest time, uncertain input, memory/handle
growth after warmup and driver completion/rejection/deadline. These test the
supervisor, not firmware behavior. An initial test-fixture omission of its schema
was corrected before those alarm cases could execute.

With `--menu-actions`, the supervisor freezes the action manifest and driver,
runs that one client against the same native core, samples resources throughout,
then shuts down its own fixture when the route completes or rejects. It leaves
the owner's profile, process, window and input alone. All automation is muted;
no hardware, game or visible desktop application was launched.

The driver waits for visible entry before cancellation: unpaced guest time alone
does not establish that asynchronous host/module work has finished. After one
Back press it observes without sending more cancellation presses. Unrecognized
entry/return stops the route for review. The original fixed-delay attempt and
its failed observations are retained.

OCR isolates white text in the reviewed orange fixture. Selected labels use a
reviewed vocabulary with a unique minimum edit distance of at most two; raw
text and every candidate distance remain available. This operational classifier
does not establish an LLE contract or an allowed rendering difference. The
earlier exact-mask/exact-OCR tests falsely rejected correct System Settings
returns. Those actual images now classify correctly, while five wrong-selection
controls reject. Full PNGs and reviewed contact sheets remain the visual basis;
an accepted input packet alone never passes a case. Different themes/languages
need their own reviewed recognition data.

Instruction profiling stays disabled. The earlier 99.85% native coverage applies
to its qualified startup/utility/category route; the expanded menu route's
instruction mix has not been measured. All three fresh runs request four guest
controller samples per pulse and observe down/up transitions. Three of the 192
pulses span three observed render-boundary vblanks; the other 189 span four.
These boundary observations do not independently qualify the controller's exact
sampling contract.

## Bounded long-session observation

The corrected model-0 fixture now passes a bounded **930.828-host-second**
stability run, with ten repetitions of eleven Settings submenu entry/return
visits: 110 visits, 330 actual screenshots and 610 released input pulses.
A separate Game/Saved Data/Video/return route passes both at the start and near
the end of that same process, adding twelve screenshots and 32 released pulses.
The first/last eleven entered Settings screens and six late-route screens were
independently viewed. This checks menu content and return behavior, not changing
the listed controls or pixel-equivalent rendering.

The supervisor retains 927 progress/resource samples at 222 MHz. The maximum
sample gap is 3.457 seconds. No native, debugger, input, stopped-progress or
resource alarm fires. From the first sample after 60 seconds, private-memory
growth peaks at 3.31 MiB; handles range from 221 to 227 and finish at 222.
The final input lease/fault are empty and the final frame records buttons zero.
Median interval CPU use is 1.70 logical host cores, with p95 2.00, under affinity
`0xF`. These are unpaced headless observations, not desktop performance, no-leak
proof or qualification of the expanded route's native instruction percentage.
The bounded soak slice passes; three fresh full inventory sweeps remain open.

Two earlier captures are excluded: the historical model-dependent route stops
after 98.14 seconds at the absent Connected Display item; a separate late-route
script stops an otherwise healthy 883.31-second observation after incorrectly
counting four categories from Settings to Game. The reviewed order includes
Extras, so Game requires five right steps after resetting to Settings. The final
run derives that offset from the catalog and smokes the exact route before the
long workload. Its independent timed supervisor reaches the scheduled bound.
A `captured` receipt alone does not establish that bound: check duration, stop
reason, input health, route results and the retained first failures.

The [model-0 soak receipt](reference-results/XMB-MODEL0-SOAK-20261025.json)
pins the successful process, all ten route receipts, beginning/end checks,
model-mismatch rejection and both excluded observations. No HLE implementation,
CPU body, clock, renderer or model default changed for this test. Existing
bounded LLE/HLE contracts remain required; this run qualifies no new family.

The matching desktop build completes without warnings or errors. A separate
`owner-xmb-stability-preview-01` profile is prepared and checked with normal
window/audio defaults, model 0 and the portable software renderer. It has not
been opened. The receipt pins the executable, configuration and shortcut
provenance; no desktop cadence, audio or input pass is inferred from preparation.
The retained build, preview and scoped soak evidence are indexed for cleanup
after supersession. Existing owner profiles and older previews are preserved.

The first discovery session completed 1,200.443 host seconds, with 1,199 resource
samples and 2,295.460 seconds of guest progress at 222 MHz. Its largest observation
gap was 1.0083 seconds. No paused sample or backend error was recorded. Private
memory changed from 145,203,200 to 147,001,344 bytes; handles remained 221–224
and ended at 222. The final input lease/fault were empty. Native CPU averaged
2.211 host cores (p95 2.716) in this unpaced, four-core-affinity headless fixture.
The harness deliberately terminated its native process after clean gateway
shutdown; that termination exit code is not a spontaneous crash.

This is an exploratory long-session stability observation. It is not three
complete sweeps, a proof of no leak, desktop pacing, fresh-content cadence,
audio/input latency qualification or matching HLE/LLE semantics. The new resource
growth alarms were added after this observation and are not retroactively tested
by it. The [structured receipt](reference-results/XMB-MENU-INVENTORY-20261024.json)
pins raw sessions, actions, images, failures and the fresh Settings route results.

## Reproduction

Use fresh output paths and the retained qualified native build/owned foundation:

```powershell
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
$work = 'G:/Temp/Codex/psprecomp/xmb-native-hle-20261024'
python -X utf8 -B tools/pspref/xmb_debug_validate.py --psp-model 0 --build-receipt "$work/content-headless-01/receipt.json" --foundation-receipt "$old/interpreter-route-01/receipt.json" --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --session-seconds 300 --menu-actions tools/pspref/xmb_menu_settings_fat_actions.json --output <fresh-settings-session>
# Or, in one terminal, supervise the entire timed isolated fixture:
python -X utf8 -B tools/pspref/xmb_debug_validate.py --psp-model 0 --build-receipt "$work/content-headless-01/receipt.json" --foundation-receipt "$old/interpreter-route-01/receipt.json" --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --session-seconds 930 --output <fresh-soak-session>
# In a separate terminal, after session-ready.json exists, use fresh outputs:
python -X utf8 -B tools/pspref/xmb_menu_driver.py --session <fresh-soak-session>/session-ready.json --actions tools/pspref/xmb_menu_settings_fat_actions.json --output <fresh-route-01>
# Repeat with distinct route outputs while the same timed supervisor runs.
python -X utf8 -B tools/pspref/xmb_menu_review.py --evidence-root "$work" --output <fresh-review>.json
python -X utf8 -B tools/pspref/xmb_debug_validate_test.py
python -X utf8 -B tools/pspref/xmb_menu_model_test.py
```

The supervisor's `--menu-actions` mode writes evidence to the sibling
`<fresh-settings-session>-menu` and ends when that one route completes. Omit
`--menu-actions` for a timed soak: separate menu clients must not shorten its
wall-time supervision. The frozen workload, beginning/end route producers and
independent audit in the model-0 receipt reproduce the qualified ten-cycle
workload and catalog-derived category offsets. The manual mode accepts a `stop-request.json`
inside its own fixture to stop before its limit. Terminal `receipt.json` is
authoritative; the two initial discovery versions left their latest status file
marked running after shutdown, which the new runner corrects. Frozen producers
preserve those earlier runs. Retain sessions, images and source receipts while
their contracts/coverage are active; they contain private owned firmware and
must not be committed or redistributed.

The three fresh commands took about 120–127 host seconds each, of which about
61–63 seconds were menu actions. The remainder includes strict build/source
verification, input staging, gateway verification and startup/teardown; these
measurements do not isolate time to interactive XMB. This is a measurable test
cycle cost. The next performance attribution should time those phases before
changing validation or caching, while preserving the exact-source checks.
