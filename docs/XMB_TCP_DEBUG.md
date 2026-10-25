# Native XMB TCP diagnostics

`beads-tud.30.15.1` owns this part of the active goal in [PLAN.md](../PLAN.md).
This is developer instrumentation for the existing native CPU + borrowed-HLE
XMB, using the same CPU/memory/allocator/UID/scheduler domain. It is not another
kernel, an independent LLE reference or a performance qualification.

The server uses the PSXRecomp newline-JSON convention and forwards bounded
requests to the existing WebSocket debugger. Attachment requires the exact
native process ID and owned VSH path. It never launches an emulator itself.
The first actual native run verified identity and disabled instruction counters
but rejected running screenshots: the inherited screenshot API requires CPU or
GPU stepping. That failed record is retained. The live overlay instead reads
the displayed PSP framebuffer at its normal render boundary, without pausing.
The next native run captured utility entry/return and Video/Game navigation,
with real input press/release broadcasts and disconnect cleanup.
Three fresh live-build routes now capture those operations. The final run also
rejects an actual incorrect-PID attachment and keeps health plus retained CPU
context available after deliberate loss of its own native process. Twenty-two
adversarial transport checks pass. One new full-state CPU route matches the
retained interpreted reference at all six checkpoints, including 32 MiB RAM,
without a tolerance change; native instruction coverage is unchanged.
The [structured milestone receipt](reference-results/XMB-TCP-LIVE-DEBUG-20261024.json)
pins the builds, transport checks, raw routes, images and remaining scope.
Both headless and desktop live builds compile; the desktop build has not been
launched. Restoring the private checkout now preserves raw Git bytes, including
leading blank lines, and passes its exact-source checks.

## Protocol and commands

The listener binds only `127.0.0.1`. One UTF-8 JSON object and newline per request
and response:

```json
{"id":1,"cmd":"ping"}
{"id":1,"ok":true,"identity":{},"latest":null}
```

Failures return `id`, `ok:false` and `error`. IDs are integers or strings up to
64 characters. The implementation bounds clients (8), queued upstream requests
(32), request bytes (64 KiB), response bytes (4 MiB), status history (4,096) and
transport/input events (2,048). A partial line has a two-second deadline; idle
clients expire after 15 seconds. Slow sends and upstream round trips have
deadlines. `ping` and cached history remain available during upstream stalls.

| Command | Parameters | Result / boundary |
|---|---|---|
| `ping`, `status` | None | Cached guest progress, expected build/process identity, verified-connection flag, observation age, pending input and last error |
| `build` | None | Frozen executable/build identity and native selection; live retirement totals are not collected with profiling disabled |
| `history`, `events` | `count` 1..256, optional `after` sequence | Bounded retained observations, eviction/gap metadata |
| `frame` | None | Cached CPU/render boundary, including GPR/PC/HI/LO context; available after the upstream stops responding |
| `live_frames` | `count` 1..256, optional `after` sequence | Native boundary ring; carries guest time/ticks/clock, vblanks/flips, button state and explicit capture cost |
| `live_config` | Boolean `enabled` | Enable/disable boundary recording for overhead comparisons; changes host instrumentation only |
| `services` | `count` 1..256, optional `after` cache sequence | Retained dispatch entry/exit records, native/cache gap and eviction metadata, filter epochs and omission counts; stays available after core loss |
| `services_config` | Boolean `enabled`, optional `exclude_nids` array of at most 32 distinct u32 values | Explicit opt-in on a capable build; native acknowledgement required; no guest operation is skipped |
| `set_input` | Button-name array `buttons`, `duration_ms` 20..2000 | Lease tied to this connection; expiry/disconnect/explicit clear release it |
| `press_input` | `button` name, `frames` 1..4 (default 2) | Running core required; existing controller counts guest vblank samples; response arrives after release; exclusive with a held lease |
| `clear_input` | None | Clear this client's lease; another client's input remains owned by that client |
| `screenshot` | None | Native-resolution PNG URI from the displayed PSP framebuffer at a running render boundary; explicit readback/encode cost is recorded |
| `threads`, `modules` | None | Existing CPU-thread debugger observations |
| `get_registers`, `native_profile` | None | Existing coherent debugger queries; reject unsupported running boundaries rather than implicitly pausing or enabling profiling |
| `gpu_stats` | None | Existing next-flip statistics, with their original limitations |
| `read_ram` | Integer `addr`, `len` 1..65536 | Main RAM only, bounded to `0x08000000..0x09ffffff`; ordinary running reads are not atomic whole-system snapshots |
| `server.stop` | None | Stop this TCP server after acknowledging; does not shut down the emulator |

Input release is acknowledged separately from acceptance. If the backend is
unreachable, the lease remains explicitly marked `release_pending` and cleanup
retries. A failed release is never reported as success. Reconnecting verifies
PID/path before clearing overrides. Normal keyboard/controller ownership is not
qualified by this developer automation interface; use isolated test profiles.
Use `press_input` for deterministic menu steps in an unpaced core. A host-time
hold can trigger repeat when emulation becomes faster. If a timed completion is
uncertain, raw release is retried and `input_fault` blocks later input until a
fresh isolated core is started; it cannot silently overlap a pending timed release.
The current 26 transport checks cover this failure path. Three final indexed
routes use four-sample pulses and actual controller-frame down/up observations;
[visible label checks](XMB_NATIVE_DISPATCH_RESULTS.md) reject an earlier Music
capture that the packet-only route had accepted as Video.

