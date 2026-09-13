# KIRK asynchronous command interface: IRQ 24 assertion is conditioned on the `0x20` arm pattern, and `0x28` acknowledges bitwise

Capture date 2026-09-12. Probe `psprecomp-kirk-async-irq-v3`, PSP-1000 /
6.60 ME 1.6, PSPLink v3.2.1. Evidence ID **HW-KIRK-ASYNC-IRQ-20260912**,
qualifying register entry **HW-KIRK-ASYNC-IRQ-001** under `beads-tud.25.8`.

This record measures the KIRK register block at `0xBDE00000` for **one command,
`0x0B` (SHA-1)**, on **owned Main RAM buffers**, with the CPU interrupt latch
suspended for the whole sequence and the `KIRK_BUS_CLOCK` bit taken and put
back by the probe itself. It qualifies nothing about phase 2, the error bits,
DMA into non-owned memory, or interrupt *delivery*. **It does not by itself
pass any Step 7 gate**; the runtime admission of `0xBDE00020` / `0xBDE00024`
and of a KIRK interrupt output is separate work.

## Purpose

The canonical boot replay stops at the reached dependency below, one
instruction before a KIRK phase-1 job is started and four source lines before
the thread blocks on an event flag that only the KIRK completion interrupt can
set (`memlmd_02.c:1094`, handler at `:855-869`).

| Reached dependency | Value |
|---|---|
| PC | `0x88059678` |
| Store | `sw s5,0x20(at)` = `0x33` to `0xBDE00020` (`KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN`, `memlmd_02.c:1089`) |
| Caller | `SemaphoreAsync` / `sub_000019E0`, reached from `sceUtilsBufferCopyWithRange` with KIRK command `8` |
| Enumeration group | A — [BOOT-GAP-ENUMERATION-20260912](../reference-results/BOOT-GAP-ENUMERATION-20260912.md) sections 3.1 and 5 |
| Open questions addressed | Q1, Q7, Q8 (section 7) |
| Owning issue | `beads-tud.25.8` |
| Register entry | `HW-KIRK-ASYNC-IRQ-001` |

The three questions, restated from section 7:

| ID | Question | Verdict from this capture |
|---|---|---|
| Q1 | Is the phase-completion interrupt conditioned on `status & INIT_ASYNC_PROCESSING_PATTERN`? | **Yes, for command `0x0B`.** `conditioned_on_arm_pattern` |
| Q7 | Does `0xBDE00028` accept a partial acknowledge mask? | **It acts bitwise.** A non-overlapping mask is a no-op; a matching or superset mask clears the status and the interrupt line |
| Q8 | Did PSPRecomp silently diverge at the `InitSys` polled self-test (no arm pattern written)? | **No.** A polled completion with no arm pattern raises no interrupt at all, so no handler run was missed |

## Three runs of the same probe family, and what each disproved

All three ran on the same device in the same session, from the same evidence
root. Each is a separate accepted-or-refused record; only v3 is admitted as
evidence about KIRK.

