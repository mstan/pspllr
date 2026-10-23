# Registry integer-key contract results

The selected native Registry key family matches two fresh original-PRX
nine-call sequences. Root reproduced a full pair and all three injected
failures: a wrong metadata result, a wrong returned value byte, and a changed
guard byte outside the output. The [structured receipt](reference-results/REGISTRY-KEY-CONTRACT-20261023.json)
pins the original reports, native comparisons, build closure and sources.

Genuine VSH now completes Registry Open, `/CONFIG/SYSTEM` OpenCategory,
`exh_mode` metadata/value, CloseCategory and CloseRegistry. All six calls and
the three PAF/common-util/VSH initializers return zero. It reaches the next
explicit stop, `sceRtcRegisterCallback` (`sceRtc::0xfb3b18cd`), after 8,801
instruction fetches. There are zero rendered frames. The retained category
family still stops at the key-info call after 8,686 fetches; raw reports vary
with host time and caller addresses, so byte-identical replay is not claimed.

The runnable reference executes the owned Registry PRX with the pinned Jpcsp
runtime and declared HLE dependencies. Registry exports execute original
instructions. Each run captures all nine API boundaries, 328 caller bytes
before and after each call, and complete original instruction traces. The
owned backing files are from 6.60 ME; the caller profile is PSP-1000/6.61.
This does not establish original ThreadMan or general firmware-version
compatibility.

| Reached case | Original result and memory effects |
|---|---|
| `exh_mode` metadata | Success; type 2 and size 4 |
| Integer value, capacity 4 | Success; copies the owned four-byte value |
| Integer value, capacity 2 | `0x80082723`; output remains unchanged |
| Missing-key metadata | `0x8008271d`; type and size outputs become zero |
| Missing-key value | `0x8008271d`; output remains unchanged |
| Registry/category Open and Close | Success; one live opaque category identity |

The category output and subsequent category arguments use an observed
cross-domain handle mapping. Captured fixture argument addresses, other
non-normalized fields, results and caller bytes compare exactly. The original
PRX continuation is observed; the native API-boundary fixture checks its return
PC against a supplied harness sentinel and checks preserved ABI state,
including K1. Separately, the genuine VSH consumer executes the real caller
continuations for its six successful Registry imports. Native and reference
private UIDs, execution stacks, GP and thread attributes may differ. No thread
CPU snapshot is copied between domains.

`--registry-key-family` requires the existing Registry, worker-caller and
category selections. It retains the same Kernel memory, allocator, UID and
scheduler authority. Values come from the validated owned image; settings and
defaults are not embedded in the adapter. The format adaptation and folded
directory SHA-1 come from the pinned GPL source identified in
[REGISTRY_KEY_NOTICE.md](../tools/native_kernel/REGISTRY_KEY_NOTICE.md).

The first candidate incorrectly equated two independently stored record
counts. Both the real native dispatcher and root's standalone parser rejected
the owned image. The corrected reader takes the source-backed maximum and
bounds both counts and the resulting rows by block capacity. It retains
checksum, type and duplicate-name checks. Seven malformed-input probes pass
with assertions disabled. Those are host parser checks, not additional
original-firmware error cases. Failed attempts remain private and are not
counted as successful comparisons.

Root checked the complete 20-object closure. Only the Registry object changes
for the count correction; 18 objects remain identical to the category-family
closure. The existing 13-call category comparison and its two injections pass
on the final key family. All four older selector combinations retain identical
derived Kernel header/source bytes. Native comparison validates the immutable
copied source/header, objects, archives and notices; it records historical
generator hashes without requiring today's generator to remain unchanged.
Unrelated ThreadMan diagnostic work is not a reference prerequisite.

Qualification remains bounded to the recorded integer-key sequence. Other
integer keys can be read by the generic implementation but are not additional
measured cases. Strings/binary values, other capacities, mutation/persistence,
concurrency, callbacks, event order and timing remain unqualified. This closes
no XMB, game or performance acceptance gate. Full game playtests remain
suspended.

Reproduce into fresh G: directories using the environment setup in the
[Registry reference instructions](../tools/pspref/registry/README.md#key-read-reference):

```powershell
& $python -X utf8 -B tools/pspref/registry/run_key_reference.py `
  --output "$keyProof\reference" --seconds 30
& $python -X utf8 -B tools/pspref/registry/run_key_reference.py `
  --output "$keyProof\helper-negative" --seconds 30 --inject-helper-word-mismatch
& $python -X utf8 -B tools/native_kernel/build_family.py `
  --candidate $candidate --link-inputs $frozen --output "$keyProof\family" `
  --registry-family --registry-worker-caller --registry-category-family --registry-key-family
& $python -X utf8 -B tools/pspref/registry/run_key_native.py `
  --family-build "$keyProof\family\receipt.json" `
  --reference "$keyProof\reference\reference.json" --output "$keyProof\pair"
```

`$candidate` and `$frozen` are the retained native input locations in the
[category reproduction](REGISTRY_CATEGORY_RESULTS.md). The native runner
executes the normal case and all three deliberate mismatch cases. The parser
receipt also records the exact standalone compile/execute commands for
[`registry_image_test.cpp`](../tools/native_kernel/registry_image_test.cpp).
