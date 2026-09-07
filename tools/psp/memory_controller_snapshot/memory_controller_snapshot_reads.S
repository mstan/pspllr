.set noreorder
.set noat
.text
.align 2
.globl psprecomp_memory_controller_snapshot_read
.ent psprecomp_memory_controller_snapshot_read
psprecomp_memory_controller_snapshot_read:
    sw      $a1, 0($a0)

    lui     $t0, 0xBC10
    ori     $t0, $t0, 0x0040
    lw      $t1, 0($t0)
    sw      $t0, 4($a0)
    sw      $t1, 8($a0)

    lui     $t0, 0xBC00
    lw      $t1, 0($t0)
    sw      $t0, 12($a0)
    sw      $t1, 16($a0)

    addiu   $t2, $t0, 4
    lw      $t1, 4($t0)
    sw      $t2, 20($a0)
    sw      $t1, 24($a0)

    addiu   $t2, $t0, 8
    lw      $t1, 8($t0)
    sw      $t2, 28($a0)
    sw      $t1, 32($a0)

    addiu   $t2, $t0, 12
    lw      $t1, 12($t0)
    sw      $t2, 36($a0)
    sw      $t1, 40($a0)

    addiu   $t2, $t0, 0x30
    lw      $t1, 0x30($t0)
    sw      $t2, 44($a0)
    sw      $t1, 48($a0)

    addiu   $t2, $t0, 0x34
    lw      $t1, 0x34($t0)
    sw      $t2, 52($a0)
    sw      $t1, 56($a0)

    addiu   $t2, $t0, 0x38
    lw      $t1, 0x38($t0)
    sw      $t2, 60($a0)
    sw      $t1, 64($a0)

    addiu   $t2, $t0, 0x3C
    lw      $t1, 0x3C($t0)
    sw      $t2, 68($a0)
    sw      $t1, 72($a0)

    addiu   $t2, $t0, 0x40
    lw      $t1, 0x40($t0)
    sw      $t2, 76($a0)
    sw      $t1, 80($a0)

    addiu   $t2, $t0, 0x44
    lw      $t1, 0x44($t0)
    sw      $t2, 84($a0)
    sw      $t1, 88($a0)

    addiu   $t2, $t0, 0x48
    lw      $t1, 0x48($t0)
    sw      $t2, 92($a0)
    sw      $t1, 96($a0)

    jr      $ra
    nop
.end psprecomp_memory_controller_snapshot_read
