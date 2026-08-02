#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>

#include "build_id.h"

/*
 * CACHE opcode execution is privileged on every MIPS32-family core this
 * project has evidence for, and the reviewed IRQ-control probe already
 * established this repository's convention of running raw CP0-adjacent
 * instructions from a bare PSP_MODULE_KERNEL PRX rather than a user module.
 * Whether CACHE specifically requires kernel privilege on the exact PSP-1000
 * Allegrex core is itself unverified; if it does not, this is simply the more
 * conservative choice. This probe carries no exception handler: if a CACHE
 * word ever traps, the fatal_stage field records how far execution reached
 * and the runbook requires stopping and preserving evidence rather than
 * attempting recovery.
 */
PSP_MODULE_INFO("psprecomp_cache_line",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

enum {
    OP_COUNT = 6,
    STATE_COUNT = 2,
    BOUNDARY_COUNT = 3,
    CASE_COUNT = OP_COUNT * STATE_COUNT * BOUNDARY_COUNT, /* 36 */
    REPEAT_COUNT = 8
};

typedef struct __attribute__((packed)) CacheObservation {
    unsigned int cached_read_after;
    unsigned int uncached_read_after;
} CacheObservation;

typedef struct __attribute__((packed)) CacheTrial {
    unsigned int case_index;
    unsigned int cache_sel;       /* 0 = I-cache-selector, 1 = D-cache-selector */
    unsigned int op_sel;          /* standard MIPS32 CACHE op field, bits 4:2 */
    unsigned int state;           /* 0 = clean line before the op, 1 = dirty */
    unsigned int boundary_offset; /* 0 (self), 64 (near), 4096 (far), bytes */
    unsigned int repeat_index;
    unsigned int backing_seed;
    unsigned int written_value;
    CacheObservation observation;
} CacheTrial;

typedef struct __attribute__((packed)) CacheRecord {
    unsigned char magic[8];
    unsigned int schema_version;
    unsigned int payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int module_uid;
    unsigned int case_count;
    unsigned int repeat_count;
    unsigned int undefined_mask;
    unsigned int fatal_stage;
    CacheTrial trials[CASE_COUNT][REPEAT_COUNT];
    unsigned int record_size;
    unsigned int end_magic;
} CacheRecord;

_Static_assert(sizeof(CacheObservation) == 8,
               "cache observation layout changed");
_Static_assert(sizeof(CacheTrial) == 40, "cache trial layout changed");
_Static_assert(sizeof(CacheRecord) == 228 + CASE_COUNT * REPEAT_COUNT * 40 + 8,
               "cache record layout changed");

typedef void (*CacheLeaf)(CacheObservation *out, volatile unsigned int *target,
                          unsigned int backing_seed,
                          unsigned int written_value);

extern void cache_i_index_invalidate_clean_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_index_invalidate_clean_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_index_invalidate_clean_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_index_invalidate_dirty_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_index_invalidate_dirty_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_index_invalidate_dirty_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_hit_invalidate_clean_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_hit_invalidate_clean_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_hit_invalidate_clean_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_hit_invalidate_dirty_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_hit_invalidate_dirty_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_i_hit_invalidate_dirty_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_index_wb_inv_clean_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_index_wb_inv_clean_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_index_wb_inv_clean_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_index_wb_inv_dirty_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_index_wb_inv_dirty_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_index_wb_inv_dirty_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_invalidate_clean_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_invalidate_clean_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_invalidate_clean_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_invalidate_dirty_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_invalidate_dirty_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_invalidate_dirty_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_writeback_clean_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_writeback_clean_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_writeback_clean_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_writeback_dirty_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_writeback_dirty_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_writeback_dirty_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_wb_inv_clean_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_wb_inv_clean_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_wb_inv_clean_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_wb_inv_dirty_self(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_wb_inv_dirty_near(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);
extern void cache_d_hit_wb_inv_dirty_far(CacheObservation *out,
    volatile unsigned int *target, unsigned int backing_seed,
    unsigned int written_value);

typedef struct CaseEntry {
    unsigned int cache_sel;
    unsigned int op_sel;
    unsigned int state;
    unsigned int boundary_offset;
    CacheLeaf leaf;
} CaseEntry;

static const CaseEntry kCases[CASE_COUNT] = {
    { 0, 0, 0, 0u, cache_i_index_invalidate_clean_self },
    { 0, 0, 0, 64u, cache_i_index_invalidate_clean_near },
    { 0, 0, 0, 4096u, cache_i_index_invalidate_clean_far },
    { 0, 0, 1, 0u, cache_i_index_invalidate_dirty_self },
    { 0, 0, 1, 64u, cache_i_index_invalidate_dirty_near },
    { 0, 0, 1, 4096u, cache_i_index_invalidate_dirty_far },
    { 0, 4, 0, 0u, cache_i_hit_invalidate_clean_self },
    { 0, 4, 0, 64u, cache_i_hit_invalidate_clean_near },
    { 0, 4, 0, 4096u, cache_i_hit_invalidate_clean_far },
    { 0, 4, 1, 0u, cache_i_hit_invalidate_dirty_self },
    { 0, 4, 1, 64u, cache_i_hit_invalidate_dirty_near },
    { 0, 4, 1, 4096u, cache_i_hit_invalidate_dirty_far },
    { 1, 0, 0, 0u, cache_d_index_wb_inv_clean_self },
    { 1, 0, 0, 64u, cache_d_index_wb_inv_clean_near },
    { 1, 0, 0, 4096u, cache_d_index_wb_inv_clean_far },
    { 1, 0, 1, 0u, cache_d_index_wb_inv_dirty_self },
    { 1, 0, 1, 64u, cache_d_index_wb_inv_dirty_near },
    { 1, 0, 1, 4096u, cache_d_index_wb_inv_dirty_far },
    { 1, 4, 0, 0u, cache_d_hit_invalidate_clean_self },
    { 1, 4, 0, 64u, cache_d_hit_invalidate_clean_near },
    { 1, 4, 0, 4096u, cache_d_hit_invalidate_clean_far },
    { 1, 4, 1, 0u, cache_d_hit_invalidate_dirty_self },
    { 1, 4, 1, 64u, cache_d_hit_invalidate_dirty_near },
    { 1, 4, 1, 4096u, cache_d_hit_invalidate_dirty_far },
    { 1, 6, 0, 0u, cache_d_hit_writeback_clean_self },
    { 1, 6, 0, 64u, cache_d_hit_writeback_clean_near },
    { 1, 6, 0, 4096u, cache_d_hit_writeback_clean_far },
    { 1, 6, 1, 0u, cache_d_hit_writeback_dirty_self },
    { 1, 6, 1, 64u, cache_d_hit_writeback_dirty_near },
    { 1, 6, 1, 4096u, cache_d_hit_writeback_dirty_far },
    { 1, 5, 0, 0u, cache_d_hit_wb_inv_clean_self },
    { 1, 5, 0, 64u, cache_d_hit_wb_inv_clean_near },
    { 1, 5, 0, 4096u, cache_d_hit_wb_inv_clean_far },
    { 1, 5, 1, 0u, cache_d_hit_wb_inv_dirty_self },
    { 1, 5, 1, 64u, cache_d_hit_wb_inv_dirty_near },
    { 1, 5, 1, 4096u, cache_d_hit_wb_inv_dirty_far },
};

/*
 * The target buffer is scratchpad-sized module-owned main-RAM BSS, never
 * flash/idstorage/NAND/Memory-Stick/MMIO. 8192 bytes, page-aligned, holds the
 * far (+4096) boundary entirely within the buffer with a full page of margin
 * on both sides so no boundary case can read or write outside module-owned
 * memory.
 */
static volatile unsigned int cache_buffer[2048]
    __attribute__((aligned(4096)));
static CacheRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       unsigned int size)
{
    unsigned int index;
    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

int module_start(SceSize args, void *argp)
{
    static const unsigned char magic[8] = {
        'P', 'S', 'P', 'C', 'A', 'C', 'H', '1'
    };
    static const unsigned char source_hash[65] =
        PSPRECOMP_CACHE_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] =
        PSPRECOMP_CACHE_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] =
        PSPRECOMP_CACHE_TRACE_PROFILE_SHA256;
    unsigned int case_index;
    unsigned int order_index;
    unsigned int phase;
    unsigned int repeat_index;
    int descriptor;
    int written;
    int closed;

    (void)args;
    (void)argp;

    record.module_uid =
        sceKernelGetModuleIdByAddress((const void *)module_start);
    if (record.module_uid < 0) {
        return record.module_uid;
    }
    descriptor = sceIoOpen("host0:/psprecomp_cache_line_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) {
        return descriptor;
    }

    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_CACHE_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64);
    copy_bytes(record.sequence_words_sha256, sequence_hash, 64);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64);
    record.case_count = CASE_COUNT;
    record.repeat_count = REPEAT_COUNT;
    record.undefined_mask = 0;
    record.fatal_stage = 1; /* cleared to 0 only after every trial completes */

    phase = 0;
    for (repeat_index = 0; repeat_index < REPEAT_COUNT; ++repeat_index) {
        for (order_index = 0; order_index < CASE_COUNT; ++order_index) {
            volatile unsigned int *target = &cache_buffer[0];
            CacheTrial *trial;
            unsigned int backing_seed;
            unsigned int written_value;

            case_index = phase + order_index;
            if (case_index >= CASE_COUNT) {
                case_index -= CASE_COUNT;
            }
            trial = &record.trials[case_index][repeat_index];
            backing_seed =
                0x11000000U | (case_index << 8) | repeat_index;
            written_value =
                0x22000000U | (case_index << 8) | repeat_index;

            trial->case_index = case_index;
            trial->cache_sel = kCases[case_index].cache_sel;
            trial->op_sel = kCases[case_index].op_sel;
            trial->state = kCases[case_index].state;
            trial->boundary_offset = kCases[case_index].boundary_offset;
            trial->repeat_index = repeat_index;
            trial->backing_seed = backing_seed;
            trial->written_value = written_value;

            kCases[case_index].leaf(&trial->observation, target,
                                    backing_seed, written_value);
        }
        ++phase;
        if (phase == CASE_COUNT) {
            phase = 0;
        }
    }

    record.fatal_stage = 0;
    record.record_size = sizeof(record);
    record.end_magic = 0x31444E45U;

    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) {
        return written < 0 ? written : -1;
    }
    if (closed < 0) {
        return closed;
    }

    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
