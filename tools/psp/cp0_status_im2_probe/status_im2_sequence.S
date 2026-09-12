    .set noreorder
    .set noat
    .text
    .equ REC_PHASE, 148
    .equ REC_FATAL, 152
    .equ REC_ENTRY_IRQ, 156
    .equ REC_ENTRY_STATUS, 160
    .equ REC_ENTRY_CAUSE, 164
    .equ REC_ENTRY_COUNT, 168
    .equ REC_REQUESTED, 172
    .equ REC_OBS_STATUS_0, 176
    .equ REC_OBS_CAUSE_0, 180
    .equ REC_OBS_COUNT_0, 184
    .equ REC_OBS_STATUS_4, 188
    .equ REC_OBS_CAUSE_4, 192
    .equ REC_OBS_COUNT_4, 196
    .equ REC_RESTORE_STATUS, 200
    .equ REC_RESTORE_CAUSE, 204
    .equ REC_RESTORE_COUNT, 208
    .equ REC_FINAL_IRQ, 212
    .equ REC_FINAL_STATUS, 216
    .equ REC_FINAL_CAUSE, 220
    .equ REC_FINAL_COUNT, 224
    .macro four_nops
    nop
    nop
    nop
    nop
    .endm
    .globl cp0_status_im2_probe_leaf
    .type cp0_status_im2_probe_leaf, @function
cp0_status_im2_probe_leaf:
    addiu $sp,$sp,-24
    sw $s0,0($sp); sw $s1,4($sp); sw $s2,8($sp); sw $s3,12($sp); sw $s4,16($sp); sw $s5,20($sp)
    addu $s5,$a0,$zero
    mfic $s0,$0
    sw $s0,REC_ENTRY_IRQ($s5)
    sltiu $t0,$s0,2
    beq $t0,$zero,invalid_latch
    nop
    mtic $zero,$0
    mfc0 $s1,$12; mfc0 $s2,$13; mfc0 $s3,$9
    sw $s1,REC_ENTRY_STATUS($s5); sw $s2,REC_ENTRY_CAUSE($s5); sw $s3,REC_ENTRY_COUNT($s5)
    andi $t0,$s2,0xff00
    bne $t0,$zero,pending_exit
    nop
    ori $s4,$s1,0x0200
    sw $s4,REC_REQUESTED($s5)
    mtc0 $s4,$12
    mfc0 $t0,$12; sw $t0,REC_OBS_STATUS_0($s5)
    mfc0 $t1,$13; sw $t1,REC_OBS_CAUSE_0($s5)
    mfc0 $t2,$9; sw $t2,REC_OBS_COUNT_0($s5)
    four_nops
    mfc0 $t0,$12; sw $t0,REC_OBS_STATUS_4($s5)
    mfc0 $t1,$13; sw $t1,REC_OBS_CAUSE_4($s5)
    mfc0 $t2,$9; sw $t2,REC_OBS_COUNT_4($s5)
    addiu $t0,$zero,1; sw $t0,REC_PHASE($s5)
    mtc0 $s1,$12
    four_nops
    mfc0 $t0,$12; sw $t0,REC_RESTORE_STATUS($s5)
    mfc0 $t1,$13; sw $t1,REC_RESTORE_CAUSE($s5)
    mfc0 $t2,$9; sw $t2,REC_RESTORE_COUNT($s5)
    addiu $t0,$zero,2; sw $t0,REC_PHASE($s5)
    b finish
    nop
pending_exit:
    addiu $t0,$zero,2; sw $t0,REC_FATAL($s5)
    b finish
    nop
invalid_latch:
    addiu $t0,$zero,1; sw $t0,REC_FATAL($s5)
    b invalid_latch_finish
    nop
finish:
    mtic $s0,$0
    mfic $t0,$0; sw $t0,REC_FINAL_IRQ($s5)
    mfc0 $t1,$12; sw $t1,REC_FINAL_STATUS($s5)
    mfc0 $t2,$13; sw $t2,REC_FINAL_CAUSE($s5)
    mfc0 $t3,$9; sw $t3,REC_FINAL_COUNT($s5)
    addiu $t0,$zero,3; sw $t0,REC_PHASE($s5)
    b leaf_return
    nop
invalid_latch_finish:
    sw $s0,REC_FINAL_IRQ($s5)
    mfc0 $t1,$12; sw $t1,REC_FINAL_STATUS($s5)
    mfc0 $t2,$13; sw $t2,REC_FINAL_CAUSE($s5)
    mfc0 $t3,$9; sw $t3,REC_FINAL_COUNT($s5)
    addiu $t0,$zero,3; sw $t0,REC_PHASE($s5)
leaf_return:
    lw $s0,0($sp); lw $s1,4($sp); lw $s2,8($sp); lw $s3,12($sp); lw $s4,16($sp); lw $s5,20($sp)
    addiu $sp,$sp,24
    jr $ra
    nop
    .size cp0_status_im2_probe_leaf, .-cp0_status_im2_probe_leaf
