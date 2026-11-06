# PSPLLR / Maverick Hunter X: PSP UI and enhancement-mod burndown

Prepared and explicitly activated November 3, 2026 at the owner's request.
The active `/goal` authorizes carrying out the full burndown below; owner-facing
windows remain closed until an explicit launch request.

**Latest owner checkpoint:** follow the [current bug burndown](PSPLLR-OWNER-BUG-BURNDOWN-20261103.md)
and [next-session handoff](PSPLLR-OWNER-BUG-RESUME-20261103.md). The owner passed
the Source60 flicker/pause corrections, then reported further dialogue, WARNING,
Chill-start coverage and boss-entry exit defects. A default-On diagnostic Mods
control is source-tested but needs native/UI rebuilding. Tomba-style HLE+AOT
loading is explicitly queued after correctness. Existing eight-outcome acceptance
is historical bounded readiness, not clearance of these new owner bugs.

## Target and defaults

**Subsequent owner UI correction, November3:** window resizing is always available,
including native-aspect presentation, and has no Mods toggle. Widescreen and
rendering quality remain opt-in. Controller choice must be discoverable on the
normal shared Controller surface and support the actual DualSense directly in
gameplay. MHX receives its real cover art through the existing boxart API.
Source58's completed checks below remain historical proof of that earlier build.
Source59 implements and reviews these three corrections. Owner feedback then
identified two remaining presentation defects: intermittent native/wide output
layout changes, and the pause veil leaving extended margins uncovered. Source60
corrected both and the owner passed both checks. The newer defects and delivery
work are in the current bug queue linked above; deeper gameplay remains separate.


Deliver shared recomp-ui with a PSP-themed profile/skin and working, opt-in
presentation, rendering-quality and MHX widescreen mods. Adaptive **Fit to screen**
is required, including correct live resizing through **32:9**. The fixed 32:9
choice is also a required target. HUD anchoring and expanded world rendering,
activation, retention and culling are part of widescreen, not optional follow-ups.

The owner's November 3 clarification governs this PSP work, superseding earlier
general widescreen-on release defaults for this scope:

| Feature | Fresh-profile behavior | Player control |
|---|---|---|
| Base presentation | Authentic PSP 480x272 view; current native behavior | Original/native remains available |
| Resizable gameplay presentation | Always available; native framing remains the default | Resize the normal window; no redundant mod |
| Internal rendering resolution and supersampling | Opt-in mods; native quality initially | Only options backed by working rendering code |
| MHX widescreen | Mod disabled: PSP native aspect | One Aspect choice: **Fit to screen**, **16:9**, **21:9**, **32:9** |
| Enabled widescreen's initial Aspect choice | **Fit to screen** | Persist the player's explicit selection |

Follow X4/X6/SNES MMX's mod-owned feature/choice model. Do not duplicate these
features as unrelated generic Display settings or revive legacy aspect rows.
Use the normal catalog enable state plus its one aspect option; disabled means
native PSP. HUD anchoring/culling fixes are automatically included when widescreen
is enabled. Widescreen must carry its needed viewport/resize capability through
normal activation/dependencies, without requiring an undocumented second switch.
It must not silently enable supersampling or other elective quality changes.

## Read and reuse

Read applicable AGENTS.md instructions, [NORTH-STAR.md](../../NORTH-STAR.md),
[PLAN.md](../../PLAN.md), and both private repositories' current source first.
This file scopes the enhancement goal; PLAN links it and retains broader open
HLE/consumer obligations. Those are not all-family prerequisites for these mods.

- Engine: `F:/Projects/psprecomp/PSPLLR`, private `mstan/pspllr`, checkpoint
  `a5e10a7a942bb8a90194bad66c3689bb79e814c7`.
- Game: `F:/Projects/psprecomp/MaverickHunterXRecomp`, private
  `mstan/MaverickHunterXRecomp`, checkpoint `53f572339b6ae0f5aed3efbef51bb17a96735781`.
- Baseline: [standup-source56.json](../standup-source56.json), the private
  `standup-source56` draft source/build assets and existing Source56/57 proofs.
  Distinguish the engine source pin from the qualified PR41 MMX executable origin.
  Preserve the accepted AOT/residual policy, JIT/IR off, native-HLE default and
  maintained build-selected counterparts in one runtime domain.

These sources were inspected for this plan. Recheck/pin the selected versions
when executing; source patterns are not proof of PSP runtime correctness:

