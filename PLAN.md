# PSPLLR: execution plan and burndown

Updated November 6, 2026. **This is the sole live queue.** Central Beads mirrors
it under `beads-tud.30` / `beads-tud.30.17`; optimization also relates to
`beads-tud.30.16` and campaign `beads-2wy8.1`.

## Shared service migration

`beads-tud.40` relates this bounded migration to `beads-69le5`. The
[shared persistence adapter](docs/SHARED-PERSISTENCE.md) replaces state-file and
diagnostic-metadata publication with the pinned shared implementation. PSP
serialization, HLE, guest coverage, rendering/audio/input, mod writes and native
saves remain their existing contracts. A built MHX Windows candidate and its
individual native owner review are required before this migration is accepted.

**Engineering resumed by the owner on November 1, 2026** through the saved
[burndown goal](docs/handoffs/PSPLLR-NATIVE-HLE-BURNDOWN-GOAL-20261101.md).
Read [NORTH-STAR.md](NORTH-STAR.md) before resuming. Historical next-action and
hold instructions are superseded by this plan.

## Debug symbol runtime and discovery burndown

Owner-authorized November 5 under `beads-tud.34`: explore every follow-on area
from the debugging.games PSP pilot and carry accepted changes through useful
consumer validation and the next applicable release. This is the active queue
for this research branch, now completed; the other product queues remain preserved.
Work solo. Reuse existing evidence and checks; prepared tools, archive counts,
static emission and source agreement do not count as runtime qualification.

| ID | Work area | State | Acceptance and remaining scope |
|---|---|---|---|
| D1 / `.34.1` | Actual discovery integration | Accepted | Toolkit `discover` and checked `compile` consume exact ELF/profile inputs through the pinned corrected compiler: 621 Puzzle and 3,243 Melodie functions translate. Forged extents/tables, changed ELF/compiler bytes and implicit title-hook names are controlled. Owned encrypted MHX rejects safely; its reached-code route remains required. |
| D2 / `.34.2` | Explain discovery gaps | Accepted disposition | All 28 outside targets are exact module import stubs. All 644 residual entries have individual records: 50 HI/LO relocation associations, 594 without examined static references. The 66 encoded pairs match relocated values; only 12 are adjacent. Nonadjacent dataflow and residual reachability remain unverified. No guessed sizes or interior hardcaps. |
| D3 / `.34.3` | DWARF and runtime contracts | Accepted bounded contracts | All 255 concrete debug ranges match sized symbol extents after normalization. Three selected ABI layouts compile against actual reference structs. Original memcpy/strlen/strtol routines match native groups on 370 independent MIPS reference pairs, including full GPR/HI/LO/32MiB RAM and eight errno cases. Hardware, devices and other SDK contracts remain outside qualification. |
| D4 / `.34.4`, existing `.32` | VFPU conditions and cycles | Accepted correction | Actual cached/uncached AOT groups match adopted interpreter/block/cycle logic on 442,368 pairs; 128 reserved-selector guards and 1,922 execution barriers pass. Selectors 0–5 admitted by default, 6/7 retain fallback. Original metadata rejection probe exposes 6,144 legacy errors and zero corrected errors. Source-profile cycles are qualified, physical clocks are not. |
| D5 / `.34.5` | Broader debug corpus | Accepted finite survey: 39/39 | 115 ELF files deduplicate to 109 inputs: 107 symbol/decoder probes, two stripped dispositions. 16,595,851 words decode with zero invalid results; 525 VFPU-likely words. Both linker maps and PBP containers inspected; mixed map rows cannot become blanket function roots. Legacy .debug is distinct from qualified DWARF2+ evidence. |
| D6 / `.34.6` | Integration and delivery | Delivered and verified | Toolkit 0.2.1 Windows/Linux/source published privately from `19d85c2`. Bundled-Python, discovery/compile, argument/environment/local-import checks, archive content readback, full remote download/server hashes and Nextcloud-copy gates pass. Old toolkit archives removed after verification; player packages/saves/settings preserved. See [delivery](docs/releases/toolkit-0.2.1-delivery.json). |

**Research/standalone-toolkit rows: 6/6; release delivered. The separate scoped
existing-consumer regression passed; PR #3 merged after owner approval.** The
[content-pinned result record](docs/reference-results/PSP-DEBUG-SYMBOL-BURNDOWN-20261105.json)
retains decisions and private evidence identities. Remaining limits include 594
static-reference-unverified entries, nonadjacent HI/LO dataflow, 1,118 interior
block targets, two stripped inputs and untested library/device contracts. These
are scope limits, not proof of dead code, general runtime completion, whole-game
accuracy or a performance improvement. Current full-tree policy retains five
stubs/topology findings and one purity finding, all unchanged from the pre-PR baseline after fixing the new documentation
path. The original standalone-release record preserves its earlier six/two
counts; neither record claims full-tree policy passes.

Execute D1 and D2 with the existing two samples first. D5 acquisition/content
inspection may proceed independently with bounded I/O/storage while builds wait.
Then use qualified debug metadata for a few executable D3 contracts and complete
D4's measured decision. Newly demonstrated defects enter the owning row; do not
grow a generic instrumentation project. Keep source/binary identities and raw
private evidence in the existing artifacts, with concise aggregate results in
the repository and Beads. Commit and publish coherent validated decisions.
When all rows pass, D6 includes cutting and delivering the release automatically;
release-ready is not completion. Current player packages remain authoritative
until their replacements have passed the normal gates.

### Consolidated review validated and merged (November 6)

