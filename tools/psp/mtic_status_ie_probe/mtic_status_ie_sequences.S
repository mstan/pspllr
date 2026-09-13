/*
 * MTIC / Status.IE coupling probe leaf.
 *
 * One function, called as psprecomp_mtic_status_ie_leaf(row_uncached_pointer).
 * The argument is the K1 (uncached) alias of one MticStatusIeRow.  The leaf:
 *   - uses no stack, makes no call, executes no LL/SC, executes no CACHE
 *     instruction and touches no MMIO address at all (there is no lui of any
 *     device base anywhere in it),
 *   - reads CP0 Status (12), Cause (13), Count (9) and Config (16) and the
 *     interrupt latch (mfic $rt,$0),
 *   - writes ONLY the interrupt latch (mtic $zero,$0 / mtic $t5,$0) and
 *     CP0 Status (mtc0 $a1|$t6|$t7, Status), and every Status value it
 *     writes is either a value it read in the same row or that value with
 *     bit 0 (IE) alone changed,
 *   - is six straight-line paths selected by row_kind: three operation
 *     classes x two sample orders.  The sample order decides which read is the
 *     instruction IMMEDIATELY after each operation word (Status-first or
 *     MFIC-first), with no instruction of any kind in between.  That is the
 *     whole point of the probe and the static inspector checks it word by
 *     word: the instruction after every mtic and every mtc0 is an mfc0
 *     Status or an mfic.
 *   - restores the latch (classes 0 and 2) or Status (class 1) to the value
 *     read at entry on every path, including the fatal ones, and records the
 *     restored MFIC / Status / Cause in the row before returning.
 *
 * Register assignment (all caller-saved; no callee-saved register is touched,
 * so no stack frame is required):
 *   $t0  row pointer (K1); base of every load and store        [pinned]
 *   $t9  saved $ra                                             [pinned]
 *   $t5  interrupt latch sampled at entry                      [pinned]
 *   $t6  CP0 Status sampled at entry                           [pinned]
 *   $t7  CP0 Status sampled under the suspended latch (class 2 only)
 *   $t8  accumulated stage flags
 *   $a1  derived Status value handed to mtc0 (bit 0 cleared or set)
 *   $at $v0 $v1 $a2 $a3  scratch
 *
 * Every CP0 and MFIC/MTIC instruction is emitted as an explicit .word with the
 * mnemonic in a comment so that the encoding does not depend on the assembler
 * version.  The static inspector checks the exact linked words.
 */

#include "mtic_status_ie_layout.h"

    .set noreorder
    .set noat
    .text
    .align 2

/* Accumulate one stage bit and publish it immediately so that a leaf that
 * never returns still leaves an inspectable partial row. */
    .macro msi_flag bit
    ori     $t8, $t8, \bit
    sw      $t8, MSI_ROW_STAGE_FLAGS($t0)
    .endm

/* Informational observation bit; read-modify-write through the K1 row. */
    .macro msi_obs bit
    lw      $at, MSI_ROW_OBSERVATION_FLAGS($t0)
    nop
    ori     $at, $at, \bit
    sw      $at, MSI_ROW_OBSERVATION_FLAGS($t0)
    .endm

/* MSI_SETTLE_NOPS nops.  Kept as an explicit list so the count is visible in
 * the disassembly and pinned by the layout constant through the inspector. */
    .macro msi_settle
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    .endm