| Reference | Specific implementation and lesson |
|---|---|
| PSX X4, local HEAD `e13b654f` | `F:/Projects/psxrecomp/MegaManX4Recomp/mods/preloaded/packages/mmx4.enhancement.widescreen/1.1.0/manifest.toml`, `src/mods/mmx4_widescreen_plugin.c`, `game.toml`, `docs/SERIAL_REVIEW.md`. Current package is **Custom Renderer**, with adaptive/fixed choices and original authored-map/parallax rendering; older README fixed-16:9 language is stale. Its successful-allocation latches, exposed-region scans, snapshot-owned placement state and draw/lifetime bounds address real wider-view behavior. Do not transplant the retired tile-ring approach. |
| PSX X5, local HEAD `9e02ee61` | `F:/Projects/psxrecomp/MegaManX5Recomp/src/mods/mmx5_widescreen_plugin.c`, its preloaded manifest and `game.toml`. Mod-owned activation, targeted HUD ranges and explicit activation/primitive-cull sites; inspected activation plugin is fixed 16:9, not an adaptive/32:9 implementation. |
| PSX X6, base HEAD `607fe4ac` | `F:/Projects/psxrecomp/MegaManX6Recomp/src/mods/mmx6_widescreen_plugin.c` and `mods/preloaded/packages/mmx6.enhancement.widescreen/1.0.0/manifest.toml`. Working-tree changes contain the desired default-off feature with adaptive/16:9/21:9/32:9 choice, signed bound saturation, world-layer guards and expanded spawn/retention/sprite windows. **These inspected files are locally modified, not qualified by that HEAD.** Observed SHA256: plugin `791bfd3a323a6d3b258390525c21b57a823eec1a7b5c6e1e27613aaa071bef6d`; manifest `f2f500f65fb45a9f766d337c66c6fa82545a64d8b1c60d1a382e6ed1e3f7630a`. Preserve that other campaign's work and use it as a design reference only until independently reviewed. |
| SNES MMX, local HEAD `8a1806c1` | `F:/Projects/snesrecomp/MegamanXRecomp/src/mods/mmx_widescreen_plugin.c`: shared provider aspect choice, activation/reset callbacks, HUD anchoring and expanded sprite capacity included in the feature. The local README has edits; its acceptance claims are not new PSP evidence. Do not copy SNES pixel-aspect choices into PSP. |
| XboxLLR / Blinx / JSRF | Engine `08983f6777fdab8dd2a5412ad3fe52caaaf313be`, Blinx `74078683020e870c56ca80b9513a21ee32029ee2`, JSRF `f9da7723f44132e50e6289d1ecce24b2226e5820`, in `F:/Projects/xboxllr`. Read `tools/native_launcher_ui.py`, `pilots/native-launcher/`, `pilots/native-title/visual_mods.c`, graphics visual backend/presentation includes and title widescreen/visuals mods. Reuse catalog/provider integration, independent quality controls, real client-aspect projection and HUD anchors; do not inherit their enabled defaults or timing features. Local root checkouts may predate these committed release objects. |
| Shared recomp-ui | Inspected pin `ccc186e097b362555292b157ffd303abcea26fbf`, available at `F:/Projects/_wt-recomp-ui-xbox-theme-20261017`. Read `docs/ARCHITECTURE.md`, `src/launcher_system.h` and `src/consoles/xbox/xbox_profile.h`. Add a PSP SystemProfile/theme and thin host adapter using shared panels/providers, without a console-specific UI fork. |

## Burndown: eight required outcomes

M1-M7 now pass implementation and bounded pre-handoff acceptance at the owner-approved
validation depth; deeper encounter/boss/right-HUD and expanded combined-quality
observations remain human Unverified. M8 private candidate publication, reviewed current-package replacement and closed
human handoff are prepared; the final acceptance receipt is linked below.
Reference reading, inventories and prepared builds alone do not close a row. Implement coherent changes, qualify them on built consumers and
fix objective findings. A rejected approach does not satisfy a required outcome.

- [x] **M1 — Working mod catalog and configuration contract.** Reuse the existing
  shared catalog/provider/activation patterns for PSPLLR. Core owns loading,
  options, persistence and generic presentation/quality; MHX owns its guarded
  game-specific view/HUD/actor hooks. Demonstrate that actual runtime behavior
  consumes the selected options, disabled is identity/native, target identity is
  checked, and unknown/incompatible selections fail honestly. Retain existing
  saved choices and reset/state ownership. No new general-purpose mod SDK.
- [x] **M2 — PSP-themed recomp-ui for XMB and MHX.** Integrate the shared UI with
  PSP identity, wave styling, translucent panels, PSP button glyphs and proper
  keyboard/controller navigation. Bind real game/firmware selection, audio,
  controller and native-save controls only where supported; prefill known local
  inputs without committing machine paths. Expose M1's mod controls once each.
  Preserve licenses and other console profiles; no dead controls or HLE/LLE
  runtime switch. Acceptance is a working launcher/settings handoff to both
  consumers, with options surviving close/restart and native-off defaults.
