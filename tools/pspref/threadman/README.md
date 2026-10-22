# Uncontended lightweight mutex contract

This fixture extends the isolated original-firmware driver without changing
the allocator driver. Export lookup uses both library name and NID: the same
NID can occur in different registered libraries. Tested code is limited to
guest kernel RAM and the pages containing the live named `Kernel_Library`
exports. Host syscalls/emulator opcodes remain rejected.

It covers create/delete, uncontended try-lock, recursive locking/unlocking,
nonrecursive try-lock failure, excessive nonrecursive unlock count, unlocked
unlock and operations after deletion. It compares all eight guest workarea
words after each operation. Only the actual scheduled caller's thread UID
and positive mutex UID are normalized; counts, attributes, waiter counts,
padding, deletion sentinels, returns and continuation compare exactly.

The native caller runs inside a thread created and scheduled by the actual
GoW Kernel. Its UID comes from that Kernel's existing counter. Mutex count and
owner live in the same authoritative guest workarea the original user library
uses. There is no parallel allocator, scheduler or UID generator.

Build the host closure once, then use it for independent fixtures:

```powershell
$proof = 'G:\Temp\Codex\psprecomp\lwmutex-<new-run>'
New-Item -ItemType Directory -Path $proof
$env:TEMP = $proof
$env:TMP = $proof
$env:PYTHONPYCACHEPREFIX = Join-Path $proof 'python-cache'
python tools/native_kernel/build_family.py `
  --candidate F:\Projects\psprecomp\research\donor-gow-20261020\native-donor-candidate `
  --link-inputs F:\Projects\psprecomp\research\native-player-20261020\root-link-inputs-20261020-01\native-donor-link-inputs.v1.json `
  --output "$proof\family"
python tools/pspref/sysmem/run_reference.py --family lwmutex `
  --reference-root F:\Projects\psprecomp\jpcsp-reference\20260907-02 `
  --output "$proof\reference"
python tools/pspref/threadman/run_native.py --family-build "$proof\family\receipt.json" `
  --reference "$proof\reference\reference.json" --output "$proof\native"
python tools/pspref/threadman/test_compare.py
```

The runner requires a normal match and an injected unlock-result rejection.
The host builder recompiles all 16 original host translation units plus the
lightweight mutex extension against the same derived header. Do not mix older
Kernel consumers with its changed class layout. Generated game code and core
headers/ABI remain unchanged. The family receipt is a separate candidate;
the existing working player remains available.

Contention, wait queues, timeout/callback order, cross-thread ownership,
interrupt context, malformed pointers/options and product performance remain
unqualified. Contended lock, waiter handoff and deletion with waiters stop
explicitly in this candidate. This partial result does not close the broader
`beads-tud.30.14` synchronization task or establish an XMB frame.
