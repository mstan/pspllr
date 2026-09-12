    .set noreorder
    .set noat
    .text

    .equ REC_COMPLETED_ROWS, 220
    .equ REC_FATAL_STAGE, 224
    .equ REC_COMPLETED_PHASE, 228
    .equ REC_ENTRY_IRQ, 232
    .equ REC_ENTRY_STATUS, 236
    .equ REC_ENTRY_CAUSE, 240
    .equ REC_ENTRY_COMPARE, 244
    .equ REC_ENTRY_COUNT0, 248
    .equ REC_ENTRY_COUNT1, 252
    .equ REC_PREFLIGHT_COUNT_DELTA, 256
    .equ REC_PRE_MUTATION_COUNT, 260
    .equ REC_ORIG_DELTA_PRE, 264
    .equ REC_TEMP_COMPARE, 268
    .equ REC_POLL_ITERATIONS, 272
    .equ REC_POLL_ELAPSED_COUNT, 276
    .equ REC_FIRST_PENDING_COUNT, 280
    .equ REC_FIRST_PENDING_CAUSE, 284
    .equ REC_LAST_POLL_COUNT, 288
    .equ REC_LAST_POLL_CAUSE, 292
    .equ REC_POST_STATUS_RESTORE_STATUS, 296
    .equ REC_POST_STATUS_RESTORE_CAUSE, 300
    .equ REC_POST_STATUS_RESTORE_COUNT, 304
    .equ REC_POST_COMPARE_RESTORE_STATUS, 308
    .equ REC_POST_COMPARE_RESTORE_CAUSE, 312
    .equ REC_POST_COMPARE_RESTORE_COUNT, 316
    .equ REC_POST_COMPARE_RESTORE_COMPARE, 320
    .equ REC_POST_COMPARE_RESTORE_DELTA, 324
    .equ REC_FINAL_IRQ, 328
    .equ REC_FINAL_STATUS, 332
    .equ REC_FINAL_CAUSE, 336
    .equ REC_FINAL_COUNT, 340
    .equ REC_FINAL_COMPARE, 344
    .equ REC_ROWS, 536

    .equ ROW_SIZE, 64
    .equ ROW_FORM_ID, 0
    .equ ROW_RESERVED0, 4
    .equ ROW_INPUT_STATUS, 8
    .equ ROW_INPUT_CAUSE, 12
    .equ ROW_INPUT_COUNT, 16
    .equ ROW_INPUT_IRQ, 20
    .equ ROW_REQUESTED_STATUS, 24
    .equ ROW_OBSERVED_STATUS_0, 28
    .equ ROW_OBSERVED_CAUSE_0, 32
    .equ ROW_OBSERVED_COUNT_0, 36
    .equ ROW_OBSERVED_STATUS_LATER, 40
    .equ ROW_OBSERVED_CAUSE_LATER, 44
    .equ ROW_OBSERVED_COUNT_LATER, 48
    .equ ROW_OBSERVED_IRQ_AFTER, 52
    .equ ROW_FATAL_STAGE, 56
    .equ ROW_RESERVED1, 60

    .equ FATAL_ENTRY_IP_PENDING, 10
    .equ FATAL_ENTRY_IRQ_INVALID, 11
    .equ FATAL_COUNT_SAMPLE_DELTA, 12
    .equ FATAL_REBOOT_MASK_NOT_NOOP, 13
    .equ FATAL_ORIGINAL_COMPARE_NOT_FUTURE, 14
    .equ FATAL_ORIGINAL_COMPARE_TOO_CLOSE, 15
    .equ FATAL_OTHER_IP_PENDING, 18
    .equ FATAL_POLL_TIMEOUT, 20
    .equ FATAL_POLL_ITERATION_CAP, 21
    .equ FATAL_ROW_REBOOT_NOT_NOOP, 23
    .equ FATAL_COMPARE_RESTORE_IP7_STILL_SET, 30
    .equ FATAL_ORIGINAL_COMPARE_LATE_AFTER_RESTORE, 31

    .macro four_nops
    nop
    nop
    nop
    nop
    .endm

    .macro snapshot_row_prefix row_reg, form_value
    addiu   $t0, $zero, \form_value
    sw      $t0, ROW_FORM_ID(\row_reg)
    sw      $zero, ROW_RESERVED0(\row_reg)
    sw      $zero, ROW_RESERVED1(\row_reg)
    sw      $zero, ROW_FATAL_STAGE(\row_reg)
    mfc0    $t0, $12
    sw      $t0, ROW_INPUT_STATUS(\row_reg)
    mfc0    $t1, $13
    sw      $t1, ROW_INPUT_CAUSE(\row_reg)
    mfc0    $t2, $9
    sw      $t2, ROW_INPUT_COUNT(\row_reg)
    mfic    $t3, $0
    sw      $t3, ROW_INPUT_IRQ(\row_reg)
    .endm

    .macro observe_after_status_write row_reg, request_reg
    mfc0    $t4, $12
    sw      $t4, ROW_OBSERVED_STATUS_0(\row_reg)
    sw      \request_reg, ROW_REQUESTED_STATUS(\row_reg)
    mfc0    $t5, $13
    sw      $t5, ROW_OBSERVED_CAUSE_0(\row_reg)
    mfc0    $t6, $9
    sw      $t6, ROW_OBSERVED_COUNT_0(\row_reg)
    four_nops
    mfc0    $t4, $12
    sw      $t4, ROW_OBSERVED_STATUS_LATER(\row_reg)
    mfc0    $t5, $13
    sw      $t5, ROW_OBSERVED_CAUSE_LATER(\row_reg)
    mfc0    $t6, $9
    sw      $t6, ROW_OBSERVED_COUNT_LATER(\row_reg)
    mfic    $t7, $0
    sw      $t7, ROW_OBSERVED_IRQ_AFTER(\row_reg)
    .endm

    .globl cp0_status_pending_timer_probe_leaf
    .type cp0_status_pending_timer_probe_leaf, @function
