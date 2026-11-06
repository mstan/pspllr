# PSP debug-symbol PR: deferred consumer regression

Step 2 tracking: `beads-tud.36`, status **deferred / owner hold**. PR preparation
is `beads-tud.35`; the original bounded research/delivery is `beads-tud.34`.
Review: [PR #1](https://github.com/mstan/pspllr/pull/1) and
[PR #2](https://github.com/mstan/pspllr/pull/2) are now merged on `main`.
Their [integration record](../reference-results/PSP-PR-INTEGRATION-20261105.json)
is tracked by `beads-tud.37`.

Owner instruction, November 5, 2026: prepare the PR now (step 1). **Hold step 2
(existing-consumer regression) and step 3 (further discovery/game coverage) until
the owner explicitly resumes them.** Preparing this checklist does not authorize
builds, regeneration, game launches, captures or benchmarks. The owner later
explicitly requested merging the PRs if justified by existing evidence and
allowed them to leave draft status. That subsequent instruction authorized the
source integration described below; the hold on new step-2/step-3 execution
remains in place.

The implementation/release evidence is in
[the corpus result](../reference-results/PSP-DEBUG-SYMBOL-BURNDOWN-20261105.json)
and [toolkit delivery](../releases/toolkit-0.2.1-delivery.json). The completed
survey and focused tests do not establish existing-game regression acceptance.
The review was initially stacked on launcher/UI PR #1 because it uses that
branch's toolkit entry point. Its preparation base was
`f45bf1dee3a8cac012ad9063002a93ebe58c66b6`. The owner-approved integration merged
#1 as `417ae9d`, retargeted #2 with a byte-identical patch, then merged #2 as
`6815bea`. Both merge trees match their reviewed heads. The parent implementation
matches the shipped 0.2.0 source; the child implementation matches the qualified
0.2.1 toolkit source. Existing recorded tests, qualified consumer/source
identities and prior owner acceptance support this bounded merge decision.
No fresh regeneration, build, game test or benchmark was run; additional
consumer qualification is still deferred, not recorded as passed.

## Step 2: perform only after the owner resumes validation

1. Freeze the current engine base, this PR head, compatible parent/other PR
   heads and the qualified MHX and PSP Menu/XMB consumer heads. Record compiler,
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
   unsupported operation. Exercise affected paths and the parent PR's applicable
   contracts; a passing bundle does not settle separate feature/default findings.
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
   remaining limits. The current owner approval covers the reviewed source
   integration only. Any new fixes or changed consumer outputs still need their
   applicable acceptance and owner review; this merge does not pre-approve them.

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
