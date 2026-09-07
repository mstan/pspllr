#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psploadcore.h>
#include <pspmoduleinfo.h>

#include "build_id.h"

extern void sceKernelDcacheWBinvAll(void);

PSP_MODULE_INFO("psprecomp_cache_cdirty",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

#define CASE_COUNT 6u
#define TOUCH_COUNT 2u
#define OFFSET_COUNT 2u
#define REPEAT_COUNT 2u
#define ROW_COUNT (CASE_COUNT * TOUCH_COUNT * OFFSET_COUNT * REPEAT_COUNT)
#define DATA_BUFFER_BYTES 32768u
#define CACHE_LINE_BYTES 64u
#define CACHE_INDEX_DELTA 0x2000u
#define CACHE_INDEX_MASK 0x00001FC0u
#define CACHE_PHYS_MASK 0x1FFFFFFFu
#define RECORD_END_MAGIC 0x31444343u

#define CASE_TARGET_HIT_CLEAN 0u
#define CASE_TARGET_HIT_DIRTY 1u
#define CASE_TWO_KNOWN_INVALID 2u
#define CASE_ONE_KNOWN_INVALID 3u
#define CASE_TWO_CLEAN_VALID_VICTIMS 4u
#define CASE_TWO_DIRTY_VALID_VICTIMS 5u
#define TOUCH_NONE 0u
#define TOUCH_A_OR_TARGET 1u
#define WORDS_PER_LINE 16u

typedef struct CacheControlObservation {
    uint32_t entry_interrupt;
    uint32_t disabled_interrupt;
    uint32_t restored_interrupt;
    uint32_t stack_probe_address;
    uint32_t reserved1;
    uint32_t reserved2;
    uint32_t reserved3;
} CacheControlObservation;

typedef struct CacheCreateDirtyRow {
    uint32_t case_kind;
    uint32_t last_touch;
    uint32_t offset;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t anchor_cached;
    uint32_t anchor_uncached;
    uint32_t target_cached;
    uint32_t target_uncached;
    uint32_t a_cached;
    uint32_t a_uncached;
    uint32_t b_cached;
    uint32_t b_uncached;
    uint32_t x_cached;
    uint32_t x_uncached;
    uint32_t cache18_base;
    uint32_t cache18_effective_address;
    uint32_t cache14_index_address;
    uint32_t setup_cache14_count;
    uint32_t initial_valid_mask;
    uint32_t initial_dirty_mask;
    uint32_t touch_observation;
    uint32_t cached_t_after18_first_word;
    CacheControlObservation control;
    uint32_t seed_t[WORDS_PER_LINE];
    uint32_t dirty_t[WORDS_PER_LINE];
    uint32_t seed_a[WORDS_PER_LINE];
    uint32_t dirty_a[WORDS_PER_LINE];
    uint32_t seed_b[WORDS_PER_LINE];
    uint32_t dirty_b[WORDS_PER_LINE];
    uint32_t before_t[WORDS_PER_LINE];
    uint32_t before_a[WORDS_PER_LINE];
    uint32_t before_b[WORDS_PER_LINE];
    uint32_t after18_t[WORDS_PER_LINE];
    uint32_t after18_a[WORDS_PER_LINE];
    uint32_t after18_b[WORDS_PER_LINE];
    uint32_t cached18_t[WORDS_PER_LINE];
    uint32_t eviction_probe_t[WORDS_PER_LINE];
    uint32_t after14_1_t[WORDS_PER_LINE];
    uint32_t after14_1_a[WORDS_PER_LINE];
    uint32_t after14_1_b[WORDS_PER_LINE];
    uint32_t after14_2_t[WORDS_PER_LINE];
    uint32_t after14_2_a[WORDS_PER_LINE];
    uint32_t after14_2_b[WORDS_PER_LINE];
    uint32_t sdk_cleanup_t[WORDS_PER_LINE];
    uint32_t sdk_cleanup_a[WORDS_PER_LINE];
    uint32_t sdk_cleanup_b[WORDS_PER_LINE];
    uint32_t seed_x;
    uint32_t dirty_x;
    uint32_t before_x;
    uint32_t after18_x;
    uint32_t after14_1_x;
    uint32_t after14_2_x;
    uint32_t sdk_cleanup_x;
} CacheCreateDirtyRow;

typedef struct CacheCreateDirtyRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t case_count;
    uint32_t touch_count;
    uint32_t offset_count;
    uint32_t repeat_count;
    uint32_t row_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    CacheCreateDirtyRow rows[ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} CacheCreateDirtyRecord;

extern void psprecomp_cache_create_dirty_trial(CacheCreateDirtyRow *row);

static CacheCreateDirtyRecord record;
static uint32_t data_buffer[DATA_BUFFER_BYTES / sizeof(uint32_t)]
    __attribute__((aligned(4096)));

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       uint32_t size)
{
    uint32_t index;
    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

static volatile uint32_t *cached_alias(volatile uint32_t *pointer)
{
    uintptr_t raw = (uintptr_t)pointer;
    return (volatile uint32_t *)(0x80000000u | (raw & CACHE_PHYS_MASK));
}

static volatile uint32_t *uncached_alias(volatile uint32_t *pointer)
{
    uintptr_t raw = (uintptr_t)pointer;
    return (volatile uint32_t *)(0xA0000000u | (raw & CACHE_PHYS_MASK));
}

static void *uncached_pointer(void *pointer)
{
    uintptr_t raw = (uintptr_t)pointer;
    return (void *)(0xA0000000u | (raw & CACHE_PHYS_MASK));
}

static uint32_t make_value(uint32_t base, uint32_t major,
                           uint32_t offset_index, uint32_t repeat,
                           uint32_t word_index)
{
    return base | (major << 12) | (offset_index << 8) | (repeat << 4) | word_index;
}

static void prepare_line(uint32_t *destination, uint32_t base, uint32_t major,
                         uint32_t offset_index, uint32_t repeat)
{
    uint32_t word_index;
    for (word_index = 0; word_index < WORDS_PER_LINE; ++word_index) {
        destination[word_index] = make_value(base | (word_index << 16), major,
                                             offset_index, repeat, word_index);
    }
}

static void copy_cleanup_line(uint32_t *destination,
                              volatile uint32_t *source_uncached)
{
    uint32_t word_index;
    for (word_index = 0; word_index < WORDS_PER_LINE; ++word_index) {
        destination[word_index] = source_uncached[word_index];
    }
}

static void run_row(CacheCreateDirtyRecord *record_view, uint32_t case_kind,
                    uint32_t last_touch, uint32_t offset_index,
                    uint32_t repeat, uint32_t ordinal)
{
    static const uint32_t offsets[OFFSET_COUNT] = {0u, 4096u};
    const uint32_t offset = offsets[offset_index];
    volatile uint32_t *anchor_cached = cached_alias(&data_buffer[offset / sizeof(uint32_t)]);
    volatile uint32_t *target_cached = cached_alias(&data_buffer[(offset + CACHE_LINE_BYTES) / sizeof(uint32_t)]);
    volatile uint32_t *a_cached = cached_alias(&data_buffer[(offset + CACHE_LINE_BYTES + CACHE_INDEX_DELTA) / sizeof(uint32_t)]);
    volatile uint32_t *b_cached = cached_alias(&data_buffer[(offset + CACHE_LINE_BYTES + 2u * CACHE_INDEX_DELTA) / sizeof(uint32_t)]);
    volatile uint32_t *x_cached = cached_alias(&data_buffer[(offset + 2u * CACHE_LINE_BYTES) / sizeof(uint32_t)]);
    volatile uint32_t *anchor_uncached = uncached_alias(anchor_cached);
    volatile uint32_t *target_uncached = uncached_alias(target_cached);
    volatile uint32_t *a_uncached = uncached_alias(a_cached);
    volatile uint32_t *b_uncached = uncached_alias(b_cached);
    volatile uint32_t *x_uncached = uncached_alias(x_cached);
    CacheCreateDirtyRow *row = &record_view->rows[ordinal];
    const uint32_t major = case_kind * TOUCH_COUNT + last_touch;
    uint32_t valid_mask = 0u;
    uint32_t dirty_mask = 8u;
    uint32_t setup_cache14_count = 0u;
    (void)anchor_uncached;

    if (case_kind == CASE_TARGET_HIT_CLEAN) {
        valid_mask = 1u;
    } else if (case_kind == CASE_TARGET_HIT_DIRTY) {
        valid_mask = 1u;
        dirty_mask |= 1u;
    } else if (case_kind == CASE_TWO_KNOWN_INVALID) {
        setup_cache14_count = 2u;
    } else if (case_kind == CASE_ONE_KNOWN_INVALID) {
        setup_cache14_count = 1u;
        valid_mask = last_touch == TOUCH_A_OR_TARGET ? 2u : 4u;
        dirty_mask |= valid_mask;
    } else if (case_kind == CASE_TWO_CLEAN_VALID_VICTIMS) {
        valid_mask = 2u | 4u;
    } else {
        valid_mask = 2u | 4u;
        dirty_mask |= 2u | 4u;
    }

    prepare_line(row->seed_t, 0x10000000u, case_kind, offset_index, repeat);
    prepare_line(row->dirty_t, 0x20000000u, major, offset_index, repeat);
    prepare_line(row->eviction_probe_t, 0x28000000u, major, offset_index, repeat);
    prepare_line(row->seed_a, 0x30000000u, case_kind, offset_index, repeat);
    prepare_line(row->dirty_a, 0x40000000u, major, offset_index, repeat);
    prepare_line(row->seed_b, 0x50000000u, case_kind, offset_index, repeat);
    prepare_line(row->dirty_b, 0x60000000u, major, offset_index, repeat);
    row->seed_x = make_value(0x70000000u, case_kind, offset_index, repeat, 0u);
    row->dirty_x = make_value(0x71000000u, major, offset_index, repeat, 0u);

    row->case_kind = case_kind;
    row->last_touch = last_touch;
    row->offset = offset;
    row->repeat_index = repeat;
    row->execution_ordinal = ordinal;
    row->anchor_cached = (uint32_t)(uintptr_t)anchor_cached;
    row->anchor_uncached = (uint32_t)(uintptr_t)anchor_uncached;
    row->target_cached = (uint32_t)(uintptr_t)target_cached;
    row->target_uncached = (uint32_t)(uintptr_t)target_uncached;
    row->a_cached = (uint32_t)(uintptr_t)a_cached;
    row->a_uncached = (uint32_t)(uintptr_t)a_uncached;
    row->b_cached = (uint32_t)(uintptr_t)b_cached;
    row->b_uncached = (uint32_t)(uintptr_t)b_uncached;
    row->x_cached = (uint32_t)(uintptr_t)x_cached;
    row->x_uncached = (uint32_t)(uintptr_t)x_uncached;
    row->cache18_base = (uint32_t)(uintptr_t)anchor_cached + 5u;
    row->cache18_effective_address = (uint32_t)(uintptr_t)target_cached + 4u;
    row->cache14_index_address = (uint32_t)(uintptr_t)target_cached;
    row->setup_cache14_count = setup_cache14_count;
    row->initial_valid_mask = valid_mask;
    row->initial_dirty_mask = dirty_mask;
    row->touch_observation = 0u;
    row->cached_t_after18_first_word = 0u;

    sceKernelDcacheWBinvAll();
    psprecomp_cache_create_dirty_trial(row);
    sceKernelDcacheWBinvAll();
    copy_cleanup_line(row->sdk_cleanup_t, target_uncached);
    copy_cleanup_line(row->sdk_cleanup_a, a_uncached);
    copy_cleanup_line(row->sdk_cleanup_b, b_uncached);
    row->sdk_cleanup_x = *x_uncached;
    ++record_view->completed_rows;
}

int module_start(SceSize args, void *argp)
{
    int descriptor;
    int written;
    int closed;
    uint32_t case_kind;
    uint32_t last_touch;
    uint32_t offset_index;
    uint32_t repeat;
    (void)args;
    (void)argp;

    CacheCreateDirtyRecord *record_view;
    sceKernelDcacheWBinvAll();
    record_view = (CacheCreateDirtyRecord *)uncached_pointer(&record);
    copy_bytes(record_view->magic, (const unsigned char *)"PSPCCD01", 8u);
    record_view->schema_version = 1;
    record_view->payload_version = PSPRECOMP_CACHE_CREATE_DIRTY_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record_view->source_bundle_sha256,
               (const unsigned char *)PSPRECOMP_CACHE_CREATE_DIRTY_SOURCE_BUNDLE_SHA256, 64u);
    copy_bytes(record_view->sequence_words_sha256,
               (const unsigned char *)PSPRECOMP_CACHE_CREATE_DIRTY_SEQUENCE_WORDS_SHA256, 64u);
    copy_bytes(record_view->trace_profile_sha256,
               (const unsigned char *)PSPRECOMP_CACHE_CREATE_DIRTY_TRACE_PROFILE_SHA256, 64u);
    record_view->module_uid = sceKernelGetModuleIdByAddress((void *)(uintptr_t)&module_start);
    record_view->case_count = CASE_COUNT;
    record_view->touch_count = TOUCH_COUNT;
    record_view->offset_count = OFFSET_COUNT;
    record_view->repeat_count = REPEAT_COUNT;
    record_view->row_count = ROW_COUNT;
    record_view->completed_rows = 0;
    record_view->fatal_stage = 0;

    for (repeat = 0; repeat < REPEAT_COUNT; ++repeat) {
        for (case_kind = 0; case_kind < CASE_COUNT; ++case_kind) {
            for (last_touch = 0; last_touch < TOUCH_COUNT; ++last_touch) {
                for (offset_index = 0; offset_index < OFFSET_COUNT; ++offset_index) {
                    run_row(record_view, case_kind, last_touch, offset_index,
                            repeat, record_view->completed_rows);
                }
            }
        }
    }

    record_view->record_size = sizeof(record);
    record_view->end_magic = RECORD_END_MAGIC;
    sceKernelDcacheWBinvAll();

    descriptor = sceIoOpen("host0:/psprecomp_cache_create_dirty_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return descriptor;
    written = sceIoWrite(descriptor, record_view, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) {
        return written < 0 ? written : -1;
    }
    return closed < 0 ? closed : 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}