| Run | Record SHA-256 | Outcome | Precondition / theory it disproved |
|---|---|---|---|
| v1 `psprecomp-kirk-async-irq` | `6a390d3b…fd8a` (10,176 B) | **Refused at precheck.** Row 0 stopped at `fatal_stage 4` (`KAI_FATAL_PRECHECK_STATUS`) before issuing a single KIRK store; `module_start` returned nonzero, the kernel auto-unloaded the module and `ldstart` reported `0x800200D2` | *"KIRK status `0` is the idle value."* With the clock off, `0xBDE0001C` read `0x00000001` at precheck with bit 24 clear, and `0x1C` / `0x14` both read `0x00000001` in the `restored` sample — the only sample slot taken, because the leaf branched to the restore block before the `pre` sample. `0` is also exactly what the firmware's own loop treats as **busy** (`memlmd_02.c:1034`, `while ((0x1C & 0x33) == 0)`), so the v1 precondition was wrong in both directions |
| v2 `…-v2` | `ad451236…5003` (10,176 B) | **Clean run, inert device.** All 12 rows completed, `fatal_stage 0`, latch restored, clean stop/unload — and KIRK did nothing: `0x1C` read `0x01` in *every* sample including `started`, `0x14` read `0x01` (`KIRK_NOT_ENABLED`), the poll exited at iteration 0, the destination kept its poison, bit 24 never asserted. `h8`/`h9` false → `h15` false, `h14` false, every row `completion_timing_ambiguous` | *"The KIRK registers respond when the device is idle."* They do not: the block is **clock-gated** by `0xBC100050` bit `0x80`. Source-confirmed at `memlmd.c:1791-1799` (the `\|= arg0` / `&= ~arg0` under `CpuSuspendIntr`) and its four wrapper call sites `memlmd.c:2345`, `:2358`, `:2371`, `:2384`; named `SYSCONF_GET/SET_BUS_CLOCK_MASK` / `KIRK_BUS_CLOCK (1 << 7)` at `memlmd_02.c:29-34` and wrapped as `BusClock(…)` at `memlmd_02.c:872-887`, called at `:908`, `:913`, `:924`, `:946` |
| **v3 `…-v3` (accepted)** | `6e2b8983…a4ec` (10,304 B) | **Claimed** `kirk_async_irq_observation_valid`, `completion_timing: unambiguous`, 12/12 rows, `fatal_stage 0`, no anomalies, no identity errors, no repetition disagreements | *"`0x01` is KIRK's quiescent status."* Also wrong — see below. With the clock **on**, the quiescent `0x1C` and `0x14` both read `0x00000000` at every row's precheck, and after the clock is put back off the block reads back `0`/`0`, not `1`/`1`. The `1`/`1` v1 and v2 saw was the gated block returning retained values from whatever the firmware last left there |

Consequence for the register map: **a gated KIRK block returns retained
storage, not a live status.** `0x1C == 1` off-clock is not `PHASE1_FINISH` on a
quiescent device; it is a stale latch. That is the `HW-KIRK-BUSCLOCK-001`
compatibility seed, and it is why this record cannot say anything about the
reset or pre-kernel-handoff value of `0xBC100050` bit 7.

## The v3 probe design

One register-only assembly leaf (`kirk_async_irq_sequences.S`, 726 words at
link offset `0x00000ACC`, on-device `0x882313CC`–`0x88231F24`). No stack, no
call, no `mtc0`, no `CACHE`, no LL/SC. Every row field is published through the
row's K1 alias. Every exit path, including every precondition failure, goes
through one restore block.

| Step | Action | Failure handling |
|---:|---|---|
| 1 | `MFIC` → `entry_latch`; `mtic $zero,$0`; `MFIC` → `disabled_latch`; `mfc0 Config`. Require `1` → `0` and Config `0x480` | distinct `fatal_stage` 1-3, branch to restore; **no device register touched at all** |
| 1b | **Bus clock**: `lw 0xBC100050` → `busclock_before`; `sw (that \| 0x80)`; `sync`; `lw` back → `busclock_enabled_read`; require bit `0x80` | `fatal_stage` 9 (`KAI_FATAL_BUSCLOCK_ENABLE`) |
| 2 | Preconditions, now meaningful: `lw 0x1C` (masked with `KAI_STATUS_IDLE_MASK`), `lw 0xBC300004`, `lw 0xBC300000`. **No KIRK store yet** | `fatal_stage` 4/5 |
| 3 | Sample slot `pre` | — |
| 4-6 | `sw 0x0B → 0xBDE00010`; `sw source_phys → 0xBDE0002C`; `sw dest_phys → 0xBDE00030`; if armed, `sw arm → 0xBDE00020`; `sync` after each group | — |
| 7 | `mfc0 Count` → `count_before_start`; `sw 1 → 0xBDE0000C`; `sync`; `mfc0 Count` → `count_after_start`; sample slot `started` | — |
| 8 | Poll `lw 0xBDE0001C` until nonzero, bounded by 1,000,000 CP0 Count ticks and 100,000 iterations; `mfc0 Count` → `count_at_poll_exit`; sample slot `complete` | `fatal_stage` 6 on budget |
| 9 | If planned: `sw ack_fixed → 0xBDE00028`; `sync`; sample slot `ack_fixed` | — |
| 10 | If planned: `lw 0x1C`; `sw that → 0xBDE00028`; `sync`; sample slot `ack_status` | — |
| 11 | If planned: `sw end_async → 0xBDE00024`; `sync`; sample slot `end_async` | — |
| 12 | Recovery: if `(0x1C & ~KAI_STATUS_IDLE_MASK) != 0`, `sw 0x1C → 0xBDE00028`; sample slot `recovery` | recorded separately as `recovery_ack_used`; **never taken in this capture** |
| 13 | Sample slot `final`; `lw 0x1C`, `0xBC300004`, `0xBC300000`; set `IDLE_VERIFIED` / `SAFE_STATE_VERIFIED` | `fatal_stage` 7/8, unload refused |
| 13b | **Bus clock restored** under the still-suspended latch, after every KIRK observation: `sw busclock_before`; `sync`; `lw` back | `fatal_stage` 10 (`KAI_FATAL_BUSCLOCK_RESTORE`) |
| 14 | `mtic entry_latch,$0`; `MFIC` → `restored_latch`; sample slot `restored` — deliberately reads KIRK with the clock back **off** | unverified restore ⇒ no host I/O, unload refused |

