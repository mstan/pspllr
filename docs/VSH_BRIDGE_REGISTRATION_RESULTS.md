# Bounded VSH bridge registration

The owned `sceVshBridge::0xDB7C3D5A` export now runs three original-instruction
cases on a scheduled reference thread: slot1 stores the opaque callback token
and returns0; invalid slot4 returns `0x80000102`; occupied slot1 returns
`0x80000020` without changing its earlier token. The instruction traces contain
40,22 and38 instructions. The four-word table lies within the verified PRX
data segment and is observed zero from loading; the fixture never clears or
seeds it. Module startup is outside this bounded reference.

The tested bridge body executes original PRX instructions. Its three reached
ThreadMan dependencies are declared HLE inputs. The pinned GetUserLevel provider
returns constant4; the fixture explicitly supplies8 before the original bridge
branch, matching the native worker's observed getter value. This conditional
input does not qualify original ThreadMan permissions or VSH thread inheritance.
Requested worker attribute `0x00104000` naturally becomes `0x00105000` in the
reference provider; native attributes remain separate implementation state.
Callback tokens are opaque inputs, without a type or callback-lifetime claim.

The fixture checks the same scheduled CPU/thread identity, owned stack, GP, K1,
callee-saved registers and actual return continuations. It retains the original
provider and authored-helper rejection cases. The tested bridge export has no
HLE substitute in the original reference. Full game playtests remain suspended;
PSP hardware is not used, and no XMB or performance acceptance follows from
these bounded calls.

Root reproduced the final positive and both rejection runs; two fresh
positives bind the final wrapper in their receipts. All positive and rejection
captures use byte-identical generated Java fixture source. [Reference evidence](reference-results/VSH-BRIDGE-REFERENCE-20261023.json)
pins these captures.

The build-selected native adapter now matches all three calls in two fresh
comparisons through `Runtime.invoke_import`. The fixture creates and starts a
distinct child through the existing Kernel, checks its owned stack and inherited
nonzero GP, and observes parent resumption after child retirement. Registration
state belongs to that profile installation; it introduces no allocator or UID
authority. The normal consumer keeps no fixture observation history.

The comparison reads the original entry/return table witnesses directly, along
with the traced arguments, results and preserved caller state. Root rejected an
earlier comparator that recalculated the expected table in Python. Both final
pairs catch separately compiled wrong-return and omitted-store handlers. A
further 17 offline mutations reject changed caller/ABI/state observations,
missing original witnesses and altered original table captures. These checks
do not establish notification, delivery, dispatch contention or guest time.

The genuine consumer returns zero from DB7C3D5A with slot1/token0x122 and follows
the actual guest continuation. It stops at `sceVshBridge::0xC949966C`, PC
`0x08843af8`, after8,857 fetches. All three initializers and the reached Registry
and RTC calls still return zero. With the bridge adapter disabled, the same
20-object Kernel family retains its DB7C3D5A stop after8,833 fetches. This is a
frontier/control comparison; raw reports differ in host-derived values and are
not byte-identical. There is still no XMB frame or qualified whole-provider
prefix. Inherited Power/bridge providers and ThreadMan permissions remain open.

[Native integration evidence](reference-results/VSH-BRIDGE-NATIVE-CONTRACT-20261023.json)
pins both comparisons, injected faults, the root review and selected/control
consumer reports. The authored adapter and fixture are MIT; the linked native
Kernel closure retains its GPL notices and distribution obligations. No game,
graphics device or PSP hardware was launched for this integration.

A subsequent [caller observation](reference-results/VSH-PROVIDER-CALLERS-20261023.json)
extends the existing bounded import ring to bridge, Power and RTC calls. The
reached C949966C input is `0x28` on the same level-8 native worker with an owned
stack, K1 zero and its inherited module GP. The frontier and initializer results
are unchanged. These are native observations, without an original ThreadMan
permission claim or an implementation of C949966C's delegated power operation.

Reproduce the original counterpart with a fresh G: output from the worktree:

```powershell
$env:TEMP = 'G:\Temp\Codex\psprecomp\native-resume-20261023\tmp'
$env:TMP = $env:TEMP
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B `
  tools/pspref/vshbridge/run_reference.py `
  --reference-root F:\Projects\psprecomp\jpcsp-reference\20260907-02 `
  --output G:\Temp\Codex\psprecomp\vshbridge-reference-20261023\repro-01
```

Use a new output for each negative and append `--deny-suspend-dispatch` or
`--inject-helper-word-mismatch`. A matching expected rejection exits0 only when
the specific rejection witnesses and process result agree, without a timeout.

[Native reproduction commands](../tools/pspref/vshbridge/README.md) use the frozen
20-object family and either original receipt. Enable the consumer with
`--bridge-registration-profile`; omit the flag for the retained control.
