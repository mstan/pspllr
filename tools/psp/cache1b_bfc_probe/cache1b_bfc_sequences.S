/*
 * CACHE1B BFC probe leaf.
 *
 * One function, called as psprecomp_cache1b_bfc_leaf(row_uncached_pointer).
 * The argument is the K1 (uncached) alias of one Cache1bBfcRow.  The leaf:
 *   - uses no stack, makes no call, executes no LL/SC,
 *   - performs no load or store through any BFC address,
 *   - performs exactly one cache operation on a BFC address: the measured word
 *     0xBC9BFFC0 (cache 0x1B,-64($a0)) with $a0 = 0xBFC00A40,
 *   - routes every exit through the single restore block.
 *
 * Register assignment (all caller-saved; no callee-saved register is touched,
 * so no stack frame is required):
 *   $t0  row pointer (K1); base of every row load and store
 *   $t1  A, the owned K0 line P+0x0A00      (rA: base of every cache 0x10)
 *   $t2  B, the owned K0 line P+0x2A00      (rB)
 *   $t3  A through the K1 alias
 *   $t4  B through the K1 alias
 *   $t5  interrupt latch sampled at entry
 *   $t6  CP0 TagLo sampled at entry
 *   $t7  CP0 TagHi sampled at entry
 *   $t8  accumulated stage flags
 *   $t9  saved $ra
 *   $at $v0 $v1 $a1 $a2 $a3   scratch
 *   $a0  holds a BFC value only across the lui/ori/target/sync window
 *
 * Every CP0, MTIC/MFIC and CACHE instruction is emitted as an explicit .word
 * with the mnemonic in a comment so that the encoding does not depend on the
 * assembler version.  The static inspector checks the exact linked words.
 */

#include "cache1b_bfc_layout.h"

    .set noreorder
    .set noat
    .text
    .align 2

/* Accumulate one stage bit and publish it immediately so that a leaf that
 * never returns still leaves an inspectable partial row. */
    .macro c1b_flag bit
    .if (\bit) > 0xFFFF
    lui     $at, ((\bit) >> 16)
    or      $t8, $t8, $at
    .else
    ori     $t8, $t8, \bit
    .endif
    sw      $t8, C1B_ROW_STAGE_FLAGS($t0)
    .endm

/* Informational observation bit; read-modify-write through the K1 row. */
    .macro c1b_obs bit
    lw      $at, C1B_ROW_OBSERVATION_FLAGS($t0)
    nop
    ori     $at, $at, \bit
    sw      $at, C1B_ROW_OBSERVATION_FLAGS($t0)
    .endm

/* Sample Status, Cause and the interrupt latch into three row words. */
    .macro c1b_observe status_off, cause_off, latch_off
    .word   0x40026000            /* mfc0 $v0,Status  (CP0 reg 12) */
    nop
    nop
    nop
    sw      $v0, \status_off($t0)
    .word   0x40026800            /* mfc0 $v0,Cause   (CP0 reg 13) */
    nop
    nop
    nop
    sw      $v0, \cause_off($t0)
    .word   0x70020024            /* mfic $v0,$0 */
    nop
    nop
    nop
    sw      $v0, \latch_off($t0)
    .endm

/* Index Load Tag D on the owned line A: way 0 lands in TagLo, way 1 in TagHi. */
    .macro c1b_read_tags tag0_off, tag1_off
    .word   0xBD300000            /* cache 0x10,0($t1) */
    nop
    nop
    nop
    .word   0x4002E000            /* mfc0 $v0,TagLo   (CP0 reg 28) */
    .word   0x4003E800            /* mfc0 $v1,TagHi   (CP0 reg 29) */
    nop
    nop
    nop
    sw      $v0, \tag0_off($t0)
    sw      $v1, \tag1_off($t0)
    .endm

/* state = (tag >> 19) & 3 ; line = ((tag & 0x7FFFF) << 13) | set index bits. */
    .macro c1b_store_decoded tag_off, state_off, line_off
    lw      $v0, \tag_off($t0)
    nop
    srl     $a1, $v0, C1B_TAG_STATE_SHIFT
    andi    $a1, $a1, C1B_TAG_STATE_MASK
    sll     $a2, $v0, C1B_TAG_ADDRESS_SHIFT
    ori     $a2, $a2, C1B_SET_INDEX_BITS
    sw      $a1, \state_off($t0)
    sw      $a2, \line_off($t0)
    .endm