Command `0x0B` on owned buffers, physical addresses. One 448-byte,
64-byte-aligned Main RAM buffer the module owns: four guard lines, a 128-byte
source block (4-byte length `0x40`, 64 data bytes, 60 poison bytes) and a
64-byte destination line re-poisoned before every row. Source and destination
are programmed as **physical** addresses (`0x082323C0` / `0x082324C0`), masked
with `0x1FFFFFFF` exactly as `memlmd_02.c:1023-1024` / `:1084-1085` do. The
input is `input[i] = (i * 7 + 0x13) & 0xFF`; its SHA-1 is
`d6808e1584d46084341ce60b21ec57765a77109f`, independently recomputed by this
review from the pattern definition in the layout header.

Six row kinds × two repetitions = twelve rows, nine lossless 8-word sample
slots per row (`0xBDE0001C`, `0xBDE00014`, `0xBC300004`, `0xBC300000`, CP0
Cause, CP0 Status, MFIC, CP0 Count). The slot's validity bit is set last, and
the normalizer requires every untaken slot to be all zero.

| kind | name | `0x20` arm | first `0x28` | second `0x28` | `0x24` |
|---:|---|---|---|---|---|
| 0 | `firmware` | `0x33` | — | status read back | `0x33` |
| 1 | `arm_zero` | `0x00` | — | status read back | `0x00` |
| 2 | `arm_one` | `0x01` | — | status read back | `0x01` |
| 3 | `partial_ack` | `0x33` | `0x10` | status read back | `0x33` |
| 4 | `superset_ack` | `0x33` | `0x33` | — | `0x33` |
| 5 | `polled` | not written | — | status read back | not written |

## Per-row-kind observations

Both repetitions of every kind agree in every answer-bearing field
(`repetition_disagreements: []`, `h13_repetitions_agree` true), so each row is
listed once with its two Count deltas. Every row: `precheck 0x1C` =
`0x00000000`, `precheck` bit 24 clear, `entry_latch` 1, `disabled_latch` 0,
`restored_latch` 1, Config `0x00000480`, CP0 Status `0x00088600` throughout the
measured window, `fatal_stage` 0, poll exit reason `STATUS`, `result_at_poll_exit`
(`0xBDE00014`) `0x00000000`, `host_digest_ok` 1, `host_guard_ok` 1.

| kind (rows) | arm → `0x20` | `0x1C` at `started` | `0x1C` at `complete` | raw / masked bit 24 at `complete` | Cause at `complete` | first `0x28` write → effect | second `0x28` write → effect | `0x24` write → effect | final `0x1C` / bit 24 | Count delta (rep0, rep1) | poll iters |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `firmware` (0, 6) | `0x33` | `0x00000000` | `0x00000001` | **set / set** | `0x90000420` | — | `0x01` (read back) → `0x1C`=0, bit 24 **cleared** | `0x33` → no change | `0` / clear | 3684, 3520 | 78, 88 |
| `arm_zero` (1, 7) | `0x00` | `0x00000000` | `0x00000001` | clear / clear | `0x90000020` | — | `0x01` (read back) → `0x1C`=0, bit 24 stays clear | `0x00` → no change | `0` / clear | 3520, 3526 | 88, 88 |
| `arm_one` (2, 8) | `0x01` | `0x00000000` | `0x00000001` | **set / set** | `0x90000420` | — | `0x01` (read back) → `0x1C`=0, bit 24 **cleared** | `0x01` → no change | `0` / clear | 3566, 3544 | 88, 88 |
| `partial_ack` (3, 9) | `0x33` | `0x00000000` | `0x00000001` | **set / set** | `0x90000420` | `0x10` → `0x1C` **unchanged at `0x01`**, bit 24 **still set**, Cause still `0x90000420` | `0x01` (read back) → `0x1C`=0, bit 24 cleared | `0x33` → no change | `0` / clear | 3576, 3536 | 88, 88 |
| `superset_ack` (4, 10) | `0x33` | `0x00000000` | `0x00000001` | **set / set** | `0x90000420` | `0x33` → `0x1C`=0, bit 24 **cleared** | not written | `0x33` → no change | `0` / clear | 3542, 3512 | 88, 87 |
| `polled` (5, 11) | not written | `0x00000000` | `0x00000001` | clear / clear | `0x90000020` | — | `0x01` (read back) → `0x1C`=0, bit 24 stays clear | not written | `0` / clear | 3518, 3520 | 87, 88 |

