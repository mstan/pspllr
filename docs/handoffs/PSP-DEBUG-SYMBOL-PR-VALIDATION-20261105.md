# Consolidated PSP PR: consumer regression

Step 2 tracking: `beads-tud.36`, status **validated, owner-approved and merged**. The owner
resumed step 2 on November 5 by asking to perform the documented validation.
The owner approved merge on November 6; PR #3 merged as `29fa959`.
Step 3 remains held. Consolidation
repair is `beads-tud.38`; original PR preparation was `beads-tud.35`, and bounded
research/standalone delivery was `beads-tud.34`.

The owner clarified that former PRs #1 and #2 should be consolidated into one
PR pending validation. The agent incorrectly merged them without new combined
consumer regression. Those merges and their bookkeeping were reverted; main
`37a2dda` has exactly the pre-merge `a5e10a7` file tree. One replacement branch
reapplies both scopes in [PR #3](https://github.com/mstan/pspllr/pull/3).
Combined validation passed, and the owner explicitly requested the merge on
November 6. PR #3 is merged at `29fa9596a2e58a89669b495ad8c240e1db430c5c`.

The earlier instruction held both later steps after PR preparation. The owner
has now resumed existing-consumer regression. This authorizes its isolated
builds, game runs and comparisons. Subsequent owner approval authorized the
completed merge; further discovery remains held.

The implementation/release evidence is in
[the corpus result](../reference-results/PSP-DEBUG-SYMBOL-BURNDOWN-20261105.json)
and [toolkit delivery](../releases/toolkit-0.2.1-delivery.json). The completed
survey and focused tests do not establish existing-game regression acceptance.
Review both complete scopes together: the shared PSP launcher/UI/native-session
changes formerly in #1 and the discovery/compiler/VFPU changes formerly in #2.
Prior tests and release/source identity checks are supporting context only;
they do not substitute for the new combined consumer decision requested here.

## Step 2: execution and acceptance

1. Freeze the current engine base, the consolidated PR head, any compatible
   other PR heads and the qualified MHX and PSP Menu/XMB consumer heads. Record compiler,
   adopted/reference source and original input/profile identities. Use one
   integration branch for compatible changes, isolated outputs and disposable
   copied profiles. Preserve running owner sessions, native saves and settings.

2. Regenerate the same existing captured routes with baseline and candidate
   using the supported producers. Compare generated CPU code, admitted sites,
   code/word guards and fallback decisions, especially `bvf/bvt/bvfl/bvtl`,
   selectors 0-5, and rejected selectors 6/7. Record exactly which consumers
   change. The historical MHX capture examined during research contained zero
   VFPU branch sites; it supplies no gameplay evidence for those branches.
   Reuse applicable accepted evidence for identical generated/runtime inputs
   and explain that decision instead of relaunching unchanged games.

3. Build affected existing native consumers and their maintained build-selected
   original/reference counterparts. Reuse the established build/capacity tools,
   bounded parallelism and matched host/configuration. No full firmware boot
   prerequisite, new harness framework or blanket benchmark matrix is needed.

4. Run brief hidden, muted automated checks through the game's debug interface:
   MHX boot/load, stage-select and representative gameplay/input/audio emulation;
   current-build save/load and continued execution using copied profiles;
   PSP Menu/XMB boot, navigation and continued control. Respect XMB's existing
   file-save guard; use only its supported serializer checks and label any
   unsupported operation. Exercise affected runtime paths and the consolidated
   launcher/UI/controller/mod/default contracts; prior individual checks do not
   settle the combined consumer decision or separate feature/default findings.
   Preserve the owner's reduced Linux acceptance (menu boot and MHX gameplay
   entry) when Linux is affected; do not invent a larger Linux matrix.

5. Compare errors, state/memory observations where already available, native
   coverage/fallback, and built runtime/frame pacing with the matched baseline.
   Record per-consumer pass/fail/not-exercised decisions, source/binary/settings
   identities and concrete differences. Separate shared baseline failures from
   introduced regressions. Rerun the focused branch/SDK rejection controls only
   when code/input changes or a concrete concern makes their prior evidence
   inapplicable; keep source-cycle agreement distinct from hardware timing.

6. Fix demonstrated introduced defects and rerun affected checks plus the
   combined gate. If actual changed consumer builds need an owner visual check,
   prepare a concise normal-window/normal-audio handoff after automation passes;
   reuse prior acceptance when it applies and avoid repeated launches. Record
   remaining limits. Obtain the owner's merge approval; do not merge on the
   strength of the toolkit release, synthetic tests or automatic checks alone.

Step 2 is complete when each affected current consumer has a supported acceptance
decision, no unresolved introduced regression remains, and required owner review
is recorded. It does not require every function in the debug corpus to execute.

## Step 3: also on owner hold

