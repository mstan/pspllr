    .set noreorder
    .set noat
    .text

    /*
     * ABI for every leaf:
     *   a0 = CacheObservation output pointer (2 words: cached_read_after,
     *        uncached_read_after)
     *   a1 = aligned target word (register $a1 = 5 is baked into every
     *        literal CACHE instruction word's base field below)
     *   a2 = backing-seed value (flushed to memory before the trial)
     *   a3 = written value (stored over the backing seed to create the
     *        trial's dirty or clean line state)
     *
     * The real CACHE instruction is not assembled from its mnemonic; the
     * psp-gcc/binutils Allegrex assembler's CACHE mnemonic support is not
     * verified on this host (no PSPSDK toolchain is available here), so
     * every CACHE word below is a literal encoding, computed the same way
     * the reviewed IRQ-control probe hand-encodes MFIC/MTIC. Encoding:
     * word = (0x2F<<26) | (base<<21) | (cache_op<<16) | (offset & 0xFFFF),
     * base is always $a1 (register 5), cache_op low 2 bits select the
     * cache (0=I,1=D) and high 3 bits select the standard MIPS32 CACHE
     * operation. Offset is the exact congruent-address boundary in bytes.
     * The literal 0xBCB90000 word appearing before every trial is the
     * fixed D-cache Hit Writeback op (cache=1,op=6) at offset 0 on the
     * target itself, used only to force a known clean baseline / clean
     * trial state; it is never the operation under test in those spots.
     */

    .globl cache_i_index_invalidate_clean_self
    .type cache_i_index_invalidate_clean_self, @function
cache_i_index_invalidate_clean_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCA00000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_index_invalidate_clean_self, .-cache_i_index_invalidate_clean_self

    .globl cache_i_index_invalidate_clean_near
    .type cache_i_index_invalidate_clean_near, @function
cache_i_index_invalidate_clean_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCA00040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_index_invalidate_clean_near, .-cache_i_index_invalidate_clean_near

    .globl cache_i_index_invalidate_clean_far
    .type cache_i_index_invalidate_clean_far, @function
cache_i_index_invalidate_clean_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCA01000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_index_invalidate_clean_far, .-cache_i_index_invalidate_clean_far

    .globl cache_i_index_invalidate_dirty_self
    .type cache_i_index_invalidate_dirty_self, @function
cache_i_index_invalidate_dirty_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCA00000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_index_invalidate_dirty_self, .-cache_i_index_invalidate_dirty_self

    .globl cache_i_index_invalidate_dirty_near
    .type cache_i_index_invalidate_dirty_near, @function
cache_i_index_invalidate_dirty_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCA00040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_index_invalidate_dirty_near, .-cache_i_index_invalidate_dirty_near

    .globl cache_i_index_invalidate_dirty_far
    .type cache_i_index_invalidate_dirty_far, @function
cache_i_index_invalidate_dirty_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCA01000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_index_invalidate_dirty_far, .-cache_i_index_invalidate_dirty_far

    .globl cache_i_hit_invalidate_clean_self
    .type cache_i_hit_invalidate_clean_self, @function
cache_i_hit_invalidate_clean_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB00000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_hit_invalidate_clean_self, .-cache_i_hit_invalidate_clean_self

    .globl cache_i_hit_invalidate_clean_near
    .type cache_i_hit_invalidate_clean_near, @function
cache_i_hit_invalidate_clean_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB00040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_hit_invalidate_clean_near, .-cache_i_hit_invalidate_clean_near

    .globl cache_i_hit_invalidate_clean_far
    .type cache_i_hit_invalidate_clean_far, @function
cache_i_hit_invalidate_clean_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB01000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_hit_invalidate_clean_far, .-cache_i_hit_invalidate_clean_far

    .globl cache_i_hit_invalidate_dirty_self
    .type cache_i_hit_invalidate_dirty_self, @function
