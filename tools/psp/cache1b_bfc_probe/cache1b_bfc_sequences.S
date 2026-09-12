    .set noreorder
    .set noat
    .text

    .equ ROW_BFC_OPERAND_A0, 16
    .equ ROW_CACHE_INDEX, 12
    .equ ROW_BFC_LINE_UNCACHED, 20
    .equ ROW_BFC_GUARD_UNCACHED, 24
    .equ ROW_A_CACHED, 28
    .equ ROW_A_UNCACHED, 32
    .equ ROW_B_CACHED, 36
    .equ ROW_B_UNCACHED, 40
    .equ ROW_ENTRY_INTERRUPT, 48
    .equ ROW_DISABLED_INTERRUPT, 52
    .equ ROW_RESTORED_INTERRUPT, 56
    .equ ROW_TAGLO_BEFORE, 60
    .equ ROW_TAGHI_BEFORE, 64
    .equ ROW_INITIAL_TAGLO, 68
    .equ ROW_INITIAL_TAGHI, 72
    .equ ROW_INITIAL_TAGLO_PHYS, 76
    .equ ROW_INITIAL_TAGHI_PHYS, 80
    .equ ROW_PRE_TARGET_TAGLO, 84
    .equ ROW_PRE_TARGET_TAGHI, 88
    .equ ROW_AFTER_TARGET_TAGLO, 92
    .equ ROW_AFTER_TARGET_TAGHI, 96
    .equ ROW_AFTER_CLEANUP_TAGLO, 100
    .equ ROW_AFTER_CLEANUP_TAGHI, 104
    .equ ROW_FIRST_STATUS_BEFORE, 108
    .equ ROW_FIRST_CAUSE_BEFORE, 112
    .equ ROW_FIRST_INTERRUPT_BEFORE, 116
    .equ ROW_FIRST_STATUS_AFTER, 120
    .equ ROW_FIRST_CAUSE_AFTER, 124
    .equ ROW_FIRST_INTERRUPT_AFTER, 128
    .equ ROW_PRECONDITION_FLAGS, 132
    .equ ROW_RUNTIME_GUARD_FLAGS, 136
    .equ ROW_FATAL_STAGE, 140
    .equ ROW_SEED_BFC, 144
    .equ ROW_GUARD_BFC, 208
    .equ ROW_SEED_A, 272
    .equ ROW_SEED_B, 336
    .equ ROW_DIRTY_A, 400
    .equ ROW_DIRTY_B, 464
    .equ ROW_BEFORE_BFC, 528
    .equ ROW_BEFORE_GUARD_BFC, 592
    .equ ROW_BEFORE_A, 656
    .equ ROW_BEFORE_B, 720
    .equ ROW_AFTER_BFC, 784
    .equ ROW_AFTER_GUARD_BFC, 848
    .equ ROW_AFTER_A, 912
    .equ ROW_AFTER_B, 976
    .equ ROW_CACHED_FINAL_A, 1040
    .equ ROW_CACHED_FINAL_B, 1104
    .equ ROW_CLEANUP_A, 1168
    .equ ROW_CLEANUP_B, 1232

    .equ PRE_INITIAL_TAG_SCAN, 0x00000001
    .equ PRE_INITIAL_TAGS_ALLOWED, 0x00000002
    .equ PRE_BFC_BACKING, 0x00000004
    .equ PRE_OWNED_A_DIRTY, 0x00000008
    .equ PRE_OWNED_B_DIRTY, 0x00000010
    .equ PRE_TARGET_TAGS_OWNED, 0x00000020
    .equ PRE_K1_SNAPSHOTS, 0x00000040
    .equ RUNTIME_ENTRY_SAMPLED, 0x00000001
    .equ RUNTIME_DISABLED, 0x00000002
    .equ RUNTIME_TARGET_1B, 0x00000004
    .equ RUNTIME_TARGET_TAG_READS, 0x00000008
    .equ RUNTIME_CLEANUP, 0x00000010
    .equ RUNTIME_RESTORED, 0x00000020
    .equ FATAL_INITIAL_FOREIGN_TAG, 10
    .equ FATAL_PRE_TARGET_TAGS, 11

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

    .macro copy_mem_to_row pointer_offset, row_offset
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

    .macro cached_read_to_row pointer_offset, row_offset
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

    .macro decode_tag_phys tag_reg, dest_reg
    lui     $at, 0x0007
    ori     $at, $at, 0xFFFF
    and     \dest_reg, \tag_reg, $at
    sll     \dest_reg, \dest_reg, 13
    .endm

    .macro reject_if_valid_foreign tag_reg, phys_reg, fail_label
    lui     $at, 0x0010
    and     $at, \tag_reg, $at
    beqz    $at, 99f
    nop
    lui     $at, 0x8800
    sltu    $v0, \phys_reg, $at
    bnez    $v0, \fail_label
    nop
    lui     $at, 0x8A00
    sltu    $v0, \phys_reg, $at
    beqz    $v0, \fail_label
    nop
