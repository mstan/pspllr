#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psploadcore.h>
#include <pspmoduleinfo.h>

#include "build_id.h"

extern void sceKernelDcacheWBinvAll(void);

PSP_MODULE_INFO("psprecomp_c1be", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                                    PSP_MODULE_SINGLE_START, 1, 0);

#define TARGET_STATE_COUNT 3u
#define TARGET_OFFSET_COUNT 1u
#define REPEAT_COUNT 2u
#define ROW_COUNT (TARGET_STATE_COUNT * TARGET_OFFSET_COUNT * REPEAT_COUNT)
#define DATA_BUFFER_BYTES 32768u
#define CACHE_LINE_BYTES 64u
#define LINE_WORD_COUNT 16u
#define CACHE_WAY_DELTA 0x2000u
#define CACHE_INDEX_MASK 0x00001FC0u
#define CACHE_PHYS_MASK 0x1FFFFFFFu
#define RECORD_END_MAGIC 0x3442575Au

#define TARGET_DIRTY_HIT 0u
#define TARGET_CLEAN_HIT 1u
#define TARGET_MISS 2u

#define FATAL_BUFFER_ALIGNMENT 1u
#define FATAL_BUFFER_BOUNDS 2u
#define FATAL_WRITE_OPEN 5u
#define FATAL_WRITE_CLOSE 6u
#define FATAL_WRITE_SIZE 7u

#define PRECONDITION_TARGET_DIRTY 0x00000001u
#define PRECONDITION_TARGET_CLEAN 0x00000002u
#define PRECONDITION_TARGET_MISS 0x00000004u
#define PRECONDITION_SAME_INDEX_DIRTY 0x00000008u
#define PRECONDITION_OFF_INDEX_DIRTY 0x00000010u
#define PRECONDITION_K1_SNAPSHOTS 0x00000020u

#define RUNTIME_FIRST_1B_EXECUTED 0x00000001u
#define RUNTIME_POISON_READ_EXECUTED 0x00000002u
#define RUNTIME_SECOND_1B_EXECUTED 0x00000004u
#define RUNTIME_TAG_ZERO_WRITTEN 0x00000008u
#define RUNTIME_IRQ_ENABLED_CONFIRMED 0x00000010u

typedef struct Cache1bRow {
    uint32_t target_state;
    uint32_t target_offset;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t a_cached;
    uint32_t a_uncached;
    uint32_t b_cached;
    uint32_t b_uncached;
    uint32_t c_cached;
    uint32_t c_uncached;
    uint32_t operand;
    uint32_t expected_same_index_delta;
    uint32_t expected_off_index_delta;
    uint32_t line_bytes;
    uint32_t entry_interrupt;
    uint32_t setup_interrupt;
    uint32_t exit_interrupt;
    uint32_t taglo_before;
    uint32_t taghi_before;
    uint32_t precondition_flags;
    uint32_t runtime_guard_flags;
    uint32_t fatal_stage;
    uint32_t seed_a[LINE_WORD_COUNT];
    uint32_t seed_b[LINE_WORD_COUNT];
    uint32_t seed_c[LINE_WORD_COUNT];
    uint32_t dirty_a[LINE_WORD_COUNT];
    uint32_t dirty_b[LINE_WORD_COUNT];
    uint32_t dirty_c[LINE_WORD_COUNT];
    uint32_t poison_a[LINE_WORD_COUNT];
    uint32_t before_a[LINE_WORD_COUNT];
    uint32_t before_b[LINE_WORD_COUNT];
    uint32_t before_c[LINE_WORD_COUNT];
    uint32_t after_first_a[LINE_WORD_COUNT];
    uint32_t after_first_b[LINE_WORD_COUNT];
    uint32_t after_first_c[LINE_WORD_COUNT];
    uint32_t cached_after_poison_a[LINE_WORD_COUNT];
    uint32_t after_cached_read_a[LINE_WORD_COUNT];
    uint32_t after_second_a[LINE_WORD_COUNT];
    uint32_t after_second_b[LINE_WORD_COUNT];
    uint32_t after_second_c[LINE_WORD_COUNT];
    uint32_t cached_final_b[LINE_WORD_COUNT];
    uint32_t cached_final_c[LINE_WORD_COUNT];
    uint32_t first_status_before;
    uint32_t first_cause_before;
    uint32_t first_interrupt_before;
    uint32_t first_status_after;
    uint32_t first_cause_after;
    uint32_t first_interrupt_after;
    uint32_t second_status_before;
    uint32_t second_cause_before;
    uint32_t second_interrupt_before;
    uint32_t second_status_after;
    uint32_t second_cause_after;
    uint32_t second_interrupt_after;
} Cache1bRow;

