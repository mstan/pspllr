# Boot gap enumeration: current canonical stop to the first real interrupt

**2026-09-21 status note:** this is historical enumeration. Groups A and B
have qualified reached implementations; canonical replay then exposed the
memlmd BFC buffer dependency omitted below. The prediction that C immediately
follows B is superseded. A SystemTime counter read alone cannot pass Step 7
gate 3, which also requires reached timer deadlines and clock controls.
[PLAN.md](../../PLAN.md) and its linked integration records define the current
frontier, queue and acceptance gates.

Date 2026-09-12. Produced for the owner-authorized method change recorded in
[PLAN.md](../../PLAN.md): enumerate every device/MMIO and cache dependency between the current
canonical stop and the Step 7 interrupt gates **in advance**, so the boot stops being advanced one
probe at a time.

Machine-readable companion: [BOOT-GAP-ENUMERATION-20260912.json](BOOT-GAP-ENUMERATION-20260912.json).

This is an **enumeration and evidence-class plan**, not an admission. Nothing here authorizes
admitting a register. Every row states the evidence class the repository's rules would require.
Inferences are labelled. Disproved theories are recorded in section 8.

---

## 0. Anchors

| Item | Value |
|---|---|
| Canonical stop (profile-ON) | PC `0x88059678`, word `0xac350020` (`SW s5,0x20(at)`), store `0xbde00020` = `0x00000033`, rejected "unsupported KIRK MMIO register write" |
| Retired / cycle | 20,647,459 / 21,206,065; 73 completed KIRK jobs |
| Report | `F:\Projects\psprecomp\psprecomp\build-step7-review\boot-cache1b-bfc-01\last_run_report.json` |
| Prior stop (profile-OFF control) | PC `0x88000960`, `CACHE 0x1b,-64(a0)`, EA `0xbfc00a00`, 20,647,417 retired (`build-step7-review\boot-memlmd-scratch-01\last_run_report.json`) |
| CPU state at stop | `Status = 0x00008600` (IE=0, EXL=0, IM = IM1\|IM2\|IM7); runtime `interrupt_control_enabled = true`; `Cause = 0x1c` (ExcCode 7, data bus error); `EPC = 0x88059678`; vector `0x88021440` |
| Jpcsp oracle | `F:\Projects\psprecomp\jpcsp-reference\20260907-02\qualification-d-01..03\trace.jsonl`, 8117 records each: 59 `firmware_module_entry`, 468 `mmio_first` + 468 `mmio_summary`, 12 `hle_substitution`, 28 handler groups |
| uofw source | `F:\Projects\psprecomp\refs\uofw\src` |

### 0.1 Reboot-image base for memlmd: `0x88057C00` (derived, verified at 5 independent points)

uofw's `memlmd.c` is a module-relative listing. The 6.61 `reboot_01g.bin` copy loads text and data
contiguously at **`0x88057C00`** (`0x88058FB8 - 0x13B8`):

| uofw offset | symbol (`refs\uofw\src\kd\memlmd\memlmd.c`) | reboot address | Independent confirmation |
|---|---|---|---|
| `0x13B8` | `module_start` (line 1716) | `0x88058FB8` | Jpcsp `firmware_module_entry` seq 170: `sceMemlmd.module_start`, address `0x88058FB8` |
| `0x1418` | KIRK IRQ handler body (lines 1750-1788) | `0x88059018` | registered at `memlmd.c:1963` with `a2 = 0 + 5144 = 0x1418` |
| `0x1498` | `sub_00001498` bus-clock RMW (line 1791) | `0x88059098` | PSPRecomp trace 20,647,347-20,647,355 runs `lw/and/or/sw 0x50(0xbc10)` at `0x880590bc`/`0x880590d8`, storing `0x00000080` |
| `0x19E0` | `sub_000019E0` async KIRK transport (line 2206) | `0x880595E0` | PSPRecomp trace 20,647,381: `0x880595e0 = 0x27bdffe0` (`addiu sp,sp,-32`), matching `sp = sp - 32` |
| `0x271C` | memlmd `system` struct | `0x8805A31C` | PSPRecomp trace 20,647,452 stores `1` to `0x8805a31c` |

Derived layout: self-test buffer `0x8805A300` (28 bytes), `system.operation` `0x8805A31C`,
`system.utils_flag` `0x8805A324`, `system.result` `0x8805A328`, `system.status_pattern` `0x8805A32C`.
Cross-check: the report's captured KIRK command-15 transaction has `source = destination =
0x0805a300`, `input_size = 28`, all-zero input - exactly `InitSys`'s self-test buffer
(`memlmd_02.c:996-1002`: zero `0x1C` bytes, then `sceUtilsBufferCopyByPolling(buf, buf, 0xF)`).

### 0.2 The two uofw memlmd sources and which is authoritative for what

| File | What it is | Use it for |
|---|---|---|
| `refs\uofw\src\kd\memlmd\memlmd.c` | raw disassembly listing of the **01g** module (register-level, `v0 = 0xBDE00000; *(s32*)(v0+32) = ...`) | exact 01g control flow and instruction order |
| `refs\uofw\src\kd\memlmd\memlmd_02.c` | clean C reimplementation, header `MemLmd Module PSP **02g** fw 6.60 clone` (`memlmd_02.c:1-14`) | **register names and programming model** |

They agree offset-for-offset on the register block. The one place they differ is the polling
epilogue (section 8, D2). This document uses `memlmd_02.c` for naming and `memlmd.c` for 01g flow.

---

## 1. Where the current stop actually is

`sub_000019E0` (`memlmd.c:2206-2338`) == `SemaphoreAsync` (`memlmd_02.c:1062-1125`), memlmd's
**interrupt-driven** KIRK transport, reached from `sceUtilsBufferCopyWithRange`
(`memlmd.c:2365-2375`, poll flag `t1 = 0`). Side-by-side with the PSPRecomp trace:

```
memlmd_02.c:1074  sceKernelDcacheWritebackInvalidateRange(out_buf, out_len)
                       -> 0x88059b7c -> 0x88000930 ... 0x88000960  CACHE 0x1b,-64(a0) x4 over 0xBFC00A00..AC0
memlmd_02.c:1079  intr = sceKernelCpuSuspendIntr()
                       -> 0x88059638 -> 0x88059b04 -> 0x88025e40  MFIC v0,$0 / MTIC $0,$0
memlmd_02.c:1085  KIRK_SET_COMMAND(mode)             -> 0x8805965c  sw s4,0x10(at)   = 8
memlmd_02.c:1086  system.operation = OP_ASYNC_SEMA   -> 0x88059660  sw s6,0xa31c(s0) = 1
memlmd_02.c:1087  KIRK_SET_SOURCE_ADDR(in)           -> 0x88059668  sw s1,0x2c(at)   = 0x1FC00A00
memlmd_02.c:1088  KIRK_SET_DEST_ADDR(out)            -> 0x88059670  sw s2,0x30(at)   = 0x1FC00A00
memlmd_02.c:1089  KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN(0x33)
                                                     -> 0x88059678  sw s5,0x20(at)   = 0x33   <-- REJECTED
