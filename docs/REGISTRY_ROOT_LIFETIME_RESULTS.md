# Adopted Registry root lifetime

Source44; `beads-tud.30.17.26`. Body controls, native/current-original callers and
affected XMB edit/fresh reload pass. The owning issue records the separate
review and publication gates.

## Retained original contract

The [existing root contract](REGISTRY_NATIVE_CONTRACT_RESULTS.md) and its
[receipt](reference-results/REGISTRY-NATIVE-CONTRACT-20261023.json) retain two
original/native 14-call comparisons. The original sides execute the owned Registry PRX
(`ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff`)
over pinned Jpcsp HLE lower providers; the older native Kernel model is compared
at the API boundary. These do not qualify hardware or original lower
kernel/filesystem LLE processing.

Five successful empty-root mode-2 Opens return the shared handle `0`. Closing
through an earlier numeric alias succeeds while references remain. Double,
forged and exhausted Close return `0x80082715`. Open with mode `0x7fffffff`
returns `0x80084e27` without changing the output sentinel or captured caller
window. Its conditional Close is skipped: 15 planned operations produce 14
invocations. The comparisons cover complete 328-byte before/after windows and
within-domain ABI/return witnesses; old instruction-trace streams may be
truncated. A complete API observation is not a claim of complete tracing.

The retained invalid-mode trace also shows the original entry recognizing mode
1 at `0x08000438/0x0800043c` and mode 2 at `0x08000440/0x08000444`, then
constructing `0x80084e27` on fallthrough at `0x0800044c/0x08000450`. This
supports retaining modes 1/2 in the native guard. It does not supply a newly
matched mode-1 caller or qualify mode-1 creation/name semantics.

## Candidate change

`tools/pspref/xmb_registry_store.py` adapts the existing adopted `sceReg.cpp`.
Open checks the mode before publishing handle `0` or incrementing the existing
root count. It retains the provider's owned-image admission order. Close rejects
a forged handle or an exhausted count before decrementing; category handles are
cleared only when the final live root reference is consumed.

The same authoritative `g_openRegistryCount` and `g_openRegistryMode` remain
serialized. A read guard rejects negative counts, unsupported modes and a live
count with initial mode 0. Initial `(count=0, mode=0)` and closed roots retaining
mode 1/2 remain admissible. No new fields, UID domain, sidecar, serializer format
or old-state migration are introduced. Existing category references and typed
allocation/persistence are retained.

## Current results

The root control run passes 92 actual production-body checks and rejects three
faulty source-body variants. These are component controls, not fresh MIPS ABI or
full serializer qualification.

The unchanged baseline02 executes 15 actual calls and exposes the defect: Close
calls 5 and 13 return 0 instead of `0x80082715`; invalid Open at call 14 returns
0 instead of `0x80084e27` and overwrites `0x5a17c0de` with 0. Its wrongly
successful Open naturally triggers the conditional fifteenth Close. That extra
call is retained as observed behavior rather than discarded to fit the floor.

`headless-native-01` builds in 117.234 seconds; executable SHA256
`9f104949eca334652e1f3eae0cb35d15d6875ea5cd09ebb8765389e6210a9b15`.
The current original build takes 32.188 seconds; executable SHA256
`a9eb6342ff6a6706dda0f9f977c7929c26501b34d0285db3360d6b9f2c6ef1c6`.
`native-root-01` and `original-root-01` each observe 14 calls. The original
body witness reaches `0x0802105c` (decimal 134352988), establishing actual Sony
processing over the disclosed shared native lower providers.

`root-comparison-01.json` reports MATCHED (5,319 bytes, SHA256
`0ab5472ca4521c5a775286de67252a9ee5f1a8de0fde83d16f5690c9b28255f0`).
Each current caller matches the old floor's returns, all four arguments and full
328-byte windows, with within-domain ABI/order checks. All 14 current-pair file phases match. The old
floor supplies only before/terminal files; no old per-call file comparison is
invented. Three report-only result/output/ABI mutants are rejected. This is
bounded caller agreement, not a performance or lower-provider independence win.

The pre-call window01 failure and first SDK warnings-as-errors rejection remain
retained setup failures, not positive runtime evidence.

`window-native-01` builds in 9.828 seconds with executable SHA256
`5d3f6d4223dca649878960133db024db009da67e6065ffdb143c28952e31a9c5`.
`xmb-edit-01` captures nine images/39 pulses in 57.468 observer-wall seconds;
file-only fresh `xmb-reload-01` captures two images/31 pulses in 58.140 seconds.
Normal-to-Fast, reopen, picker cancel and fresh Fast persistence pass; root
views four screens. Both `game.state.verify` checks are measure/write/verify.
VSH load remains refused: these checks do not demonstrate state restoration.
The observer durations establish no cadence, performance or LLE claim.

## Review and remaining scope

Independent final review and publication are required separately; their final
outcomes are recorded on beads-tud.30.17.26. Caller, component and XMB results do
not substitute for those gates.

This slice does not qualify arbitrary Registry names/types, invalid pointers,
combined image/mode error precedence, other caller classes, concurrency, timing
or lower-provider independence. The defensive host counter-overflow rejection
is not an observed original overflow result. Source/read-guard controls do not
establish full PointerWrap serialization or runtime state restoration. Old
save-state compatibility is neither required nor promised. Whole Registry/H6,
VSH restoration, physical flash durability and final release remain open.
