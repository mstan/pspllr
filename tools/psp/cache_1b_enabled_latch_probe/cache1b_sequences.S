    .set noreorder
    .set noat
    .text

    .equ ROW_TARGET_STATE, 0
    .equ ROW_A_CACHED, 16
    .equ ROW_A_UNCACHED, 20
    .equ ROW_B_CACHED, 24
    .equ ROW_B_UNCACHED, 28
    .equ ROW_C_CACHED, 32
    .equ ROW_C_UNCACHED, 36
    .equ ROW_OPERAND, 40
    .equ ROW_ENTRY_INTERRUPT, 56
    .equ ROW_SETUP_INTERRUPT, 60
    .equ ROW_EXIT_INTERRUPT, 64
    .equ ROW_TAGLO_BEFORE, 68
    .equ ROW_TAGHI_BEFORE, 72
    .equ ROW_PRECONDITION_FLAGS, 76
    .equ ROW_RUNTIME_GUARD_FLAGS, 80
    .equ ROW_FATAL_STAGE, 84
    .equ ROW_SEED_A, 88
    .equ ROW_SEED_B, 152
    .equ ROW_SEED_C, 216
    .equ ROW_DIRTY_A, 280
    .equ ROW_DIRTY_B, 344
    .equ ROW_DIRTY_C, 408
    .equ ROW_POISON_A, 472
    .equ ROW_BEFORE_A, 536
    .equ ROW_BEFORE_B, 600
    .equ ROW_BEFORE_C, 664
    .equ ROW_AFTER_FIRST_A, 728
    .equ ROW_AFTER_FIRST_B, 792
    .equ ROW_AFTER_FIRST_C, 856
    .equ ROW_CACHED_AFTER_POISON_A, 920
    .equ ROW_AFTER_CACHED_READ_A, 984
    .equ ROW_AFTER_SECOND_A, 1048
    .equ ROW_AFTER_SECOND_B, 1112
    .equ ROW_AFTER_SECOND_C, 1176
    .equ ROW_CACHED_FINAL_B, 1240
    .equ ROW_CACHED_FINAL_C, 1304
    .equ ROW_FIRST_STATUS_BEFORE, 1368
    .equ ROW_FIRST_CAUSE_BEFORE, 1372
    .equ ROW_FIRST_INTERRUPT_BEFORE, 1376
    .equ ROW_FIRST_STATUS_AFTER, 1380
    .equ ROW_FIRST_CAUSE_AFTER, 1384
    .equ ROW_FIRST_INTERRUPT_AFTER, 1388
    .equ ROW_SECOND_STATUS_BEFORE, 1392
    .equ ROW_SECOND_CAUSE_BEFORE, 1396
    .equ ROW_SECOND_INTERRUPT_BEFORE, 1400
    .equ ROW_SECOND_STATUS_AFTER, 1404
    .equ ROW_SECOND_CAUSE_AFTER, 1408
    .equ ROW_SECOND_INTERRUPT_AFTER, 1412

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

    .macro cached_read_to_row row_offset, pointer_offset
    lw      $t1, \pointer_offset($t0)
    addiu   $t2, $t0, \row_offset
    addiu   $t3, $zero, 16
.Lcached_read_to_row_\@:
    lw      $t4, 0($t1)
    sw      $t4, 0($t2)
    addiu   $t1, $t1, 4
    addiu   $t2, $t2, 4
    addiu   $t3, $t3, -1
    bnez    $t3, .Lcached_read_to_row_\@
    nop
    .endm

    .macro observe_cache_window status_offset, cause_offset, interrupt_offset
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
    sw      $v0, \interrupt_offset($t0)
    .endm

    .globl psprecomp_cache1b_trial_start
    .globl psprecomp_cache1b_trial_end
    .globl psprecomp_cache1b_trial
    .type psprecomp_cache1b_trial, @function
psprecomp_cache1b_trial_start:
psprecomp_cache1b_trial:
    or      $t9, $ra, $zero
    or      $t0, $a0, $zero

    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, ROW_ENTRY_INTERRUPT($t0)
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, ROW_SETUP_INTERRUPT($t0)
    .word   0x4008E000        /* mfc0 $t0,TagLo */
    .word   0x4009E800        /* mfc0 $t1,TagHi */
    sw      $t0, ROW_TAGLO_BEFORE($a0)
    sw      $t1, ROW_TAGHI_BEFORE($a0)
    or      $t0, $a0, $zero
    .word   0x4080E000        /* mtc0 $zero,TagLo before selector-14 setup */
    .word   0x4080E800        /* mtc0 $zero,TagHi before selector-14 setup */

    lw      $t4, ROW_A_CACHED($t0)
    .word   0xBD940000        /* cache 0x14,0($t4) */
    .word   0xBD940000        /* cache 0x14,0($t4) */
    lw      $t4, ROW_C_CACHED($t0)
    .word   0xBD940000        /* cache 0x14,0($t4) */
    .word   0xBD940000        /* cache 0x14,0($t4) */
    sync

    copy_row_to_mem ROW_SEED_A, ROW_A_UNCACHED
    copy_row_to_mem ROW_SEED_B, ROW_B_UNCACHED
    copy_row_to_mem ROW_SEED_C, ROW_C_UNCACHED
    sync

    lw      $t5, ROW_TARGET_STATE($t0)
    beqz    $t5, .Ltarget_dirty
    nop
    addiu   $t6, $zero, 1
    beq     $t5, $t6, .Ltarget_clean
    nop
    b       .Ltarget_ready
    nop