memlmd_02.c:1090  KIRK_SET_PROCESSING_PHASE(1)       -> start phase 1
memlmd_02.c:1092  sceKernelCpuResumeIntrWithSync(intr)
memlmd_02.c:1094  sceKernelWaitEventFlag(utils_flag, 1, 0x21, 0, 0)          <-- BLOCKS
memlmd_02.c:1097  KIRK_SET_END_ASYNC_PROCESSING_PATTERN(0x33)
                                                     -> 0x880596B0  sw ...,0x24(at)  = 0x33
```

The K1-to-physical conversion at `0x8805964c`/`0x88059650` is `ins rX,$0,29,3` (clear bits 29-31),
matching `((u32)in_buf) & 0x1FFFFFFF` at `memlmd_02.c:1082-1083`.

**The single most important finding in this document.** The instruction after the rejected store
arms a KIRK phase-1 job, and four lines later the thread blocks on an event flag that **only the
KIRK completion interrupt can set** (`memlmd_02.c:855-869`, `InterruptHandler` -> `sceKernelSetEventFlag`).
There is no polling fallback on this path. Admitting `0xBDE00020` therefore does not advance the
boot by a few instructions - it lands directly on the whole Step 7 interrupt delivery/return stack
plus a ThreadMan event-flag wake. **KIRK and interrupt delivery cannot be sequenced as separate
work items.** `KIRK_DEVICE.md` currently states "unrelated interrupt admission rejects": the KIRK
model has no interrupt output at all, and needs one.

---

## 2. Deliverable 1: the ordered path from the stop to the Step 7 gates

### 2.1 Status.IE / MTIC 1: already behind us

Allegrex `MFIC`/`MTIC` operate on the interrupt-control state named `INTR_CTRL_STATE`
(`refs\uofw\include\common\common.S:44`). Evidence that this is `Status` bit 0 (IE):

| Source | Citation | Content |
|---|---|---|
| uofw | `refs\uofw\src\kd\interruptman\end.S:6-9` | `sceKernelCpuSuspendIntr: mfic $v0,$0 ; mtic $zr,$0` |
| uofw | `refs\uofw\src\kd\interruptman\end.S:21-27` | `sceKernelCpuResumeIntrWithSync: sync` falling into `sceKernelCpuResumeIntr: mtic $a0,$0` |
| uofw | `refs\uofw\src\kd\interruptman\end.S:38-41`, `:69` | handler trampoline clears `Status` bit 0 in software (`ins $t6,$0,0,1 ; mtc0 $t6,$12`) around the handler call and issues `mtic $0,$0` afterwards. This shows firmware manages both; it does **not** show that `MTIC` writes `Status` bit 0 (orchestrator correction, 2026-09-12) |
| uofw | `refs\uofw\src\kd\interruptman\interruptman.c:1036-1041` | `void sceKernelCpuEnableIntr() { asm("mtic %0, $0" : : "r" (1)); }` - the only unconditional enable in the tree, with **no caller anywhere in uofw** |
| Jpcsp | `jpcsp-reference\20260907-02\source\src\jpcsp\Allegrex\Instructions.java:752-760` | `MFIC` returns `hasFlag(processor.cp0.getStatus(), STATUS_IE)` |
| Jpcsp | same file `:771-790` | `MTIC` calls `processor.setInterruptsEnabled(value != 0)` |

**Inference (labelled), relevant to `beads-tud.23.2`:** PSPRecomp models MTIC in a separate
`interrupt_control` latch while `Status` bit 0 stays 0 (`main.cop0.status = 0x00008600` with
`interrupt_control_enabled = true`). The oracle models them as the same bit; the firmware source is consistent with either reading. This is
*not* a hardware capture; `beads-tud.23.2` still needs the raw instruction-level evidence before
the CPU model changes. The enumeration below assumes the delivery predicate is
`IE && !EXL && !ERL && (Cause.IP & Status.IM)`.

**MTIC 1 has already happened.** The report's trace tail shows `interrupt_control_enabled` toggling
`true -> false -> true` across suspend/resume pairs at trace sequences 20,647,331 / 20,647,337 /
20,647,361 / 20,647,435. The remaining Step 7 gates are **assertion, masking, acknowledgement,
delivery and return**, not enabling.

InterruptMan's `IntrManInit` (`interruptman.c:120-155`, the module bootstart at `interruptman.c:53`)
ends with `sceKernelCpuResumeIntr(oldIc)` (`:149`) - it *restores*, never forces. In the actual
01g boot the enable therefore comes from loadcore's or ThreadMan's driver loop; **uofw cannot cite
the exact instruction**, because `refs\uofw\src\kd\threadman\` contains only
`Makefile`/`exports.exp`/`threadman.c`, `threadman.c:6` still carries the `// TODO: add
SCE_MODULE_BOOTSTART` marker, `sceKernelStartThread` (`threadman.c:2415-2418`) has an empty body,
and there are 258 `// TODO: Reverse function` markers. This is a real gap in the reference, not an
inference; PSPRecomp's own trace is the better evidence that it already happened.

### 2.2 The first interrupt is the KIRK/memlmd interrupt, not a timer or vblank

`memlmd_02.c:34` defines `#define KIRK_INTERRUPT 0x18` (= 24). `InitSys` (`memlmd_02.c:954-1007`)
registers `InterruptHandler` on it (`:959`) and enables it (`:962`) during `module_start`
(`memlmd_02.c:811-814`). Corroboration:

- PSPRecomp report `intc_init_banks[0].enabled_mask = 0x01c80000` - bits 19 (THREAD0), 22 (DMA0),
  23 (DMA1), **24 (MEMLMD)**. No timer bit (15-18) and no vblank bit (30) is enabled yet.
- Jpcsp `trace.jsonl` seq 171, **identical in d-01, d-02 and d-03**: `read 32 0xBC300000` at PC
  `0x88022E74` returning `0x01000000` - bit 24.
- Jpcsp `MMIOHandlerKirk.java:547-555`: `completePhase1()` calls
  `RuntimeContextLLE.triggerInterrupt(getProcessor(), PSP_MEMLMD_INTR)`.

PLAN.md's working assumption ("a real timer delivery") is superseded: SysTimer and vblank arrive
later. The vblank INTC ack write (`0xBC300000 = 0x40000000`) first appears at PC `0x88022F6C`,
well past this window.

### 2.3 Ordered path (no new module boundary is crossed before the gate)

