# Bounded Registry handle contract

Two fresh original/native comparisons match 14 sequential operations through
the actual native Kernel dispatcher. Each includes all 328 bytes of a caller
window before and after every call, saved ABI state and return continuation.
Both comparisons catch a deliberately wrong Close result and corrupted Open
output. A changed backing file is rejected before building the native fixture.
The [receipt](reference-results/REGISTRY-NATIVE-CONTRACT-20261023.json) pins
inputs, source, builds, reports and individual cases.

The original owned Registry PRX runs on the bounded Allegrex reference with its
declared HLE dependencies. Five successful empty-root mode-2 Opens all return
handle `0`. The Close sequence behaves like references to that shared value,
including a successful Close using an older numeric alias while other Opens
remain live. Double, forged and exhausted Close return `0x80082715`. Open with
mode `0x7fffffff` returns `0x80084e27` and preserves the output sentinel. Its
conditional Close is skipped: 15 planned operations mean 14 invoked calls.

The native candidate adapts Nakagawa's service boundary into the existing
Kernel. Its reference-count model matches the observed sequence; this does not
identify the firmware's private representation. It retains owned backing-image
bytes in Kernel-owned host storage. It does not yet parse the Registry tree or
qualify category contents, persistence, corruption handling, other names/modes,
caller classes, callback order, timing or guest allocation accounting.
Returns, supplied arguments and observed caller bytes match exactly; private
ABI setup and continuation addresses are preserved within each domain. The
reference uses one provider domain; the native build uses one existing
Runtime/memory/allocator/UID/scheduler domain.

Select this separate GPL candidate with `build_family.py --registry-family`.
All 19 host objects are rebuilt together, with full license and upstream notices
copied alongside the build. Default derivation produces the identical retained
Kernel source/header bytes. Strict targets do not link this component. See
[provenance](../tools/native_kernel/REGISTRY_NOTICE.md) and
[reproduction](../tools/pspref/registry/README.md). Release distribution remains
a separate validation scope.

The rebuilt closure also passes the existing 35-call allocator and 15-call
uncontended mutex comparisons, retaining their original wrong-result
rejections. The original Registry helper-corruption and guarded I/O handoff
negatives still reject, and the default helper bytes remain unchanged.

The default Registry-family consumer retains its VSH-role qualification guard: it
returns zero from all three initializers, then stops at Registry Open after
8,650 instruction fetches. A separate worker-caller candidate now covers the
consumer's requested `0x00104000` profile. See the [worker-caller result](REGISTRY_WORKER_CALLER_RESULTS.md)
and [receipt](reference-results/REGISTRY-WORKER-CALLER-20261023.json).

In that profile, two original-reference/native pairs match 14 invoked
operations; each original run has 8,417 API instruction witnesses and one
conditional skipped Close. Both pairs catch wrong Close results and wrong Open
outputs. The original Registry PRX uses pinned HLE ThreadMan, which naturally
normalizes the requested attribute to `0x00105000`; the native comparison
child retains `0x00104000`. Both use their own scheduled child stack. These are
private setup differences and are not compared as equivalent ThreadMan
behavior. The worker candidate's exact-attribute permission and mapped-RAM
range are comparison-only; they do not establish general Registry permission
semantics or original ThreadMan attribute inheritance.

The genuine VSH consumer under the worker candidate returns zero from its
three initializers and from Registry Open, then reaches `/CONFIG/SYSTEM` at
`sceReg` NID `0x1d8a762e` and stops because that import remains unsupported
(8,657 instruction fetches). It has not rendered or navigated an XMB frame.
The default control stops before Open returns. Raw control reports vary in
host-clock values and later arguments; no byte-identical replay claim is
made. There is still no canonical replay, XMB frame/navigation, game playtest
or product-performance pass from this work.
