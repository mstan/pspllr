# MTIC / Status.IE coupling probe (`psprecomp-mtic-status-ie-v1`)

**This package has never been run on PSP hardware.** It is a reviewed source
and build package only. Nothing in this directory may be staged onto a device
before a reviewer has checked the exact ELF and PRX SHA-256 values recorded in
`psprecomp_mtic_status_ie.manifest.json` and `static-inspection.json` against a
freshly rebuilt tree.

Owning issue: `beads-tud.23.2`. Open question Q2 of
[BOOT-GAP-ENUMERATION-20260912.md](../../../docs/reference-results/BOOT-GAP-ENUMERATION-20260912.md)
section 7; group B's interrupt-delivery predicate depends on the answer.

## The question

Allegrex `MFIC`/`MTIC` (rd=0) operate on an interrupt-control state that uofw
names `INTR_CTRL_STATE`. Jpcsp models `MFIC` as `Status.IE` and `MTIC` as
`setInterruptsEnabled` (`Instructions.java:752-790`). uofw's handler trampoline
clears `Status` bit 0 in software around the handler call and issues
`mtic $0,$0` afterwards (`interruptman/end.S:38-41, :69`), which shows the
firmware manages both but does **not** show that `MTIC` writes `Status` bit 0.
PSPRecomp models the latch separately from `Status.IE` and requires **both** in
its delivery predicate (`runtime/src/cpu/interpreter.cpp`,
`interrupt_requested_known`).

What hardware has already said, in captures that were not designed for this
question:

| Record | Observation |
|---|---|
| `HW-IRQ-002` (2026-07-29) | `MFIC` after `MTIC 0` reads 0 at 0..20 NOP spacings and 1 after the restore. **No Status read at all.** |
| `HW-CP0-STATUS-IM2-20260908` | Status `0x00088600` under the suspended latch, `0x00088601` after the `mtic` restore. No read before the suspend, no immediate read after it. |
| `HW-KIRK-ASYNC-IRQ-20260912` v3 | Status `0x00088600` in every sample under the suspended latch (all with `MFIC` 0). |
| `cache1b`, `cache4`, `systimer` leaves | Same two values, same way. |

Two consistent values, never an ordered before/after capture, never the
reverse direction. This probe supplies exactly what is missing:

| ID | Question | Rows |
|---|---|---|
| Q2a | Does `mtic $zero` clear CP0 Status bit 0, and does `mtic entry_latch` set it back? Is the change visible to the very next instruction? | class 0, both orders |
| Q2b | With the latch never written by `mtic`, does an `mtc0 Status` that clears bit 0 make `MFIC` read 0, and does writing the entry Status back make it read 1? | class 1, both orders |
| Q2c | With the latch suspended by `mtic $zero`, does an `mtc0 Status` that sets bit 0 make `MFIC` read 1, and does clearing it again make `MFIC` read 0? | class 2, both orders |
| order | Does the first value read after an operation depend on whether Status or MFIC is read first? | every class, the two orders compared |
| timing | Does the read immediately after an operation equal the read eight NOPs later? | every operation |

If Q2a/Q2b/Q2c all come back coupled, `Status.IE` **is** the latch and the
runtime's separate `interrupt_control_enabled` must become a view of
`Status` bit 0. If they come back independent, the runtime's two-predicate
model is right and the firmware's `0x00088601` must come from somewhere else.
Either answer is a finding; neither is a failure.

## The leaf

One register-only assembly leaf (`mtic_status_ie_sequences.S`). No stack, no
call, no `lui` of any kernel or MMIO address, no memory access except through
the pinned row pointer, no `CACHE`, no LL/SC. It is six straight-line paths
selected by `row_kind`: three operation classes x two sample orders.

| class | name | op1 | op2 | op3 | op4 |
|---:|---|---|---|---|---|
| 0 | `mtic_suspend_restore` | `mtic $zero,$0` | `mtic entry_latch,$0` | - | - |
| 1 | `mtc0_clear_ie` | `mtc0 (entry_status with bit 0 clear),Status` | `mtc0 entry_status,Status` | - | - |
| 2 | `mtic_zero_mtc0_set_ie` | `mtic $zero,$0` | `mtc0 (latch0_status with bit 0 set),Status` | `mtc0 latch0_status,Status` | `mtic entry_latch,$0` |

`latch0_status` is CP0 Status read under the suspended latch, after op1's
settled sample. Every Status value the leaf writes is therefore a value it
read in the same row, or that value with bit 0 alone changed - and the static
inspector proves that from the linked words (see below).