| # | Step | Reboot address | uofw citation | Jpcsp evidence |
|---:|---|---|---|---|
| 0 | `sceMemlmd.module_start` (already entered) | `0x88058FB8` | `memlmd.c:1716`; `memlmd_02.c:811-814` | seq 170, all 3 runs |
| 1 | `InitSys`: register + enable IRQ 24, create `SceUtils1024` sema and event flag, self-test KIRK cmd `0xF` via the **polling** path | `0x880592DC` | `memlmd_02.c:954-1006`; `memlmd.c:1956-1996` | report `kirk_runtime.last_completed_transaction` = cmd 15, 28 bytes at `0x0805a300` |
| 2 | `sceKernelDcacheWritebackInvalidateRange` over the A00 scratch | `0x88000930`-`0x88000968` | `sysmem\start.S:689-703`; called at `memlmd_02.c:1074` (NID `0x34B9FA9E`, `pspsdk\src\kernel\UtilsForKernel.S:81`) | none (see section 6.1) |
| 3 | **current stop**: `KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN(0x33)` | `0x88059678` | `memlmd_02.c:22, 1089` | seq 174: `write 32 0xBDE00020 = 0x00000033 @pc 0x88059678`, identical all 3 runs |
| 4 | `KIRK_SET_PROCESSING_PHASE(1)` | `0x8805967C`+ | `memlmd_02.c:18, 1090` | `write:32:0xBDE0000C` count 601 in all 3 runs |
| 5 | `sceKernelCpuResumeIntrWithSync` (`sync` + MTIC restore) | `0x88025e6c` | `interruptman\end.S:21-27` | - |
| 6 | `sceKernelWaitEventFlag(utils_flag, 1, 0x21, 0, 0)` - **blocks** | ThreadMan | `memlmd_02.c:1094`; NID `0x402FCF22` = `pspsdk\src\kernel\ThreadManForKernel.S:114` | - |
| 7 | ThreadMan dispatches another thread **if** the wait actually blocks | ThreadMan | - | - (see 2.4) |
| 8 | KIRK phase 1 completes, asserts IRQ 24 | device | not in uofw | Jpcsp `MMIOHandlerKirk.java:547-555` |
| 9 | INTC raises `Cause.IP2`; CPU vectors to `EBase = 0x88021440` | CPU | vector install: `exceptionman\excep.S:3-11` (`ctc0 $a0,$9`, `mtc0 $a0,$25`) | Jpcsp `MMIOHandlerInterruptMan.java:136-138` (`triggerInterruptException(..., IP2)`) |
| 10 | `intrExcepHandler` entry; `cfc0 $v0,$13` nesting check | InterruptMan | `interruptman\start.S:34-42` | - |
| 11 | Context save prologue: `CACHE 0x18` on 3-4 interrupt-stack lines before the spill | InterruptMan | `interruptman\start.S:43-45` (`52($sp)`, `64($sp)`, `128($sp)`), `:94`, `:501-502`, `:544`, `:789` | - |
| 12 | Dispatcher scans the three **masked-pending** INTC banks | `0x88022E74/78/7C` | `interruptman\start.S:106,120-122` (`lw $ra,0($v0)`, `lw $v1,16($v0)`, `lw $at,32($v0)`) | seq 171/172/173: reads of `0xBC300000`/`0xBC300010`/`0xBC300020` at exactly those three PCs |
| 13 | memlmd `InterruptHandler` runs | `0x88059018` | `memlmd_02.c:855-869`; `memlmd.c:1750-1788` | - |
| 14 | handler reads `0xBDE00014` (result) and `0xBDE0001C` (status), sets `operation = OP_IDLE`, writes `KIRK_SET_END_PROCESSING_PATTERN(status)` to `0xBDE00028`, `sync` | `0x88059018`+ | `memlmd_02.c:858-862` | `read:32:0xBDE00014` count 599; `write:32:0xBDE00028` count 602 |
| 15 | handler calls `sceKernelSetEventFlag(utils_flag, 1)` (NID `0x1FB15A32`) | ThreadMan | `memlmd_02.c:863`; `pspsdk\src\kernel\ThreadManForKernel.S:108` | - |
| 16 | InterruptMan restores context and returns with `eret` | `sub_1020` | `interruptman\start.S:1261-1265` (`mtc0 $ra,$14 ; ... ; eret`); 18 `eret` sites total in that file | - |
| 17 | ThreadMan re-dispatches memlmd; `WaitEventFlag` returns | ThreadMan | - | - |
| 18 | `KIRK_SET_END_ASYNC_PROCESSING_PATTERN(0x33)` | `0x880596B0` | `memlmd_02.c:23, 1097` | seq 175: `write 32 0xBDE00024 = 0x00000033 @pc 0x880596B0`, identical all 3 runs |
| 19 | if `status_pattern & 0x10`: phase 2 - `0x20 = 2`, `0x0C = 2`, wait again, `0x24 = 2` | `0x880596C0`+ | `memlmd_02.c:1105-1121` | not distinguishable in the trace |
| 20 | SystemTime counter read | `0x8803D4F4` | - | seq 176: `read 0xBC600000`, count 139,799 / 130,438 / 109,686 |
| 21 | CPU/bus-frequency RMW | `0x8802E858` / `0x8802E85C` | - | seq 177/178: `read 0xBC200000` then `write 0xBC200000 = 0x00010100` |
| 22 | `sceModuleManager.module_bootstart` | `0x8805F448` | - | seq 179 |
| 23 | `sceInit.module_bootstart` | `0x8806794C` | - | seq 180 |
| 24 | `sceLoadExec.module_bootstart` | `0x8806A9A0` | - | seq 181 |
| 25 | `sceLowIO_Driver.module_start` (**first module past the window**) | `0x88076E30` | - | seq 182 |