- [x] **M3 — Opt-in resizable presentation mod.** Implement owned window/viewport,
  DPI, swapchain/target resize, letterboxing and fullscreen/window transitions
  through the mod contract. Handle minimize/restore and zero-size safely. One
  coherent drawable-aspect snapshot per frame must feed all view consumers.
  Native/off retains the baseline; enabled Fit follows live resizes without
  focus stealing or requiring game restart. Reuse qualified backend machinery.
- [x] **M4 — Opt-in rendering-quality mods.** Wire real internal-resolution and
  supersampling options through the catalog. Supersampling must render above
  presentation resolution and resolve/downsample; window scaling or MSAA alone
  does not establish it. Keep aspect independent of quality. Qualify native/off
  plus useful higher-quality settings, including one real SSAA setting. Preserve
  framebuffer/resource identities, feedback/readback, alpha, depth, HUD clarity
  and frame pacing. Report quality costs honestly; avoid an open-ended scale matrix.
- [x] **M5 — Genuine MHX widescreen and adaptive Fit through 32:9.** Implement
  the actual camera/projection/viewport and required stage/background/geometry
  coverage from MHX's own contracts, maintaining native vertical framing and
  proportions. Fixed 16:9/21:9/32:9 and live Fit must use the same functioning
  widened view. Handle room edges, parallax, transitions and native-framed
  menus/movies deliberately. Extra width must show valid world content, not a
  stretched/cropped native image, repeated tiles or stale/uninitialized margins.
- [x] **M6 — HUD anchoring and expanded actor visibility/lifecycle.** Anchor
  player bars/weapon/lives to the appropriate edge, boss/target HUD to its edge,
  and centered UI to the intended center; classify screen-space and world-space
  draws. Extend relevant activation, draw culling, retention/despawn, projectile,
  hazard and effect coverage with the view. Preserve native vertical bounds,
  collision, scripted/boss triggers, pools and success conditions except for
  necessary scoped reveal changes. Verify newly exposed objects have real
  collision/behavior, successful-allocation latches prevent duplicate respawns,
  and resize while stationary reveals them correctly. State-owned extra view/
  placement data must survive current-build save/load. These are mandatory
  parts of M5, not separate elective HUD/culling switches.
- [x] **M7 — Bounded integrated runtime qualification.** Reuse existing input,
  screenshot, diagnostic playback and game-state paths. Check native/off; all
  three fixed choices; live Fit through 32:9 while stationary and moving; HUD/
  edge-object behavior; quality alone and one useful wide+quality combination.
  Include representative highway, room/parallax/vertical or hazard setup, boss
  access, pause/death/retry and movie/menu transitions as applicable. Use cheats/
  teleports to reach real behavior without setting its success flags. Check
  current-build state continuity, native-save preservation, audio and cadence.
  Preserve reproducibility of mod identity and consumed resize/aspect events in
  diagnostic replay with only minimal necessary additions. Tests/source/build
  success alone cannot substitute for observed working margins/actors/HUD.
- [x] **M8 — Reviewed private builds and human handoff.** Persist producers,
  integration, title hooks, UI/mod assets, pins and settings in the proper repos;
  do not hand-edit only generated/private runtime output. Rebuild through the
  supported corresponding-source workflow, updating exact identity locks rather
  than weakening them. Include complete matching dependency/UI/runtime sources
  and notices. Verify fresh extracted package defaults and real gameplay, plus
  explicit saved-choice preservation. Keep one current verified package per
  product, preserve old qualified evidence and owner data, complete independent/
  root review and same-reviewer remote/current-central gates, then prepare a
  concise normal-window/audio owner checklist and launchers, initially closed.

## Qualification and scope discipline

- **Owner clarification during execution:** deeper MHX encounter/boss and
  expanded combined-quality coverage may be deferred to human validation.
  Reuse the existing gameplay/quality evidence and keep one brief check affected
  by the final corrections. Prepare the deferred checks in the owner checklist
  and mark them unverified; do not add automated stage/boss sweeps before handoff.
  This changes the pre-handoff validation depth, not the required HUD/culling
  implementation, live Fit/32:9 behavior, replay/save-load, native defaults,
  saved-choice preservation or private package/review gates below.
- Native PSP is the baseline; the new mods start disabled on fresh profiles.
  When widescreen is enabled, its option initially reads **Fit to screen**.
  Fixed presets retain their fixed view when the window differs; Fit follows
  actual drawable pixels through 32:9. Narrow/portrait/zero-size cases must
  preserve proportions or safely box the supported view. Do not silently call a
  fixed 16:9 preset adaptive or substitute stretching for world expansion.
