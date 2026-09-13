# KIRK asynchronous-IRQ probe (`psprecomp-kirk-async-irq-v3`)

**This package has never been run on PSP hardware.** It is a reviewed source
and build package only. Nothing in this directory may be staged onto a device
before a reviewer has checked the exact ELF and PRX SHA-256 values recorded in
`psprecomp_kirk_async_irq.manifest.json` and `static-inspection.json` against a
freshly rebuilt tree.

## What v1 and v2 measured, and why v3 exists

### v1: the quiescent status is not zero

v1 ran once on a PSP-1000 / 6.60 ME at a PSPLink idle prompt (record SHA-256
`6a390d3b3cd4d2355e62d4b2845e74dd4f3c901a1975f42d54847ab98b20fd8a`, 10176
bytes). It stopped on row 0 at `KAI_FATAL_PRECHECK_STATUS` **before issuing a
single KIRK store**, and that refusal is itself the first hardware fact this
probe produced:

| observed at the idle prompt, before any KIRK write | value |
|---|---|
| `0xBDE0001C` (`KIRK_GET_PROCESSING_STATUS_PATTERN`) | `0x00000001` |
| `0xBDE00014` (`KIRK_GET_PROCESSING_RESULT`) | `0x00000001` |
| `0xBC300004` / `0xBC300000` bit 24 | clear |
| entry latch / suspended latch / `Config` | `1` / `0` / `0x00000480` |
| restored latch | `1` |

So **`PHASE1_FINISH` is set on a quiescent KIRK**, with the interrupt line
clear. v1's "status must be exactly 0" precondition was wrong in both
directions: `0` is not the idle value, and `0` is precisely what the firmware's
own poll loop treats as *busy* (`memlmd_02.c:1034`,
`while ((0x1C & 0x33) == 0)`). That loop can only work if the `0x0C = 1` start
write clears the status - which is now something v2 measures
(`h14_start_clears_status`) rather than assumes.

Everything in v2 that differs from v1 follows from that one measurement; the
leaf is otherwise word-for-word identical. `KAI_STATUS_IDLE_MASK` is the single
constant the whole package tests against, and every raw value is still recorded
unmasked.

### v2: KIRK's bus clock is off, so nothing happened at all

v2 ran clean - all twelve rows completed, no fatal stage, the latch restored,
unload permitted, a clean unload, postflight `modlist`/`meminfo` identical to
preflight (record SHA-256
`ad451236c980c41b4a17ac2d82e8e8fe0fa1be5541f3a4eecdfbdc07df0a5003`) - and KIRK
did **nothing**:

| observation | value |
|---|---|
| `0xBDE0001C` in every sample, `started` included | `0x00000001` |
| `0xBDE00014` in every sample | `0x00000001` = `KIRK_NOT_ENABLED` (`kirk-rom.c:183`) |
| poll exit | reason `STATUS`, iteration **0** |
| destination line | poison intact, digest never written |
| INTC bank-0 bit 24 | never set, in any sample |

The normalizer refused the claim for the right reasons: `h8` (result success)
and `h9` (digest) false, therefore `h15` (completion evidence) false, and
`h14_start_clears_status` false with every row flagged
`completion_timing_ambiguous`. It did **not** report a conditioning conclusion
from those samples, which is exactly the discipline v2 was built for.

The cause is source-confirmed. Every exported memlmd wrapper brackets its
command with `sub_00001498(128, 1)` / `sub_00001498(128, 0)` -
`sceUtilsBufferCopy` (`memlmd.c:2345`), `sceUtilsBufferCopyByPolling`
(`:2358`), `sceUtilsBufferCopyWithRange` (`:2371`) and
`sceUtilsBufferCopyByPollingWithRange` (`:2384`) - and `sub_00001498`
(`memlmd.c:1791-1799`) is

```c
s32 intr = sceKernelCpuSuspendIntr();
if (arg1) *(s32*)(0xBC100050) |= arg0; else *(s32*)(0xBC100050) &= ~arg0;
sceKernelCpuResumeIntrWithSync(intr);
```

