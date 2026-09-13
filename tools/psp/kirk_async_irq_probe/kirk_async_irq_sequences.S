/*
 * KIRK asynchronous-IRQ probe leaf.
 *
 * One function, called as psprecomp_kirk_async_irq_leaf(row_uncached_pointer).
 * The argument is the K1 (uncached) alias of one KirkAsyncIrqRow.  The leaf:
 *   - uses no stack, makes no call, executes no LL/SC, executes no CACHE
 *     instruction and writes no CP0 register,
 *   - touches exactly three MMIO blocks, each through one pinned base register
 *     materialized by one lui: KIRK at 0xBDE00000 ($t1), INTC bank 0 at
 *     0xBC300000 ($t2) and SYSCON at 0xBC100000 ($t7),
 *   - stores ONLY to 0xBDE0000C / 0x10 / 0x20 / 0x24 / 0x28 / 0x2C / 0x30 and
 *     to 0xBC100050 (the bus-clock mask, twice: enable then exact restore),
 *   - loads ONLY from 0xBDE00014 / 0xBDE0001C / 0xBC300000 / 0xBC300004 /
 *     0xBC100050, so no INTC register is ever written,
 *   - runs the whole register sequence with the CPU interrupt latch suspended
 *     (mtic $zero,$0, with MFIC read back and required to be 0),
 *   - routes every exit path through the single restore block, which restores
 *     the latch that was sampled at entry.
 *
 * Register assignment (all caller-saved; no callee-saved register is touched,
 * so no stack frame is required):
 *   $t0  row pointer (K1); base of every row load and store   [pinned]
 *   $t1  KIRK block base 0xBDE00000                           [pinned]
 *   $t2  INTC bank-0 base 0xBC300000                          [pinned]
 *   $t7  SYSCON base 0xBC100000 (bus-clock mask at +0x50)     [pinned]
 *   $t5  interrupt latch sampled at entry                     [pinned]
 *   $t9  saved $ra                                            [pinned]
 *   $t8  accumulated stage flags
 *   $t3  poll iteration counter
 *   $t4  poll exit reason
 *   $t6  Config sampled at entry
 *   $a3  CP0 Count captured immediately after the start write (poll base)
 *   $at $v0 $v1 $a0 $a1 $a2  scratch
 *
 * Every CP0 and MFIC/MTIC instruction is emitted as an explicit .word with the
 * mnemonic in a comment so that the encoding does not depend on the assembler
 * version.  The static inspector checks the exact linked words.
 */

#include "kirk_async_irq_layout.h"

    .set noreorder
    .set noat
    .text
    .align 2

/* Accumulate one stage bit and publish it immediately so that a leaf that
 * never returns still leaves an inspectable partial row. */
    .macro kai_flag bit
    .if (\bit) > 0xFFFF
    lui     $at, ((\bit) >> 16)
    or      $t8, $t8, $at
    .else
    ori     $t8, $t8, \bit
    .endif
    sw      $t8, KAI_ROW_STAGE_FLAGS($t0)
    .endm

/* Informational observation bit; read-modify-write through the K1 row. */
    .macro kai_obs bit
    lw      $at, KAI_ROW_OBSERVATION_FLAGS($t0)
    nop
    ori     $at, $at, \bit
    sw      $at, KAI_ROW_OBSERVATION_FLAGS($t0)
    .endm