typedef struct Cache1bRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t target_state_count;
    uint32_t target_offset_count;
    uint32_t repeat_count;
    uint32_t row_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t data_buffer_storage_cached;
    uint32_t data_buffer_storage_end_cached;
    uint32_t data_buffer_cached;
    uint32_t data_buffer_uncached;
    uint32_t critical_leaf_start;
    uint32_t critical_leaf_end;
    uint32_t reserved0;
    uint32_t reserved1;
    uint32_t reserved2;
    Cache1bRow rows[ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} Cache1bRecord;

extern void psprecomp_cache1b_trial(Cache1bRow *row_uncached);
extern unsigned char psprecomp_cache1b_trial_start[];
extern unsigned char psprecomp_cache1b_trial_end[];

static Cache1bRecord record;
static uint32_t data_buffer[DATA_BUFFER_BYTES / sizeof(uint32_t)]
    __attribute__((aligned(8192)));

static void *cached_pointer(void *pointer)
{
    uintptr_t raw = (uintptr_t)pointer;
    return (void *)(0x80000000u | (raw & CACHE_PHYS_MASK));
}

static void *uncached_pointer(void *pointer)
{
    uintptr_t raw = (uintptr_t)pointer;
    return (void *)(0xA0000000u | (raw & CACHE_PHYS_MASK));
}

static Cache1bRecord *uncached_record(void)
{
    return (Cache1bRecord *)uncached_pointer(&record);
}

static void *aligned_data_window(void)
{
    uintptr_t raw = (uintptr_t)cached_pointer(data_buffer);
    uintptr_t aligned = ((raw & CACHE_PHYS_MASK) + 0x1FFFu) & ~(uintptr_t)0x1FFFu;
    return (void *)(0x80000000u | aligned);
}

static uint32_t cache_low_index(void *pointer)
{
    return (uint32_t)((uintptr_t)pointer & CACHE_INDEX_MASK);
}

static void fill_pattern(uint32_t *line, uint32_t prefix, uint32_t row, uint32_t salt)
{
    uint32_t index;
    for (index = 0; index < LINE_WORD_COUNT; ++index) {
        line[index] = prefix ^ (row << 8) ^ salt ^ index;
    }
}

static void copy_ascii64(unsigned char destination[64], const char *source)
{
    uint32_t index;
    for (index = 0; index < 64u; ++index) {
        destination[index] = (unsigned char)source[index];
    }
}