/* A resident way must decode to owned Main RAM; anything else is fatal. */
    .macro c1b_check_resident state_off, line_off, fail_label
    lw      $a1, \state_off($t0)
    lw      $a2, \line_off($t0)
    nop
    beqz    $a1, 8f
    nop
    lui     $at, (C1B_PHYS_MASK >> 16)
    ori     $at, $at, (C1B_PHYS_MASK & 0xFFFF)
    and     $v0, $a2, $at
    lui     $at, (C1B_MAIN_RAM_PHYS_LOW >> 16)
    sltu    $v1, $v0, $at
    bnez    $v1, \fail_label
    nop
    lui     $at, (C1B_MAIN_RAM_PHYS_HIGH >> 16)
    sltu    $v1, $v0, $at
    beqz    $v1, \fail_label
    nop
    srl     $v1, $a2, C1B_SEGMENT_SHIFT
    beqz    $v1, 8f
    nop
    addiu   $at, $zero, C1B_SEGMENT_K0
    bne     $v1, $at, \fail_label
    nop
8:
    .endm

/* Copy one 16-word line payload out of the row into memory at \dst. */
    .macro c1b_copy_from_row row_off, dst
    addiu   $a1, $t0, \row_off
    or      $a2, \dst, $zero
    addiu   $a3, $zero, C1B_LINE_WORDS
1:
    lw      $at, 0($a1)
    nop
    sw      $at, 0($a2)
    addiu   $a1, $a1, 4
    addiu   $a2, $a2, 4
    addiu   $a3, $a3, -1
    bnez    $a3, 1b
    nop
    .endm

/* Copy one 16-word line from memory at \src into the row. */
    .macro c1b_copy_to_row src, row_off
    or      $a1, \src, $zero
    addiu   $a2, $t0, \row_off
    addiu   $a3, $zero, C1B_LINE_WORDS
1:
    lw      $at, 0($a1)
    nop
    sw      $at, 0($a2)
    addiu   $a1, $a1, 4
    addiu   $a2, $a2, 4
    addiu   $a3, $a3, -1
    bnez    $a3, 1b
    nop
    .endm

    .globl psprecomp_cache1b_bfc_leaf_start
    .globl psprecomp_cache1b_bfc_leaf_end
    .globl psprecomp_cache1b_bfc_leaf
    .type psprecomp_cache1b_bfc_leaf, @function
psprecomp_cache1b_bfc_leaf_start:
psprecomp_cache1b_bfc_leaf:
    or      $t9, $ra, $zero
    or      $t0, $a0, $zero
    or      $a0, $zero, $zero
    lw      $t1, C1B_ROW_A_CACHED($t0)
    lw      $t2, C1B_ROW_B_CACHED($t0)
    lw      $t3, C1B_ROW_A_UNCACHED($t0)
    lw      $t4, C1B_ROW_B_UNCACHED($t0)
    or      $t8, $zero, $zero
    sw      $t8, C1B_ROW_STAGE_FLAGS($t0)
    sw      $zero, C1B_ROW_OBSERVATION_FLAGS($t0)
    sw      $zero, C1B_ROW_FATAL_STAGE($t0)
    sw      $zero, C1B_ROW_PRE_ORDER($t0)
    sw      $zero, C1B_ROW_POST_SAME_AS_PRE($t0)

    /* ---- step 1: latch, saved tags, Config/Status/Cause, preconditions. */
    .word   0x70020024            /* mfic $v0,$0 */
    nop
    nop
    nop
    or      $t5, $v0, $zero
    sw      $t5, C1B_ROW_ENTRY_LATCH($t0)
    c1b_flag C1B_STAGE_ENTRY_SAMPLED
    .word   0x70000026            /* mtic $zero,$0 */
    nop
    nop
    nop
    .word   0x70030024            /* mfic $v1,$0 */
    nop
    nop
    nop
    sw      $v1, C1B_ROW_DISABLED_LATCH($t0)
    c1b_flag C1B_STAGE_LATCH_SUSPENDED
    .word   0x400EE000            /* mfc0 $t6,TagLo */
    .word   0x400FE800            /* mfc0 $t7,TagHi */
    nop
    nop
    nop
    sw      $t6, C1B_ROW_SAVED_TAGLO($t0)
    sw      $t7, C1B_ROW_SAVED_TAGHI($t0)
    .word   0x40028000            /* mfc0 $v0,Config  (CP0 reg 16) */
    nop
    nop
    nop
    sw      $v0, C1B_ROW_CONFIG($t0)
    or      $a3, $v0, $zero
    .word   0x40026000            /* mfc0 $v0,Status */
    nop
    nop
    nop
    sw      $v0, C1B_ROW_STATUS_ENTRY($t0)
    .word   0x40026800            /* mfc0 $v0,Cause */
    nop
    nop
    nop
    sw      $v0, C1B_ROW_CAUSE_ENTRY($t0)

    addiu   $at, $zero, C1B_EXPECTED_ENTRY_LATCH
    bne     $t5, $at, .Lfatal_entry_latch
    nop
    bnez    $v1, .Lfatal_disabled_latch
    nop
    ori     $at, $zero, C1B_EXPECTED_CONFIG
    bne     $a3, $at, .Lfatal_config
    nop
    c1b_flag C1B_STAGE_PRECONDITIONS_OK

    /* ---- step 2: initial tag scan; reject foreign residents. */
    c1b_read_tags C1B_ROW_INITIAL_TAG_WAY0, C1B_ROW_INITIAL_TAG_WAY1
    c1b_flag C1B_STAGE_INITIAL_TAGS
    c1b_store_decoded C1B_ROW_INITIAL_TAG_WAY0, C1B_ROW_INITIAL_STATE_WAY0, C1B_ROW_INITIAL_LINE_WAY0
    c1b_store_decoded C1B_ROW_INITIAL_TAG_WAY1, C1B_ROW_INITIAL_STATE_WAY1, C1B_ROW_INITIAL_LINE_WAY1

    lw      $a1, C1B_ROW_INITIAL_STATE_WAY0($t0)
    nop
    beqz    $a1, .Linitial_way0_free
    nop
    c1b_obs C1B_OBS_INITIAL_WAY0_RESIDENT
