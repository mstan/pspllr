# PSPLLR reference inventory and admission

PLAN A4, `beads-tud.30.17.5`. New owned builds expose an executable
`pspllr.reference-boundaries.v1` inventory in `--describe` and entry reports.
[Evidence receipt](reference-results/PSPLLR-REFERENCE-ADMISSION-20261029.json).
It records what the retained references establish, what the build actually
selects, shared native dependencies and the required deferred comparison.
**This does not add a whole-game LLE floor or repair movie/SAS counterparts.**

| Boundary | Retained counterpart | Implemented selection |
|---|---|---|
| ATRAC streaming | Original firmware frontend runs the bounded MMX prefix, sharing native kernel/codec | Fixed build: native default or original library; exact owned input required |
| Movie | Original MPEG/PSMF prefix works; PSMFPlayer absent/unreached | Coherent selection unimplemented; inherited module policy remains explicit |
| SAS synthesis | Original frontend requires an unavailable original ME command/memory/synthesis closure | Existing native service; original request rejected |
| Whole game | Strict firmware is pre-kernel; bounded fixtures are not a product floor | LLE request rejected |

The inventory pins historical native/original build receipts, binary and overlay
identities, both prefix receipts, compiler sources, ISO identity and the reviewed
movie/SAS failure evidence. It describes bounded MMX evidence, not correctness
for an arbitrary session image or current-host gameplay. The selected movie
policy is explicitly inherited; it is not reported as an enforced coherent
choice. The inventory embeds identities only; this change does not bundle the
private firmware/game input files.

An optional session object expresses requirements on the fixed build:

```json
"reference_selections": {
  "atrac-streaming": "native",
  "sas-synthesis": "native"
}
```

An original-ATRAC build accepts `original-library` for that group instead.
Requests do not change the compiled selection. Unknown groups, wrong types,
duplicate keys, encoded NULs, mismatched ATRAC, either movie selection, original
SAS and whole-game LLE fail before output writes, environment changes or the
adopted lifecycle. Existing exact-library, output-alias and snapshot-selection
safeguards remain in place. There is one memory/kernel/UID/scheduler domain.

The runtime receipt includes the canonical inventory SHA256 and retained helper.
Regeneration requires that exact descriptor. Report validation hashes the actual
inventory against the verified build's descriptor, rather than comparing an old
build to today's mutable catalog. A test changes the current catalog and checks
that an old report retains its identity; foreign or forged inventories reject.
Legacy receipts without the new key regenerate with their frozen helpers.

The focused suite passes72 methods without skips, including actual C++ admission
for both ATRAC selections and headless/window entry composition with a lifecycle
spy, real gason parsing and original library hashing. Rejected requests preserve
pre-existing image/config/library/report/PCM/screenshot bytes. These tests open
no game, window, audio endpoint or controller. Native24 and original25 release builds succeed;28 actual-binary admission probes
pass without game or device startup. Four new/prior builds regenerate and rehash;
original18 is additionally rehashed. Both new builds retain every common source
except the owned entry additions and add only the reference header. Their AOT
batch and adopted lifecycle prefix match their prior counterparts byte for byte.
No new game run is claimed. Staged stubs/purity source policy passes unchanged;
an earlier Git authority-read timeout is retained and is not a passing gate.
The initial audit checker omitted the retained
rejected movie08 MPEG source when resolving a historical pin; its corrected
resolver verifies the exact preserved source and the complete audit passes.

The previous private movie08 experiment was removed from the disposable cache
only after its exact hash matched the retained rejected source, replacing that
one file with pinned donor bytes. Chosen generated overlays are then applied
explicitly. No Git reset, parked WIP, owner data or preserved executable changes.

Actual game behavior, interactive window/input/audio, performance, complete
original counterparts and final LLE/native agreement remain unqualified by this
item. Existing title/prefix witnesses are retained, not rerun or relabelled as
new gameplay. Fresh validation-only review and exact PR verification are required
before advancement. No A5 work or merge is authorized by this implementation.
