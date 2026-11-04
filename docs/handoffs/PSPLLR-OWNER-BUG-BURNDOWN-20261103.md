# PSPLLR / Maverick Hunter X: owner bug burndown

Updated November 4, 2026. Resume through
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

## Completed owner queue: seven bounded outcomes

| ID | State / priority | Required outcome and acceptance |
|---|---|---|
| B1 | **Validated in candidate15; retain in final integration** | **Chill Penguin boss-entry unexpected exit.** Exact04 faults678us beyond the tape: boss activation occurs before model publication and dereferences a null model at08960B00. The game now uses the authored native encounter planes for placement04/80/00 in both current/previous views; ordinary entities keep wide activation. Readiness-only07 was rejected for premature script activation. Actual15 continues from before the fault into live combat. A matched idle/wind versus right+jump/dash check moves X29.456 units farther; a subsequent jump raises Y27.225. Current-build save/load restores the checked position; native audio882,752 stereo frames/44.1kHz has RMS8006.58; the finite run completes/exit0. Evidence: `P60/boss-control-15`, `boss-control-15d`, actual plane fixture and reverted rejection. The engine also reports an unattended unhandled CPU stop as failure. |
| B2 | **Validated in candidate19; retain in final integration** | **Dialogue portraits and text.** Actual X/Alia GE proves the mirrored X quad belongs at the left edge and Alia at the right. The complete CLUT8 portrait and distinct bottom CLUT4 glyph families now keep their crop edges and proportional text. Native/Fit X/Alia pass actual12; settled X32:9 passes actual17. Actual19 qualifies Alia32:9 with applied3.5555556, plus native/Fit controls: the reached static briefing (scene9/no active player) redraws through-mode art using the selected aspect instead of the stale gameplay projection. Live X dialogue continues to use its consumed 3D projection. Evidence: `P60/dialogue-19-alia-*`, reached scene operands and updated compiled contract. |
| B3 | **Validated in candidate15; retain in final integration** | **Boss WARNING red flash.** Actual exact04 red-on frame194.750s identifies a110x60 camera-facing quad at depth100, VT19F, UV0, CLUT4 texture32x32, uniform RGB0060FF/animated alpha. Extend only its horizontal extent using the consumed projection. Actual15 Fit and settled32:9 cover the full view; later195.750/196.750s frames prove centered proportional WARNING artwork and its on/off flash. The separate artwork atlas907 stays untouched. Native/off, material/UV/geometry near-matches and reverted rejection pass. Evidence: `P60/warning-reference-05`, `warning-15-*`, `warning-art-15-wide`, `warning-fixture.bin`. The reference sampling job ended at its diagnostic timeout after retaining the required frame; it is not an end-to-end replay pass. |
| B4 | **Validated in candidate17; retain in final integration** | **Chill Penguin stage-start left black void.** The original LookAt stack-local eye/target shift together at the verified left boundary; the producer limits this to the actual Chill-start bounds, preserving encounter camera/scripts. The original sky-gradient outer edges extend behind the exposed margin using its actual five strips/30 vertices, including the small bottom wedge. UVs, colors, depth and other objects stay intact. A farther camera anchor13 was rejected because X could leave the32:9 view. Actual17 Fit/32:9 images have no left void and keep X visible; physical camera bytes are identical, right input moves X41.80/50.40 units, and adaptive resize1000/1800px passes. Native/off identity is retained from15 and current compiled controls. Evidence: `P60/boundary-17-*`, `chill-sky-fixture.bin`, `current-title-contracts-17.json`. |
| B5 | **Validated in candidate06; final packaging pending B7** | **Diagnostic recording under Mods, enabled by default.** Fresh rebuilt shared UI visibly checks `psp.diagnostics.recording` by default. Actual UI-to-native On completes a721-checkpoint recording with all captured pins admitted by the existing replay helper; clicking Off creates no recording, and Off remains unchecked after reopening the UI. Both finite native runs exit0/completed. No session mode/destination override selects the result. Retained `P60/recording-ui-qa/result.json` SHA256 `9e2585c880a1b6af405834d9fb4a2107c2fcf613d55db2ec5c54c2d8477fe5b5`; native06 `a3c524efda230470a9ce9ae60839b0b43debc437cc31be346ad3344997b5f293`, UI `723f709f12c866c818fbce0732a2a4bc85e926c535f00330f0d6029351b5b0fc`. Earlier57 focused controls retain explicit replay/off precedence, legacy migration, recorder-linked admission and no unsupported XMB recording. Owner profiles untouched. |
| B6 | **Validated native26 / reference27; retain in final integration** | **Host-native HLE/AOT loading.** Keep the original file/async/scheduler paths and guest clock. A bounded native LZSS match copy retains original bytes/registers/cycles and a build-selected original-instruction counterpart. Six thousand independently decoded Allegrex cases pass; actual cold/warm Chill loads match all22,849,024 captured asset bytes and reach proven movement at439.900s. Stage wall time is neutral (~15.751s), so it is not claimed as a faster transition. Shared host-native SHA256 removes repeated portable hashing cost from full-image admission/required recording, retaining full reads and exact digests, safe errors and a portable/build-selected reference. Three matched fresh launches per build with recording On give first-guest-second medians3.447736?2.271038s (1.176698s saved); the same25s in-game-dialogue milestone retains1.181224s savings. OS caches were not flushed. Native26 exact replay verifies all1,680 new checkpoints/events. Evidence: `P60/loading-startup-decision.json`, `loading-stage-decision.json`, `native26-recorder-replay-01`, `current-title-contracts-26.json`. |
| B7 | **Delivered: Source60 private draft and one current verified ZIP** | Native26/UI02,93 frozen inputs, actual-source admission, native/UI supplied-source rebuilds, all20,641 ZIP member readbacks and relocated System32-only UI-to-Play pass. Fresh native/IR1/SS1 defaults and audio100 are preserved; actual default-On recording completes5,396 checkpoints. Private draft `psp-ui-mods-source60` release433814057 has one authenticated byte-exact downloaded asset. Canonical MHX ZIP is replaced only after those gates and independent focus review; prior Source58 ZIP/map remain in history, XMB and owner data unchanged. Archive140,442,889 bytes, SHA256 `1ba66ae5d6a4b479caebd23a6604966175c35053ea591eeafafb09354031d761`. Engine code `e4236065477e0d3d3a7a2a0e39da8d0122dda0b9`, game `0b168933323588a39270cde0fe73cd0afc48600f`. Evidence: `P60/private-delivery-result.json`, package rebuild/archive/relocation/download receipts and final current-central readback. No merge/public publication. |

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
The reached dialogue quads/glyphs, WARNING fill/artwork and Chill sky gradient
are now classified from actual GE captures through the existing transactional
post-DecodeVerts seam. Current source controls: `P60/current-title-contracts-17.json`
contains eight historical passing compiled title contracts, including the retained original
highway96-byte fixture; `presentation-reverted-controls.json` preserves the
dialogue/warning/boundary no-op rejections. `pool-source-controls-13.json` has58
passing focused engine/UI controls, including truthful unhandled CPU-stop
reporting. The later long existing input-script test passes with path8192-byte
and total session65536-byte limits retained; only the bounded press field grows.
Thin-repository controls pass13 tests with the real-source checkpoint gate
deferred until B7 stages the new qualified Source folder.

