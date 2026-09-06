    .set noreorder
    .set noat
    .text

    /*
     * This is the one reached reboot transformation, expressed as an exact
     * read-modify-write: Status := entry_status & 0xffbffff9.  It never
     * fabricates a Status word or tries a per-bit sweep.  All observations
     * remain in registers until the original Status value has been restored
     * twice; the NOPs are explicit hazards, not timing measurements.
     */
    .globl cp0_status_reboot_mask_case
    .type cp0_status_reboot_mask_case, @function
cp0_status_reboot_mask_case:
    .word 0x40086000          /* mfc0 t0,$12: entry Status */
    lui   $t1, 0xffbf
    ori   $t1, $t1, 0xfff9
    and   $t1, $t0, $t1       /* requested = entry & 0xffbffff9 */
    .word 0x40896000          /* mtc0 t1,$12 */
    nop
    nop
    nop
    nop
    .word 0x400a6000          /* mfc0 t2,$12: post-mask Status */
    .word 0x40886000          /* mtc0 t0,$12: exact restore */
    nop
    nop
    nop
    nop
    .word 0x400b6000          /* mfc0 t3,$12: post-restore Status */
    .word 0x40886000          /* mtc0 t0,$12: final exact restore */
    nop
    nop
    nop
    nop
    sw    $t0, 0($a0)
    sw    $t1, 4($a0)
    sw    $t2, 8($a0)
    sw    $t3, 12($a0)
    jr    $ra
    nop
    .size cp0_status_reboot_mask_case, .-cp0_status_reboot_mask_case
