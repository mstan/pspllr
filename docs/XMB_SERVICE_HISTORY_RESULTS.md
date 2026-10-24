# Bounded native XMB service history

The native XMB debugger now retains actual HLE dispatch entry/exit events without
enabling instruction profiling. The record includes NID/name, entry PC, eight
entry GPR argument words, caller/current thread IDs, PC/SP/RA, diagnostic v0/v1,
guest time/ticks and host timestamps. The native ring holds 4,096 events; the
localhost gateway retains 2,048 events independently of the core. Requests read
at most 256 rows and the sampler drains at most four pages per iteration.
Gaps, eviction and counter exhaustion are explicit. Recording starts disabled.

These are **host dispatch boundaries**, not qualified ABI returns or guest
operation completion. The dispatcher can reschedule, run callbacks, defer a wait
or split work over GE before returning. The Camera capture contains an actual
`sceKernelExitDeleteThread` dispatch whose caller is replaced by a different
thread at exit. It would be wrong to treat that exit's v0 as a return to the
deleted caller. Floating-point and stack arguments, memory effects, later
completion and callback/wakeup order need their own caller/LLE witnesses.
The `hasFunction` field means a non-null dispatch handler exists, not that the
handler is correct or complete. Internal host calls outside `CallSyscallWithPC`
are outside this recorder's scope.

## Explicit focus and retained context

The first actual all-call capture retained history after deliberate core loss,
but frequent mutex/cache/GE calls overwhelmed the ring. Its 83 native gaps are
retained. Four explicit NID exclusions reduced that to 34 in the next route;
a 23-NID focus caught up by the end but still recorded four gaps. These partial
streams are not promoted to complete histories. A module/I/O-focused capture
also excludes the observed memory-copy/set calls, using 25 of the 32 available
filter slots. Changing this debugger focus requires no recompilation.

Every configured NID exclusion and its omission count is visible, along with
the number of dispatch calls seen in the current filter epoch. Events carry
their epoch; changing filters starts a new epoch, while toggling the same filter
off/on preserves its counters. No guest operation is skipped. The gateway
retains context after observation loss and refuses to roll a newer acknowledged
filter configuration back to an older sampler reply.

The new native configuration parser rejected four actual malformed filter
requests before guest execution: invalid hex, a trailing separator, duplicate
NIDs and more than 32 entries. Recording stayed disabled with an empty ring and
unchanged epoch. Five build-admission controls reject altered bounds, defaults,
format and filter capacity. Thirty-four authored transport tests and thirteen
supervisor tests pass; those authored tests are not firmware/LLE evidence.

## Reached Camera frontier

The bounded Camera case still has no recognized visible entry and is a rejected
menu route. Actual records show `sceUsbCamGetLensDirection` NID `4c34f553`, thread
creation/start/exit and `sceIoDevctl` command `02425818` while XMB continues to
run. The pinned adopted camera handler explicitly says it is unimplemented and
returns zero. Handler presence therefore cannot qualify this provider.

This narrows the reached reference work. It does not prove that this single
placeholder causes the absent view, or establish the correct missing-camera
behavior. No camera/HLE semantics were changed and no hardware was used. Keep
Camera unverified until its original-firmware/device contract and visible
outcome are established. Failure capture now also queries thread/module state
while the isolated process is available.

## Correctness and measured cost

The final recorder-capable build matches retained interpreted references at all
six full-state checkpoints with recording focused on four hot NIDs excluded,
and at all six with recording disabled. CPU/control state, 32 MiB main RAM,
modeled time, threads/modules and execution accounting retain their original
checks. No tolerance or page exemption changed. The earlier prototype also
passed its two comparisons; its frozen producers remain with its evidence.

An independent emitted-source review limits the change to the HLE observer
scope, new debugger handlers and appended diagnostic header. All compiled CPU
bodies, guards, timing and existing frame-observer bytes remain identical. The
existing HLE bodies recover byte-for-byte after removing only the new scope and
include. The private checkout is restored. Both headless and desktop builds
pass; the desktop executable remains unopened. An initial review incorrectly
expected the camera working copy's CRLF bytes to equal Git's LF blob; both were
retained and their newline-only difference verified without changing build input.

Seven counter-disabled, unpaced software-renderer diagnostics use normal guest
clocks, the same observed RTC/filesystem inputs and the existing guest-time
input schedule. Frame recording is off. A fresh previous-build control takes
13.483 host seconds / 25.984 process-CPU seconds. Three final-build recorder-off
runs take 12.866–14.087 host seconds and 26.500–26.859 CPU seconds. Three focused
writer-on runs take 13.061–14.080 host seconds and 25.750–27.000 CPU seconds.
Both three-run CPU medians are 26.797 seconds; wall-time medians are 12.883 and
13.494 seconds, with overlapping ranges. This does not resolve a precise overhead
bound. All seven report 1,380 flips; those are not distinct-content frames.

These measurements isolate the native writer configuration, with no continuous
service-ring consumption. They do not measure the full gateway collector cost,
desktop pacing, fresh frames, input latency or audio. Original interpreter and
previous native/software builds remain available. Wider HLE/LLE qualification,
complete menu sweeps and product performance stay open. No product/strict gate
or issue closes here.

The [structured receipt](reference-results/XMB-SERVICE-HISTORY-20261024.json)
pins the builds, full-state comparisons, retained gaps, source review, Camera
failure, negative controls, authored tests and cost runs.

## Reproduction

Use retained owned inputs and fresh output paths:

```powershell
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
$work = 'G:/Temp/Codex/psprecomp/xmb-native-hle-20261024'
python -X utf8 -B tools/pspref/xmb_live_overlay.py --source-root "$old/source-build/checkout" --base-overlay "$old/source-build/coverage-overlay-03/receipt.json" --indexed-dispatch --service-history --output <fresh-overlay>
python -X utf8 -B tools/pspref/xmb_build.py --source-root "$old/source-build/checkout" --overlay <fresh-overlay>/receipt.json --output <fresh-headless>
# Optionally build the desktop frontend in the same source batch, then restore.
python -X utf8 -B tools/pspref/xmb_live_overlay.py --source-root "$old/source-build/checkout" --restore-overlay <fresh-overlay>/receipt.json
python -X utf8 -B tools/pspref/xmb_debug_validate.py --build-receipt <fresh-headless>/receipt.json --foundation-receipt "$old/interpreter-route-01/receipt.json" --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --service-history --service-exclude-nid 0x15b6446b --service-exclude-nid 0xbea46419 --service-exclude-nid 0x3ee30821 --service-exclude-nid 0xe0d68148 --output <fresh-TCP-run>
```

Add `--service-history` and the same optional exclusions to the existing
`xmb_leaf_observe.py --profile --aot-state` comparison recipe. For writer cost,
use `xmb_cost_probe.py --recording off --services off|on` and explicit exclusions
when on. The frozen focus manifests retain exactly which observed NIDs were
excluded; choose them for the contract being investigated. Use an empty filter
for a bounded all-call experiment and inspect its gaps.