`memlmd_02.c:29-34` names the register `SYSCONF_GET/SET_BUS_CLOCK_MASK` and the
bit `KIRK_BUS_CLOCK (1 << 7)`, and wraps the pair as
`BusClock(KIRK_BUS_CLOCK, BUS_ENABLE/BUS_DISABLE)` (`memlmd_02.c:872-887`,
called at `:908`, `:913`, `:924`, `:946`). `BusClock` **returns the mask it
read** - the save-and-restore idiom v3 follows. At a PSPLink idle prompt with
no command in flight the KIRK bus clock is off, so KIRK's register writes are
inert and its reads return latched values.

### v3: enable the bus clock around the measurement

v3 adds exactly one thing: the leaf takes the KIRK bus clock, uses it, and puts
back the value it found. The rest of the leaf is word-for-word v2.

Owning issue: `beads-tud.25.8`, group A of
[BOOT-GAP-ENUMERATION-20260912.md](../../../docs/reference-results/BOOT-GAP-ENUMERATION-20260912.md)
(sections 2.3, 3.1, 3.2, 5 and open questions Q1, Q7, Q8).

## Purpose

The canonical boot stops at PC `0x88059678` writing `0x33` to `0xBDE00020`
(`KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN`). Three questions decide whether
group A can be a source-backed device model or needs a capture, and none of
them can be answered from uofw or from Jpcsp - Jpcsp stores `0x20` and `0x24`
as inert fields and asserts the MEMLMD interrupt unconditionally
(`MMIOHandlerKirk.java:645-646`, `:667-668`, `:547-555`).

| ID | Question | How this probe answers it |
|---|---|---|
| Q1 | Does KIRK assert its interrupt line - INTC bank-0 bit 24, visible at raw-pending `0xBC300004` and masked-pending `0xBC300000` - on phase completion, and is that assertion conditioned on the pattern written to `0xBDE00020`? | Rows R0/R1/R2 issue the identical command with arm patterns `0x33`, `0`, `1`; row R5 writes no arm pattern at all. Bit 24 is sampled at every step of all four. |
| Q7 | What does a write to `0xBDE00028` (`KIRK_SET_END_PROCESSING_PATTERN`) do to `0xBDE0001C` and to the INTC pending bit when the mask matches the status, when it is non-matching (`0x10` against a status of `0x01`), and when it is a superset (`0x33`)? | Rows R0 (matching), R3 (non-matching then matching) and R4 (superset only), each with a full sample before and after every acknowledge write. |
| Q8 | Does a polled completion - no arm pattern written, the exact shape of the 01g polling path - assert bit 24 before the acknowledge, and does the acknowledge clear it? | Row R5, which writes neither `0x20` nor `0x24` and acknowledges by writing back the status it read, exactly `memlmd.c` `loc_00001930` (lines 2144-2160) and `memlmd_02.c:1034-1051`. |
| Q1b | Does the `0x0C = 1` start write clear `0xBDE0001C`? | The `started` sample, taken immediately after that store and its `sync`. Reported as `h14_start_clears_status`; if it is false, every later sample in the row is timing-ambiguous and the findings say so. |
| bonus | Completion latency. | CP0 Count is fenced immediately before and after the `0x0C = 1` store and again at poll exit. **This is a PSPLink-idle number, not a canonical one**, and the normalizer labels it `psplink_idle_not_canonical`. |

## The command: KIRK 0x0B (SHA-1)

Command 11 is the only KIRK command used. From
`refs/uofw/src/kirk/kirk-rom.c:2287-2311` (`kirk_cmd11_hash`):

1. read four bytes from `HW_CPU_SRC`, byteswap them into `SIZE`;
2. if `SIZE == 0`, return `KIRK_DATA_SIZE_ZERO`;
3. otherwise `INPUT = HW_CPU_SRC + 4`, `sha1_do()` (`:1465-1486`);
4. DMA the `0x14`-byte digest to `HW_CPU_DST`;
5. `HW_CPU_RESULT = KIRK_OPERATION_SUCCESS` (0), `HW_CPU_PHASE = 1`.

