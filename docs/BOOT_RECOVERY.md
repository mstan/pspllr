# Interpreter-first firmware bring-up

This is the active recovery sequence approved on 2026-09-05. `PLAN.md` retains
the architectural contracts; its historical foundation journal is archived
under `docs/history/`. Central Beads owns live issue status.

## Active goal: first real XMB frame

`beads-fv2s` tracks the active user goal: one documented command must display
a recognizable firmware-rendered XMB frame, save the framebuffer image, and
save an execution report that identifies the inputs and reproduces the result
on another run. Kernel services remain guest firmware operations. Isolated
graphics checks establish intermediate mechanisms; they do not satisfy this
goal. Core interaction and homebrew launch/return follow the first-frame gate.

Astra orchestrates bounded GPT-5.5/high tasks, reviews their evidence and
changes independently, and reproduces their tests and original failure probes.
The active work proceeds together on reached CPU semantics, pre-kernel input
derivation, and the firmware MMIO-to-scanout path. Hardware questions hold only
their exact unresolved behavior; compilation coverage and optimization do not
hold interpreter machine integration.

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

Current result: 634,299 instructions retire from `0x88600000` and stop before
`0x886029a8`, the first caller boot-descriptor read. The original firmware
establishes its stack and clears BSS `[0x88612e40, 0x886399a1)` through its
own memset routine. The two unchanged `MTC0 Status` writes retire under the
bounded semantics in [CP0_STATUS.md](CP0_STATUS.md). The Status seed remains
an explicit exploratory sample (default zero), not a measured hardware reset
value. No kernel services or kernel object state have been synthesized.

The declared boundary prevents consuming unspecified boot arguments. The
next integration is the audited pre-kernel input layout and real reboot
SysMem/LoadCore producer; [BOOT_LAYOUT_DERIVATION.md](BOOT_LAYOUT_DERIVATION.md)
records its derivations and unresolved seeds. This is real firmware execution,
not completed boot or hardware-validated M1.5 handoff. No frame exists yet.

The explicit `-Recipe reboot-producer` experiment currently supplies decrypted
ELF module files to a pre-decrypt consumer that requires `~PSP` wrappers.
Its 468 scheduler steps end on the reset path: SysMem magic `0x464c457f` is
rejected with `0x80020148`, the branch at `0x886055b8` enters reset, and the
load at `0x886056d0` reaches `0xbc100040`. This is an input-contract rejection,
not evidence that canonical boot reached SysMem. This remains a rejection
regression; do not accept reset MMIO to disguise it.

A valid PSAR container was recovered from the existing `DATA.PSAR` at offset
`0x200`. Independent extraction reproduced all 404 wrapped files, and independent
full decryption rebuilt the exact locked Flash0 profile. The explicit
`-Recipe reboot-producer -ModuleInput encrypted` recipe passes wrapper-format
validation. With no Config seed it stops at `0x88600b10` after 4,120 steps;
with explicit Main Config `0x480`, it reaches `CACHE 0x14` at `0x88600b30`
after 4,128 steps. Reproduce the most advanced producer checkpoint with:

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput encrypted -ConfigSeed 0x480
```

This loop precedes KIRK command 8, which removes per-console module
personalization. The original update-package wrappers need the forward
personalization transform before that command. All 61 native transforms were
independently checked against OpenSSL, and the inverse restored every original
wrapper byte. The opt-in device experiment now has a public command:

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -KirkLatencyCycles 7 -OutputDirectory build-recovery/boot-personalized
```

The two meshes derive from explicitly named synthetic seeds; the value 7 is
an explicit functional scheduling assumption, not measured KIRK timing. This
command still stops at the same CACHE instruction after 4,128 steps: **no KIRK
command has executed in the real firmware run and no image exists**. The native
device is independently exercised by a synthetic guest that copies a
personalized header, starts in-place DMA, polls completion, acknowledges it,
and reads the decrypted bytes. That mechanism check does not establish firmware
boot progress. The exact hardware cache capture remains pending.

An isolated original-SysMem diagnostic, with native in-memory relocation and
explicit callback options, reaches `MemoryProtectInit`: 206 scheduler steps
without an endpoint, or 227 with an explicitly assumed existing RAM mode 1.
The latter rejects the protection write of `0xcccccccc` to `0xbc000000` at
`0x8800a33c`. This establishes a real firmware consumer for bounded device
work; the isolated callback does not establish canonical handoff success.

## Reports and input interface

`build-recovery/boot/last_run_report.json` contains CPU state, the faulting
word/address, initial-state evidence, input identities, physical-memory and
cache hashes, and the last 128 instruction attempts with their actual fetch,
load and store observations. Sequence numbers and dropped-record counts make
retention explicit. The legacy `retired_instructions` field counts scheduler
instruction steps, including architectural exception entry; the report states
this through `instruction_count_semantics`. Observation does not fetch again or flush caches.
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
quoted path and quoted evidence. An isolated-debug `prx` record has the same
fields followed by `reboot` and a flat relocated-segment SHA-256; the native
loader verifies raw bytes, relocates in memory, verifies that digest, and
records the canonical relocated image identity. It binds no imports.
Optional `gpr` records supply index, value and
evidence; optional `stop_before` supplies an aligned PC and evidence. Optional
`interrupt_control 0|1 "evidence"` seeds the separate interrupt-admission latch;
without it, the latch remains invalid until guest MTIC. Optional
`config VALUE "evidence"` seeds an explicit CP0 Config word; otherwise Config
reads remain unqualified. `ram_configuration VALUE "evidence"` attaches the
bounded RAM-mode endpoint described in [MMIO.md](MMIO.md); it requires low bits
`01`, permits only reasserting the complete seeded word, and leaves every
other register or mode transition unsupported. Neither is a reset-value claim.
`seed32 ADDRESS VALUE
"evidence"` initializes aligned pre-kernel RAM words only when their installed
value is zero, with physical duplicates rejected and every seed recorded. Seeds
are not a post-boot mutation or kernel-service seam. Strings
use C++ `std::quoted` escaping. Unknown, duplicate and trailing fields reject.
Images are verified from the bytes actually installed; physical-alias overlaps
reject. Unspecified CPU storage is exposed as such, not hardware provenance.
The registered firmware recipe only qualifies its entry prefix. Arbitrary
manifests are developer-supplied experiments, not validated boot profiles.