- Keep MHX-specific addresses and semantics out of the game-agnostic core.
  Borrow complete useful implementations where appropriate, not foreign game
  addresses or unreviewed dirty patches. Ordinary correctness fixes must work
  by default; only intentional enhancements belong behind mod activation.
- Mod activation may follow the existing restart/apply contract. Live resizing
  while Fit is already enabled is required; a new universal hot-swap system is
  not required. Restore native behavior through normal disabled/reset paths.
- Baseline/off must not regress. Compare performance with matched features,
  workload and host; distinguish enhancement quality costs from optimization
  gains. Keep sensible original game cadence; do not enable uncapped simulation.
- Reuse representative setups and batch compatible checks, keeping individual
  failures explicit. Do not expand into all-stage gameplay audits or Cartesian
  combinations of every renderer/quality/aspect/model. Mandatory 32:9 and live
  Fit cannot be deferred and then counted complete. Human stage clear and actual
  progression-slot save/fresh reload remain later human work; System Data alone
  never proves progression saving. Scripted death is enough for automated entry.
- Netplay, frame interpolation, fast-loading/CD-speed, unrelated gameplay mods,
  new firmware bootstrap, broad service optimization and public release are
  outside this goal. Maintain required build-selected reference/portable paths
  where changed, without using whole-firmware or all-family closure as a gate.

## Execution, preservation and completion

On activation, search/claim the existing owning central Beads issues under the
PSP meta/game hierarchy, creating bounded issues only if needed. Register this
scope in PLAN and use its eight rows for progress, not another inventory. Work
in isolated feature branches of the private repos; keep all existing staged/
unstaged work and the old strategy worktree/index, held caches/candidates, GoW,
native saves, settings, builds, recordings and owner sessions intact. Do not
interrupt an owner playtest or mutate the X4/X5/X6/SNES/Xbox reference projects.

Up to five owner-authorized helpers may perform bounded independent work within
available runtime/resource slots; reuse helpers. Independently review delegated
work and reproduce meaningful controls. Keep integration/qualification serial.
While capacity is unavailable, prepare useful independent implementation; do
not present prepared work as accepted. Use measured headroom and the existing
benchmark pool, muted/hidden unattended QA and the game's own interfaces.

Reuse existing tools and spend at most ten minutes designing necessary tooling;
then simplify and return to implementation. After two unsuccessful approaches,
reassess/reuse a better foundation rather than accumulating local tweaks. This
does not remove required HUD, culling, Fit or 32:9 outcomes. Keep bookkeeping
compact; no new recorder framework, generic observer, benchmark matrix or
recursive receipt pipeline. Track/audit-clean owned disposable data non-forcibly.

Commit validated coherent work and use private feature branches/PRs for review.
Keep shared recomp-ui changes narrow, pinned and licensed, with the complete
source/patch available privately; no public upstream publication is authorized
by this goal. No main/strategy push, merge, public release, hardware probe,
desktop control or unsolicited visible launch is authorized. Finish the normal
central sync, the same reviewer's actual remote/current-central gate and root
reproduction before advancing a reviewed integration.

**Complete only when M1-M8 are implemented and qualified**, the reviewed current
private packages contain the working PSP UI and all required mod behaviors, and
the owner handoff is concrete and ready. Keep its windows closed until an
explicit launch request. Report all eight dispositions, tested defaults,
remaining human observations and exact build/source locations. Do not complete
this goal with only a skin, a slider, a successful build or a fixed-aspect demo.
Broader HLE/LLE and full-game acceptance remain separately open. Honor owner
stop/check-in immediately and preserve exact resumable state.

## Current private handoff candidate

Implementation origins: engine83559388e83268405e8905195fc441ef1a5fd2cd and
title1e84bb46cf7e2aa936ab4b444ab17935a4f4cde0. Source58 native/UI builds,
current10 strict boot5876/state779 sampled replay, brief wide SSAA2/state check,
and both fresh package launcher/default checks pass. Final private publication,
current-remote/current-central and delivery disposition is recorded under
`G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source58-psp-ui-mods`.
The prepared owner launchers/checklist remain closed in its `owner-validation`
folder. Python3.11+ is required for the thin bridge; local launchers pin3.12.5.
Human observations are separate from automated readiness and remain unverified.

The private `psp-ui-mods-source58` draft assets pass actual download SHA256
verification. The existing current-package map now points to one verified ZIP
per product; prior exact ZIP/map bytes are retained. Final bounded acceptance
uses `source58-psp-ui-mods/root-final-gate.json` in the retained evidence root.
Open `owner-validation/Open-XMB.cmd` or `Open-MHX.cmd` only on owner request.
Both are normal-window/audio launchers with isolated fresh profiles. Human notes
start Unverified; deeper encounter/boss/right HUD and expanded combined quality
remain explicitly owner-deferred. No merge or public release is authorized.
