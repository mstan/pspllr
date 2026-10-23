# Bounded original-firmware Registry subsystem fixture

`run_subsystem_reference.py` is a separately selected subsystem fixture; it does not change the full-firmware `tools/pspref/sysmem/run_reference.py` profile. It loads the pinned Registry PRX into the personalized PSP-1000/6.61 Jpcsp environment, creates and schedules a VSH-role PSP thread through the pinned ThreadMan provider, then executes the original Registry `module_start`, `sceRegOpenRegistry`, and `sceRegCloseRegistry` PRX instructions. This is Registry LLE with declared HLE dependencies, not original ThreadMan/LLE-boot qualification or a full VSH boot.

The scheduled case uses the observed empty-root request: RegParam type `1`, empty name, length `0`, unknown fields `1` and `1`, mode `2`. The VSH thread uses the PSP VSH attribute `0xc0000000`, LoadCore Registry GP, and an ordinary user-partition stack. The writable output word is at `RegParam + 0x124`, matching the captured native caller relationship. It is prefilled with `0x5a17c0de`; output-written status is determined from the original export's memory effect. Numeric handle `0` is accepted as a returned handle and passed to the original Close export.

The separate `--caller-profile vsh-created-worker --case handle-lifetime` variant passes the consumer's observed requested attr `0x00104000` to the same pinned HLE ThreadMan. Its helper entry and remaining CreateThread arguments stay fixture-authored. It records requested/resulting attr, user-mode flag, K1, GP, SP and selected UID; it enforces the selected UID, saved child-context GP, and stack-pointer bounds within the ThreadMan-assigned PSP RAM stack, without forcing the resulting attr, mode or K1 to equal the default VSH profile. Registry parameter/output windows in this profile must fit wholly inside that exact owned stack. The pre-`RunEmu` processor CPU is recorded as context only; runtime CPU ownership remains checked at actual guest execution and API boundaries. The normalized worker's observed stack lies in non-user PSP RAM, so this profile does not claim user-mode or user-stack equivalence. Only this profile raises the original-export trace cap to 1,000,000 characters so the cold Open trace can be retained. It remains an original Registry PRX test with pinned HLE ThreadMan dependencies, not original ThreadMan qualification or native caller-class equivalence.

The fixture keeps one pinned Jpcsp UID, memory, filesystem, and scheduler domain for its 29 declared imports. It selects each pinned HLE provider only at that exact, validated Registry import stub/NID/provider mapping. Original `sceReg` exports are never dispatched to HLE. Interpreter fallback and undeclared import/syscall/emulator-opcode execution remain rejected; original Registry instruction pages and generated helper words are fenced against loaded memory. The original module-start gate requires live provider-created mutex/VPL IDs to match the IDs stored by original PRX code before Open runs.

The blocking `sceIoOpen` result is witnessed against the method-local `CpuState` captured by `CompilerContext.loadCpu()`. During the pre-`postSyscall` hook, the caller's compiled CPU retains the HLE result while `Processor.cpu`/`RuntimeContext.cpu` legitimately refer to idle UID `0x08`; the normal RuntimeContext/postSyscall path then resumes child UID `0x18`, with the same CPU object, result, return address, RuntimeThread owner, and saved child context. The fixture records both sides of that handoff and does not write or restore CPU snapshots across it. Scheduler event processing and the nominal Jpcsp clock continue during these I/O waits.

This is a CPU-only run. The overlay suppresses host presentation while the fixture is active: `sceDisplay.AWTGLCanvas_sceDisplay.paint(Graphics)` returns before `render()`, and the entire `sceDisplay.step(boolean)` presentation step returns before updating display dirty flags, `lastUpdate`, or calling `AsyncDisplayThread.display()`. These presentation fields are outside this Registry contract. The overlay does not skip the scheduler, clock, I/O, or ThreadMan event work. The exact scope and suppression counts are recorded in `graphics`; renderer factory and `VideoEngine.start` initialization remain guarded and rejected. The runner asserts that its fresh working directory has no `Compiler.xml` before or after execution; the pinned compiler consequently uses `NativeCodeManager(null)` without whole-block native sequence replacements.