So the source block is **a four-byte data length followed by the data**, and
the destination receives exactly 20 bytes. The byteswap is KIRK's, not the
CPU's: the KIRK core is big endian (`kirk-rom.c:5`), so the swap turns the word
a little-endian CPU stored into its numeric value - from the CPU's side the
header is a plain native `u32`. libkirk agrees: `KIRK_SHA1_HEADER.data_size` is
read with the little-endian `read32`
(`jpcsp-reference/20260907-02/source/src/libkirk/KirkEngine.java:1032-1047`,
`.../libkirk/Utilities.java:69-71`).

Command 11 touches no key, no fuse and no RNG state. `HW_CPU_PHASE` is set to
`1` at the end, so the expected status at `0xBDE0001C` is `0x01`
(`PHASE1_FINISH`, `hardware.h:88`) - which is what makes R3's `0x10` a
genuinely non-matching acknowledge mask.

The probe uses a fixed 64-byte input, `input[i] = (i * 7 + 0x13) & 0xFF`. Its
SHA-1 is computed on the host by `generate_build_id.py`, embedded in the
module as `PSPRECOMP_KIRK_ASYNC_IRQ_EXPECTED_SHA1`, checked on the device, and
**recomputed independently in Python by the normalizer** from the pattern
definition in the layout header rather than trusted from the record.

### Addresses are physical

memlmd masks both buffer addresses with `0x1FFFFFFF` before writing them to
`0xBDE0002C` / `0xBDE00030` - `memlmd_02.c:1023-1024` and `:1084-1085`, and the
01g listing `memlmd.c` `loc_000018BC`
(`s0 = (s0 & 0x1FFFFFFF) | ((0 << 29) & 0xE0000000)`) before `loc_000018C8`
stores them. KIRK is a bus master and is programmed with physical addresses.
This module does the same and records both forms
(`src_data_base`/`src_data_phys`, `dst_data_base`/`dst_data_phys`).

## Safety contract as implemented

1. **The whole register sequence runs with the CPU interrupt latch suspended.**
   The leaf samples MFIC into `entry_latch`, executes `mtic $zero,$0`, reads
   MFIC back into `disabled_latch` and requires it to be `0`. Every sample
   taken before the restore records MFIC, so the normalizer can prove the latch
   stayed suspended across the entire sequence rather than assuming it. No
   other thread can start a KIRK job while interrupts are suspended, and
   memlmd's IRQ-24 handler cannot interleave.
2. **No INTC register is ever written.** The static inspector's address
   whitelist admits stores only to `0xBDE0000C/0x10/0x20/0x24/0x28/0x2C/0x30`
   and `0xBC100050`, and loads only from `0xBDE00014/0x1C`,
   `0xBC300000/0xBC300004` and `0xBC100050`, and proves the whitelist is total
   (see "Static inspection" below). `0xBC100050` is the only SYSCON register
   touched and the only one reachable: its base lives in its own pinned
   register.
3. **No CP0 write, no `CACHE`, no LL/SC, no stack, no call.** `mtc0` is
   rejected outright by the inspector - in the leaf and in the whole module -
   so Status, Count and Compare cannot be written. `mfc0` is restricted to
   Count (9), Status (12), Cause (13) and Config (16).
4. **Preconditions before any KIRK write.**
   `(0xBDE0001C & ~KAI_STATUS_IDLE_MASK) == 0` - that is, no status bit outside
   the one the quiescent device is measured to hold -
   `0xBC300004` bit 24 clear, `entry_latch == 1`, `Config == 0x00000480`. A
   failure records a distinct `fatal_stage` (1-5) and branches straight to the
   restore block, having issued no store to the KIRK block at all. The
   `0x1C == 0` precondition is also the check on the assumption that memlmd is
   idle at the PSPLink prompt: this module makes no `sceUtils*` and no memlmd
   call, so it cannot itself have left a job running.
