    .set noreorder
    .set noat
    .text

    .macro copy_row_to_mem src_offset, dest_reg
    addiu   $a1, $t0, \src_offset
    or      $a0, $zero, $zero
.Lcopy_row_to_mem_\@:
    addu    $v0, $a1, $a0
    lw      $a3, 0($v0)
    addu    $v0, \dest_reg, $a0
    sw      $a3, 0($v0)
    addiu   $a0, $a0, 4
    sltiu   $v0, $a0, 64
    bnez    $v0, .Lcopy_row_to_mem_\@
    nop
    .endm

    .macro copy_mem_to_row src_reg, dst_offset
    addiu   $a1, $t0, \dst_offset
    or      $a0, $zero, $zero
.Lcopy_mem_to_row_\@:
    addu    $v0, \src_reg, $a0
    lw      $a3, 0($v0)
    addu    $v0, $a1, $a0
    sw      $a3, 0($v0)
    addiu   $a0, $a0, 4
    sltiu   $v0, $a0, 64
    bnez    $v0, .Lcopy_mem_to_row_\@
    nop
    .endm

    .globl psprecomp_cache_create_dirty_trial
    .type psprecomp_cache_create_dirty_trial, @function
psprecomp_cache_create_dirty_trial:
    or      $t0, $a0, $zero
    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, 92($t0)
    .word   0x70000026        /* mtic $zero,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 96($t0)
    addiu   $v0, $sp, 16
    sw      $v0, 104($t0)
    sw      $zero, 108($t0)
    sw      $zero, 112($t0)
    sw      $zero, 116($t0)

    lw      $t1, 0($t0)       /* case */
    lw      $t2, 4($t0)       /* touch */
    lw      $t3, 28($t0)      /* target cached */
    lw      $t4, 32($t0)      /* target uncached */
    lw      $t5, 36($t0)      /* A cached */
    lw      $t6, 40($t0)      /* A uncached */
    lw      $t7, 44($t0)      /* B cached */
    lw      $t8, 48($t0)      /* B uncached */
    lw      $t9, 52($t0)      /* X cached */

    copy_row_to_mem 120, $t4  /* seed T */
    copy_row_to_mem 248, $t6  /* seed A */
    copy_row_to_mem 376, $t8  /* seed B */
    lw      $a3, 56($t0)      /* X uncached */
    lw      $v0, 1592($t0)    /* seed X */
    sw      $v0, 0($a3)
    .word   0x0000000F        /* sync */
    lw      $v0, 1596($t0)    /* dirty X */
    sw      $v0, 0($t9)

    beq     $t1, $zero, 1f
    nop
    addiu   $v0, $t1, -1
    beq     $v0, $zero, 2f
    nop
    addiu   $v0, $t1, -2
    beq     $v0, $zero, 3f
    nop
    addiu   $v0, $t1, -3
    beq     $v0, $zero, 4f
    nop
    addiu   $v0, $t1, -4
    beq     $v0, $zero, 5f
    nop
    b       6f
    nop

1:  /* target hit clean */
    lw      $v0, 0($t3)
    b       10f
    nop
2:  /* target hit dirty */
    copy_row_to_mem 184, $t3
    b       10f
    nop
3:  /* two known invalid ways: dirty A/B, optional touch A, then two CACHE14 */
    copy_row_to_mem 312, $t5
    copy_row_to_mem 440, $t7
    b       20f
    nop
4:  /* one known invalid way: dirty A/B, optional touch A, then one CACHE14 */
    copy_row_to_mem 312, $t5
    copy_row_to_mem 440, $t7
    b       20f
    nop
5:  /* two clean valid victim lines */
    lw      $v0, 0($t5)
    lw      $v0, 0($t7)
    b       20f
    nop
6:  /* two dirty valid victim lines */
    copy_row_to_mem 312, $t5
    copy_row_to_mem 440, $t7
    b       20f
    nop

10: /* optional target touch for target-hit rows */
    beq     $t2, $zero, 30f
    nop
    lw      $v0, 0($t3)
    sw      $v0, 84($t0)
    b       30f
    nop

20: /* optional A touch for victim/invalid rows */
    beq     $t2, $zero, 21f
    nop
    lw      $v0, 0($t5)
    sw      $v0, 84($t0)
    b       22f
    nop
21:
    sw      $zero, 84($t0)
22:
    lw      $v1, 72($t0)      /* setup CACHE14 count */
    beq     $v1, $zero, 30f
    nop
    lw      $a1, 68($t0)
    .word   0xBCB40000        /* cache 0x14,0($a1) */
    .word   0x0000000F        /* sync */
    addiu   $v1, $v1, -1
    beq     $v1, $zero, 30f
    nop
    .word   0xBCB40000        /* cache 0x14,0($a1) */
    .word   0x0000000F        /* sync */

30:
    lw      $t4, 32($t0)
    lw      $t6, 40($t0)
    lw      $t8, 48($t0)
    lw      $a2, 56($t0)
    copy_mem_to_row $t4, 504
    copy_mem_to_row $t6, 568
    copy_mem_to_row $t8, 632
    lw      $v0, 0($a2)
    sw      $v0, 1600($t0)

    lw      $t3, 60($t0)      /* canonical K0 base: anchor+5 */
    .word   0xBD78003F        /* cache 0x18,63($t3) */
    .word   0x0000000F        /* sync */

    lw      $t3, 28($t0)
    lw      $t4, 32($t0)
    lw      $t5, 36($t0)
    lw      $t6, 40($t0)
    lw      $t7, 44($t0)
    lw      $t8, 48($t0)
    lw      $a2, 56($t0)
    copy_mem_to_row $t4, 696
    copy_mem_to_row $t6, 760
    copy_mem_to_row $t8, 824
    lw      $v0, 0($a2)
    sw      $v0, 1604($t0)

    copy_mem_to_row $t3, 888  /* cached T observation after first K1 read */
    lw      $v0, 0($t3)
    sw      $v0, 88($t0)
    copy_row_to_mem 952, $t4  /* mutate T backing before eviction cleanup */
    .word   0x0000000F        /* sync */

    lw      $a1, 68($t0)
    .word   0xBCB40000        /* cache 0x14,0($a1), cleanup/eviction phase 1 */
    .word   0x0000000F        /* sync */
    copy_mem_to_row $t4, 1016
    copy_mem_to_row $t6, 1080
    copy_mem_to_row $t8, 1144
    lw      $v0, 0($a2)
    sw      $v0, 1608($t0)

    lw      $a1, 68($t0)
    .word   0xBCB40000        /* cache 0x14,0($a1), cleanup/eviction phase 2 */
    .word   0x0000000F        /* sync */
    copy_mem_to_row $t4, 1208
    copy_mem_to_row $t6, 1272
    copy_mem_to_row $t8, 1336
    lw      $v0, 0($a2)
    sw      $v0, 1612($t0)

    lw      $v0, 92($t0)
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 100($t0)
    jr      $ra
    nop
    .size psprecomp_cache_create_dirty_trial, .-psprecomp_cache_create_dirty_trial