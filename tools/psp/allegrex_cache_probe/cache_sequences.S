    .set noreorder
    .set noat
    .text

    /*
     * ABI:
     *   allegrex_reboot_icache_0103_trial(a0=span, a1=IcacheTrial*,
     *                                     a2=generated_function)
     *   allegrex_reboot_dcache_14_trial(a0=cached_target,
     *                                   a1=uncached_backing, a2=span,
     *                                   a3=DcacheTrial*)
     *   allegrex_dcache_14_way_trial(a0=uncached DcacheWayTrial*)
     *   allegrex_cache_hit_19/1a/1b_trial(a0=cached_target,
     *                                     a1=uncached_backing,
     *                                     a3=HitTrial*)
     *
     * Normal MIPS instructions use mnemonics. Allegrex-specific MFIC/MTIC,
     * TagLo/TagHi, and CACHE instructions remain literal .word encodings and
     * are decoded by inspect_allegrex_cache_probe.py after linking.
     */

    .globl allegrex_reboot_icache_0103_trial
    .type allegrex_reboot_icache_0103_trial, @function
allegrex_reboot_icache_0103_trial:
    or      $t5, $ra, $zero
    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, 44($a1)
    .word   0x70000026        /* mtic $zero,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 48($a1)
    .word   0x4008E000        /* mfc0 $t0,TagLo */
    .word   0x4009E800        /* mfc0 $t1,TagHi */
    sw      $t0, 56($a1)
    sw      $t1, 60($a1)
    .word   0x4080E000        /* mtc0 $zero,TagLo */
    .word   0x4080E800        /* mtc0 $zero,TagHi */
    sw      $zero, 64($a1)
    sw      $a0, 68($a1)
    jalr    $ra, $a2
    nop
    sw      $v0, 24($a1)
    or      $t3, $zero, $zero
1:
    .word   0xBD610000        /* cache 0x01,0($t3) */
    .word   0xBD630000        /* cache 0x03,0($t3) */
    addiu   $t3, $t3, 64
    sltu    $t4, $t3, $a0
    bnez    $t4, 1b
    nop
    jalr    $ra, $a2
    nop
    sw      $v0, 28($a1)
    lw      $v0, 44($a1)
    .word   0x4088E000        /* mtc0 $t0,TagLo */
    .word   0x4089E800        /* mtc0 $t1,TagHi */
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 52($a1)
    jr      $t5
    nop
    .size allegrex_reboot_icache_0103_trial, .-allegrex_reboot_icache_0103_trial

    .globl allegrex_reboot_dcache_14_trial
    .type allegrex_reboot_dcache_14_trial, @function
allegrex_reboot_dcache_14_trial:
    or      $t2, $a3, $zero
    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, 36($t2)
    .word   0x70000026        /* mtic $zero,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 40($t2)
    lw      $t0, 20($t2)
    sw      $t0, 0($a0)
    lw      $t1, 0($a1)
    sw      $t1, 24($t2)
    sw      $zero, 48($t2)
    sw      $zero, 52($t2)
    sw      $zero, 56($t2)
    sw      $a2, 60($t2)
    or      $v1, $a2, $zero
    addu    $a3, $zero, $zero
2:
    .word   0xBCF40000        /* cache 0x14,0($a3) */
    .word   0xBCF40000        /* cache 0x14,0($a3) */
    addiu   $a3, $a3, 64
    sltu    $v0, $a3, $v1
    bnez    $v0, 2b
    nop
    sync
    lw      $t1, 0($a1)
    sw      $t1, 28($t2)
    lw      $t1, 0($a0)
    sw      $t1, 32($t2)
    lw      $v0, 36($t2)
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 44($t2)
    jr      $ra
    nop
    .size allegrex_reboot_dcache_14_trial, .-allegrex_reboot_dcache_14_trial

    .globl allegrex_dcache_14_way_trial
    .type allegrex_dcache_14_way_trial, @function
