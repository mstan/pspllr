    .set noreorder
    .text

    .globl psprecomp_capture_intc_snapshot
    .type psprecomp_capture_intc_snapshot, @function
psprecomp_capture_intc_snapshot:
    mfc0  $t0, $9
    sw    $t0, 0($a0)
    mfc0  $t0, $12
    sw    $t0, 4($a0)
    mfc0  $t0, $13
    sw    $t0, 8($a0)
    mfic  $t0, $0
    sw    $t0, 12($a0)
    lui   $t1, 0xBC30
    lw    $t2, 4($t1)
    sw    $t2, 16($a0)
    lw    $t2, 8($t1)
    sw    $t2, 20($a0)
    mfc0  $t0, $9
    sw    $t0, 24($a0)
    jr    $ra
    nop
    .size psprecomp_capture_intc_snapshot, .-psprecomp_capture_intc_snapshot

    .globl psprecomp_read_timer1_base_once
    .type psprecomp_read_timer1_base_once, @function
psprecomp_read_timer1_base_once:
    mfc0  $t0, $9
    sw    $t0, 0($a0)
    lui   $t1, 0xBC50
    lw    $t2, 0x14($t1)
    sw    $t2, 4($a0)
    mfc0  $t0, $9
    sw    $t0, 8($a0)
    jr    $ra
    nop
    .size psprecomp_read_timer1_base_once, .-psprecomp_read_timer1_base_once

    .globl psprecomp_read_timer1_data_once
    .type psprecomp_read_timer1_data_once, @function
psprecomp_read_timer1_data_once:
    mfc0  $t0, $9
    sw    $t0, 0($a0)
    lui   $t1, 0xBC50
    lw    $t2, 0x10($t1)
    sw    $t2, 4($a0)
    mfc0  $t0, $9
    sw    $t0, 8($a0)
    jr    $ra
    nop
    .size psprecomp_read_timer1_data_once, .-psprecomp_read_timer1_data_once

    .globl psprecomp_poll_systimer1_pending
    .type psprecomp_poll_systimer1_pending, @function
psprecomp_poll_systimer1_pending:
    mfc0  $t0, $9
    sw    $t0, 0($a0)
    sw    $zero, 8($a0)
    sw    $zero, 12($a0)
    sw    $zero, 16($a0)
    sw    $zero, 20($a0)
    lui   $t1, 0xBC30
    lui   $t7, 0x0001
    addu  $t3, $zero, $zero
1:
    lw    $t2, 4($t1)
    sw    $t2, 16($a0)
    and   $t8, $t2, $t7
    beq   $t8, $zero, 2f
    nop
    addiu $t9, $zero, 1
    sw    $t9, 12($a0)
    sw    $t9, 20($a0)
    b     5f
    nop
2:
    mfc0  $t4, $9
    subu  $t5, $t4, $t0
    sltu  $t6, $t5, $a2
    bne   $t6, $zero, 3f
    nop
    addiu $t9, $zero, 2
    sw    $t9, 20($a0)
    b     5f
    nop
3:
    addiu $t3, $t3, 1
    sltu  $t6, $t3, $a1
    bne   $t6, $zero, 1b
    nop
    addiu $t9, $zero, 3
    sw    $t9, 20($a0)
5:
    mfc0  $t4, $9
    sw    $t4, 4($a0)
    sw    $t3, 8($a0)
    jr    $ra
    nop
    .size psprecomp_poll_systimer1_pending, .-psprecomp_poll_systimer1_pending