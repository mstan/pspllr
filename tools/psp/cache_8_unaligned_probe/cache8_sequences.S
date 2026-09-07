    .set noreorder
    .set noat
    .text

    .equ ROW_OPERAND_OFFSET, 0
    .equ ROW_TARGET_MODE, 4
    .equ ROW_FILL_ORDER, 8
    .equ ROW_TOUCH_KIND, 12
    .equ ROW_A_CACHED, 24
    .equ ROW_A_UNCACHED, 28
    .equ ROW_B_CACHED, 32
    .equ ROW_B_UNCACHED, 36
    .equ ROW_C_CACHED, 40
    .equ ROW_C_UNCACHED, 44
    .equ ROW_M_CACHED, 48
    .equ ROW_M_UNCACHED, 52
    .equ ROW_D_CACHED, 56
    .equ ROW_D_UNCACHED, 60
    .equ ROW_OPERAND_BASE, 80
    .equ ROW_ENTRY_INTERRUPT, 100
    .equ ROW_DISABLED_INTERRUPT, 104
    .equ ROW_RESTORED_INTERRUPT, 108
    .equ ROW_TAGLO_BEFORE, 112
    .equ ROW_TAGHI_BEFORE, 116
    .equ ROW_PRECONDITION_FLAGS, 120
    .equ ROW_RUNTIME_GUARD_FLAGS, 124
    .equ ROW_D_SEED, 132
    .equ ROW_D_DIRTY, 196
    .equ ROW_BEFORE_D, 260
    .equ ROW_CACHED_AFTER_D, 324
    .equ ROW_AFTER_D, 388
    .equ ROW_WARM_C_RESULT, 452
    .equ ROW_WARM_FIRST_RESULT, 456
    .equ ROW_WARM_SECOND_RESULT, 460
    .equ ROW_STALE_C_RESULT, 464
    .equ ROW_STALE_A_RESULT, 468
    .equ ROW_STALE_B_RESULT, 472
    .equ ROW_TOUCH_RESULT, 476
    .equ ROW_AFTER_C_RESULT, 480
    .equ ROW_AFTER_B_RESULT, 484
    .equ ROW_AFTER_A_RESULT, 488
    .equ ROW_AFTER_M_RESULT, 492

    .macro write_code_line pointer_offset, word_reg
    lw      $t5, \pointer_offset($t0)
    sw      \word_reg, 0($t5)
    sw      \word_reg, 4($t5)
    sw      \word_reg, 8($t5)
    sw      \word_reg, 12($t5)
    sw      \word_reg, 16($t5)
    sw      \word_reg, 20($t5)
    sw      \word_reg, 24($t5)
    sw      \word_reg, 28($t5)
    sw      \word_reg, 32($t5)
    sw      \word_reg, 36($t5)
    sw      \word_reg, 40($t5)
    sw      \word_reg, 44($t5)
    sw      \word_reg, 48($t5)
    sw      \word_reg, 52($t5)
    sw      \word_reg, 56($t5)
    sw      \word_reg, 60($t5)
    .endm

    .macro copy_row_to_mem row_offset, pointer_offset
    addiu   $t1, $t0, \row_offset
    lw      $t2, \pointer_offset($t0)
    addiu   $t3, $zero, 16
.Lcopy_row_to_mem_\@:
    lw      $t4, 0($t1)
    sw      $t4, 0($t2)
    addiu   $t1, $t1, 4
    addiu   $t2, $t2, 4
    addiu   $t3, $t3, -1
    bnez    $t3, .Lcopy_row_to_mem_\@
    nop
    .endm

    .macro copy_mem_to_row row_offset, pointer_offset
    lw      $t1, \pointer_offset($t0)
    addiu   $t2, $t0, \row_offset
    addiu   $t3, $zero, 16
.Lcopy_mem_to_row_\@:
    lw      $t4, 0($t1)
    sw      $t4, 0($t2)
    addiu   $t1, $t1, 4
    addiu   $t2, $t2, 4
    addiu   $t3, $t3, -1
    bnez    $t3, .Lcopy_mem_to_row_\@
    nop
    .endm

    .globl psprecomp_cache8_trial_start
    .globl psprecomp_cache8_trial_end
    .globl psprecomp_cache8_trial
    .type psprecomp_cache8_trial, @function