/* One lossless eight-word sample: KIRK status and result, INTC bank-0 raw and
 * masked pending, CP0 Cause, Status, the interrupt latch, and CP0 Count.  The
 * slot's validity bit is set last so a partially written slot is never
 * reported as taken.  Clobbers $v0 and $at only. */
    .macro kai_sample slot, bit
    lw      $v0, KAI_KIRK_OFF_STATUS($t1)
    nop
    sw      $v0, (KAI_ROW_SAMPLES + (\slot) * KAI_SAMPLE_SIZE + KAI_SAMPLE_STATUS_1C)($t0)
    lw      $v0, KAI_KIRK_OFF_RESULT($t1)
    nop
    sw      $v0, (KAI_ROW_SAMPLES + (\slot) * KAI_SAMPLE_SIZE + KAI_SAMPLE_RESULT_14)($t0)
    lw      $v0, KAI_INTC_OFF_RAW_PENDING($t2)
    nop
    sw      $v0, (KAI_ROW_SAMPLES + (\slot) * KAI_SAMPLE_SIZE + KAI_SAMPLE_INTC_RAW)($t0)
    lw      $v0, KAI_INTC_OFF_MASKED_PENDING($t2)
    nop
    sw      $v0, (KAI_ROW_SAMPLES + (\slot) * KAI_SAMPLE_SIZE + KAI_SAMPLE_INTC_MASKED)($t0)
    .word   0x40026800            /* mfc0 $v0,Cause   (CP0 reg 13) */
    nop
    nop
    nop
    sw      $v0, (KAI_ROW_SAMPLES + (\slot) * KAI_SAMPLE_SIZE + KAI_SAMPLE_CAUSE)($t0)
    .word   0x40026000            /* mfc0 $v0,Status  (CP0 reg 12) */
    nop
    nop
    nop
    sw      $v0, (KAI_ROW_SAMPLES + (\slot) * KAI_SAMPLE_SIZE + KAI_SAMPLE_CP0_STATUS)($t0)
    .word   0x70020024            /* mfic $v0,$0 */
    nop
    nop
    nop
    sw      $v0, (KAI_ROW_SAMPLES + (\slot) * KAI_SAMPLE_SIZE + KAI_SAMPLE_MFIC)($t0)
    .word   0x40024800            /* mfc0 $v0,Count   (CP0 reg 9) */
    nop
    nop
    nop
    sw      $v0, (KAI_ROW_SAMPLES + (\slot) * KAI_SAMPLE_SIZE + KAI_SAMPLE_COUNT)($t0)
    lw      $at, KAI_ROW_SAMPLE_VALID_MASK($t0)
    nop
    ori     $at, $at, \bit
    sw      $at, KAI_ROW_SAMPLE_VALID_MASK($t0)
    .endm

/* Set \dst to the KIRK IRQ bit of \src without materializing any MMIO-range
 * constant. */
    .macro kai_irq_bit dst, src
    lui     $at, (KAI_KIRK_IRQ_BIT >> 16)
    and     \dst, \src, $at
    .endm

/* Set \dst to the bits of the KIRK status word \src that are NOT permitted in
 * a quiescent device.  Hardware reads 0xBDE0001C as 0x00000001 at an idle
 * PSPLink prompt (see KAI_STATUS_IDLE_MASK), so a test against zero is wrong
 * in both directions: 0 is the firmware's own "busy" value.  The mask word is
 * pinned by the static inspector, so it cannot be widened silently. */
    .macro kai_status_unsafe dst, src
    addiu   $at, $zero, (-1 - KAI_STATUS_IDLE_MASK)
    and     \dst, \src, $at
    .endm

    .globl psprecomp_kirk_async_irq_leaf_start
    .globl psprecomp_kirk_async_irq_leaf_end
    .globl psprecomp_kirk_async_irq_leaf
    .type psprecomp_kirk_async_irq_leaf, @function
