    .set noreorder
    .set noat
    .text

    .globl psprecomp_cache_index_order_trial
    .type psprecomp_cache_index_order_trial, @function
psprecomp_cache_index_order_trial:
    or      $t0, $a0, $zero
    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, 124($t0)
    .word   0x70000026        /* mtic $zero,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 128($t0)
    addiu   $v0, $sp, 4
    sw      $v0, 136($t0)
    sw      $zero, 140($t0)
    sw      $zero, 144($t0)
    sw      $zero, 148($t0)
    lw      $t1, 0($t0)       /* initial fill order */
    lw      $t2, 4($t0)       /* touch */
    lw      $t3, 24($t0)      /* A cached */
    lw      $t4, 32($t0)      /* B cached */
    lw      $t5, 40($t0)      /* X cached */
    lw      $t6, 28($t0)      /* A uncached */
    lw      $t7, 36($t0)      /* B uncached */
    lw      $t8, 44($t0)      /* X uncached */
    lw      $t9, 68($t0)      /* dirty A */
    lw      $a2, 72($t0)      /* dirty B */
    lw      $a3, 76($t0)      /* dirty X */
    beq     $t1, $zero, 1f
    nop
    addiu   $v0, $t1, -1
    beq     $v0, $zero, 2f
    nop
    addiu   $v0, $t1, -2
    beq     $v0, $zero, 3f
    nop
    sw      $a2, 0($t4)       /* B then A */
    sw      $t9, 0($t3)
    b       4f
    nop
1:
    sw      $t9, 0($t3)       /* A only */
    b       4f
    nop
2:
    sw      $a2, 0($t4)       /* B only */
    b       4f
    nop
3:
    sw      $t9, 0($t3)       /* A then B */
    sw      $a2, 0($t4)
4:
    sw      $a3, 0($t5)
    beq     $t2, $zero, 5f
    nop
    addiu   $v0, $t2, -1
    bnez    $v0, 6f
    nop
    lw      $v0, 0($t3)
    b       7f
    nop
6:
    lw      $v0, 0($t4)
    b       7f
    nop
5:
    or      $v0, $zero, $zero
7:
    sw      $v0, 84($t0)
    lw      $v0, 0($t6)
    sw      $v0, 88($t0)
    lw      $v0, 0($t7)
    sw      $v0, 92($t0)
    lw      $v0, 0($t8)
    sw      $v0, 96($t0)
    lw      $a1, 48($t0)
    .word   0xBCB40000        /* cache 0x14,0($a1) */
    sync
    lw      $v0, 0($t6)
    sw      $v0, 100($t0)
    lw      $v0, 0($t7)
    sw      $v0, 104($t0)
    lw      $v0, 0($t8)
    sw      $v0, 108($t0)
    .word   0xBCB40000        /* cache 0x14,0($a1) */
    sync
    lw      $v0, 0($t6)
    sw      $v0, 112($t0)
    lw      $v0, 0($t7)
    sw      $v0, 116($t0)
    lw      $v0, 0($t8)
    sw      $v0, 120($t0)
    lw      $v0, 124($t0)
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 132($t0)
    jr      $ra
    nop
    .size psprecomp_cache_index_order_trial, .-psprecomp_cache_index_order_trial
