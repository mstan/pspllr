# PSPLLR / Maverick Hunter X: owner bug burndown

Updated November 3, 2026. Resume through
[the session handoff](PSPLLR-OWNER-BUG-RESUME-20261103.md). This is the current
owner-feedback queue under PLAN; the broader native HLE/LLE initiative remains
open. Central issues: `beads-tud.30.17.34` and `beads-7n7.1.3`.

## Accepted fixes: retain, do not repeat owner checks

| Item | Disposition and evidence |
|---|---|
| Intermittent vertical picture / black-bar flicker | Fixed by associating aspect with the selected framebuffer, rather than resetting it each host frame. Full color copies carry it; partial/depth updates preserve it; proven native replacement resets it. Owner explicitly passed play, wide resize and pause on candidate04. Candidate05's exact live query also passes: all180/180/181 wide copy sequences stay wide, including previously failing unmarked updates; native/menu/resumed controls stay native. |
| Pause backdrop misses extended margins | Fixed for the actual original24-tile veil while menu panels/glyphs remain proportional. Actual GE operands, compiled positive/reverted-negative controls, real wide screenshots and owner Pass agree. |

Earlier accepted Source59 work remains: named DualSense selection, always-resizable
windows without a resize mod, actual pinned US cover, saved settings/native saves.
Keep these acceptance results; do not open the same title again solely to repeat
routine cleared checks.

## Remaining queue: seven outcomes, not an effort percentage

| ID | State / priority | Required outcome and acceptance |
|---|---|---|
| B1 | **Open, first** | **Chill Penguin boss-entry unexpected exit.** Preserve and replay the complete owner capture below with its exact04 executable. Inspect the stop/fault beyond the last captured checkpoint; a clean exit0 or strict replay verified result is not proof this transition works. Fix the actual cause, then reach the boss entrance and continue normally with controls/audio intact. Retain a focused rejection/regression case; do not suppress a guard or fake success. |
| B2 | Open | **Dialogue portraits and text.** Owner explicitly wants each portrait against its respective outer LEFT/RIGHT edge so its authored crop meets the screen boundary. Keep portrait/glyph proportions and a sensible dialogue layout at native, Fit and required wide choices. Capture X and Alia GE batches/material/scissor before classifying them. Do not merely center or stretch the old native region, or broaden a depth-only HUD rule. |
| B3 | Open | **Boss WARNING red flash.** Extend the actual red flashing overlay to the entire rendered view. Keep WARNING artwork/text proportional and appropriately centered. Identify a real red-flash-on GE frame; extend only the proved fill family and retain native/off identity and near-match controls. |
| B4 | Open | **Chill Penguin stage-start left black void.** Owner permits faithful content extension or camera anchoring. Prefer a verified boundary-aware render-camera anchor where authored content ends. Verify the actual camera bounds/view operands first; preserve native physical camera/player clamps, collision, scripts, Y/Z/shake and coherent rendering/culling. Check the start at adaptive and32:9, plus ordinary movement/resize and native/off. Do not fabricate scenery. |
| B5 | Source implemented; build/UI qualification pending | **Diagnostic recording under Mods, enabled by default.** The existing recorder already captured the failed run. Current checkpoint adds MHX `psp.diagnostics.recording`, default On, saved Off persistence and legacy migration; actual recorder-linked capability controls admission. Explicit replay/off remains authoritative and default canonical identity remains compatible. Root's57 existing focused methods pass, including compiled admission/startup controls. Rebuild the native consumer and actual shared UI; verify the visible toggle and real On/Off recording behavior before claiming delivery. XMB does not expose unsupported recording. |
| B6 | Added by owner; not implemented | **Tomba-style host-native HLE + AOT loading.** After correctness fixes, inspect/pin the actual Tomba/PSX reference and adopt applicable host-friendly loading, overlay/module processing and native AOT work to materially reduce or eliminate avoidable load waits. Measure matched cold/warm load-to-play times; preserve bytes, ownership, asynchronous completion/order, callbacks/errors, streaming/audio, native saves and required reference contracts. Separate actual I/O/native-processing gains from guest-clock acceleration. Do not reopen the held general optimization catalogue or build a generic cache/tooling project. |
| B7 | Prepared flow; not delivered | **Verified next private release.** Once the outstanding queue is resolved and validated, automatically cut/deliver the next release through the established private channel, preserving the normal source rebuild/archive/relocation/review/remote/central gates. Replace the one current MHX archive only after verification; preserve saves/settings and immutable history. Do not stop at ready for release. No merge, main/strategy push or public release is authorized. |

### B6 reference already located

- `F:/Projects/psxrecomp/TombaRecomp`, inspected HEAD
  `05d82b96d31c2bab59256095cdfec82ccd328310`.
- Read `docs/AOT_OVERLAYS.md`, `game.toml`, the pinned `psxrecomp` framework and
  its `docs/AOT_SHARDING.md`. The inspected document describes25 original-disc
  overlay images, native shards and live source-byte guards. This establishes a
  useful reference, not a measured PSP loading improvement or a complete HLE path.
