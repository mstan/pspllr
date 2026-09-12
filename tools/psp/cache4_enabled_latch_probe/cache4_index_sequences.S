    .set noreorder
    .set noat
    .text

    .equ ROW_SELECTOR_MODE, 0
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
    .equ ROW_STATUS_BEFORE, 164
    .equ ROW_CAUSE_BEFORE, 168
    .equ ROW_LATCH_BEFORE, 172
    .equ ROW_STATUS_AFTER, 176
    .equ ROW_CAUSE_AFTER, 180
    .equ ROW_LATCH_AFTER, 184
    .equ ROW_A_UNCACHED, 32
    .equ ROW_B_UNCACHED, 40
    .equ ROW_C_UNCACHED, 48

    .macro observe_selector_window status_offset, cause_offset, latch_offset
    .word   0x400C6000        /* mfc0 $t4,Status */
    .rept   20
    nop
    .endr
    sw      $t4, \status_offset($t0)
    .word   0x400D6800        /* mfc0 $t5,Cause */
    .rept   20
    nop
    .endr
    sw      $t5, \cause_offset($t0)
    .word   0x70020024        /* mfic $v0,$0 */
    .rept   20
    nop
    .endr
    sw      $v0, \latch_offset($t0)
    .endm

    .globl psprecomp_cache4_index_trial_start
    .globl psprecomp_cache4_index_trial_end
    .globl psprecomp_cache4_index_trial
    .type psprecomp_cache4_index_trial, @function
psprecomp_cache4_index_trial_start:
psprecomp_cache4_index_trial:
    or      $t9, $ra, $zero
    or      $t0, $a0, $zero
    or      $t1, $a1, $zero
    or      $t2, $a2, $zero
    or      $t8, $a3, $zero

    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, ROW_ENTRY_INTERRUPT($t0)
    /* Preserve the entry latch; the CACHE4 window intentionally executes enabled. */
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
    bnez    $t3, .Lfill_b_first
    nop
    or      $v0, $zero, $zero
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_WARM_FIRST_RESULT($t0)
    or      $v0, $zero, $zero
    jalr    $ra, $t2
    nop
    b       .Lfill_done
    sw      $v0, ROW_WARM_SECOND_RESULT($t0)
.Lfill_b_first:
    or      $v0, $zero, $zero
    jalr    $ra, $t2
    nop
    sw      $v0, ROW_WARM_FIRST_RESULT($t0)
    or      $v0, $zero, $zero
    jalr    $ra, $t1
    nop
    sw      $v0, ROW_WARM_SECOND_RESULT($t0)
.Lfill_done:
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
    beqz    $t3, .Lno_touch
    nop
    or      $v0, $zero, $zero
    jalr    $ra, $t1
    nop
    b       .Ltouch_done
    sw      $v0, ROW_TOUCH_RESULT($t0)
.Lno_touch:
    sw      $zero, ROW_TOUCH_RESULT($t0)
.Ltouch_done:
    lw      $t4, ROW_PRECONDITION_FLAGS($t0)
    ori     $t4, $t4, 0x006f
    lw      $t3, ROW_TOUCH_KIND($t0)
    beqz    $t3, .Lflags_done
    nop
    ori     $t4, $t4, 0x0010
.Lflags_done:
    sw      $t4, ROW_PRECONDITION_FLAGS($t0)

    .word   0x4080E000        /* mtc0 $zero,TagLo */
    .word   0x4080E800        /* mtc0 $zero,TagHi */
    lw      $t4, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t4, $t4, 0x0004
    sw      $t4, ROW_RUNTIME_GUARD_FLAGS($t0)

    observe_selector_window ROW_STATUS_BEFORE, ROW_CAUSE_BEFORE, ROW_LATCH_BEFORE
    lw      $t4, ROW_EXECUTED_OPERAND($t0)
    lw      $t3, ROW_SELECTOR_MODE($t0)
    bnez    $t3, .Ldouble4
    nop
    .word   0xBD840000        /* cache 0x04,0($t4) */
    lw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t5, $t5, 0x0001
    b       .Lcache_done
    sw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
.Ldouble4:
    .word   0xBD840000        /* cache 0x04,0($t4) */
    .word   0xBD840000        /* cache 0x04,0($t4) */
    lw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t5, $t5, 0x0002
    sw      $t5, ROW_RUNTIME_GUARD_FLAGS($t0)
.Lcache_done:
    observe_selector_window ROW_STATUS_AFTER, ROW_CAUSE_AFTER, ROW_LATCH_AFTER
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
psprecomp_cache4_index_trial_end:
    .size psprecomp_cache4_index_trial, .-psprecomp_cache4_index_trial
