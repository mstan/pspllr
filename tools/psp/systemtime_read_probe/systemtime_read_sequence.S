    .set noreorder
    .set noat
    .text
    .equ SAMPLE_COUNT_BEFORE, 0
    .equ SAMPLE_SYSTEMTIME, 4
    .equ SAMPLE_COUNT_AFTER, 8
    .equ SAMPLE_STATUS, 12
    .equ SAMPLE_CAUSE, 16
    .equ SAMPLE_LATCH, 20

    .globl psprecomp_systemtime_direct_sample
    .type psprecomp_systemtime_direct_sample, @function
psprecomp_systemtime_direct_sample:
    addu  $t7, $a0, $zero
    lui   $t1, 0xBC60
    mfc0  $t0, $9
    sw    $t0, SAMPLE_COUNT_BEFORE($t7)
    lw    $t2, 0($t1)
    sw    $t2, SAMPLE_SYSTEMTIME($t7)
    mfc0  $t0, $9
    sw    $t0, SAMPLE_COUNT_AFTER($t7)
    mfc0  $t0, $12
    sw    $t0, SAMPLE_STATUS($t7)
    mfc0  $t0, $13
    sw    $t0, SAMPLE_CAUSE($t7)
    mfic  $t0, $0
    sw    $t0, SAMPLE_LATCH($t7)
    jr    $ra
    nop
    .size psprecomp_systemtime_direct_sample, .-psprecomp_systemtime_direct_sample

    .globl psprecomp_systemtime_busy_loop
    .type psprecomp_systemtime_busy_loop, @function
psprecomp_systemtime_busy_loop:
    beq   $a0, $zero, 2f
    nop
1:
    addiu $a0, $a0, -1
    bne   $a0, $zero, 1b
    nop
2:
    jr    $ra
    nop
    .size psprecomp_systemtime_busy_loop, .-psprecomp_systemtime_busy_loop