5. **The latch is restored only after KIRK is safe, or with a distinct fatal
   stage recorded.** After the row's designed acknowledge the leaf performs a
   *recovery* acknowledge if `0x1C` holds a bit outside `KAI_STATUS_IDLE_MASK`,
   recorded separately as `recovery_ack_used` so it can never be mistaken for
   the designed one. Gating the recovery on the masked value rather than on
   "nonzero" matters: the quiescent device reads `0x01`, so a nonzero test
   would fire an extra unplanned acknowledge on every single row. It then reads
   `0x1C` and `0xBC300004` one last time and records two separate things: the
   strict observation `KAI_STAGE_IDLE_VERIFIED` (status read back as exactly
   zero - interesting, never required) and the safety gate
   `KAI_STAGE_SAFE_STATE_VERIFIED` (no status bit outside the idle mask and the
   line clear). Only the safety gate decides `KAI_FATAL_KIRK_NOT_IDLE` (7) /
   `KAI_FATAL_PENDING_LEFT_SET` (8) and, through them, whether unload is
   refused. **Either way it restores the latch.** Leaving the machine with interrupts suspended by a module that then
   refuses to unload is strictly worse than the residual path: with the latch
   restored and IRQ 24 pending, memlmd's handler runs with
   `operation == OP_IDLE` and takes its else-branch, which writes
   `KIRK_SET_END_PROCESSING_PATTERN(KIRK_GET_PROCESSING_STATUS_PATTERN())` and
   `sync` (`memlmd_02.c:864-866`). That residual path is documented, expected,
   and harmless - but if it is reached, `module_stop` refuses unload, because
   the machine state is not the one this probe promised to leave behind.
6. **Rows stop on the first fatal.** `module_start` breaks out of the row loop
   on any leaf fatal stage, on a guard-line failure, or on an unverified
   restore, and still writes the record (except on an unverified restore,
   where host I/O is skipped and the record stays in RAM as evidence).

## Buffers and coherency

One 448-byte, 64-byte-aligned Main RAM buffer the module owns:

| offset | size | contents |
|---|---|---|
| `0x000` | 64 | source guard line |
| `0x040` | 128 | KIRK source block: 4-byte length `0x40`, 64 data bytes, 60 poison bytes |
| `0x0C0` | 64 | source guard line |
| `0x100` | 64 | destination guard line |
| `0x140` | 64 | destination line: 20 digest bytes, 44 poison bytes |
| `0x180` | 64 | destination guard line |

`module_start` issues one `sceKernelDcacheWritebackInvalidateRange` over the
whole buffer (owned Main RAM, 64-byte aligned, a whole number of lines, never
a global flush) and from then on touches it **only** through its K1 alias, so
no dirty cached copy can shadow the DMA and no stale cached copy can be read
back. The destination line is re-poisoned before every row, so a row in which
KIRK wrote nothing can never be mistaken for a row that produced the right
digest, and the digest check also requires the 44 bytes past the digest to
still hold the poison - which is how the probe checks that KIRK wrote exactly
`0x14` bytes. All four guard lines are read back into every row and compared;
a mismatch stops the run with `KAI_HOST_FATAL_GUARD`.

The record is handled the same way: one targeted writeback-invalidate, then
K1 only, because the leaf publishes every row word through K1.

## The twelve rows

Six row kinds, two repetitions (`REPEAT 2`), row index = repetition * 6 + kind.
Every row is a complete arm - start - poll - observe - acknowledge - observe -
end sequence.

| kind | name | `0x20` | first `0x28` | second `0x28` | `0x24` |
|---:|---|---|---|---|---|
| 0 | `firmware` | `0x33` | - | status read back | `0x33` |
| 1 | `arm_zero` | `0x00` | - | status read back | `0x00` |
| 2 | `arm_one` | `0x01` | - | status read back | `0x01` |
| 3 | `partial_ack` | `0x33` | `0x10` | status read back | `0x33` |
| 4 | `superset_ack` | `0x33` | `0x33` | - | `0x33` |
| 5 | `polled` | not written | - | status read back | not written |

The exact register sequence one row performs, in order:

1. `mfic` -> `entry_latch`; `mtic $zero,$0`; `mfic` -> `disabled_latch`;
   `mfc0 Config`. Latch and Config checked; these paths touch no device
   register at all.
1b. **Bus clock**: `lw 0xBC100050` -> `busclock_before`;
   `sw (that | 0x80) -> 0xBC100050`; `sync`; `lw` back ->
   `busclock_enabled_read`; require bit `0x80`, else
   `KAI_FATAL_BUSCLOCK_ENABLE` (9).