## Current bounded result

Two fresh root-reviewed runs, `root-qualified-01` and `root-qualified-02`, completed in 3.672 and 3.344 seconds. Original `module_start` returned `0`, stored mutex UID `0x1a` and VPL UID `0x1b`, and both matched live IDs returned by the pinned ThreadMan provider. Original `sceRegOpenRegistry` returned `0`, changed the output sentinel to handle `0`, and original `sceRegCloseRegistry(0)` returned `0`. The positive gate requires all three successful returns and the output write; an Open error cannot pass. Each run records 3,588 scheduled instruction witnesses, including 106 initialization, 2,825 Open and 273 Close instructions. All are fenced and counted; Open's instruction list is truncated by the 400,000-character report cap.

Both runs naturally resume the caller after blocking `sceIoOpen` returns file descriptors `3` and `4` in its compiled CPU bank. Nominal reference time advances; no precise native timing tolerance is established. There are zero compiler fallbacks or renderer-initialization attempts. Original and staged flash1 file hashes remain unchanged in both positives and both negatives.

This result qualifies only the original Registry PRX's module-start, empty-root mode-2 Open, and handle-zero Close behavior with the listed pinned HLE providers and this scheduled VSH-role caller. It does not qualify original ThreadMan, firmware boot, arbitrary Registry names/modes, persistent flash1 semantics, or production integration. The PRX has no `module_stop` export, so mutex/provider cleanup is process-scoped in this fixture.

## Source and receipts

The pinned Jpcsp source revision is `cd20cf312b358b4260f26f6754f9c62926c70ba6`; its JAR SHA-256 is `7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270`. The Registry PRX is `inputs-01/flash0-decrypted/kd/registry.prx`, SHA-256 `ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff`. Its 29 exact imports comprise ThreadMan, Sysclib, IoFileMgr, SysEvent, Suspend, and Utils; full provider mapping is in `G:\Temp\Codex\psprecomp\vsh-registry-20261022\registry-prx-providers.json`.

The [qualification receipt](../../../docs/reference-results/REGISTRY-SUBSYSTEM-REFERENCE-20261023.json) pins both fresh report/receipt hashes, the observer source and the negative checks. Raw evidence remains under `G:\Temp\Codex\psprecomp\vsh-registry-20261022\root-qualified-*`. Both positives and the handoff negative use generated observer SHA-256 `78a63cb9b4283dc3e22ce4d734aeb36fd9eef717eaacab93d90896cb4f863240`.

All 12 overlaid reference source files have checked expected hashes, including eight originals independently verified against the pinned Git revision. The manifest revision and JAR are checked separately. A private source comment mutation retaining the patch anchors and a changed manifest revision are both rejected before compilation.

All generated sources, classes, firmware copies, per-run temporary files, logs, and reports remain on G: under `G:\Temp\Codex\psprecomp\vsh-registry-20261022`. Reproduce into a new output directory with Python 3.12 and JDK 17:

```powershell
$env:TEMP = 'G:\Temp\Codex\psprecomp\vsh-registry-20261022\tmp-bootstrap'
$env:TMP = $env:TEMP
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 tools/pspref/registry/run_subsystem_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output 'G:\Temp\Codex\psprecomp\vsh-registry-20261022\<new-run>' `
  --seconds 30 --mode scheduled
