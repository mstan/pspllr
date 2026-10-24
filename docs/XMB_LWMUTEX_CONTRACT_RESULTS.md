# Adopted XMB lightweight mutex comparison

The XMB build's actual borrowed kernel now has a bounded caller comparison
against original firmware. This extends the earlier
[independent native Kernel comparison](LWMUTEX_NATIVE_CONTRACT_RESULTS.md);
that older implementation is not substituted into the XMB process.
Two fresh original-firmware references interpret 5,399 and 5,354 instructions.
Two fresh final-fixture processes match all 15 calls and 14 workarea snapshots
per pair. The [structured receipt](reference-results/XMB-ADOPTED-LWMUTEX-20261024.json)
pins those runs, the source/build identities and rejection controls. The final
guest build has no compiler or import-fixup warnings.

An authored PSP ELF calls the real imports through the existing guest loader
and syscall dispatcher. Its imports are inspected before launch for the exact
library/NID pairs selected by the original reference. The kernel's memory,
object table, UID allocator and scheduler remain authoritative. The fixture's
own instructions use the preserved interpreter fallback in the same static
native XMB executable; this is HLE contract evidence, not new CPU coverage.

The 15 calls cover caller identity, creation, uncontended try-lock, rejected
nonrecursive re-lock, excessive unlock, successful unlock, unlocked unlock,
deletion, stale try/delete, recursive creation/lock/partial and final unlock,
and recursive deletion. Compare arguments, returns and all eight workarea
words after each mutex call. A guest assembly caller checks saved registers,
GP and K1; adjacent memory guards must remain intact. A breakpoint observes
the guest's natural completion marker. No CPU registers or guest data are
seeded through the debugger.

Guest buffer addresses may relocate. Positive caller and mutex UIDs are opaque
identities mapped consistently across their observed lifetime; counts,
attributes, waiter counts, padding, deletion sentinels and errors compare
exactly. Natural return and preserved ABI replace the reference driver's
artificial return-address value. Original instruction histories and private
kernel structures need not match.

This is a functional lifecycle slice. Exact elapsed guest time is not matched:
the new caller records monotone guest timestamps, but the original fixture has
no paired timing observation. No waiter, callback, wakeup or concurrent observer
is exercised, so their ordering and timing remain unqualified. Contention,
timeouts, malformed pointers/options, cross-thread ownership and interrupt
context are also open. No full synchronization or performance gate closes.

Comparison fault controls change recorded return, memory and ABI observations
and must be rejected. They are explicitly report mutations; they do not claim
that a modified HLE implementation was linked and executed.

## Reproduction

Use fresh private output directories. The committed reference recipe can be
frozen separately when unrelated work in `sysmem/run_reference.py` is parked.
The active evidence retains that frozen recipe and an independently launched,
hidden/muted original-firmware run. Hardware and games are not used.

```powershell
$work = 'G:/Temp/Codex/psprecomp/xmb-native-hle-20261024'
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
tools/pspref/threadman/build_adopted_lwmutex.ps1 -Output <fresh-guest-build>
python -X utf8 -B "$work/lle-tools-01/sysmem/run_reference.py" --family lwmutex --reference-root F:/Projects/psprecomp/jpcsp-reference/20260907-02 --seconds 90 --output <fresh-lle>
python -X utf8 -B tools/pspref/threadman/run_adopted_lwmutex.py --build-receipt "$work/live-headless-01/receipt.json" --guest-receipt <fresh-guest-build>/receipt.json --reference <fresh-lle>/reference.json --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --output <fresh-comparison>
```

The build retains source, tool and linker-input hashes, the final ELF, import
inspection and available LTO intermediates. GCC deletes one final temporary
LTO object; the receipt marks it unretained rather than inventing a hash.
Small Windows/WSL clock-skew warnings in fresh builds are retained in the raw
build logs. This does not use an incremental object from a previous fixture.
