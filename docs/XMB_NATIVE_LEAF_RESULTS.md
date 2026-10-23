# XMB interpreter-to-native experiment

The pinned donor now builds locally and still navigates the genuine owned XMB.
One reached PAF leaf runs as compiled C++ inside that same core. Two fresh
original/native pairs match eight actual calls. Separately linked wrong-return
and wrong-store specimens are caught in their respective output domains with
equal entry inputs. This demonstrates the first dispatch seam; it is not a
complete native OS, a new HLE-family qualification or a performance pass.

The [structured receipt](reference-results/PPSSPP-XMB-NATIVE-LEAF-20261023.json)
pins source/build provenance, comparisons, visual observations and limitations.
The [foundation results](XMB_FOUNDATION_RESULTS.md) retain the upstream baseline
and source-build setup. Revision remains
`31e94fcf68e55d4794e436236dfcde10c817c0fb`.

## Exercised boundary

The selected function is PAF offset `0xdc0c0`, loaded at `0x0893cdc0` in this
fixed profile. Its eight original instructions write four words at offsets
0, 4, 8 and 28 in a caller-owned object, and set two temporary registers.
We call it an object initializer from those observed effects; field meanings
and a public API identity have not been established.

The native build registers only this function with the donor's existing
replacement dispatcher, with full private code-word and module-layout guards.
Other owned code remains interpreted. Ordinary RAM accesses use the active
`MIPSState` memory space. Allocator, UID, scheduler and device authority remain
in the existing core; no second Kernel is called or created. Selection is a
source/build choice with separate retained executables. The normal function
replacement catalog and vertex decoder JIT remain disabled.

The reference runs the original instructions through the instruction
interpreter. The candidate executes emitted C++ without instruction dispatch
inside the leaf. The debugger observes a replacement at every compared entry.
Comparison requires equal entry registers, object bytes, code, time and thread
observations, then compares their corresponding return boundaries. It covers
all exposed integer/FPU/VFPU register bits, caller PC, two adjacent 16-byte RAM
windows including untouched fields, all reported threads and modeled guest
ticks/microseconds/clock. Each call consumes exactly eight **reference-model**
cycles. This is not a physical PSP timing measurement.
The observed caller is `SCE_VSH_GRAPHICS`, returning to `0x0893b7a0`.

There are no syscalls, allocation, waits, callbacks or UID operations inside
this leaf. Matching its boundary does not qualify the surrounding inherited
kernel services. Invalid addresses, altered layouts/code, other firmware
revisions and internal debugger breakpoints are outside the demonstrated
replacement scope. Guard failures stop; no success value is substituted.
Future many-to-one HLE operations may use broader documented tolerances;
matching an internal instruction history is not a new requirement.

## Actual outcomes

- Two fresh original runs and two fresh native runs match four real calls each.
- A one-call wrong-return build differs only in the register output domain.
- A separate one-call wrong-store build differs only in the memory output
  domain; its register result remains correct. Both have matching entry states.
- The locally built interpreted route and native route enter Saved Data Utility,
  show "There is no data.", return to Game, navigate to Video and return to Game.
  Root reviewed the actual images. The restored interpreted control is recorded
  separately. These use normal emulated buttons, fresh private profiles, muted
  output and the portable software renderer.

All navigation is headless and unpaced. Flips and observed wall/CPU times are
diagnostics, not original-cadence, fresh-content, latency or A/V acceptance.
The inherited fixed Chkreg identity and other provider approximations remain
unqualified. PSPRecomp's earlier independent native consumer still stops at
`sceVshBridge::61001D64`; these experiments do not advance its counter or close
the native product gates. GoW and hardware work remain paused.

## Reproduce the seam

Use the successful source build and owned-input foundation receipt described
in the foundation document. Install no global Python dependency: the observer
requires the pinned private `websocket_client-1.9.0` wheel. Each output below
must be fresh. The discovery receipt contains private firmware words.

```powershell
$py = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$src = '<private pinned checkout>'
$foundation = '<successful foundation run>\receipt.json'
$original = '<pristine source build>\receipt.json'
$wheel = '<private tools>\websocket_client-1.9.0-py3-none-any.whl'
$work = '<fresh experiment directory>'

& $py -X utf8 -B tools/pspref/xmb_leaf_observe.py --foundation-receipt $foundation `
  --build-receipt $original --websocket-wheel $wheel --output "$work\discovery"
& $py -X utf8 -B tools/pspref/xmb_leaf_observe.py --foundation-receipt $foundation `
  --build-receipt $original --websocket-wheel $wheel --calls 4 `
  --target-receipt "$work\discovery\receipt.json" --output "$work\reference"
& $py -X utf8 -B tools/pspref/xmb_native_leaf.py --source-root $src `
  --discovery "$work\reference\receipt.json" --output "$work\overlay"
& $py -X utf8 -B tools/pspref/xmb_build.py --source-root $src `
  --overlay "$work\overlay\receipt.json" --output "$work\native-build"
& $py -X utf8 -B tools/pspref/xmb_leaf_observe.py --foundation-receipt $foundation `
  --build-receipt "$work\native-build\receipt.json" --websocket-wheel $wheel `
  --target-receipt "$work\reference\receipt.json" --calls 4 --output "$work\native"
& $py -X utf8 -B tools/pspref/xmb_leaf_compare.py `
  --reference "$work\reference\receipt.json" --candidate "$work\native\receipt.json" `
  --output "$work\comparison.json"
& $py -X utf8 -B tools/pspref/xmb_native_leaf.py --source-root $src `
  --restore-overlay "$work\overlay\receipt.json"
```

Repeat a fresh pair. For each independent fault build, emit a fresh overlay
with `--wrong-return` or `--wrong-store`, build, observe only one call and compare
with `--calls 1 --expect-mismatch registers` or `memory`. Restore the matching
overlay before emitting another. The navigation runner rejects injected builds.
Restoration checks the exact emitted sources and restores only its two source
files and private header; it retains the overlay evidence. No firmware,
translation, binary or image is committed.

## Workflow consequence

The full first build took about21 minutes while the host was CPU-saturated by
other workloads. The completed pristine rebuild took3.6 seconds; native and
fault rebuilds were incremental. Keep this cache and qualify reached batches
on the working core. Broad speculative provider rewrites and repeated full
builds would lose that advantage. A45-second below-normal-priority control
expired at five guest seconds and was rejected; a fresh normal-priority,
four-CPU control completed in12.4 seconds with the same guest clock and route.
Do not treat these wall times as a controlled
compiler benchmark.

The next queue stays in PLAN.md: expand reached CPU/function families and
qualify load-bearing inherited HLE contracts with bounded original counterparts.
Adapt useful implementations within this core's domains. Keep its working
portable renderer and interpreted build available. The pinned GPL core source,
patches and existing component notices remain private. The build uses upstream's
pinned Windows FFmpeg libraries; this experiment did not rebuild those codecs.
Complete redistribution materials have not been qualified. This development
experiment supplies no release clearance.
