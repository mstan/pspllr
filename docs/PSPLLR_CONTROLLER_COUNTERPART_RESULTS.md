# Build-selected original controller through owned XMB

November 1, 2026; Source34 / `beads-tud.30.17.17`, over PR31
`a589075798b36b6691577c48dd37111a68beed00`.

Native controller HLE remains the default. `pspllr_xmb.py
--controller-backend original-library` selects the admitted original Ctrl
frontend at build time. The optional session field must match the compiled
choice; it cannot enable live switching. The original selection requires the
private 11,706-byte `flash0/kd/ctrl.prx`, SHA256
`db368fd34a5ccdcdf64a4f233a8fd8892dbe53af2c3e931656af044c44d81459`.
Missing or different input rejects before core startup; no native Ctrl fallback
is supplied. Firmware bytes are not repository contents.

## Runtime boundary

Original code owns sampling, the ring/latch and waiting reads. Both selections
use one raw host-input state and the adopted memory, UID, kernel and scheduler
domain. The original selection excludes native `sceCtrl`/`sceCtrl_driver`
dispatch and the direct-native `sceVshBridge:C6395C03` row. That bridge import
binds the owned original positive-read body; initial/reimport, later export and
unexport resolution all preserve its ownership.

Native lower providers implement only the admitted Ctrl's reached profile:
Syscon packets 7/8/0x33, real queued completion into original callbacks, a private
functional system timer backed by a real kernel VTimer UID, and owned kernel
Vblank slot 30/19. Callback GP/context and normal user-slot restrictions are
preserved. Native sampling does not populate a competing guest ring.

Packet formatting derives from pinned Jpcsp MMIOHandlerSyscon at
`cd20cf312b358b4260f26f6754f9c62926c70ba6` with its GPL-3.0-or-later attribution.
The transport declares 100us completion, fixed 0x13 reference status and the
admitted 1/48 timer prescaler profile. These do not establish physical Syscon,
power-status or hardware timer accuracy. The optional DECI2 operations query
returns null because this profile has no registered debug driver. Bindings are
scoped to the admitted Ctrl UID; global unsupported kernel aliases are retained.

## Actual final-source checks

Both final headless builds have 45 frozen source files. Only the selected
controller header, bridge table and entry selection/report text differ between
them. The same authored SDK caller executes six phases: press/release, digital
and analog modes with neutral axes, positive read/negative peek, zero and
5555us sampling cycles. Typed results, preserved-register masks, outer guards,
buttons and neutral axes agree. Timestamp and padding equality is not claimed.

The original run executes 119 Vblank callbacks, 179 timer callbacks returning
-1, 298 completion/sampler calls and six positive reads. Native Ctrl frontend
calls are zero, versus 24 in the native run. Profiles have no drops/saturation.
Both fixtures are intentionally terminated while paused, not natural exits.

The final original selection also passes the existing owned XMB route: Saved
Data Utility entry, return to Game, Video/Memory Stick and return to Game.
Four input down/up witnesses and five real captures are retained. The live
bridge stub `488a000a00000000` jumps to owned Ctrl `0x08022920` (`base+0x1b20`).
Measure/write/verify serializer consistency passes; VSH save/load remains refused.
The prior wrong Sony-bridge target is retained as the actual failure control.

Missing-original-image and incompatible-native-selection controls both reject
with exit2 and their expected diagnostics, preserving fixture/session/ELF bytes.
Input and consumer results receive independent review and root reproduction;
publication and exact remote readback remain required before advancement.
[Structured evidence](reference-results/PSPLLR-CONTROLLER-COUNTERPART-20261101.json).

## Remaining scope

This qualifies the reached software-input/frontend and headless XMB contract.
Analog movement, broader errors/latches, queued-state restoration, module
unload/UID reuse, unrestricted GPIO coexistence, physical controllers, hardware
timing, a new original-backend window handoff and performance remain unqualified.
Native lower services are not relabelled original/LLE. No full kernel, hardware,
whole-family or catalogue-row closure is claimed; catalogue counts are unchanged.
Existing native XMB/MMX owner visuals, accepted CPU residual and packages remain
preserved. PLAN alone selects the next item after the required remote gate.
