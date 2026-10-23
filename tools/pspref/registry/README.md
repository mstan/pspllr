# Bounded original-firmware VSH registry fixture

`run_reference.py` reuses the private pinned Jpcsp boot and interpreter observer from `tools/pspref/sysmem/run_reference.py`. It resolves the live `sceReg` exports by the registered library name and LoadCore export table, then resolves each export's owning module and GP from the live LoadCore module list. The open and close NIDs are `0x92e41280` and `0xfa8a5739`.

The fixture resolves the original `sceRegOpenRegistry`, `sceRegCloseRegistry`, and `sceKernelGetUserLevel` exports, then runs one explicit synthetic VSH caller at the reached `vsh_module.module_start` boundary. It verifies the original user-level export returns `4`, carves a bounded frame from the current user-partition stack, uses K1 `0x00100000` from the prior original live entry, and reads the registry service GP from the live LoadCore module list. The request is the empty-root RegParam observed in the native VSH consumer: type `1`, name length `0`, unknown words `1` and `1`, mode `2`. This is reported as a synthetic caller case; it does not claim that natural original VSH startup reached the same call.

The fixture interprets only the original PSP export instructions. It never calls the Jpcsp HLE `sceReg` implementation or uses an emulator syscall as a substitute. It closes only when open returns success and a positive handle. It restores the full bounded stack region and CPU state after the operation. The interpreter retains the one-million-instruction limit, kernel-RAM execution fence, and host syscall/emulator-opcode rejection. The final JSON records the original PSP result, instruction count, page counts, and last instruction ring for each executed export.

The original consumer evidence places its parameter and output in PSP user RAM and shows the full 272-byte RegParam layout. The fixture places both synthetic buffers in the reached VSH module-start stack frame and restores the captured stack bytes after the operation. An error return is a completed PSP observation; close is skipped unless open yielded a positive handle.

Every interpreted instruction, including delay slots, stays in guarded guest kernel RAM. The observer keeps the one-million-instruction limit and rejects host syscall and emulator-opcode instructions. The fixture reports interpreter errors and observed PSP errors separately; an error result from the original export is a completed observation. It does not write registry values or establish whole-VSH progress.

The pinned reference is `F:\Projects\psprecomp\jpcsp-reference\20260907-02`, with source revision `cd20cf312b358b4260f26f6754f9c62926c70ba6` and JAR SHA-256 `7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270`. The private personalized 6.61/PSP-1000 reference and all generated sources, classes, firmware copies, logs, and reports remain under `G:\Temp\Codex\psprecomp\vsh-registry-20261022`.

## First assertion diagnostic

The synthetic empty-root call does not return a registry error or handle. The first-fetch trap stopped at `0x88021574` after 1,268 interpreted instructions. The captured instruction ring shows a kernel `break 13` at `0x88045e58`; immediately before it, `lw a3, 0x7f8(t5)` loaded zero from `0x88048f38`, and `bnez a3, 0x88045e74` fell through. The exception handler then indirect-jumped to the `0x88021574` self-loop. This is an internal kernel assertion path, not an `sceRegOpenRegistry` result, so the fixture deliberately records an observer error and skips close.

The instructions immediately before the break update a kernel object and queue links, which suggests a thread/scheduler bookkeeping dependency in the direct export-call path. The meaning of the zero-valued cell at `0x88048f38` is not symbolically established here. The boundary K1 (`0`) and the synthetic kernel-export-entry K1 (`0x00100000`, from a prior original live sceReg entry observation) are recorded separately; the trap's later K1 value is not evidence about the guest thread's initial K1. A runnable registry contract still needs the original syscall-dispatch context or a source-backed equivalent kernel dependency.

## Registry PRX imports and provider feasibility

The pinned decrypted input `inputs-01/flash0-decrypted/kd/registry.prx` is an ELF32 PRX (SHA-256 `ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff`). Its import table has 29 functions: 9 ThreadMan, 6 Sysclib, 9 IoFileMgr, 2 SysEvent, 2 Suspend, and 1 Utils. All 29 NIDs have matching, implemented `@HLEFunction` entries in the pinned Jpcsp source. The full library/NID/provider/method/version inventory is preserved in `G:\Temp\Codex\psprecomp\vsh-registry-20261022\registry-prx-providers.json`.

The original Registry `module_start` export is at PRX virtual offset `0`; it calls imported `sceKernelCreateMutex` NID `0xB7D098C6` at offset `0x78` and has `sceKernelDeleteMutex` cleanup NID `0xF8170FBE` at `0xD8`. The failed ThreadMan dependency is specific: `sceRegOpenRegistry` begins at offset `0x258` and first calls imported `sceKernelLockMutex` NID `0xB011B11F` at `0x2EC`, through the `ThreadManForKernel` stub at `0x6A64`. The lock's matching unlock is NID `0x6B30100F` (`sceKernelUnlockMutex`) at offset `0x374`. The earlier assertion occurred inside the lock before the original function reached its RegParam read at offset `0x30C`; it therefore is not evidence about empty-root registry semantics. The newer exact-import bridge uses one pinned HLE ThreadMan/IoFileMgr provider domain for module start and Open, so HLE mutex IDs are not mixed with original PSP ThreadMan IDs.

