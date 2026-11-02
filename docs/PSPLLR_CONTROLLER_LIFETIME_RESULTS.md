# Original Controller owner lifetime

November 2, 2026; Source50 / `beads-tud.30.17.28`, stacked on PR38
`cd33d78364845aa0a6cbe47c209ad68cc9674321`.

The maintained original-library Controller could load and start successfully
after an explicit unload, then fail to complete its next input read before the
fixed five-guest-second fixture timeout. The same SDK caller completed on the
native default. This change repairs the original provider's owner lifetime;
native Controller HLE remains the normal build selection.

## Repair

Explicit module cleanup retires the selected owner's timer, queued transport
work and scoped interrupts while its UID and code still exist. The old UID
remains bound through bridge unexport, then clears before code is freed. Generic
object-pool destruction and serializer reconstruction do not trigger this hook.

A guest reload at `flash0:/kd/ctrl.prx` admits only the existing exact owned
11,706-byte image, SHA256
`db368fd34a5ccdcdf64a4f233a8fd8892dbe53af2c3e931656af044c44d81459`.
It binds the newly allocated real UID before scoped import resolution; failed
loads roll back provisional ownership. A duplicate live owner and a different
image reject explicitly. The common loader also initializes its returned magic
before the existing truncated-input rejection. Firmware bytes are not included.

Current-build state handling accepts an unloaded original provider with UID0
only when its transport is empty. Native states still require UID0. No old-state
migration, live backend switch, native fallback or second kernel is introduced.

## Actual controls

Both fixed builds compile successfully. Original PE SHA256 is
`abed4186629c5e6ec604eb8741b4f05f11524fba054483872d31e2bb3aed8c1d`;
native PE SHA256 is
`ba686216bc93423f193fbc61e55e9b0a937878951195332848f44316ef0a6950`.
The retained Source34 original build reproduces the failure with the same
SDK02 ELF used for the successful candidate comparison.

| Control | Observed result |
|---|---|
| Original unload/reload | Actual Ctrl UID275 unloads; querying it returns `0x8002012e`. The exact image reloads as UID301, starts with status0 and completes positive read1/negative peek1, both ABI0. |
| Unloaded current-build state | Existing save/load restores the exact report, guest time and paused PC while unloaded; genuine reload and sampling then complete. |
| Duplicate and Vblank interval | Live duplicate load returns `0x80020139`. Sampling cycle switches to0; the SDK waits25,000us while unloaded before a successful reload/read. |
| Different owned-copy image | Same-size modified input returns `0x80020148`, leaves no new owner and does not attempt a read without a service. |
| Four-byte truncated ELF | Returns `0x80020130`, leaves no new owner and does not attempt a read without a service. |
| Native sampling control | All1,448 report bytes equal the retained same-SDK native baseline, including six initial rows and the final read/peek. Native has no original module and skips original teardown. |

The original successful lifecycle cases preserve guards and ABI sentinels.
Eight captured SDK J/NOP stubs per successful original run target the queried
old/new original Ctrl text, rather than a native read-buffer bridge. The SDK
initializes its own buffers and register sentinels; observers do not inject
guest memory/register values or force UIDs. Positive fixtures are deliberately
terminated while paused at completion. Negative fixtures stop at the actual
failed-load return. These are functional checks, not timing benchmarks.

The committed finite SDK caller is in
[`tools/pspref/controller/lifecycle`](../tools/pspref/controller/lifecycle/).
[Structured evidence](reference-results/PSPLLR-CONTROLLER-LIFETIME-20261102.json)
pins builds, raw reports and the existing affected-XMB route.

## Scope

The original library has no `module_stop` export. The adopted ModuleMgr's Stop
returns0 without changing the caller's status sentinel; this does not prove
Sony kernel stop semantics. Actual UIDs differ (275 to301), so exact UID reuse
is unqualified. A pending100us Syscon-packet overlap, active queued-state restore,
physical-device timing, general GPIO coexistence and independent kernel behavior
remain unqualified. Native and original input extensions differ in reserved/
right-stick bytes; no broad full-buffer equivalence is inferred from the paired
initial software-input cases.

The affected owned XMB route passes with the fixed original selection: Saved
Data Utility, return to Game, Video/Memory Stick and return to Game. All five
actual framebuffer captures receive root visual review. The live bridge targets
the original Ctrl body; current-build measure/write/verify and four actual
controller down/up witnesses pass. The existing route deliberately terminates
its owned process to check retained debugger context; this is not a normal-exit
or cadence claim. It uses a fresh private profile and remains hidden/muted.

This closes one maintained-counterpart lifecycle defect after its consumer and
review gates. Broad H4/H6, other media/service counterparts, the overall burndown
and final release remain open. Existing private packages, owner visuals, accepted
MMX CPU residual and all held work remain preserved.