Each operation is followed by an **immediate** sample whose first read is the
very next instruction word, then eight NOPs, then a **settled** sample. A
sample is eight lossless words: two Status reads, two MFIC reads (in the row's
order: Status, MFIC, MFIC, Status for `status_first`; MFIC, Status, Status,
MFIC for `mfic_first`), CP0 Cause and CP0 Count.

Sequence of one row:

1. `mfic` -> `entry_latch`; `mfc0 Status` -> `entry_status`; `mfc0 Cause`,
   `mfc0 Config`. Observation bits for IE set, Cause.IP nonzero, EXL/ERL.
2. Preconditions: `entry_latch == 1`, `Status & (EXL|ERL) == 0`. A failure
   records `fatal_stage` 1 or 2 and goes straight to the exit block **having
   written nothing**.
3. Dispatch on `row_kind` (unknown kind: `fatal_stage` 4, nothing written).
4. Sample slot `entry`.
5. For each operation: `op1_written`..`op4_written` <- the value about to be
   written; the operation word; the immediate sample; stage `OPn_DONE`; eight
   NOPs; the settled sample; stage `OPn_SAMPLED`.
6. Class 2 only, between op1 and op2: `mfc0 Status` -> `latch0_status`; if
   `Cause & 0xFF00` is nonzero the two `mtc0` writes are **skipped** with
   `fatal_stage` 3 (`MSI_FATAL_PENDING_IP_AT_SET`) and the row proceeds
   directly to op4, the latch restore. Raising `Status.IE` by `mtc0` with an
   interrupt already pending is the one thing this probe declines to do.
7. Exit block: `mfic` -> `restored_latch`; `mfc0 Status` -> `restored_status`;
   `mfc0 Cause` -> `restored_cause`; stage `RESTORED_SAMPLED`; return.

The host requires `restored_latch == entry_latch` **and**
`restored_status == entry_status` for every row. A row that fails that never
reaches host I/O and `module_stop` refuses unload: the record stays in RAM as
evidence.

## Twelve rows

Six kinds, two repetitions, row index = repetition * 6 + kind:

| kind | class | sample order |
|---:|---|---|
| 0 | `mtic_suspend_restore` | `status_first` |
| 1 | `mtic_suspend_restore` | `mfic_first` |
| 2 | `mtc0_clear_ie` | `status_first` |
| 3 | `mtc0_clear_ie` | `mfic_first` |
| 4 | `mtic_zero_mtc0_set_ie` | `status_first` |
| 5 | `mtic_zero_mtc0_set_ie` | `mfic_first` |

## Safety contract as implemented

1. **Nothing but the latch and Status bit 0 changes.** The leaf touches no
   MMIO address (the module-wide scan finds zero MMIO access sites and zero
   MMIO base materializations), writes no CP0 register but Status, and every
   Status write is a read-back value or that value with bit 0 changed.
2. **Every path restores.** Classes 0 and 2 end with `mtic entry_latch`;
   class 1 ends with `mtc0 entry_status`. The pre-write fatal paths wrote
   nothing. The host checks the restore on both the latch and Status.
3. **Interrupts are suspended for at most a few hundred instructions.** The
   longest window is class 2: `mtic $zero` through four samples and two `mtc0`
   writes to `mtic entry_latch`. There is no poll and no bounded wait.
4. **The one deliberate enable.** Class 2's op2 sets `Status.IE` by `mtc0`
   under a suspended latch. If Status.IE is the latch this enables interrupts
   for the span of one sample and eight NOPs, which is the normal PSPLink
   prompt state; if it is not, nothing happens. Either way the row first
   checks that no interrupt is pending (`Cause & 0xFF00 == 0`) and refuses
   with a distinct fatal stage otherwise. An interrupt arriving inside that
   window is taken and returned from normally; the samples record `Cause` so
   the normalizer reports it (`h10_no_interrupt_taken_mid_row`, non-gating).
5. **Fail closed on the machine state we did not expect.** Entry latch not 1,
   EXL or ERL set, unknown row kind: no write, distinct fatal stage, run stops
   after that row with the record written.

## Static inspection

`inspect_mtic_status_ie_probe.py` runs over the **real linked ELF and PRX** and
its rules are re-run by the mutation tests over deliberately corrupted copies
of those same words:

