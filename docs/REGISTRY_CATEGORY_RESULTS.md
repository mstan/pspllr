# Registry category contract results

## Owned-provider adoption, November 2, 2026

`beads-tud.30.17.23` carries the measured category lifetime contract into the
current adopted native provider. It reuses the existing `g_openCategories` map
and handle generator: repeated opens of an admitted path share one identity and
a serialized reference count, and only the final close removes it. Exhausted or
forged closes return `0x8008272e`. Failed missing-path and invalid-mode opens
preserve the caller output; the observed errors remain `0x80082718` and
`0x80082719`. The current native lookup's admitted trailing delimiter is
canonicalized consistently before interning aliases. That last consistency
control does not extend the original 13-case reference's path coverage.

Root and the implementation author separately compile the actual emitted four
Open/Close bodies and category member serializer. All 13 retained original
operations and their full 328-byte guarded windows match after typed handle
normalization; 56 checks cover the finite caller, live-reference-count roundtrip
and malformed-state/path controls. The previous provider, an omitted live-alias
reference increment and an incorrect stale-close result each reject. Memory, lookup
and serializer services in this component fixture are explicit doubles; it is
not a fresh MIPS ABI, scheduler, allocation or filesystem comparison.

The actual owned Windows XMB build passes changing Slideshow Speed from Normal
to Fast, reopening and cancelling the picker, then observing Fast in a fresh
process with a copied private persistent profile. The two routes retain nine
and two captures, with 39 and 31 input pulses. Both actual current-build
serializer checks pass. VSH save/load remains intentionally unsupported by the
adopted core; this is measure/write/verify acceptance, not a VSH load claim.

Existing integer/STRING/BINARY image encoding and persistence are unchanged.
Old disposable snapshots are rejected by the new Registry state version. The
original PRX/category references and their lower-provider limits below remain
the bounded floor. Cross-mode alias semantics, broader error precedence,
allocation, concurrency, exact timing, whole H6 and final delivery remain open.
Private source/build/control/consumer evidence is retained under
`source42-native-hle-implementation`; review/publication gates are recorded in
PLAN and central Beads. No staged strategy work, old cache, native save or owner
session was changed, and no visible preview or merge was performed.

The live base overlay freezes its Registry generator and image header. A provider
change must be pinned into a fresh base descriptor before owned selection/build;
changing only the outer tools does not replace that frozen implementation.

## Retained original and separate native-family floor

Two fresh original/native pairs match the bounded category lifetime sequence:
each has 13 executed calls, zero differences, and comparison of every
328-byte caller window after typed handle normalization. A separate four-call `/CONFIG/SYSTEM` OpenCategory
pair also matches. Both pairs catch deliberate wrong-close-result and
non-handle guard mutations. The [structured receipt](reference-results/REGISTRY-CATEGORY-CONTRACT-20261023.json)
pins the reports, native family, source files and negative comparisons.

The reference executes the owned Registry PRX on the pinned Jpcsp runtime with
its declared HLE dependencies; `sceReg` itself is not replaced by HLE. The
original PRX supplies the API results below. Jpcsp's pinned `sceReg.java` is
used only as a source for the on-disk image format adapted by
[`registry_image.hpp`](../tools/native_kernel/registry_image.hpp), not as an
oracle for these API results. The two owned `system.dreg` and `system.ireg`
inputs are hash-pinned and remained unchanged.

The lifetime sequence opens `/CONFIG/SYSTEM` in mode 2 three times, closing
one alias and reopening while other aliases remain live. The observed handles
alias: the earlier alias can close successfully while the other references are
still live. After the final reference is closed, a stale duplicate and a
forged category handle return `0x8008272e`. Opening a missing category returns
`0x80082718`; opening the existing category with mode `0x7fffffff` returns
`0x80082719`. Both failed opens preserve their output words. Registry-root
Open and Close return zero. The reference planned 15 operations; the two
conditional Close calls after failed Opens were skipped, so they are not
claimed as coverage.

The lifetime references contain 13 complete API boundary and memory witnesses
per run. Their API instruction counts total 13,043. Only the missing-category
export trace is truncated: 3,892 trace entries were retained from 4,864
executed instructions. Its call result, output and full caller-window witness
are complete; this result does not require that trace to be complete. The
other API traces are complete.

