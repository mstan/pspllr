# Consolidated PSP PR: deferred consumer regression

Step 2 tracking: `beads-tud.36`, status **deferred / owner hold**. Consolidation
repair is `beads-tud.38`; original PR preparation was `beads-tud.35`, and bounded
research/standalone delivery was `beads-tud.34`.

The owner clarified that former PRs #1 and #2 should be consolidated into one
PR pending validation. The agent incorrectly merged them without new combined
consumer regression. Those merges and their bookkeeping were reverted; main
`37a2dda` has exactly the pre-merge `a5e10a7` file tree. One replacement branch
reapplies both scopes in [PR #3](https://github.com/mstan/pspllr/pull/3).
**Do not merge the replacement PR until combined
validation and the required owner approval are complete.**

Owner instruction, November 5, 2026: prepare the PR now (step 1). **Hold step 2
(existing-consumer regression) and step 3 (further discovery/game coverage) until
the owner explicitly resumes them.** Preparing this checklist does not authorize
builds, regeneration, game launches, captures, benchmarks or merge.

The implementation/release evidence is in
[the corpus result](../reference-results/PSP-DEBUG-SYMBOL-BURNDOWN-20261105.json)
and [toolkit delivery](../releases/toolkit-0.2.1-delivery.json). The completed
survey and focused tests do not establish existing-game regression acceptance.
Review both complete scopes together: the shared PSP launcher/UI/native-session
changes formerly in #1 and the discovery/compiler/VFPU changes formerly in #2.
Prior tests and release/source identity checks are supporting context only;
they do not substitute for the new combined consumer decision requested here.

## Step 2: perform only after the owner resumes validation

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
