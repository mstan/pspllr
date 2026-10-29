# PSPLLR native window host

October28,2026. PLAN A1; `beads-tud.30.17.1`, stacked on the independently
validated [entry PR2](https://github.com/mstan/psprecomp/pull/2), head `edd90bf`.
[Structured evidence](reference-results/PSPLLR-WINDOW-HOST-20261028.json).

The build-selected Windows host extends the native PSPLLR session entry over
the same explicitly adopted core domain. It owns the window, focused input,
audio-output lifecycle and frame presentation without linking donor application
navigation. The actual native build succeeds; it has **never opened a window or
run a game**. Interactive observations, audio/A-V and performance remain
Unverified. The prior headless09 game witness does not validate this new host.

`game_overlay.py --owned-window` implies `--owned-entry`, retaining the accepted
`aot-with-residual` CPU policy and unchanged68,550 static sites. Build with
`xmb_build.py --frontend windowed`. This selection produces `PSPLLR.exe` through
the adopted internal headless project, with an explicit `windowed` receipt
identity. The headless automated runner rejects this frontend before launching;
the owned window cannot masquerade as a muted/headless route. Legacy
headless/desktop selections and retained builds remain available.

| Boundary | Implementation and supported behavior |
|---|---|
| Entry | The same bounded typed session and input/output alias protection; fixed D3D11, accepted CPU policy and native-adopted services; unavailable LLE rejects |
| Window | Owned Win32 class and `PSPLLR` caption; fixed960x544 client, normal window, close/minimize controls, no inherited fullscreen or donor menus |
| Presentation | Copy the completed display into the D3D11 backbuffer and present each completed frame; preserve the adopted GPU/core lifecycle and enable normal pacing |
| Keyboard | Foreground window messages: arrows=dpad; X/Z/A/S=cross/square/circle/triangle; Q/W=L/R; Enter=Start; right Shift=Select; I/J/K/L=analog |
| Controller | Optional XInput slot0, standard face/shoulder/dpad/Start/Back mapping and left-stick dead zone; poll only when the owned window is foreground; actual device ownership remains Unverified |
| Focus/exit | Release owned buttons and neutralize analog on focus loss/disconnect; close requests stop the same core, then join audio and destroy the owned window |
| Audio | Unchanged adopted PPSSPP/Dolphin `StereoResampler`; PPSSPP `WASAPIContext` with an explicit null-enumerator startup guard; normal default endpoint/volume, no donor UI/background music; backend joins before resampler release |
| Failure | Reject unsupported backend/service/input selections before lifecycle; D3D11 initialization errors return a PSPLLR error without a donor fallback dialog/restart; audio initialization failure is explicit |
| Domain | Existing CPU/memory/kernel/UID/scheduler remains the sole guest authority; the window/audio queue is host presentation infrastructure |

The window appears only after successful guest boot. Keyboard and controller
state merge at one host boundary; losing focus clears remembered keys and
releases the previous owned guest buttons. An Alt-modified key release cannot
leave its ordinary key stuck. Alt+F4 retains the Windows close path. The
initial and reboot boot loops process messages without polling controller
hardware or touching guest controls before initialization.

The window session permits zero debugger/guest/wall fields to mean disabled or
unbounded. A nonzero debugger port uses the start-running form, so the owner
does not need an automation client to begin. Scripted button input is rejected
to avoid competition with interactive input. Explicit screenshots/audio dumps
retain the entry's input-preservation checks. Appended INI settings cannot
enable JIT, alter the declared HLE module group, leave this handoff muted or
start an unsolicited audio dump. This remains inherited donor-default service
policy; coherent HLE/LLE counterparts are A3/A4, still open.

Root57 focused host methods pass with no skips. New compiled checks use the
actual emitted entry and pinned gason parser with an explicit lifecycle spy;
actual input/event functions with synthetic messages/pad state; actual
per-frame GPU copy/present code with ordered spies; actual audio forwarding,
conversion and clear functions with a resampler spy; and the actual post-INI
policy/error blocks. No window, endpoint or controller device is opened by
these tests. They establish host boundary behavior, not actual presentation,
audibility, input isolation in a running game, cadence or LLE agreement.

Fresh review rejected initial12/head `4b22016` for A1-W1. The adopted audio
constructor can return with a null endpoint enumerator after COM creation
fails; its initializer then dereferences it. A device-free control executes
the actual pinned constructor/full initializer with failed COM creation and
catches `0xc0000005`. Root reproduced the fault. The repair explicitly returns
an error before any endpoint access for both default and named requests. This
WASAPI failure guard is an adaptation, not an unchanged donor component or an
actual audio-device qualification. Root57 methods and31 admission probes pass on rebuilt13; the same validator must recheck the repair before PR.

The real built executable passes31 admission-only probes, including its owned
description, donor CLI rejection, unavailable LLE, malformed/batch/NUL input,
output/input aliases and interactive script/backend conflicts. All reject
before core/GPU/audio startup, preserving isolated dummy image/config/session
bytes. The reserved native build takes40.640seconds; this is a build cost,
not runtime performance. The constructor/initializer failure regression also covers both default and named endpoint requests. No gameplay route or visible launch is added.

The retained `prepared-window-13` bundle contains a typed unbounded session,
fresh empty memstick/NAND and isolated app/temp/cache directories, a
capacity-reserved launch script, controls and per-check Unverified observations.
It points to the owned ISO without modifying/copying it. Its launch script is
prepared for a later explicit owner launch and has never executed. No existing
owner profile, native save, XMB or GoW session is reused or disturbed.

The pinned PPSSPP revision remains
`31e94fcf68e55d4794e436236dfcde10c817c0fb`; compiler donor remains
`ef886b037bf936921835f563e03008dea87dfa3e`. New selected audio/input sources,
generated host, project and D3D11 error adaptation are frozen in the private
overlay/build receipts. Original donor notices are retained. The installed
candidate is private build evidence, not a distribution/license clearance or
finished product. The portable headless implementation remains available;
this interactive adapter is Windows-only and rejects unsupported hosts.

A1 interactive qualification, A3/A4, the37-row optimization catalog, matched
per-consumer performance, broader mechanics/progress saves, final LLE
comparison and reviewed delivery remain open. The accepted capture07 coverage
stays99.839769% native/0.160231% interpreted, scoped to that route; no further
CPU conversion or new coverage percentage is claimed.