cp0_status_pending_timer_probe_leaf:
    addiu   $sp, $sp, -40
    sw      $s0, 0($sp)
    sw      $s1, 4($sp)
    sw      $s2, 8($sp)
    sw      $s3, 12($sp)
    sw      $s4, 16($sp)
    sw      $s5, 20($sp)
    sw      $s6, 24($sp)
    sw      $s7, 28($sp)
    sw      $fp, 32($sp)
    addu    $fp, $a0, $zero

    mfic    $s0, $0
    mtic    $zero, $0
    mfc0    $s1, $12
    mfc0    $s2, $13
    mfc0    $s3, $11
    mfc0    $s4, $9
    mfc0    $s5, $9
    sw      $s0, REC_ENTRY_IRQ($fp)
    sw      $s1, REC_ENTRY_STATUS($fp)
    sw      $s2, REC_ENTRY_CAUSE($fp)
    sw      $s3, REC_ENTRY_COMPARE($fp)
    sw      $s4, REC_ENTRY_COUNT0($fp)
    sw      $s5, REC_ENTRY_COUNT1($fp)
    subu    $t0, $s5, $s4
    sw      $t0, REC_PREFLIGHT_COUNT_DELTA($fp)

    andi    $t1, $s2, 0xFF00
    bne     $t1, $zero, preflight_ip_pending
    nop
    addiu   $t1, $zero, 1
    sltu    $t2, $t1, $s0
    bne     $t2, $zero, preflight_irq_invalid
    nop
    lui     $t1, 0x0001
    sltu    $t2, $t1, $t0
    bne     $t2, $zero, preflight_count_delta
    nop
    lui     $t1, 0xFFBF
    ori     $t1, $t1, 0xFFF9
    and     $t2, $s1, $t1
    bne     $t2, $s1, preflight_reboot_mask
    nop

    mfc0    $s6, $9
    sw      $s6, REC_PRE_MUTATION_COUNT($fp)
    subu    $t0, $s3, $s6
    sw      $t0, REC_ORIG_DELTA_PRE($fp)
    srl     $t1, $t0, 31
    bne     $t1, $zero, preflight_original_not_future
    nop
    lui     $t1, 0x0040
    sltu    $t2, $t0, $t1
    bne     $t2, $zero, preflight_original_too_close
    nop

    lui     $t1, 0x0002
    addu    $s7, $s6, $t1
    sw      $s7, REC_TEMP_COMPARE($fp)
    mtc0    $s7, $11
    addiu   $t0, $zero, 1
    sw      $t0, REC_COMPLETED_PHASE($fp)
    addu    $t0, $zero, $zero

