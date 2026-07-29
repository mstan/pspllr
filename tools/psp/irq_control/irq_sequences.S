    .set noreorder
    .set noat
    .text

    /*
     * Each leaf keeps all observations in registers while interrupts are
     * disabled, restores the exact entry value before any memory access, and
     * repeats that restore after the final MFIC. Every disabled window is
     * fixed and comparable to the reviewed PSPSDK suspend sequence.
     */
    .macro IRQ_CASE name, spacing
    .globl \name
    .type \name, @function
\name:
    .word   0x70080024        /* mfic t0,$0: entry state */
    .word   0x70000026        /* mtic zero,$0 */
    .rept   \spacing
    nop
    .endr
    .word   0x70090024        /* mfic t1,$0: disable observation */
    .word   0x70080026        /* mtic t0,$0: restore */
    .rept   \spacing
    nop
    .endr
    .word   0x700a0024        /* mfic t2,$0: restore observation */
    .word   0x70080026        /* mtic t0,$0: unconditional restore */
    .rept   20
    nop
    .endr
    .word   0x700b0024        /* mfic t3,$0: settled state */
    .word   0x70080026        /* mtic t0,$0: final exact restore */
    .rept   20
    nop
    .endr
    sw      $t0, 0($a0)
    sw      $t1, 4($a0)
    sw      $t2, 8($a0)
    sw      $t3, 12($a0)
    jr      $ra
    nop
    .size \name, .-\name
    .endm

    IRQ_CASE irq_case_0, 0
    IRQ_CASE irq_case_1, 1
    IRQ_CASE irq_case_2, 2
    IRQ_CASE irq_case_4, 4
    IRQ_CASE irq_case_8, 8
    IRQ_CASE irq_case_12, 12
    IRQ_CASE irq_case_16, 16
    IRQ_CASE irq_case_20, 20