psprecomp_kirk_async_irq_leaf_start:
psprecomp_kirk_async_irq_leaf:
    or      $t9, $ra, $zero
    or      $t0, $a0, $zero
    lui     $t1, KAI_KIRK_BASE_HI
    lui     $t2, KAI_INTC_BASE_HI
    lui     $t7, KAI_SYSREG_BASE_HI
    or      $t8, $zero, $zero
    sw      $t8, KAI_ROW_STAGE_FLAGS($t0)
    sw      $zero, KAI_ROW_OBSERVATION_FLAGS($t0)
    sw      $zero, KAI_ROW_FATAL_STAGE($t0)
    sw      $zero, KAI_ROW_SAMPLE_VALID_MASK($t0)
    sw      $zero, KAI_ROW_POLL_EXIT_REASON($t0)
    sw      $zero, KAI_ROW_POLL_ITERATIONS($t0)
    sw      $zero, KAI_ROW_COUNT_DELTA($t0)
    sw      $zero, KAI_ROW_ACK_FIXED_WRITTEN($t0)
    sw      $zero, KAI_ROW_ACK_STATUS_WRITTEN($t0)
    sw      $zero, KAI_ROW_ACK_STATUS_VALUE($t0)
    sw      $zero, KAI_ROW_END_ASYNC_WRITTEN($t0)
    sw      $zero, KAI_ROW_RECOVERY_ACK_USED($t0)
    sw      $zero, KAI_ROW_RECOVERY_ACK_VALUE($t0)
    sw      $zero, KAI_ROW_BUSCLOCK_BEFORE($t0)
    sw      $zero, KAI_ROW_BUSCLOCK_ENABLED_READ($t0)
    sw      $zero, KAI_ROW_BUSCLOCK_RESTORED_READ($t0)

    /* ---- step 1: sample the latch, suspend it, sample Config. */
    .word   0x70020024            /* mfic $v0,$0 */
    nop
    nop
    nop
    or      $t5, $v0, $zero
    sw      $t5, KAI_ROW_ENTRY_LATCH($t0)
    kai_flag KAI_STAGE_ENTRY_SAMPLED
    .word   0x70000026            /* mtic $zero,$0 */
    nop
    nop
    nop
    .word   0x70030024            /* mfic $v1,$0 */
    nop
    nop
    nop
    sw      $v1, KAI_ROW_DISABLED_LATCH($t0)
    kai_flag KAI_STAGE_LATCH_SUSPENDED
    .word   0x40028000            /* mfc0 $v0,Config  (CP0 reg 16) */
    nop
    nop
    nop
    sw      $v0, KAI_ROW_CONFIG($t0)
    or      $t6, $v0, $zero

    addiu   $at, $zero, KAI_EXPECTED_ENTRY_LATCH
    bne     $t5, $at, .Lfatal_entry_latch
    nop
    bnez    $v1, .Lfatal_disabled_latch
    nop
    lw      $at, KAI_ROW_EXPECTED_CONFIG($t0)
    nop
    bne     $t6, $at, .Lfatal_config
    nop

    /* ---- step 2: enable the KIRK bus clock.
     *
     * KIRK's register block is inert without it: with the clock off, writes do
     * nothing and reads return latched values.  memlmd brackets every command
     * with exactly this read-modify-write under a suspended latch
     * (memlmd.c:1791-1799 called from :2345, :2358, :2371, :2384;
     * memlmd_02.c:872-887).  The read-modify-write is safe here for the same
     * reason it is safe there: interrupts are already suspended, so nothing
     * can interleave between the load and the store.
     *
     * KAI_STAGE_BUSCLOCK_ENABLED is set immediately after the store and before
     * the readback is checked, so that a failed readback still routes through
     * the restore block's clock restoration.  Every path above this point has
     * touched no device register at all. */
    lw      $v0, KAI_SYSREG_OFF_BUSCLOCK($t7)
    nop
    sw      $v0, KAI_ROW_BUSCLOCK_BEFORE($t0)
    ori     $v0, $v0, KAI_BUSCLOCK_KIRK_BIT
    sw      $v0, KAI_SYSREG_OFF_BUSCLOCK($t7)
    sync
    kai_flag KAI_STAGE_BUSCLOCK_ENABLED
    lw      $v0, KAI_SYSREG_OFF_BUSCLOCK($t7)
    nop
    sw      $v0, KAI_ROW_BUSCLOCK_ENABLED_READ($t0)
    andi    $v1, $v0, KAI_BUSCLOCK_KIRK_BIT
    beqz    $v1, .Lfatal_busclock_enable
    nop

    /* ---- step 3: preconditions that must hold BEFORE any KIRK write, and
     * that are only meaningful now that the clock is running.
     * KIRK must be quiescent - no status bit outside KAI_STATUS_IDLE_MASK -
     * and IRQ 24 must not already be pending.  The raw status is recorded
     * unmasked.  Both are reads; neither branch below has performed a single
     * store to the KIRK block. */
    lw      $v0, KAI_KIRK_OFF_STATUS($t1)
    nop
    sw      $v0, KAI_ROW_PRECHECK_STATUS_1C($t0)
    lw      $v1, KAI_INTC_OFF_RAW_PENDING($t2)
    nop
    sw      $v1, KAI_ROW_PRECHECK_INTC_RAW($t0)
    lw      $a1, KAI_INTC_OFF_MASKED_PENDING($t2)
    nop
    sw      $a1, KAI_ROW_PRECHECK_INTC_MASKED($t0)
    kai_status_unsafe $a3, $v0
    bnez    $a3, .Lfatal_precheck_status
    nop
    kai_irq_bit $a2, $v1
    bnez    $a2, .Lfatal_precheck_pending
    nop
    kai_flag KAI_STAGE_PRECONDITIONS_OK
    kai_sample KAI_SLOT_PRE, KAI_SLOT_BIT_PRE

    /* ---- step 3: command and physical source/destination addresses.
     * memlmd masks both addresses with 0x1FFFFFFF before writing them
     * (memlmd_02.c:1023-1024, :1084-1085; memlmd.c loc_000018BC), so KIRK is
     * programmed with physical addresses.  The C module supplies them already
     * masked; the leaf never dereferences either value. */
    lw      $v0, KAI_ROW_COMMAND($t0)
    nop
    sw      $v0, KAI_KIRK_OFF_COMMAND($t1)
    sync
    kai_flag KAI_STAGE_COMMAND_WRITTEN
    lw      $v0, KAI_ROW_SOURCE_PHYS($t0)
    nop
    sw      $v0, KAI_KIRK_OFF_SOURCE($t1)
    lw      $v0, KAI_ROW_DEST_PHYS($t0)
    nop
    sw      $v0, KAI_KIRK_OFF_DEST($t1)
    sync
    kai_flag KAI_STAGE_ADDRESSES_WRITTEN

    /* ---- step 4: optional arm pattern (KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN). */
    lw      $v0, KAI_ROW_ARM_ENABLE($t0)
    nop
    beqz    $v0, .Lno_arm
    nop
    lw      $v0, KAI_ROW_ARM_VALUE($t0)
    nop
    sw      $v0, KAI_KIRK_OFF_INIT_ASYNC($t1)
    sync
    kai_flag KAI_STAGE_ARM_WRITTEN
    kai_obs KAI_OBS_ARM_WRITTEN