2. Preconditions, now meaningful (latch, Config, `lw 0x1C`, `lw 0xBC300004`,
   `lw 0xBC300000`). No KIRK store yet.
3. Sample slot `pre`.
4. `sw command(0x0B) -> 0xBDE00010`, `sync`.
5. `sw source_phys -> 0xBDE0002C`, `sw dest_phys -> 0xBDE00030`, `sync`.
6. If armed: `sw arm_value -> 0xBDE00020`, `sync`.
7. `mfc0 Count` -> `count_before_start`; `sw 1 -> 0xBDE0000C`; `sync`;
   `mfc0 Count` -> `count_after_start`; sample slot `started`.
8. Poll `lw 0xBDE0001C` until nonzero, bounded by a CP0 Count budget of
   1,000,000 ticks (unsigned subtraction, so a Count wrap is harmless) and a
   loop budget of 100,000 iterations. `mfc0 Count` -> `count_at_poll_exit`;
   read `0x1C` and `0x14`; sample slot `complete`.
9. If a fixed acknowledge is planned: `sw ack_fixed_value -> 0xBDE00028`,
   `sync`, sample slot `ack_fixed`.
10. If a status acknowledge is planned: `lw 0x1C`, `sw that -> 0xBDE00028`,
    `sync`, sample slot `ack_status`.
11. If an end-async pattern is planned: `sw end_async_value -> 0xBDE00024`,
    `sync`, sample slot `end_async`.
12. Recovery: if `(0x1C & ~KAI_STATUS_IDLE_MASK) != 0`,
    `sw 0x1C -> 0xBDE00028`, `sync`, sample slot `recovery`.
13. Sample slot `final`; read `0x1C`, `0xBC300004`, `0xBC300000`; set
    `IDLE_VERIFIED` if the status is exactly zero, then set
    `SAFE_STATE_VERIFIED` or a fatal stage from the masked test.
13b. **Bus clock restored**, still under the suspended latch and after every
    KIRK observation: `sw busclock_before -> 0xBC100050`; `sync`; `lw` back ->
    `busclock_restored_read`; set `BUSCLOCK_RESTORED` when the readback equals
    the saved value, else `KAI_FATAL_BUSCLOCK_RESTORE` (10). Skipped entirely
    on the paths that never enabled it.
14. `mtic entry_latch,$0`; `mfic` -> `restored_latch`; sample slot `restored`.
    This last sample deliberately reads KIRK with the clock back off: its
    `0x1C` and `0x14` are the latched values, and comparing them with the
    pre-enable state is free evidence. The static inspector pins it to exactly
    one sample block's worth of reads so it cannot grow.

A **sample** is eight lossless words: `0xBDE0001C`, `0xBDE00014`,
`0xBC300004`, `0xBC300000`, CP0 Cause, CP0 Status, MFIC, CP0 Count. Nine slots
per row; the slot's validity bit is set last, so a partially written slot is
never reported as taken, and the normalizer requires every untaken slot to be
all zero.

Between rows, the next row's own preconditions require `0x1C == 0` and bit 24
clear; a failure is `fatal_stage` 4 or 5 and the host loop stops.

## Static inspection

`inspect_kirk_async_irq_probe.py` runs over the **real linked ELF and PRX** and
its rules are re-run by the mutation tests over deliberately corrupted copies
of those same words. The MMIO argument is the load-bearing one:

* exactly two `lui` instructions in the leaf name an address in
  `[0xBC000000, 0xC0000000)`, and they must be `0xBDE00000` and `0xBC300000`;
* each of those two registers - and the row pointer, the saved `$ra` and the
  entry-latch register - is written **exactly once**, at its expected index;
* **taint never propagates**: a base register may appear only as the `rs` of a
  `lw`/`sw`. Using it as an ALU operand, a branch comparison, a shift operand
  or a store's data operand is rejected outright, so no other register can ever
  come to hold an MMIO address;
* every `lw`/`sw` through a base register must resolve to a whitelisted
  address, with the exact expected occurrence count; negative displacements are
  rejected;
