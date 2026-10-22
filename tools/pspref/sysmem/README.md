# Bounded SysMem contract

This is a developer-only original-firmware reference and native comparison.
It is never linked into the strict or native runtime. The reference overlay
uses the separately qualified GPL reference documented in
[JPCSP_ORACLE.md](../../../docs/JPCSP_ORACLE.md); its underlying source revision
is `cd20cf312b358b4260f26f6754f9c62926c70ba6`. Original notices remain in the
private derived sources. `SysMemContractReference.java` is GPL-3.0-or-later;
the independently authored native caller is MIT.

The driver enters the live registered SysMem exports after the existing VSH
caller stack exists. Every tested instruction, including delay slots, goes
through the interpreter observer. A host syscall, emulator opcode, execution
outside kernel RAM, changed ABI/interrupt state or instruction-budget overrun
fails the run. The larger reference boot still has the substitutions documented
in the oracle record; this fixture does not establish hardware accuracy or
qualify those other services.

The selected family covers partition 2, valid input strings, low/high and
4096-byte aligned low/high allocations, 256-byte size rounding, caller payload
access, release, unknown/double-free errors and stale handles after subsequent
allocation. It checks caller continuation and callee-saved registers. It does
not qualify other partitions, fixed-address allocation, malformed pointers,
invalid sizes/alignment, exhaustion, concurrency or interrupt interleavings.

The paired native fixture creates the *observed* single free extent using
`Kernel::reserve`; the loader reservation stays intact. Both implementations
then receive the same supported calls and caller memory operations. The native
path calls `Runtime::invoke_import("SysMemUserForUser", ...)`, using the actual
GoW Kernel registrations and allocator. It does not call `NativeServices` or a
second allocator. Only positive UIDs are normalized as opaque object identities;
addresses, free-space results, errors, payloads and continuations match exactly.
Distinct live objects must retain distinct identities. No instruction-count or
host-duration equality is required.

These are synchronous calls with no queued callbacks/waiters in the fixture.
Completion precedes caller continuation. Guest clock advancement and contended
callback/wakeup ordering are outside this bounded receipt; they cannot be
inferred from the interpreter instruction count or host wall time.

From PowerShell, with private inputs already established:

```powershell
$proof = 'G:\Temp\Codex\psprecomp\allocator-contract-<new-run>'
New-Item -ItemType Directory -Path $proof
$env:TEMP = $proof
$env:TMP = $proof
$env:PYTHONPYCACHEPREFIX = Join-Path $proof 'python-cache'
$candidate = 'F:\Projects\psprecomp\research\donor-gow-20261020\native-donor-candidate'
$frozen = 'F:\Projects\psprecomp\research\native-player-20261020\root-link-inputs-20261020-01\native-donor-link-inputs.v1.json'
python tools/pspref/sysmem/run_reference.py `
  --reference-root F:\Projects\psprecomp\jpcsp-reference\20260907-02 `
  --output "$proof\reference"
python tools/pspref/sysmem/run_native.py --candidate $candidate --link-inputs $frozen `
  --reference "$proof\reference\reference.json" --output "$proof\native" --correct-allocator
python tools/pspref/sysmem/compare.py --reference "$proof\reference\reference.json" `
  --native "$proof\native\native.json" --output "$proof\comparison.json"
python tools/pspref/sysmem/compare.py --reference "$proof\reference\reference.json" `
  --native "$proof\native\injected-native.json" --output "$proof\negative.json"
# The final command must return 1 and identify only invalid.head/result.
python tools/pspref/sysmem/test_compare.py
```

Omit `--correct-allocator` only to reproduce the frozen baseline rejection.
New player builds select the same correction by default. Existing frozen
artifacts and the previous working player are preserved. All raw reference
records, firmware, class files, native objects and binaries stay private.
