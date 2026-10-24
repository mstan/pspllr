# XMB settings edit and fresh-process persistence

This document records the original lost-setting defect. The subsequent
[adopted Registry fix](REGISTRY_ADOPTED_WRITE_RESULTS.md) now matches the bounded
original-firmware writer/reloads and passes two independent genuine XMB
edit/restarts. Broader Registry, inventory and performance gates remain open.

At this historical checkpoint, Slideshow Speed changes from Normal to Fast and
survives leaving/reopening its submenu and cancelling its picker. Both
fresh-process reloads lose Fast and display Normal (`beads-tud.30.15.4`).

Two independent native processes establish the edits. Their two corresponding
new processes use copies of the terminal private persistent files, the same
native executable/owned foundation and normal guest clocks. No running process,
guest RAM/registers or save state carries over. Both Registry files remain
byte-identical to the owned originals; there are no other persistent files in
these profiles. The source profiles remain untouched. Actual native-resolution
PNGs show Fast before shutdown and Normal after restart in each pair.

The discovery context also restores Normal successfully before leaving Fast
committed for its reload. The final fresh edit manifest passes all nine captures
and 39 observed controller down/up pulses. This does not establish every
Slideshow Speed option, slideshow playback or other settings behavior. The
other 45 catalogued controls remain unexercised operations. Three complete
inventory sweeps, the formal soak and desktop performance remain open.

## Reusable isolated reload fixture

`xmb_debug_validate.py --profile-from-session <terminal-receipt>` copies only
`nand/flash1`, `memstick`, `appdata`, `localappdata` and `home` from a captured,
muted, headless agent-created session into a fresh output. The build and
foundation identities must match, the original native process must be terminal,
and every copied file is pinned and rechecked. Flash0 still comes from the
verified owned foundation. Deleted Flash1 files are not silently restored from
the foundation. Temporary/debug/capture outputs are excluded.

The copier rejects live/owner/foreign-build/nonterminal metadata, reparse points,
nested repository markers and excessive file/byte/depth/directory counts. Fourteen
tests exercise these boundaries with authored disposable files, including an
actual current-process rejection and a simulated Windows reparse attribute.
Those are copier tests, not firmware evidence. No native CPU or HLE implementation
changed, and the portable renderer remains selected.

## Visible outcomes and diagnostic limits

Full-screen OCR initially misread correct labels and rejected two real edits.
The driver now supports bounded `expect_regions` assertions against the actual
captured image. This fixture observes the value field in `[365,124,470,146]`.
Normal sometimes reads as `Marmal`; the reviewed Fast/Normal/Slow vocabulary uses
the existing unique-minimum edit-distance-at-most-two rule. Raw OCR, every
distance and the full PNG remain available. Five actual value fields pass and
five wrong-value controls reject; seven malformed region specifications reject.
This is operational UI recognition, not an LLE or rendering tolerance. The reload
manifest expects Fast and fails on the actual Normal image, rather than accepting
the current defect as expected product behavior.

The adopted provider source at its pinned revision keeps writes in an in-memory
overlay, clears that overlay on initialization and has no persistent write in
the Registry/category flush bodies. This corroborates the storage finding.
Partial service snapshots observe real category/key reads, but do not retain the
complete writer/flush sequence or its payload. They cannot prove every call or
substitute for an original-firmware write/flush/reload counterpart. That reached
contract and its matching provider fix are the next execution item in PLAN.md.

The subsequent [original write/reload checkpoint](REGISTRY_WRITE_REFERENCE_RESULTS.md)
now captures the reached dispatch sequence and supplies two fresh 14-call
original-firmware writes plus two independent file reloads. It also fixes a
reference file-backend dependency without replacing the Registry exports. The
adopted provider fix and paired native write contract were unfinished at that
checkpoint; their later passing results are linked above.

The two reload supervisors fail because their menu clients detect the lost value;
the harness then terminates its own server/core. Those exit codes are not
spontaneous application crashes. Failure context and input-release observations
are retained. All runs are muted/headless and instruction counters stay disabled.
No owner profile/window, hardware or game is used; no cadence, audio or LLE pass
is inferred from these tests.

## Reproduction

Use fresh paths for both processes. With the existing qualified headless build,
owned foundation and pinned WebSocket wheel:

```powershell
$work = 'G:/Temp/Codex/psprecomp/xmb-native-hle-20261024'
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
$common = @('--build-receipt', "$work/service-headless-02/receipt.json", '--foundation-receipt', "$old/interpreter-route-01/receipt.json", '--websocket-wheel', "$old/websocket_client-1.9.0-py3-none-any.whl", '--session-seconds', '180')
python -X utf8 -B tools/pspref/xmb_debug_validate.py @common --menu-actions tools/pspref/xmb_menu_photo_edit_actions.json --output <fresh-edit>
python -X utf8 -B tools/pspref/xmb_debug_validate.py @common --profile-from-session <fresh-edit>/receipt.json --menu-actions tools/pspref/xmb_menu_photo_reload_actions.json --output <fresh-reload>
# Current result: edit passes; reload exits 1 after detecting Normal instead of Fast.
python -X utf8 -B tools/pspref/xmb_profile_seed_test.py --output <fresh-copier-tests>
python -X utf8 -B tools/pspref/xmb_debug_validate_test.py
```

The [structured receipt](reference-results/XMB-SETTINGS-PERSISTENCE-20261024.json)
pins the two pairs, actual images, copied files, initial OCR rejections, tests,
current sources and source inspection. Private fixture files, frozen tools and
screenshots remain on G: as active evidence; no owned firmware/profile or binary
is committed. Retention records identify their exact directories and cleanup need.