.Ltarget_dirty:
    copy_row_to_mem ROW_DIRTY_A, ROW_A_CACHED
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0001
    b       .Ltarget_ready
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)
.Ltarget_clean:
    cached_read_to_row ROW_CACHED_AFTER_POISON_A, ROW_A_CACHED
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0002
    b       .Ltarget_ready
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)
.Ltarget_ready:
    lw      $t5, ROW_TARGET_STATE($t0)
    addiu   $t6, $zero, 2
    bne     $t5, $t6, .Lnot_miss
    nop
    lw      $t7, ROW_PRECONDITION_FLAGS($t0)
    ori     $t7, $t7, 0x0004
    sw      $t7, ROW_PRECONDITION_FLAGS($t0)
.Lnot_miss:
    copy_row_to_mem ROW_DIRTY_B, ROW_B_CACHED
    copy_row_to_mem ROW_DIRTY_C, ROW_C_CACHED
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0018
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)
    sync

    copy_mem_to_row ROW_BEFORE_A, ROW_A_UNCACHED
    copy_mem_to_row ROW_BEFORE_B, ROW_B_UNCACHED
    copy_mem_to_row ROW_BEFORE_C, ROW_C_UNCACHED
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, 0x0020
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    .word   0x4080E000        /* mtc0 $zero,TagLo */
    .word   0x4080E800        /* mtc0 $zero,TagHi */
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0008
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)

    lw      $a0, ROW_OPERAND($t0)
    addiu   $a0, $a0, 64
    observe_cache_window ROW_FIRST_STATUS_BEFORE, ROW_FIRST_CAUSE_BEFORE, ROW_FIRST_INTERRUPT_BEFORE
    .word   0xBC9BFFC0        /* cache 0x1B,-64($a0) */
    observe_cache_window ROW_FIRST_STATUS_AFTER, ROW_FIRST_CAUSE_AFTER, ROW_FIRST_INTERRUPT_AFTER
    sync
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0001
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)

    copy_mem_to_row ROW_AFTER_FIRST_A, ROW_A_UNCACHED
    copy_mem_to_row ROW_AFTER_FIRST_B, ROW_B_UNCACHED
    copy_mem_to_row ROW_AFTER_FIRST_C, ROW_C_UNCACHED

    copy_row_to_mem ROW_POISON_A, ROW_A_UNCACHED
    sync
    cached_read_to_row ROW_CACHED_AFTER_POISON_A, ROW_A_CACHED
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0002
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    copy_mem_to_row ROW_AFTER_CACHED_READ_A, ROW_A_UNCACHED

    lw      $a0, ROW_OPERAND($t0)
    addiu   $a0, $a0, 64
    observe_cache_window ROW_SECOND_STATUS_BEFORE, ROW_SECOND_CAUSE_BEFORE, ROW_SECOND_INTERRUPT_BEFORE
    .word   0xBC9BFFC0        /* cache 0x1B,-64($a0) */
    observe_cache_window ROW_SECOND_STATUS_AFTER, ROW_SECOND_CAUSE_AFTER, ROW_SECOND_INTERRUPT_AFTER
    sync
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0004
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)

    copy_mem_to_row ROW_AFTER_SECOND_A, ROW_A_UNCACHED
    copy_mem_to_row ROW_AFTER_SECOND_B, ROW_B_UNCACHED
    copy_mem_to_row ROW_AFTER_SECOND_C, ROW_C_UNCACHED
    cached_read_to_row ROW_CACHED_FINAL_B, ROW_B_CACHED
    cached_read_to_row ROW_CACHED_FINAL_C, ROW_C_CACHED

    lw      $t6, ROW_TAGLO_BEFORE($t0)
    lw      $t7, ROW_TAGHI_BEFORE($t0)
    .word   0x408EE000        /* mtc0 $t6,TagLo */
    .word   0x408FE800        /* mtc0 $t7,TagHi */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, ROW_EXIT_INTERRUPT($t0)
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, 0x0010      /* enabled latch observed at leaf exit */
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    jr      $t9
    nop
psprecomp_cache1b_trial_end:
    .size psprecomp_cache1b_trial, .-psprecomp_cache1b_trial
