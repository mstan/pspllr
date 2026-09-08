    .set noreorder
    .set noat
    .text

    .equ REC_COMPLETED_ROWS, 216
    .equ REC_ENTRY_IRQ, 224
    .equ REC_ENTRY_STATUS, 228
    .equ REC_ENTRY_CAUSE, 232
    .equ REC_FINAL_IRQ, 236
    .equ REC_FINAL_STATUS, 240
    .equ REC_FINAL_CAUSE, 244
    .equ REC_ROWS, 248

    .equ ROW_DELAY, 0
    .equ ROW_REPEAT, 4
    .equ ROW_ORDINAL, 8
    .equ ROW_ENTRY_STATUS, 12
    .equ ROW_ENTRY_CAUSE, 16
    .equ ROW_ENTRY_IRQ, 20
    .equ ROW_STATUS_BEFORE_PREPARE, 24
    .equ ROW_CAUSE_BEFORE_PREPARE, 28
    .equ ROW_IRQ_BEFORE_PREPARE, 32
    .equ ROW_PREPARE_REQUESTED, 36
    .equ ROW_PREPARE_OBSERVED_STATUS, 40
    .equ ROW_PREPARE_OBSERVED_CAUSE, 44
    .equ ROW_STATUS_BEFORE_INIT, 48
    .equ ROW_CAUSE_BEFORE_INIT, 52
    .equ ROW_IRQ_BEFORE_INIT, 56
    .equ ROW_INIT_REQUESTED, 60
    .equ ROW_INIT_OBSERVED_STATUS, 64
    .equ ROW_INIT_OBSERVED_CAUSE, 68
    .equ ROW_STATUS_BEFORE_ENABLE, 72
    .equ ROW_CAUSE_BEFORE_ENABLE, 76
    .equ ROW_IRQ_BEFORE_ENABLE, 80
    .equ ROW_ENABLE_REQUESTED, 84
    .equ ROW_ENABLE_OBSERVED_STATUS, 88
    .equ ROW_ENABLE_OBSERVED_CAUSE, 92
    .equ ROW_RESTORED_STATUS, 96
    .equ ROW_RESTORED_CAUSE, 100
    .equ ROW_IRQ_AFTER_RESTORE, 104
    .equ ROW_FATAL_STAGE, 108

    .macro four_nops
    nop
    nop
    nop
    nop
    .endm

    .macro maybe_observe_delay delay_value
    .if \delay_value == 4
    four_nops
    .endif
    .endm

    .macro prepare_im_zero
    .word   0x40086000          /* mfc0 t0,Status */
    .word   0x7C087A04          /* ins t0,zero,8,8: clear Status IM byte */
    .word   0x40886000          /* mtc0 t0,Status */
    .endm

    .macro init_im_400_exact
    .word   0x40086000          /* mfc0 t0,Status */
    .word   0x7C087A04          /* ins t0,zero,8,8: clear Status IM byte */
    .word   0x35070400          /* ori a3,t0,0x0400 */
    .word   0x40876000          /* mtc0 a3,Status */
    .endm

    .macro enable_im_8000_exact
    addiu   $s0, $zero, 0x43   /* int 67 path input */
    xori    $t5, $s0, 0x43
    ori     $v1, $zero, 0x8000
    movn    $v1, $zero, $t5
    andi    $s0, $v1, 0xff00
    .word   0x400F6000          /* mfc0 t7,Status */
    or      $t6, $t7, $s0
    .word   0x408E6000          /* mtc0 t6,Status */
    .endm

    .macro restore_entry row_reg
    mtc0    $s2, $12
    four_nops
    mfc0    $t4, $12
    sw      $t4, ROW_RESTORED_STATUS(\row_reg)
    mfc0    $t5, $13
    sw      $t5, ROW_RESTORED_CAUSE(\row_reg)
    mfic    $t6, $0
    sw      $t6, ROW_IRQ_AFTER_RESTORE(\row_reg)
    .endm

    .macro run_row row_offset, delay_value, repeat_value, ordinal_value
    addiu   $t3, $a0, REC_ROWS + \row_offset
    addiu   $t4, $zero, \delay_value
    sw      $t4, ROW_DELAY($t3)
    addiu   $t4, $zero, \repeat_value
    sw      $t4, ROW_REPEAT($t3)
    addiu   $t4, $zero, \ordinal_value
    sw      $t4, ROW_ORDINAL($t3)
    sw      $s2, ROW_ENTRY_STATUS($t3)
    sw      $s3, ROW_ENTRY_CAUSE($t3)
    sw      $s1, ROW_ENTRY_IRQ($t3)
    sw      $zero, ROW_FATAL_STAGE($t3)

    mfc0    $t4, $12
    sw      $t4, ROW_STATUS_BEFORE_PREPARE($t3)
    mfc0    $t5, $13
    sw      $t5, ROW_CAUSE_BEFORE_PREPARE($t3)
    mfic    $t6, $0
    sw      $t6, ROW_IRQ_BEFORE_PREPARE($t3)
    prepare_im_zero
    maybe_observe_delay \delay_value
    mfc0    $t4, $12
    sw      $t4, ROW_PREPARE_OBSERVED_STATUS($t3)
    sw      $t0, ROW_PREPARE_REQUESTED($t3)
    mfc0    $t5, $13
    sw      $t5, ROW_PREPARE_OBSERVED_CAUSE($t3)

    mfc0    $t4, $12
    sw      $t4, ROW_STATUS_BEFORE_INIT($t3)
    mfc0    $t5, $13
    sw      $t5, ROW_CAUSE_BEFORE_INIT($t3)
    mfic    $t6, $0
    sw      $t6, ROW_IRQ_BEFORE_INIT($t3)
    init_im_400_exact
    maybe_observe_delay \delay_value
    mfc0    $t4, $12
    sw      $t4, ROW_INIT_OBSERVED_STATUS($t3)
    sw      $a3, ROW_INIT_REQUESTED($t3)
    mfc0    $t5, $13
    sw      $t5, ROW_INIT_OBSERVED_CAUSE($t3)

    mfc0    $t4, $12
    sw      $t4, ROW_STATUS_BEFORE_ENABLE($t3)
    mfc0    $t5, $13
    sw      $t5, ROW_CAUSE_BEFORE_ENABLE($t3)
    mfic    $t6, $0
    sw      $t6, ROW_IRQ_BEFORE_ENABLE($t3)
    enable_im_8000_exact
    maybe_observe_delay \delay_value
    mfc0    $t4, $12
    sw      $t4, ROW_ENABLE_OBSERVED_STATUS($t3)
    sw      $t6, ROW_ENABLE_REQUESTED($t3)
    mfc0    $t5, $13
    sw      $t5, ROW_ENABLE_OBSERVED_CAUSE($t3)

    restore_entry $t3
    .endm

    .globl cp0_status_im_probe_leaf
    .type cp0_status_im_probe_leaf, @function