poll_loop:
    mfc0    $t1, $13
    mfc0    $t2, $9
    sw      $t0, REC_POLL_ITERATIONS($fp)
    sw      $t1, REC_LAST_POLL_CAUSE($fp)
    sw      $t2, REC_LAST_POLL_COUNT($fp)
    subu    $t3, $t2, $s6
    sw      $t3, REC_POLL_ELAPSED_COUNT($fp)
    andi    $t4, $t1, 0x7F00
    bne     $t4, $zero, fatal_other_ip_pending
    nop
    andi    $t4, $t1, 0x8000
    bne     $t4, $zero, timer_pending_observed
    nop
    lui     $t4, 0x0004
    sltu    $t5, $t4, $t3
    bne     $t5, $zero, fatal_poll_timeout
    nop
    addiu   $t0, $t0, 1
    lui     $t4, 0x0001
    sltu    $t5, $t0, $t4
    bne     $t5, $zero, poll_loop
    nop
    beq     $zero, $zero, fatal_poll_iteration_cap
    nop

timer_pending_observed:
    sw      $t2, REC_FIRST_PENDING_COUNT($fp)
    sw      $t1, REC_FIRST_PENDING_CAUSE($fp)
    addiu   $t4, $zero, 20
    sw      $t4, REC_COMPLETED_PHASE($fp)

    addiu   $t8, $fp, REC_ROWS
    snapshot_row_prefix $t8, 1
    lui     $t1, 0xFFBF
    ori     $t1, $t1, 0xFFF9
    and     $a0, $t0, $t1
    bne     $a0, $t0, fatal_row_reboot_not_noop
    nop
    .word   0x40846000          /* mtc0 a0,Status: current dependency no-op only */
    observe_after_status_write $t8, $a0

    addiu   $t8, $fp, REC_ROWS + ROW_SIZE
    snapshot_row_prefix $t8, 2
    .word   0x40086000          /* mfc0 t0,Status */
    .word   0x7C087A04          /* ins t0,zero,8,8 */
    ori     $a3, $t0, 0x0400
    .word   0x40876000          /* mtc0 a3,Status */
    observe_after_status_write $t8, $a3

    addiu   $t8, $fp, REC_ROWS + (ROW_SIZE * 2)
    snapshot_row_prefix $t8, 3
    ori     $s0, $zero, 0x8000
    .word   0x400F6000          /* mfc0 t7,Status */
    .word   0x01F07025          /* or t6,t7,s0 */
    .word   0x408E6000          /* mtc0 t6,Status */
    observe_after_status_write $t8, $t6

    addiu   $t4, $zero, 3
    sw      $t4, REC_COMPLETED_ROWS($fp)
    addu    $t7, $zero, $zero
    beq     $zero, $zero, restore_after_mutation
    nop

preflight_ip_pending:
    addiu   $t7, $zero, FATAL_ENTRY_IP_PENDING
    beq     $zero, $zero, preflight_restore_latch
    nop
preflight_irq_invalid:
    addiu   $t7, $zero, FATAL_ENTRY_IRQ_INVALID
    beq     $zero, $zero, preflight_restore_latch
    nop
preflight_count_delta:
    addiu   $t7, $zero, FATAL_COUNT_SAMPLE_DELTA
    beq     $zero, $zero, preflight_restore_latch
    nop
preflight_reboot_mask:
    addiu   $t7, $zero, FATAL_REBOOT_MASK_NOT_NOOP
    beq     $zero, $zero, preflight_restore_latch
    nop
preflight_original_not_future:
    addiu   $t7, $zero, FATAL_ORIGINAL_COMPARE_NOT_FUTURE
    beq     $zero, $zero, preflight_restore_latch
    nop
preflight_original_too_close:
    addiu   $t7, $zero, FATAL_ORIGINAL_COMPARE_TOO_CLOSE
    beq     $zero, $zero, preflight_restore_latch
    nop

preflight_restore_latch:
    sw      $t7, REC_FATAL_STAGE($fp)
    addiu   $t0, $zero, 10
    sw      $t0, REC_COMPLETED_PHASE($fp)
    lw      $t0, REC_ENTRY_IRQ($fp)
    mtic    $t0, $0
    mfic    $t1, $0
    sw      $t1, REC_FINAL_IRQ($fp)
    mfc0    $t2, $12
    sw      $t2, REC_FINAL_STATUS($fp)
    mfc0    $t3, $13
    sw      $t3, REC_FINAL_CAUSE($fp)
    mfc0    $t4, $9
    sw      $t4, REC_FINAL_COUNT($fp)
    mfc0    $t5, $11
    sw      $t5, REC_FINAL_COMPARE($fp)
    beq     $zero, $zero, leaf_return
    nop

