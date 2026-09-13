# KIRK asynchronous-IRQ probe (`psprecomp-kirk-async-irq-v1`)

**This package has never been run on PSP hardware.** It is a reviewed source
and build package only. Nothing in this directory may be staged onto a device
before a reviewer has checked the exact ELF and PRX SHA-256 values recorded in
`psprecomp_kirk_async_irq.manifest.json` and `static-inspection.json` against a
freshly rebuilt tree.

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
   and loads only from `0xBDE00014/0x1C` and `0xBC300000/0xBC300004`, and
   proves the whitelist is total (see "Static inspection" below).
3. **No CP0 write, no `CACHE`, no LL/SC, no stack, no call.** `mtc0` is
   rejected outright by the inspector - in the leaf and in the whole module -
   so Status, Count and Compare cannot be written. `mfc0` is restricted to
   Count (9), Status (12), Cause (13) and Config (16).
4. **Preconditions before any KIRK write.** `0xBDE0001C == 0`,
   `0xBC300004` bit 24 clear, `entry_latch == 1`, `Config == 0x00000480`. A
   failure records a distinct `fatal_stage` (1-5) and branches straight to the
   restore block, having issued no store to the KIRK block at all. The
   `0x1C == 0` precondition is also the check on the assumption that memlmd is
   idle at the PSPLink prompt: this module makes no `sceUtils*` and no memlmd
   call, so it cannot itself have left a job running.
5. **The latch is restored only after KIRK is idle, or with a distinct fatal
   stage recorded.** After the row's designed acknowledge the leaf performs a
   *recovery* acknowledge if `0x1C` is still nonzero, recorded separately as
   `recovery_ack_used` so it can never be mistaken for the designed one. It
   then reads `0x1C` and `0xBC300004` one last time: if both are clear it sets
   `KAI_STAGE_IDLE_VERIFIED`, otherwise it records `KAI_FATAL_KIRK_NOT_IDLE`
   (7) or `KAI_FATAL_PENDING_LEFT_SET` (8). **Either way it restores the
   latch.** Leaving the machine with interrupts suspended by a module that then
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
   `mfc0 Config`.
2. Preconditions (latch, Config, `lw 0x1C`, `lw 0xBC300004`,
   `lw 0xBC300000`). No store yet.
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
12. Recovery: if `0x1C` is still nonzero, `sw that -> 0xBDE00028`, `sync`,
    sample slot `recovery`.
13. Sample slot `final`; read `0x1C`, `0xBC300004`, `0xBC300000`; set
    `IDLE_VERIFIED` or a fatal stage.
14. `mtic entry_latch,$0`; `mfic` -> `restored_latch`; sample slot `restored`.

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
| `h6_kirk_idle_at_restore` | `0x1C == 0` and bit 24 clear before the latch was restored |
| `h7_latch_restored` | the restored latch equals the entry latch |
| `h8_kirk_result_success` | `0xBDE00014` read `0` |
| `h9_digest_matches_expected` | the destination holds the host-computed SHA-1 and nothing past 20 bytes |
| `h10_guards_intact` | all four guard lines still hold their canonical patterns |
| `h11_samples_consistent` | samples agree with the scalar duplicates and every untaken slot is all zero |
| `h12_count_fences_consistent` | the recorded delta is the difference of the recorded fences |
| `h13_repetitions_agree` | the answer-bearing observations are identical across the two repetitions |

The top-level classification `kirk_async_irq_observation_valid` is claimed only
when **every** hypothesis holds for **every** row and the record carries no
anomaly and no identity error.

**Findings** are the answers to Q1, Q7 and Q8, derived from the raw rows and
reported whether or not the claim is made. Each finding carries `rows_valid`.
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
   check on the assumption that nothing else has one in flight is the
   `0x1C == 0` precondition, evaluated before every row's first KIRK store.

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
* The output path `host0:/psprecomp_kirk_async_irq_v1.bin` is opened
  `O_EXCL`; remove any previous file on the host first.