```

Use `--smoke-only` to compile the fixture and run the JSON serializer check without starting the emulator. Add `--inject-helper-word-mismatch` in a fresh output directory to flip only the first authored helper instruction after its ordinary write/readback. The unchanged expected-word map must reject it before any original export or provider executes. The negative command returns success only for that exact rejection, one witnessed instruction, and zero export/provider calls.

Use `--mode handoff-safe-negative` in another fresh directory to replay the original guarded interpreter/bridge stop. Its command succeeds only for the `sceIoOpen` CPU/thread handoff, with Open/handle/Close still unknown, the matching saved-snapshot restore skipped, no synthetic I/O continuation, and no wrong-thread cleanup or stack-buffer restore. A generic earlier error cannot pass.

The single-open reference above is extended by the native handle-family comparison below, including simultaneous Opens, close/reopen, observed errors and output preservation. The strict syscall-table admission for executing the original provider in PSPRecomp remains an optional route; the matched native HLE family does not depend on completing it. The separate worker-caller result below qualifies the observed Registry operations under the requested worker-attribute profile, but it does not qualify original ThreadMan or general caller permissions.

## Preserved diagnostics

Earlier `subsystem-run-07` is unqualified: its bridge wrote a synthetic continuation after a provider changed thread/CPU context, then restored a pre-call snapshot and attempted cleanup under the wrong UID. `handoff-safe-run-01` fixed those state errors but stopped at the first scheduler handoff. `interpreter-guard-run-02` records a `NegativeArraySizeException(-1)` in the pinned reference's `ClassAnalyzer` debug argument logger when local-variable metadata is absent. The current overlay omits only that generated debug argument-logging code at exact validated import stubs; provider validation, invocation, results, scheduling, and witnesses are unchanged.

The initial direct-export assertion at `0x88021574` is also historical and unqualified. The trace showed a kernel `break 13` after `lw a3, 0x7f8(t5)` read zero from `0x88048f38`, followed by the assertion self-loop. It occurred before the original Open function reached its RegParam read and is not evidence about empty-root semantics. The scheduled provider-backed fixture above supersedes that direct-call attempt for the bounded subsystem case.

## Native handle-family comparison

The [bounded native result](../../../docs/REGISTRY_NATIVE_CONTRACT_RESULTS.md)
matches 14 actual operations in two fresh pairs, including shared handle-zero
aliases, reverse close, double/forged close, reopen/old-value use and the observed
invalid mode. Every call compares a 328-byte caller window and preserved ABI.
The conditional Close after the invalid-mode error is skipped and is not coverage.
Both wrong-return and wrong-output native mutations are caught.

Choose a new G: proof directory and the frozen candidate/link-input paths from
[the allocator commands](../sysmem/README.md). Preserve each output:

```powershell
$registryProof = 'G:\Temp\Codex\psprecomp\registry-<new-proof>'
$env:TEMP = "$registryProof\tmp"
$env:TMP = $env:TEMP
New-Item -ItemType Directory -Force -Path $env:TEMP | Out-Null
python tools/pspref/registry/run_subsystem_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output "$registryProof\reference" --seconds 30 --case handle-lifetime
python tools/native_kernel/build_family.py --candidate $candidate `
  --link-inputs $frozen --output "$registryProof\family" --registry-family
python tools/pspref/registry/run_native.py --family-build "$registryProof\family\receipt.json" `
  --reference "$registryProof\reference\reference.json" --output "$registryProof\native"
