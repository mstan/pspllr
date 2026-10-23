# Native RTC registration contract

The selected native family matches eight original RTC Register/Unregister calls
in two fresh pairs. All calls use the actual native import dispatcher on a
naturally scheduled child in the existing Kernel domain. Registration records
one pending notification with argument zero; removal clears the registration
while preserving that notification. Invalid/wrong-type registration and
invalid/duplicate removal match their observed errors.

The comparison maps only opaque worker/callback UIDs. It checks arguments,
results, both callback objects and the logical RTC slot before/after every
call, order, owner identity and return ABI. Three separately linked handler
objects inject a wrong return, omit notification and clear pending on removal;
all are caught by effects, without using a fault label as evidence. Root rebuilt
all 20 header-dependent objects and reproduced the pair and rejection cases.
The default and four legacy family derivations remain byte-identical.

This is a conditional RTC contract. The [original reference](RTC_CALLBACK_REFERENCE_RESULTS.md)
executes owned RTC instructions with declared HLE providers and callback input
objects. It does not qualify original ThreadMan or device timing. Native callback
creation supplies typed fixture inputs in the same Kernel UID domain; callback
lifetime, delivery and owner-exit cleanup remain open. Native and reference
private attrs/K1/GP/layouts are recorded, not forced equal. Original RTC module
startup effects outside the tested registration state are not paired.

The selected family stops on direct Notify, Delete and CheckCallback, including
an empty Check. Duplicate RTC registration, cross-owner registration and overflow
also stop. The complete implementation and notices are public; rebuilding does
not require the historical private prototype. Existing retained implementations
and strict build isolation are preserved.

The genuine PAF/common-util/VSH consumer still completes all three initializers
and reached Registry calls. It now returns zero from RTC registration and stops
at `sceVshBridge::0xDB7C3D5A` after 8,833 fetches. The retained family control stays
at RTC registration after 8,801 fetches. This consumer run is exploratory: the
callback input and inherited Power callback provider remain qualification gaps.
There is no XMB frame, navigation, full-prefix qualification or performance pass.
It uses the retained software GE; no GPU candidate or full game was launched.

[Structured evidence](reference-results/RTC-REGISTRATION-CONTRACT-20261023.json)
pins the builds, two pairs, mutations, control and 110 root checks.
[Reproduction commands](../tools/pspref/rtc/README.md) build the selected family
and execute the comparisons. Next batch the reached callback/bridge providers;
keep full game playtests suspended as requested.