Candidate15 PE:38,361,088 bytes, SHA256
`4b31ddac48df85a9e7f8044ca90dcabb8e1bf7fa548a0e24ec72c3fe98479456`.
Candidate17 PE:38,361,088 bytes, SHA256
`6210f9cfd1554b0236509d514e1c4a3776ec947e2f5ea60616c5ca13da01c9b8`.
Both preserve68,550 AOT instructions/1,841 functions/187 unsupported sites and
the accepted residual policy. Candidate18 adds the bounded script-field change
for a boot-to-Alia32:9 visual check with live native I/O; it is not a loading
optimization or an exact replay claim.

## Prepared delivery and protected state

Source60 is delivered through the established private channel:

- [Private draft release](https://github.com/mstan/MaverickHunterXRecomp/releases/tag/untagged-4c325bf336406bf8f7c2), tag `psp-ui-mods-source60`.
- One current ZIP at `R/source40-memory-media-burndown/delivery-prepared/mmx/private-delivery/Mega Man - Maverick Hunter X - PSPLLR.zip`, where **R** is the retained `owned-mmx-movie-r3-20261030` parent of P60.
- Current map: `R/xmb-pr38-delivery-prepared/current-private-packages.json`. Per-product MHX fields identify Source60; legacy shared fields retain their explicitly marked Source58 scope.
- Prior ZIP/map: `R/retained-delivery-history/source58-before-source60-20261104`; old private draft `psp-ui-mods-source58` remains immutable history. XMB is unchanged.

All seven B1-B7 outcomes are complete at the evidence scope above. Physical
controller feel, sustained A/V, stage clear/native progression save/fresh reload
and the broader firmware/HLE programme remain separate work. Final metadata,
normal central synchronization, actual current-head/current-central readback and
owned scratch cleanup are recorded with `P60/private-delivery-result.json` and
the final review. Those records distinguish the immutable code origin from
later documentation-only commits.

Preserve strategy checkout/index, held cache/candidates, GoW, original saves,
builds, sessions and accepted AOT/residual policy. No new CPU conversion campaign,
unattended sound, unsolicited visible launch, desktop control or hardware probe.

Current combined source controls: `P60/current-title-contracts-26.json` has ten passing compiled title contracts; `pool-source-controls-26.json` passes89 focused engine/UI/replay controls with one Windows symlink-privilege skip. Final native26 PE is38,367,232 bytes, SHA256 `12cafa3cc74e0b928faa02406c64ca02127be63c4b67dc340e87877d07da7896`. Its93 frozen inputs retain68,550 AOT sites/1,841 functions/187 unsupported sites. B7 delivers the same native26 PE through the verified private Source60 package.