psprecomp_cache8_trial_start:
psprecomp_cache8_trial:
    or      $t9, $ra, $zero
    or      $t0, $a0, $zero

    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, ROW_ENTRY_INTERRUPT($t0)
    .word   0x70000026        /* mtic $zero,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, ROW_DISABLED_INTERRUPT($t0)
    .word   0x4008E000        /* mfc0 $t0,TagLo */
    .word   0x4009E800        /* mfc0 $t1,TagHi */
    sw      $t0, ROW_TAGLO_BEFORE($a0)
    sw      $t1, ROW_TAGHI_BEFORE($a0)
    or      $t0, $a0, $zero

    copy_row_to_mem ROW_D_SEED, ROW_D_UNCACHED
    copy_row_to_mem ROW_D_DIRTY, ROW_D_CACHED
    sync
    copy_mem_to_row ROW_BEFORE_D, ROW_D_UNCACHED
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0020
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    or      $v0, $zero, $zero
    lw      $t8, ROW_C_CACHED($t0)
    jalr    $ra, $t8
    nop
    sw      $v0, ROW_WARM_C_RESULT($t0)

    lw      $t3, ROW_FILL_ORDER($t0)
    bnez    $t3, .Lfill_b_first
    nop
    or      $v0, $zero, $zero
    lw      $t1, ROW_A_CACHED($t0)
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_WARM_FIRST_RESULT($t0)
    or      $v0, $zero, $zero
    lw      $t2, ROW_B_CACHED($t0)
    jalr    $ra, $t2
    nop
    b       .Lfill_done
    sw      $v0, ROW_WARM_SECOND_RESULT($t0)
.Lfill_b_first:
    or      $v0, $zero, $zero
    lw      $t2, ROW_B_CACHED($t0)
    jalr    $ra, $t2
    nop
    sw      $v0, ROW_WARM_FIRST_RESULT($t0)
    or      $v0, $zero, $zero
    lw      $t1, ROW_A_CACHED($t0)
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_WARM_SECOND_RESULT($t0)
.Lfill_done:
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0003
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    lui     $t4, 0x2442
    ori     $t4, $t4, 0x0002
    write_code_line ROW_A_UNCACHED, $t4
    write_code_line ROW_B_UNCACHED, $t4
    write_code_line ROW_C_UNCACHED, $t4
    sync
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0004
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    or      $v0, $zero, $zero
    lw      $t8, ROW_C_CACHED($t0)
    jalr    $ra, $t8
    nop
    sw      $v0, ROW_STALE_C_RESULT($t0)
    or      $v0, $zero, $zero
    lw      $t1, ROW_A_CACHED($t0)
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_STALE_A_RESULT($t0)
    or      $v0, $zero, $zero
    lw      $t2, ROW_B_CACHED($t0)
    jalr    $ra, $t2
    nop
    sw      $v0, ROW_STALE_B_RESULT($t0)
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0008
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    lw      $t3, ROW_TOUCH_KIND($t0)
    beqz    $t3, .Lno_touch
    nop
    or      $v0, $zero, $zero
    lw      $t1, ROW_A_CACHED($t0)
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_TOUCH_RESULT($t0)
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0010
    b       .Ltouch_done
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)
.Lno_touch:
    sw      $zero, ROW_TOUCH_RESULT($t0)
.Ltouch_done:
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0040
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    .word   0x4080E000        /* mtc0 $zero,TagLo */
    .word   0x4080E800        /* mtc0 $zero,TagHi */
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0008
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)

    lw      $a0, ROW_OPERAND_BASE($t0)
    .word   0xBC880000        /* cache 0x08,0($a0) */
    sync
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0001
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)

    or      $v0, $zero, $zero
    lw      $t8, ROW_C_CACHED($t0)
    jalr    $ra, $t8
    nop
    sw      $v0, ROW_AFTER_C_RESULT($t0)
    or      $v0, $zero, $zero
    lw      $t2, ROW_B_CACHED($t0)
    jalr    $ra, $t2
    nop
    sw      $v0, ROW_AFTER_B_RESULT($t0)
    or      $v0, $zero, $zero
    lw      $t1, ROW_A_CACHED($t0)
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_AFTER_A_RESULT($t0)

    copy_mem_to_row ROW_CACHED_AFTER_D, ROW_D_CACHED
    copy_mem_to_row ROW_AFTER_D, ROW_D_UNCACHED
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0002
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)

    lui     $t4, 0x2442
    ori     $t4, $t4, 0x0003
    write_code_line ROW_M_UNCACHED, $t4
    sync
    or      $v0, $zero, $zero
    lw      $t7, ROW_M_CACHED($t0)
    jalr    $ra, $t7
    nop
    sw      $v0, ROW_AFTER_M_RESULT($t0)
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0004
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)

    lw      $t6, ROW_TAGLO_BEFORE($t0)
    lw      $t7, ROW_TAGHI_BEFORE($t0)
    .word   0x408EE000        /* mtc0 $t6,TagLo */
    .word   0x408FE800        /* mtc0 $t7,TagHi */
    lw      $v0, ROW_ENTRY_INTERRUPT($t0)
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, ROW_RESTORED_INTERRUPT($t0)
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0010
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    jr      $t9
    nop
psprecomp_cache8_trial_end:
    .size psprecomp_cache8_trial, .-psprecomp_cache8_trial
