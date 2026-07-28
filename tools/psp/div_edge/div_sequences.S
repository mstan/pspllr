    .set noreorder
    .set noat
    .text

    /*
     * Pinned MIPS EABI for all three exact leaves:
     *   a0 = output {HI, LO}
     *   a1 = numerator
     *   a2 = denominator
     *   a3 = initial HI
     *   t0 = initial LO (fifth argument under the pinned MIPS EABI)
     *
     * The instruction under test is encoded with .word so the assembler
     * cannot substitute a divide-by-zero or overflow pseudo-instruction
     * sequence.
     */

    .globl div_edge_signed
    .type div_edge_signed, @function
div_edge_signed:
    mthi    $a3
    mtlo    $t0
    .word   0x00a6001a        /* div $a1, $a2 */
    nop
    mflo    $t2
    mfhi    $t1
    sw      $t1, 0($a0)
    sw      $t2, 4($a0)
    jr      $ra
    nop
    .size div_edge_signed, .-div_edge_signed

    .globl div_edge_unsigned
    .type div_edge_unsigned, @function
div_edge_unsigned:
    mthi    $a3
    mtlo    $t0
    .word   0x00a6001b        /* divu $a1, $a2 */
    nop
    mflo    $t2
    mfhi    $t1
    sw      $t1, 0($a0)
    sw      $t2, 4($a0)
    jr      $ra
    nop
    .size div_edge_unsigned, .-div_edge_unsigned

    .globl div_edge_roundtrip
    .type div_edge_roundtrip, @function
div_edge_roundtrip:
    mthi    $a3
    mtlo    $t0
    nop                         /* reviewed no-DIV operation slot */
    nop                         /* same reviewed post-operation spacing */
    mflo    $t2
    mfhi    $t1
    sw      $t1, 0($a0)
    sw      $t2, 4($a0)
    jr      $ra
    nop
    .size div_edge_roundtrip, .-div_edge_roundtrip