`0x90000420` differs from `0x90000020` in exactly `Cause.IP2` (`0x400`).
CP0 Status held `0x00088600` in every sample before the restore: `IM2`
(`0x400`) set, `IE` clear — the line was pending and unmasked at the INTC and
at `Cause`, and undeliverable only because the probe had suspended the latch.

## Measured semantics

| Statement | Rows supporting it |
|---|---|
| With the bus clock on, the quiescent `0xBDE0001C` and `0xBDE00014` both read `0x00000000` | all 12 `pre` samples |
| The `0x0C = 1` start write leaves `0x1C` at `0`, so the poll below it cannot exit on a stale value | all 12 `started` samples (`h14_start_clears_status` true for every row) |
| Completion sets `0x1C` to `0x00000001` (`PHASE1_FINISH`) and `0xBDE00014` to `0` (`KIRK_OPERATION_SUCCESS`) | all 12 `complete` samples; the destination line holds the expected 20-byte digest and the 44 trailing poison bytes in all 12 rows |
| **Q1.** INTC bank-0 bit 24 asserts on phase completion **iff** `(status & arm_pattern) != 0`: arm `0x33` and arm `0x01` assert; arm `0x00` and no-arm-written do not | `firmware`, `arm_one` vs `arm_zero`, `polled` — 2 repetitions each; `conditioning: conditioned_on_arm_pattern` |
| Raw pending `0xBC300004` and masked pending `0xBC300000` agreed in every sample; assertion also appeared as `Cause.IP2` | all 12 rows |
| **Q7.** `0xBDE00028` acknowledges **bitwise**: `0x10` against a status of `0x01` is a complete no-op (status unchanged, line still asserted); `0x01` and the superset `0x33` both clear the status to `0` and drop the line | `partial_ack` (`0x10`), `firmware`/`arm_one`/`arm_zero`/`polled` (`0x01`), `superset_ack` (`0x33`) |
| Acknowledging clears the status **to zero** rather than leaving `PHASE1_FINISH` set (`ack_leaves_status_finished_bit: cleared_to_zero` for all 10 status-acknowledging rows) | rows 0,1,2,3,5,6,7,8,9,11 |
| A write to `0xBDE00024` (`END_ASYNC`) after the acknowledge has **no observable effect** on `0x1C`, `0x14`, either INTC bank-0 word, or `Cause` | `firmware`, `arm_zero`, `arm_one`, `partial_ack`, `superset_ack` — 10 rows |
| **Q8.** A polled completion with no arm pattern raises **no** interrupt before the acknowledge, and its acknowledge clears the status with the line already clear (`status_cleared/pending_still_clear`) | `polled`, both repetitions. PSPRecomp therefore missed no handler run at the `InitSys` polled self-test — there was no earlier divergence to recover from |
| No recovery acknowledge was ever needed (`recovery_ack_used` false in all 12 rows), and the block was left with `0x1C == 0` and bit 24 clear every time | all 12 `final` samples |

### Bus clock

