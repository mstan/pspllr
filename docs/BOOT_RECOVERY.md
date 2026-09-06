# Interpreter-first firmware bring-up

This is the active recovery sequence approved on 2026-09-05. `PLAN.md` retains
the architectural contracts; its historical foundation journal is archived
under `docs/history/`. Central Beads owns live issue status.

## Current executable checkpoint

The SHIPPING `psp-runtime` executable composes the shared interpreter,
scheduler, locked 01g/6.61 profile and functional `MachineMemory`. It does not
link the DEV_ORACLE VSH/import-service harness. The recompiler tools remain
absent; runtime-only builds do not advertise them as complete.

From the repository root on Windows:

```powershell
.\build.ps1 -RuntimeOnly -BuildDirectory build-recovery
.\tools\boot\run_boot.ps1
```

The launcher uses the native Python executable recorded by CMake, verifies the
entire local Flash0 inventory against the committed profile, verifies the
77,320-byte `reboot_01g.bin` SHA-256, generates the handoff/evidence records in
the build tree, and invokes the native executable by absolute path. It never
copies firmware into the repository or patches its code.

Current result: six instructions retire from `0x88600000`; the next fetched
word is `0x409a6000` (`MTC0 k0,Status`) at `0x88600018`. The shared interpreter
reports recognized-but-unimplemented semantics. `HW-CP0-001` owns this exact
blocker. This is real firmware execution, not completed boot or M1.5 handoff
validation. The Status seed is an explicit exploratory sample (default zero),
not a claimed hardware reset value. No a0/a1 boot descriptors, kernel UIDs,
module objects or syscall results are synthesized.

The recipe has a future stop boundary at `0x8860001c`. Once the Status write
is implemented, that boundary prevents silently running into a later handoff
whose inputs are not yet derived. It is not the current observed stop.

## Reports and input interface

`build-recovery/boot/last_run_report.json` contains CPU state, the faulting
word/address, initial-state evidence, input identities, physical-memory and
cache hashes, and the last 128 instruction attempts with their actual fetch,
load and store observations. Sequence numbers and dropped-record counts make
retention explicit. Observation does not fetch again or flush caches.
`dispatch_misses.log` explicitly records that compiled dispatch is inactive;
an empty list is not a compiled-coverage claim. `run-identity.json` records
the executable hash, source revision/dirty flag, manifest hash and exact argv.

Native interface:

```text
psp-runtime --handoff PATH --output-dir PATH --budget INSTRUCTIONS
```

Exit 1 means an input/runtime invocation was rejected; exit 2 means an
architectural stop or declared handoff boundary; exit 3 means instruction
budget exhaustion. No exit code currently claims successful firmware boot.
The two report filenames are owned diagnostic outputs. Image/manifest aliases,
including hard links, must be rejected without modifying the inputs.

The UTF-8 `psprecomp.boot-handoff.v1` line protocol accepts one `profile`
SHA-256, one quoted `recipe`, one `entry` address and one `status` word with
quoted evidence. Each `image` record gives virtual address, byte size, SHA-256,
quoted path and quoted evidence. Optional `gpr` records supply index, value and
evidence; optional `stop_before` supplies an aligned PC and evidence. Strings
use C++ `std::quoted` escaping. Unknown, duplicate and trailing fields reject.
Images are verified from the bytes actually installed; physical-alias overlaps
reject. Unspecified CPU storage is exposed as such, not hardware provenance.
The registered firmware recipe only qualifies its entry prefix. Arbitrary
manifests are developer-supplied experiments, not validated boot profiles.

## Execution order

1. Advance the same real boot command, resolving the first unsupported CPU,
   cache or device operation with independent evidence. Preserve strict cache
   visibility and exception ordering. Do not wait for cache fast-path or
   whole-corpus compiled coverage before interpreter machine integration.
2. Derive the remaining pre-kernel handoff fields from identified source bytes
   and evidence; execute real SysMem/LoadCore/ThreadMan/Init. Kernel gate: idle
   thread, timer IRQ and guest syscall round trip. Module order comes from the
   selected boot configuration. Guest-loaded code may execute interpreted.
3. Implement storage/device seams and real PRX lifecycle; load, start, exit and
   relaunch a small homebrew through firmware. Original media inputs remain
   immutable; guest writes use private images/overlays.
4. In parallel, connect display latching to guest-time events and build the
   software GE from captured/replayable command subsets. Image ladder: timed
   CPU framebuffer, GE microtest, firmware-driven homebrew, real VSH frame.
5. Reach core XMB navigation and homebrew launch/return. This unlocks commercial
   game work; exhaustive categories, suspend/resume, network features,
   full-speed operation and audiovisual polish are separate later gates.
   Any device semantics actually required to reach this gate remain necessary.
6. Verify a usable Maverick Hunter X dump, then reach its loader, title screen
   and gameplay. The existing CSO is invalid (zero magic). Promote measured
   hot paths to compiled C with interpreter parity; later HLE must retain a
   forceable, independently validated LLE path.

The VSH/PAF import-service experiment is dependency research only. Returning a
GE list ID without executing a list, or a module UID without loading a module,
cannot advance these LLE gates. Its previous no-frame frontier is retained as
research evidence, not the next production boot task.

## Verification gates

`psprecomp-boot-runtime` exercises native CLI arithmetic/control/memory,
watchdog/fault behavior, bounded traces, malformed input and alias rejection.
`psprecomp-boot-firmware-frontier` requires the actual local firmware and
reproduces the current failure twice with identical reports; absent firmware
is a CTest skip, never a successful boot result. When a correction advances
firmware, independently review its new first failure before updating this
regression. Keep execution, independent fidelity, rendering and speed separate.

The bounded `HW-CP0-001` payload and host parser live in
[`tools/psp/cp0_status`](../tools/psp/cp0_status/README.md). Its local build and
post-link inspection qualify the probe package, not CPU semantics. The probe
only applies the reboot mask to its entry Status and restores that entry.
An unchanged readback cannot prove writability of bits it did not exercise.
No live PSP capture has been obtained for this package; the production
`MTC0 Status` gate remains open.
