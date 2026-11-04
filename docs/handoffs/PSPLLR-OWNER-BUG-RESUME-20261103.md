# Resume PSPLLR owner bugs and loading burndown

> Completed November4,2026: the linked B1-B7 owner queue is validated and
> delivered as Source60. Current private release: tag `psp-ui-mods-source60`,
> [authenticated draft](https://github.com/mstan/MaverickHunterXRecomp/releases/tag/untagged-4c325bf336406bf8f7c2).
> Native code origin `e4236065477e0d3d3a7a2a0e39da8d0122dda0b9`, game checkpoint
> `0b168933323588a39270cde0fe73cd0afc48600f`; ZIP SHA256
> `1ba66ae5d6a4b479caebd23a6604966175c35053ea591eeafafb09354031d761`.
> See the [completed burndown](PSPLLR-OWNER-BUG-BURNDOWN-20261103.md) and retained
> `P60/private-delivery-result.json`. The original resume instructions below
> retain exact historical diagnostic/replay scope; do not restart this queue.
> Broader firmware/HLE and unverified human gameplay checks remain separate.


Owner requested a safe Git checkpoint and a new-session handoff on November3,
2026. Engineering stops at this checkpoint; this document does not start a goal.
Keep healthy existing replay/owner sessions running and inspect their result/state
before doing new work. A new `/goal` using this file authorizes the queue below.

## Read first and scope

Work in `F:/Projects/psprecomp/PSPLLR` and the thin sibling
`F:/Projects/psprecomp/MaverickHunterXRecomp`, both on
`feature/psp-ui-mods-widescreen-20261103`. Read applicable AGENTS.md, both
`wt-native-services-20261020/NORTH-STAR.md` and that protected worktree's PLAN,
then this engine's NORTH-STAR/PLAN and the linked
**[owner bug burndown](PSPLLR-OWNER-BUG-BURNDOWN-20261103.md)**. The latter is the
current feedback queue; keep the broader HLE/LLE gaps separate.

Complete B1–B7 in that list, prioritizing the Chill Penguin boss-entry exit,
then the remaining widescreen UI/boundary corrections and actual diagnostic
Mods toggle qualification. After correctness, implement and measure the newly
requested Tomba-style host-native HLE+AOT loading reduction. When the outstanding
queue passes its normal gates, automatically cut/deliver the next private release.
Do not stop with only research, tools, a build, or ready-for-release status.

Two fixes are already owner accepted: vertical layout flicker and full-width
pause backdrop. Preserve/reuse those results rather than repeating owner checks.
Named DualSense, always-resize, optional quality/widescreen, cover art and saved
choices remain required. PSP-specific owner defaults are native PSP initially;
widescreen/quality opt in, with enabled widescreen initially Fit and choices
Fit/16:9/21:9/32:9. Recording is the requested exception: diagnostic recording
should be default On under Mods and retain an explicit saved Off.

## Current source versus built state

- Engine/game commits on the private feature branches are the checkpoint source.
  Read `git log -1`; the thin game's `psprecomp.pin` names the checkpoint engine.
  The user's held strategy work is **not** included in these commits.
- Image-owned presentation + pause veil were built and qualified in retained
  Source60 candidates04/05. The owner passed both visible checks on04; exact05
  also passes the live no-stepping reproduction and native controls.
- The later Diagnostic recording mod is implemented in source with57 root-run
  existing focused tests passing, including compiled entry/configuration checks.
  **It is not yet in a newly built native/UI package or in the owner's running
  candidate.** Build it and verify actual recording On/Off through the shared UI.
  Do not claim a hidden/dead toggle or new UI handoff has passed.
- The thin game's `game.toml` still pins the immutable Source58 qualified package
  (87 files). This remains separate from the implementation source pin. Advance
  it only against the final newly staged matching source/PE/Build.cmd identity.
- Portraits, warning fill, camera anchoring, boss crash and Tomba loading have
  not been implemented. Do not infer whole-game, performance or HLE/LLE closure.

## Exact failed session and how to replay it

Define **P60**:

`G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source60-presentation-fixes-20261103`

Verified copied recording:
`P60/owner-crash-preserved/session-1793770121412792`.
Original remains under `P60/window-mhx-04/installation/diagnostics/`.
Its manifest is complete with36,875 sampled checkpoints,615.197130 guest seconds,
and all9 listed inputs verified. Preserve **the entire directory**, including
initial memstick/settings/mods, `events.pprec`, `checkpoints.jsonl`, manifest and
record-session. These contain private player data; keep them outside Git/public
records. `P60/owner-crash-preserved/receipt.json` pins original and copy.

Use this exact04 executable, not05 or a rebuilt source checkpoint:
`P60/window-mhx-04/installation/PSPLLR.exe`, SHA256
`f559c118500bc879f56c7ec921aeded97d5173b611bfa0d8467c4166fdfcdb29`.
External ISO: `E:/Downloads/Mega Man - Maverick Hunter X (USA).iso`,
470515712 bytes, SHA256
`da9d4b1a4af58a8e7b4fab325dcc95c44df7e2124f9b1edbf4284491bc69db27`.
Never copy it into Git or the release.

The exact strict replay completed with the existing helper under the measured
host pool: **all36,875 declared checkpoints/events matched**, process0. Its job
is `P60/job-owner-boss-replay-01.json` (completed tool session77176).
**Read `P60/owner-boss-replay-01/replay-summary.json`, `native-result.json`,
`replay.log` and the pool output first. Reuse this accepted exact baseline;
do not start another identical10-minute strict replay just for the handoff.**

For a later justified replay, use a fresh output directory and the installed
Python. Run through the existing benchmark pool with exact JSON argv/env:

```powershell
& 'C:/Users/Matthew/.pyenv/pyenv-win/versions/3.12.5/python.exe' -X utf8 -B 'F:/Projects/psprecomp/PSPLLR/tools/pspref/replay_diagnostic.py' 'G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source60-presentation-fixes-20261103/owner-crash-preserved/session-1793770121412792' --exe 'G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source60-presentation-fixes-20261103/window-mhx-04/installation/PSPLLR.exe' --image 'E:/Downloads/Mega Man - Maverick Hunter X (USA).iso' --output '<fresh-private-output>'
```

Do not pass `--candidate` for exact baseline reproduction. Candidate replay is
explicit changed-build exploration, not exact-build equality. This recorder
checks sampled RAM/register/checkpoint/events; it does not prove full-machine or
performance equality. Its helper automatically isolates profiles and mutes the
hidden runtime. There is no current CLI seek/fast-forward or periodic snapshot
for this single boot-origin recording; do not build another replay framework.

**Important crash caveat:** the original entry report says completed/exit0 and
CPU reports no AOT rejection. Exact04's host loop can break on CORE_STEPPING_CPU
without marking failure, so those reports do not rule out a guest stop/fault.
Strict replay deliberately stops at its last recorded checkpoint and may stop
before the original fatal transition. A verified result alone does not clear B1.
Use the existing helper.prepare on the immutable recording to make a **new**
private session, enable its debugger port, and inspect/save just before the
terminal checkpoint; debugger-managed stepping is diagnostic, not strict replay
acceptance. Full concrete continuation and RPC guidance is in
`P60/diagnostic-replay-handoff.md` and `docs/PSPLLR_DIAGNOSTIC_PLAYBACK.md`.

Use that same recording to obtain only the needed GE frames: X portrait,
Alia portrait and WARNING with red flash on. Retain source vertex batches,
materials/texture/UV/color and viewport/scissor. The current decoded-vertex mod
does not alter original GE inputs. Capture Chill-start camera/view operands and
the boss-entry stop as concrete new evidence; avoid another broad matrix.

## Camera lead: research, not a fix

Original scene camera is scene+0x40 (known camera08A27880), centerX/Y+0/+4,
left/right bounds+0x40/+0x48 and native half-width+0x68. Original clamp08806694
limits center to L+half/R-half; camera/player bounds+0x24/+0x28 also feed physical
player clamps and must remain unchanged. A promising guarded render-only seam
is LookAt call088060D0, delay088060D4, RA088060D8, with temporary eye/target/up at
sp+0x20/+0x2C/+0x38. A verified clamp can shift eyeX and targetX equally to anchor
the expanded view while original view/frustum construction runs normally.
First prove active finite bounds with the actual Chill-start camera0xE4-byte and
view-input snapshot; screenshot alone is insufficient. Narrow rooms may not fit
both edges and need an explicit supported policy. The current AOT source SHA
e5533865… is unchanged; a new guarded site changes that hash, not automatically
coverage or the accepted residual. Do not reopen a CPU coverage campaign.
Full primary-source sites, module hash and objdump commands are retained in
`P60/camera-boundary-research.md` (SHA256
`9e337706d48716e13760e0f35f5461a805ed423512797ca4dd634d1ccd13306d`).

## Active owner session: preserve it

Owner asked to relaunch while this handoff is prepared. Candidate05 was reopened
through recomp-ui using the existing Source59 UI and the original Source58
UserData; owner launch result is `P60/owner-validation/launch-result-02.json`,
native PID74344, session
`.../source58-psp-ui-mods/owner-validation/MHX/UserData/Launches/play-1094tm5k/session.json`.
Owner pool/tool session18319 retains that run. Recheck its actual state first;
do not interrupt, replace its files/profile or launch another visible game.
Candidate05 automatically records below its own installation/diagnostics.
The new Mods toggle is absent from this older compiled UI; the owner was told.
Normal window/audio and actual named DualSense are required for human handoffs;
unattended runs stay muted/hidden and physically input-isolated.

## Workflow and completion

Use up to3 bounded helpers where the owner's existing authorization applies;
reuse available helpers and keep integration/qualification serial. Independently
review delegated work and reproduce meaningful original rejection controls.
Prioritize implementation and acceptance, with at most ten minutes designing a
necessary tool change; reuse existing recording/build/QA. After two failed
improvement experiments reassess the approach. Avoid inventories, observer
frameworks, extra source archives or bookkeeping as substitutes for fixes.

Maintain the linked B1–B7 dispositions and central issues at meaningful decisions.
Use the existing private engine/game PR1 feature branches; finish normal Beads
sync and same-reviewer actual remote/current-central/artifact checks before
advancing a reviewed integration. No merge/main/strategy push/public release.
On completed validated burndown, deliver one verified current MHX private ZIP
using the prepared existing Source60 package flow and normal gates, preserving
saved choices/native saves and superseded history outside delivery.

Preserve `wt-native-services-20261020` HEAD3453b560418bdf9ce7902cbb723254f2ffc50fcb
and raw index at
`F:/Projects/psprecomp/psprecomp/.git/worktrees/wt-native-services-20261020/index`
(152229 bytes, SHA2568de3f38759e5aa55405964d4bb6180fd70a825701f45e9eba926cc9f125452d8),
remote strategy b18b39a5d7ed023a1f0cca673177df0eac3a144b, held candidates/cache,
GoW, all owner saves/builds/sessions and accepted CPU residual. No hardware probes,
desktop control or unsolicited visible launches. Use measured capacity and the
existing host pool; declarations are advisory and healthy jobs are preserved.
Track and clean owned disposable data only after retaining necessary evidence.

## One-line resume goal

```text
/goal Carry out F:\Projects\psprecomp\PSPLLR\docs\handoffs\PSPLLR-OWNER-BUG-RESUME-20261103.md and its linked bug burndown through validated private delivery.
```
