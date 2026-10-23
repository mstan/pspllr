# Direct XMB preview and route-wide cost profile

A private, unopened **PSP XMB** launcher is prepared. Its retained desktop build
selects the real owned firmware directly, skips the donor logo path, uses a
normal window with its menu bar hidden and has normal audio defaults. It keeps
one existing memory, allocator, UID, scheduler and renderer domain. No window
was launched or controlled during this work. Desktop input, audio, pacing and
clean close still await owner testing; this is not product acceptance.

The new interpreter profiler gives us a better conversion queue: the previous
32-function batch represents about **0.18% of executed instructions** on the
measured route. Ten leading PAF functions represent about **41.94%** of
instruction work in the post-14s window. The leading six agree across two fresh
navigation profiles. This identifies work to convert; it is not a speedup claim.

[Structured receipt](reference-results/XMB-DELIVERY-PROFILE-20261023.json)
pins builds, profiles, reviews and the prepared preview. [PLAN.md](../PLAN.md)
owns the queue. [Earlier batch results](XMB_NATIVE_BATCH_RESULTS.md) retain their
32-function CPU scope; those builds and the paused game route remain available.

## Prepared experience

Private preview directory:

`G:\Temp\Codex\psprecomp\ppsspp-xmb-20261023\owner-xmb-preview`

`PSP XMB.lnk` targets the retained Python windowless launcher, which opens the
retained desktop executable. The shortcut was created and read back, never
executed. Arrow keys navigate; the inherited defaults use Z to confirm and X
to return. Controller bindings are present in the core but unverified here.
The window close button is the intended normal exit.

The startup patch sets the existing `skipLogo` decision for `--vsh`. The private
Windows target requests the title `PSP XMB`. Configuration hides the menu bar,
forces windowed launch and selects interpreter/software GE. This reuses the
donor's existing platform host, rather than replacing every frontend component.
Its notices and core license are preserved. A README identifies the adopted
core and current scope. This is a private development preview, not a qualified
redistribution package or an independent native OS implementation.

The prepared profile retains its Registry/settings across launches. Reusing it
does not recopy flash1. Immutable flash0, build and launcher inputs are checked;
the owner's mutable Registry is deliberately separate. Launches record separate
receipts without overwriting previous runs. The initial volume is 100, and no
dummy audio device is selected for the owner. Background tests use muted output.

New build receipts retain their selected source closure and validate the exact
executable/overlay without requiring those changes to stay applied to the live
checkout. Both retained builds validate after restoring pristine source, and a
fresh headless navigation run executes the frozen build in that state. The
prepared launcher retains its helper sources so later workspace edits do not
silently change the launch code. The pinned checkout/history remains a local
provenance dependency; this is not yet a relocatable release package.

## What was measured

Two fresh navigation profiles run the actual interpreter/software-GE XMB from
the paused entry through 23 guest seconds, with the established normal button
script. An idle profile and an instrumentation-disabled navigation control are
retained separately. Snapshots are taken at 6, 10, 14, 18, 22 and 23 seconds.

- Navigation records 366,184,600 and 366,537,569 executed instructions and 101,446 /
  101,456 distinct PCs. All counted PCs are in the declared 01g RAM window.
- There are no saturated counters, lost indirect edges, lost service rows or
  truncated PC exports. Opcode totals and PC totals reconcile independently.
- The profiler records dynamic register-jump edges and service entries. Actual
  loaded-module/function lists provide attribution; unmapped work stays explicit.
- Four real calls to the original eight-instruction PAF leaf independently
  verify the exact PC counter deltas, including its return delay slot.
- A second profile start is rejected in the running process, preserving live
  scope accounting. Reads require a paused CPU. These requests do not write
  guest registers/memory, change clocks or replace a guest service.

The profiler tracks cumulative instruction counts and inclusive interpreter /
service **host elapsed** durations. These durations include scheduling effects,
and service time is nested inside interpreter time; they must not be added as
exclusive CPU buckets. Actual all-thread process CPU seconds are also recorded.
Instrumentation, observation and host contention affect those measurements.
They are diagnostics, not original-cadence, fresh-frame or latency acceptance.