.Linitial_way0_free:
    lw      $a1, C1B_ROW_INITIAL_STATE_WAY1($t0)
    nop
    beqz    $a1, .Linitial_way1_free
    nop
    c1b_obs C1B_OBS_INITIAL_WAY1_RESIDENT
.Linitial_way1_free:
    c1b_check_resident C1B_ROW_INITIAL_STATE_WAY0, C1B_ROW_INITIAL_LINE_WAY0, .Lfatal_foreign_resident
    c1b_check_resident C1B_ROW_INITIAL_STATE_WAY1, C1B_ROW_INITIAL_LINE_WAY1, .Lfatal_foreign_resident
    c1b_flag C1B_STAGE_INITIAL_TAGS_OK

    /* ---- step 3: seed backing through K1, then dirty both lines through K0. */
    c1b_copy_from_row C1B_ROW_SEED_A, $t3
    c1b_copy_from_row C1B_ROW_SEED_B, $t4
    sync
    c1b_flag C1B_STAGE_SEEDED
    c1b_copy_from_row C1B_ROW_DIRTY_A, $t1
    c1b_copy_from_row C1B_ROW_DIRTY_B, $t2
    sync
    c1b_flag C1B_STAGE_DIRTIED

    /* ---- step 4: pre-target tag read; both ways must be exactly {A,B}. */
    c1b_read_tags C1B_ROW_PRE_TAG_WAY0, C1B_ROW_PRE_TAG_WAY1
    c1b_flag C1B_STAGE_PRE_TAGS
    c1b_store_decoded C1B_ROW_PRE_TAG_WAY0, C1B_ROW_PRE_STATE_WAY0, C1B_ROW_PRE_LINE_WAY0
    c1b_store_decoded C1B_ROW_PRE_TAG_WAY1, C1B_ROW_PRE_STATE_WAY1, C1B_ROW_PRE_LINE_WAY1

    lw      $a1, C1B_ROW_PRE_STATE_WAY0($t0)
    nop
    beqz    $a1, .Lfatal_pre_target
    nop
    lw      $a1, C1B_ROW_PRE_STATE_WAY1($t0)
    nop
    beqz    $a1, .Lfatal_pre_target
    nop

    lui     $at, (C1B_LINE_ADDRESS_MASK >> 16)
    ori     $at, $at, (C1B_LINE_ADDRESS_MASK & 0xFFFF)
    and     $v0, $t1, $at
    and     $v1, $t2, $at
    lw      $a1, C1B_ROW_PRE_LINE_WAY0($t0)
    lw      $a2, C1B_ROW_PRE_LINE_WAY1($t0)
    nop
    /* ok = (l0 == A && l1 == B) || (l0 == B && l1 == A) */
    bne     $a1, $v0, .Lpre_order_swapped
    nop
    bne     $a2, $v1, .Lfatal_pre_target
    nop
    addiu   $a3, $zero, C1B_PRE_ORDER_A_THEN_B
    b       .Lpre_order_done
    nop
