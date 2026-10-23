# XMB batch conversion and desktop foundation

The working core now compiles **32 actually reached PAF functions together**,
covering 156 original instructions, in one overlay and incremental build. Two
fresh original/native pairs match 64 actual calls. Separate linked register and
store faults are detected in their corresponding output domains. The batch
retains the real XMB navigation route. This is a CPU conversion milestone;
inherited HLE services, product performance and desktop acceptance remain open.

[Structured evidence](reference-results/PPSSPP-XMB-NATIVE-BATCH-20261023.json)
records private artifact hashes, comparisons, exclusions and storage retention.
The [first leaf experiment](XMB_NATIVE_LEAF_RESULTS.md) and
[foundation experiment](XMB_FOUNDATION_RESULTS.md) retain their original scope.
Source revision remains `31e94fcf68e55d4794e436236dfcde10c817c0fb`.

## What actually works

The discovery pass inventories 6,317 PAF and 132 common-util symbols. 487 satisfy
the bounded compiler's static eligibility checks; this is not 487 qualified
functions. It selects 32 actually invoked PAF functions. One reached call using
an unsupported data address is excluded, with its reason retained. Capturing
the first 32 distinct calls bounds this experiment; this is not complete route
coverage or a hotspot profile.

The compiler supports straight-line integer leaves of 2–128 instructions,
ending in `jr ra` and its delay slot. The qualified batch includes 2–24
instruction functions, word/byte loads, word/halfword/byte stores, arithmetic,
logical operations and shifts. It has no internal branches, calls, syscalls,
FPU/VFPU arithmetic or MMIO. Other code remains interpreted. A guard failure
stops rather than inventing a guest result. Generic compiler support outside
the 32 actual functions is not an additional qualification claim.

Every selected module layout and original code word is checked before
installation. All words in a selected module are checked before any of that
module's replacements are installed. Actual original entry code and return
observations are required before generation. Native RAM accesses use the
existing active memory space, with width, alignment and 01g RAM bounds checked.
No second allocator, UID service, scheduler or kernel is introduced.

Two fresh pairs compare every exposed integer/FPU/VFPU register bit, original
code, all planned memory windows including adjacent bytes, return continuation,
reported threads and modeled ticks/us/clock. Actual original leaf cycle deltas
must equal the instruction count. Compiled functions preserve that model cost;
this is not a physical PSP cycle claim. No timing tolerance was added.

One independently linked specimen flips `v0` after the first function. Another
changes its first store. Each executes one real call from matching original
inputs. The first differs only in registers; the second only in memory.
The actual installed store-fault build is rejected by the navigation runner,
without mocking source validation or creating an emulator child/profile.
Hidden injection and false coverage metadata are also rejected. The offline
root review reproduces the comparisons, regenerates all three retained
overlays and passes 52 checks, including preserved WIP hashes.

The correct native headless build enters the empty Saved Data Utility, returns
to Game, moves to Video and returns to Game through the existing button script.
The restored interpreted control does too. Root inspected the four meaningful
native route images and the corresponding restored control images. The 6s
capture remains a startup observation, not a menu-ready assertion. Rendering
uses software GE, replacements outside this explicit batch remain disabled,
and audio output is muted. Unpaced flips/wall times do not establish fresh
content cadence, input latency, A/V correctness or performance.

## Desktop scope and owner screen restriction

The pinned Windows desktop frontend now builds locally with one additional
pinned dependency, `ext/discord-rpc` at
`963aa9f3e5ce81a4682c6ca3d136cddda614db33`. Both the original and 32-function
desktop executables were built. Only the original was launched: root observed
live owned XMB at Game in a normal window. This is the full donor frontend,
including its splash screen and menus; it is not a standalone PSPRecomp UI.

The owner stopped Computer Use before the first keyboard action completed and
requested no further screen control. No more UI actions or foreground launches
occurred. The existing bounded desktop process ended at its 180s wall limit.
Desktop navigation, controller input, audio, clean user-driven close and the
native desktop executable remain unqualified. The subsequent headless tests
did not manipulate the owner's screen.

`xmb_desktop.py` stages a fresh isolated profile, forces windowed mode and
interpreter/software GE, and accepts no game image. Audio is normal by default;
automated use requires `--mute`. It records process costs and input identities.
Do not launch it again until the owner requests visible testing. Its retained
build must match the current source selection, including an installed native
overlay when selecting that experimental build. The restored original desktop
build can be launched without applying an overlay. Firmware and native
translations remain private; redistribution qualification remains unfinished.

