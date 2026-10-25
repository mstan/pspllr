# Counter-disabled XMB cost diagnostic

The first controlled batch identifies native execution as the next performance
lead. The unchanged original CPU route takes 11.88 host seconds; the previous static
native CPU route takes 44.93. Process CPU rises from 25.42 to 59.39 seconds.
This is a slowdown to investigate, not a performance acceptance.
The subsequent [entry lookup improvement](XMB_NATIVE_DISPATCH_RESULTS.md)
reduces native route duration to 13.49–13.69 seconds while retaining the exact
sampled state and instruction coverage. The table below preserves the initial
baseline; it is not the current indexed build's cost.

The later [bounded RGB-content observation](XMB_CONTENT_COST_RESULTS.md)
separates changed images from repeated boundaries and measures observer and
main-loop wall costs. Its fresh on/off samples retain substantial host timing
variation; they do not establish a desktop performance or aggregate overhead
pass.

| CPU / diagnostics | Route host seconds | Process CPU seconds |
|---|---:|---:|
| Original interpreter, recorder absent | 11.881 | 25.422 |
| Static native, recorder absent | 44.925 | 59.391 |
| Static native, live recorder on | 44.970 | 58.906 |
| Static native, live recorder off | 44.757 | 57.859 |

All four fresh runs use identical producer bytes, observed RTC and filesystem
metadata, software rendering at native resolution, 222 MHz guest time and the
canonical button schedule. Instruction profiling stays disabled. There is no
screenshot readback or repeated CPU stepping after the initial debugger resume.
Each completes the configured 24-second guest route and reports 1,380 flips;
those flips are not distinct-content frames or host presents. The TCP gateway
is not running; bounded WebSocket status sampling remains approximately 2 Hz.

The live on/off pair differs by about 0.5% in host duration, with one sample per
condition. That does not qualify overhead statistically, but it does not explain
the roughly 3.8-fold native route duration. Specific dispatch/helper costs and
exclusive CPU/GPU/I/O attribution remain open. Keep native execution and test a
cheaper entry lookup into the existing compiled groups, preserving their guards,
instructions and original timing boundaries. Require the existing six full-state
comparisons and fresh cost controls before adopting the change.

These are unpaced headless diagnostics, on a Ryzen 7 9800X3D with affinity
`0xF` (four of 16 logical CPUs). They do not establish desktop pacing, fresh
frame cadence, input latency, audio quality or end-user CPU use. No new visual
acceptance is claimed from this run; the canonical route's earlier visual and
CPU/RAM comparisons remain separate evidence.

The [structured receipt](reference-results/XMB-COST-DIAGNOSTIC-20261024.json)
pins the four runs and the initial failed observer. The first observer mistook
the debugger's all-zero shutdown state for a clock change. The corrected probe
requires actual process completion and a completed guest-time record. Its
duration ends at a process-wait timestamp, avoiding client poll/timeout delay.

Reproduce with fresh outputs, the retained foundation and paired inputs:

```powershell
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
python -X utf8 -B tools/pspref/xmb_cost_probe.py --build-receipt <headless-build>/receipt.json --foundation-receipt "$old/interpreter-route-01/receipt.json" --rtc-reference "$old/coverage-reference-04/receipt.json" --metadata-input "$old/coverage-reference-06/input-metadata.json" --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --recording <absent-or-on-or-off> --output <fresh-diagnostic>
```

Use `absent` for the original `xmb-aot` builds and `on`/`off` for `xmb-live`.
Preserve the original CPU reference and portable renderer throughout optimization.
