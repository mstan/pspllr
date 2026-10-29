# Maverick Hunter X: native pilot checkpoint

October28,2026; `beads-7n7.1` / `beads-7n7.1.1`.
[PLAN](../PLAN.md) owns execution; the owner requested a committed stop and
[new-session handoff](handoffs/MMX-NATIVE-HANDOFF-20261028.md).
[Structured receipt](reference-results/MMX-NATIVE-BRINGUP-20261028.json).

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