.Lno_arm:

    /* ---- step 5: start phase 1, fenced by two CP0 Count reads. */
    .word   0x40024800            /* mfc0 $v0,Count */
    nop
    nop
    nop
    sw      $v0, KAI_ROW_COUNT_BEFORE_START($t0)
    ori     $v1, $zero, KAI_KIRK_PHASE_START
    sw      $v1, KAI_KIRK_OFF_PHASE($t1)
    sync
    .word   0x40074800            /* mfc0 $a3,Count */
    nop
    nop
    nop
    sw      $a3, KAI_ROW_COUNT_AFTER_START($t0)
    kai_flag KAI_STAGE_STARTED
    kai_sample KAI_SLOT_STARTED, KAI_SLOT_BIT_STARTED

    /* ---- step 6: bounded poll of KIRK_GET_PROCESSING_STATUS_PATTERN.
     * Bounded twice: by a CP0 Count budget (the real bound, computed with
     * unsigned arithmetic so a Count wrap is harmless) and by a loop budget
     * (a backstop in case Count is not advancing). */
    lw      $a1, KAI_ROW_POLL_LOOP_BUDGET($t0)
    lw      $a2, KAI_ROW_POLL_COUNT_BUDGET($t0)
    or      $t3, $zero, $zero
    ori     $t4, $zero, KAI_POLL_EXIT_NONE
.Lpoll:
    lw      $v0, KAI_KIRK_OFF_STATUS($t1)
    nop
    beqz    $v0, .Lpoll_not_done
    nop
    ori     $t4, $zero, KAI_POLL_EXIT_STATUS
    b       .Lpoll_exit
    nop
.Lpoll_not_done:
    .word   0x40034800            /* mfc0 $v1,Count */
    nop
    nop
    nop
    subu    $v1, $v1, $a3
    sltu    $at, $v1, $a2
    bnez    $at, .Lpoll_within_count
    nop
    ori     $t4, $zero, KAI_POLL_EXIT_COUNT
    b       .Lpoll_exit
    nop
.Lpoll_within_count:
    addiu   $t3, $t3, 1
    sltu    $at, $t3, $a1
    bnez    $at, .Lpoll
    nop
    ori     $t4, $zero, KAI_POLL_EXIT_LOOP