**Steps 3-18 all occur inside `sceMemlmd.module_start`.** Step 7 gates 2 and 4 ("required interrupt
sources assert, mask, acknowledge and deliver through the guest handler" and "firmware returns from
a delivered timer/device interrupt with correct CPU state") are decided **without crossing a single
further module boundary**. The answer to "where does ThreadMan start scheduling" is
`sceThreadManager.module_bootstart` at `0x88040768` (Jpcsp seq 142), which PSPRecomp has already
executed - its SystemTime startup writes at `0x8803CE74`-`0x8803CF98` are in the report's
`system_time_init_registers`. What has not happened is the first *context switch*.

### 2.4 Is a context switch actually required? (unresolved, labelled inference)

Interrupts are re-enabled at step 5, **before** the `WaitEventFlag` at step 6. With the runtime's
current synthetic `command8_latency_cycles = 7`, KIRK completion and IRQ 24 would very likely land
inside that window, the handler would set the event flag, and `WaitEventFlag` would return without
blocking - satisfying Step 7 gates 2 and 4 with no ThreadMan context switch. With a realistic
latency (Jpcsp models 360 us per 0x1000 bytes, `MMIOHandlerKirk.java:568-572`) the thread blocks and
a context switch becomes mandatory. **Treat "first context switch" as probable, not certain.**

---

## 3. Deliverable 2a: MMIO dependencies in the window

Counts are Jpcsp whole-run (75 s) totals from d-01, with d-02/d-03 in parentheses where they differ
materially. A 75 s count over-states the first-frame requirement and is used only to rank effort,
never to justify an admission.

### 3.1 KIRK - `0xBDE00000`, physical `0x1DE00000` (Jpcsp group `MMIOHandlerKirk`)

Two naming sources: `refs\uofw\include\common\hardware.h:61-95` (partial) and
`refs\uofw\src\kd\memlmd\memlmd_02.c:16-26` (**complete**, including `0x20` and `0x24`).

| Offset | Name (source:line) | R/W | First toucher in window | Jpcsp count | Runtime coverage | Evidence class required |
|---|---|---|---|---|---|---|
| `0x20` | `KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN` (`memlmd_02.c:22`) | W `0x33`, and `2` on phase 2 | `SemaphoreAsync` @`0x88059678` (`memlmd_02.c:1089`) | 455, **identical in all 3 runs** | **REJECTED** - not a case in the write switch, falls to `kirk_device.cpp:421` default | **Source-backed model, plus one hardware confirmation.** The name, the write order (arm before start), and the two values ever written on the boot path (`0x33`, `2`) are source-backed. What is *not* source-backed is whether the phase-completion interrupt is conditioned on `status & pattern`. Model it as such, mark the conditioning an explicit unqualified generalization, and confirm with one capture. |
| `0x24` | `KIRK_SET_END_ASYNC_PROCESSING_PATTERN` (`memlmd_02.c:23`) | W `0x33`, and `2` on phase 2 | `SemaphoreAsync` @`0x880596B0` (`memlmd_02.c:1097`) | 455, identical all 3 runs | **REJECTED** (same default) | **Source-backed model.** Written only after the wait completes, mirroring the arm mask. |
| `0x0C` | `KIRK_SET_PROCESSING_PHASE` (`memlmd_02.c:18`); `HW_KIRK_START`, `PHASE1=1`/`PHASE2=2` (`hardware.h:64-66`) | W | IPL `0x0400356C`; memlmd `:1090`, `:1109` | 601 | **PARTIAL** - only `value == 1` (`kirk_device.cpp:403-408`); `2` rejects | Source-backed for the dispatch shape; **hardware capture** for what phase 2 computes. |
| `0x1C` | `KIRK_GET_PROCESSING_STATUS_PATTERN` (`memlmd_02.c:21`); bits `PHASE1_FINISH 0x01`, `PHASE2_FINISH 0x02`, `NEEDPHASE2 0x10` (`hardware.h:88-90`) | R | IPL `0x04003570`; handler `:860` | 88,564 (88,130 / 75,000) | **PARTIAL** - readable, but the model only ever produces pattern `1` | **Hardware capture** for the error bits. Firmware tests `& 0x33`, `& 0x22`, `& 0x10`, `& 0x2` (`memlmd_02.c:1034-1051`, `:1099-1117`), so `0x20` and `0x22` are real states the model cannot produce. |
| `0x14` | `KIRK_GET_PROCESSING_RESULT` (`memlmd_02.c:20`) | R | IPL `0x0400358C`; handler `:858` | 599 | ADMITTED, gated on `result_valid_` (`kirk_device.cpp:349-356`) | held |
| `0x28` | `KIRK_SET_END_PROCESSING_PATTERN` (`memlmd_02.c:24`) | W = the status word just read | IPL `0x04003584`; handler `:861` | 602 | **PARTIAL** - `kirk_device.cpp:410-419` admits only `status_pattern_ == 1 && value == 1`; an ack of `0x11`/`0x33` rejects | Source-backed for the "write back what you read" idiom; **hardware capture** for whether a partial mask partially clears. |
| `0x08` | `KIRK_SET/GET_INCOMPLETE_PROCESSING_ERROR` (`memlmd_02.c:16-17`) | W `1` | error paths only (`memlmd_02.c:1053`, `:1100`, `:1119`) | not first-touched in any 75 s run | **REJECTED** | Source-backed; reached only on a failing command. Fail-closed is acceptable. |
| `0x10` | `KIRK_SET_COMMAND` (`memlmd_02.c:19`) | W `8` | memlmd `0x8805965c` | 601 | ADMITTED (values 1,7,8,11,15,17) | held |
| `0x2C` / `0x30` | `KIRK_SET_SOURCE_ADDR` / `KIRK_SET_DEST_ADDR` (`memlmd_02.c:25-26`) | W | memlmd `0x88059668` / `0x88059670` | 600 / 601 | ADMITTED | held |
| `0x00` / `0x04` | `HW_KIRK_SIGNATURE` / `HW_KIRK_VERSION` (`hardware.h:61-62`) | R | never touched in any 75 s run | 0 | REJECTED | not required; leave fail-closed |
| *(no register)* | **IRQ 24 assertion on phase completion** | device output | `InitSys` self-test already triggers it on hardware | Jpcsp seq 171 pending `0x01000000` | **REJECTED** - `KIRK_DEVICE.md`: "unrelated interrupt admission rejects" | **Hardware capture**, batched with `0x20`. This is the load-bearing item. |

In-window KIRK items not covered: **6** (`0x20`, `0x24`, `0x0C` phase 2, `0x1C` error/needphase2
bits, `0x28` non-1 ack, IRQ assertion), plus `0x08` on the error path.

### 3.2 INTC - `0xBC300000`, physical `0x1C300000` (Jpcsp group `MMIOHandlerProxyOnCpu`)

The bank layout is established **twice, independently**:

- uofw `interruptman\start.S:1278-1290` (`sub_1050`, raw-pending save) reads `4($at)`, `20($at)`,
  `36($at)`; `:1293-1305` (`sub_1080`, enable save) reads `8($at)`, `24($at)`, `40($at)`;
  `:106,120-122` (dispatcher) reads `0($v0)`, `16($v0)`, `32($v0)`.
- Jpcsp `MMIOHandlerInterruptMan.java:208-218`: `0x00/0x10/0x20` = triggered AND enabled,
  `0x04/0x14/0x24` = triggered raw, `0x08/0x18/0x28` = enabled.

| Addr | Role | R/W | First toucher | Jpcsp count | Runtime coverage | Evidence class required |
|---|---|---|---|---|---|---|
| `0xBC300000` | bank 0 masked pending (IRQ 0-31) | R | dispatcher `0x88022E74` (`start.S:120`) | 20,236 (23,461 / 22,667) | **REJECTED** - `kRegisterOffsets{0x08,0x18,0x28}` only (`boot_interrupt_controller.hpp:200-201`, `:221-231`) | **Source-backed inference.** Two independent sources agree; the *content* is produced by our own device models, so no hardware capture is needed for the register. |
| `0xBC300010` | bank 1 masked pending (32-63) | R | `0x88022E78` (`start.S:121`) | 20,216 | **REJECTED** | source-backed inference |
| `0xBC300020` | bank 2 masked pending (64-67) | R | `0x88022E7C` (`start.S:122`) | 20,216 | **REJECTED** | source-backed inference |
| `0xBC300004`/`0x14`/`0x24` | bank 0/1/2 raw pending | R | `sub_1050` (`start.S:1280-1282`) | 0 in window | **REJECTED** | source-backed inference; reached on INTC state save/restore |
| `0xBC300008` | bank 0 enable | R/W | `0x88023D3C` (W `0x2000000F`, `IntrManInit` via `sub_1030`, `start.S:1269-1277`) / `0x88023D84` (R) | 41,278 W / 20,663 R | **ADMITTED** - bank 0 admits `0x2000000f` or `(v & ~0x01fffff0) == 0x2000000f` (`boot_interrupt_controller.hpp:119-133`); `sceKernelEnableIntr(24)` sets bit 24, inside the variable mask | held |
| `0xBC300018`/`0xBC300028` | bank 1/2 enable | R/W | `0x88023D40` / `0x88023D44` | 41,256 each | **ADMITTED** (value `0` only) | held; non-zero bank 1/2 writes would reject, not reached in window |
| `0xBC300000` (write) | ack class; Jpcsp clears only VBLANK/MECODEC/ATA/I2C (`MMIOHandlerInterruptMan.java:233-254`) | W | `0x88022F6C`, value `0x40000000` (bit 30, VBLANK) | 3,882 | **REJECTED** | **out of window** - record, do not model yet |

In-window INTC items not covered: **3** (`0x00`, `0x10`, `0x20` reads). Plus 3 raw-pending reads and
1 write-ack class immediately outside.

Note: the runtime already carries near-correct scaffolding but aimed one offset off -
`boot_interrupt_controller.hpp:204-205` defines `kBank0PendingAckOffset = 0x00` and
`kBank0PendingReadOffset = 0x04`. The **canonical dispatcher reads `0x00`**, not `0x04`; `0x04` is
only the suspend/restore helper. Neither is wired into `register_index`, so both reject today.

### 3.3 SystemTime - `0xBC600000` (Jpcsp group `MMIOHandlerSystemTime`)

| Addr | Role | R/W | First toucher | Jpcsp count | Runtime coverage | Evidence class required |
|---|---|---|---|---|---|---|
| `0xBC600000` | free-running microsecond counter | **R** | `0x8803D4F4` (ThreadMan) | 139,799 (130,438 / 109,686) - the busiest single register in the window | **REJECTED for reads** - `boot_system_time.hpp` is write-only ("SystemTime reads are not yet qualified"); only the 5 startup writes are admitted | **Hardware capture, partially held.** `HW-SYSTEMTIME-READ-20260908` gives a live non-decreasing offset-0 read; `HW-SYSTEMTIME-DIRECT-RATE-20260911` matches firmware microseconds within 0-2 ticks over 12 intervals. Missing: the epoch / startup-write effect (`HW-SYSTEMTIME-EPOCH-001`). |
| `0xBC600004/08/0C/10` | prescaler and control | W | ThreadMan `0x8803CE74`-`0x8803CF98` | 1 each | ADMITTED (exact-value writes) | held |

### 3.4 CPU/bus frequency - `0xBC200000` (Jpcsp group `MMIOHandlerCpuBusFrequency`)

| Addr | Role | R/W | First toucher | Jpcsp count | Runtime coverage | Evidence class required |
|---|---|---|---|---|---|---|
| `0xBC200000` | CPU/bus clock ratio; read-modify-write of `0x00010100`, read-back settles to `0x00010002` | R then W | `0x8802E858` (R) / `0x8802E85C` (W) | 46,366 R / 92,729 W (d-02: 104,228 / 208,454) | **NO DEVICE AT ALL** - `0x1c200000` matches no `BootPeripherals` predicate (`boot_peripherals.hpp:235-261`) | **Hardware capture.** No uofw definition found for the `0xBC2xxxxx` block. The value `0x00010100` and the read-back `0x00010002` are oracle-only facts. |
| `0xBC200004` | second ratio field | R/W | `0x880784C8` (LowIO) / `0x88301BC8` | 35 R / 5 W (d-02: 55,379 R) | NO DEVICE | out of window (LowIO); record only |

This is a **latent stop not currently visible**, because the boot has never got past `0xBDE00020`.
Jpcsp places it two first-touches after the KIRK write, in the same memlmd window (seq 177/178).

### 3.5 Already-admitted registers on this path (no action)

`0xBC100050` bit 7 (`KIRK_BUS_CLOCK`, `memlmd_02.c:33`) set by `BusClock(KIRK_BUS_CLOCK, BUS_ENABLE)`
(`memlmd_02.c:872-887`), executed by PSPRecomp at `0x880590bc`/`0x880590d8` with value `0x00000080` -
covered by `bus_clock_profile` / `bus_clock_mask = 0x00000080`. Note `sceSysreg_driver`
(`refs\uofw\src\kd\lowio\sysreg_driver.c:190-244`) writes the same register through `sub_04B8` but
only exposes bits 0-3 (ME, RegA, RegB, Edram) - memlmd pokes bit 7 with its own private macro.

### 3.6 Verified runtime coverage baseline

Re-read and confirmed directly by me (not relayed):

| Claim | Verified at |
|---|---|
| KIRK admits only offsets `{0x0C,0x10,0x14,0x1C,0x28,0x2C,0x30}`; everything else hits `default:` | `runtime\src\devices\kirk_device.cpp:348-362` (read), `:379-422` (write) |
| KIRK start admits only `value == 1` | `runtime\src\devices\kirk_device.cpp:403-408` |
| KIRK ack requires `status_pattern_ == 1 && value == status_pattern_` | `runtime\src\devices\kirk_device.cpp:410-419` |
| KIRK aperture base `0x1de00000` | `runtime\src\devices\kirk_device.hpp:20` |
| INTC admits only `0x08/0x18/0x28` | `runtime\src\memory\boot_interrupt_controller.hpp:200-201`, `:221-231` |
| Peripheral windows claimed: `0x1c100040`, `0x1c000000`, `0x1c000030`, `0x1c100004`, `0x1c100050`, `0x1c300000`, `0x1c600000`, `0x1c500000/10/20/30`, `0x1de00000` | `runtime\src\memory\boot_peripherals.hpp:235-261` |
| CACHE selectors implemented: `0x01, 0x03, 0x04, 0x08, 0x14, 0x18, 0x1a, 0x1b` | `runtime\src\memory\machine_memory.cpp:2017, 2118, 2237, 2309, 2430, 2502, 2586` |

Relayed but **not** independently re-verified by me (treat as unconfirmed): the COP0 `cfc0`/`ctc0`
control-index table, the `ObservedMemory` origin of the `memory_access_rejected` string, and the
`boot_main.cpp` line numbers for profile constants.

---

## 4. Deliverable 2b: CACHE dependencies

### 4.1 Complete uofw selector census for the kernel cache APIs

Derived by mapping every `cache 0x..` in `refs\uofw\src\kd\sysmem\start.S` to its containing label,
plus `loadcore\cache.S` and `interruptman\{start.S,end.S}`. `pspCache(op, ptr)` is
`refs\uofw\include\common\inline.h:28`.

| Sel | Operation | Emitting function (file:line) | Runtime | Evidence class required |
|---|---|---|---|---|
| `0x00` | I-cache index load tag | `sceKernelL1IcacheInvalidateRange` (`sysmem\start.S:1228`, the >=4 KiB path), `sceKernelL1IcacheProbe` (`:1299`), `sceKernelIcacheReadTagForUser` (`:1334`), `sceKernelIcacheReadTag` (`:1351`) | **NOT IMPLEMENTED** | hardware capture; also needs `TagLo`/`TagHi` **readback**, which the interpreter rejects today |
| `0x01` | I-cache index store tag, way 0 | `sceKernelL1IcacheInvalidateAll` (`sysmem\start.S:1165`); `ipl.c:100`; `me_wrapper\init.S:48` | ADMITTED (`icache_index_profile`) | held |
| `0x02` | I-cache index load data | `sceKernelIcacheReadTagForUser` (`sysmem\start.S:1341`), `sceKernelIcacheReadTag` (`:1354`) | **NOT IMPLEMENTED** | hardware capture; diagnostic API, unlikely on the boot path |
| `0x03` | I-cache index store tag, way 1 | `sceKernelL1IcacheInvalidateAll` (`sysmem\start.S:1167`); `ipl.c:101` | ADMITTED (`icache_index_profile`) | held |
| `0x04` | I-cache index/LRU invalidate | `sceKernelIcacheClearAll` (`loadcore\cache.S:54-55`, twice per iteration) | ADMITTED (`cache4_profile`) | held |
| `0x08` | I-cache hit invalidate | `sceKernelL1IcacheInvalidateRange` (`sysmem\start.S:1215,1239,1252`); `interruptman\end.S:102,106,110,119`; `interruptman\start.S:621,939,943,947,956`; `interruptman.c:511,514`; `exceptions.c` SMC idiom | ADMITTED (`cache8_profile`) | held |
| `0x10` | D-cache index load tag | `sceKernelL1DcacheWritebackAll` (`sysmem\start.S:452`), `...WritebackRange` (`:636`), `...WritebackInvalidateRange` (`:725`), `...InvalidateRange` (`:813`), `sceKernelDcachePurgeRange` (`:870,910`), `sceKernelL1DcacheProbe` (`:974`), `sceKernelDcacheReadTag(ForUser)` (`:1010,1027`), `sceKernelL1DcacheProbeRange` (`:1073`) | **NOT IMPLEMENTED** | hardware capture + `TagLo`/`TagHi` readback |
| `0x11` | D-cache index store tag, way 0 | `sceKernelL1DcacheInvalidateAll` (`sysmem\start.S:567`), `sceKernelDcachePurgeRange` (`:886,939`); `ipl.c:114`; `me_wrapper\init.S:55` | **NOT IMPLEMENTED** | hardware capture; same probe shape as `HW-ICACHE-002-20260906`, D-cache side |
| `0x12` | D-cache index load data | `sceKernelDcacheReadTag(ForUser)` (`sysmem\start.S:1017,1030`) | **NOT IMPLEMENTED** | hardware capture; diagnostic API |
| `0x13` | D-cache index store tag, way 1 | `sceKernelL1DcacheInvalidateAll` (`sysmem\start.S:569`); `ipl.c:115` | **NOT IMPLEMENTED** | batched with `0x11` |
| `0x14` | D-cache index writeback-invalidate | `sceKernelL1DcacheWritebackInvalidateAll` (`sysmem\start.S:520,523`), `sub_15E8` (`:1772-1773`); `loadcore\cache.S:27-28` | ADMITTED (`cache14_profile`) | held |
| `0x18` | D-cache create dirty exclusive | **`intrExcepHandler` prologue (`interruptman\start.S:43-45`: `52($sp)`, `64($sp)`, `128($sp)`), `:94`, `:501-502`, `:544`, `:789`**; `sceKernelDeflateDecompress` (`sysmem\start.S:2627`); `loadexec\kl4e.S:450`; `sysmem\memory.c:1851` | ADMITTED (`cache18_profile`, `RetainSelectedLine01g`) | held selector; **operand class unconfirmed** - the interrupt path uses `$sp`-relative kernel-stack lines, not the K0 heap the profile was captured against |
| `0x19` | D-cache hit invalidate (no writeback) | `sceKernelL1DcacheInvalidateRange` (`sysmem\start.S:791,821,828`) | **NOT IMPLEMENTED** | hardware capture; adjacent to the held `0x1A`/`0x1B` captures and cheap to batch with them |
| `0x1A` | D-cache hit writeback | `sceKernelL1DcacheWritebackAll` (`sysmem\start.S:465,472`), `...WritebackRange` (`:611,644,651`); `interruptman\start.S:622`; `interruptman.c:510,513,1020`; `exceptions.c:254` | ADMITTED (`cache1a_profile`) | held |
| `0x1B` | D-cache hit writeback-invalidate | `sceKernelL1DcacheWritebackInvalidateRange` (`sysmem\start.S:700,733,740`) - **the routine PSPRecomp executes at `0x88000930`-`0x88000968`**; `interruptman\end.S:101,105,109,118`; `interruptman\start.S:938,942,946,955` | ADMITTED (`cache1b_profile` + `cache1b_bfc_profile`) | held |

Distinct selectors reachable from this window and beyond: **15**. Not implemented: **6**
(`0x00`, `0x02`, `0x10`, `0x11`, `0x12`, `0x13`, `0x19` - which collapse to 3 probe families:
index-store-tag D, index-load-tag I+D, hit-invalidate D).

### 4.2 Cache items specifically on the interrupt-delivery path

| Item | Citation | Status |
|---|---|---|
| `CACHE 0x18` on `$sp`-relative kernel interrupt-stack lines, 3-4 sites before the register spill | `interruptman\start.S:43-45,94` | admitted selector, **unconfirmed operand class** (Q4) |
| `CACHE 0x1B` + `CACHE 0x08` pairs patching the `mod_327C` / `mod_32D4` / `mod_0DC4` handler stubs | `interruptman\end.S:101-119` | admitted |
| `sync` immediately after the KIRK ack, and inside `sceKernelCpuResumeIntrWithSync` | `memlmd_02.c:862`; `interruptman\end.S:21` | needs the runtime's `dispatch_barrier` to accept an MMIO-adjacent `sync` (`runtime\src\cpu\interpreter.cpp:689-700`) |
| Writeback-invalidate **before** the KIRK DMA; **no post-completion invalidate** on either path | `memlmd_02.c:1068-1077` (`SemaphoreAsync`) and `:1016-1024` (`Semaphore`) - both call `sceKernelDcacheWritebackInvalidateRange`/`...All` once, before arming, and never again | firmware relies on the pre-DMA writeback-invalidate leaving the destination lines absent. `KIRK_DEVICE.md` states DMA writes do not invalidate cached CPU values; with no post-DMA op, correctness depends on the invalidate half of `0x1B` having actually evicted the destination lines (Q5) |

`skip_size_check = 1` selects `sceKernelDcacheWritebackInvalidateAll` (`memlmd_02.c:1024`, `:1077`),
i.e. the whole-cache `CACHE 0x14` loop of 2048/4096 iterations (`sysmem\start.S:512-521`). That is
the path already exercised by the completed command-15 self-test.

---

## 5. Deliverable 3: proposed batching

Five groups replace what is otherwise on track to be roughly twenty separate one-register
probe/review/admit cycles.

| # | Group | Items | Step | Blocking | Rationale |
|---:|---|---:|---|---|---|
| **A** | **KIRK asynchronous command interface as memlmd command 8 uses it** - `0x20` arm pattern, `0x24` end-async pattern, `0x0C` phase 2, `0x1C` error/`NEEDPHASE2` bits, `0x28` ack with a non-`1` pattern, `0x08` error clear, **and the phase-completion IRQ-24 output** | 7 | 9 (device), unblocks 7 | **YES - the only thing blocking the canonical boot** | `memlmd_02.c:16-26` supplies a complete source-backed register map, so most of this is a **device-level model, not a capture**. One hardware session (issue a command through `sceUtilsBufferCopyWithRange`, sample `0x1C`/`0x28` and the INTC bit-24 pending state around it) settles the two genuinely unqualified questions: whether IRQ assertion is conditioned on the `0x20` pattern, and whether a partial `0x28` mask partially clears. `KIRK_DEVICE.md` must be amended: the device needs an interrupt output. |
| **B** | **INTC pending/dispatch, delivery and return** - `0xBC300000/10/20` masked-pending reads, `0xBC300004/14/24` raw-pending reads, `Cause.IP2` assertion from INTC, MTIC/`Status.IE` coupling (`beads-tud.23.2`), interrupt entry at `EBase`, `eret` return, `CACHE 0x18` operand class on the interrupt stack | 8 | **7** | **YES - immediately after A** | Register semantics are settled by two independent sources (uofw `interruptman\start.S` and Jpcsp `MMIOHandlerInterruptMan`), so this is a **source-backed model**. The single hardware item is `beads-tud.23.2`. Passes Step 7 gates 2 and 4. |
| **C** | **SystemTime guest clock read** - `0xBC600000` read, epoch / startup-write effect | 2 | 7 | No, but it is the busiest register in the window (139,799 ops) and will stop the boot within microseconds of B | Rate and monotonicity already held (`HW-SYSTEMTIME-READ-20260908`, `HW-SYSTEMTIME-DIRECT-RATE-20260911`); only `HW-SYSTEMTIME-EPOCH-001` remains. Passes Step 7 gate 3. |
| **D** | **CPU/bus frequency `0xBC200000`** - read, RMW write `0x00010100`; plus `0xBC200004` for LowIO | 3 | 9 | No - next stop after C | Needs a whole new device: nothing in `BootPeripherals` claims `0x1c200000`. No uofw definition exists; entirely a hardware capture. |
| **E** | **Allegrex cache index/tag completion** - `CACHE 0x00`, `0x02`, `0x10`, `0x11`, `0x12`, `0x13`, `0x19`, plus `TagLo`/`TagHi` readback | 8 | 6 | No - reached on the `*All`, `Purge*` and large-`*Range` cache routines | Three probe families: (i) D-cache index store tag `0x11`/`0x13` - same shape as `HW-ICACHE-002-20260906`; (ii) index load tag `0x00`/`0x10` plus tag readback - one probe covers both caches; (iii) D-cache hit invalidate `0x19` - batch with the existing `0x1A`/`0x1B` capture harness. This moves Step 6 off 5/5; the denominator change must be explained in PLAN.md. |

**Horizon (enumerate now, model later).** The first module past the gate is
`sceLowIO_Driver.module_start` (Jpcsp seq 182) with **29 new first-touches**: Power
`0xBE300004/24/44`; DMACplus `0xBC800100/10C/110/150/154/158/15C/160`; LCDC `0xBE140000`-`0xBE14004C`
(15 registers); sysreg `0xBC100060`. Then `sceGE_Manager` (29), `sceATA_ATAPI` (2), `sceUmdMan` (44),
`sceDisplay_Service` (62), `sceController` (1), `scePower` (5), `sceMSstor` (73), `sceAudio` (14),
`sceHP_Remote` (9), `sceWlan` (2), `sceRegistry` (8), `sceMgr` (2), `sceMeCodecWrapper` (17),
`sceVshCommonUtil` (3), `vsh_module` (10). Full per-module lists are in the JSON companion. These
belong to Steps 9/10/12/13.

Note for section B: uofw has **no unified `sceLowIO_Driver` module** -
`refs\uofw\src\kd\lowio\` contains only `gpio.c`, `lcdc.c`, `nand.c`, `sysreg_driver.c`,
`exports.exp` with no `SCE_MODULE_BOOTSTART` and no `i2c.c` at all (`lowio_i2c.h` is a header with
no implementation). Expect less source backing for group F than for A-E.

---

## 6. Deliverable 4: what the Jpcsp trace cannot tell us

Beyond the limits already in [JPCSP_ORACLE.md](../JPCSP_ORACLE.md).

### 6.1 No cache operations at all - structurally

The trace schema has no cache record type. The complete event-kind census of
`qualification-d-01\trace.jsonl` (8117 records) is: `ge_list` 3570, `display_framebuf` 3517,
`mmio_first` 468, `mmio_summary` 468, `firmware_module_entry` 59, `hle_substitution` 12,
`hle_summary` 12, `display_capture_due` 3, `display_gl_framebuffer` 3, and one each of
`trace_start`, `display_ge_dirty_first`, `mmio_summary_begin`, `hle_summary_begin`, `trace_end`.

Worse, two of the twelve installed HLE trampolines are
`reboot.hlePreIplIcacheInvalidateAll` (`0x000102A0`) and
`reboot.hlePreIplDcacheWritebackInvalidateAll` (`0x000102D8`) - Jpcsp *replaces* cache maintenance.
**Every cache claim in section 4 comes from uofw source plus PSPRecomp's own trace, never Jpcsp.**

### 6.2 KIRK `0x20` and `0x24` are inert in Jpcsp

`MMIOHandlerKirk.java:645-646` and `:667-668` store and return them as plain fields
(`statusAsync`, `statusAsyncEnd`) with no side effect, and `completePhase1()` (`:547-555`) asserts
`PSP_MEMLMD_INTR` unconditionally regardless of what was written to `0x20`. Jpcsp therefore
establishes **that** the firmware writes `0x33` at `0x88059678`/`0x880596B0` and that a MEMLMD
interrupt follows, but nothing about what those registers do. The functional model in group A comes
from `memlmd_02.c`, not from Jpcsp.

### 6.3 144 native code replacements, several inside the kernel we execute

By name: 37 `memset`, 22 `memcpy`, 14 `memcpySequence`, 12 `strlen`, 10 `strcmp`, 9 `strncpy`,
9 `strncmp`, 8 `memset32`, 8 `memcmp`, 4 `strchr`, 4 `memmove`, 2 `sceKernelUtilsSha1Digest`, and
one each of `strcpy`, `strcat`, `sceKernelDeflateDecompress`, `numberHighestOneBit`, `TestGpio`.
Sites inside our own address space include `sceKernelDeflateDecompress` at `0x88001EF4`,
`sceKernelUtilsSha1Digest` at `0x8800F510`-`0x8800F578`, `memset32` at `0x88008864`, and `memcmp` at
`0x88057C6C` - **inside memlmd itself**. Instruction counts, cache footprints and timing are
therefore not comparable; only **ordering and register identity** are.

### 6.4 Simulated pre-IPL; 123 of 468 first-touches are not our requirements

123 first-touches (seq 15-137) occur before `sceInterruptManager.module_bootstart`, mostly at PCs
`0x0400xxxx`/`0x040Exxxx` (IPL) and `0xBFC00Cxx`, which PSPRecomp's pre-kernel handoff never
executes. The gate checklist already states these are not automatically PSPRecomp requirements.

### 6.5 An unexplained divergence: UART4

Jpcsp executes `0xBE4C0024`-`0xBE4C0044` from reboot at `0x88603D6C`-`0x88603ECC` (seq 128-136).
PSPRecomp has no UART device and has not stopped there in 20.6M instructions, so either that path
is conditional on a debug flag Jpcsp sets, or the two boots differ before this point. Worth one
check; not a blocker.

### 6.6 75 seconds of menu idle

Whole-run counts over-state first-frame requirements and are used here only to rank effort.

### 6.7 Personalized inputs

Jpcsp's 216 CMD8-personalized `~PSP` wrappers are an emulator compatibility identity, not PSP keys,
and its staged `flash1` is 6.60 ME-1.6 alongside 6.61 firmware. Neither qualifies hardware reset
state.

### 6.8 What the three runs *do* establish

The eight memlmd-window first-touches are byte-identical in d-01/d-02/d-03 except the free-running
`0xBC600000` sample (`0x0018A781` / `0x001864CD` / `0x001C21DC`). `0xBDE00020` and `0xBDE00024` are
written exactly **455 times in every run**. That is strong evidence of a deterministic path, and no
evidence at all about hardware register behaviour.

---

## 7. Open questions this enumeration did not settle

| ID | Question | Why it matters |
|---|---|---|
| Q1 | Is KIRK's phase-completion interrupt **conditioned** on `status & INIT_ASYNC_PROCESSING_PATTERN`? The name says so; nothing measured does. | Decides whether group A's model can be source-only or needs the capture. |
| Q2 | `beads-tud.23.2`: is Allegrex `MTIC` literally `Status` bit 0? Jpcsp `Instructions.java:752-790` models it that way; uofw `end.S:38-41` only shows firmware clearing `Status.IE` in software around handlers. Neither is hardware evidence; no capture exists. | Determines the entire interrupt-delivery predicate. |
| Q3 | Does `sceKernelWaitEventFlag` at `memlmd_02.c:1094` actually block, or does the IRQ land in the resume window first? | Decides whether Step 8 (first context switch) is coupled into group B. |
| Q4 | Does `cache18_profile`'s admitted predicate cover `$sp`-relative kernel interrupt-stack lines? | `CACHE 0x18` sits in the interrupt-entry prologue (`start.S:43-45`); if not, group B stops on its first delivery. |
| Q5 | After the KIRK DMA writes `0x1FC00A00`, does the guest read it back through a cached alias? There is **no post-DMA invalidate** in either memlmd path. | `KIRK_DEVICE.md` says DMA writes do not invalidate cached CPU values; correctness rests on the pre-DMA `0x1B` having evicted those lines. |
| Q6 | What is `0xBC200000`? No uofw definition exists for the `0xBC2xxxxx` block. | Group D is a blind device otherwise. |
| Q7 | Does `0xBDE00028` accept a partial acknowledge mask (`0x11`, `0x33`)? The runtime requires exactly `1`. | The handler writes back whatever `0x1C` returned (`memlmd_02.c:861`). |
| Q8 | Did PSPRecomp already silently diverge at the `InitSys` self-test? On hardware, the polling command-`0xF` completion asserts IRQ 24 and the handler's `else` branch acks it (`memlmd_02.c:864-866`). PSPRecomp's KIRK model has no interrupt output, so that handler never ran. | If the firmware depends on that ack having happened, state is already wrong at the current stop. |

---

## 8. Disproved / corrected during this work

| # | Claim | Verdict |
|---|---|---|
| D1 | "`sceKernelCpuSuspendIntr` is defined at `kd/sysmem/intr.S:6-9`." | **False.** That file defines only the private, unexported `suspendIntr`/`resumeIntr`. The exported bodies are `kd/interruptman/end.S:6-27` (kernel) and `kd/usersystemlib/intr.S:20-102` (user). Verified directly. |
| D2 | "uofw's `memlmd_02.c` polling path returns without acknowledging (`return KIRK_GET_PROCESSING_RESULT()` at `:1038`), so the polling path relies on the interrupt handler to ack." | **Not true for 01g.** The 01g disassembly `memlmd.c` `loc_00001930` (lines 2144-2160) writes `*(0xBDE00028) = *(0xBDE0001C)` and `sync` on **every** exit path, success included. `memlmd_02.c` is the 02g/6.60 clone and differs here. Prefer `memlmd.c` for 01g control flow. |
| D3 | "The exception/interrupt dispatch lives in `kd/exceptionman`." | **Partly false.** `exceptionman\excep.S:3-11` only installs the vectors (`ctc0 $a0,$9`, `mtc0 $a0,$25`); the INTC-driven dispatcher and the 18 `eret` exits are in `kd/interruptman/start.S`. |
| D4 | "KIRK register map is `0x04`=cmd, `0x08`=result, `0x0C`=src, `0x10`=dst." (an initial working assumption) | **False.** Real map: `0x08` error, `0x0C` phase/start, `0x10` command, `0x14` result, `0x1C` status, `0x20` init-async pattern, `0x24` end-async pattern, `0x28` end-processing pattern, `0x2C` source, `0x30` destination (`memlmd_02.c:16-26`). |
| D5 | "The first interrupt on the canonical path is a SysTimer or vblank delivery." (PLAN.md working assumption) | **False.** INTC bank-0 enable mask is `0x01c80000` (no timer, no vblank bits) and all three Jpcsp runs show the first masked-pending read returning `0x01000000` = IRQ 24 = MEMLMD. |
| D6 | "uofw can pin the instruction where `Status.IE` first becomes 1." | **Cannot.** ThreadMan's scheduler is unreconstructed in uofw (`threadman.c` is 258 `// TODO: Reverse function` stubs, `sceKernelStartThread` empty, no `.S` file), and `sceKernelCpuEnableIntr` has no caller in the tree. PSPRecomp's own trace shows it already happened before instruction 20,647,331. |

---

## 9. Files consulted

- `F:\Projects\psprecomp\psprecomp\build-step7-review\boot-cache1b-bfc-01\last_run_report.json`
- `F:\Projects\psprecomp\psprecomp\build-step7-review\boot-memlmd-scratch-01\last_run_report.json`
- `F:\Projects\psprecomp\jpcsp-reference\20260907-02\qualification-d-0{1,2,3}\{trace.jsonl,report.json,boot.log}`
- `F:\Projects\psprecomp\jpcsp-reference\20260907-02\source\src\jpcsp\memory\mmio\{MMIOHandlerKirk.java,MMIOHandlerInterruptMan.java}`
- `F:\Projects\psprecomp\jpcsp-reference\20260907-02\source\src\jpcsp\Allegrex\Instructions.java`
- `F:\Projects\psprecomp\refs\uofw\include\common\{hardware.h,inline.h,common.S}`
- `F:\Projects\psprecomp\refs\uofw\src\kd\memlmd\{memlmd.c,memlmd_02.c}`
- `F:\Projects\psprecomp\refs\uofw\src\kd\interruptman\{interruptman.c,start.S,end.S}`
- `F:\Projects\psprecomp\refs\uofw\src\kd\exceptionman\{intr.S,excep.S}`
- `F:\Projects\psprecomp\refs\uofw\src\kd\sysmem\{start.S,memoryop.c,intr.S}`
- `F:\Projects\psprecomp\refs\uofw\src\kd\loadcore\{cache.S,interruptController.S,loadcore.c}`
- `F:\Projects\psprecomp\refs\uofw\src\kd\lowio\{sysreg_driver.c,gpio.c,nand.c}`
- `F:\Projects\psprecomp\refs\uofw\src\kd\threadman\threadman.c`
- `F:\Projects\psprecomp\refs\uofw\src\kd\usersystemlib\intr.S`
- `F:\Projects\psprecomp\refs\pspsdk\src\kernel\{ThreadManForKernel.S,UtilsForKernel.S,InterruptManagerForKernel.S,sceSysEventForKernel.S}`
- `F:\Projects\psprecomp\psprecomp\runtime\src\devices\kirk_device.{cpp,hpp}`
- `F:\Projects\psprecomp\psprecomp\runtime\src\memory\{boot_peripherals.hpp,boot_interrupt_controller.hpp,boot_system_time.hpp,boot_system_control.hpp,boot_memory_controller.hpp,boot_systimer0.hpp,machine_memory.cpp}`
- `F:\Projects\psprecomp\psprecomp\docs\{JPCSP_ORACLE.md,KIRK_DEVICE.md,MMIO.md,HARDWARE_ORACLE.md}`
- `F:\Projects\psprecomp\psprecomp\docs\reference-results\{JPCSP-20260907.json,XMB-IMPLEMENTATION-GATES-20260907.json}`