/* Store the four reads plus Cause and Count of one sample and set the slot's
 * validity bit last.  $v0 = status_a, $v1 = mfic_a, $a1 = mfic_b,
 * $a2 = status_b are already loaded by the order-specific read macro. */
    .macro msi_sample_store slot, bit
    sw      $v0, (MSI_ROW_SAMPLES + (\slot) * MSI_SAMPLE_SIZE + MSI_SAMPLE_STATUS_A)($t0)
    sw      $v1, (MSI_ROW_SAMPLES + (\slot) * MSI_SAMPLE_SIZE + MSI_SAMPLE_MFIC_A)($t0)
    sw      $a2, (MSI_ROW_SAMPLES + (\slot) * MSI_SAMPLE_SIZE + MSI_SAMPLE_STATUS_B)($t0)
    sw      $a1, (MSI_ROW_SAMPLES + (\slot) * MSI_SAMPLE_SIZE + MSI_SAMPLE_MFIC_B)($t0)
    .word   0x40026800            /* mfc0 $v0,Cause   (CP0 reg 13) */
    nop
    nop
    nop
    sw      $v0, (MSI_ROW_SAMPLES + (\slot) * MSI_SAMPLE_SIZE + MSI_SAMPLE_CAUSE)($t0)
    .word   0x40024800            /* mfc0 $v0,Count   (CP0 reg 9) */
    nop
    nop
    nop
    sw      $v0, (MSI_ROW_SAMPLES + (\slot) * MSI_SAMPLE_SIZE + MSI_SAMPLE_COUNT)($t0)
    lw      $at, MSI_ROW_SAMPLE_VALID_MASK($t0)
    nop
    ori     $at, $at, \bit
    sw      $at, MSI_ROW_SAMPLE_VALID_MASK($t0)
    .endm

/* Status-first sample: Status, MFIC, MFIC, Status.  The first word is the
 * one that must directly follow an operation in an immediate sample. */
    .macro msi_sample_s slot, bit
    .word   0x40026000            /* mfc0 $v0,Status  (CP0 reg 12)  -> status_a */
    .word   0x70030024            /* mfic $v1,$0                    -> mfic_a   */
    .word   0x70050024            /* mfic $a1,$0                    -> mfic_b   */
    .word   0x40066000            /* mfc0 $a2,Status  (CP0 reg 12)  -> status_b */
    msi_sample_store \slot, \bit
    .endm

/* MFIC-first sample: MFIC, Status, Status, MFIC. */
    .macro msi_sample_m slot, bit
    .word   0x70030024            /* mfic $v1,$0                    -> mfic_a   */
    .word   0x40026000            /* mfc0 $v0,Status  (CP0 reg 12)  -> status_a */
    .word   0x40066000            /* mfc0 $a2,Status  (CP0 reg 12)  -> status_b */
    .word   0x70050024            /* mfic $a1,$0                    -> mfic_b   */
    msi_sample_store \slot, \bit
    .endm

/* Dispatch helper: one sample in the order named by \o (s or m). */
    .macro msi_sample o, slot, bit
    msi_sample_\o \slot, \bit
    .endm

/* Operation followed by its immediate and settled samples.  \opword is the
 * exact mtic/mtc0 encoding; the immediate sample's first read is the very
 * next word. */
    .macro msi_op_and_sample o, opword, imm_slot, imm_bit, set_slot, set_bit, done_flag, sampled_flag
    .word   \opword
    msi_sample \o, \imm_slot, \imm_bit
    msi_flag \done_flag
    msi_settle
    msi_sample \o, \set_slot, \set_bit
    msi_flag \sampled_flag
    .endm

/* ---- class 0: mtic $zero ; mtic entry_latch. */
    .macro msi_path_mtic o
    msi_sample \o, MSI_SLOT_ENTRY, MSI_SLOT_BIT_ENTRY
    msi_flag MSI_STAGE_ENTRY_SAMPLED
    sw      $zero, MSI_ROW_OP1_WRITTEN($t0)
    msi_op_and_sample \o, 0x70000026 /* mtic $zero,$0 */, \
        MSI_SLOT_OP1_IMMEDIATE, MSI_SLOT_BIT_OP1_IMMEDIATE, \
        MSI_SLOT_OP1_SETTLED, MSI_SLOT_BIT_OP1_SETTLED, \
        MSI_STAGE_OP1_DONE, MSI_STAGE_OP1_SAMPLED
    sw      $t5, MSI_ROW_OP2_WRITTEN($t0)
    msi_op_and_sample \o, 0x700D0026 /* mtic $t5,$0 */, \
        MSI_SLOT_OP2_IMMEDIATE, MSI_SLOT_BIT_OP2_IMMEDIATE, \
        MSI_SLOT_OP2_SETTLED, MSI_SLOT_BIT_OP2_SETTLED, \
        (MSI_STAGE_OP2_DONE | MSI_STAGE_RESTORED), MSI_STAGE_OP2_SAMPLED
    b       .Lfinal
    nop
    .endm