static void initialize_record_header(Cache1bRecord *out, void *data_cached, void *data_uncached)
{
    const unsigned char magic[8] = {'P','S','P','C','1','B','0','4'};
    uint32_t index;
    for (index = 0; index < 8u; ++index) out->magic[index] = magic[index];
    out->schema_version = 1u;
    out->payload_version = PSPRECOMP_CACHE1B_PAYLOAD_VERSION_NUMBER;
    copy_ascii64(out->source_bundle_sha256, PSPRECOMP_CACHE1B_SOURCE_BUNDLE_SHA256);
    copy_ascii64(out->sequence_words_sha256, PSPRECOMP_CACHE1B_SEQUENCE_WORDS_SHA256);
    copy_ascii64(out->trace_profile_sha256, PSPRECOMP_CACHE1B_TRACE_PROFILE_SHA256);
    out->module_uid = sceKernelGetModuleIdByAddress(&module_info);
    out->target_state_count = TARGET_STATE_COUNT;
    out->target_offset_count = TARGET_OFFSET_COUNT;
    out->repeat_count = REPEAT_COUNT;
    out->row_count = ROW_COUNT;
    out->completed_rows = 0u;
    out->fatal_stage = 0u;
    out->data_buffer_storage_cached = (uint32_t)(uintptr_t)cached_pointer(data_buffer);
    out->data_buffer_storage_end_cached = out->data_buffer_storage_cached + DATA_BUFFER_BYTES;
    out->data_buffer_cached = (uint32_t)(uintptr_t)data_cached;
    out->data_buffer_uncached = (uint32_t)(uintptr_t)data_uncached;
    out->critical_leaf_start = (uint32_t)(uintptr_t)psprecomp_cache1b_trial_start;
    out->critical_leaf_end = (uint32_t)(uintptr_t)psprecomp_cache1b_trial_end;
    out->reserved0 = 0u;
    out->reserved1 = 0u;
    out->reserved2 = 0u;
}

static int initialize_row(Cache1bRow *row, uint32_t state, uint32_t target_offset,
                          uint32_t repeat, uint32_t ordinal, uint8_t *data_cached,
                          uint8_t *data_uncached)
{
    uint8_t *a_cached = data_cached + 0x1000u;
    uint8_t *b_cached = a_cached + CACHE_WAY_DELTA;
    uint8_t *c_cached = a_cached + 0x80u;
    uint8_t *a_uncached = data_uncached + 0x1000u;
    uint8_t *b_uncached = a_uncached + CACHE_WAY_DELTA;
    uint8_t *c_uncached = a_uncached + 0x80u;
    uint32_t index;
    if (cache_low_index(a_cached) != cache_low_index(b_cached)) return 0;
    if (cache_low_index(a_cached) == cache_low_index(c_cached)) return 0;
    if ((uintptr_t)(b_cached + CACHE_LINE_BYTES) > (uintptr_t)(data_cached + DATA_BUFFER_BYTES)) return 0;
    row->target_state = state;
    row->target_offset = target_offset;
    row->repeat_index = repeat;
    row->execution_ordinal = ordinal;
    row->a_cached = (uint32_t)(uintptr_t)a_cached;
    row->a_uncached = (uint32_t)(uintptr_t)a_uncached;
    row->b_cached = (uint32_t)(uintptr_t)b_cached;
    row->b_uncached = (uint32_t)(uintptr_t)b_uncached;
    row->c_cached = (uint32_t)(uintptr_t)c_cached;
    row->c_uncached = (uint32_t)(uintptr_t)c_uncached;
    row->operand = (uint32_t)(uintptr_t)(a_cached + target_offset);
    row->expected_same_index_delta = CACHE_WAY_DELTA;
    row->expected_off_index_delta = 0x80u;
    row->line_bytes = CACHE_LINE_BYTES;
    row->entry_interrupt = 0u;
    row->setup_interrupt = 0u;
    row->exit_interrupt = 0u;
    row->taglo_before = 0u;
    row->taghi_before = 0u;
    row->precondition_flags = 0u;
    row->runtime_guard_flags = 0u;
    row->fatal_stage = 0u;
    fill_pattern(row->seed_a, 0x11110000u, ordinal, 0x000000A0u);
    fill_pattern(row->seed_b, 0x22220000u, ordinal, 0x000000B0u);
    fill_pattern(row->seed_c, 0x33330000u, ordinal, 0x000000C0u);
    fill_pattern(row->dirty_a, 0x44440000u, ordinal, 0x000000A0u);
    fill_pattern(row->dirty_b, 0x55550000u, ordinal, 0x000000B0u);
    fill_pattern(row->dirty_c, 0x66660000u, ordinal, 0x000000C0u);
    fill_pattern(row->poison_a, 0x77770000u, ordinal, 0x000000A0u);
    for (index = 0; index < LINE_WORD_COUNT; ++index) {
        row->before_a[index] = 0u;
        row->before_b[index] = 0u;
        row->before_c[index] = 0u;
        row->after_first_a[index] = 0u;
        row->after_first_b[index] = 0u;
        row->after_first_c[index] = 0u;
        row->cached_after_poison_a[index] = 0u;
        row->after_cached_read_a[index] = 0u;
        row->after_second_a[index] = 0u;
        row->after_second_b[index] = 0u;
        row->after_second_c[index] = 0u;
        row->cached_final_b[index] = 0u;
        row->cached_final_c[index] = 0u;
    }
    row->first_status_before = 0u;
    row->first_cause_before = 0u;
    row->first_interrupt_before = 0u;
    row->first_status_after = 0u;
    row->first_cause_after = 0u;
    row->first_interrupt_after = 0u;
    row->second_status_before = 0u;
    row->second_cause_before = 0u;
    row->second_interrupt_before = 0u;
    row->second_status_after = 0u;
    row->second_cause_after = 0u;
    row->second_interrupt_after = 0u;
    return 1;
}