```

The native command invokes the real registered handlers from a Kernel-scheduled
VSH-role driver, checks the original report/receipt and backing-file identities,
and copies only the two Registry files privately. It requires the normal pair
to match and both deliberate native corruptions to disagree. Original input
files remain unchanged. No game, GPU or full firmware boot is needed.

The candidate is a separate GPL-3.0-or-later build with retained notices. It
supports only the compared empty-root sequential handle inputs; other inputs
and caller contexts stop explicitly. It does not qualify binary tree parsing,
persistence, guest allocation accounting, asynchronous timing or callbacks.
The default-family genuine consumer still stops at its VSH-role guard before
Open can return; matching this fixture does not establish XMB progress.

## Worker-caller comparison

The separately selected `--registry-worker-caller` build compares the same
14 invoked handle-lifetime operations under the consumer's requested thread
attribute. Two fresh original/native pairs match arguments, returns and each
328-byte caller window; each side independently passes its ABI-preservation
and continuation checks, without equating private register values. Both wrong-result and
wrong-output mutations are rejected in each pair. Each original reference has
8,417 instruction witnesses across the 14 calls, retains complete export
traces, and skips one conditional Close after invalid-mode Open.

The original profile uses pinned HLE ThreadMan. Its requested `0x00104000`
attribute naturally becomes `0x00105000`, with non-user mode, K1
`0x00100000`, GP `0x0800f000`, and SP inside its owned PSP RAM stack. The native
fixture uses actual Kernel CreateThread/StartThread imports to schedule a
distinct child, then invokes Registry through the actual Kernel dispatcher.
The native child retains raw attr `0x00104000`, reports user level 8 and K1
zero, and uses its own stack. These private differences are recorded rather
than equated. The native fixture driver is authored; the original Registry
PRX is not executed by the native pair.

The candidate admits the raw attribute and mapped PSP RAM in
`0x08000000..0x09ffffff`. It does not restrict permission to one UID or only
the observed argument windows, so keep this build as a comparison candidate,
not a general Registry permission rule. With the worker-caller family alone,
the actual VSH consumer passes Registry Open and reaches `/CONFIG/SYSTEM`
(`sceReg` NID `0x1d8a762e`), where category Open is unsupported. The
separately selected category-family result below adds that one operation and
reaches the next real Registry key lookup. Neither result qualifies original
ThreadMan, attribute inheritance or general caller permissions.

See the [worker-caller results](../../../docs/REGISTRY_WORKER_CALLER_RESULTS.md)
and [structured receipt](../../../docs/reference-results/REGISTRY-WORKER-CALLER-20261023.json).
To reproduce in fresh G: directories, add both selectors to the existing
commands above:

```powershell
$workerProof = 'G:\Temp\Codex\psprecomp\registry-worker-<new-proof>'
$env:TEMP = "$workerProof\tmp"
$env:TMP = $env:TEMP
$env:PYTHONPYCACHEPREFIX = "$workerProof\python-cache"
New-Item -ItemType Directory -Force -Path $env:TEMP | Out-Null
New-Item -ItemType Directory -Force -Path $env:PYTHONPYCACHEPREFIX | Out-Null
$python = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$candidate = 'F:\Projects\psprecomp\research\donor-gow-20261020\native-donor-candidate'
$frozen = 'F:\Projects\psprecomp\research\native-player-20261020\root-link-inputs-20261020-01\native-donor-link-inputs.v1.json'
& $python -X utf8 tools/pspref/registry/run_subsystem_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output "$workerProof\reference" --seconds 30 --mode scheduled `
  --case handle-lifetime --caller-profile vsh-created-worker
& $python -X utf8 tools/native_kernel/build_family.py --candidate $candidate `
  --link-inputs $frozen --output "$workerProof\family" `
  --registry-family --registry-worker-caller
& $python -X utf8 tools/pspref/registry/run_native.py `
  --family-build "$workerProof\family\receipt.json" `
  --reference "$workerProof\reference\reference.json" `
  --output "$workerProof\pair" --worker-caller
