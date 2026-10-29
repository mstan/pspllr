# Maverick Hunter X: native pilot checkpoint

October28,2026; `beads-7n7.1` / `beads-7n7.1.1`.
[PLAN](../PLAN.md) owns execution. The original committed stop and
[new-session handoff](handoffs/MMX-NATIVE-HANDOFF-20261028.md) are preserved below.
[Structured receipt](reference-results/MMX-NATIVE-BRINGUP-20261028.json).

**Latest accepted CPU checkpoint:** the68,550-site candidate reaches the same
startup/New Game/highway inputs in `route-pspllr-capture-07` at99.839769% native
CPU execution (1,257,780,310 /1,259,798,896), with0.160231% interpreted and JIT
disabled. The owner accepts above99.5% here; CPU coverage work stops. This is
still the adopted donor runtime, not standalone ownership, performance or final
LLE qualification. [Policy and evidence](PSPLLR_RUNTIME_OWNERSHIP_RESULTS.md)
retain exact scope and the new serial validator/PR workflow in PLAN.

The resumed session validates the 68,265-site candidate on the unchanged stage
input in fresh `route-native-03`: **98.40650% native CPU instructions**
(1,239,723,990 / 1,259,798,893), zero native code misses, no dropped records and
all fourteen scheduled images. Thirteen images match batch01 exactly; the Save
completed screen differs only in its real timestamp. The privately reserved,
muted run exits normally. This is functional CPU-coverage evidence, not a
performance comparison or final LLE agreement.