## Reproduce batches

Use the owned-input receipt and pinned checkout from the foundation experiment.
Keep outputs fresh, work serially and retain the existing build cache. These
commands are headless; discovery runs the actual XMB and normal emulated input.

```powershell
$py = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$src = '<private pinned checkout>'
$foundation = '<complete foundation run>\receipt.json'
$original = '<pristine headless build>\receipt.json'
$wheel = '<private tools>\websocket_client-1.9.0-py3-none-any.whl'
$work = '<fresh private campaign>'

& $py -X utf8 -B tools/pspref/xmb_leaf_observe.py --batch --max-functions 32 `
  --foundation-receipt $foundation --build-receipt $original `
  --websocket-wheel $wheel --output "$work\discovery"
& $py -X utf8 -B tools/pspref/xmb_leaf_observe.py --batch `
  --target-receipt "$work\discovery\receipt.json" --foundation-receipt $foundation `
  --build-receipt $original --websocket-wheel $wheel --output "$work\reference"
& $py -X utf8 -B tools/pspref/xmb_batch.py --source-root $src `
  --observation "$work\reference\receipt.json" --output "$work\overlay"
& $py -X utf8 -B tools/pspref/xmb_build.py --source-root $src `
  --overlay "$work\overlay\receipt.json" --output "$work\native-build"
& $py -X utf8 -B tools/pspref/xmb_leaf_observe.py --batch `
  --target-receipt "$work\reference\receipt.json" --foundation-receipt $foundation `
  --build-receipt "$work\native-build\receipt.json" --websocket-wheel $wheel `
  --output "$work\native-calls"
& $py -X utf8 -B tools/pspref/xmb_batch_compare.py `
  --reference "$work\reference\receipt.json" --candidate "$work\native-calls\receipt.json" `
  --output "$work\comparison.json"
& $py -X utf8 -B tools/pspref/xmb_batch.py --source-root $src `
  --restore-overlay "$work\overlay\receipt.json"
```

Repeat a fresh selected original capture before installing the overlay, then a
fresh native capture. Comparison requires the same actual target order and
equal inputs. Fault overlays use `--fault-index 0 --fault-kind return|store`,
one specimen per build. Observe with `--stop-after 1` and compare an explicit
`--calls 1 --expect-mismatch registers|memory` prefix; select the corresponding
single fault kind and output domain.

The campaign review is reproducible using the retained directory names:

```powershell
& $py -X utf8 -B tools/pspref/xmb_batch_review.py --evidence-root '<campaign root>' `
  --source-root $src --output '<fresh review directory>'
```

`--preflight-fault` reviews navigation/injection metadata while the store-fault
overlay is installed; the full review runs after restoring pristine sources.
No emulator, GUI or hardware is launched by either review mode.

## Rejected observations and next work

Discovery stops at 6s to enumerate loaded code. Using that timed checkpoint as
the start of paired execution produced different PCs and a 12-cycle difference
in the first four call entries. That attempt was rejected. A native block can
cross the debugger's timed boundary; equal rounded microseconds do not prove
equal instruction positions. The accepted paired captures install entry
breakpoints before execution and compare actual corresponding function entries
from startup. The time comparison remains exact at those boundaries. Arbitrary
mid-block debugger stops and general interrupt/event interleaving are not
qualified by this batch.

The initial desktop build missed the frontend-only dependency and failed; the
subsequent pinned build passed. Retain the failed records, but do not count them
as positive evidence. No numerical runtime speedup is established. The accepted
batch rebuild took 11.0s; other builds ran under varying host load, so these are
workflow diagnostics rather than a controlled compiler benchmark.

PLAN.md owns the next work: broaden route coverage and collect execution costs,
compile compatible reached families in batches and subdivide failing batches.
Keep the interpreted control and working renderer. Qualify inherited HLE
boundaries against bounded original counterparts; native CPU equality does not
qualify them automatically. The physical PSP remains the oracle for reached
ambiguities that source/reference execution cannot settle. No hardware,
subagents or game runs occurred. Desktop testing awaits the owner; GoW remains
paused and no product or strict research gate is closed.
