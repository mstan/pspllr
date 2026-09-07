    .set noreorder
    .set noat
    .text

    .globl psprecomp_cp0_count_read32
    .type psprecomp_cp0_count_read32, @function
psprecomp_cp0_count_read32:
    .word 0x40024800          /* mfc0 v0,$9 Count */
    jr    $ra
    nop
    .size psprecomp_cp0_count_read32, .-psprecomp_cp0_count_read32

    .macro STORE_SPACING
    sw    $t0, 12($a0)
    sw    $t1, 16($a0)
    sw    $t2, 20($a0)
    subu  $t3, $t1, $t0
    sw    $t3, 24($a0)
    subu  $t3, $t2, $t1
    sw    $t3, 28($a0)
    jr    $ra
    nop
    .endm

    .globl psprecomp_cp0_count_spacing0
    .type psprecomp_cp0_count_spacing0, @function
psprecomp_cp0_count_spacing0:
    .word 0x40084800          /* mfc0 t0,$9 Count */
    .word 0x40094800          /* mfc0 t1,$9 Count */
    .word 0x400A4800          /* mfc0 t2,$9 Count */
    STORE_SPACING
    .size psprecomp_cp0_count_spacing0, .-psprecomp_cp0_count_spacing0

    .globl psprecomp_cp0_count_spacing1
    .type psprecomp_cp0_count_spacing1, @function
psprecomp_cp0_count_spacing1:
    .word 0x40084800          /* mfc0 t0,$9 Count */
    nop
    .word 0x40094800          /* mfc0 t1,$9 Count */
    nop
    .word 0x400A4800          /* mfc0 t2,$9 Count */
    STORE_SPACING
    .size psprecomp_cp0_count_spacing1, .-psprecomp_cp0_count_spacing1

    .globl psprecomp_cp0_count_spacing4
    .type psprecomp_cp0_count_spacing4, @function
psprecomp_cp0_count_spacing4:
    .word 0x40084800          /* mfc0 t0,$9 Count */
    nop
    nop
    nop
    nop
    .word 0x40094800          /* mfc0 t1,$9 Count */
    nop
    nop
    nop
    nop
    .word 0x400A4800          /* mfc0 t2,$9 Count */
    STORE_SPACING
    .size psprecomp_cp0_count_spacing4, .-psprecomp_cp0_count_spacing4

    .globl psprecomp_cp0_count_spacing16
    .type psprecomp_cp0_count_spacing16, @function
psprecomp_cp0_count_spacing16:
    .word 0x40084800          /* mfc0 t0,$9 Count */
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    .word 0x40094800          /* mfc0 t1,$9 Count */
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    .word 0x400A4800          /* mfc0 t2,$9 Count */
    STORE_SPACING
    .size psprecomp_cp0_count_spacing16, .-psprecomp_cp0_count_spacing16

    .globl psprecomp_cp0_count_busy_loop
    .type psprecomp_cp0_count_busy_loop, @function
psprecomp_cp0_count_busy_loop:
    .word 0x40084800          /* mfc0 t0,$9 Count */
    sw    $t0, 24($a0)
    move  $t1, $a1
.Lcp0_count_busy_loop:
    addiu $t1, $t1, -1
    bnez  $t1, .Lcp0_count_busy_loop
    nop
    .word 0x400A4800          /* mfc0 t2,$9 Count */
    sw    $t2, 36($a0)
    jr    $ra
    nop
    .size psprecomp_cp0_count_busy_loop, .-psprecomp_cp0_count_busy_loop
