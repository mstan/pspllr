    .set noreorder
    .set noat
    .text

    /*
     * ABI for every sequence:
     *   a0 = Trial output
     *   a1 = aligned target word
     *   a2 = value for an intervening ordinary store
     *   a3 = value attempted by SC
     *
     * No call, branch, or stack access occurs between LL and SC.
     */

    .globl llsc_baseline
    .type llsc_baseline, @function
llsc_baseline:
    ll      $t0, 0($a1)
    sc      $a3, 0($a1)
    sw      $t0, 0($a0)
    sw      $a3, 4($a0)
    lw      $t1, 0($a1)
    sw      $t1, 8($a0)
    lw      $t1, 4($a1)
    sw      $t1, 12($a0)
    jr      $ra
    nop
    .size llsc_baseline, .-llsc_baseline

    .globl llsc_load_control
    .type llsc_load_control, @function
llsc_load_control:
    ll      $t0, 0($a1)
    lw      $t1, 4($a1)
    sc      $a3, 0($a1)
    sw      $t0, 0($a0)
    sw      $a3, 4($a0)
    lw      $t1, 0($a1)
    sw      $t1, 8($a0)
    lw      $t1, 4($a1)
    sw      $t1, 12($a0)
    jr      $ra
    nop
    .size llsc_load_control, .-llsc_load_control

    .globl llsc_same_store
    .type llsc_same_store, @function
llsc_same_store:
    ll      $t0, 0($a1)
    sw      $a2, 0($a1)
    sc      $a3, 0($a1)
    sw      $t0, 0($a0)
    sw      $a3, 4($a0)
    lw      $t1, 0($a1)
    sw      $t1, 8($a0)
    lw      $t1, 4($a1)
    sw      $t1, 12($a0)
    jr      $ra
    nop
    .size llsc_same_store, .-llsc_same_store

    .globl llsc_near_store
    .type llsc_near_store, @function
llsc_near_store:
    ll      $t0, 0($a1)
    sw      $a2, 4($a1)
    sc      $a3, 0($a1)
    sw      $t0, 0($a0)
    sw      $a3, 4($a0)
    lw      $t1, 0($a1)
    sw      $t1, 8($a0)
    lw      $t1, 4($a1)
    sw      $t1, 12($a0)
    jr      $ra
    nop
    .size llsc_near_store, .-llsc_near_store

    .globl llsc_far_store
    .type llsc_far_store, @function
llsc_far_store:
    ll      $t0, 0($a1)
    sw      $a2, 4096($a1)
    sc      $a3, 0($a1)
    sw      $t0, 0($a0)
    sw      $a3, 4($a0)
    lw      $t1, 0($a1)
    sw      $t1, 8($a0)
    lw      $t1, 4096($a1)
    sw      $t1, 12($a0)
    jr      $ra
    nop
    .size llsc_far_store, .-llsc_far_store
