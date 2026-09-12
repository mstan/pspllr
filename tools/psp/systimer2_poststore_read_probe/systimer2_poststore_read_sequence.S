    .set noreorder
    .set noat
    .text
    .equ REC_COMPLETED_PHASE, 216
    .equ REC_ENTRY_STATUS, 224
    .equ REC_ENTRY_CAUSE, 228
    .equ REC_ENTRY_LATCH, 232
    .equ REC_SNAPSHOT_DATA, 236
    .equ REC_SNAPSHOT_NUMERATOR, 240
    .equ REC_SNAPSHOT_DENOMINATOR, 244
    .equ REC_POSTSTORE_DATA, 248
    .equ REC_RESTORE_DATA_READBACK, 252
    .equ REC_RESTORE_NUMERATOR_READBACK, 256
    .equ REC_RESTORE_DENOMINATOR_READBACK, 260
    .equ REC_FINAL_DATA, 264
    .equ REC_FINAL_STATUS, 268
    .equ REC_FINAL_CAUSE, 272
    .equ REC_FINAL_LATCH, 276
    .globl psprecomp_systimer2_poststore_read_leaf
    .type psprecomp_systimer2_poststore_read_leaf, @function
psprecomp_systimer2_poststore_read_leaf:
    addu  $t7, $a0, $zero
    mfc0  $t0, $12
    sw    $t0, REC_ENTRY_STATUS($t7)
    mfc0  $t0, $13
    sw    $t0, REC_ENTRY_CAUSE($t7)
    mfic  $t0, $0
    sw    $t0, REC_ENTRY_LATCH($t7)
    lui   $t1, 0xBC50
    addiu $t1, $t1, 0x20
    lw    $t2, 0($t1)
    sw    $t2, REC_SNAPSHOT_DATA($t7)
    lw    $t2, 8($t1)
    sw    $t2, REC_SNAPSHOT_NUMERATOR($t7)
    lw    $t2, 12($t1)
    sw    $t2, REC_SNAPSHOT_DENOMINATOR($t7)
    lui   $t2, 0x8000
    sw    $t2, 0($t1)
    addiu $t2, $zero, -1
    sw    $t2, 8($t1)
    sw    $t2, 12($t1)
    lw    $t2, 0($t1)
    sw    $t2, REC_POSTSTORE_DATA($t7)
    lw    $t2, REC_SNAPSHOT_DATA($t7)
    sw    $t2, 0($t1)
    lw    $t3, 0($t1)
    sw    $t3, REC_RESTORE_DATA_READBACK($t7)
    lw    $t2, REC_SNAPSHOT_NUMERATOR($t7)
    sw    $t2, 8($t1)
    lw    $t3, 8($t1)
    sw    $t3, REC_RESTORE_NUMERATOR_READBACK($t7)
    lw    $t2, REC_SNAPSHOT_DENOMINATOR($t7)
    sw    $t2, 12($t1)
    lw    $t3, 12($t1)
    sw    $t3, REC_RESTORE_DENOMINATOR_READBACK($t7)
    lw    $t2, 0($t1)
    sw    $t2, REC_FINAL_DATA($t7)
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
    .size psprecomp_systimer2_poststore_read_leaf, .-psprecomp_systimer2_poststore_read_leaf