.Lpre_order_swapped:
    bne     $a1, $v1, .Lfatal_pre_target
    nop
    bne     $a2, $v0, .Lfatal_pre_target
    nop
    addiu   $a3, $zero, C1B_PRE_ORDER_B_THEN_A
    c1b_obs C1B_OBS_PRE_ORDER_SWAPPED
.Lpre_order_done:
    sw      $a3, C1B_ROW_PRE_ORDER($t0)
    c1b_flag C1B_STAGE_PRE_TAGS_OK

    /* ---- step 5: backing snapshot through K1; expected to still be the seeds. */
    c1b_copy_to_row $t3, C1B_ROW_BEFORE_A
    c1b_copy_to_row $t4, C1B_ROW_BEFORE_B
    c1b_flag C1B_STAGE_BEFORE_SNAPSHOT

    /* ---- step 6: zero the target tag registers and execute the measured word. */
    .word   0x4080E000            /* mtc0 $zero,TagLo */
    .word   0x4080E800            /* mtc0 $zero,TagHi */
    nop
    nop
    nop
    c1b_flag C1B_STAGE_TAGS_ZEROED
    c1b_observe C1B_ROW_PRE_TARGET_STATUS, C1B_ROW_PRE_TARGET_CAUSE, C1B_ROW_PRE_TARGET_LATCH
    lui     $a0, C1B_TARGET_A0_HI
    ori     $a0, $a0, C1B_TARGET_A0_LO
    .word   0xBC9BFFC0            /* cache 0x1B,-64($a0) : the measured word */
    sync
    or      $a0, $zero, $zero
    sw      $a0, C1B_ROW_A0_AFTER_TARGET($t0)
    c1b_flag C1B_STAGE_TARGET_EXECUTED
    c1b_observe C1B_ROW_POST_TARGET_STATUS, C1B_ROW_POST_TARGET_CAUSE, C1B_ROW_POST_TARGET_LATCH
    .word   0x4002E000            /* mfc0 $v0,TagLo */
    .word   0x4003E800            /* mfc0 $v1,TagHi */
    nop
    nop
    nop
    sw      $v0, C1B_ROW_POST_TARGET_CP0_TAGLO($t0)
    sw      $v1, C1B_ROW_POST_TARGET_CP0_TAGHI($t0)

    /* ---- step 7: post-target tags before any refill, then the K1 snapshot. */
    c1b_read_tags C1B_ROW_POST_TAG_WAY0, C1B_ROW_POST_TAG_WAY1
    c1b_flag C1B_STAGE_POST_TAGS
    c1b_store_decoded C1B_ROW_POST_TAG_WAY0, C1B_ROW_POST_STATE_WAY0, C1B_ROW_POST_LINE_WAY0
    c1b_store_decoded C1B_ROW_POST_TAG_WAY1, C1B_ROW_POST_STATE_WAY1, C1B_ROW_POST_LINE_WAY1

    lw      $a1, C1B_ROW_PRE_TAG_WAY0($t0)
    lw      $a2, C1B_ROW_POST_TAG_WAY0($t0)
    lw      $v0, C1B_ROW_PRE_TAG_WAY1($t0)
    lw      $v1, C1B_ROW_POST_TAG_WAY1($t0)
    addiu   $a3, $zero, 0
    bne     $a1, $a2, .Lpost_tag_diff
    nop
    bne     $v0, $v1, .Lpost_tag_diff
    nop
    addiu   $a3, $zero, 1