cache_i_hit_invalidate_dirty_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB00000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_hit_invalidate_dirty_self, .-cache_i_hit_invalidate_dirty_self

    .globl cache_i_hit_invalidate_dirty_near
    .type cache_i_hit_invalidate_dirty_near, @function
cache_i_hit_invalidate_dirty_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB00040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_hit_invalidate_dirty_near, .-cache_i_hit_invalidate_dirty_near

    .globl cache_i_hit_invalidate_dirty_far
    .type cache_i_hit_invalidate_dirty_far, @function
cache_i_hit_invalidate_dirty_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB01000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_i_hit_invalidate_dirty_far, .-cache_i_hit_invalidate_dirty_far

    .globl cache_d_index_wb_inv_clean_self
    .type cache_d_index_wb_inv_clean_self, @function
cache_d_index_wb_inv_clean_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCA10000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_index_wb_inv_clean_self, .-cache_d_index_wb_inv_clean_self

    .globl cache_d_index_wb_inv_clean_near
    .type cache_d_index_wb_inv_clean_near, @function
cache_d_index_wb_inv_clean_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCA10040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_index_wb_inv_clean_near, .-cache_d_index_wb_inv_clean_near

    .globl cache_d_index_wb_inv_clean_far
    .type cache_d_index_wb_inv_clean_far, @function
cache_d_index_wb_inv_clean_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCA11000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_index_wb_inv_clean_far, .-cache_d_index_wb_inv_clean_far

    .globl cache_d_index_wb_inv_dirty_self
    .type cache_d_index_wb_inv_dirty_self, @function
cache_d_index_wb_inv_dirty_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCA10000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_index_wb_inv_dirty_self, .-cache_d_index_wb_inv_dirty_self

    .globl cache_d_index_wb_inv_dirty_near
    .type cache_d_index_wb_inv_dirty_near, @function
cache_d_index_wb_inv_dirty_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCA10040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_index_wb_inv_dirty_near, .-cache_d_index_wb_inv_dirty_near

    .globl cache_d_index_wb_inv_dirty_far
    .type cache_d_index_wb_inv_dirty_far, @function
cache_d_index_wb_inv_dirty_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCA11000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_index_wb_inv_dirty_far, .-cache_d_index_wb_inv_dirty_far

    .globl cache_d_hit_invalidate_clean_self
    .type cache_d_hit_invalidate_clean_self, @function
cache_d_hit_invalidate_clean_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB10000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_invalidate_clean_self, .-cache_d_hit_invalidate_clean_self

    .globl cache_d_hit_invalidate_clean_near
    .type cache_d_hit_invalidate_clean_near, @function
cache_d_hit_invalidate_clean_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB10040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_invalidate_clean_near, .-cache_d_hit_invalidate_clean_near

    .globl cache_d_hit_invalidate_clean_far
    .type cache_d_hit_invalidate_clean_far, @function
cache_d_hit_invalidate_clean_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB11000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_invalidate_clean_far, .-cache_d_hit_invalidate_clean_far

    .globl cache_d_hit_invalidate_dirty_self
    .type cache_d_hit_invalidate_dirty_self, @function
cache_d_hit_invalidate_dirty_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB10000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_invalidate_dirty_self, .-cache_d_hit_invalidate_dirty_self

    .globl cache_d_hit_invalidate_dirty_near
    .type cache_d_hit_invalidate_dirty_near, @function
cache_d_hit_invalidate_dirty_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB10040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_invalidate_dirty_near, .-cache_d_hit_invalidate_dirty_near

    .globl cache_d_hit_invalidate_dirty_far
    .type cache_d_hit_invalidate_dirty_far, @function
cache_d_hit_invalidate_dirty_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB11000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_invalidate_dirty_far, .-cache_d_hit_invalidate_dirty_far

    .globl cache_d_hit_writeback_clean_self
    .type cache_d_hit_writeback_clean_self, @function
cache_d_hit_writeback_clean_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB90000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_writeback_clean_self, .-cache_d_hit_writeback_clean_self

    .globl cache_d_hit_writeback_clean_near
    .type cache_d_hit_writeback_clean_near, @function