/* ---- class 1: mtc0 (entry_status & ~1) ; mtc0 entry_status.  No mtic. */
    .macro msi_path_mtc0_clear o
    msi_sample \o, MSI_SLOT_ENTRY, MSI_SLOT_BIT_ENTRY
    msi_flag MSI_STAGE_ENTRY_SAMPLED
    srl     $a1, $t6, 1
    sll     $a1, $a1, 1
    sw      $a1, MSI_ROW_OP1_WRITTEN($t0)
    bne     $a1, $t6, 1f
    nop
    msi_obs MSI_OBS_CLEAR_WAS_NOOP
1:
    msi_op_and_sample \o, 0x40856000 /* mtc0 $a1,Status */, \
        MSI_SLOT_OP1_IMMEDIATE, MSI_SLOT_BIT_OP1_IMMEDIATE, \
        MSI_SLOT_OP1_SETTLED, MSI_SLOT_BIT_OP1_SETTLED, \
        MSI_STAGE_OP1_DONE, MSI_STAGE_OP1_SAMPLED
    sw      $t6, MSI_ROW_OP2_WRITTEN($t0)
    msi_op_and_sample \o, 0x408E6000 /* mtc0 $t6,Status */, \
        MSI_SLOT_OP2_IMMEDIATE, MSI_SLOT_BIT_OP2_IMMEDIATE, \
        MSI_SLOT_OP2_SETTLED, MSI_SLOT_BIT_OP2_SETTLED, \
        (MSI_STAGE_OP2_DONE | MSI_STAGE_RESTORED), MSI_STAGE_OP2_SAMPLED
    b       .Lfinal
    nop
    .endm

/* ---- class 2: mtic $zero ; mtc0 (latch0_status | 1) ; mtc0 latch0_status ;
 * mtic entry_latch.  The two mtc0 writes are skipped, with a distinct fatal
 * stage, if any Cause.IP bit is pending under the suspended latch. */
    .macro msi_path_mtc0_set o
    msi_sample \o, MSI_SLOT_ENTRY, MSI_SLOT_BIT_ENTRY
    msi_flag MSI_STAGE_ENTRY_SAMPLED
    sw      $zero, MSI_ROW_OP1_WRITTEN($t0)
    msi_op_and_sample \o, 0x70000026 /* mtic $zero,$0 */, \
        MSI_SLOT_OP1_IMMEDIATE, MSI_SLOT_BIT_OP1_IMMEDIATE, \
        MSI_SLOT_OP1_SETTLED, MSI_SLOT_BIT_OP1_SETTLED, \
        MSI_STAGE_OP1_DONE, MSI_STAGE_OP1_SAMPLED
    .word   0x400F6000            /* mfc0 $t7,Status  (CP0 reg 12) */
    nop
    nop
    nop
    sw      $t7, MSI_ROW_LATCH0_STATUS($t0)
    andi    $v0, $t7, MSI_STATUS_IE_BIT
    beqz    $v0, 1f
    nop
    msi_obs MSI_OBS_LATCH0_IE_SET
1:
    .word   0x40026800            /* mfc0 $v0,Cause   (CP0 reg 13) */
    nop
    nop
    nop
    andi    $v0, $v0, MSI_CAUSE_IP_MASK
    bnez    $v0, 2f
    nop
    ori     $a1, $t7, MSI_STATUS_IE_BIT
    sw      $a1, MSI_ROW_OP2_WRITTEN($t0)
    msi_op_and_sample \o, 0x40856000 /* mtc0 $a1,Status */, \
        MSI_SLOT_OP2_IMMEDIATE, MSI_SLOT_BIT_OP2_IMMEDIATE, \
        MSI_SLOT_OP2_SETTLED, MSI_SLOT_BIT_OP2_SETTLED, \
        MSI_STAGE_OP2_DONE, MSI_STAGE_OP2_SAMPLED
    sw      $t7, MSI_ROW_OP3_WRITTEN($t0)
    msi_op_and_sample \o, 0x408F6000 /* mtc0 $t7,Status */, \
        MSI_SLOT_OP3_IMMEDIATE, MSI_SLOT_BIT_OP3_IMMEDIATE, \
        MSI_SLOT_OP3_SETTLED, MSI_SLOT_BIT_OP3_SETTLED, \
        MSI_STAGE_OP3_DONE, MSI_STAGE_OP3_SAMPLED
    b       3f
    nop