99:
    .endm

    .macro observe_window status_offset, cause_offset, interrupt_offset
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

    .macro read_target_tags taglo_offset, taghi_offset
    lw      $t4, ROW_BFC_LINE_UNCACHED($t0)
    .word   0xBD900000        /* cache 0x10,0($t4) */
    .word   0x4008E000        /* mfc0 $t0,TagLo */
    .word   0x4009E800        /* mfc0 $t1,TagHi */
    sw      $t0, \taglo_offset($a0)
    sw      $t1, \taghi_offset($a0)
    or      $t0, $a0, $zero
    .endm

    .globl psprecomp_cache1b_bfc_trial_start
    .globl psprecomp_cache1b_bfc_trial_end
    .globl psprecomp_cache1b_bfc_trial
    .type psprecomp_cache1b_bfc_trial, @function
psprecomp_cache1b_bfc_trial_start:
psprecomp_cache1b_bfc_trial:
    or      $t9, $ra, $zero
    or      $t0, $a0, $zero

    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, ROW_ENTRY_INTERRUPT($t0)
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, RUNTIME_ENTRY_SAMPLED
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    .word   0x70000026        /* mtic $zero,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, ROW_DISABLED_INTERRUPT($t0)
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, RUNTIME_DISABLED
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    .word   0x4008E000        /* mfc0 $t0,TagLo */
    .word   0x4009E800        /* mfc0 $t1,TagHi */
    sw      $t0, ROW_TAGLO_BEFORE($a0)
    sw      $t1, ROW_TAGHI_BEFORE($a0)
    or      $t0, $a0, $zero

    read_target_tags ROW_INITIAL_TAGLO, ROW_INITIAL_TAGHI
    lw      $t2, ROW_INITIAL_TAGLO($t0)
    lw      $t3, ROW_INITIAL_TAGHI($t0)
    decode_tag_phys $t2, $t4
    decode_tag_phys $t3, $t5
    lw      $at, ROW_CACHE_INDEX($t0)
    or      $t4, $t4, $at
    or      $t5, $t5, $at
    sw      $t4, ROW_INITIAL_TAGLO_PHYS($t0)
    sw      $t5, ROW_INITIAL_TAGHI_PHYS($t0)
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, PRE_INITIAL_TAG_SCAN
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)
    reject_if_valid_foreign $t2, $t4, .Linitial_foreign_tag
    reject_if_valid_foreign $t3, $t5, .Linitial_foreign_tag
    ori     $t6, $t6, PRE_INITIAL_TAGS_ALLOWED
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    copy_row_to_mem ROW_SEED_BFC, ROW_BFC_LINE_UNCACHED
    copy_row_to_mem ROW_GUARD_BFC, ROW_BFC_GUARD_UNCACHED
    copy_row_to_mem ROW_SEED_A, ROW_A_UNCACHED
    copy_row_to_mem ROW_SEED_B, ROW_B_UNCACHED
    sync
    copy_row_to_mem ROW_DIRTY_A, ROW_A_CACHED
    copy_row_to_mem ROW_DIRTY_B, ROW_B_CACHED
    sync
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, PRE_BFC_BACKING | PRE_OWNED_A_DIRTY | PRE_OWNED_B_DIRTY
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    read_target_tags ROW_PRE_TARGET_TAGLO, ROW_PRE_TARGET_TAGHI
    lw      $t2, ROW_PRE_TARGET_TAGLO($t0)
    lw      $t3, ROW_PRE_TARGET_TAGHI($t0)
    decode_tag_phys $t2, $t4
    decode_tag_phys $t3, $t5
    lw      $t6, ROW_A_CACHED($t0)
    lui     $at, 0xFFFF
    ori     $at, $at, 0xFFC0
    and     $t6, $t6, $at
    lw      $t7, ROW_B_CACHED($t0)
    and     $t7, $t7, $at
    bne     $t4, $t6, 1f
    nop
    bne     $t5, $t7, .Lpre_tags_ok
    nop