cache_d_hit_writeback_clean_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB90040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_writeback_clean_near, .-cache_d_hit_writeback_clean_near

    .globl cache_d_hit_writeback_clean_far
    .type cache_d_hit_writeback_clean_far, @function
cache_d_hit_writeback_clean_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB91000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_writeback_clean_far, .-cache_d_hit_writeback_clean_far

    .globl cache_d_hit_writeback_dirty_self
    .type cache_d_hit_writeback_dirty_self, @function
cache_d_hit_writeback_dirty_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_writeback_dirty_self, .-cache_d_hit_writeback_dirty_self

    .globl cache_d_hit_writeback_dirty_near
    .type cache_d_hit_writeback_dirty_near, @function
cache_d_hit_writeback_dirty_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_writeback_dirty_near, .-cache_d_hit_writeback_dirty_near

    .globl cache_d_hit_writeback_dirty_far
    .type cache_d_hit_writeback_dirty_far, @function
cache_d_hit_writeback_dirty_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB91000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_writeback_dirty_far, .-cache_d_hit_writeback_dirty_far

    .globl cache_d_hit_wb_inv_clean_self
    .type cache_d_hit_wb_inv_clean_self, @function
cache_d_hit_wb_inv_clean_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB50000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_wb_inv_clean_self, .-cache_d_hit_wb_inv_clean_self

    .globl cache_d_hit_wb_inv_clean_near
    .type cache_d_hit_wb_inv_clean_near, @function
cache_d_hit_wb_inv_clean_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB50040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_wb_inv_clean_near, .-cache_d_hit_wb_inv_clean_near

    .globl cache_d_hit_wb_inv_clean_far
    .type cache_d_hit_wb_inv_clean_far, @function
cache_d_hit_wb_inv_clean_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) clean-state flush */
    .word   0xBCB51000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_wb_inv_clean_far, .-cache_d_hit_wb_inv_clean_far

    .globl cache_d_hit_wb_inv_dirty_self
    .type cache_d_hit_wb_inv_dirty_self, @function
cache_d_hit_wb_inv_dirty_self:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB50000        /* .word: cache op under test, 0($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_wb_inv_dirty_self, .-cache_d_hit_wb_inv_dirty_self

    .globl cache_d_hit_wb_inv_dirty_near
    .type cache_d_hit_wb_inv_dirty_near, @function
cache_d_hit_wb_inv_dirty_near:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB50040        /* .word: cache op under test, 64($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_wb_inv_dirty_near, .-cache_d_hit_wb_inv_dirty_near

    .globl cache_d_hit_wb_inv_dirty_far
    .type cache_d_hit_wb_inv_dirty_far, @function
cache_d_hit_wb_inv_dirty_far:
    .word   0xACA60000        /* sw $a2, 0($a1) */
    .word   0xBCB90000        /* .word: cache 0x19,0($a1) baseline flush */
    .word   0xACA70000        /* sw $a3, 0($a1) */
    .word   0xBCB51000        /* .word: cache op under test, 4096($a1) */
    .word   0x8CA80000        /* lw $t0, 0($a1) */
    .word   0x3C091FFF        /* lui $t1, 0x1fff */
    .word   0x3529FFFF        /* ori $t1, $t1, 0xffff */
    .word   0x00A95024        /* and $t2, $a1, $t1 */
    .word   0x3C0BA000        /* lui $t3, 0xa000 */
    .word   0x014B5025        /* or $t2, $t2, $t3 */
    .word   0x8D4C0000        /* lw $t4, 0($t2) */
    .word   0xAC880000        /* sw $t0, 0($a0) */
    .word   0xAC8C0004        /* sw $t4, 4($a0) */
    .word   0x03E00008        /* jr $ra */
    .word   0x00000000        /* nop */
    .size cache_d_hit_wb_inv_dirty_far, .-cache_d_hit_wb_inv_dirty_far