2:
    ori     $at, $zero, MSI_FATAL_PENDING_IP_AT_SET
    sw      $at, MSI_ROW_FATAL_STAGE($t0)
    msi_obs MSI_OBS_PENDING_IP_AT_SET
3:
    sw      $t5, MSI_ROW_OP4_WRITTEN($t0)
    msi_op_and_sample \o, 0x700D0026 /* mtic $t5,$0 */, \
        MSI_SLOT_OP4_IMMEDIATE, MSI_SLOT_BIT_OP4_IMMEDIATE, \
        MSI_SLOT_OP4_SETTLED, MSI_SLOT_BIT_OP4_SETTLED, \
        (MSI_STAGE_OP4_DONE | MSI_STAGE_RESTORED), MSI_STAGE_OP4_SAMPLED
    b       .Lfinal
    nop
    .endm

    .globl psprecomp_mtic_status_ie_leaf_start
    .globl psprecomp_mtic_status_ie_leaf_end
    .globl psprecomp_mtic_status_ie_leaf
    .type psprecomp_mtic_status_ie_leaf, @function
psprecomp_mtic_status_ie_leaf_start:
psprecomp_mtic_status_ie_leaf:
    or      $t9, $ra, $zero
    or      $t0, $a0, $zero
    or      $t8, $zero, $zero
    sw      $t8, MSI_ROW_STAGE_FLAGS($t0)
    sw      $zero, MSI_ROW_OBSERVATION_FLAGS($t0)
    sw      $zero, MSI_ROW_FATAL_STAGE($t0)
    sw      $zero, MSI_ROW_SAMPLE_VALID_MASK($t0)
    sw      $zero, MSI_ROW_LATCH0_STATUS($t0)
    sw      $zero, MSI_ROW_OP1_WRITTEN($t0)
    sw      $zero, MSI_ROW_OP2_WRITTEN($t0)
    sw      $zero, MSI_ROW_OP3_WRITTEN($t0)
    sw      $zero, MSI_ROW_OP4_WRITTEN($t0)
    sw      $zero, MSI_ROW_RESTORED_LATCH($t0)
    sw      $zero, MSI_ROW_RESTORED_STATUS($t0)
    sw      $zero, MSI_ROW_RESTORED_CAUSE($t0)

    /* ---- entry state: latch, Status, Cause, Config.  Nothing is written
     * before the preconditions below are checked. */
    .word   0x700D0024            /* mfic $t5,$0 */
    nop
    nop
    nop
    sw      $t5, MSI_ROW_ENTRY_LATCH($t0)
    .word   0x400E6000            /* mfc0 $t6,Status  (CP0 reg 12) */
    nop
    nop
    nop
    sw      $t6, MSI_ROW_ENTRY_STATUS($t0)
    .word   0x40026800            /* mfc0 $v0,Cause   (CP0 reg 13) */
    nop
    nop
    nop
    sw      $v0, MSI_ROW_ENTRY_CAUSE($t0)
    .word   0x40038000            /* mfc0 $v1,Config  (CP0 reg 16) */
    nop
    nop
    nop
    sw      $v1, MSI_ROW_ENTRY_CONFIG($t0)

    andi    $at, $t6, MSI_STATUS_IE_BIT
    beqz    $at, .Lno_entry_ie
    nop
    msi_obs MSI_OBS_ENTRY_IE_SET
.Lno_entry_ie:
    andi    $at, $v0, MSI_CAUSE_IP_MASK
    beqz    $at, .Lno_entry_ip
    nop
    msi_obs MSI_OBS_ENTRY_CAUSE_IP_NONZERO
