# Native XMB wizard cancellation and error return

LocationFree Player now has a checked entry/cancel/return route through its real
Basic Settings wizard. Cancel opens a confirmation with No selected; Left selects
Yes and Cross returns to the original Network row. The driver checks the actual
dialog text before each additional button, observes controller release and
requires the original parent selection afterward. It allows at most four
explicit confirmation steps; the older single-cancel behavior remains the default.

The initial route stopped correctly at that confirmation rather than sending
more blind buttons. A second fresh route passes LocationFree and then stops on
Skype: its modules load, the menu stays on a black launch-transition screen and
guest time continues. Input is released. Neither harness termination is a
spontaneous native crash, and the Skype observation is not a passing entry.

Game Sharing now has a fresh checked error/return route with wireless disabled.
The driver waits for the actual connection-error screen before cancelling once,
then recognizes Game Sharing again. This run displays **FFFFFFFF**, whereas an
earlier discovery displayed 80410B10. No original-firmware agreement for those
network error codes, successful peer discovery or transfer is claimed.

The [receipt](reference-results/XMB-MENU-CANCEL-20261024.json) pins the actual
images, sessions, sources and controls. All runs are muted/headless, with normal
222 MHz guest time and disabled instruction counters. No owner profile, desktop
window, hardware or game is used. Future fixtures explicitly disable wireless;
the pinned core's earlier default was already false.

The OCR parser also now treats Tesseract TSV text as literal cells. An unmatched
quote previously swallowed later rows; the real rejected capture now parses
66 individual words. Four regression tests cover literal quotes, accepted
confirmation guards, wrong-dialog rejection and missing/unbounded guards. These
are automation tests, not LLE or rendering tolerances.

The adopted model getter independently hard-codes Slim while the fixture selects
PSP-1000. `beads-tud.30.15.5` owns its original-SysMem contract investigation;
there is no demonstrated causal link to Skype yet. Model/region/development
identity and the rest of the Network/PSN entries remain unqualified. Three full
inventory sweeps, the formal soak, desktop performance and broader LLE contracts
remain open under PLAN.md.

Reproduce with `xmb_debug_validate.py` and the retained Registry headless build,
owned foundation and wheel, using fresh output paths. Select
`--menu-actions tools/pspref/xmb_menu_network_actions.json --session-seconds 300`
for the partial Network route, or
`--menu-actions tools/pspref/xmb_menu_game_sharing_actions.json --session-seconds 240`
for Game Sharing. The Network route currently exits nonzero at Skype; do not
report it as a complete passing sweep. Run `xmb_menu_driver_test.py` for the
automation controls. No native CPU, renderer or HLE implementation changes in
this checkpoint.