| Observation | Value |
|---|---|
| `0xBC100050` before the probe touched it | `0x0000DE1D` (KIRK bit `0x80` **clear**) — identical in all 12 rows |
| after `\|= 0x80`, read back | `0x0000DE9D` |
| after restore, read back | `0x0000DE1D`, exactly (`restored_exactly` true, `busclock_restore_failed` 0, `h17` true in all 12 rows) |
| `0x1C` at the first read after the enable | `0x00000000` in all 12 rows |
| `0x1C` / `0x14` in the post-restore `restored` sample, clock **off** again | `0x00000000` / `0x00000000` in all 12 rows |
| With the clock off and never enabled (v1, v2) | `0x1C` = `0x00000001`, `0x14` = `0x00000001` = `KIRK_NOT_ENABLED`, writes inert, no DMA, no interrupt |

### Completion latency

CP0 Count ticks between the fence after the `0x0C = 1` store and the fence at
poll exit, over 64 bytes of command `0x0B`:

| statistic | value |
|---|---|
| range across all 12 rows | **3,512 – 3,684** ticks |
| poll iterations | 78 – 88 |
| calibration | **none.** The normalizer labels this `psplink_idle_not_canonical`; Count-to-time is not calibrated by this capture and the clock setting is a PSPLink idle prompt, not the canonical boot |

## Evidence scope

### Directly supported by physical evidence

* KIRK command `0x0B` over a 64-byte owned Main-RAM source at physical
  `0x082323C0` into an owned 64-byte destination at physical `0x082324C0`,
  twelve times, on PSP-1000 / 6.60 ME 1.6, with the interrupt latch suspended
  for the whole register sequence and Config `0x00000480`.
* Everything in the two tables above: start/complete status transition, the
  Q1 conditioning result, the Q7 bitwise acknowledge result, the Q8 polled
  result, the `0x24` no-op, the bus-clock values, and the latency range.