fatal_other_ip_pending:
    addiu   $t7, $zero, FATAL_OTHER_IP_PENDING
    beq     $zero, $zero, restore_after_mutation
    nop
fatal_poll_timeout:
    addiu   $t7, $zero, FATAL_POLL_TIMEOUT
    beq     $zero, $zero, restore_after_mutation
    nop
fatal_poll_iteration_cap:
    addiu   $t7, $zero, FATAL_POLL_ITERATION_CAP
    beq     $zero, $zero, restore_after_mutation
    nop
fatal_row_reboot_not_noop:
    addiu   $t7, $zero, FATAL_ROW_REBOOT_NOT_NOOP
    sw      $t7, ROW_FATAL_STAGE($t8)
    beq     $zero, $zero, restore_after_mutation
    nop

restore_after_mutation:
    sw      $t7, REC_FATAL_STAGE($fp)
    addiu   $t0, $zero, 100
    sw      $t0, REC_COMPLETED_PHASE($fp)
    mtc0    $s1, $12
    four_nops
    mfc0    $t0, $12
    sw      $t0, REC_POST_STATUS_RESTORE_STATUS($fp)
    mfc0    $t1, $13
    sw      $t1, REC_POST_STATUS_RESTORE_CAUSE($fp)
    mfc0    $t2, $9
    sw      $t2, REC_POST_STATUS_RESTORE_COUNT($fp)

    mtc0    $s3, $11
    four_nops
    mfc0    $t0, $12
    sw      $t0, REC_POST_COMPARE_RESTORE_STATUS($fp)
    mfc0    $t1, $13
    sw      $t1, REC_POST_COMPARE_RESTORE_CAUSE($fp)
    mfc0    $t2, $9
    sw      $t2, REC_POST_COMPARE_RESTORE_COUNT($fp)
    mfc0    $t3, $11
    sw      $t3, REC_POST_COMPARE_RESTORE_COMPARE($fp)
    subu    $t4, $s3, $t2
    sw      $t4, REC_POST_COMPARE_RESTORE_DELTA($fp)
    bne     $t7, $zero, restore_latch_after_mutation
    nop
    andi    $t5, $t1, 0x8000
    beq     $t5, $zero, check_original_future_after_restore
    nop
    addiu   $t7, $zero, FATAL_COMPARE_RESTORE_IP7_STILL_SET
    sw      $t7, REC_FATAL_STAGE($fp)
    beq     $zero, $zero, restore_latch_after_mutation
    nop
check_original_future_after_restore:
    srl     $t5, $t4, 31
    bne     $t5, $zero, fatal_late_after_restore
    nop
    bne     $t4, $zero, restore_latch_after_mutation
    nop
fatal_late_after_restore:
    addiu   $t7, $zero, FATAL_ORIGINAL_COMPARE_LATE_AFTER_RESTORE
    sw      $t7, REC_FATAL_STAGE($fp)

restore_latch_after_mutation:
    lw      $t0, REC_ENTRY_IRQ($fp)
    mtic    $t0, $0
    mfic    $t1, $0
    sw      $t1, REC_FINAL_IRQ($fp)
    mfc0    $t2, $12
    sw      $t2, REC_FINAL_STATUS($fp)
    mfc0    $t3, $13
    sw      $t3, REC_FINAL_CAUSE($fp)
    mfc0    $t4, $9
    sw      $t4, REC_FINAL_COUNT($fp)
    mfc0    $t5, $11
    sw      $t5, REC_FINAL_COMPARE($fp)

leaf_return:
    lw      $s0, 0($sp)
    lw      $s1, 4($sp)
    lw      $s2, 8($sp)
    lw      $s3, 12($sp)
    lw      $s4, 16($sp)
    lw      $s5, 20($sp)
    lw      $s6, 24($sp)
    lw      $s7, 28($sp)
    lw      $fp, 32($sp)
    addiu   $sp, $sp, 40
    jr      $ra
    nop
    .size cp0_status_pending_timer_probe_leaf, .-cp0_status_pending_timer_probe_leaf