- Tomba's README includes stale fast-loading claims. Find the current qualified
  HLE/loading implementation instead of copying that prose. Do not reintroduce
  retired PSX CD Speed / Fast Loading release packages. PSP's required behavior
  and any elective enhancement defaults must be explicit and qualified.
- For optimization work, use central campaign `beads-2wy8.1` / label
  `campaign:optimization-campaign`, with the owning PSP issue and per-game results.

## Exact diagnostics and built candidates

Define the retained evidence root **P60** as:

`G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source60-presentation-fixes-20261103`

- Verified private copy of failed owner run:
  `P60/owner-crash-preserved/session-1793770121412792`.
  `owner-crash-preserved/receipt.json` pins the original and all copied bytes.
- Original: `P60/window-mhx-04/installation/diagnostics/session-1793770121412792`.
  Manifest complete;36,875 sampled checkpoints /615.197130 guest seconds; all9
  listed files verified. Initial saves/settings/mod choices are included privately.
  Do not overwrite the original or alter its manifest to force replay admission.
- **Exact required replay executable**: `P60/window-mhx-04/installation/PSPLLR.exe`,
  38,364,672 bytes, SHA256
  `f559c118500bc879f56c7ec921aeded97d5173b611bfa0d8467c4166fdfcdb29`.
  Runtime identity `ab15c31e5730993d11c1fc37d1d2d49cc9eb638641d9fa82db52ba5476a81738`.
- Later image-fix candidate05:
  `P60/window-mhx-05/installation/PSPLLR.exe`,38,364,672 bytes, SHA256
  `676a3c34a157eb52157da6881bdf1895258be90233351109807331343f605b0e`.
  The04→05 change fixes a further offset-view coverage guard. Do **not** substitute
  this PE for exact04 replay. Neither built PE includes the later B5 Mods toggle.
- Completed exact strict replay: `P60/owner-boss-replay-01`, **verified all36,875
  declared checkpoints/events**, process0. This does not clear the boss-entry
  exit: replay intentionally ends at the last recorded checkpoint;
  exact command/job is `P60/job-owner-boss-replay-01.json`, pool output
  `P60/pool-owner-boss-replay-01.json`. Reuse this accepted baseline rather than
  launching a duplicate. Detailed use and important exit caveats:
  `P60/diagnostic-replay-handoff.md` and engine `docs/PSPLLR_DIAGNOSTIC_PLAYBACK.md`.

## Presentation evidence / unknowns

`P60/probe-06/summary.json` and `result.json` hold the accepted exact05 layout
check. `probe-02` and `probe-03/04` preserve the original failure and rejected
frame-based candidate. The final trace proves that dirty/unmarked partial updates
caused the old native fallback; do not revive that heuristic or add another logger.
`owner-validation/notes.md` retains individual owner Passes and later failures.

Owner screenshots (outside Git):

- Dialogue X: `C:/Users/Matthew/Documents/ShareX/Screenshots/2026-11/PSPLLR_cqtYZXo5N6.png`.
- Dialogue Alia: same directory, `PSPLLR_aEtLHFMmBW.png`.
- Chill start void: same directory, `PSPLLR_nFvc8NqGli.jpg`.

Current FrameUI only admits guarded HUD65527 and pause65526/65534 families.
Dialogue/WARNING geometry and clip cause remain unknown. Reuse the existing
post-DecodeVerts transactional seam after real captures; do not guess.

## Prepared delivery and protected state

`P60/package-mhx-01/PREPARED.md` and scripts are preparation only. They require
a final qualified runtime receipt and clean engine; the prepared closure now
expects91 files (Source59's88 plus GPUCommon.h, GPUCommonHW.h and
DrawEngineD3D11.cpp). B5 changes require a fresh native/UI build and rechecked pins.
Stage first, then advance the thin game's exact `game.toml` source identity and
engine pin, run actual source controls, commit the final game, rebuild supplied
native/UI source, archive/full-readback, relocated UI-to-Play, private upload/download,
then atomic current-package/history/map replacement. Do not run historical scripts
unchanged or relabel an old binary/tape as a new result.

Current delivery remains the verified Source58 archive at
`.../source40-memory-media-burndown/delivery-prepared/mmx/private-delivery/Mega Man - Maverick Hunter X - PSPLLR.zip`,
with map `.../xmb-pr38-delivery-prepared/current-private-packages.json` under the
same retained `owned-mmx-movie-r3-20261030` parent. Existing private draft channel:
`mstan/MaverickHunterXRecomp`, tag `psp-ui-mods-source58`; retain it as history and
use a new tag for replacement. XMB delivery is unchanged.

Preserve strategy checkout/index, held cache/candidates, GoW, original saves,
builds, sessions and accepted AOT/residual policy. No new CPU conversion campaign,
unattended sound, unsolicited visible launch, desktop control or hardware probe.