.Lpoll_exit:
    sw      $t3, KAI_ROW_POLL_ITERATIONS($t0)
    sw      $t4, KAI_ROW_POLL_EXIT_REASON($t0)
    .word   0x40024800            /* mfc0 $v0,Count */
    nop
    nop
    nop
    sw      $v0, KAI_ROW_COUNT_AT_POLL_EXIT($t0)
    subu    $v1, $v0, $a3
    sw      $v1, KAI_ROW_COUNT_DELTA($t0)
    lw      $v0, KAI_KIRK_OFF_STATUS($t1)
    nop
    sw      $v0, KAI_ROW_STATUS_AT_POLL_EXIT($t0)
    lw      $v0, KAI_KIRK_OFF_RESULT($t1)
    nop
    sw      $v0, KAI_ROW_RESULT_AT_POLL_EXIT($t0)
    kai_flag KAI_STAGE_POLL_DONE
    kai_sample KAI_SLOT_COMPLETE, KAI_SLOT_BIT_COMPLETE
    kai_flag KAI_STAGE_COMPLETE_SAMPLED

    /* Pending-bit observations taken from the completion sample itself, so
     * the flag and the raw word can never disagree. */
    lw      $v0, (KAI_ROW_SAMPLES + KAI_SLOT_COMPLETE * KAI_SAMPLE_SIZE + KAI_SAMPLE_INTC_RAW)($t0)
    nop
    kai_irq_bit $v1, $v0
    beqz    $v1, .Lno_raw_at_complete
    nop
    kai_obs KAI_OBS_PENDING_RAW_AT_COMPLETE
.Lno_raw_at_complete:
    lw      $v0, (KAI_ROW_SAMPLES + KAI_SLOT_COMPLETE * KAI_SAMPLE_SIZE + KAI_SAMPLE_INTC_MASKED)($t0)
    nop
    kai_irq_bit $v1, $v0
    beqz    $v1, .Lno_msk_at_complete
    nop
    kai_obs KAI_OBS_PENDING_MSK_AT_COMPLETE
.Lno_msk_at_complete:

    /* A poll that did not end on a nonzero status is fatal for the row, but
     * the acknowledge and recovery steps below still run so that KIRK is not
     * left holding a status when the latch is restored. */
    ori     $at, $zero, KAI_POLL_EXIT_STATUS
    beq     $t4, $at, .Lpoll_ok
    nop
    ori     $at, $zero, KAI_FATAL_POLL_TIMEOUT
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    ori     $at, $zero, KAI_POLL_EXIT_LOOP
    bne     $t4, $at, .Lpoll_budget_count
    nop
    kai_obs KAI_OBS_POLL_BUDGET_LOOP
    b       .Lpoll_ok
    nop
.Lpoll_budget_count:
    kai_obs KAI_OBS_POLL_BUDGET_COUNT
.Lpoll_ok:

    /* ---- step 7: optional acknowledge with a fixed mask (non-matching or
     * superset), KIRK_SET_END_PROCESSING_PATTERN. */
    lw      $v0, KAI_ROW_ACK_FIXED_ENABLE($t0)
    nop
    beqz    $v0, .Lno_ack_fixed
    nop
    lw      $v0, KAI_ROW_ACK_FIXED_VALUE($t0)
    nop
    sw      $v0, KAI_KIRK_OFF_END_PROCESSING($t1)
    sync
    ori     $at, $zero, 1
    sw      $at, KAI_ROW_ACK_FIXED_WRITTEN($t0)
    kai_flag KAI_STAGE_ACK_FIXED
    kai_obs KAI_OBS_ACK_FIXED_WRITTEN
    kai_sample KAI_SLOT_ACK_FIXED, KAI_SLOT_BIT_ACK_FIXED