.Lpost_tag_diff:
    sw      $a3, C1B_ROW_POST_SAME_AS_PRE($t0)

    c1b_copy_to_row $t3, C1B_ROW_AFTER_A
    c1b_copy_to_row $t4, C1B_ROW_AFTER_B
    c1b_flag C1B_STAGE_AFTER_SNAPSHOT

    /* Cached peer reads only while the set is still exactly {A,B}; never
     * refill or evict a set whose contents we no longer recognise. */
    lw      $a1, C1B_ROW_POST_STATE_WAY0($t0)
    nop
    beqz    $a1, .Lskip_cached_final
    nop
    lw      $a1, C1B_ROW_POST_STATE_WAY1($t0)
    nop
    beqz    $a1, .Lskip_cached_final
    nop
    lui     $at, (C1B_LINE_ADDRESS_MASK >> 16)
    ori     $at, $at, (C1B_LINE_ADDRESS_MASK & 0xFFFF)
    and     $v0, $t1, $at
    and     $v1, $t2, $at
    lw      $a1, C1B_ROW_POST_LINE_WAY0($t0)
    lw      $a2, C1B_ROW_POST_LINE_WAY1($t0)
    nop
    bne     $a1, $v0, .Lpost_try_swapped
    nop
    beq     $a2, $v1, .Ldo_cached_final
    nop
    b       .Lskip_cached_final
    nop
.Lpost_try_swapped:
    bne     $a1, $v1, .Lskip_cached_final
    nop
    bne     $a2, $v0, .Lskip_cached_final
    nop
.Ldo_cached_final:
    c1b_copy_to_row $t1, C1B_ROW_CACHED_FINAL_A
    c1b_copy_to_row $t2, C1B_ROW_CACHED_FINAL_B
    c1b_flag C1B_STAGE_CACHED_FINAL
    b       .Lcleanup
    nop
.Lskip_cached_final:
    c1b_obs C1B_OBS_CACHED_FINAL_SKIPPED

    /* ---- step 8: hit writeback-invalidate on the two owned lines only. */
.Lcleanup:
    .word   0xBD3B0000            /* cache 0x1B,0($t1) */
    .word   0xBD5B0000            /* cache 0x1B,0($t2) */
    sync
    c1b_flag C1B_STAGE_CLEANUP
    c1b_copy_to_row $t3, C1B_ROW_CLEANUP_A
    c1b_copy_to_row $t4, C1B_ROW_CLEANUP_B
    c1b_flag C1B_STAGE_CLEANUP_SNAPSHOT
    c1b_read_tags C1B_ROW_FINAL_TAG_WAY0, C1B_ROW_FINAL_TAG_WAY1
    c1b_store_decoded C1B_ROW_FINAL_TAG_WAY0, C1B_ROW_FINAL_STATE_WAY0, C1B_ROW_FINAL_LINE_WAY0
    c1b_store_decoded C1B_ROW_FINAL_TAG_WAY1, C1B_ROW_FINAL_STATE_WAY1, C1B_ROW_FINAL_LINE_WAY1
    c1b_flag C1B_STAGE_FINAL_TAGS
    b       .Lrestore
    nop

.Lfatal_entry_latch:
    addiu   $at, $zero, C1B_FATAL_ENTRY_LATCH
    sw      $at, C1B_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_disabled_latch:
    addiu   $at, $zero, C1B_FATAL_DISABLED_LATCH
    sw      $at, C1B_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_config:
    addiu   $at, $zero, C1B_FATAL_CONFIG
    sw      $at, C1B_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_foreign_resident:
    addiu   $at, $zero, C1B_FATAL_FOREIGN_RESIDENT
    sw      $at, C1B_ROW_FATAL_STAGE($t0)
    b       .Lrestore
    nop

.Lfatal_pre_target:
    addiu   $at, $zero, C1B_FATAL_PRE_TARGET_TAGS
    sw      $at, C1B_ROW_FATAL_STAGE($t0)
    b       .Lcleanup
    nop

    /* ---- step 9: the single restore block; every exit path arrives here. */
.Lrestore:
    .word   0x408EE000            /* mtc0 $t6,TagLo */
    .word   0x408FE800            /* mtc0 $t7,TagHi */
    nop
    nop
    nop
    .word   0x4002E000            /* mfc0 $v0,TagLo */
    .word   0x4003E800            /* mfc0 $v1,TagHi */
    nop
    nop
    nop
    sw      $v0, C1B_ROW_RESTORED_TAGLO($t0)
    sw      $v1, C1B_ROW_RESTORED_TAGHI($t0)
    .word   0x700D0026            /* mtic $t5,$0 */
    nop
    nop
    nop
    .word   0x70020024            /* mfic $v0,$0 */
    nop
    nop
    nop
    sw      $v0, C1B_ROW_RESTORED_LATCH($t0)
    c1b_flag C1B_STAGE_RESTORED
    jr      $t9
    nop
psprecomp_cache1b_bfc_leaf_end:
    .size psprecomp_cache1b_bfc_leaf, .-psprecomp_cache1b_bfc_leaf