cp0_status_im_probe_leaf:
    addiu   $sp, $sp, -16
    sw      $s0, 0($sp)
    sw      $s1, 4($sp)
    sw      $s2, 8($sp)
    sw      $s3, 12($sp)
    mfic    $s1, $0
    mtic    $zero, $0
    mfc0    $s2, $12
    mfc0    $s3, $13
    sw      $s1, REC_ENTRY_IRQ($a0)
    sw      $s2, REC_ENTRY_STATUS($a0)
    sw      $s3, REC_ENTRY_CAUSE($a0)

    run_row 0, 0, 0, 0
    run_row 112, 0, 1, 1
    run_row 224, 4, 0, 2
    run_row 336, 4, 1, 3

    mfc0    $t4, $12
    sw      $t4, REC_FINAL_STATUS($a0)
    mfc0    $t5, $13
    sw      $t5, REC_FINAL_CAUSE($a0)
    mtic    $s1, $0
    mfic    $t6, $0
    sw      $t6, REC_FINAL_IRQ($a0)
    addiu   $t4, $zero, 4
    sw      $t4, REC_COMPLETED_ROWS($a0)
    lw      $s0, 0($sp)
    lw      $s1, 4($sp)
    lw      $s2, 8($sp)
    lw      $s3, 12($sp)
    addiu   $sp, $sp, 16
    jr      $ra
    nop
    .size cp0_status_im_probe_leaf, .-cp0_status_im_probe_leaf
