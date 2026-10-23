# Registry worker-caller comparison

Two fresh original-reference runs and two native Kernel pairs pass the bounded
Registry handle-lifetime comparison for the caller profile requested by the
genuine VSH consumer. Each reference run plans 15 operations, invokes 14, and
skips the conditional Close after the invalid-mode Open. The 14 API traces
contain 8,417 instruction witnesses per run, with no trace truncation. Each
native pair has zero differences across operation arguments and returns,
the 328-byte caller windows before and after each call. Callee-saved and
continuation checks are applied within each side; native K1 preservation is
also checked. K1 values are recorded as private context, not compared across
domains. Deliberately changing a Close result or Open output is caught in both
pairs. The machine-readable [receipt](reference-results/REGISTRY-WORKER-CALLER-20261023.json)
pins reports, build closure, candidate sources and negative comparisons.

The reference executes the owned Registry PRX on the pinned Jpcsp runtime with
the declared HLE imports, including HLE ThreadMan. The requested worker
attribute is `0x00104000`; that provider naturally stores `0x00105000`, selects
non-user mode, uses K1 `0x00100000` and GP `0x0800f000`, and places SP inside
its assigned PSP RAM stack. The profile enforces those selected-thread, UID,
GP and stack invariants without forcing the worker's private attributes, mode,
K1 or pre-run processor context to equal the ordinary VSH fixture. This is
Registry PRX coverage with declared HLE dependencies, not original ThreadMan
execution or ThreadMan creation/inheritance qualification.

The separate native candidate creates and starts a distinct child through the
actual native ThreadMan imports, then runs the Registry operations through
the actual Kernel dispatcher in that scheduled child. The native Kernel keeps
the requested attribute `0x00104000`, reports user level 8 and K1 zero, and
places SP in its own allocated stack. These private differences are recorded,
not normalized or treated as guest-visible equivalence. The native fixture's
Registry candidate gate admits the raw attribute and mapped PSP RAM from
`0x08000000` through `0x09ffffff`; it is not bound to one UID or only to the
observed argument windows. Keep it as a separately selected comparison
candidate, not a general Registry permission rule. The native 14-call driver
is fixture-authored; the pair does not execute the original Registry PRX in
the native runtime.

The genuine VSH consumer was also run against the selected worker-caller
candidate. Its three initializers return zero, and `sceRegOpenRegistry`
returns zero. At 8,657 instruction fetches it reaches the next
`/CONFIG/SYSTEM` category request (`sceReg` NID `0x1d8a762e`) and stops because
that import remains unsupported. Its scheduled child retains raw attribute
`0x00104000`, native user level 8 and K1 zero, with SP in its own stack. This
is progress past Registry Open, not a rendered or navigable XMB. The default
Registry-family control still stops at Open's VSH-role guard after 8,650
fetches and has no Open return. Its raw report differs from earlier runs in
host-clock and subsequent argument values; no byte-identical replay claim is
made.

The worker candidate is opt-in to the build tooling and preserves the default
derived Kernel source/header bytes. The current default derivation hashes are
`kernel.hpp` `53a2c35bedb57efdca10ce6768afc234d7bc0c1d8fee42a85470ad4c3aded5b3`
and `kernel.cpp`
`8d0c752fd3542c0cb9bfe87d71d1655daeaf324e1ebad42a178b319e2524d7ae`; both
match the retained Registry-family derivation. The selected worker build
contains 19 rebuilt host objects and the retained GPL notices. Its combined
closure also passes the allocator and uncontended lightweight-mutex
regressions. The prior Registry helper-word and guarded handoff negatives
still reject. Backing files remain unchanged.

This result does not qualify original ThreadMan, general thread-attribute or
permission semantics, the unsupported category request, callbacks, Registry
contents or persistence, a rendered XMB frame, navigation, or product
performance. The result advances only the bounded Registry caller profile;
the broader XMB gate remains open.

Reproduce into fresh G: directories (the selected outputs are preserved under
`G:\Temp\Codex\psprecomp\registry-worker-20261023`):

```powershell
$proof = 'G:\Temp\Codex\psprecomp\registry-worker-<new-proof>'
$env:TEMP = "$proof\tmp"
$env:TMP = $env:TEMP
$env:PYTHONPYCACHEPREFIX = "$proof\python-cache"
New-Item -ItemType Directory -Force -Path $env:TEMP | Out-Null
New-Item -ItemType Directory -Force -Path $env:PYTHONPYCACHEPREFIX | Out-Null
$python = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$candidate = 'F:\Projects\psprecomp\research\donor-gow-20261020\native-donor-candidate'
$frozen = 'F:\Projects\psprecomp\research\native-player-20261020\root-link-inputs-20261020-01\native-donor-link-inputs.v1.json'
& $python -X utf8 tools/pspref/registry/run_subsystem_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output "$proof\reference" --seconds 30 --mode scheduled `
  --case handle-lifetime --caller-profile vsh-created-worker
& $python -X utf8 tools/native_kernel/build_family.py --candidate $candidate `
  --link-inputs $frozen --output "$proof\family" `
  --registry-family --registry-worker-caller
& $python -X utf8 tools/pspref/registry/run_native.py `
  --family-build "$proof\family\receipt.json" `
  --reference "$proof\reference\reference.json" `
  --output "$proof\pair" --worker-caller
```

For the genuine VSH consumer, use the stage-only capsule described in
[tools/native_vsh/README.md](../tools/native_vsh/README.md), build the same
family, then pass its receipt and the owned flash1 directory to
`tools/native_vsh/build_and_run.py`. That run uses the same selected Kernel;
it does not boot firmware or render a frame.