* every other `lw`/`sw` must use the row pointer with a 4-aligned offset inside
  `[0, KAI_ROW_SIZE)`;
* every MMIO **store** must lie between the `mtic $zero` and the `mtic
  entry_latch`, and no MMIO load may precede the suspend;
* the bus-clock sequence must be exactly save, enable, read back, restore, read
  back, in that index order; every KIRK access and every INTC read must follow
  the enable store; no KIRK store may follow the restore store; and exactly one
  sample block's worth of KIRK and INTC reads (two each) may follow it;
* `mtc0`, `CACHE`, `LL`/`SC`, `JAL`, `JALR`, `SYSCALL`, `BREAK` and `ERET` are
  rejected in the leaf; `mtc0` and the LL/SC family are additionally rejected
  across the module's whole `.text` and `.sceStub.text`, and no instruction
  anywhere in the module may `lui` an unexpected MMIO base.

The pinned word table (`SEQUENCE_WORDS` in `generate_build_id.py`) and both
address whitelists feed the sequence digest that is embedded in the module and
checked by the normalizer, so a change to the measured sequence is visible in
the record itself.

## Normalization: hypotheses versus findings

`normalize_kirk_async_irq_probe.py` keeps two things strictly apart.

**Hypotheses** are about the *validity* of the observation, never about the
answer:

| name | statement |
|---|---|
| `h1_preconditions_met` | entry latch 1, latch suspended, Config `0x480`, KIRK idle and bit 24 clear before the first store |
| `h2_latch_suspended_throughout` | every sample before the restore shows MFIC 0; the post-restore sample shows the entry value |
| `h3_required_stages_reached` | every unconditional stage reached, no fatal stage, every unconditional sample slot taken |
| `h4_poll_ended_on_status` | the poll ended because `0x1C` went nonzero, not on a budget |
| `h5_conditional_writes_match_plan` | the row's conditional writes are exactly the ones its kind plans, and the stages, the written flags and the sample slots all agree |
| `h6_kirk_safe_at_restore` | no `0x1C` bit outside `KAI_STATUS_IDLE_MASK`, and bit 24 clear, before the latch was restored |
| `h7_latch_restored` | the restored latch equals the entry latch |
| `h8_kirk_result_success` | `0xBDE00014` read `0` |
| `h9_digest_matches_expected` | the destination holds the host-computed SHA-1 and nothing past 20 bytes |
| `h10_guards_intact` | all four guard lines still hold their canonical patterns |
| `h11_samples_consistent` | samples agree with the scalar duplicates and every untaken slot is all zero |
| `h12_count_fences_consistent` | the recorded delta is the difference of the recorded fences |
| `h13_repetitions_agree` | the answer-bearing observations are identical across the two repetitions |
| `h16_precheck_taken_with_clock_on` | the bus clock was enabled and read back with `KIRK_BUS_CLOCK` set before any KIRK read |
| `h17_busclock_restored` | `0xBC100050` was put back to the exact value observed at entry |
| `h15_completion_evidence_sufficient` | either the start cleared the status and the poll ended on it, or the destination digest and a success result back the completion |

and one hypothesis that is **reported but does not gate the claim**:

| name | statement |
|---|---|
| `h14_start_clears_status` | the `started` sample's `0x1C` is `0`, so the poll below it cannot exit on a stale value |

`h14` is an answer about the device, not a statement about the validity of the
observation. Hardware may legitimately leave `PHASE1_FINISH` set through the
start write; gating on `h14` would turn that answer into a probe failure. What
the claim does require is `h15`: whichever way `h14` went, the row must carry
evidence that KIRK actually completed *this row's* command. The output carries
`hypothesis_gates_the_claim` so a reader never has to infer which is which.

The top-level classification `kirk_async_irq_observation_valid` is claimed only
when every **gating** hypothesis holds for every row and the record carries no
anomaly and no identity error. A claimed classification whose top-level
`completion_timing` reads `completion_timing_ambiguous` means the record is
sound but the per-sample timing of KIRK's completion cannot be attributed, so
the Q1/Q7/Q8 findings are observations only - `conditioning` then reads
`completion_timing_ambiguous` rather than naming a conclusion.

