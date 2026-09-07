#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psploadcore.h>
#include <pspmoduleinfo.h>

#include "build_id.h"

extern void sceKernelDcacheWBinvAll(void);

PSP_MODULE_INFO("psprecomp_cache_idx_order",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

#define ORDER_COUNT 4u
#define TOUCH_COUNT 3u
#define OPERAND_COUNT 3u
#define OFFSET_COUNT 3u
#define REPEAT_COUNT 2u
#define ROW_COUNT (ORDER_COUNT * TOUCH_COUNT * OPERAND_COUNT * OFFSET_COUNT * REPEAT_COUNT)
#define DATA_BUFFER_BYTES 16384u
#define CACHE_INDEX_DELTA 0x2000u
#define CACHE_LINE_BYTES 64u
#define CACHE_INDEX_MASK 0x00001FC0u
#define CACHE_PHYS_MASK 0x1FFFFFFFu
#define RECORD_END_MAGIC 0x314f4943u

#define ORDER_A_ONLY 0u
#define ORDER_B_ONLY 1u
#define ORDER_A_THEN_B 2u
#define ORDER_B_THEN_A 3u
#define TOUCH_NONE 0u
#define TOUCH_A 1u
#define TOUCH_B 2u
#define OPERAND_BARE_LOW_INDEX 0u
#define OPERAND_K0_A 1u
#define OPERAND_K0_B 2u

typedef struct CacheControlObservation {
    uint32_t entry_interrupt;
    uint32_t disabled_interrupt;
    uint32_t restored_interrupt;
    uint32_t stack_probe_address;
    uint32_t reserved1;
    uint32_t reserved2;
    uint32_t span;
} CacheControlObservation;

typedef struct CacheIndexOrderRow {
    uint32_t warm_write_order;
    uint32_t extra_touch;
    uint32_t operand_kind;
    uint32_t offset;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t a_cached;
    uint32_t a_uncached;
    uint32_t b_cached;
    uint32_t b_uncached;
    uint32_t x_cached;
    uint32_t x_uncached;
    uint32_t index_operand;
    uint32_t cache_effective_address;
    uint32_t seed_a;
    uint32_t seed_b;
    uint32_t seed_x;
    uint32_t dirty_a;
    uint32_t dirty_b;
    uint32_t dirty_x;
    uint32_t initial_dirty_mask;
    uint32_t touch_observation;
    uint32_t before_a;
    uint32_t before_b;
    uint32_t before_x;
    uint32_t after_first_a;
    uint32_t after_first_b;
    uint32_t after_first_x;
    uint32_t after_second_a;
    uint32_t after_second_b;
    uint32_t after_second_x;
    CacheControlObservation control;
} CacheIndexOrderRow;

typedef struct CacheIndexOrderRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t order_count;
    uint32_t touch_count;
    uint32_t operand_count;
    uint32_t offset_count;
    uint32_t repeat_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    CacheIndexOrderRow rows[ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} CacheIndexOrderRecord;

extern void psprecomp_cache_index_order_trial(CacheIndexOrderRow *row);

static CacheIndexOrderRecord record;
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
                           uint32_t offset_index, uint32_t repeat)
{
    return base | (major << 12) | (offset_index << 4) | repeat;
}

static uint32_t low_index_operand(volatile uint32_t *cached_pointer)
{
    return (uint32_t)((uintptr_t)cached_pointer & CACHE_INDEX_MASK);
}

