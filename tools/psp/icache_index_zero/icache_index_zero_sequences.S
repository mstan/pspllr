    .set noreorder
    .set noat
    .text

    .equ ROW_SELECTOR_MODE, 0
    .equ ROW_OPERAND_KIND, 4
    .equ ROW_FILL_ORDER, 8
    .equ ROW_TOUCH_KIND, 12
    .equ ROW_EXECUTED_OPERAND, 72
    .equ ROW_NEW_INSTRUCTION, 80
    .equ ROW_WARM_C_RESULT, 92
    .equ ROW_WARM_FIRST_RESULT, 96
    .equ ROW_WARM_SECOND_RESULT, 100
    .equ ROW_STALE_C_RESULT, 104
    .equ ROW_STALE_A_RESULT, 108
    .equ ROW_STALE_B_RESULT, 112
    .equ ROW_TOUCH_RESULT, 116
    .equ ROW_AFTER_C_RESULT, 120
    .equ ROW_AFTER_A_RESULT, 124
    .equ ROW_AFTER_B_RESULT, 128
    .equ ROW_ENTRY_INTERRUPT, 132
    .equ ROW_DISABLED_INTERRUPT, 136
    .equ ROW_RESTORED_INTERRUPT, 140
    .equ ROW_TAGLO_BEFORE, 144
    .equ ROW_TAGHI_BEFORE, 148
    .equ ROW_PRECONDITION_FLAGS, 152
    .equ ROW_RUNTIME_GUARD_FLAGS, 156
    .equ ROW_FATAL_STAGE, 160
    .equ ROW_A_UNCACHED, 32
    .equ ROW_B_UNCACHED, 40
    .equ ROW_C_UNCACHED, 48

    .globl psprecomp_icache_index_zero_trial_start
    .globl psprecomp_icache_index_zero_trial_end
    .globl psprecomp_icache_index_zero_trial
    .type psprecomp_icache_index_zero_trial, @function
psprecomp_icache_index_zero_trial_start:
psprecomp_icache_index_zero_trial:
    or      $t9, $ra, $zero
    or      $t0, $a0, $zero
    or      $t1, $a1, $zero
    or      $t2, $a2, $zero
    or      $t8, $a3, $zero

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
    or      $t1, $a1, $zero

    or      $v0, $zero, $zero
    jalr    $ra, $t8
    nop
    sw      $v0, ROW_WARM_C_RESULT($t0)

    lw      $t3, ROW_FILL_ORDER($t0)
    bnez    $t3, 1f
    nop
    or      $v0, $zero, $zero
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_WARM_FIRST_RESULT($t0)
    or      $v0, $zero, $zero
    jalr    $ra, $t2
    nop
    b       2f
    sw      $v0, ROW_WARM_SECOND_RESULT($t0)