There is no arbitrary memory/register write command, automatic CPU pause or
instruction-profiler enable command. [Bounded service history](XMB_SERVICE_HISTORY_RESULTS.md)
now records actual dispatch boundaries without that profiler. Dispatch exit can
observe another scheduled thread and is not a qualified guest API return or
completion. The [menu inventory](XMB_MENU_INVENTORY_RESULTS.md) remains partial;
existing detailed profiler captures remain separate evidence.

## Native frame recorder

`xmb_live_overlay.py` composes the frozen static CPU overlay with three additions:
a bounded native header, debugger query handlers, and normal render-boundary
calls for the desktop and headless frontends. The generated native instruction
bodies, interpreter, original cycle logic and existing HLE implementation remain
unchanged. Original and software-renderer builds remain available.

The native ring retains 4,096 boundary records. Queries copy at most 256 rows
before serializing. The capture slot retains at most one pending/completed
image. PNG conversion crops full-stride rows explicitly to 480x272; no debugger
PNG file or guest framebuffer is fabricated. No continuous image readback is
performed. Explicit capture frames carry `captureNs` so they can be separated
from normal performance samples.
The optional `--indexed-dispatch` build selection also replaces the host lookup
into compiled groups. [Its comparisons](XMB_NATIVE_DISPATCH_RESULTS.md) preserve
all instruction bodies, guards, timing and measured native coverage.

Boundary counts, dirty flips and guest vblanks are not distinct-content frames,
host presents or a latency/performance pass. Running CPU status is approximate;
retained boundary registers describe that boundary, not the current instruction.
The Python gateway uses `perf_counter_ns`; native timestamps use `steady_clock`.
Latency work must first verify that capture timestamps lie inside causal Python
request/response brackets. Coarse Windows `monotonic` timestamps from early
transport evidence must not be used for fine latency comparisons.

## Reproduction

Use the retained pinned inputs and fresh output directories. Keep the live
overlay applied for a compatible build batch, then restore the checkout. Do not
touch an owner's running installation/profile.

```powershell
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
$work = 'G:/Temp/Codex/psprecomp/xmb-native-hle-20261024'
python -X utf8 -B tools/pspref/xmb_live_overlay.py --source-root "$old/source-build/checkout" --base-overlay "$old/source-build/coverage-overlay-03/receipt.json" --output <fresh-live-overlay>
python -X utf8 -B tools/pspref/xmb_build.py --source-root "$old/source-build/checkout" --overlay <fresh-live-overlay>/receipt.json --frontend headless --output <fresh-live-build>
python -X utf8 -B tools/pspref/xmb_live_overlay.py --source-root "$old/source-build/checkout" --restore-overlay <fresh-live-overlay>/receipt.json
python -X utf8 -B tools/pspref/xmb_debug_validate.py --build-receipt <fresh-live-build>/receipt.json --foundation-receipt "$old/interpreter-route-01/receipt.json" --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --output <fresh-validation>
```

The validation launches a fresh hidden/muted headless native XMB, starts the
actual TCP CLI, verifies the initial profiler is disabled, explicitly resumes
the initial boot stop, drives a bounded menu route, records real screenshots
and input broadcasts, checks cleanup, and terminates only its own children.
It freezes the producer tools alongside each run. It does not establish normal
desktop pacing, audio quality or independent LLE/HLE equivalence.

To attach the server to an explicitly selected isolated debugger-enabled process:

```powershell
python -X utf8 -B tools/pspref/xmb_debug_server.py --build-receipt <live-build>/receipt.json --websocket-wheel <pinned-wheel> --expected-pid <native-pid> --expected-vsh <private-nand>/flash0/vsh/module/vshmain.prx --upstream-port <websocket-port> --port 4390 --output <fresh-server-evidence>
python -X utf8 -B tools/pspref/xmb_debug_client.py --port 4390 ping
python -X utf8 -B tools/pspref/xmb_debug_client.py --port 4390 screenshot --png <fresh-image>.png
```

For structured input, import `Client` and keep its connection alive, or use
`--request-file` with a JSON object such as
`{"cmd":"set_input","buttons":["left"],"duration_ms":150}`. The one-shot CLI
holds the connection through that duration and then clears input. This avoids
Windows shell quoting of JSON arrays.

`python -X utf8 -B tools/pspref/xmb_debug_server_test.py` exercises transport and
lifetime failures using an authored backend. Those tests do not execute or
qualify firmware/HLE. Native execution evidence is recorded separately.

The optional [headless content/cost report](XMB_CONTENT_COST_RESULTS.md) compares
all displayed RGB bytes at normal render boundaries and records bounded timing
observations. It is separate from the live register ring and stays disabled
unless explicitly requested in a capable build. Neither report's boundary
count proves host presentation or semantic input latency.
