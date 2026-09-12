    .set noreorder
    .set noat
    .text
    .equ REC_COMPLETED_PHASE, 216
    .equ REC_ENTRY_STATUS, 224
    .equ REC_ENTRY_CAUSE, 228
    .equ REC_ENTRY_LATCH, 232
    .equ REC_COUNT0, 236
    .equ REC_DATA0, 240
    .equ REC_COUNT1, 244
    .equ REC_COUNT2, 248
    .equ REC_DATA1, 252
    .equ REC_COUNT3, 256
    .equ REC_COUNT4, 260
    .equ REC_DATA2, 264
    .equ REC_COUNT5, 268
    .equ REC_COUNT6, 272
    .equ REC_DATA3, 276
    .equ REC_FINAL_STATUS, 280
    .equ REC_FINAL_CAUSE, 284
    .equ REC_FINAL_LATCH, 288
    .macro nops64
    .rept 64
    nop
    .endr
    .endm
    .macro nops4096
    .rept 4096
    nop
    .endr
    .endm
    .globl psprecomp_systimer0_data_read_leaf
    .type psprecomp_systimer0_data_read_leaf, @function
psprecomp_systimer0_data_read_leaf:
    addu  $t7, $a0, $zero
    mfc0  $t0, $12
    sw    $t0, REC_ENTRY_STATUS($t7)
    mfc0  $t0, $13
    sw    $t0, REC_ENTRY_CAUSE($t7)
    mfic  $t0, $0
    sw    $t0, REC_ENTRY_LATCH($t7)
    lui   $t1, 0xBC50
    mfc0  $t0, $9
    sw    $t0, REC_COUNT0($t7)
    lw    $t2, 0($t1)
    sw    $t2, REC_DATA0($t7)
    mfc0  $t0, $9
    sw    $t0, REC_COUNT1($t7)
    nops64
    mfc0  $t0, $9
    sw    $t0, REC_COUNT2($t7)
    lw    $t2, 0($t1)
    sw    $t2, REC_DATA1($t7)
    mfc0  $t0, $9
    sw    $t0, REC_COUNT3($t7)
    nops4096
    mfc0  $t0, $9
    sw    $t0, REC_COUNT4($t7)
    lw    $t2, 0($t1)
    sw    $t2, REC_DATA2($t7)
    mfc0  $t0, $9
    sw    $t0, REC_COUNT5($t7)
    mfc0  $t0, $9
    sw    $t0, REC_COUNT6($t7)
    lw    $t2, 0($t1)
    sw    $t2, REC_DATA3($t7)
    mfc0  $t0, $12
    sw    $t0, REC_FINAL_STATUS($t7)
    mfc0  $t0, $13
    sw    $t0, REC_FINAL_CAUSE($t7)
    mfic  $t0, $0
    sw    $t0, REC_FINAL_LATCH($t7)
    addiu $t0, $zero, 1
    sw    $t0, REC_COMPLETED_PHASE($t7)
    jr    $ra
    nop
    .size psprecomp_systimer0_data_read_leaf, .-psprecomp_systimer0_data_read_leaf