**Findings** are the answers to Q1, Q7 and Q8, derived from the raw rows and
reported whether or not the claim is made. Each finding carries `rows_valid`
and `completion_timing`. `q7` additionally carries
`ack_leaves_status_finished_bit`, which reports for every status-acknowledging
row whether `0xBDE0001C` went to zero (`cleared_to_zero`), stayed at
`PHASE1_FINISH` (`kept_finished_bit`), or did something else - a verdict, never
a pass or a fail, because the measured idle state suggests the bit stays set.
No hypothesis asserts an answer, so a surprising result - "the interrupt
asserts regardless of the arm pattern", "a non-matching mask clears the status
anyway" - is reported as a finding, not as a failure. The tests exercise this
directly: a synthetic record in which only some arm patterns assert still
qualifies, and its `conditioning` reads `conditioned_on_arm_pattern`.

## Residual risks, stated plainly

These are the things that can still go wrong on hardware. None of them is
hypothetical-only; each is a real consequence of asking the device a question
whose answer is not known.

1. **A KIRK interrupt line that no acknowledge clears.** If bit 24 is asserted
   and neither the row's designed acknowledge nor the recovery acknowledge
   clears it, the leaf records `KAI_FATAL_PENDING_LEFT_SET` and restores the
   latch anyway. memlmd's handler then runs with `operation == OP_IDLE` and
   acknowledges with whatever `0x1C` returns (`memlmd_02.c:864-866`). If the
   line is genuinely stuck, that handler will be re-entered continuously - an
   interrupt storm that ends in a device reset. The alternative, returning with
   interrupts suspended from a module that refuses to unload, is worse: the
   machine would be unusable with no handler able to run at all. `module_stop`
   refuses unload in this case, so the state is visible rather than silently
   cleared by a reload.
2. **A poll that times out with a job still in flight.** If `0x1C` never goes
   nonzero within the Count budget the row records
   `KAI_FATAL_POLL_TIMEOUT` and continues into its acknowledge steps, which
   then write masks to `0xBDE00028` (and `0xBDE00024`) while KIRK may still be
   working. Those are the same registers and the same value classes the
   firmware writes, so this is not an unknown operation, but it is an
   out-of-order one. KIRK may then complete asynchronously *after* the latch
   is restored; memlmd's idle handler acknowledges it, and the next row's
   precondition (`0x1C == 0`) catches any residue and stops the run with
   `KAI_FATAL_PRECHECK_STATUS`.
3. **Interrupts are suspended for up to the Count budget.** 1,000,000 CP0
   Count ticks is roughly 9 ms at the 222 MHz PSPLink clock (Count advances at
   about half the CPU clock). A successful command 11 over 64 bytes should
   finish in microseconds, so the budget is only reached if something has
   already gone wrong - but a 9 ms interrupt hole will visibly delay the timer
   tick. The loop budget of 100,000 uncached reads is the slower of the two and
   is a backstop only, for the case where Count is not advancing at all.
4. **KIRK must already be enabled.** `kirk_cmd11_hash` calls
   `kirk_check_enabled()`, which `crash()`es the KIRK core if the PSP interface
   status bit is clear (`kirk-rom.c:2014-2020`, `:2289`). On a booted 6.60 ME
   machine KIRK has decrypted every loaded module, so it is enabled; this
   probe does not and cannot verify that bit from the CPU side, and it is
   recorded here as an assumption rather than a check.
5. **memlmd is assumed idle.** This module makes no `sceUtils*` and no memlmd
   call, so it cannot itself start a job through the firmware. The runtime
   check on the assumption that nothing else has one in flight is the masked
   `0x1C` precondition, evaluated before every row's first KIRK store. That
   check is now weaker than v1's by exactly one bit: a KIRK that has genuinely
   finished a foreign phase 1 and has not yet been acknowledged reads `0x01`
   and will be accepted. It has to be - `0x01` is the measured quiescent value
   - and the cost is bounded: such a job's interrupt would already be pending,
   which the INTC bit-24 precondition still rejects.