1. **One consolidated PR is required:** the owner clarified that former PRs #1
   and #2 should be combined for review and held until validation, not merged
   separately. The agent had incorrectly merged them using prior evidence.
   Those integrations and their bookkeeping were reverted without rewriting
   history; `main` at `37a2dda` exactly matches the pre-merge `a5e10a7` file tree.
   [Consolidated PR #3](https://github.com/mstan/pspllr/pull/3) reapplied both
   complete scopes on restored main. The owner approved the merge on November 6;
   both scopes are landed together in `29fa959`.
   Repair tracking is `beads-tud.38`; original PR-preparation was `beads-tud.35`.
2. **Existing-consumer regression accepted:** the owner requested and accepted step 2.
   `beads-tud.36` owns the
   [validation checklist and current results](docs/handoffs/PSP-DEBUG-SYMBOL-PR-VALIDATION-20261105.md).
   Fresh focused controls, matched route generation, both native and maintained
   reference builds, MHX gameplay/state/audio/resize and PSP Menu navigation/
   serializer/resize checks pass. Both rebuilt bundled-Python launcher Play
   paths pass. The [final result](docs/reference-results/PSP-PR3-CONSUMER-VALIDATION-20261105.json)
   records evidence, setup rejections and limits; legacy full-tree policy findings
   remain. The owner explicitly requested the merge on November 6; PR #3 is merged
   as `29fa959` and `beads-tud.36` is complete. Further research stays held.
3. **Further discovery/game coverage also on hold:** symbol-stripped finder
   comparisons and matching Puzzle Bobble/Melodie gameplay tracing remain
   unstarted follow-up work. The 594 entries without examined incoming references
   and 50 HI/LO associations remain candidates; their runtime use is unproved.

## Existing product work

**New 0.2 video feedback, November 5:** follow
[the three-item feedback queue](docs/handoffs/PSPLLR-VIDEO-FEEDBACK-20261105.md)
under `beads-7n7.1.6`: Launch water backdrop coverage, armored boss-victory
alignment and Settings/Sound vertical alignment. Published private 0.2.0 is the
baseline. Launch's adjacent-panel continuity fix passes independent Windows
Native/Fit/32 rendering and current-build load checks; its private 0.2.1 title
patch is delivered on GitHub and Nextcloud for Windows and Linux, with matching
source and verified archive hashes. See [the delivery record](docs/releases/0.2.1-delivery.json).
The owner deferred the unreproduced wobble reports
until the next report, after repeated D-pad checks and the original armored
Storm defeat/exit check. Neither is claimed fixed. Preserve owner
sessions/saves/settings and retain boot-only Linux
acceptance; PSP Menu remains at 0.2.0. The subsequent toolkit 0.2.1 discovery
release is recorded above.

**New Source61 owner feedback, November4:** follow
[the presentation follow-up](docs/handoffs/PSPLLR-PRESENTATION-FOLLOWUP-20261104.md)
for the Start overlay/menu, Spark Mandrill left boundary and content-qualified
weapon-get/stage-select/boss-reveal framing, dialogue punctuation, Launch Octopus entry/stability and Storm Eagle clouds. Native06 fixes the reached presentation/entry issues, including actual paused resize with frozen physical history and the reproduced early Launch sky exit. Native06 is open for owner play; final source/archive/replay/private delivery gates remain pending. Source60 remains the delivered ZIP until replacement verification. Keep
the owner's live run/profile untouched; use separate muted captures and retain
pillarboxing where the original scene has no useful wider content.

**Source61 respawn fix is ready for owner playtest:** P9/P10/P12/P13 remain qualified. P11's Sigma1 route report is resolved: the owner got lost, with no platform defect. New P14 Sigma2 checkpoint1 respawn admitted an unavailable preceding-room encounter in wide view; native15/game65c4786 restores original admission for that exact controller. Fresh-save failure/correction, root Native/Fit/32 init/load/controls and two real pit-death/automatic retries pass. Recomp-ui PID66008/host71660 points to the validated runtime15 and the active profile's fully upgraded copied slot0003; no checkpoint auto-load. Preserve the separate captured frozen13 run. Matching original-loading/digest counterpart16 passes its bounded28s boot/highway consumer. The distinct older06 null-model exception and final source/package/delivery gates remain pending. Native06 package01 is superseded/unpublished; Source60 remains canonical. Follow current-ui-launch.json and the follow-up for subsequent owner Play actions.

**Active owner bug queue, November4:** the picture-layout flicker and full-width
pause veil remain explicitly owner accepted. B1's premature boss activation is
fixed by the authored native encounter predicate; actual15 reaches combat with
matched active-input, audio and current-build save/load checks. B3's full-width
WARNING tint and proportional artwork pass actual15 at Fit/32:9. B4's scoped
Chill-start render anchor plus authored sky-gradient extension pass actual17,
including player visibility, physical camera identity, movement and adaptive
resize. B5's actual default-On Mods recording and saved-Off checks pass06.
Ten current compiled title contracts and89 focused engine/UI/replay controls pass
(one Windows symlink-privilege skip). Follow the
[bug burndown](docs/handoffs/PSPLLR-OWNER-BUG-BURNDOWN-20261103.md) for exact
identities, rejected candidates and limits. B2 now passes Alia32:9 in19 using
the qualified static briefing domain, alongside retained X32:9/native/Fit evidence.
B6 now passes bounded native/reference loading and host-file digest qualification:
actual fresh-launch startup saves1.177s with recording On, stage-transition time
remains neutral,22.85MB asset RAM matches, and a new1,680-checkpoint exact replay
passes. B7 is delivered as the verified Source60 private draft/current MHX ZIP.
All seven owner-bug outcomes are complete at their bounded scopes; see the
burndown for immutable code/artifact identities and remaining broader work.
Source60 is a bounded private update; broader gameplay and firmware/HLE
acceptance remain separate. The original
36,875-checkpoint tape/exact04 executable remain immutable; its accepted strict
replay is retained. All work uses isolated muted profiles; the old owner05
process had already ended before this resumed work.

**Current owner UI feedback, November3:** make the owned window always resizable;
remove the redundant resize mod while retaining native aspect and optional
widescreen/quality. Expose normal named controller selection and direct SDL
DualSense gameplay, preserving legacy XInput choices. Add MHX's actual US cover
through the existing shared UI artwork API. These three product fixes supersede
the earlier resize-opt-in requirement. Source59 implements and qualifies them:
53 existing focused controls and10 thin-repo purity controls pass; both UI/native
builds pass. Actual UI selects the live DualSense by name and exact GUID/path,
persists it into native runtime configuration, and the scripted highway IR2/Fit
case consumes three real resizes and exits0. This does not claim physical-button
acceptance: unattended input is deliberately isolated. The corrected normal UI
is open for the owner, reusing the saved Source58 UserData (IR2/SSAA2/Fit retained).
No owner process was stopped. Complete Source59 preview/evidence is under
`source59-launcher-feedback-20261103`; qualified Source58 archives/assets and all
held evidence remain unchanged. No new controller framework, archive/source-build
matrix, broader gameplay sweep or performance claim. Human controller feel and
previously deferred mechanics remain open.


**Active enhancement goal, owner-authorized November 3:**
[PSP UI and enhancement-mod burndown](docs/handoffs/PSPLLR-UI-MODS-WIDESCREEN-BURNDOWN-20261103.md).
The owner's November3 defaults are native PSP initially, with resizable
presentation/rendering quality supplied as opt-in mods. Widescreen is mod-owned
and initially disabled; its Aspect choice is Fit to screen, 16:9, 21:9 or 32:9.
Fit defaults when the mod is enabled. The eight outcome rows include mandatory
HUD anchoring, expanded activation/retention/culling and live Fit through32:9.
Execution uses private draft [engine PR1](https://github.com/mstan/pspllr/pull/1)
and [game PR1](https://github.com/mstan/MaverickHunterXRecomp/pull/1), tracked by
`beads-tud.30.17.34` and `beads-7n7.1.3`. Engine code is
`83559388e83268405e8905195fc441ef1a5fd2cd`; title code is
`1e84bb46cf7e2aa936ab4b444ab17935a4f4cde0`. No merge or strategy push.

The enhancement implementation and bounded pre-handoff checks pass. Current10
uses the qualified native MHX executable9adae58774d9fc20e90cde975981cafe4bb480c5ab6a6754ebe48e5d9da5eebe;
XMB05 uses362cec0a4a345593395d4c1dbc7b1312319f2a791dccff040b55776d9b3ea155.
UI06 uses847ff680aa7bc329b3188e0f78f3300a6809e43d612f492030d199cc6092f757.
Native/off, fixed16:9/21:9/32:9 and live Fit are qualified at their retained scope.
HUD/pause framing uses actual GE aspect with original guest HUD stores intact.
One newly allocated moving car behaved and retired without duplicate allocation
through resizing. This does not prove every actor or flag0x10 one-shot semantics.

The current10 normal-play tape verifies5876 checkpoints/events with six resizes
and ordinary pause/resume. WideSSAA2 renders1936x544 to960x270; actual current-state
restore retains held fire and fresh strict state replay verifies779 checkpoints.
Both fresh extracted package UI-to-native boot/default checks pass with a clean
System32-only PATH, native/off settings and persisted normal audio100 (QA muted).
These cold checks reach XMB Saved Data Utility/MHX autosave notice; current10's
separate exact-PE evidence establishes the observed highway/quality behavior.
Existing fixed-view, live HUD/actor and saved-choice controls are reused.
The debugger-managed tape remains strictly rejected outside the playback contract.

Independent review corrections honor force1x compatibility FBO allocation and
clear six inherited shared-UI test controls for normal launches. Original rejection
probes and affected current runtime checks pass. Both native/UI corresponding-source
builds pass; incremental UI configure validates current source with unchanged
compiled C++ inputs. Packaged UI06 sidecars are current. Root verifies every file
in both archives, all158 frozen native source pins and complete UI/SDK maps.
The corrected MHX docs digest is locked exactly; source validators remain strict.

M1-M8 implementation and pre-handoff acceptance are complete at the owner-approved
validation depth. Both private draft assets pass actual download verification;
one verified current ZIP per product replaces the earlier ZIPs with exact history
retained. Same-reviewer source/artifact/remote gates pass; the final sync/current-
central/readiness receipt is `source58-psp-ui-mods/root-final-gate.json` in retained
evidence. This bounded goal prepares human validation; it does not pass its human
observations or close the broader initiative. The prepared isolated normal-window/audio handoff is closed at
`G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source58-psp-ui-mods/owner-validation`.
Owner clarification explicitly defers deeper encounter/boss/right-HUD and expanded
combined-quality observations to human validation; those remain Unverified.
Controller feel, sustained audio/A-V and later human stage clear/progression-save
are also open. Broader HLE/reference, held optimization and accepted CPU residual
are preserved; no full-game/performance/final-release acceptance or merge is claimed.

**Private stand-up checkpoint, November 3.** The owner called the running MHX
"very very solid". Preserve that live session and existing native saves/settings.
The reviewed PR42 engine source is checkpointed for private `mstan/pspllr`, with
its thin consumer in private `mstan/MaverickHunterXRecomp`. Exact qualified
runtime origins and source/binary/archive pins are in
[standup-source56.json](docs/standup-source56.json); generated AOT, firmware,
game inputs and player data stay outside Git. Matching private checkpoint
assets retain the complete supported source-rebuild path. The next requested
conversation is PSP-themed recomp-ui, resizable native presentation, qualified
internal resolution/SSAA and real adaptive Fit, using current XboxLLR references.
The owner subsequently activated the linked enhancement goal.
Broader correctness/reference and human progression gaps below remain open.

**Resolved: Source56 delivery; human-validation handoff ready.** `.17.32` is
closed at the finite refresh scope. Both supplied-source rebuilds, relocated launcher/profile
checks, independent/root full readback of all40,673 archive members and the strict
5,396-checkpoint packaged MMX boot replay pass. One current verified ZIP per
product now carries qualified PR42 XMB / PR41 MMX; previous ZIPs and the previous
map are retained in history. The existing current-package map is updated, with a
local copy under retained `source56-private-delivery-refresh`. NormalSync0/12.64s,
SAME actual remote PR42/PR41/current-central/artifact/protected-state and root
reproduction pass. Rootfinal4,187B SHA256
`532945fb308989e6bdac64ff984c9da5a32567492dda4b99b594a80c437385c9`
records the completed bounded gate. The new isolated normal-window/audio handoff
is ready **closed** at
[owner-validation](<G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source56-private-delivery-refresh/owner-validation/README.md>).
It includes both launchers and pending human notes for settings, controls, spawn
pacing, audio/A-V and stage-clear/progression-slot save/fresh reload. No owner
window was launched. Native PSP-wide defaults and whole settings preservation
are checked; adaptive Fit is unsupported, not claimed. Three owned compiler/
rebuild scratch directories totaling3,489,805,633B are cleaned with exact source,
qualified/rebuilt PEs and raw evidence retained. Owner data/held work/accepted CPU
residual are preserved. No speedup, full HLE/LLE, final release, merge or strategy
push is claimed. Human observations remain pending; this completes the bounded
readiness goal, while the broader implementation initiative stays open. Use this
prepared setup when the owner requests play; do not restart baseline/Registry/
bootstrap matrices or launch a window without that request.

**Resolved: Source55 bounded MMX mechanics.** Current Source53 native build
passes charged hold/release/projectile travel and visible damage/hurt/blink/
continued control. Two directed existing-driver cases exit0 with5396complete
checkpoints each; all47PNG/recording pins and actual inputs pass independent/root
review. Firsttrafficapproach givescharge/control only; damage-only fartherapproach
supplies health-bar loss/recovery. NormalSync0, SAMEactualunchangedPR41producer/
currentcentral/protected-state and root reproduction pass; rootfinal1072B SHA256
`e4bdac319f537877013d0031b4a53ef781460244295cc69a8354c26fa4d871ba` under retained source55-mmx-damage-charge.
No engine change/build/new framework was needed. Both recordings are complete;
Source56 strictly replays the charge tape, while damage02 remains unreplayed.
No numericHP/chargelevel, projectile targetdamage, performance/audio/
A-V or wholeCclaim. `beads-7n7.1.2`, all8broadareas and the fullinitiative remainopen.
Later humanstageclear/progression-save/freshreload and broader mechanics/pacing
remainopen. Preserve accepted evidence instead of repeating these checks.

**Resolved: Source54 native Registry category creation.** `.17.31` is closed;
[PR42](https://github.com/mstan/psprecomp/pull/42) is OPEN/unmerged at
`512014ae4b20be5501301e568cac4b0490aea093` on PR41. Existing-capacity mode1
category creation and unsupported DIR-key rejection pass original/native8/5
full caller/ABI/file comparisons, actual Sony readback of native-produced files,
pending-state dirty save/load, unchanged31/10 allocation and actual XMB edit/
reopen/cancel/fresh reload/serializer checks. All10 DREG phases match original;
only three scoped opaque IREG words and their valid digest differ. Independent/
root ENTIRE review, normalSync0, SAME actual11remoteGitblob/currentcentral/
protected-state and root reproduction allpass. Rootfinal1347B SHA256
`77c901b8db4641bae569ac714a3c4ea07202bf9e065d1892990bd09bfc19f3f2` under retained source54-registry-directories.
General block growth/new XMB category-creation reach/whole H6/full goal remainopen.
Current packages, heldwork, owner files and acceptedCPUresidual staypreserved.
No performance-win, package refresh, merge, strategy push or final-release claim.
Stop further Registry permutations and repeated baseline/bootstrap work.

**Resolved: Source53 native ATRAC state continuation.** `.17.30` is closed;
[PR41](https://github.com/mstan/psprecomp/pull/41) is OPEN/unmerged at
`fe02a9afeb1b23a80fd2c509bbaf4e35fae57819` on PR40. Native Atrac2 compressed-history
replay removes the reproduced2555-byte/two-output post-load PCM defect. Corrected
fullSDKreport/PCM/rawtimes/guards/649ABI masks match uninterrupted playback;
original lower codec remains unchanged. CurrentMMX build, six80s fullaudio/capture
checks and actualheld-right save/load/fresh1196checkpoint replay pass. CPU pairs
+10.31%/-0.22%/-8.39% within22.95%baselinevariation are neutral/inconclusive; no
speedup claim. RawB2three-dispatch/sampleRAM differences remain explicit and
uncaused; no fullmachine claim. Independent/root ENTIRE review, normalSync,
SAMEactualsixremoteGitblob/currentcentral/protected-state androot reproduction
allpass. Rootfinal2013B SHA256
`3e5393f0d0fae73f1a91d94f6ab1287a431260ff023cb39284a94111f37cd6b0`.
History storage/restorework growswithdecoder epoch; legacyAtrac/independentcodec/
SASME/fullH5/otherareas remainopen. Currentpackages, heldwork, ownerfiles/sessions,
accepted AOT/residual and strategyHEAD/index/remotepointer staypreserved.

**Resolved: Source52 source-format cache correctness.**
[PR40](https://github.com/mstan/psprecomp/pull/40) is OPEN/unmerged at
`69c51beac6b8a87ae75b50f1790d2e3503579df6` on PR39. Default owned-game and XMB
cache identity now includes source format and refreshes it on create/retired
overwrite. Eight compiled actual-body/converter controls reproduce the old bug
and qualify the correction. MMX four matched80-second runs have identical full
PCM/capture/CPU-policy outputs; pairedCPU0%/-1.17647% is neutral/inconclusive.
XMB build/navigation/five captures/four pulses/serializer verification pass.
Independent/root review, normal sync, SAME-reviewer actual5remote-blob/current-
central/protected-state gate and root reproduction pass; final proof1678B SHA256
`dbd179124d9e49ab46ec592452ed078ba9cf6b54788b7f15e155136dcb5676a9`.
Broader `.16.11`/catalog12/H3/full goal remain active. Three-frame retirement,
direct upload, portable fallback, accepted AOT/residual and current packages stay
unchanged; rejected resource-reuse44 remains unadopted. No speedup, actual MMX
format-switch, general hash-collision or independent GPU/LLE claim.

**Resolved: Source51 ATRAC partial-buffer agreement.** `.17.29` is closed;
no engine defect or patch was needed. Both actual native/original SDK cases pass
128refills/128decodes, ten write-pointer wraps and40892refilled bytes. All524012
PCM bytes, guarded slots, full call rows (except raw guest times), header and
final stream agree; all649ABI masks/guards pass. Independent/root review, normal
sync and SAME-reviewer current-central/unchanged-PR39/protected-workspace gate
pass; root final proof1751B SHA256
`a8fe9341f47aad2f478cc0e96a1360c5d76cb88beed39f23aa3923250424f5f8`.
Actual original entry arrivals and completed SDK calls are retained separately.
Shared native codec, controlled-SDK scope and older tested binary identities stay
explicit; no MMX streaming, EOF/error matrix, active-state, A/V or H5 closure.
Active partial-buffer current-build state continuation remains ready to pursue
after the concrete native pixel-cache fix; unsupported SAS/media bootstrap stays
parked. Current packages/defaults/accepted CPU residual are unchanged.
The independently reviewed existing-caller preparation under retained
`source53-atrac-active-state` is now the current item after Source52's full gates.

**Resolved: Source50 original Controller lifetime.** `.17.28` is closed;
[PR39](https://github.com/mstan/psprecomp/pull/39) is OPEN/unmerged at
`1cf66809299ebdd1d6466963a68a888cd385533c` on PR38. The actual original reload
stall is reproduced and fixed. Real UID275-to301 reload/sampling, unloaded-state
restore, duplicate/different/truncated-image controls and affected original-XMB
navigation pass. Native's full1448-byte report equals its baseline. Independent/
root review, normal sync and SAME-reviewer actual8remote-blob/current-central/
protected-workspace gate pass; root final proof1550B SHA256
`c9b96a3dced71b68582370e80e3994337077d2c1f2818f1af48917cdea7abe2a`.
Exact UID reuse, pending100us overlap, Sony ModuleMgr and active queued-state
restore remain unqualified. Native defaults/current packages and held work are
preserved. Broad H4/H6/full goal remain open; this earns no performance-win credit.

**Resolved: Source49 current private XMB refresh.** `.17.27` is closed. The
canonical XMB ZIP now carries qualified PR38, exact native PE/frozen source,
source/notices and normal window/audio defaults. Supplied-source GUI rebuild,
20,333-member readback and two12-host-second relocated launches with settings/
synthetic-save/external-NAND preservation pass. Independent/root review, normal
sync and SAME-reviewer actual PR38/current-central/artifact/root gate pass.
Previous ZIP is retained in history; MMX is unchanged. Current mappings are in
retained `xmb-pr38-delivery-prepared/current-private-packages.json`; historical
Source43/candidate paths resolve there by hash. Owned rebuild scratch1.484GB is
cleaned with source/PE/evidence retained. This closes a private refresh, not D,
the other HLE areas or final release.

**Parked: Source48 natural-end fixture.** Both native and original controls
reach Stop0/count1 with matching successful-AU metadata, NO_DATA and RGB, but
neither supplies the required actual all-fed/ring-empty branch witness. The
original Stop body executes. This rejects the fixture as natural-end proof;
it establishes no native defect or skip cause. Independent/root review, normal
sync and SAME-reviewer current-central/root gate pass. Apply the focus audit:
stop unsupported media/SAS variants and deliver the qualified XMB fix. Natural
EOF, new-picture validity, drain/final display and H5 remain open; `.17.3` stays
in_progress. Prior bounded Stop agreement remains valid.

**Resolved observation: Source47 bounded MMX pacing baseline.** On the unchanged
qualified QA build, scripted60-78 covers18.001316 guest/18.000691 host seconds;
max interval28.011ms, no interval over50ms. Earlier55-60 retains56.386/72.189ms
hitches. Normal80-second exit, highway capture and complete4797-row recording
pass independent/root review, normal sync and SAME-reviewer actual PR35/current-
central/root gate. This is one baseline under concurrent load, not a speedup,
engine-cause or final owner-pacing claim. `beads-7n7.1.2` remains in_progress.

**Parked: Source46 original SAS/ME foundation adoption.**
`beads-tud.30.17.4` remains unresolved. The distinct low-level Jpcsp ME path,
owned wrapped inputs and private reset/IRQ/KL4E adapters are retained. The actual
wrapper stops at file-seek dispatch in the compiler path; the terminal existing-
interpreter control also leaves ME PC zero, ME halted, readiness zero and the
destination image unchanged. No original SAS command or PCM was observed.
Synthetic KL4E boundary controls pass only their component scope. Apply the
independent focus review: no startup05, JIT/file-seek repair or general bootstrap
chain. Reopen with a demonstrably compatible bounded ME foundation; the required
counterpart gap stays open. The sample-transfer placeholder remains rejected.
Independent/root review, normal sync and SAME-reviewer current-central gate pass;
the owning issue is deferred and the parent/full goal remain active.
Production diagnostic recording is already off by ordinary build selection;
selected QA builds deliberately auto-record. No additional selector is needed.

**Independent human acceptance: remaining MMX checks and a useful spawn recording.**
The refreshed normal-window/audio handoff is prepared closed at
[Play MMX.cmd](<G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source56-private-delivery-refresh/owner-validation/Play MMX.cmd>).
A short highway-spawn recording is sufficient; close normally to seal it. Stage
clear is not required for this recording. No owner recording existed at the
November2 check. Preserve it if the owner begins playing; do not interrupt or
launch another window. Human stage clear/progression-save/fresh reload remain
later work. Reuse prior death/retry and accepted boot/paced/state/package checks.
No speculative service repair or repeated unsupported bootstrap is selected.

**Resolved: Source45 directed native MMX mechanics.** On the unchanged qualified
Source41/43 build, one private functional case passes actual pause/resume,
stationary jump/landing and visible firing/held-fire/release effects. All13
captures, actual input samples and normal90-guest-second exit0 pass independent
and root review. A complete5,396-checkpoint recording is retained but unreplayed.
Its default-root placement was corrected by moving only the completed new
five-file capture unchanged into Source45 evidence; future runs need explicit
recording paths. Normal sync/SAME-reviewer current-game-issue/actual-PR35-source
gate and root reproduction pass (8,130bytes, SHA256
`87d8b117fbb92ae43ce5a927232aea6ce057c587cd5541cdf47cca42f73c2c6b`).
`beads-7n7.1.2` stays in_progress. This does not qualify damage, full charge,
spawn performance, audio/A-V, exhaustive mechanics or stage/progression saves.
No engine code/build change, new observer or repeated matrix was needed.


**Resolved: Source44 native Registry root lifetime.** `beads-tud.30.17.26`
is closed; [PR38](https://github.com/mstan/psprecomp/pull/38) is OPEN/unmerged at
`cd33d78364845aa0a6cbe47c209ad68cc9674321` on PR37. The actual prior failure is
reproduced; 92 compiled body checks/three source mutants, current native/original
14-call full-buffer/argument/ABI/file comparisons and affected XMB persistence
pass. Independent/root review, normal sync, SAME-reviewer actual-two-remote-blob/
current-central gate and root reproduction pass (7,806bytes, SHA256
`eb935812d39fd5c0069a8285f0818aacde2c435bd752045fa24fd5d96b62dfa8`).
Only the existing provider/count-mode read guard changes; no state layout is added.
Source43 current archives stay unchanged. Whole HLE areas/C/D and final release
remain open; this correctness slice earns no performance-win credit.

Keep rejected math/memory candidates and unsupported Camera/Slim investigations deprioritized.
Weighted semaphore overflow remains prepared but unqualified: the required
original blocked weighted waiter observation is unavailable. Do not expand its
bootstrap. Later human MMX progression checks do not block useful HLE work.

**Resolved: Source43 current private delivery refresh.** `beads-tud.30.17.25`
is closed. The same canonical Source40 private ZIP filenames now contain the
qualified Registry-fixed XMB and diagnostic-enabled MMX, with source/notices and
normal-window/audio REC/whole-folder instructions. Both supplied-source rebuilds,
40,672 ZIP-member readbacks, relocated launcher/profile/save-preservation checks
and one strict 4,500-frame packaged replay pass. Independent/root review and
normal-sync/SAME-reviewer actual-remote/current-central/root gate pass
(15,115bytes, SHA256 `6c57535a2b3334f60b066341308cbca7cdd3dd7b10b41bb63ffa5f80d50d08b3`).
Prior ZIPs remain under retained delivery history; extracted builds/profiles and
owner sessions are preserved. Generated rebuild outputs were cleaned with rebuilt
PEs/source retained. See Source43/current-private-packages.json in retained evidence.
Spawn pacing awaits useful owner recordings; no new observer or timing matrix is
queued. Whole HLE areas, later human progression and final release remain open.

**Resolved: native Registry allocated-key persistence.** `beads-tud.30.17.24`
is closed; [PR37](https://github.com/mstan/psprecomp/pull/37) is OPEN/unmerged at
`ba5a31dd0003f84faf8a81e464cba964b533c18d` on PR36. Native and maintained original
31-call writers/10-call fresh readers match actual original returns, full buffers
and terminal files. Complete-image, state-body, rejection and actual native XMB
edit/reopen/cancel/fresh-reload checks pass. Independent/root ENTIRE review and
normal-sync/SAME-reviewer actual-six-remote-blob/current-central/root gate pass
(8,646bytes, SHA256 `0254fbd44ee1c207c13351423b4faa289eb3212fe7fecae82b9c8b913f398bec`).
New categories/block growth, broad errors/timing/durability, actual VSH restoration,
whole H6 and final release remain open. The Source43 refresh above carries this XMB fix.

**Resolved: native Registry category lifetime.** `beads-tud.30.17.23` is closed;
[PR36](https://github.com/mstan/psprecomp/pull/36) is open, unmerged at
`d2417147c863dc5c1ddb02a760638513890a9e4f` on PR35. Shared live aliases,
reference counts and stale-close errors match the retained original floor.
All 56 component controls and actual native XMB edit/reopen/cancel/fresh-process
reload pass. Independent/root and SAME-reviewer actual-remote/current-central
gates pass. This is a bounded correctness fix, not whole Registry/H6 closure;
VSH state restoration and broader allocation/error behavior remain unqualified.

**Resolved owner request:** `beads-tud.30.17.22` is closed at the bounded MMX
record/playback scope. [PR35](https://github.com/mstan/psprecomp/pull/35) is open,
unmerged at `caeff9ec0775e14194c8ad39601a9aab917a5492` on PR34. Automatic boot
capture and two fresh final-build replays pass 4,500 checkpoints each. Actual
held-input save/load and committed rewind create separate exact-build state
segments; fresh replays pass 1,197 and 1,192 checkpoints respectively. Meaningful
identity/parser/input/output-failure and state-baseline admission controls pass.
Independent/root ENTIRE reviews, normal central sync and SAME-reviewer actual
12-blob/current-central/protected-workspace gate all pass. The normal-window/audio
diagnostic playtest is prepared but unopened. This completes the requested feature,
not a whole HLE area, general state timeline, speed or audiovisual qualification.

1. **Continue concrete memory/media HLE implementation and caller acceptance.**
   Source39 closes native existing STRING/BINARY persistence through PR34,
   the two five-minute MMX repetitions and a measured memory-job rejection.
   Source40 closes the reached MPEG Stop caller comparison and private delivery
   refresh; continue the remaining concrete gaps with serial qualification gates.
   Keep tooling minimal and defer unsupported long investigations promptly.
2. **Return the main engineering effort to host-native HLE jobs.** Work through
   the six areas below using actual implementation, built measurements and
   accepted/rejected candidate decisions. Required counterpart work accompanies
   the changed boundary; all-family closure is not a prerequisite for useful
   optimization. Preserve earlier rejected candidates and avoid blind retuning.
3. **Complete remaining media and service contracts.** Natural movie/audio
   tails, drain/end, cancellation/errors, A/V quality, shared codec independence,
   SAS/ME dependencies and reached asynchronous/lifetime gaps remain open.
   Close concrete consumer gaps alongside the HLE work, using existing cases.
4. **Finish consumer acceptance.** MMX has two fresh five-minute active
   repetitions closed through required gates; broader mechanics and later human-assisted
   stage completion/progression-save/fresh reload. Reuse accepted equivalent
   evidence. XMB still has deeper persistence, missing-device/browser/network
   error/cancel behavior and model coverage gaps. These are distinct from the
   already accepted boot/menu checks.
5. **Finish reviewed delivery.** Complete applicable counterpart, portability,
   reproducibility, licensing/source-material and runtime acceptance gates.
   Refresh one current verified package per product and finish the authorized
   review/merge handoff. Current private packages exist; final release is open.

## Next execution

**Phase continuity:** R1 owned XMB, R2 Registry and the R3 usable XMB/MMX
baseline have bounded passes. **R4 is current:** host-native HLE jobs, remaining
consumer contracts and reviewed delivery. Archived strict-first and blanket
optimization-hold instructions are inactive.

**Resolved: Source40 private delivery refresh.**
`beads-tud.30.17.21`: build a coherent private Windows XMB/MMX refresh from
qualified PR34/PR33. Final source is frozen at
`172b1dd6e665142b2e0ecab96530e374b8781e9a`. Reuse Source26/31 packaging and
accepted presentation/current PSP-1000/native-HLE/AOT-with-residual defaults.
Two new private runtime clones preserve all held caches. Root prepares, builds,
tests corresponding source/archives and qualifies serially. Keep prepared/built/
tested/accepted distinct; do not replace current packages or launch owner windows
before the required handoff. Both actual window builds, both staged source
packages, both archive full-content readbacks and both relocated launcher
preservation checks pass. A short current MMX run reaches firing/jumping on the
highway and completes its 110-guest-second stop. Its whole-run timing is not a
full-speed proof; spawn/timing and broader gameplay remain open. XMB's provided
source rebuild passes, as does MMX's. Both verified private archives are current;
the previous ZIPs are retained outside delivery folders and extracted builds,
owner profiles/saves/sessions remain preserved. Independent/root ENTIRE review
passes (27,861bytes, SHA2562084f54889d089175f09ff984120b16397d8acffc8be9c009b0c8c0572cda346).
Normal sync, SAME-reviewer current-central/source-remote and root ENTIRE gate pass
(9,708bytes, SHA25684c49e015e65f1318c031792d04635abc82fe882c9e72af232abe681149b3d88).
`beads-tud.30.17.21` is closed at this finite scope; final release and broader
correctness/performance remain open. Source41 diagnostic playback is also resolved
above; return the main effort to the remaining HLE/service implementation work.

Owner preview acceptance, November 1: existing Source26 XMB and Source31 MMX
look good. A little slowdown during MMX highway spawn remains a performance
observation to reproduce after the refreshed build; no cause or regression is
established. Preserve live owner windows and count this visual check complete.

The reached Stop case under `beads-tud.30.17.3` passes actual result0/count1,
pointer-array and caller-guard agreement. No MPEG repair is selected. Natural
EOF, timing, new-picture validity, drain and final display remain open; the
broader movie issue stays in_progress. Independent review/root ENTIRE pass:
14,307bytes, SHA256 `b7b3c4ece99fbf69b4a53930f010fcc7f5a2a6cadb5e05cfeb81fd426a0efc10`.
Normal sync/SAME-reviewer current-central/root ENTIRE gate7,833bytes, SHA256
`9c5fb2e6dae9d7e38bab88e613757831411524570353896c3315a21840edd6de`.

`beads-tud.30.15.6` is deprioritized, unresolved: the retained Slim query is at
first InterruptMan initialization; Fat/current consumer is at VSH initialization.
Root and helper confirm this in the actual references and existing model docs.
Early Slim48MiB is not a legal matched final-VSH ownership operand for capping
native56MiB. No geometry patch, new harness, repeated tests, full-boot repair or
Slim-default promotion is queued. A matched original Slim VSH ownership boundary
is the one missing operand; current PSP-1000 support is unchanged. This deferral
is not completed implementation or burndown credit.

Root integrates, builds and qualifies serially. Three reused helpers completed
native recording, its replay helper and independent review. The owner permits
up to five helpers, with the current runtime allowing three alongside root;
delegate only bounded useful work and keep setup/instrumentation proportional.

**Source39 is resolved: implementation plus measured decisions.**
[PR34](https://github.com/mstan/psprecomp/pull/34) is OPEN/unmerged at
`172b1dd6e665142b2e0ecab96530e374b8781e9a` on PR33. Native existing STRING/BINARY
persistence and exact declared-byte STRING behavior qualify for the recorded
scope. Current native/original39-call writer+10-call fresh-reader pairs match,
including guarded buffers and every complete file phase. Compiled91STR/29BIN
image checks and actual native XMB edit/reopen/cancel/fresh-reload plus serializer
verification pass. Original lower kernel/filesystem providers remain native;
broad errors/new allocation/state restoration/whole H6 and release remain open.
SAME-reviewer actual remote6blob/current-central gate and root ENTIRE pass:
12,578bytes, SHA256
`b8d926cca262523525324aa96880f2f3df19c5bf4f6028efd7b0a92a55565cf8`.
`beads-tud.30.17.20` is closed. Current owned34 runtime cache holds Source39's
original Registry selection; frozen Source39 native is the XMB baseline.

`beads-tud.30.17.19` is closed: two fresh Source36 MMX processes complete440guest
seconds, with322.7seconds of configured highway movement/jump/fire. Bounded
stability only; broader mechanics, paced speed, human clear/progression save
remain distinct. Synced SAME-reviewer/root ENTIRE gate5,392bytes, SHA256
`4fd5e6eae7e579e21617c08f08c108422857ad43269b4325aa23f9831a3e0c5c`.
`beads-tud.30.16.16` finite memory candidate evaluation is closed REJECTED/not
adopted: exact bounded outputs, CPU pairs+15.286%/-1.981% inside24.458%baseline
spread. Synced SAME-reviewer/root ENTIRE gate6,487bytes, SHA256
`1311bd38f49b1c909456a517e7ef3ff1c67bcf8b0778e7bb570ca0d0402ad7ce`.
Further tuning is deprioritized. Owned27 mutable cache holds that unqualified
candidate; frozen Source36 is still the qualified MMX baseline. The GPU desktop
roundtrip hypothesis was rejected as already implemented, with no no-op build.
Existing owner windows/delivery packages, staged work and strategy branch remain
unchanged. H1-H6 area/catalogue counts are not inflated by these finite closures.

**Source38 Camera is deprioritized, unresolved.** Existing and current failures,
including two released Cross pulses, are retained under `beads-tud.30.15.7`.
No activation callback or causal USB result is established; no engine fix exists.
It follows higher-value implementation and consumer/delivery work. No more
wait/pulse experiments, new trace wrappers or speculative USB patches are queued.

**Source37 is resolved: bounded buffered ATRAC3 completion agreement.**
`beads-tud.30.17.18` is closed: 943 successful decodes, 965,037 samples and all
3,860,148 PCM bytes agree through final trim and actual release. Separately
controlled post-end returns 0x80630024/zero samples with unchanged 4KB buffer.
No engine fix was needed. SAME-reviewer synced central gate/root ENTIRE pass:
9,929 bytes, SHA256
`56dab26a9d7a72f453e704f0bcba3d20d7e821428c55813d88d226404b65af20`.
Broader H5, independent codec, quality, A/V and device-drain gaps remain open.
See [ATRAC results](docs/PSPLLR_SERVICE_SELECTION_RESULTS.md).

**Source36 is resolved: qualified for explicit MMX Windows x64 builds.**
[PR33](https://github.com/mstan/psprecomp/pull/33) is open/unmerged at
`62bc2f22c1a3009572b8a535839922060f7369a6`. All 68,550 original statements
remain intact; focused controls, actual built caller/output agreement and
same-host ABBA pass for the bounded package. CPU pairs -3.448%/-5.876%; wall
mixed/neutral, with no universal speedup claim. SAME-reviewer remote/current-
central gate and root entire reproduction pass: 12,490 bytes, SHA256
`b03a707248423b3b29f3156d0b8588320f8659fc2b5a005d42369ad37b1036da`.
Generic selection remains explicit/off for unqualified consumers; H2 remains
unfinished and current delivery packages are unchanged. The mutable owned27 runtime cache now contains the unqualified Source39
whole-memory candidate; frozen Source36 remains the matched baseline. See
[scalar-job results](docs/PSPLLR_SCALAR_JOBS_RESULTS.md).

**Source35 is resolved: rejected/not adopted.** Four production runs are
correct but mixed/inconclusive (+7.809%/-5.299% paired CPU, mean +0.867% inside
12.581% baseline spread). The separate witness proves 714,115 admissions with
profiling disabled and matching CPU/register/PCM outputs. At rejection, all 53 accepted
Source28 inputs were restored; Source36 later changed two selected inputs. The
Source35 diagnostic cache remains unadopted.
Independent review, root reproduction, normal publication sync and SAME-reviewer
current-central gate pass; root reproduced the entire final 11,960-byte receipt,
SHA256 `876efaed418ff2fb8ea600ad6c4c84f2f17558a4d4396d73e666632e70fc4766`.
See [math results](docs/PSPLLR_MATH_JOB_COST_RESULTS.md). H1/catalog10 remains Open.
After two unsuccessful math approaches, leave Source29/35 unadopted and pursue
H2; no more math retuning or profiling. Current packages/CPU residual are unchanged.

**Completed finite slice:** Source34 / `beads-tud.30.17.17` is closed. Final native
and original input reports agree on six phases, and corrected original XMB
binding/navigation passes. Missing-image/wrong-selection controls pass.
[PR32](https://github.com/mstan/psprecomp/pull/32) remains open/unmerged at
`69658f0d4062d6282a50955a7e0bf95f8016a847`. SAME-reviewer remote/current-central
gates pass; root reproduced the entire final 6,969-byte receipt, SHA256
`d2646546b9f274c026c703b424585f41dc1f289273a4cf39cb595481f6927cb7`.
Native stays default. Neutral axes only; analog movement, hardware timing,
queued-state restoration, unload/UID reuse and full-family qualification remain
open. See [controller results](docs/PSPLLR_CONTROLLER_COUNTERPART_RESULTS.md).
Existing native packages and owner visual acceptance are unchanged.

## Accepted baseline - reuse it

| Outcome | Established scope |
|---|---|
| Owned genuine XMB and MMX windows | Owner boot/menu visual checks are complete. PSPLLR owns entry, execution policy and presentation over attributed adopted implementations. |
| Usable paced MMX | Reliable New Game/difficulty/highway entry, movement/fire, combat, scripted death/retry and bounded stability. Normal-affinity samples are near full guest speed / 60 FPS; this is not whole-game or universal performance acceptance. |
| CPU policy | Accepted MMX route: 68,550 sites, 99.839769% AOT / 0.160231% explicit interpreted residual. JIT/IR disabled. Keep `aot-with-residual`; no VRAM/runtime-page coverage chase. |
| Media and current-build states | Native movie is the normal selection; an original MPEG/PSMF selection is maintained. Bounded movie state replay and native active-gameplay warm/fresh-process state continuation pass. Broader tails/A-V/rewind/rollback remain open. |
| Persistent files | Owned Registry integer/Slideshow Speed persistence and MMX System Data fresh-process reload pass. System Data is not a progression-slot save. Native saves/settings remain protected. |
| Original frontend evidence | Registry consumer and buffered ATRAC gameplay/caller agreement exist with declared native lower providers. Shared codec agreement is not independent codec qualification or a full-family pass. |
| Private packages | Current XMB and refreshed MMX packages include verified source/build and notice material for their stated scope. Existing reviews are open/unmerged; no new release approval is implied. |

Use [owned XMB](docs/PSPLLR_OWNED_XMB_RESULTS.md),
[Registry](docs/PSPLLR_OWNED_REGISTRY_RESULTS.md),
[movie/state](docs/PSPLLR_MMX_MOVIE_R3_RESULTS.md),
[ATRAC/current service evidence](docs/PSPLLR_SERVICE_SELECTION_RESULTS.md), and
the [delivery checklist](docs/reference-results/NATIVE-DELIVERY-GATES-20261022.json)
for exact limits and identities. The archived chronology retains later Source24-34
receipts and dispositions; Beads carries their owning issues.

## Proposed host-native HLE burndown

These are work areas with concrete exit conditions, not nine serial all-family
research gates. Prioritize H1-H6 by demonstrated runtime cost and
expected contribution to XMB/MMX acceptance. Consumer fixes and maintained
counterparts accompany the affected package. The final consumer/delivery rows
collect the remaining product gates.

| Package / original catalogue IDs | Work to finish | Evidence needed to close the scoped work |
|---|---|---|
| **H1 Whole mathematical jobs** - 10 | Replace a material matrix/transform/skinning or related job with a host-friendly kernel, across internal boundaries where useful. | Actual caller/memory/numerical agreement and built per-consumer measurements. Source29's rejected math package stays rejected; use a genuinely different justified job/approach. |
| **H2 CPU dispatch and memory jobs** - 6-9 | Reduce material run-loop, lookup, handoff or ordinary-RAM/code-tracking work while preserving invalidation, aliases, interrupts and mutable code. | A useful accepted implementation or an evidence-backed candidate rejection; preserve the accepted residual and portable path. No coverage percentage target. |
| **H3 Graphics and transfers** - 3, 5, 11-14, 20 | Batch meaningful GE work; reuse decoded commands/resources/results; consolidate conversions/copies and redundant production work. | Real output plus ownership/visibility, generation/state identity, feedback, fences/callbacks and lifetime checks; matched runtime costs. Keep failed geometry/readback packages unadopted. |
| **H4 Events, synchronization and objects** - 15, 19, 22 | Replace unobservable polling/ticks with meaningful events; finish reached waits/wakeups/timeouts/cancel, callbacks, allocation and destruction. | Caller-visible results, ordering, ownership and relevant guest time; one authoritative scheduler/UID/memory domain and an actual consumer. |
| **H5 Audio and movie jobs** - 16, 21 | Consolidate decode/mix/resample/submission where material and finish reached stream/buffer lifecycle defects. | Samples/progression, buffer ownership, underflow, natural tail/end/drain, cancel/errors and A/V as applicable; maintained original processing with explicit lower dependencies. |
| **H6 Host I/O and system services** - 17, 23, 24 | Buffer/batch reached file/media jobs; finish required Registry, controller, RTC/Power, model/identity and module contracts. | Bytes/offsets/EOF, errors, completion/cancel, persistence and actual consumer behavior. Genuine supported profiles; no fabricated success or identity. Source34 is one slice here. |
| **C Consumer acceptance** - 4, 28-32 | Finish the remaining XMB features/errors/persistence and MMX active runtime, mechanics, audio/A-V, input and progression-save checks. Qualify a coherent later-model default while retaining PSP-1000 support before changing defaults. | Named passed/failed/unverified observations on built consumers; normal runtime/cadence and applicable current-build save/load. Human stage/progress validation happens later. |
| **D Reviewed delivery** - 18, 33-37 | Keep production diagnostics bounded/off by default; selected diagnostic playtest builds record automatically. Finish reliable existing controls, explicit donor adoption, portable builds, licensed source/notices and one current package per product. | Reproducible actual source/binary/settings identities, applicable counterpart and consumer gates, same-reviewer remote readback, and the owner's authorized release/merge handoff. |

### How a work area actually burns down

- Pick a concrete remaining job and its supported consumer scope, using existing
  evidence. Build/evaluate it once the implementation and existing checks can
  answer the decision. Missing attribution warrants the smallest useful check.
- Record **prepared, built, tested, adopted or rejected** separately. A candidate
  ends in an implementation qualified for adoption, or an evidence-backed
  rejection with its remaining gap. A build, new tool or deferral is not completion.
- Adoption requires contract agreement and matched built runtime acceptance.
  Per game, neutral or positive is acceptable; a reproducible regression in one
  game cannot be offset by another game's gain. Variation is inconclusive.
- A rejected candidate closes that experiment, not its whole area. Close the
  area only when its scoped opportunities have real dispositions and required
  acceptance gaps are resolved. Report those decisions and remaining areas in
  the existing records; do not create another catalogue or receipt pipeline.
- After two unsuccessful improvement experiments, reassess the approach before
  more tuning. Reuse/adopt a complete useful implementation where it simplifies
  delivery. Keep tooling design under ten minutes, then simplify and measure.

## Remaining consumer and counterpart obligations

Owner clarification, November 1: prove stand-up correctness first; broader
enhancements/mods and eventual recomp-net follow afterward. November2 release
rule: future game packages enable widescreen by default, preferring adaptive
Fit to screen where supported. Verify fresh packaged settings and actual gameplay;
preserve explicit saved aspect/mod choices when updating. For later MMX
gameplay checks, use cheats such as teleporting, invulnerability or one-shot kills
to reach and exercise mechanics efficiently, then prepare a human handoff where
needed. Do not directly set the success flags of the behavior being validated.

- **XMB:** deeper settings/types and persistence; Camera's correct absent-device
  behavior; browser/manual/radio/RSS launch/error/cancel outcomes; network error
  and cancellation paths; coherent PSP model behavior. Retired online services
  and physical-device tests are not implied requirements.
- **MMX:** the two fresh five-minute active-runtime checks are complete;
  broader mechanics/audio/A-V acceptance remains. Scripted death is sufficient for
  automated stage-entry/runtime testing. A human later completes the stage and
  validates actual progression-slot save plus fresh-process reload. That human
  work does not block eligible independent HLE optimization.
- **Reference processing:** maintain required build-selected counterparts for
  the supported loader/ABI, memory/objects, scheduling, files/Registry, GE/display,
  controller, audio/SAS/ME, ATRAC/codecs, movie and system-provider boundaries.
  Existing original frontends do not qualify shared native codecs or a whole
  kernel. Missing SAS/ME exports, shared-codec independence, tails and active
  queued-state behavior remain named gaps, not a universal full-boot prerequisite.
- **States and saves:** current-build save/load must work in supported paths;
  extend checks when a changed queue/device/codec boundary requires them.
  Old save-state compatibility/migration is never required. Preserve native
  in-game saves and safely reject unsupported/invalid selections and states.

The [bounded qualification map](docs/PSPLLR_BOUNDED_QUALIFICATION.md) and its
October29 inventory retain family definitions and older evidence, not current
ordering/status. Use the current results, checklist and Beads for later passes.
No all-subsystems-LLE executable, instruction-history match or live switching
is required; external evidence alone does not fulfill the maintained counterpart.

## Architecture and execution rules

- PSPLLR-owned native AOT plus native HLE is the normal path. Borrow substantial
  licensed implementations; keep one authoritative memory/kernel/UID/scheduler
  domain. AOT CPU coverage is not HLE replacement or architectural completion.
- Follow XboxLLR's scaffold/reference/adoption method. HLE may replace many LLE
  operations/subsystems with one host-friendly job; preserve externally visible
  effects, not internal loops, data structures or unobservable timing.
- Select native/original counterparts at build time and report the fixed choice.
  No silent native fallback, fake readiness/completion or device/identity success.
  Keep reference independence and supported approximations explicit.
- The owner now permits up to five implementation/validation helpers for
  independent bounded work when resources fit. This runtime currently supports
  three concurrent helpers plus root. Keep integration, measurement and disposition serial; independently
  inspect/reproduce claims and meaningful rejection controls.
  After each coherent slice, complete PR-or-Beads publication and the same
  reviewer's exact remote/current-central gate with root reproduction before advancing.
- Reuse accepted owner visuals, CPU coverage and unaffected tests. Expand checks
  for a demonstrated risk or changed boundary. No repeated routine visible handoffs.
- Reserve measured test capacity and keep unattended runs hidden/muted. While
  capacity is unavailable, prepare useful independent work and exact ready jobs;
  prepared is not measured. Keep qualification/disposition serial.
- No unsolicited visible launches, desktop control, hardware probes, merges or
  strategy-branch pushes. Honor any subsequent owner stop/check-in immediately.
- Preserve all staged/unstaged work, held cache/candidate52, GoW, owner sessions,
  builds, settings and native saves. Use isolated owned worktrees, bounded storage
  and scoped cleanup. Do not stage/reset the shared strategy worktree.

## Burndown chart and full catalog ledger

The package mapping above retains all **37 original opportunities** exactly as
scope references. The original detailed list is preserved in the
[inactive plan archive](PLAN-HISTORY-THROUGH-20261101.md#burndown-chart-and-full-catalog-ledger)
and [original handoff](docs/handoffs/NATIVE-HLE-BURNDOWN-20261027.md#full-opportunity-list).
Their old ordering/status text does not override this plan.

- **Historical bounded completion:** 1, texture-color correction for GoW; it is
  not selected in MMX D3D11 and does not close the renderer.
- **Parked and unfinished:** 2, 25-27, all GoW renderer/progression/saves/media work.
  Preserve it; no GoW restart is queued.
- **Current work areas:** H1-H6, C and D account for all remaining original IDs.
  Legacy broad-row counts remain 1 historical / 20 partial / 12 open / 4 parked.
  They are not an effort percentage or a count of proven speedups.

Strict cold-boot/device/cache research stays separate under `beads-fv2s` and its
existing owners. Reopen only for a named required consumer observation that
available qualified/adopted references cannot provide. The held P10/cache work
and unresolved hardware/reset assumptions remain preserved and unqualified.

## Records and history

November 5: the bounded external debug-symbol pilot is recorded in
[the baremetal tooling notes](tools/baremetal/README.md#external-debug-symbol-corpus)
and `beads-tud.31`. It adds qualified offline function-symbol input and identifies
a guarded donor branch-likely metadata defect. It changes no product runtime,
delivery acceptance counts or consumer/counterpart queue.

The same research continuation corrects the owned adapter's VFPU likely metadata
with 24,576 executed checks (6,144 old-result failures, zero corrected failures)
while retaining native rejection. Symbol-independent R_MIPS_32 evidence adds
644 confirmed entry targets beyond direct links/module entry across the two
samples; 1,118 interior targets stay block evidence and 28 targets stay unverified.
`beads-tud.33` owns that finite discovery qualification; `beads-tud.32` retains
the native-admission/cycle obligation. Details and evidence are in the same
tooling notes. No player rebuild, product gate or performance win is claimed.

The [pre-refactor plan](PLAN-HISTORY-THROUGH-20261101.md) retains every prior line,
receipt identity, rejected experiment, protected path and superseded decision.
Its original bytes are preserved after an archive banner; original SHA256:
`b87f79854d22475bd8196e478bf73fb6ca5d8a8c803f78188c581339317df392`.

[Reference admission](docs/JPCSP_ORACLE.md),
[donor assessment](docs/NATIVE_CONTRACT_REASSESSMENT_20261022.md),
[donor inventory](docs/DONOR_INVENTORY.md) and the result documents are evidence,
not competing execution queues. Keep new progress concise in the appropriate
results/Beads records; PLAN changes only for a changed outcome, disposition or next item.