For the native comparison, the category output is opaque and may use a
different value from the PRX. The comparator maps only each successful
OpenCategory's observed four-byte output word to its native counterpart, then
uses that mapping for the corresponding CloseCategory argument and previously
observed typed output slots. This preserves the measured alias relationships;
all other arguments and caller bytes compare exactly. Saved ABI state,
including K1, stack and GP, plus each side's actual return continuation are
checked within that execution domain. Private pointers, UIDs and register
values are not equated across domains.

The selected `--registry-category-family` build requires both
`--registry-family` and `--registry-worker-caller`. It adds a bounded parser
for the owned Registry images and uses the existing Kernel UID/reference
domain for the observed category aliases. It rebuilds 20 host objects. Against
the first category-family build, only `registry.cpp.o` changes; the other
19 object hashes are identical. The separate GPL-3.0-or-later candidate keeps
its category provenance and license notice in
[`REGISTRY_CATEGORY_NOTICE.md`](../tools/native_kernel/REGISTRY_CATEGORY_NOTICE.md).

The category-family genuine VSH consumer returns zero from all three module
initializers, Registry Open and `/CONFIG/SYSTEM` OpenCategory. At 8,686
instruction fetches it reaches the next `sceReg` call, GetKeyInfoByName for
`exh_mode`, and stops because NID `0xc5768d02` remains unsupported. The report
records zero rendered frames. This is progress through the measured category
lookup, not a booted or navigable XMB.

The retained worker-family control stops at OpenCategory after 8,657 fetches.
Its raw report varies with host time and caller arguments; no byte-identical
replay is claimed. Default Registry source/header derivation remains unchanged.
The final build retains one optional retired identity rather than an unbounded
history. Additional comparator mutations reject a broken live alias and an
incorrect case label; these are comparator checks, separate from the native
runtime result and guard injections.

The helper-word negative remains separate from the category API contract. It
mutates the first authored helper instruction and is rejected after one
instruction fetch, before any Registry API or provider call. It does not count
as an API result.

This evidence covers one serialized worker-caller sequence and the tested
category identity, mode, missing-path and invalid-mode outcomes. Other paths,
handle generations after all references are retired, Registry keys and values,
mutation, persistence, allocation accounting, concurrent callers,
callbacks, timing and broader error behavior remain unqualified. It does not
qualify original ThreadMan behavior, an XMB frame, or release licensing.

Reproduce in fresh G: directories with Python 3.12 and JDK 17. Set temporary,
application and Python cache paths under the new proof directory before the
reference and family commands. The selected category build and native pair
commands are:

```powershell
$proof = 'G:\Temp\Codex\psprecomp\registry-category-<new-proof>'
$env:TEMP = "$proof\tmp"
$env:TMP = $env:TEMP
$env:APPDATA = "$proof\appdata"
$env:LOCALAPPDATA = "$proof\localappdata"
$env:USERPROFILE = "$proof\home"
$env:PYTHONPYCACHEPREFIX = "$proof\python-cache"
New-Item -ItemType Directory -Force -Path $env:TEMP,$env:APPDATA,$env:LOCALAPPDATA,$env:USERPROFILE,$env:PYTHONPYCACHEPREFIX | Out-Null
$python = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$candidate = 'F:\Projects\psprecomp\research\donor-gow-20261020\native-donor-candidate'
$frozen = 'F:\Projects\psprecomp\research\native-player-20261020\root-link-inputs-20261020-01\native-donor-link-inputs.v1.json'
& $python -X utf8 tools/pspref/registry/run_category_lifetime_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output "$proof\reference" --seconds 30 --case category-lifetime
& $python -X utf8 tools/native_kernel/build_family.py --candidate $candidate `
  --link-inputs $frozen --output "$proof\family" `
  --registry-family --registry-worker-caller --registry-category-family
& $python -X utf8 tools/pspref/registry/run_category_native.py `
  --family-build "$proof\family\receipt.json" `
  --reference "$proof\reference\reference.json" --output "$proof\pair"
```

The separate one-open reference uses `--case open-category` in a fresh
reference directory. Full private traces and caller windows remain in the
G: outputs identified by the structured receipt; this repository stores only
their hashes and bounded summaries.