.Lno_ack_fixed:

    /* ---- step 8: optional write-back-what-you-read acknowledge, exactly the
     * idiom in memlmd_02.c:861 and memlmd.c loc_00001930. */
    lw      $v0, KAI_ROW_ACK_STATUS_ENABLE($t0)
    nop
    beqz    $v0, .Lno_ack_status
    nop
    lw      $v0, KAI_KIRK_OFF_STATUS($t1)
    nop
    sw      $v0, KAI_ROW_ACK_STATUS_VALUE($t0)
    sw      $v0, KAI_KIRK_OFF_END_PROCESSING($t1)
    sync
    ori     $at, $zero, 1
    sw      $at, KAI_ROW_ACK_STATUS_WRITTEN($t0)
    kai_flag KAI_STAGE_ACK_STATUS
    kai_obs KAI_OBS_ACK_STATUS_WRITTEN
    kai_sample KAI_SLOT_ACK_STATUS, KAI_SLOT_BIT_ACK_STATUS
.Lno_ack_status:

    /* ---- step 9: optional end-async pattern
     * (KIRK_SET_END_ASYNC_PROCESSING_PATTERN, memlmd_02.c:1097). */
    lw      $v0, KAI_ROW_END_ASYNC_ENABLE($t0)
    nop
    beqz    $v0, .Lno_end_async
    nop
    lw      $v0, KAI_ROW_END_ASYNC_VALUE($t0)
    nop
    sw      $v0, KAI_KIRK_OFF_END_ASYNC($t1)
    sync
    ori     $at, $zero, 1
    sw      $at, KAI_ROW_END_ASYNC_WRITTEN($t0)
    kai_flag KAI_STAGE_END_ASYNC
    kai_obs KAI_OBS_END_ASYNC_WRITTEN
    kai_sample KAI_SLOT_END_ASYNC, KAI_SLOT_BIT_END_ASYNC
.Lno_end_async:

    /* ---- step 10: recovery acknowledge.  The row's designed acknowledge may
     * deliberately be a non-matching mask; this step guarantees the row never
     * leaves KIRK holding an unacknowledged status pattern, and it is recorded
     * separately so it can never be mistaken for the designed acknowledge.
     * It triggers on a status bit outside KAI_STATUS_IDLE_MASK, not on any
     * nonzero status: the quiescent device reads 0x01, so triggering on
     * nonzero would fire an extra acknowledge on every single row. */
    lw      $v0, KAI_KIRK_OFF_STATUS($t1)
    nop
    kai_status_unsafe $v1, $v0
    beqz    $v1, .Lno_recovery
    nop
    sw      $v0, KAI_ROW_RECOVERY_ACK_VALUE($t0)
    sw      $v0, KAI_KIRK_OFF_END_PROCESSING($t1)
    sync
    ori     $at, $zero, 1
    sw      $at, KAI_ROW_RECOVERY_ACK_USED($t0)
    kai_flag KAI_STAGE_RECOVERY_ACK
    kai_obs KAI_OBS_RECOVERY_ACK_USED
    kai_sample KAI_SLOT_RECOVERY, KAI_SLOT_BIT_RECOVERY
.Lno_recovery:

    /* ---- step 11: final state, evaluated before the latch is restored. */
    kai_sample KAI_SLOT_FINAL, KAI_SLOT_BIT_FINAL
    kai_flag KAI_STAGE_FINAL_SAMPLED
    lw      $v0, KAI_KIRK_OFF_STATUS($t1)
    nop
    sw      $v0, KAI_ROW_FINAL_STATUS_1C($t0)
    lw      $v1, KAI_INTC_OFF_RAW_PENDING($t2)
    nop
    sw      $v1, KAI_ROW_FINAL_INTC_RAW($t0)
    lw      $a1, KAI_INTC_OFF_MASKED_PENDING($t2)
    nop
    sw      $a1, KAI_ROW_FINAL_INTC_MASKED($t0)
    kai_irq_bit $a2, $v1
    beqz    $a2, .Lno_raw_at_final
    nop
    kai_obs KAI_OBS_PENDING_RAW_AT_FINAL
.Lno_raw_at_final:
    /* Strict observation, kept because it is the interesting one: did the
     * status read back as exactly zero?  This is recorded, never required. */
    bnez    $v0, .Lskip_idle_flag
    nop
    bnez    $a2, .Lskip_idle_flag
    nop
    kai_flag KAI_STAGE_IDLE_VERIFIED
.Lskip_idle_flag:
    /* Safety gate: no status bit outside KAI_STATUS_IDLE_MASK, and the
     * interrupt line clear.  This is what decides the fatal stage and, through
     * it, whether the module will permit unload. */
    kai_status_unsafe $v1, $v0
    bnez    $v1, .Lnot_idle
    nop
    bnez    $a2, .Lpending_left
    nop
    kai_flag KAI_STAGE_SAFE_STATE_VERIFIED
    b       .Lrestore
    nop

