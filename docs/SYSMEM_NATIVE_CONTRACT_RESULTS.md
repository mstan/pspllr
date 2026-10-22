# Original SysMem / native Kernel contract

The first bounded allocator/lifetime contract passes in two fresh reference
contexts. Each run executes 35 original-firmware calls and seven caller payload
checks, then compares the same operations through GoW's actual native Kernel
dispatcher. The original instructions execute in the separately qualified
reference interpreter. The reference rejects host syscall/emulator substitutions
within the tested calls; its boot substitutions remain disclosed separately.

The frozen native implementation fails the final fixture in eight observations:
unknown/freed/stale block-head queries return `0x800200cb` instead of null, and
aligned low/high placement uses ordinary low placement. The correction changes
those actual Kernel methods. It preserves the frozen donor, generated archive
and previous player. New player builds select the correction by default and
record its source/object identities.

| Fresh reference | Original instructions | Calls / payload checks | Corrected native | Deliberate fault |
|---|---:|---:|---|---|
| `reference-05` | 22,059 | 35 / 7 | Exact supported observations match | Rejects `invalid.head/result` |
| `reference-06` | 22,075 | 35 / 7 | Exact supported observations match | Rejects `invalid.head/result` |

The inputs cover partition 2, valid caller strings, sizes 1/257/513, low/high
and 4096-byte aligned low/high placement, payload access, release, double/unknown
free, explicit address reuse and stale handles after reallocation. Caller
continuation, callee-saved registers and original CP0 Status are checked.
Positive UIDs may differ as opaque identities. All compared addresses, error
codes, payloads and free-space results match exactly. Each native fixture
reconstructs that particular reference's observed single free extent through
the same Kernel reservation mechanism used by the loader.

This is a synchronous, uncontended contract. Queued callbacks/waiters, guest
clock advancement, other partitions, fixed-address allocation, malformed inputs,
exhaustion and interrupt interleavings remain unqualified. Instruction counts
prove execution; they are not a guest-time or speed target. This evidence does
not qualify the separate `NativeServices` allocator/FPL implementation.

The corrected player completed a fresh 6,000-step title/movie/Attica regression
with an empty runtime error, all 1,793 opening video frames, 1,288 audio access
units and zero decoder errors. The final capture visibly shows the live Attica
attack tutorial. It used the retained renderer on the RTX 3080 Ti. This checks
the working route after the change; it does not pass combat, two five-minute
routes, audio/A-V or original-speed acceptance. No native XMB frame is claimed.

Twelve adversarial comparison tests pass. The same native executable rejects
an excessive fixture argument count. The injected run changes a real dispatch
result only in the test caller, and comparison rejects exactly that result.
The original baseline rejection was rerun against the final fixture.

See the [structured receipt](reference-results/SYSMEM-NATIVE-CONTRACT-20261022.json)
for hashes, legal start state, substitutions, ancestry, tolerance and scope.
The [reproduction commands](../tools/pspref/sysmem/README.md) retain a runnable
reference. Raw records and owned inputs remain private under
`G:/Temp/Codex/psprecomp/allocator-contract-20261022/`.

The missing codec archives exposed an older dependence on WSL `/tmp`.
`tools/native_video/build_dependency.py` now reconstructs the pinned minimal
LGPL-only codec on F:/G:, and the player/frontend builders redirect temporary
files, compiler scratch and application-controlled caches there. The rebuilt
frontend passed its four compile/parser/packing checks before the game run.
No generated game translation units were rebuilt.