allegrex_dcache_14_way_trial:
    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, 152($a0)
    .word   0x70000026        /* mtic $zero,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 156($a0)
    sw      $zero, 128($a0)
    sw      $zero, 132($a0)
    sw      $zero, 136($a0)
    sw      $zero, 140($a0)
    lw      $t0, 28($a0)
    lw      $t1, 32($a0)
    lw      $t2, 36($a0)
    lw      $t3, 40($a0)
    lw      $t4, 44($a0)
    lw      $t5, 48($a0)
    lw      $t6, 52($a0)
    lw      $t7, 56($a0)
    lw      $t8, 80($a0)
    sw      $t8, 0($t0)
    lw      $t8, 84($a0)
    sw      $t8, 0($t1)
    lw      $v0, 0($a0)
    addiu   $v0, $v0, -3
    bnez    $v0, 3f
    nop
    lw      $t8, 88($a0)
    sw      $t8, 0($t2)
3:
    lw      $t8, 92($a0)
    sw      $t8, 0($t3)
    lw      $t8, 0($t4)
    sw      $t8, 96($a0)
    lw      $t8, 0($t5)
    sw      $t8, 100($a0)
    lw      $t8, 0($t6)
    sw      $t8, 104($a0)
    lw      $t8, 0($t7)
    sw      $t8, 108($a0)
    lw      $a1, 60($a0)
    .word   0xBCB40000        /* cache 0x14,0($a1) */
    sync
    lw      $t8, 0($t4)
    sw      $t8, 112($a0)
    lw      $t8, 0($t5)
    sw      $t8, 116($a0)
    lw      $t8, 0($t6)
    sw      $t8, 120($a0)
    lw      $t8, 0($t7)
    sw      $t8, 124($a0)
    lw      $v0, 12($a0)
    addiu   $v0, $v0, -2
    bnez    $v0, 4f
    nop
    .word   0xBCB40000        /* cache 0x14,0($a1) */
    sync
    lw      $t8, 0($t4)
    sw      $t8, 128($a0)
    lw      $t8, 0($t5)
    sw      $t8, 132($a0)
    lw      $t8, 0($t6)
    sw      $t8, 136($a0)
    lw      $t8, 0($t7)
    sw      $t8, 140($a0)
4:
    lw      $v0, 16($a0)
    lw      $v1, 144($a0)
    lw      $a2, 28($a0)
    lw      $a3, 44($a0)
    beq     $v0, $zero, 5f
    nop
    addiu   $t8, $v0, -1
    beq     $t8, $zero, 6f
    nop
    addiu   $t8, $v0, -2
    beq     $t8, $zero, 7f
    nop
    lw      $a2, 40($a0)
    lw      $a3, 56($a0)
    b       8f
    nop
5:
    b       8f
    nop
6:
    lw      $a2, 32($a0)
    lw      $a3, 48($a0)
    b       8f
    nop
7:
    lw      $a2, 36($a0)
    lw      $a3, 52($a0)
8:
    sw      $v1, 0($a3)
    sync
    lw      $v0, 0($a2)
    sw      $v0, 148($a0)
    lw      $v0, 152($a0)
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 160($a0)
    jr      $ra
    nop
    .size allegrex_dcache_14_way_trial, .-allegrex_dcache_14_way_trial

    .macro HIT_CASE name, word
    .globl \name
    .type \name, @function
\name:
    .word   0x70020024        /* mfic $v0,$0 */
    sw      $v0, 36($a3)
    .word   0x70000026        /* mtic $zero,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 40($a3)
    lw      $t0, 20($a3)
    sw      $t0, 0($a0)
    lw      $t1, 0($a1)
    sw      $t1, 24($a3)
    sw      $zero, 48($a3)
    sw      $zero, 52($a3)
    sw      $zero, 56($a3)
    sw      $zero, 60($a3)
    .word   \word             /* cache hit selector, 0($a0) */
    sync
    lw      $t1, 0($a1)
    sw      $t1, 28($a3)
    lw      $t1, 0($a0)
    sw      $t1, 32($a3)
    lw      $v0, 36($a3)
    .word   0x70020026        /* mtic $v0,$0 */
    .word   0x70030024        /* mfic $v1,$0 */
    sw      $v1, 44($a3)
    jr      $ra
    nop
    .size \name, .-\name
    .endm

    HIT_CASE allegrex_cache_hit_19_trial, 0xBC990000
    HIT_CASE allegrex_cache_hit_1a_trial, 0xBC9A0000
    HIT_CASE allegrex_cache_hit_1b_trial, 0xBC9B0000
