    .set noreorder
    .set noat
    .text
    .equ REC_COMPLETED_PHASE, 216
    .equ REC_ENTRY_STATUS, 224
    .equ REC_ENTRY_CAUSE, 228
    .equ REC_ENTRY_LATCH, 232
    .equ REC_ORIGINAL_0, 236
    .equ REC_ORIGINAL_8, 240
    .equ REC_ORIGINAL_C, 244
    .equ REC_STORED_0, 248
    .equ REC_STORED_8, 252
    .equ REC_STORED_C, 256
    .equ REC_POST_STORE_0, 260
    .equ REC_RESTORE_ATTEMPT_0, 264
    .equ REC_RESTORE_READBACK_0, 268
    .equ REC_RESTORE_ATTEMPT_8, 272
    .equ REC_RESTORE_READBACK_8, 276
    .equ REC_RESTORE_ATTEMPT_C, 280
    .equ REC_RESTORE_READBACK_C, 284
    .equ REC_POST_RESTORE_0, 288
    .equ REC_POST_RESTORE_8, 292
    .equ REC_POST_RESTORE_C, 296
    .equ REC_FINAL_STATUS, 300
    .equ REC_FINAL_CAUSE, 304
    .equ REC_FINAL_LATCH, 308
    .globl psprecomp_systimer0_poststore_read_leaf
    .type psprecomp_systimer0_poststore_read_leaf, @function
psprecomp_systimer0_poststore_read_leaf:
    addu  $t7, $a0, $zero
    mfc0  $t0, $12
    sw    $t0, REC_ENTRY_STATUS($t7)
    mfc0  $t0, $13
    sw    $t0, REC_ENTRY_CAUSE($t7)
    mfic  $t0, $0
    sw    $t0, REC_ENTRY_LATCH($t7)
    lui   $t1, 0xBC50
    lw    $t4, 0($t1)
    sw    $t4, REC_ORIGINAL_0($t7)
    lw    $t5, 8($t1)
    sw    $t5, REC_ORIGINAL_8($t7)
    lw    $t6, 12($t1)
    sw    $t6, REC_ORIGINAL_C($t7)
    lui   $t3, 0x8000
    sw    $t3, REC_STORED_0($t7)
    addiu $t2, $zero, -1
    sw    $t2, REC_STORED_8($t7)
    sw    $t2, REC_STORED_C($t7)
    sw    $t3, 0($t1)
    sw    $t2, 8($t1)
    sw    $t2, 12($t1)
    lw    $t2, 0($t1)
    sw    $t2, REC_POST_STORE_0($t7)
    sw    $t4, 0($t1)
    sw    $t4, REC_RESTORE_ATTEMPT_0($t7)
    lw    $t2, 0($t1)
    sw    $t2, REC_RESTORE_READBACK_0($t7)
    sw    $t5, 8($t1)
    sw    $t5, REC_RESTORE_ATTEMPT_8($t7)
    lw    $t2, 8($t1)
    sw    $t2, REC_RESTORE_READBACK_8($t7)
    sw    $t6, 12($t1)
    sw    $t6, REC_RESTORE_ATTEMPT_C($t7)
    lw    $t2, 12($t1)
    sw    $t2, REC_RESTORE_READBACK_C($t7)
    lw    $t2, 0($t1)
    sw    $t2, REC_POST_RESTORE_0($t7)
    lw    $t2, 8($t1)
    sw    $t2, REC_POST_RESTORE_8($t7)
    lw    $t2, 12($t1)
    sw    $t2, REC_POST_RESTORE_C($t7)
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
    .size psprecomp_systimer0_poststore_read_leaf, .-psprecomp_systimer0_poststore_read_leaf
