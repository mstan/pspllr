# Adopted XMB SysMem allocation and lifetime

The XMB executable's actual adopted allocator matches two fresh original-firmware
references for the supported partition-2 allocation/lifetime sequence. Each
reference interprets 22,059 original instructions across 35 calls and seven
caller payload checks. An authored PSP ELF invokes the actual SysMem imports in
the existing native XMB executable. This does not substitute the earlier GoW
Kernel implementation or create a second allocator, UID table or scheduler.

The fixture covers valid caller strings; sizes 1, 257 and 513; low/high and
4096-byte aligned low/high placement; 256-byte rounding; surviving-block access;
release, double/unknown free and stale heads after address reuse. Arguments,
free-space observations, errors and caller payloads match. Assembly checks
s0–s7, FP, GP and K1; the report's sixteen guard words remain intact. A read-only
debugger breakpoint observes the guest's natural completion marker. The caller
uses the existing interpreter fallback in the same executable; this is adopted
HLE contract evidence, not expanded native instruction coverage.

## Legal equivalent heap conditions

The earlier [GoW allocator comparison](SYSMEM_NATIVE_CONTRACT_RESULTS.md) used
that Kernel's reservation mechanism to reproduce an observed free extent. This
fixture instead establishes its start entirely through guest APIs. It holds the
largest available allocation, consumes other free holes, releases the held
allocation and uses low/high reservations to select the reference's observed
extent size and low-address residue modulo 4096. Loader, main-stack and libc
allocations remain reserved. The two fresh contexts take 15 and 17 recorded
setup calls, respectively. Public total/max queries must both equal the reference
extent before the 35 comparison calls begin; inability to establish the start
rejects the run.

The program declares a 16 KiB main stack and a 64 KiB libc heap budget through
normal SDK metadata. An initial attempt retained the SDK's large default libc
reservation and correctly rejected preparation with only 512 KiB in its largest
free extent. No emulator memory settings or private allocator structures were
changed to make that attempt pass. There are no debugger RAM/register seeds or
host-side heap reconstruction calls.

A single page-aligned translation maps the selected guest heap onto the
reference heap. Every observed block head and payload address uses that same
translation. Size, relative placement, alignment, address reuse, free-space
results, errors and payload values remain exact; there is no numeric error
tolerance. Positive UIDs may differ as opaque tokens while preserving their
observed distinctness and stale-handle relationships. The valid name buffer may
relocate independently. Private allocator layout/algorithms need not match.

Setup calls and SDK/reference boot services are disclosed dependencies. The
prelude's larger reservations do not independently qualify general exhaustion,
fragmentation or arbitrary-size behavior. The original reference retains its
documented boot substitutions, while tested exports reject host syscall/emulator
substitution and verify original instruction/continuation witnesses. It is a
bounded original-firmware counterpart, not proof of complete hardware accuracy.

## Rejection evidence and limits

A separate compiled guest writes a wrong word into the still-live second block
before its readback. The actual executable's captured RAM report rejects exactly
`payload.after.10`, differing by one bit. This is executed caller-side corruption;
it is not a modified HLE implementation. Four additional report-only controls
cover wrong returns, payloads, ABI and placement. Sixteen adversarial checker
tests use the two actual recorded pairs, including missing/reordered original
payloads, missing fetches, wrong NIDs, stale UID aliasing, argument/guard/time
changes and incomplete observations. Original payload witnesses are mandatory.

The first executed corruption was detected, but a secondary report mutation
then repaired that already-bad bit and the harness incorrectly labeled the
control as missed. The runner now keeps a primary mismatch and only runs those
secondary controls from a matched baseline. Both records are retained. An early
compiler rejection also remains: this SDK lacks symbolic aligned-allocation
names, so the caller uses the original reference's observed operation values
3 and 4. These are fixture fixes; allocator semantics were unchanged.

This is synchronous, uncontended partition-2 coverage with valid pointers and
small requested sizes. Exact elapsed guest time is not paired: native timestamps
are checked for monotonicity only. Original CP0 interrupt preservation is
verified by the reference; the adopted caller does not independently observe
that interrupt-state contract. Other partitions, permissions/interrupt contexts,
fixed-address requests, malformed inputs, general exhaustion, callbacks/wakeup
ordering, full memory-write footprints, FPL/VPL and performance remain open.
The working native XMB, original CPU reference and portable renderer are retained.
No whole allocator, product, performance or strict gate closes.

The [structured receipt](reference-results/XMB-ADOPTED-SYSMEM-20261024.json)
pins original/native inputs, reference dependencies, setup observations, complete
reports, current checker replay, executed corruption and source/build evidence.
No firmware, keys, ELF binaries or owner profiles enter the repository. All runs
are hidden/muted developer fixtures; no game or hardware was used.

## Reproduction

Use fresh output paths and the retained committed reference recipe rather than
the unrelated parked `sysmem/run_reference.py` work:

```powershell
$work = 'G:/Temp/Codex/psprecomp/xmb-native-hle-20261024'
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
python -X utf8 -B "$work/lle-tools-01/sysmem/run_reference.py" --family sysmem --reference-root F:/Projects/psprecomp/jpcsp-reference/20260907-02 --seconds 90 --output <fresh-original>
tools/pspref/sysmem/build_adopted_sysmem.ps1 -Reference <fresh-original>/reference.json -Output <fresh-guest>
python -X utf8 -B tools/pspref/sysmem/run_adopted.py --build-receipt "$work/service-headless-02/receipt.json" --guest-receipt <fresh-guest>/receipt.json --reference <fresh-original>/reference.json --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --output <fresh-comparison>
# Repeat with another fresh original context and corresponding guest build.
tools/pspref/sysmem/build_adopted_sysmem.ps1 -Reference <fresh-original>/reference.json -Output <fresh-fault-guest> -InjectPayloadMismatch
# Run that guest with run_adopted.py; expect mismatched / exit 2, one payload difference.
python -X utf8 -B tools/pspref/sysmem/test_adopted.py --evidence-root "$work"
```

The build retains source, reference-shape descriptor, compiler/linker inputs,
ELF/import symbols, map and available LTO intermediates. Deleted compiler-only
LTO objects remain explicitly unretained. The ABI assembly caller is shared
with the adopted mutex fixture; its existing default import inspection still
passes. No native core rebuild is needed for these caller fixtures.
The two fresh builds retain Windows/WSL clock-skew warnings despite adjusting
only copied-source timestamps; both use new output directories and fresh
objects. A final warning-free default rebuild is byte-identical to the first
fresh pair's ELF and passes again with the final runner. No compiler or linker
error is suppressed.