* the leaf begins `or $t9,$ra,$zero ; or $t0,$a0,$zero` and ends `jr $t9 ; nop`,
  with exactly one `jr`, no `j`/`jal`/`jalr`/REGIMM, after the last operation;
* the entry-latch register is written exactly once, by the first `mfic`,
  before the first `mtic`; the entry-Status register exactly once, by the first
  `mfc0 Status`, before the first `mtc0`;
* every `lw`/`sw` uses the row pointer with a 4-aligned offset inside
  `[0, MSI_ROW_SIZE)`; any `lui` with an immediate >= `0x8000` is rejected;
* `mfc0` is limited to Count, Status, Cause, Config; `mtc0` to Status, and
  its source register's nearest preceding definition must be an `mfc0 Status`,
  or `sll r,r,1` preceded by `srl r,X,1`, or `ori r,X,1`, where `X` was itself
  defined by an `mfc0 Status`;
* `mtic` operands are `$zero` or the entry-latch register, and the number of
  suspends equals the number of restores;
* **the word after every `mtic` and every `mtc0` is an `mfc0 Status` or an
  `mfic`** - the immediate sample's first read;
* the eight words before every settled sample's first read are NOPs and the
  word before them is not;
* every pinned word occurs exactly its pinned number of times (`SEQUENCE_WORDS`
  in `generate_build_id.py`), including the two Status-derivation idioms;
* module-wide: no LL/SC, no COP0 CO-space instruction (`eret` etc.), every
  `mtc0` and `mtic` in the module lies inside the leaf, no MMIO base and no
  MMIO access anywhere.

The pinned word table feeds the sequence digest embedded in the module and
checked by the normalizer, so a change to the measured sequence is visible in
the record itself.

## Normalization: hypotheses versus findings

Gating hypotheses (validity of the observation):

| name | statement |
|---|---|
| `h1_entry_preconditions_met` | entry latch 1, no EXL/ERL, preconditions stage reached |
| `h2_required_stages_reached` | every stage and every sample slot the row's class requires, no fatal stage |
| `h3_written_values_match_plan` | `op1..op4_written` equal the values recomputed from the row's own entry/latch0 reads and the class plan |
| `h4_latch_and_status_restored` | restored latch and Status equal the entry values, host agrees, exit block reached |
| `h5_untaken_slots_zero` | every untaken sample slot and every reserved word is zero |
| `h6_set_row_not_gated_out` | no class-2 row skipped its `mtc0` pair on a pending interrupt |
| `h7_repetitions_agree` | Status bit 0 and MFIC agree in every sample across the two repetitions of each kind |

Reported-only hypotheses (answers about the CPU, never gating):

| name | statement |
|---|---|
| `h8_no_intra_sample_drift` | the two Status reads and the two MFIC reads inside a sample agree |
| `h9_immediate_equals_settled` | the immediate read equals the settled read after every operation |
| `h10_no_interrupt_taken_mid_row` | Cause.IP is unchanged from entry in every sample |

Findings: `coupling_model` (`status_ie_is_the_interrupt_latch`,
`status_ie_and_interrupt_latch_are_independent`, or
`partially_coupled_see_per_class_verdicts`), the per-class verdicts `q2a`,
`q2b`, `q2c`, the `ordering` comparison between the two sample orders, the
`timing` comparison between immediate and settled reads, and the raw
`entry_state` of every row. The tests build golden records under both the
coupled and the independent model and require both to qualify.

## Build, inspect, test

From WSL, with the pinned toolchain:

```
wsl --cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/mtic_status_ie_probe \
    --exec /usr/bin/env \
    PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev \
    PATH=.../pspdev/bin:.../pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    /usr/bin/make clean all inspect test
```

Machine profile: `docs/hardware-results/PSP-1000-660ME-20260728.profile.json`.

## Before staging

* Rebuild from a clean tree and compare the ELF and PRX SHA-256 in
  `psprecomp_mtic_status_ie.manifest.json`.
* Read `static-inspection.json`: `mtc0.provenance_counts` must read 4 / 2 / 2
  (read-back / IE set / IE clear), `mtic.suspend_count == restore_count == 4`,
  sixteen `immediate_reads` and sixteen `settle_runs`.
* Read the leaf disassembly (`psp-objdump -d`) and confirm there is no `lui`
  and that every `mtic`/`mtc0` is directly followed by `mfc0 $v0,$12` or
  `mfic $v1`.
* The output path `host0:/psprecomp_mtic_status_ie_v1.bin` is opened `O_EXCL`;
  remove any previous file on the host first.