1:
    bne     $t4, $t7, .Lpre_target_bad
    nop
    bne     $t5, $t6, .Lpre_target_bad
    nop
.Lpre_tags_ok:
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, PRE_TARGET_TAGS_OWNED
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    copy_mem_to_row ROW_BFC_LINE_UNCACHED, ROW_BEFORE_BFC
    copy_mem_to_row ROW_BFC_GUARD_UNCACHED, ROW_BEFORE_GUARD_BFC
    copy_mem_to_row ROW_A_UNCACHED, ROW_BEFORE_A
    copy_mem_to_row ROW_B_UNCACHED, ROW_BEFORE_B
    lw      $t6, ROW_PRECONDITION_FLAGS($t0)
    ori     $t6, $t6, PRE_K1_SNAPSHOTS
    sw      $t6, ROW_PRECONDITION_FLAGS($t0)

    .word   0x4080E000        /* mtc0 $zero,TagLo */
    .word   0x4080E800        /* mtc0 $zero,TagHi */
    lw      $a0, ROW_BFC_OPERAND_A0($t0)
    observe_window ROW_FIRST_STATUS_BEFORE, ROW_FIRST_CAUSE_BEFORE, ROW_FIRST_INTERRUPT_BEFORE
    .word   0xBC9BFFC0        /* cache 0x1B,-64($a0) */
    observe_window ROW_FIRST_STATUS_AFTER, ROW_FIRST_CAUSE_AFTER, ROW_FIRST_INTERRUPT_AFTER
    sync
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, RUNTIME_TARGET_1B
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)

    or      $a0, $t0, $zero
    read_target_tags ROW_AFTER_TARGET_TAGLO, ROW_AFTER_TARGET_TAGHI
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, RUNTIME_TARGET_TAG_READS
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    copy_mem_to_row ROW_BFC_LINE_UNCACHED, ROW_AFTER_BFC
    copy_mem_to_row ROW_BFC_GUARD_UNCACHED, ROW_AFTER_GUARD_BFC
    copy_mem_to_row ROW_A_UNCACHED, ROW_AFTER_A
    copy_mem_to_row ROW_B_UNCACHED, ROW_AFTER_B
    cached_read_to_row ROW_A_CACHED, ROW_CACHED_FINAL_A
    cached_read_to_row ROW_B_CACHED, ROW_CACHED_FINAL_B

.Lcleanup:
    lw      $t4, ROW_A_CACHED($t0)
    .word   0xBD9B0000        /* cache 0x1B,0($t4) */
    lw      $t4, ROW_B_CACHED($t0)
    .word   0xBD9B0000        /* cache 0x1B,0($t4) */
    lw      $t4, ROW_BFC_LINE_UNCACHED($t0)
    .word   0xBD9B0000        /* cache 0x1B,0($t4) */
    sync
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, RUNTIME_CLEANUP
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    copy_mem_to_row ROW_A_UNCACHED, ROW_CLEANUP_A
    copy_mem_to_row ROW_B_UNCACHED, ROW_CLEANUP_B
    read_target_tags ROW_AFTER_CLEANUP_TAGLO, ROW_AFTER_CLEANUP_TAGHI
    b       .Lrestore
    nop

.Linitial_foreign_tag:
    addiu   $t6, $zero, FATAL_INITIAL_FOREIGN_TAG
    sw      $t6, ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lpre_target_bad:
    addiu   $t6, $zero, FATAL_PRE_TARGET_TAGS
    sw      $t6, ROW_FATAL_STAGE($t0)
    b       .Lcleanup
    nop

.Lrestore:
    lw      $t6, ROW_TAGLO_BEFORE($t0)
    lw      $t7, ROW_TAGHI_BEFORE($t0)
    .word   0x408EE000        /* mtc0 $t6,TagLo */
    .word   0x408FE800        /* mtc0 $t7,TagHi */
    lw      $v0, ROW_ENTRY_INTERRUPT($t0)
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, ROW_RESTORED_INTERRUPT($t0)
    lw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    ori     $t6, $t6, RUNTIME_RESTORED
    sw      $t6, ROW_RUNTIME_GUARD_FLAGS($t0)
    jr      $t9
    nop
psprecomp_cache1b_bfc_trial_end:
    .size psprecomp_cache1b_bfc_trial, .-psprecomp_cache1b_bfc_trial