.Lno_entry_ip:
    andi    $at, $t6, MSI_STATUS_EXL_ERL_MASK
    beqz    $at, .Lno_entry_exl
    nop
    msi_obs MSI_OBS_ENTRY_EXL_OR_ERL
.Lno_entry_exl:

    /* ---- preconditions: entry latch as expected, no EXL/ERL. */
    lw      $at, MSI_ROW_EXPECTED_ENTRY_LATCH($t0)
    nop
    bne     $t5, $at, .Lfatal_entry_latch
    nop
    andi    $at, $t6, MSI_STATUS_EXL_ERL_MASK
    bnez    $at, .Lfatal_entry_exl_erl
    nop
    msi_flag MSI_STAGE_PRECONDITIONS_OK

    /* ---- dispatch on row kind.  Each path is straight-line code. */
    lw      $v0, MSI_ROW_ROW_KIND($t0)
    nop
    ori     $at, $zero, MSI_ROW_KIND_MTIC_STATUS_FIRST
    beq     $v0, $at, .Lpath_mtic_s
    nop
    ori     $at, $zero, MSI_ROW_KIND_MTIC_MFIC_FIRST
    beq     $v0, $at, .Lpath_mtic_m
    nop
    ori     $at, $zero, MSI_ROW_KIND_MTC0_CLEAR_STATUS_FIRST
    beq     $v0, $at, .Lpath_clear_s
    nop
    ori     $at, $zero, MSI_ROW_KIND_MTC0_CLEAR_MFIC_FIRST
    beq     $v0, $at, .Lpath_clear_m
    nop
    ori     $at, $zero, MSI_ROW_KIND_MTC0_SET_STATUS_FIRST
    beq     $v0, $at, .Lpath_set_s
    nop
    ori     $at, $zero, MSI_ROW_KIND_MTC0_SET_MFIC_FIRST
    beq     $v0, $at, .Lpath_set_m
    nop
    ori     $at, $zero, MSI_FATAL_ROW_KIND
    sw      $at, MSI_ROW_FATAL_STAGE($t0)
    b       .Lfinal
    nop

.Lpath_mtic_s:
    msi_path_mtic s
.Lpath_mtic_m:
    msi_path_mtic m
.Lpath_clear_s:
    msi_path_mtc0_clear s
.Lpath_clear_m:
    msi_path_mtc0_clear m
.Lpath_set_s:
    msi_path_mtc0_set s
.Lpath_set_m:
    msi_path_mtc0_set m

.Lfatal_entry_latch:
    ori     $at, $zero, MSI_FATAL_ENTRY_LATCH
    sw      $at, MSI_ROW_FATAL_STAGE($t0)
    b       .Lfinal
    nop

.Lfatal_entry_exl_erl:
    ori     $at, $zero, MSI_FATAL_ENTRY_EXL_ERL
    sw      $at, MSI_ROW_FATAL_STAGE($t0)
    b       .Lfinal
    nop

    /* ---- the single exit block; every path arrives here after its own
     * restore operation (or, on the pre-write fatal paths, having written
     * nothing).  The restored latch, Status and Cause are recorded for the
     * host-side restore check. */
.Lfinal:
    .word   0x70020024            /* mfic $v0,$0 */
    nop
    nop
    nop
    sw      $v0, MSI_ROW_RESTORED_LATCH($t0)
    .word   0x40026000            /* mfc0 $v0,Status  (CP0 reg 12) */
    nop
    nop
    nop
    sw      $v0, MSI_ROW_RESTORED_STATUS($t0)
    .word   0x40026800            /* mfc0 $v0,Cause   (CP0 reg 13) */
    nop
    nop
    nop
    sw      $v0, MSI_ROW_RESTORED_CAUSE($t0)
    msi_flag MSI_STAGE_RESTORED_SAMPLED
    jr      $t9
    nop
psprecomp_mtic_status_ie_leaf_end:
    .size psprecomp_mtic_status_ie_leaf, .-psprecomp_mtic_status_ie_leaf
