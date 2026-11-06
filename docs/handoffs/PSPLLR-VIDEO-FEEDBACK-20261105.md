# MHX 0.2 video feedback

Owner reports, November 5, 2026. Central issue: `beads-7n7.1.6`.

| Item | Acceptance | State |
|---|---|---|
| Launch Octopus water backdrop | Extended background remains covered while X crosses the water surface, with native rendering preserved. | Fixed, independently validated on Windows and delivered in private 0.2.1 for Windows/Linux. |
| Armored boss victory | Armor remains aligned during the original boss defeat/victory sequence. | Owner deferred until next report: original armored Storm defeat/exit reached; wobble not reproduced. |
| Settings / Sound vertical alignment | Repeated D-pad up/down does not shift the menu vertically. | Owner deferred until next report: repeated-input checks remain stable here; not claimed fixed. |

Evidence stays private under
`G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source62-video-feedback-20261105`.
The supplied clips are `E:/Downloads/IMG_1406.mov` and
`E:/Downloads/IMG_1392.mov`. Published Native15 / private `v0.2.0` is the baseline.
Existing owner processes, native saves and saved settings are preserved;
background checks use isolated muted profiles and the existing TCP interface.

Use bounded actual before/after checks and focused existing rejection controls.
Linux acceptance remains the owner's reduced boot-to-menu/gameplay smoke check.
Deliver the validated Launch fix as a private 0.2.1 title patch through the
established GitHub and `G:/Nextcloud/Games/PSP` channel, retaining both deferred wobble
reports. PSPLLR toolkit and PSP Menu binaries are unchanged at 0.2.0.
Verify replacements before removing superseded archives; retain one current
version per product/platform and preserve player data.

## Reached evidence and limits

The old Launch transform treated the first 13 sky strips as the entire layer.
At the water approach it panned that panel right while six actually submitted
neighboring strips stayed in their original positions. The fix admits only the
22 additional exact source facts and preserves shared edges. It fills the left
stage boundary without later rightward panning; unknown material/pose/mixed
batches retain their original atomic fallback.

Windows candidate `6ce892426c88d9088979ee135e097996b900a681de942e803cfb7a83bf8099b5`
(38,407,168 bytes) passes root before/after water checks at Fit and 32:9, current
state save/load, and native decoded/pixel identity after draining the queued
render epoch. The old 13-only synthetic right-coverage probe fails at 32:9 near
X400 because it omits six neighboring packets that the actual renderer submits;
the retained failure, actual 19-packet capture, shared-edge contract and root
actual 32:9 coverage check document that disposition. No test pass is invented.
See private `launch-water-review.md` and `root-water-candidate01/`.

The owner confirmed Windows 0.2.0 and clarified that Sound requires repeated
D-pad up/down. Storm and Sigma2 checks at IR4/SSAA2, Fit3440x1387 and3440x1440,
include repeated outer-menu and BGM/SE changes, actual transient backbuffer
captures and a full menu sweep. A final exact15 check at release-default
IR1/SSAA1 with recording actually active also retains identical static menu
pixels through ten repeated D-pad cycles; its normal close exits0. These
debugger-controlled checks make no strict replay claim. Measured panel edges stay fixed; selection
brightens the panel. This has not reproduced the reported movement, and is not
evidence that every reporter condition is clear. See `terra-sound-review.md`.

Armor setup used a cold copied native save with armor15 and disclosed isolated
stage/prerequisite/HP positioning. An original final buster shot, rather than a
victory flag write, caused Storm's defeat. Collapse, explosion, original exit
timer and teleport were reached. Two matched Native/Fit exit poses retain
identical player bytes; IR4/SSAA2 captures show no clear reported armor wobble.
Weapon-get was skipped by the already-owned weapons, so that animation is not
qualified. An armor clip or a precise animation/condition remains needed.

The owner said the reporter likely used maximum settings (supported maximum
IR4/SSAA2, included above) and explicitly approved deferring unreproduced
reports until the next report. Stop additional guessed reproduction cases.

## Delivery

Private [v0.2.1](https://github.com/mstan/MaverickHunterXRecomp/releases/tag/v0.2.1)
targets game commit `f2b12806fe9c01a0d8bb8e9e39d5d6a5593062cf`.
The Windows ZIP and Linux AppImage are verified in `G:/Nextcloud/Games/PSP`;
only their two superseded 0.2.0 game archives were removed. Matching complete
source ZIPs are embedded and separately attached to GitHub. The unchanged PSP
Menu and toolkit 0.2.0 deliveries, player saves/settings and owner sessions are preserved.
Exact artifact hashes and acceptance limits are in
[the delivery record](../releases/0.2.1-delivery.json).

Windows packaged menu-to-game and build-selected reference boot/highway pass.
Linux Native/reference builds reach visible Sigma2 gameplay with the original
controller flow; this is the requested bounded smoke check. The final AppImage
passes dependency/RPATH checks, unchanged executable text and embedded-source
readback. Its actual deployed PCRE2 version is 10.42-4ubuntu2.2, so the source
archive contains that exact package's checked source instead of the older
cached 2.1 closure. No extra Linux gameplay matrix or broader firmware acceptance
is claimed. Both wobble reports remain owner-deferred, with no further work
until another report supplies a reproducible condition.