static void run_row(uint32_t order, uint32_t touch, uint32_t operand_kind,
                    uint32_t offset_index, uint32_t repeat, uint32_t ordinal)
{
    static const uint32_t offsets[OFFSET_COUNT] = {0u, 64u, 4096u};
    const uint32_t offset = offsets[offset_index];
    volatile uint32_t *a_cached = cached_alias(&data_buffer[offset / sizeof(uint32_t)]);
    volatile uint32_t *b_cached = cached_alias(&data_buffer[(offset + CACHE_INDEX_DELTA) / sizeof(uint32_t)]);
    volatile uint32_t *x_cached = cached_alias(&data_buffer[(offset + CACHE_LINE_BYTES) / sizeof(uint32_t)]);
    volatile uint32_t *a_uncached = uncached_alias(a_cached);
    volatile uint32_t *b_uncached = uncached_alias(b_cached);
    volatile uint32_t *x_uncached = uncached_alias(x_cached);
    CacheIndexOrderRow *row = &record.rows[ordinal];
    const uint32_t seed_a = make_value(0x10000000u, order, offset_index, repeat);
    const uint32_t seed_b = make_value(0x11000000u, order, offset_index, repeat);
    const uint32_t seed_x = make_value(0x12000000u, order, offset_index, repeat);
    const uint32_t dirty_a = make_value(0x20000000u, order * TOUCH_COUNT + touch, offset_index, repeat);
    const uint32_t dirty_b = make_value(0x21000000u, order * TOUCH_COUNT + touch, offset_index, repeat);
    const uint32_t dirty_x = make_value(0x22000000u, order * TOUCH_COUNT + touch, offset_index, repeat);
    const uint32_t initial_dirty_mask = (order == ORDER_A_ONLY ? 1u :
        (order == ORDER_B_ONLY ? 2u : 3u)) | 4u;
    uint32_t index_operand = low_index_operand(a_cached);

    if (operand_kind == OPERAND_K0_A) {
        index_operand = (uint32_t)(uintptr_t)a_cached;
    } else if (operand_kind == OPERAND_K0_B) {
        index_operand = (uint32_t)(uintptr_t)b_cached;
    }

    sceKernelDcacheWBinvAll();
    *a_uncached = seed_a;
    *b_uncached = seed_b;
    *x_uncached = seed_x;
    __asm__ volatile(".word 0x0000000F" ::: "memory");

    row->warm_write_order = order;
    row->extra_touch = touch;
    row->operand_kind = operand_kind;
    row->offset = offset;
    row->repeat_index = repeat;
    row->execution_ordinal = ordinal;
    row->a_cached = (uint32_t)(uintptr_t)a_cached;
    row->a_uncached = (uint32_t)(uintptr_t)a_uncached;
    row->b_cached = (uint32_t)(uintptr_t)b_cached;
    row->b_uncached = (uint32_t)(uintptr_t)b_uncached;
    row->x_cached = (uint32_t)(uintptr_t)x_cached;
    row->x_uncached = (uint32_t)(uintptr_t)x_uncached;
    row->index_operand = index_operand;
    row->cache_effective_address = index_operand;
    row->seed_a = seed_a;
    row->seed_b = seed_b;
    row->seed_x = seed_x;
    row->dirty_a = dirty_a;
    row->dirty_b = dirty_b;
    row->dirty_x = dirty_x;
    row->initial_dirty_mask = initial_dirty_mask;

    sceKernelDcacheWBinvAll();
    psprecomp_cache_index_order_trial((CacheIndexOrderRow *)uncached_pointer(row));
    ++record.completed_rows;
}

int module_start(SceSize args, void *argp)
{
    int descriptor;
    int written;
    int closed;
    uint32_t order;
    uint32_t touch;
    uint32_t operand_kind;
    uint32_t offset_index;
    uint32_t repeat;
    (void)args;
    (void)argp;

    copy_bytes(record.magic, (const unsigned char *)"PSPCIO01", 8u);
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_CACHE_INDEX_ORDER_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256,
               (const unsigned char *)PSPRECOMP_CACHE_INDEX_ORDER_SOURCE_BUNDLE_SHA256, 64u);
    copy_bytes(record.sequence_words_sha256,
               (const unsigned char *)PSPRECOMP_CACHE_INDEX_ORDER_SEQUENCE_WORDS_SHA256, 64u);
    copy_bytes(record.trace_profile_sha256,
               (const unsigned char *)PSPRECOMP_CACHE_INDEX_ORDER_TRACE_PROFILE_SHA256, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((void *)(uintptr_t)&module_start);
    record.order_count = ORDER_COUNT;
    record.touch_count = TOUCH_COUNT;
    record.operand_count = OPERAND_COUNT;
    record.offset_count = OFFSET_COUNT;
    record.repeat_count = REPEAT_COUNT;
    record.completed_rows = 0;
    record.fatal_stage = 0;

    for (repeat = 0; repeat < REPEAT_COUNT; ++repeat) {
        for (order = 0; order < ORDER_COUNT; ++order) {
            for (touch = 0; touch < TOUCH_COUNT; ++touch) {
                for (operand_kind = 0; operand_kind < OPERAND_COUNT; ++operand_kind) {
                    for (offset_index = 0; offset_index < OFFSET_COUNT; ++offset_index) {
                        run_row(order, touch, operand_kind, offset_index, repeat,
                                record.completed_rows);
                    }
                }
            }
        }
    }

    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;

    descriptor = sceIoOpen("host0:/psprecomp_cache_index_order_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return descriptor;
    written = sceIoWrite(descriptor, &record, sizeof(record));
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