The navigation control matches exposed registers and threads at the five
post-startup checkpoints, but has a six-model-tick offset; the6s checkpoint also
has a different PC/thread observation. No byte-identical control or whole-run
timing-equivalence claim is made. All differences are retained. The earlier
entry/return CPU comparisons remain separate; their equality is not relaxed.

## Reached targets

The top functions are original PAF routines, not identified public APIs:

| Address | Original extent | Reached compilation requirements |
|---|---:|---|
| `0x08991014` | 812 bytes | Conditional branches, a call and COP1 operations |
| `0x0897925c` | 3,384 bytes | Numerous calls, branches and COP1 operations |
| `0x0899d854` | 292 bytes | Calls and COP1 operations |
| `0x089a520c` | 96 bytes | A reached integer loop, no calls or COP1 in the captured extent |

Complete private code samples for the leading routines were read from actual
loaded memory. Do not infer API names or object semantics from these labels.
The integer-loop family is a bounded next CPU candidate; the larger floating
point/call families require useful existing compiler machinery beyond the
straight-line leaf emitter. Keep the working interpreter for unconverted code.

`sceGeListUpdateStallAddr` accounts for 9.72s and 10.57s of inclusive service
elapsed time in the two navigation captures, versus 19.37s and 19.88s for the
inclusive interpreter scope. Its source can call `ProcessDLQueue()` within the
service. The measurement therefore points to the GE processing path, including
possible renderer work/waits; it does not establish that the integer API wrapper
is expensive. Qualify an existing accelerated renderer against the software
counterpart at VRAM, resource, completion and callback boundaries before
promotion. Keep the portable renderer. Returning early would omit real work.

## Reproduction and review

No new download or global installation is needed. Use the existing pinned
checkout/dependencies, owned-input receipt and private websocket wheel. Emit
`xmb_delivery_overlay.py`, then build headless and desktop targets using
`xmb_build.py --overlay <receipt>` and `--frontend desktop` for the latter.
Restore the overlay after building. Retained source closures permit subsequent
headless runs and owner preparation with that restored checkout.

```powershell
$py = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
& $py -X utf8 -B tools/pspref/xmb_leaf_observe.py --profile `
  --build-receipt '<delivery headless build>\receipt.json' `
  --foundation-receipt '<complete foundation>\receipt.json' `
  --websocket-wheel '<private tools>\websocket_client-1.9.0-py3-none-any.whl' `
  --output '<fresh navigation profile>'
```

Repeat a fresh navigation run; use `--route idle` for the idle control and
`--profile-control` for the disabled-counter navigation control. The actual
leaf check uses `--verify-profile-counts --target-receipt <original leaf receipt>`
instead of `--profile`. Raw profiles/code samples stay private.

Use `tools/pspref/prepare_xmb_preview.ps1 -BuildReceipt <desktop receipt>
-FoundationReceipt <foundation receipt> -Output <fresh preview>` to stage a
profile, retained launcher, license and shortcut without launching. Its
`-PreparedProfile <existing preview>` mode refreshes that launch metadata without
restaging Registry/settings. The retained launcher supports `--prepared-profile <preview>
--check-prepared` for a non-launching check; omitting that check starts a visible
window and is reserved for the owner's requested test.

`xmb_delivery_review.py --evidence-root <campaign> --source-root <checkout>
--output <fresh review>` reproduces 54 checks, including profile corruption,
counter accounting, real leaf witnesses, frozen artifact corruption, preserved
WIP and a prepared-profile check with application creation prohibited. The
previous 32-function campaign review also passes 52 checks with the updated
helpers. No game, hardware or subagent work occurred. Product and strict gates
remain open. Keep the private preview, cache and raw evidence for the current
campaign; clean disposable profiles/negative fixtures when that work ends.