1:
    or      $v0, $zero, $zero
    jalr    $ra, $t2
    nop
    sw      $v0, ROW_WARM_FIRST_RESULT($t0)
    or      $v0, $zero, $zero
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_WARM_SECOND_RESULT($t0)
2:
    lw      $t4, ROW_NEW_INSTRUCTION($t0)
    lw      $t5, ROW_A_UNCACHED($t0)
    sw      $t4, 0($t5)
    sw      $t4, 4($t5)
    sw      $t4, 8($t5)
    sw      $t4, 12($t5)
    sw      $t4, 16($t5)
    sw      $t4, 20($t5)
    sw      $t4, 24($t5)
    sw      $t4, 28($t5)
    sw      $t4, 32($t5)
    sw      $t4, 36($t5)
    sw      $t4, 40($t5)
    sw      $t4, 44($t5)
    sw      $t4, 48($t5)
    sw      $t4, 52($t5)
    sw      $t4, 56($t5)
    sw      $t4, 60($t5)
    lw      $t5, ROW_B_UNCACHED($t0)
    sw      $t4, 0($t5)
    sw      $t4, 4($t5)
    sw      $t4, 8($t5)
    sw      $t4, 12($t5)
    sw      $t4, 16($t5)
    sw      $t4, 20($t5)
    sw      $t4, 24($t5)
    sw      $t4, 28($t5)
    sw      $t4, 32($t5)
    sw      $t4, 36($t5)
    sw      $t4, 40($t5)
    sw      $t4, 44($t5)
    sw      $t4, 48($t5)
    sw      $t4, 52($t5)
    sw      $t4, 56($t5)
    sw      $t4, 60($t5)
    lw      $t5, ROW_C_UNCACHED($t0)
    sw      $t4, 0($t5)
    sw      $t4, 4($t5)
    sw      $t4, 8($t5)
    sw      $t4, 12($t5)
    sw      $t4, 16($t5)
    sw      $t4, 20($t5)
    sw      $t4, 24($t5)
    sw      $t4, 28($t5)
    sw      $t4, 32($t5)
    sw      $t4, 36($t5)
    sw      $t4, 40($t5)
    sw      $t4, 44($t5)
    sw      $t4, 48($t5)
    sw      $t4, 52($t5)
    sw      $t4, 56($t5)
    sw      $t4, 60($t5)
    sync

    or      $v0, $zero, $zero
    jalr    $ra, $t8
    nop
    sw      $v0, ROW_STALE_C_RESULT($t0)
    or      $v0, $zero, $zero
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_STALE_A_RESULT($t0)
    or      $v0, $zero, $zero
    jalr    $ra, $t2
    nop
    sw      $v0, ROW_STALE_B_RESULT($t0)

    lw      $t3, ROW_TOUCH_KIND($t0)
    beqz    $t3, 3f
    nop
    or      $v0, $zero, $zero
    jalr    $ra, $t1
    nop
    b       4f
    sw      $v0, ROW_TOUCH_RESULT($t0)
3:
    sw      $zero, ROW_TOUCH_RESULT($t0)
4:
    lw      $t4, ROW_PRECONDITION_FLAGS($t0)
    ori     $t4, $t4, 0x006f
    lw      $t3, ROW_TOUCH_KIND($t0)
    beqz    $t3, 5f
    nop
    ori     $t4, $t4, 0x0010
5:
    sw      $t4, ROW_PRECONDITION_FLAGS($t0)

    .word   0x4080E000        /* mtc0 $zero,TagLo */
    .word   0x4080E800        /* mtc0 $zero,TagHi */
    lw      $t4, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t4, $t4, 0x0004
    sw      $t4, ROW_RUNTIME_GUARD_FLAGS($t0)

    lw      $t4, ROW_EXECUTED_OPERAND($t0)
    lw      $t3, ROW_SELECTOR_MODE($t0)
    beqz    $t3, 6f
    addiu   $t5, $zero, 1
    beq     $t3, $t5, 7f
    nop
    .word   0xBD810000        /* cache 0x01,0($t4) */
    .word   0xBD830000        /* cache 0x03,0($t4) */
    lw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t5, $t5, 0x0003
    b       8f
    sw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
6:
    .word   0xBD810000        /* cache 0x01,0($t4) */
    lw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t5, $t5, 0x0001
    b       8f
    sw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
7:
    .word   0xBD830000        /* cache 0x03,0($t4) */
    lw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t5, $t5, 0x0002
    sw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
8:
    or      $v0, $zero, $zero
    jalr    $ra, $t8
    nop
    sw      $v0, ROW_AFTER_C_RESULT($t0)
    or      $v0, $zero, $zero
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_AFTER_A_RESULT($t0)
    or      $v0, $zero, $zero
    jalr    $ra, $t2
    nop
    sw      $v0, ROW_AFTER_B_RESULT($t0)

    lw      $t6, ROW_TAGLO_BEFORE($t0)
    lw      $t7, ROW_TAGHI_BEFORE($t0)
    .word   0x408EE000        /* mtc0 $t6,TagLo */
    .word   0x408FE800        /* mtc0 $t7,TagHi */
    lw      $v0, ROW_ENTRY_INTERRUPT($t0)
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, ROW_RESTORED_INTERRUPT($t0)
    lw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t5, $t5, 0x0008
    sw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
    jr      $t9
    nop
psprecomp_icache_index_zero_trial_end:
    .size psprecomp_icache_index_zero_trial, .-psprecomp_icache_index_zero_trial
