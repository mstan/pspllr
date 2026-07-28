    .set noreorder
    .set noat
    .text

    /*
     * Direct control: a0=Trial, a1=target, a2=side value, a3=SC value.
     * There is no call, branch, or stack access in the LL..SC window.
     */
    .globl llsc_direct_baseline
    .type llsc_direct_baseline, @function
llsc_direct_baseline:
    ll      $t0, 0($a1)
    sc      $a3, 0($a1)
    sw      $t0, 0($a0)
    sw      $a3, 4($a0)
    lw      $t1, 0($a1)
    sw      $t1, 8($a0)
    lw      $t1, 4($a1)
    sw      $t1, 12($a0)
    sw      $zero, 16($a0)
    sw      $zero, 20($a0)
    sw      $zero, 24($a0)
    sw      $zero, 28($a0)
    sw      $zero, 32($a0)
    sw      $zero, 36($a0)
    sw      $zero, 40($a0)
    jr      $ra
    nop
    .size llsc_direct_baseline, .-llsc_direct_baseline

    /*
     * Syscall-only control. Callee-saved state and the frame are established
     * before LL. The sole LL..SC call is sceKernelGetThreadId.
     */
    .globl llsc_syscall_only
    .type llsc_syscall_only, @function
llsc_syscall_only:
    addiu   $sp, $sp, -24
    sw      $ra, 20($sp)
    sw      $s0, 16($sp)
    sw      $s1, 12($sp)
    sw      $s2, 8($sp)
    move    $s0, $a0
    move    $s1, $a1
    move    $s2, $a3
    ll      $t0, 0($s1)
    sw      $t0, 0($s0)
    jal     sceKernelGetThreadId
    nop
    sw      $v0, 16($s0)
    sc      $s2, 0($s1)
    sw      $s2, 4($s0)
    lw      $t1, 0($s1)
    sw      $t1, 8($s0)
    lw      $t1, 4($s1)
    sw      $t1, 12($s0)
    sw      $zero, 20($s0)
    sw      $zero, 24($s0)
    sw      $zero, 28($s0)
    sw      $zero, 32($s0)
    sw      $zero, 36($s0)
    sw      $zero, 40($s0)
    lw      $s2, 8($sp)
    lw      $s1, 12($sp)
    lw      $s0, 16($sp)
    lw      $ra, 20($sp)
    jr      $ra
    addiu   $sp, $sp, 24
    .size llsc_syscall_only, .-llsc_syscall_only

    /*
     * Cross-thread cases: a0=Trial, a1=target, a2=worker action,
     * a3=worker store value, and 16(sp)=SC value on entry. The sole LL..SC
     * call is cross_thread_handoff, which signals the request semaphore and
     * finitely waits for the worker's done semaphore. It records every
     * handoff status in Trial before returning.
     */
    .globl llsc_cross_handoff
    .type llsc_cross_handoff, @function
llsc_cross_handoff:
    addiu   $sp, $sp, -32
    sw      $ra, 28($sp)
    sw      $s0, 24($sp)
    sw      $s1, 20($sp)
    sw      $s2, 16($sp)
    sw      $s3, 12($sp)
    move    $s0, $a0
    move    $s1, $a1
    move    $s2, $a2
    lw      $s3, 48($sp)
    ll      $t0, 0($s1)
    sw      $t0, 0($s0)
    move    $a0, $s0
    move    $a1, $s2
    jal     cross_thread_handoff
    nop
    sw      $v0, 16($s0)
    sc      $s3, 0($s1)
    sw      $s3, 4($s0)
    lw      $t1, 0($s1)
    sw      $t1, 8($s0)
    li      $t2, 4
    bne     $s2, $t2, 1f
    nop
    lw      $t1, 4096($s1)
    b       2f
    nop
1:
    lw      $t1, 4($s1)
2:
    sw      $t1, 12($s0)
    lw      $s3, 12($sp)
    lw      $s2, 16($sp)
    lw      $s1, 20($sp)
    lw      $s0, 24($sp)
    lw      $ra, 28($sp)
    jr      $ra
    addiu   $sp, $sp, 32
    .size llsc_cross_handoff, .-llsc_cross_handoff

    /* Exact worker-side actions: a0=target and a1=worker store value. */
    .globl worker_action_control
    .type worker_action_control, @function
worker_action_control:
    addu    $v0, $zero, $zero
    jr      $ra
    nop
    .size worker_action_control, .-worker_action_control

    .globl worker_action_load
    .type worker_action_load, @function
worker_action_load:
    lw      $v0, 0($a0)
    jr      $ra
    nop
    .size worker_action_load, .-worker_action_load

    .globl worker_action_same_store
    .type worker_action_same_store, @function
worker_action_same_store:
    sw      $a1, 0($a0)
    move    $v0, $a1
    jr      $ra
    nop
    .size worker_action_same_store, .-worker_action_same_store

    .globl worker_action_near_store
    .type worker_action_near_store, @function
worker_action_near_store:
    sw      $a1, 4($a0)
    move    $v0, $a1
    jr      $ra
    nop
    .size worker_action_near_store, .-worker_action_near_store

    .globl worker_action_far_store
    .type worker_action_far_store, @function
worker_action_far_store:
    sw      $a1, 4096($a0)
    move    $v0, $a1
    jr      $ra
    nop
    .size worker_action_far_store, .-worker_action_far_store
