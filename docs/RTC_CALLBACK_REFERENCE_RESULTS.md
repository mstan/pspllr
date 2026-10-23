# Original RTC callback reference

The bounded reference executes the owned RTC PRX initializer and eight
Register/Unregister cases on a scheduled emulator thread. The tested RTC
exports execute original guest instructions. Imported dependencies and the
callback objects are supplied by pinned HLE providers; this does not qualify
original ThreadMan, callback delivery, device timing, or a full firmware boot.
The later [native registration pair](RTC_REGISTRATION_RESULTS.md) matches the
eight supported calls under those declared inputs. The selected exploratory
consumer reaches the bridge callback import; there is still no XMB frame.

The worker owns both callback input objects. Valid registration returns zero,
stores that callback identity, and requests one notification with argument zero
before returning. Removal returns zero and clears the RTC registration while
leaving the pending notification count at one. Forged and wrong-type
registration return `0x80000100`; duplicate and forged removal return
`0x80000025`, preserving the observed callback and RTC state. A second callback
can be registered after the first registration is removed. The authored
return-zero callback leaf is never executed in this batch. Duplicate registration
is excluded because its pinned Syscon alarm-query dependency is a constant-zero
unimplemented provider.

The reference uses the existing scheduled Java instrumentation and one provider
memory/UID/scheduler domain. Its historical internal bridge class name is kept
for builder compatibility. The helper verifies each authored instruction and
observes real caller continuations, CPU identity, thread identity and return ABI.
The actual helper marker PC is distinct from the runtime CPU object's stale PC.
The RTC witness covers `text_start + 0x46f0` through `+0x4760`; the runner and
Java fixture check this 112-byte range against the original PRX load headers
and the loaded data/BSS segment. It does not sample adjacent module memory.
Opaque IDs and private layouts are observations, not required native layouts.

The HLE dependencies are explicit. Syscon scratchpad and clock/alarm values are
fixture environment inputs, not measured PSP reset or clock state. Initializer
providers store RTC handler pointers, the Syscon alarm callback and alarm value,
and write SysEvent handler fields. The pinned SysEvent implementation does not
establish a working event-dispatch list. The SysMem HLE UID lookup supplies a
dummy control block with permission attribute `0x00ff`; it is not original UID
permission evidence. Provider notification state is witnessed, but original
ThreadMan creation, callback scheduling and lifetime still require their own
counterpart. No callback input owner or RTC private state is forced into place.

The expected-negative cases reject a denied WriteAlarm provider before its
method executes, a corrupted helper word before callback creation or original
exports, and an invalid policy NID before guest execution. Earlier initializer
effects precede the WriteAlarm rejection; the test makes no rollback claim.
A successful negative receipt requires the matching structured error, expected
process exit and no timeout. Every run uses fresh G: storage, muted output,
hidden UI and fail-closed graphics-entry fences. No GPU, game or PSP hardware
runs are part of this reference result.

The [structured evidence](reference-results/RTC-CALLBACK-REFERENCE-20261023.json)
pins sources, original PRX identity, provider dependencies, reports, traces and
root rejection checks. [Reproduction commands](../tools/pspref/rtc/README.md)
cover the positive batch and all three expected negatives. All strict and
product gates remain unchanged; original callback object/lifetime behavior
and reached bridge/Power providers remain open.
