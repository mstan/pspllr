    .set noreorder
    .text
    .align 2
    .globl psprecomp_capture_thread_context
    .ent psprecomp_capture_thread_context
psprecomp_capture_thread_context:
    sw      $gp, 0($a0)
    sw      $sp, 4($a0)
    sw      $ra, 8($a0)
    sw      $s0, 12($a0)
    sw      $s1, 16($a0)
    sw      $s2, 20($a0)
    sw      $s3, 24($a0)
    sw      $s4, 28($a0)
    sw      $s5, 32($a0)
    sw      $s6, 36($a0)
    sw      $s7, 40($a0)
    sw      $fp, 44($a0)
    jr      $ra
    nop
    .end psprecomp_capture_thread_context

    .align 2
    .globl psprecomp_callback_entry
    .ent psprecomp_callback_entry
psprecomp_callback_entry:
    addiu   $sp, $sp, -80
    sw      $a0, 16($sp)
    sw      $a1, 20($sp)
    sw      $a2, 24($sp)
    sw      $ra, 28($sp)
    sw      $gp, 32($sp)
    sw      $s0, 36($sp)
    sw      $s1, 40($sp)
    sw      $s2, 44($sp)
    sw      $s3, 48($sp)
    sw      $s4, 52($sp)
    sw      $s5, 56($sp)
    sw      $s6, 60($sp)
    sw      $s7, 64($sp)
    sw      $fp, 68($sp)

    /* Ignore raw a2 for memory access; only touch this linked owned ring. */
    la      $a2, g_callback_common

active_increment:
    ll      $t4, 24($a2)
    addiu   $t5, $t4, 1
    sc      $t5, 24($a2)
    beqz    $t5, active_increment
    nop

event_reserve:
    ll      $t0, 16($a2)
    addiu   $t1, $t0, 1
    sc      $t1, 16($a2)
    beqz    $t1, event_reserve
    nop
    sltiu   $t1, $t0, 16
    beqz    $t1, event_overflow
    nop

    sll     $t3, $t0, 6
    sll     $t4, $t0, 3
    addu    $t3, $t3, $t4
    addiu   $t3, $t3, 40
    addu    $t3, $a2, $t3
    sw      $zero, 0($t3)
    lw      $t1, 16($sp)
    sw      $t1, 4($t3)
    lw      $t1, 20($sp)
    sw      $t1, 8($t3)
    lw      $t1, 24($sp)  /* record raw callback a2; never dereference it */
    sw      $t1, 12($t3)
    sw      $zero, 16($t3)
    lw      $t1, 32($sp)
    sw      $t1, 20($t3)
    addiu   $t1, $sp, 80
    sw      $t1, 24($t3)
    lw      $t1, 28($sp)
    sw      $t1, 28($t3)
    lw      $t1, 36($sp)
    sw      $t1, 32($t3)
    lw      $t1, 40($sp)
    sw      $t1, 36($t3)
    lw      $t1, 44($sp)
    sw      $t1, 40($t3)
    lw      $t1, 48($sp)
    sw      $t1, 44($t3)
    lw      $t1, 52($sp)
    sw      $t1, 48($t3)
    lw      $t1, 56($sp)
    sw      $t1, 52($t3)
    lw      $t1, 60($sp)
    sw      $t1, 56($t3)
    lw      $t1, 64($sp)
    sw      $t1, 60($t3)
    lw      $t1, 68($sp)
    sw      $t1, 64($t3)
    sw      $zero, 68($t3)
    sw      $t3, 72($sp)
    sw      $t0, 76($sp)
    move    $a0, $t3
    la      $gp, _gp
    jal     psprecomp_callback_dispatch
    nop
    lw      $t0, 72($sp)
    lw      $t1, 76($sp)
    addiu   $t1, $t1, 1
    sync
    sw      $t1, 0($t0)
    b       active_decrement
    nop

event_overflow:
    ll      $t4, 20($a2)
    addiu   $t5, $t4, 1
    sc      $t5, 20($a2)
    beqz    $t5, event_overflow
    nop

active_decrement:
    sync
    la      $t2, g_callback_common
active_decrement_retry:
    ll      $t4, 24($t2)
    addiu   $t5, $t4, -1
    sc      $t5, 24($t2)
    beqz    $t5, active_decrement_retry
    nop
    lw      $gp, 32($sp)
    lw      $ra, 28($sp)
    lw      $s0, 36($sp)
    lw      $s1, 40($sp)
    lw      $s2, 44($sp)
    lw      $s3, 48($sp)
    lw      $s4, 52($sp)
    lw      $s5, 56($sp)
    lw      $s6, 60($sp)
    lw      $s7, 64($sp)
    lw      $fp, 68($sp)
    addiu   $sp, $sp, 80
    move    $v0, $zero
    jr      $ra
    nop
    .end psprecomp_callback_entry