* That the block is inert with `0xBC100050` bit 7 clear (v2's twelve rows) and
  returns retained values in that state (v1, v2, and v3's `restored` samples).

### Inference, not isolated by these rows

* **Command `8`, the one the canonical boot issues, was never run.** Applying
  these semantics to command `8` is a *same-interface* inference: memlmd drives
  every command through one code path — the same `0x10`/`0x2C`/`0x30`/`0x20`
  program, the same `0x0C = 1` start, the same `0x1C` poll or the same
  interrupt handler, the same `0x28` write-back-what-you-read acknowledge
  (`memlmd_02.c:1023-1051`, `:1084-1117`) — and nothing in the register
  interface is per-command. It is still an inference.
* The interrupt **line** is what was measured. Delivery was not: the latch was
  suspended throughout, so only INTC raw/masked pending and `Cause.IP2` were
  observed. Nothing here says what the dispatcher, `EBase` entry, handler or
  `eret` do.
* The `started` sample shows `0x1C == 0`, but the precheck also read `0`, so
  the record does **not** independently demonstrate that the start write
  *clears* an already-set status bit — that case never arose with the clock on.
  What is demonstrated is the property the poll needs: the status is `0` when
  the poll begins and `0x01` when it ends.

### Still unmeasured

| Item | Why it is not here |
|---|---|
| Phase 2, `NEEDPHASE2` (`0x10`), the error bits (`0x22`), `0x0C = 2` | Command `0x0B` is a single-phase command; no row ever produced a status outside `{0, 0x01}` |
| `0xBDE00008` (`SET/GET_INCOMPLETE_PROCESSING_ERROR`) | Never written or read by this probe; reached only on a failing command |
| Acknowledge masks other than `0x01`, `0x10`, `0x33` against statuses other than `0x01` | Only the three masks above were issued, and only against `0x01` |
| Reset and pre-kernel-handoff value of `0xBC100050` bit 7 | The probe found it clear at a PSPLink idle prompt and restored exactly what it found. It says nothing about reset. Tracked as **`HW-KIRK-BUSCLOCK-001`** |
| Count-to-time calibration | `psplink_idle_not_canonical`; no frequency claim is made |
| DMA into non-owned memory, cached-alias visibility after a KIRK write | Only owned, K1-accessed, explicitly written-back buffers were used; Q5 of the enumeration is untouched |
| `0xBDE00000` / `0xBDE00004` signature and version | Never read |
| The PSP-1000 / 6.60 boundary | The device is 6.60 ME 1.6; the guest profile is 01g / 6.61. Nothing here establishes that KIRK's asynchronous interface is identical across that boundary |

## Lifecycle and postflight

All `*.stderr.log` files for all three runs are empty (0 of 28 non-empty); the
only non-empty stderr in the evidence root is `usbhostfs-kirk.stderr.log`,
which carries the expected `Connected to device` transport lines.

| Run | Load | Stop / unload | Preflight vs post-unload `modlist` | Preflight vs post-unload `meminfo` | Logs |
|---|---|---|---|---|---|
| v1 | **Failed**: `Failed to Load/Start module 'host0:/psprecomp_kirk_async_irq.prx' Error: 0x800200D2` — `module_start` returned nonzero, the kernel auto-unloaded. UID `0x04083F35` (from the record). The record still reached `host0:` (10,176 B) | n/a (auto-unloaded; no `stop-unload` log exists) | 0 lines (`kirk-preflight-modlist` ≡ `kirk-postflight-modlist` ≡ `kirk-unloaded-modlist`, all `49ecfac0…`) | 0 lines (`kirk-preflight-meminfo` ≡ `kirk-postflight-meminfo`, `f31f5478…`) | `kirk-load`, `kirk-preflight-ls`, `kirk-post-ls`, `kirk-preflight-ver`, `kirk-preflight-modlist`, `kirk-postflight-modlist`, `kirk-unloaded-modlist`, `kirk-preflight-meminfo`, `kirk-postflight-meminfo` (`.stdout.log` / `.stderr.log`) |
| v2 | `Load/Start … UID: 0x04083F49 Name: pspkirkasyncirq` | `Module Stop/Unload 0x00000000/0x04083F49 Status 0x00000000` | 0 lines (`kirk2-unloaded-modlist` = `49ecfac0…`, the same baseline) | 0 lines (`kirk2-preflight-meminfo` ≡ `kirk2-unloaded-meminfo`, `f31f5478…`) | `kirk2-load`, `kirk2-preflight-ls`, `kirk2-post-ls`, `kirk2-preflight-meminfo`, `kirk2-postflight-meminfo`, `kirk2-postflight-modlist`, `kirk2-stop-unload`, `kirk2-unloaded-meminfo`, `kirk2-unloaded-modlist` |
| **v3** | `Load/Start … UID: 0x04083F5F Name: pspkirkasyncirq` (record `module_uid` `0x04083F5F` agrees) | `Module Stop/Unload 0x00000000/0x04083F5F Status 0x00000000` | **0 lines** (`kirk3-preflight-modlist` ≡ `kirk3-unloaded-modlist`, `49ecfac0…`) | **0 lines** (`kirk3-preflight-meminfo` ≡ `kirk3-unloaded-meminfo`, `f31f5478…`) | `kirk3-load`, `kirk3-post-ls`, `kirk3-preflight-meminfo`, `kirk3-preflight-modlist`, `kirk3-postflight-meminfo`, `kirk3-postflight-modlist`, `kirk3-postflight-ver`, `kirk3-stop-unload`, `kirk3-unloaded-meminfo`, `kirk3-unloaded-modlist` |

While v3 was loaded, the postflight snapshots differ from preflight in exactly
the expected two ways and nothing else: `modlist` grows by one line
(`UID: 0x04083F5F Attr: 0006 - Name: pspkirkasyncirq`, 49 → 50 modules), and
kernel partitions 1 and 3 fall from `333568/302080` to `315904/284416` free and
return exactly to `333568/302080` after unload. The user partition stayed
`25149440` throughout. `PSPLink v3.2.1` is byte-identical between
`kirk-preflight-ver.stdout.log` and `kirk3-postflight-ver.stdout.log`
(`ed8fd70b…`). There is no `kirk3-preflight-ver` and no `kirk2-*-ver` log in
the evidence root.

Record-side lifecycle fields, v3: `output_open_attempted` 1,
`output_open_result` `0x0405FA69` (a valid fd), `host_io_skipped` 0,
`restore_failed` 0, `busclock_restore_failed` 0, `guard_failed` 0,
`kirk_left_non_idle` 0, `pending_left_set` 0, `unload_permitted` 1.

## Identities

| Artifact | SHA-256 |
|---|---|
| Raw record (10,304 B) | `6e2b898322595e9b8f6e837f2fc0c6bcf96c266b52d32011904f0a951298a4ec` |
| Normalized record (161,105 B) | `45637e1fa755f1d668cec5c4b29e23d51851ba098f5a85ea28b8b31638085697` |
| PRX (9,194 B) | `abc49d99aa2f80a016e6349a538e957b518dac33af4f7504f1a59215189d891c` |
| ELF (12,028 B) | `a98c0d537b976a08c910c1bd43c6af303abd2f7f436c90f2ec29950b4c995a52` |
| Source bundle | `88ff117ed0884097e447c107945b3275f8ad0f0b3ec2bb75c585630d0d8faed6` |
| Sequence words | `5df1478115a262063a4c1cd4fa03d3fd634f29a2fba5b4f2a053533f2f833850` |
| Leaf words (726 words) | `108d34c6dfa72773601df8947bf491bcce6ad2df901437aa3a5dfe0f90728322` — recomputed in this review from the ELF symbol `psprecomp_kirk_async_irq_leaf` (vaddr `0x00000ACC`, size 2,904 bytes) |
| Device profile | `docs/hardware-results/PSP-1000-660ME-20260728.profile.json` = `f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b` |

Probe id `psprecomp-kirk-async-irq-v3`, payload version 3, module UID
`0x04083F5F`, structural checksum `0xC3118921`, module base `0x88230900`
(= `leaf_start 0x882313CC` − link address `0x00000ACC`), record address
`0x88232540`, leaf `0x882313CC`–`0x88231F24`, buffer `0x88232380` + `0x1C0`.

Repository commits containing the identical frozen sources, verified in this
review by hashing `main.c`, `kirk_async_irq_sequences.S`,
`kirk_async_irq_layout.h`, `Makefile` and `README.md` against the frozen copies:

| Run | Commit | Frozen source | Result |
|---|---|---|---|
| v1 | `6916afb` | `kirk-async-source/tools/psp/kirk_async_irq_probe` | all five byte-identical |
| v2 | `4a1be48` | `kirk-async-v2-source/…` | all five byte-identical |
| v3 | `7a2f3eb` | `kirk-async-v3-source/…` | all five byte-identical |

Evidence root `F:\Projects\psprecomp\psp-probe-host\step7-20260912-01`.

[Lossless normalized record](HW-KIRK-ASYNC-IRQ-20260912.json) and
[independent raw review](HW-KIRK-ASYNC-IRQ-20260912.root-review.json).

## Reproduction

Rebuild, inspect and test from WSL with the pinned SDK:

```powershell
& 'C:\Windows\System32\wsl.exe' --cd 'F:\Projects\psprecomp\psprecomp\tools\psp\kirk_async_irq_probe' --exec /usr/bin/env PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev PATH=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/bin:/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /usr/bin/make clean all inspect test
```

`all` builds the ELF/PRX and manifest, `inspect` writes `static-inspection.json`
after checking the linked words, the MMIO whitelists and the bus-clock window,
and `test` runs the Python suite plus the compiled host lifecycle test. Compare
the rebuilt ELF and PRX SHA-256 against the manifest values above before any
staging.

Re-normalize the captured raw record; the output is byte-identical to the
committed JSON (verified in this review — recomputed
`45637e1fa755f1d668cec5c4b29e23d51851ba098f5a85ea28b8b31638085697`):

```sh
python3 normalize_kirk_async_irq_probe.py \
    /mnt/f/Projects/psprecomp/psp-probe-host/step7-20260912-01/kirk-async-v3-raw.bin \
    --manifest psprecomp_kirk_async_irq.manifest.json \
    --output kirk-async-v3-normalized.json
```

Transport used `run-pspsh.ps1` under the evidence root with per-step labels; it
refuses to overwrite an existing log pair. The device output path
`host0:/psprecomp_kirk_async_irq_v3.bin` is opened `O_EXCL`, and each version
carries its own record magic (`PSPKAI01`/`02`/`03`) so the normalizer refuses an
older record outright.

## Gate status

This record **does not by itself pass any Step 7 gate**. It answers Q1, Q7 and
Q8 for command `0x0B` and supplies the hardware confirmation that group A's
`0xBDE00020` model was waiting on. Acceptance for `beads-tud.25.8` additionally
requires the runtime admission of `0xBDE00020` / `0xBDE00024`, a KIRK interrupt
output in `KIRK_DEVICE.md` and the device model, bounded tests with an
unchanged rejection outside the admitted profile, and a repeated canonical
replay showing the next honest failure. None of that is claimed here.
`HW-KIRK-BUSCLOCK-001` remains open.