The optional `personalization MESH1_HEX MESH2_HEX XOR_IMAGE_SHA256
XOR0_OFFSET XOR1_OFFSET "evidence"` record defines an explicit pre-kernel
wrapper transform. Each mesh is 16 bytes written as lowercase hex. XOR material
is read from the named, hash-verified raw image at the two byte offsets; a
transformed image cannot supply those constants. `personalized_image` uses the
same fields as `image`, retaining the original file size and SHA-256. The native
loader forward-personalizes only its in-memory header and records both source
and installed hashes. Such buffers cannot qualify as the boot entry image.
The transform identity hashes its v1 domain including the terminating NUL,
followed by mesh1, mesh2, XOR0 and XOR1 in that order. Missing/unused seeds,
ambiguous sources and out-of-bounds constant spans reject.

`kirk_runtime LATENCY "timing evidence" "initialized-interface evidence"`
attaches the bounded [KIRK device](KIRK_DEVICE.md), using the same explicit
personalization meshes. It requires positive latency and both evidence strings.
The report records device state, pending DMA, completed transaction hashes,
and timing/initialization assumptions. Combining it with `ram_configuration`
currently rejects explicitly; a composed bus remains necessary when canonical
boot reaches both devices.

`kirk_sha1_runtime LATENCY "timing evidence"` additionally enables command 11
on that initialized device. Its latency has no implicit default. The public
personalized launcher explicitly supplies the same user-selected functional
latency to both commands. Reports distinguish command/result and pending state;
zero-size command 11 completes with result 16 and no output write.

Root's `build-recovery/boot-personalized-config-root` diagnostic independently
matches OpenSSL for all 61 installed wrappers, reverses them to the original
bytes, and reproduces two identical reports at the same 4,128-step CACHE
frontier. It is a precursor validation; real firmware command 8 execution still
requires the cache behavior. The scheduled device is integrated in `403e0bf`.
Original module files are intact.

## Execution order

The validated boot/CPU/MMIO tranche is integrated in `f64c751`; `c8d8f14`
adds independently verified wrapper personalization and `403e0bf` connects the
scheduled command-8 device and public launcher. The immediate
firmware frontier is the wrapped-input producer's `CACHE 0x14`, followed by
KIRK command 8. The replacement [cache capture](ALLEGREX_CACHE_CAPTURE.md) is
independently rebuilt, reviewed and staged; its physical capture awaits a
connected PSPLink session. In parallel, implement the additional commands
identified in the [raw PRX decrypt continuation](KIRK_PRX_DECRYPT_RESEARCH.md)
and qualify the [BFC seed/scratch dependency](KIRK_BOOT_SEED_RESEARCH.md).
No frame or completed kernel handoff exists.

1. Advance the same real boot command, resolving the first unsupported CPU,
   cache or device operation with independent evidence. Preserve strict cache
   visibility and exception ordering. Do not wait for cache fast-path or
   whole-corpus compiled coverage before interpreter machine integration.
2. Derive the remaining pre-kernel handoff fields from identified source bytes
   and evidence; execute real SysMem/LoadCore/ThreadMan/Init. Kernel gate: idle
   thread, timer IRQ and guest syscall round trip. Module order comes from the
   selected boot configuration. Guest-loaded code may execute interpreted.
3. Implement storage/device behavior and real PRX lifecycle required by the
   selected VSH module path. Original media inputs remain immutable; guest
   writes use private images/overlays. Homebrew launch/return is an intermediate
   diagnostic when useful, not a prerequisite for the first XMB frame.
4. Connect display latching to guest-time events and build the software GE for
   command subsets actually reached. Timed CPU framebuffers and GE microtests
   validate mechanisms; the completion gate remains a real VSH frame displayed
   and saved by the canonical interpreter command.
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

## Reviewed work beyond the cache frontier

Pure command 17 signature verification is integrated in `7501234`, with independent native/OpenSSL checks of the original SysMem signature and mutation rejections. The scheduled command 17 device path and native guest request/poll/readback tests are also validated. All 68 active tests pass after this integration; the manual hardware matrix remains disabled. KIRK physical access to the explicit BFC scratch window is also tested with span and alias rejection. The next crypto steps are the reached command 7 and command 1 transforms.

An explicit post-IPL BFC data-window profile supplies the bytes consumed by the original reboot seed callback. Root has executed that isolated firmware callback and checked its complete output through guest reads; [KIRK_BOOT_SEED_RESEARCH.md](KIRK_BOOT_SEED_RESEARCH.md) documents the derivation, reproduction commands, and unresolved upstream writer. The full producer continues to stop at the same cache instruction. The prepared hardware cache capture remains necessary before admitting that operation, and no XMB frame has been produced.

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
broader `MTC0 Status` write/hazard qualification remains open.
