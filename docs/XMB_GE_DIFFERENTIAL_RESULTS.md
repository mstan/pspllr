# XMB GE backend differential

The existing D3D11 backend completes three fresh, hidden XMB navigation routes
with lower diagnostic host cost than software rendering. It remains an
experimental selection: framebuffer/VRAM and GE timing differences are retained,
and no LLE service, native CPU, product or performance gate advances.

[Structured receipt](reference-results/XMB-GE-DIFFERENTIAL-20261023.json) pins
the actual builds, profiles, images, comparisons and 76-check root review.
[PLAN.md](../PLAN.md) owns the remaining work under `beads-tud.30.15`.

## Execution and cost

The pinned working core, owned firmware, original instruction interpreter,
memory/allocator/UID/scheduler domain and existing GE services stay selected.
Only the renderer selection changes. Both paths use native resolution, no MSAA,
no anisotropy or vertex-decoder JIT, the same button schedule and six paused
observations through 23 guest seconds. Audio output is muted. No desktop window,
screen control, game, hardware or subagent is used.

| Fresh route | Wall seconds | Total process CPU seconds |
|---|---:|---:|
| Software reference | 18.391 | 24.328 |
| D3D11 1 | 11.953 | 6.109 |
| D3D11 2 | 12.000 | 5.953 |
| D3D11 3 | 12.312 | 5.844 |
| Software, counters disabled | 13.735 | 23.031 |

The hardware adapter reports NVIDIA GeForce RTX 3080 Ti, feature level 12.1.
The first pair reduces measured process CPU by about 75%; this includes
instrumentation, debugger/readback overhead and host scheduling. These are
unpaced diagnostic runs, not original-cadence, GPU-duration, latency or A/V
acceptance. The counter-disabled control also shows instrumentation overhead.

In the software reference, queue processing takes 5.513 inclusive elapsed
seconds. Software tile processing aggregates 17.203 seconds across threads;
explicit raster-worker waiting takes 0.018 seconds. D3D11's first route records
0.484 seconds in queue processing and 0.296 seconds in host draw submission.
These scopes overlap and are not additive exclusive CPU buckets. Hardware flush
time is not GPU execution time; GPU work and readback waits remain incompletely
attributed. The explicit software wait accounts for little of the observed cost.

Actual private images show empty Saved Data Utility, return to Game, movement
to Video and return to Game in all three hardware routes. This establishes the
scripted route, not owner desktop/controller/audio qualification.

## Agreements and unresolved differences

The first two D3D11 runs match the software run's exposed CPU registers,
thread records, PC and modeled time at all six checkpoints. The first pair
also matches sampled GE command state, active lists and queue. Its 110,333
events include 51,744 service entries/exits, 1,369 scheduled/dispatched GE
interrupts and synchronization events. No trace capacity is exceeded.

Exact event comparison still rejects the pair. A late interrupt completion
target differs by 3,764 modeled cycles; an earlier event timestamp also differs.
Sampled checkpoints do not erase this disagreement. Software estimates vertex
cost per primitive, while the hardware implementation caches a value according
to dirty state. This source difference is an investigation lead, not an
established cause. The third hardware run also differs at startup and retains
later time/list differences. Separate fresh runs display different real RTC
minutes; the comparison does not normalize them away or claim identical inputs
for every time-dependent operation.

The actual displayed framebuffer has small average RGBA error in the first
pair (about 0.41–0.52 on the 0–255 channel scale), with occasional larger pixel
differences. Alpha matches in that pair. No numerical tolerance is admitted.
Raw guest VRAM differs because hardware framebuffer storage can be host-owned;
this is not accepted as an ownership/readback contract without reached CPU-read,
overlap and resource-lifetime cases.

No registered GE callback, guest wait or wakeup executes in these routes.
Interrupt scheduling/dispatch is observed, but callback delivery and wait order
remain unqualified. Both backends share the inherited service/queue model;
their agreement would not independently qualify that model as LLE-correct.

The initial observation method read the generic debugger screenshot, which
prefers the hidden host backbuffer. That buffer was not presented during paused
D3D11 inspection and was black, despite correct scheduled PSP screenshots.
The final build adds `native.xmb.ge.framebuffer` to read the actual displayed
PSP framebuffer. Initial `ge-*-01` records are retained as a rejected observation
method and excluded from the three final hardware routes.

## Reproduction

Use the existing pinned checkout, owned-input foundation receipt and private
websocket wheel from the [foundation campaign](XMB_FOUNDATION_RESULTS.md).
Check storage before building; all outputs below must be fresh.

```powershell
$py = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$task = 'G:\Temp\Codex\psprecomp\ppsspp-xmb-20261023'
& $py -X utf8 -B tools/pspref/xmb_ge_overlay.py `
  --source-root "$task/source-build/checkout" --output "$task/source-build/ge-overlay-new"
& $py -X utf8 -B tools/pspref/xmb_build.py `
  --source-root "$task/source-build/checkout" `
  --overlay "$task/source-build/ge-overlay-new/receipt.json" `
  --output "$task/source-build/ge-headless-new"
& $py -X utf8 -B tools/pspref/xmb_leaf_observe.py --ge-profile --graphics d3d11 `
  --build-receipt "$task/source-build/ge-headless-new/receipt.json" `
  --foundation-receipt "$task/interpreter-route-01/receipt.json" `
  --websocket-wheel "$task/websocket_client-1.9.0-py3-none-any.whl" `
  --output "$task/ge-d3d11-new"
# Repeat with --graphics software, fresh output, same executable and route.
& $py -X utf8 -B tools/pspref/xmb_ge_compare.py `
  --reference "$task/ge-software-new/receipt.json" `
  --candidate "$task/ge-d3d11-new/receipt.json" --output "$task/ge-comparison-new.json"
# Exit 1 means actual differences; it must not be reported as a match.
& $py -X utf8 -B tools/pspref/xmb_ge_overlay.py `
  --source-root "$task/source-build/checkout" `
  --restore-overlay "$task/source-build/ge-overlay-new/receipt.json"
```

Retained frozen sources/executables validate and run with the checkout restored.
`xmb_ge_review.py --evidence-root <task> --source-root <checkout> --output <fresh>`
reproduces the published comparison and negative evidence checks without
launching an emulator. Its changed-return check mutates an artifact; it is not
a linked faulty-renderer execution. Existing native CPU fault witnesses remain
separate. The donor retains its GPL/component notices; this private experiment
does not establish distribution clearance.

The working portable renderer and unopened owner preview are preserved. No
owned firmware is AOT-compiled in this GE build. The previous 32-function native
build remains separate; meaningful CPU conversion is still the next milestone.
