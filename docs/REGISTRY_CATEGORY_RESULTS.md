# Registry category contract results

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