6. **The start write may not clear the status.** If it does not
   (`h14_start_clears_status` false), the poll exits on iteration 0 against a
   stale value and every sample after it is taken at an unknown point relative
   to KIRK's actual completion. The record still qualifies when the destination
   digest and the result register back the completion (`h15`), but the Q1/Q7/Q8
   findings are then labelled `completion_timing_ambiguous` and must not be
   read as answers. **If v2 comes back ambiguous, the next probe has to fence
   completion some other way** - for example by polling a second, longer
   command and comparing, or by reading `0x14` before and after - rather than
   by trusting the status transition.

7. **The bus clock is a machine-state change this module makes.** It enables
   `KIRK_BUS_CLOCK` at `0xBC100050` and puts back the exact value it read, not
   a clear of bit 7: if the clock arrived enabled it is left enabled. The
   read-modify-write is safe for the same reason memlmd's is - the latch is
   already suspended, so nothing can interleave. If the restore readback does
   not match, `busclock_restore_failed` is recorded and the normalizer's claim
   is blocked, but unload is **not** refused: memlmd's own `StopSys` leaves
   KIRK's clock enabled (`memlmd_02.c:946`), so a clock left on is a state the
   firmware itself reaches, not a hazard.
8. **Enabling the clock may itself change what KIRK reports.** v2 read
   `0xBDE0001C == 1` and `0xBDE00014 == 1` with the clock off; those are
   latched values and may not survive the clock coming up. v3 therefore records
   the first post-enable `0x1C` as `precheck_status_1c`, and the post-restore
   sample records `0x1C` and `0x14` again with the clock back off. If the
   post-enable status is not in `KAI_STATUS_IDLE_MASK`, the row is fatal 4 and
   the run stops - which would be a finding in its own right, not a bug.

## Unload policy

`module_stop` refuses unload **only** for an unsafe machine state: an
unverified latch restore, a KIRK block left holding a status pattern, an
INTC bit 24 left set, or the record-alignment refusal that leaves the record's
cache coherency unresolved. A host0 open/write/close failure permits unload -
stranding the module would force a device reset for no safety benefit - and
stays visible in `output_open_result` inside the record and in the lifetime
fields. A guard-line failure also permits unload: it is evidence about where
KIRK wrote, not an unsafe CPU or interrupt state.

## Build, inspect, test

From WSL, with the pinned toolchain:

```
wsl --cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/kirk_async_irq_probe \
    --exec /usr/bin/env \
    PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev \
    PATH=.../pspdev/bin:.../pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    /usr/bin/make clean all inspect test
```

`all` builds `psprecomp_kirk_async_irq.elf` / `.prx` and the manifest;
`inspect` writes `static-inspection.json`; `test` runs the Python suite (layout
consistency, the row plan, the KIRK command-11 source block, inspector
acceptance, the mutation battery over the real linked words, the normalizer
golden record, every hypothesis failure, the findings logic, structural
failures, manifest identity and output aliasing) and then builds and runs the
host lifecycle test, which compiles the real `module_start`/`module_stop`
against mocked SDK calls and asserts the exact bytes handed to `sceIoWrite`.

Machine profile: `docs/hardware-results/PSP-1000-660ME-20260728.profile.json`.

## Before staging

* Rebuild from a clean tree and compare the ELF and PRX SHA-256 in
  `psprecomp_kirk_async_irq.manifest.json`.
* Read `static-inspection.json` and confirm `mmio_stores` contains no
  `0xBC30xxxx` entry.
* Read the leaf disassembly (`psp-objdump -d`) and confirm the two `lui`
  instructions and the `mtic` pair.
* Confirm that no other KIRK user is active: the probe's own precondition
  (`0x1C == 0`) is the runtime check, but a PSPLink prompt with nothing else
  loaded is the intended state.
* The output path `host0:/psprecomp_kirk_async_irq_v3.bin` is opened
  `O_EXCL`; remove any previous file on the host first. Each version has its
  own filename and its own record magic (`PSPKAI01`/`02`/`03`), so the
  normalizer refuses an older record outright rather than misreading it.
* Confirm in `static-inspection.json` that `busclock_window` reads
  save < enable < readback < restore < readback, and that
  `mmio_stores` contains `0xBC100050` with exactly two sites.