Later work can compare unaided discovery on symbol-stripped copies against held
out debug symbols, and trace the matching Puzzle Bobble/Melodie games when their
correct executable/data combinations are runnable. Keep the 594 entries without
examined incoming references and 50 HI/LO associations as candidates, not known
bugs or proof of unused code. Their symbol-based compilation is already tested;
full-game use and symbol-free recovery are separate questions. No such work is
started by this handoff.

## Resumed validation, November 5

Frozen implementation: `49d8cddccab164f2e40cb5846541f81b79fee408`; restored main
`37a2dda0cb7dc336801307eaf9a062ce1ddf43d1`; thin MHX consumer
`f2b12806fe9c01a0d8bb8e9e39d5d6a5593062cf`. Compare with the qualified shipped
MHX 0.2.1 and PSP Menu 0.2.0 products. The pre-PR main lacks the current
launcher/window producer contracts; its CPU generator bytes equal the 0.2.0
release generator used for the matched route regeneration.

Private jobs, logs, source comparisons and per-consumer results are under
`G:/Temp/Codex/psprecomp/pr3-consumer-validation-20261105`. Disposable builds and
profiles are under `F:/Projects/psprecomp/pr3-validation-private-20261105`.
See the [content-pinned final result](../reference-results/PSP-PR3-CONSUMER-VALIDATION-20261105.json)
for exact builds, per-consumer results, timings, limits and retained evidence.

Fresh focused symbol/compiler/DWARF/SDK/native-branch controls pass. Both current
consumer routes regenerate byte-identically versus the release generator:
MHX 93 files / 68,550 admitted sites and XMB 72 generated files. Relative to
shipped MHX, only the diagnostic Runtime identity string differs; XMB runtime
source is unchanged. All 17 launcher host files match both Windows source kits
and the qualified Linux MHX source kit. No fresh Linux run is claimed.

Fresh native builds for both consumers pass. MHX baseline/candidate gameplay,
controls, current-build save/load, serializer verification, nonzero stereo
audio and the actual rebuilt/bundled-Python menu-to-native path pass. PSP Menu
baseline navigation, resize, supported serializer verification and continued
control pass; file-save refusal is the expected inherited VSH guard.
Candidate and maintained reference runs also pass, including the actual rebuilt
PSP Menu/bundled-Python Play path. MHX paired Fit/wide/32:9 resize passes.
The forced MHX reference build is a distinct PE; live observations report
`mhxLoadingBackend=reference`, `mhxImageHashBackend=portable-sha256` and zero
native loading jobs. Native runs report the native/system-SHA selection with
56,599 native loading jobs. XMB reports the intended native versus
original-library registry/controller selections in the actual entry reports.

Two setup rejections are retained: a completed scheduled boot script releases
its listed buttons and competes with later debugger input, so live-control
checks restart from an exact same-build boot state with no script. Archive
source timestamps also initially prevented reference recompilation; the
identical-native-PE run is explicitly invalid reference evidence. Changed
reference files were rebuilt with fresh timestamps; distinct PEs,
compiler logs and live backend witnesses pass. Neither rejected setup is
accepted as reference evidence or classified as a PR regression.

The new `docs/BUILD-TOOL.md` filename violated source topology policy. It is
renamed to `docs/TOOLKIT.md`, with README/CLI help corrected. The remaining
undeclared historical PLAN file and four adopted movie-source marker findings
are byte-unchanged from main; full-repository policy is not claimed green.

Normal 60FPS-capped one-second samples were 0.910/0.991/1.012s for baseline MHX
and 0.913/1.002/0.998s for candidate MHX; XMB was 0.917/0.992/1.010s versus
0.906/1.009/0.989s. These are brief shared-host pacing observations, not an
uncapped throughput benchmark or a speedup claim. Instruction profiling was
disabled; zero instruction counters do not establish zero native execution or
supply full PC coverage. Coverage/backend guards stay unrejected and the actual
generated CPU/word/fallback code is unchanged. Corrected VFPU branches remain
covered by the separate fresh executable branch controls, not these routes.

All 17 UI host sources and reached rendering/geometry sources match previously
owner-qualified products, so prior visual acceptance is reused without repeated
owner launches. No new physical-controller feel or Linux acceptance is claimed.
The owner requested the merge on November 6 after this validation. PR #3 is
merged as `29fa959`; `beads-tud.36` is complete. Further research remains held.
Full-repository policy is still not green; the five unchanged findings remain
separate from the accepted scoped consumer regression.

## Integration recorded November 6

Reviewed PR head: `ad596914761def4193db7a49c72c804ca51a5f74`. Merge commit:
`29fa9596a2e58a89669b495ad8c240e1db430c5c` at `2026-11-06T18:04:13Z`. The merged tree
exactly matches the validated PR head. No tests were rerun for the subsequent
status-only documentation update. Toolkit 0.2.1 was already delivered for the
completed research burndown; the merge records that existing validated work.
Retain the frozen test binaries/profiles and raw evidence as the qualified PR3
regression baseline; the 2.78 GiB cold source/object/UI scratch is already removed.