static int write_record(Cache1bRecord *out)
{
    SceUID fd = sceIoOpen("host0:/psprecomp_cache1b_enabled_latch_v4.bin",
                          PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0777);
    int written;
    int close_result;
    if (fd < 0) {
        out->fatal_stage = FATAL_WRITE_OPEN;
        return (int)fd;
    }
    written = sceIoWrite(fd, out, sizeof(Cache1bRecord));
    close_result = sceIoClose(fd);
    if (close_result < 0) {
        out->fatal_stage = FATAL_WRITE_CLOSE;
        return close_result;
    }
    if (written != (int)sizeof(Cache1bRecord)) {
        out->fatal_stage = FATAL_WRITE_SIZE;
        return -1;
    }
    return 0;
}

int module_start(SceSize args, void *argp)
{
    Cache1bRecord *out = uncached_record();
    uint8_t *data_cached = (uint8_t *)aligned_data_window();
    uint8_t *data_uncached = (uint8_t *)uncached_pointer(data_cached);
    uint32_t ordinal = 0u;
    uint32_t repeat;
    uint32_t offset_index;
    uint32_t state;
    static const uint32_t offsets[TARGET_OFFSET_COUNT] = {0x2Cu};
    (void)args;
    (void)argp;
    sceKernelDcacheWBinvAll();
    initialize_record_header(out, data_cached, data_uncached);
    if (((uintptr_t)data_cached & 0x1FFFu) != 0u) {
        out->fatal_stage = FATAL_BUFFER_ALIGNMENT;
        return write_record(out);
    }
    if ((uintptr_t)(data_cached + 0x1000u + CACHE_WAY_DELTA + CACHE_LINE_BYTES) >
        (uintptr_t)(((uint8_t *)cached_pointer(data_buffer)) + DATA_BUFFER_BYTES)) {
        out->fatal_stage = FATAL_BUFFER_BOUNDS;
        return write_record(out);
    }
    for (repeat = 0; repeat < REPEAT_COUNT; ++repeat) {
        for (offset_index = 0; offset_index < TARGET_OFFSET_COUNT; ++offset_index) {
            for (state = 0; state < TARGET_STATE_COUNT; ++state) {
                Cache1bRow *row = &out->rows[ordinal];
                if (!initialize_row(row, state, offsets[offset_index], repeat, ordinal, data_cached, data_uncached)) {
                    out->fatal_stage = FATAL_BUFFER_BOUNDS;
                    return write_record(out);
                }
                sceKernelDcacheWBinvAll();
                psprecomp_cache1b_trial(row);
                out->completed_rows = ordinal + 1u;
                ++ordinal;
            }
        }
    }
    out->record_size = sizeof(Cache1bRecord);
    out->end_magic = RECORD_END_MAGIC;
    sceKernelDcacheWBinvAll();
    return write_record(out);
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
