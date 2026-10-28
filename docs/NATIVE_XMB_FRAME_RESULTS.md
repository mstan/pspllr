# Accelerated static-native XMB candidate

October 28, 2026; `beads-tud.30.16`, campaign `beads-2wy8.1`.
[PLAN](../PLAN.md) owns the revised eight-package delivery scope.
[Structured receipt](reference-results/NATIVE-XMB-FRAME-20261028.json).

The existing indexed static-native CPU now composes with the maintained D3D11
graphics service. The choice is fixed in the emitted source, including the
desktop startup path. A headless request for software graphics or JIT execution
rejects before firmware execution. Software remains available separately.
The generated native CPU bodies and entry index are byte-identical to the
retained software control. Dynamic native coverage on this combined route has
not been remeasured; the earlier approximately 99.85% figure retains its scope.

This is substantial existing native implementation reuse, not a new renderer
rewrite or a claim that every inherited service is LLE-qualified. The native
graphics boundary may encompass command processing, transfers, coherence,
completion and presentation. Existing internal subsystem divisions do not
constrain later replacement scope. One memory/kernel/scheduler domain remains
authoritative in each process; strict firmware targets are unchanged.

## Fresh bounded measurements

Two fresh software runs and two fresh accelerated runs use the same owned
inputs, observed RTC/filesystem metadata, nominal 222 MHz time, PSP-1000 model,
native resolution and guest-time input. Profiling, register/service recording,
per-frame RGB readback and screenshots are off. Runs are muted/headless and
restricted to the same four logical CPUs. Order is software/GPU, then GPU/software.

| Pair | Software wall / CPU seconds | Accelerated wall / CPU seconds |
|---|---:|---:|
| 1 | 19.894 / 31.266 | 13.443 / 10.922 |
| 2 (reverse execution order) | 36.696 / 36.813 | 17.985 / 12.391 |

Both pairs demonstrate substantially lower process CPU cost (about 65% and 66%).
Wall time varies considerably; this small sample does not establish smooth
desktop pacing, input latency or a guaranteed speed multiplier. Each run reaches
the same 23-second reported route. Software reports 1,380 flips and hardware
1,372; these are not fresh images or identical instruction histories.

A separate observed accelerated run uses the existing render-boundary capture
API. Its four inspected 480x272 PNGs show empty Saved Data Utility, return to
Game, Video/Memory Stick, then Game/Saved Data Utility. No desktop is inspected
or controlled. After warmup its RGB observer sees 961 changed images and three
repeats over 16.016 guest seconds, matching the earlier observed content-count
scope. Ten startup readbacks are unavailable and recorded. Readback/capture
costs remain included: this observed run is not an off-observer performance
sample. Its host interval p99 is 71.6 ms, so it cannot establish smooth delivery.

## Early human validation and remaining scope

The owner preview is prepared separately, windowed with normal audio and a
short local checklist. Preparation does not open an application or change an
existing owner profile. Settings persist in that new private profile. Prepared
launches reuse the fully checked recipe identity and rehash frozen artifacts;
they do not rerun the static compiler on every double-click. Legacy prepared
profiles retain their original full-validation path.
The fresh prepared-profile check completes in 0.53 seconds without launching.
The retained shortcut is `owner-preview-01/PSP XMB.lnk`; six owner checks remain
unverified in its local `OWNER-CHECKS.md`.

Four preparation-validation tests reject altered source, executable, builder,
overlay, receipt and validation/history identities. Two existing content-report
tests retain their changed/repeated-image and malformed-receipt checks. Actual
wrong-backend and wrong-CPU headless processes both exit 2 before firmware boot.

The native/accelerated candidate remains experimental: general GE pixel/VRAM,
ownership, callbacks/completion, inherited HLE/LLE qualification, original-cadence
desktop presentation, input/audio/A-V and broader model behavior remain open.
Human observations are unverified until supplied. Existing failed reference
comparisons are preserved; no rendering tolerance or product gate is passed by
these pictures or cost measurements. No GoW optimization package was applied.

Private receipts, captures, frozen sources and builds are retained under
`G:\Temp\Codex\psprecomp\xmb-native-frame-20261028`. The checkpoint there preserves
the five pending GoW GE files and four unrelated SysMem/ThreadMan files. Retain
that evidence until replacements are validated; remove only known disposable
scratch. Firmware, images, generated CPU bodies and executables remain private.

## Reproduce

Use `tools/pspref/xmb_live_overlay.py --indexed-dispatch --frame-backend d3d11`
with the existing complete AOT base and the exact applied prior overlay. Build
with `xmb_build.py`; select `--frontend desktop` for the owner preview. The
separate portable selection is `--frame-backend software`.

`xmb_cost_probe.py` derives graphics from the frozen build receipt. Use the
retained foundation, RTC, metadata and websocket inputs with `--recording off
--services off` for cost; add `--captures --content-observations` for the separate
observed route. `prepare_xmb_preview.ps1` creates the persistent profile/shortcut
without launching; consult the retained commands and structured receipt for
exact input/build identities. Do not compare observed and observer-off samples
as equivalent performance workloads.
