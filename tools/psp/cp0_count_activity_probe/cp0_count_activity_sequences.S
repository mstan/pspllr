    .set noreorder
    .set noat
    .text

    .globl psprecomp_cp0_count_activity_read32
    .type psprecomp_cp0_count_activity_read32, @function
psprecomp_cp0_count_activity_read32:
    .word 0x40024800          /* mfc0 v0,$9 Count */
    jr    $ra
    nop
    .size psprecomp_cp0_count_activity_read32, .-psprecomp_cp0_count_activity_read32

    .globl psprecomp_cp0_count_activity_worker_spin
    .type psprecomp_cp0_count_activity_worker_spin, @function
psprecomp_cp0_count_activity_worker_spin:
.Lcp0_count_activity_worker_loop:
    lw    $v0, 0($a0)
    bnez  $v0, .Lcp0_count_activity_worker_stop
    nop
    lw    $v1, 4($a0)
    lw    $t0, 8($a0)
    addiu $v1, $v1, 1
    sw    $v1, 4($a0)
    sltu  $t1, $v1, $t0
    bnez  $t1, .Lcp0_count_activity_worker_loop
    nop
    addiu $v0, $zero, 1
    jr    $ra
    nop
.Lcp0_count_activity_worker_stop:
    move  $v0, $zero
    jr    $ra
    nop
    .size psprecomp_cp0_count_activity_worker_spin, .-psprecomp_cp0_count_activity_worker_spin