```

The original/native family selector checks reject a worker comparison with an
old family receipt or the wrong reference caller profile before compiling or
executing the fixture. The default derivation still matches the retained
Registry family: `kernel.hpp` SHA-256
`53a2c35bedb57efdca10ce6768afc234d7bc0c1d8fee42a85470ad4c3aded5b3` and
`kernel.cpp` SHA-256
`8d0c752fd3542c0cb9bfe87d71d1655daeaf324e1ebad42a178b319e2524d7ae`.

## Category lifetime comparison

The separately selected `--registry-category-family` build requires
`--registry-family --registry-worker-caller`. It parses the owned
`system.dreg`/`system.ireg` inputs and keeps category identities and shared
references in the same Kernel UID domain. Two fresh original/native pairs
match a 13-call sequence exactly outside the typed four-byte category output
slots and corresponding handle arguments. Each call compares a 328-byte
caller window. The references plan 15 operations and skip the two conditional
Close calls after failed Opens. Both wrong-result and wrong-output mutations
are rejected in both pairs.

The original PRX returns success for three `/CONFIG/SYSTEM` mode-2 Opens that
share one opaque category handle. Closing an earlier alias and reopening while
other references remain live succeeds. Exhausted, duplicate and forged closes
return `0x8008272e`; a missing path returns `0x80082718`; invalid mode
`0x7fffffff` returns `0x80082719`. Both failed Opens preserve their output
words. The missing-path instruction trace is truncated, while its call result
and complete caller-memory witness remain available. These results come from
the original PRX execution; the pinned Java source is used only to validate
the owned image format.

With the category family selected, the genuine VSH consumer returns zero from
its three initializers, Registry Open and `/CONFIG/SYSTEM` OpenCategory. It
then stops at `sceReg` NID `0xc5768d02`, the `GetKeyInfoByName` request for
`exh_mode`, after 8,686 instruction fetches. No frame was rendered. This does
not qualify Registry key lookup, XMB navigation or original ThreadMan.

See the [category results](../../../docs/REGISTRY_CATEGORY_RESULTS.md) and
[structured receipt](../../../docs/reference-results/REGISTRY-CATEGORY-CONTRACT-20261023.json).
The category parser and code have their own GPL notice at
[`REGISTRY_CATEGORY_NOTICE.md`](../../native_kernel/REGISTRY_CATEGORY_NOTICE.md).
To reproduce, use `run_category_lifetime_reference.py`, build with all three
Registry selectors, then run `run_category_native.py` into fresh G: directories
as shown in the results document. The supported handle-generation evidence is
limited to the observed live aliases and latest retired handle; later handle
generations and other category/key operations remain unqualified.

## Key-read reference

`run_key_reference.py` selects the original PRX key-read batch after the same
scheduled VSH worker opens `/CONFIG/SYSTEM`. It calls
`sceRegGetKeyInfoByName` for `exh_mode`, follows the returned type and size
with a four-byte `sceRegGetKeyValueByName`, records a two-byte capacity error,
then records missing-key metadata/value behavior and closes both handles.
Each operation retains its full caller-buffer window, arguments, result, and
original PRX instruction/continuation witness. On the pinned private fixture,
`exh_mode` returned type 2, size 4, and value `00000000`; capacity 2 returned
`0x80082723` without changing the value buffer. The authored missing-key calls
returned `0x8008271d`; metadata outputs were cleared and the value buffer was
preserved. These are observations for these exact calls, not general error or
key semantics.

This runs original Registry instructions with the existing pinned HLE import
providers and scheduled VSH-role fixture. It does not qualify original
ThreadMan, arbitrary keys or sizes, nor production flash1 semantics. The
backing `system.ireg`/`system.dreg` files are from the owned 6.60 ME fixture,
while the caller profile is PSP-1000/6.61. The guest category pointer is a
reference-runtime value and is not a native handle identity. The wrapper pins
the generated-source dependency chain, PSP SDK header/revision, Jpcsp revision
and JAR, decrypted Registry PRX, and the two flash1 Registry files.

Run both cases into fresh G: directories with Python 3.12; the second command
must reject exactly the first helper instruction after a one-bit corruption,
before any provider or Registry export executes:

```powershell
$keyProof = 'G:\Temp\Codex\psprecomp\registry-key-<new-proof>'
$env:TEMP = "$keyProof\tmp"
$env:TMP = $env:TEMP
$env:PYTHONPYCACHEPREFIX = "$keyProof\python-cache"
New-Item -ItemType Directory -Force -Path $env:TEMP | Out-Null
New-Item -ItemType Directory -Force -Path $env:PYTHONPYCACHEPREFIX | Out-Null
$python = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
& $python -X utf8 -B tools/pspref/registry/run_key_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output "$keyProof\positive" --seconds 30
& $python -X utf8 -B tools/pspref/registry/run_key_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output "$keyProof\helper-negative" --seconds 30 --inject-helper-word-mismatch
```

The separately selected native counterpart uses all four Registry family
selectors, including `--registry-key-family`, then `run_key_native.py`.
It dispatches the same nine calls through one actual Kernel-scheduled child,
maps only the observed opaque category identity, and compares all other
arguments/results/caller bytes exactly. Normal comparison and all three
result/value/guard injections are reproduced in the
[key results](../../../docs/REGISTRY_KEY_RESULTS.md). Genuine VSH completes
this reached Registry sequence, then stops at RTC callback registration;
no XMB frame is claimed.