.Lnot_idle:
    lw      $at, KAI_ROW_FATAL_STAGE($t0)
    nop
    bnez    $at, .Lrestore
    nop
    ori     $at, $zero, KAI_FATAL_KIRK_NOT_IDLE
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lpending_left:
    lw      $at, KAI_ROW_FATAL_STAGE($t0)
    nop
    bnez    $at, .Lrestore
    nop
    ori     $at, $zero, KAI_FATAL_PENDING_LEFT_SET
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_entry_latch:
    ori     $at, $zero, KAI_FATAL_ENTRY_LATCH
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_disabled_latch:
    ori     $at, $zero, KAI_FATAL_DISABLED_LATCH
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_config:
    ori     $at, $zero, KAI_FATAL_CONFIG
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_precheck_status:
    ori     $at, $zero, KAI_FATAL_PRECHECK_STATUS
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_precheck_pending:
    ori     $at, $zero, KAI_FATAL_PRECHECK_PENDING
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_busclock_enable:
    ori     $at, $zero, KAI_FATAL_BUSCLOCK_ENABLE
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

    /* ---- step 12: the single restore block; every exit path arrives here.
     * If a KIRK status or an IRQ-24 pending bit survived the sequence, the
     * fatal stage above already records it; the latch is restored anyway, so
     * memlmd's handler takes its idle-operation else-branch
     * (memlmd_02.c:864-866) instead of the machine being left with interrupts
     * suspended by an unloadable module. */
.Lrestore:
    /* ---- step 13a: restore the bus-clock mask, still with the latch
     * suspended and after every KIRK observation above (reads with the clock
     * off are meaningless, so the safe-state check had to precede this).
     *
     * The exact value observed at entry is written back, not a clear of bit 7.
     * memlmd's own idiom is a clear, but this module must not assume the clock
     * was off when it arrived: if it was already on, it is left on.  Skipped
     * entirely when KAI_STAGE_BUSCLOCK_ENABLED is not set, which is exactly the
     * set of paths that never wrote the register. */
    lw      $at, KAI_ROW_STAGE_FLAGS($t0)
    nop
    lui     $v1, (KAI_STAGE_BUSCLOCK_ENABLED >> 16)
    and     $at, $at, $v1
    beqz    $at, .Lno_busclock_restore
    nop
    lw      $v0, KAI_ROW_BUSCLOCK_BEFORE($t0)
    nop
    sw      $v0, KAI_SYSREG_OFF_BUSCLOCK($t7)
    sync
    lw      $v1, KAI_SYSREG_OFF_BUSCLOCK($t7)
    nop
    sw      $v1, KAI_ROW_BUSCLOCK_RESTORED_READ($t0)
    bne     $v1, $v0, .Lbusclock_restore_failed
    nop
    kai_flag KAI_STAGE_BUSCLOCK_RESTORED
    b       .Lno_busclock_restore
    nop
.Lbusclock_restore_failed:
    lw      $at, KAI_ROW_FATAL_STAGE($t0)
    nop
    bnez    $at, .Lno_busclock_restore
    nop
    ori     $at, $zero, KAI_FATAL_BUSCLOCK_RESTORE
    sw      $at, KAI_ROW_FATAL_STAGE($t0)
.Lno_busclock_restore:

    /* ---- step 13b: restore the interrupt latch. */
    .word   0x700D0026            /* mtic $t5,$0 */
    nop
    nop
    nop
    .word   0x70020024            /* mfic $v0,$0 */
    nop
    nop
    nop
    sw      $v0, KAI_ROW_RESTORED_LATCH($t0)
    kai_flag KAI_STAGE_RESTORED
    kai_sample KAI_SLOT_RESTORED, KAI_SLOT_BIT_RESTORED
    kai_flag KAI_STAGE_RESTORED_SAMPLED
    jr      $t9
    nop
psprecomp_kirk_async_irq_leaf_end:
    .size psprecomp_kirk_async_irq_leaf, .-psprecomp_kirk_async_irq_leaf