`aot-desktop-02` builds. `owner-preview-02` was initially prepared/file-checked,
then opened at the owner's explicit request, windowed with normal audio. The
owner reported "This performs really well" and permitted New Game validation.
Its inherited "PSP XMB" caption and donor application presentation were wrong
for the intended product. The executable is a modified PPSSPP frontend/core
with static AOT dispatch, inherited kernel/HLE and D3D11, not the standalone
runtime. Future ownership/presentation is PSPLLR; substantial licensed reuse is
permitted. [PLAN](../PLAN.md#next-execution) adds explicit CPU policy, coherent native-HLE
opt-out and runnable LLE-floor gates, and prioritizes the full optimization
ledger over further gameplay exploration. No further visible launch is implied.
Preview01/02 saves and individual observations are preserved. Qualitative praise
does not qualify measured performance, audio/A-V or remaining mechanics.

A separate unprofiled `route-native-05` reaches 120 guest seconds. Reviewed
images show jumping, charging effects, further scrolling, a death and resumed
play, the real pause menu, then gameplay after return. Its mixed PCM capture is
121.024 seconds, stereo PCM16 at44.1kHz, with8,666,589 nonzero samples and21,967
full-scale samples. This establishes captured signal, not audible quality,
underrun freedom or A/V synchronization. That route alone does not establish
enemy defeat or natural stage completion; later combat evidence is below.

The earlier audio attempt `route-native-04` fails before gameplay because the
debugger's integer guest-time report is two microseconds short of its announced
deadline. Retain that failure. The updated runner requests the remaining time
at most four times, requires the actual reported target and rejects any other
CPU stop reason. Eighteen root-reproduced host methods cover input inspection,
retained-build/AOT integrity, bounded long routes, complete PCM,
deadline/exception rejection and prepared-build identity. Independent review
also fixes the old70-second observer ceiling: waits now use the remaining
declared wall budget, retaining process-exit detection.
[Resumed evidence](reference-results/MMX-NATIVE-EXPANSION-20261028.json) pins the
new raw artifacts. Two fresh five-minute active routes, broader combat/progression,
native progress-save/fresh-process reload, audible/A-V QA, interactive performance
and deferred LLE qualification remain open.

The runner's opt-in `--debug-input` replays button edges through the existing
debugger and omits the competing headless `--press` input. Overlapping holds,
release, invalid masks/times and microsecond collisions have host coverage.
After initial rejected capacity requests, route07 completes its80guest-second
startup/grounded-fire check with91 recorded input changes and no competing
headless script. Route08 then holds X grounded facing a visible enemy: hits at
76.5/78s lead to an explosion at80.25/80.5s and sustained enemy absence through88s
without scrolling it away. **One enemy defeat is now observed.** Route09 repeats
the prefix and crosses the first road break: X leaves the edge at83s, is airborne
over the gap, lands on the far side by84.5s and continues. Native code/HLE,
cheats and guest result flags are unchanged. This qualifies those observed
mechanics, not opening completion or whole-game acceptance. The earlier long
job06 remains unlaunched; preserve all rejected capacity receipts.

Capcom's [original manual, printed15 and17](https://manuals.plus/m/33b07c673ddb1776ba8b3f81de37be2cf4518d133eb38801d78d2a33404062f7.pdf)
requires opening-stage completion before saving game progress. System auto-save
is separate, and a later in-stage save reloads at Stage Select. Current private
fixtures contain `SYSTEM DATA`, not an observed progress-slot save. Complete
the opening naturally before claiming that save/reload check; keep ordinary
combat/progression separate from automation or engine failures.

The rest of this document records the original stopping checkpoint.

The supplied ISO is470,515,712bytes, identifies itself as ULUS10068 v1.01, and
has SHA256 `da9d4b1a4af58a8e7b4fab325dcc95c44df7e2124f9b1edbf4284491bc69db27`.
Its PARAM.SFO requests firmware2.50. Inspection reads it in place, checks ISO
directory/SFO bounds and retains only private boot metadata; it does not copy
the whole disc into the repository. The older thin game's invalid CSO remains
untouched and is not the active native route's input.

The pilot reuses the pinned accelerated foundation, its existing native HLE and
single CPU/memory/kernel/scheduler domain, and the existing Allegrex compiler.
The game selection now batches captured reached code across loaded modules,
including branch delay words, with the existing instruction/data guards and
interpreter fallback. No new third-party donor is adopted. The combined private
experiment retains GPL-3.0-only terms and original component notices; public
release/source packaging remains unfinished. Strict firmware targets are unchanged.

The headless foundation deliberately skipped its utility font atlas. The game
overlay enables that atlas so startup/save prompts can actually be read in
captures. It preserves the real utility operations: Circle dismisses the first
autosave notice, two Cross confirmations create system data, then Circle returns
from Save completed. The native stage route additionally presses Up before
confirming New Game. Save data belongs only to fresh private test profiles.

| Executed scope | Native / total guest instructions | Native fraction |
|---|---:|---:|
| First batch: startup, title/menu and empty-load dialog (`route-native-01`) |434,177,268 /437,414,840|99.25984%|
| Same batch: expanded startup, difficulty and highway route (`route-native-02`) |772,296,351 /1,259,798,890|61.30315%|

The first batch contains30,300 compiled sites in996 groups. The second route
exposes more code, so the percentages must not be presented as equal workloads
or99% gameplay coverage. Inspected images show the real title, Normal/Hard
selection, highway play, X firing/moving, scrolling and a later lower life count
with play resumed. Jump/charge, enemy defeat, full natural progression, pause,
death cause/checkpoint details and two fresh five-minute active routes remain
unverified. A system-data file and Save completed screen were observed; native
progress-save/fresh-process reload is not qualified.

The expanded replacement contains68,265 sites in1,841groups and records472
unsupported selections. Its headless build finishes successfully, but **no run
or native-coverage number exists for it at this stop**. The existing desktop
build and owner profile still contain the tested first CPU batch. The profile
check passes without opening it; it is windowed with normal audio and persistent
private settings/saves. No MMX desktop window or hardware probe was launched.
The prior XMB owner session was left undisturbed.

These muted, profiled, captured and unpaced routes are functional observations,
not original-cadence performance qualification or final LLE comparison. Native
HLE development preserves combined-boundary inputs/required outputs; final LLE
matching is explicitly deferred by the owner. Existing references are retained.

## Reproduction and remaining work

Private root: `G:/Temp/Codex/psprecomp/mmx-native-20261028`.
`input-01`, `dialog-headless-02`, `route-reference-08`, `aot-overlay-01`,
`aot-headless-01`, `aot-desktop-01`, `route-native-01` and `route-native-02`
retain the executed evidence. `aot-overlay-02` / `aot-headless-02` are the
unexecuted expanded candidate. `owner-preview-01` targets desktop01.
`job-native-02.json` preserves the actual startup/stage input and checkpoints;
copy it to a fresh job, select headless02, and use a fresh output when resuming.

Use the installed benchmark pool with realistic capacity reservations for
background tests. Local capacity rejection launched nothing. SERVER had room,
but this frontend crashed twice with access violation before CPU entry; its
D3D11/remote-session compatibility is unqualified and the cause is unresolved.
The readiness wait was corrected, but that did not resolve the SERVER failure.
Both failed receipts/host samples remain local. Do not call it a measured
driver defect or a passing test. Returned local capacity supported the recorded
successful runs. No unrelated work was stopped or locks forced.

Twelve host test methods and unchanged stubs/purity policies pass. They cover
input inspection failures, retained executable/source mutation, complete reached
code/delay selection and existing XMB prepared-build guards. They do not qualify
the whole game. Build/launch scripts rehash frozen sources and preserve unchanged
cache timestamps; the headless capture now freezes its own runner before later
edits. Exact older primary runner versions were archived by their recorded SHA;
older receipts retain their original mutable paths and are not rewritten.

Remote staging was removed after retrieving failures and preserving identical
local artifacts:761,822,688bytes on SERVER plus a145,666,730-byte local transfer
archive. Current builds, private saves and useful raw evidence remain. The nine
preexisting GoW/SysMem/ThreadMan files match the earlier checkpoint and remain
uncommitted. Do not reset or include them in this milestone.