Jpcsp has maintained HLE providers for these imports, and its NID mapper falls back from an exact loaded export name to its global HLE NID table. `run_subsystem_reference.py` now bridges only exact registered Registry import stubs to those pinned provider methods. It creates and schedules an actual HLE PSP thread and keeps ThreadMan mutex/VPL IDs and IoFileMgr file handles in that provider's single `Managers` domain. The original `sceReg` exports remain interpreter-executed PRX instructions; no `sceReg` HLE method is used.

This is a runnable, bounded subsystem scaffold, but it does not yet establish an Open or Close contract. `subsystem-run-07` is preserved as historical evidence, but its bridge incorrectly wrote a synthetic continuation after the provider changed thread/CPU context; its export wrapper then restored the pre-call CPU snapshot and attempted mutex cleanup under UID `0x15`. Do not treat its Open or cleanup observations as PSP results. The corrected `handoff-safe-run-01` captures the entry CPU object and caller UID. After `sceIoOpen` returned fd `3` from the declared HLE provider, the bridge recorded the provider handoff from child UID `0x17` to UID `0x15` at PC `0x08802014` and threw before writing any continuation state. The export wrapper preserved the selected CPU state and skipped the old snapshot restore; cleanup and buffer restoration were skipped because the fixture caller was no longer current. The original `sceRegistry_Service` `module_start` returned zero after 106 interpreted PRX instructions. The corrected run reports `open_result`, handle, `close_result`, and cleanup result as null; fd `3` is only the HLE `sceIoOpen` result. Its complete evidence is preserved at `G:\Temp\Codex\psprecomp\vsh-registry-20261022\handoff-safe-run-01\reference.json`.

The pinned source shows why this fixture reaches a scheduler boundary. `ThreadManForUser.internalContextSwitch` saves the previous thread's CPU context, restores the selected thread's context, and calls `RuntimeContext.update`. `hleRescheduleCurrentThread` selects the highest-priority ready thread. `RuntimeContext.sync` steps the emulator scheduler and rescheduler, then hands off through `syncThread`; `RuntimeContext.runThread` executes a selected PSP thread's executable until it exits or stops. This fixture does not implement the scheduler integration needed to resume only UID `0x17` while preserving its Registry PRX fence. Continuing naturally here would require allowing the selected UID `0x15` thread to run until it yields, blocks, or exits, which can invoke further firmware/HLE behavior. This is a limitation of this fixture; source inspection alone does not prove that a bounded scheduler integration is impossible. The fixture stops without forcing thread state, CPU PC, or a saved context. It qualifies original Registry module-start instructions with disclosed HLE dependencies only; it does not qualify Registry Open/Close behavior, original ThreadMan, or LLE firmware boot. No strict guard or tested-call policy was relaxed.

Reproduce the bounded subsystem attempt with Python 3.12 and JDK 17. Choose a new output directory because the runner preserves every attempt. This run is expected to exit `2` after recording the provider scheduler handoff; it does not indicate a PSP Registry error result.

```powershell
$env:TEMP = 'G:\Temp\Codex\psprecomp\vsh-registry-20261022\tmp'
$env:TMP = $env:TEMP
py -3.12 tools/pspref/registry/run_subsystem_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output 'G:\Temp\Codex\psprecomp\vsh-registry-20261022\<new-run>' `
  --seconds 30
```

The corrected `handoff-safe-run-01` receipt pins source revision `cd20cf312b358b4260f26f6754f9c62926c70ba6`, Jpcsp JAR SHA-256 `7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270`, Registry PRX SHA-256 `ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff`, serializer-smoke SHA-256 `fef3fbebbc5b7cf56fb8409ba92df244fbdc61ae54b2de91bb19bbf4188c2671`, and reference report SHA-256 `a14175c2a54ece59d0c8df69fefe8801e7a44dfba450e41cbca59bc944749129`. Its receipt JSON SHA-256 is `cba1e000130b792e5bd63ccc22914ec9a7e324b748668d78fcc0856071c2774a`; the receipt records exit code `2`, `reference_status=error`, and elapsed time `2.515` seconds. The earlier `subsystem-run-07` receipt SHA-256 is `730e134a37024fa7698906ef6693907ccbeb3511b68f207eb9ccb51820d49312`; launch SHA-256 is `88f3a346505adac568f6a03e5aff2d69351919d19f97b4bc0d76933282e9e302`.

Run from the worktree with Python 3.12 and JDK 17:

```powershell
$env:TEMP = 'G:\Temp\Codex\psprecomp\vsh-registry-20261022\tmp'
$env:TMP = $env:TEMP
py -3.12 tools/pspref/registry/run_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --output 'G:\Temp\Codex\psprecomp\vsh-registry-20261022\<run-name>' `
  --seconds 120
```

The final JSON report is written to `<output>\reference.json`; the receipt records the boot status, timeout, source identities, and report status.
