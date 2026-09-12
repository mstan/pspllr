    .set noreorder
    .text
    .globl psprecomp_capture_callback_context
    .type psprecomp_capture_callback_context, @function
psprecomp_capture_callback_context:
    mfc0  $t0, $12
    sw    $t0, 0($a0)
    mfc0  $t0, $13
    sw    $t0, 4($a0)
    mfic  $t0, $0
    sw    $t0, 8($a0)
    jr    $ra
    nop
    .size psprecomp_capture_callback_context, .-psprecomp_capture_callback_context
