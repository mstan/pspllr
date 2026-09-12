#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_c1bbfc", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                                      PSP_MODULE_SINGLE_START, 1, 0);

#define REPEAT_COUNT 2u
#define ROW_COUNT REPEAT_COUNT
#define DATA_BUFFER_BYTES 65536u
#define CACHE_LINE_BYTES 64u
#define LINE_WORD_COUNT 16u
#define CACHE_WAY_DELTA 0x2000u
#define CACHE_INDEX_MASK 0x00001FC0u
#define CACHE_PHYS_MASK 0x1FFFFFFFu
#define RECORD_END_MAGIC 0x31424643u
#define BFC_TARGET_LINE 0xBFC00A00u
#define BFC_TARGET_A0 0xBFC00A40u

#define FATAL_BUFFER_ALIGNMENT 1u
#define FATAL_BUFFER_BOUNDS 2u
#define FATAL_WRITE_OPEN 5u
#define FATAL_WRITE_CLOSE 6u
#define FATAL_WRITE_SIZE 7u
#define FATAL_ROW_GUARD 8u

typedef struct Cache1bBfcRow {
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t line_bytes;
    uint32_t cache_index;
    uint32_t config_value;
    uint32_t bfc_operand_a0;
    uint32_t bfc_tag_probe;
    uint32_t a_cached;
    uint32_t a_uncached;
    uint32_t b_cached;
    uint32_t b_uncached;
    uint32_t expected_way_delta;
    uint32_t entry_interrupt;
    uint32_t disabled_interrupt;
    uint32_t restored_interrupt;
    uint32_t taglo_before;
    uint32_t taghi_before;
    uint32_t initial_taglo;
    uint32_t initial_taghi;
    uint32_t initial_taglo_line;
    uint32_t initial_taghi_line;
    uint32_t pre_target_taglo;
    uint32_t pre_target_taghi;
    uint32_t pre_target_taglo_line;
    uint32_t pre_target_taghi_line;
    uint32_t after_target_taglo;
    uint32_t after_target_taghi;
    uint32_t after_target_taglo_line;
    uint32_t after_target_taghi_line;
    uint32_t first_status_before;
    uint32_t first_cause_before;
    uint32_t first_interrupt_before;
    uint32_t first_status_after;
    uint32_t first_cause_after;
    uint32_t first_interrupt_after;
    uint32_t precondition_flags;
    uint32_t runtime_guard_flags;
    uint32_t fatal_stage;
    uint32_t seed_a[LINE_WORD_COUNT];
    uint32_t seed_b[LINE_WORD_COUNT];
    uint32_t dirty_a[LINE_WORD_COUNT];
    uint32_t dirty_b[LINE_WORD_COUNT];
    uint32_t before_a[LINE_WORD_COUNT];
    uint32_t before_b[LINE_WORD_COUNT];
    uint32_t after_a[LINE_WORD_COUNT];
    uint32_t after_b[LINE_WORD_COUNT];
    uint32_t cached_final_a[LINE_WORD_COUNT];
    uint32_t cached_final_b[LINE_WORD_COUNT];
    uint32_t cleanup_a[LINE_WORD_COUNT];
    uint32_t cleanup_b[LINE_WORD_COUNT];
} Cache1bBfcRow;

typedef struct Cache1bBfcRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t repeat_count;
    uint32_t row_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t data_buffer_storage_cached;
    uint32_t data_buffer_storage_end_cached;
    uint32_t data_buffer_cached;
    uint32_t data_buffer_uncached;
    uint32_t bfc_target_line;
    uint32_t bfc_target_a0;
    uint32_t critical_leaf_start;
    uint32_t critical_leaf_end;
    uint32_t reserved0;
    uint32_t reserved1;
    uint32_t reserved2;
    Cache1bBfcRow rows[ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} Cache1bBfcRecord;

extern void psprecomp_cache1b_bfc_trial(Cache1bBfcRow *row_uncached);
extern unsigned char psprecomp_cache1b_bfc_trial_start[];
extern unsigned char psprecomp_cache1b_bfc_trial_end[];

static Cache1bBfcRecord record;
static uint32_t data_buffer[DATA_BUFFER_BYTES / sizeof(uint32_t)]
    __attribute__((aligned(32768)));
static int module_stop_allowed = 0;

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

static Cache1bBfcRecord *uncached_record(void)
{
    return (Cache1bBfcRecord *)uncached_pointer(&record);
}

static void *aligned_data_window(void)
{
    uintptr_t raw = (uintptr_t)cached_pointer(data_buffer);
    uintptr_t aligned = ((raw & CACHE_PHYS_MASK) + 0x7FFFu) & ~(uintptr_t)0x7FFFu;
    return (void *)(0x80000000u | aligned);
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

static void initialize_record_header(Cache1bBfcRecord *out, void *data_cached, void *data_uncached)
{
    const unsigned char magic[8] = {'P','S','P','B','F','C','0','2'};
    uint32_t index;
    for (index = 0; index < 8u; ++index) out->magic[index] = magic[index];
    out->schema_version = 1u;
    out->payload_version = PSPRECOMP_CACHE1B_BFC_PAYLOAD_VERSION_NUMBER;
    copy_ascii64(out->source_bundle_sha256, PSPRECOMP_CACHE1B_BFC_SOURCE_BUNDLE_SHA256);
    copy_ascii64(out->sequence_words_sha256, PSPRECOMP_CACHE1B_BFC_SEQUENCE_WORDS_SHA256);
    copy_ascii64(out->trace_profile_sha256, PSPRECOMP_CACHE1B_BFC_TRACE_PROFILE_SHA256);
    out->module_uid = sceKernelGetModuleIdByAddress(&module_info);
    out->repeat_count = REPEAT_COUNT;
    out->row_count = ROW_COUNT;
    out->completed_rows = 0u;
    out->fatal_stage = 0u;
    out->data_buffer_storage_cached = (uint32_t)(uintptr_t)cached_pointer(data_buffer);
    out->data_buffer_storage_end_cached = out->data_buffer_storage_cached + DATA_BUFFER_BYTES;
    out->data_buffer_cached = (uint32_t)(uintptr_t)data_cached;
    out->data_buffer_uncached = (uint32_t)(uintptr_t)data_uncached;
    out->bfc_target_line = BFC_TARGET_LINE;
    out->bfc_target_a0 = BFC_TARGET_A0;
    out->critical_leaf_start = (uint32_t)(uintptr_t)psprecomp_cache1b_bfc_trial_start;
    out->critical_leaf_end = (uint32_t)(uintptr_t)psprecomp_cache1b_bfc_trial_end;
    out->reserved0 = 0u;
    out->reserved1 = 0u;
    out->reserved2 = 0u;
}

static int initialize_row(Cache1bBfcRow *row, uint32_t repeat, uint32_t ordinal,
                          uint8_t *data_cached, uint8_t *data_uncached)
{
    uint8_t *a_cached = data_cached + 0x0A00u;
    uint8_t *b_cached = data_cached + 0x2A00u;
    uint8_t *a_uncached = data_uncached + 0x0A00u;
    uint8_t *b_uncached = data_uncached + 0x2A00u;
    uint32_t index;
    if (((uintptr_t)a_cached & CACHE_INDEX_MASK) != (BFC_TARGET_LINE & CACHE_INDEX_MASK)) return 0;
    if (((uintptr_t)b_cached & CACHE_INDEX_MASK) != (BFC_TARGET_LINE & CACHE_INDEX_MASK)) return 0;
    if ((uintptr_t)(b_cached + CACHE_LINE_BYTES) > (uintptr_t)(data_cached + DATA_BUFFER_BYTES)) return 0;
    row->repeat_index = repeat;
    row->execution_ordinal = ordinal;
    row->line_bytes = CACHE_LINE_BYTES;
    row->cache_index = BFC_TARGET_LINE & CACHE_INDEX_MASK;
    row->config_value = 0u;
    row->bfc_operand_a0 = BFC_TARGET_A0;
    row->bfc_tag_probe = BFC_TARGET_LINE;
    row->a_cached = (uint32_t)(uintptr_t)a_cached;
    row->a_uncached = (uint32_t)(uintptr_t)a_uncached;
    row->b_cached = (uint32_t)(uintptr_t)b_cached;
    row->b_uncached = (uint32_t)(uintptr_t)b_uncached;
    row->expected_way_delta = CACHE_WAY_DELTA;
    row->entry_interrupt = 0u;
    row->disabled_interrupt = 0u;
    row->restored_interrupt = 0u;
    row->taglo_before = 0u;
    row->taghi_before = 0u;
    row->initial_taglo = 0u;
    row->initial_taghi = 0u;
    row->initial_taglo_line = 0u;
    row->initial_taghi_line = 0u;
    row->pre_target_taglo = 0u;
    row->pre_target_taghi = 0u;
    row->pre_target_taglo_line = 0u;
    row->pre_target_taghi_line = 0u;
    row->after_target_taglo = 0u;
    row->after_target_taghi = 0u;
    row->after_target_taglo_line = 0u;
    row->after_target_taghi_line = 0u;
    row->first_status_before = 0u;
    row->first_cause_before = 0u;
    row->first_interrupt_before = 0u;
    row->first_status_after = 0u;
    row->first_cause_after = 0u;
    row->first_interrupt_after = 0u;
    row->precondition_flags = 0u;
    row->runtime_guard_flags = 0u;
    row->fatal_stage = 0u;
    fill_pattern(row->seed_a, 0x11110000u, ordinal, 0x000000A0u);
    fill_pattern(row->seed_b, 0x22220000u, ordinal, 0x000000B0u);
    fill_pattern(row->dirty_a, 0x33330000u, ordinal, 0x000000A0u);
    fill_pattern(row->dirty_b, 0x44440000u, ordinal, 0x000000B0u);
    for (index = 0; index < LINE_WORD_COUNT; ++index) {
        row->before_a[index] = 0u;
        row->before_b[index] = 0u;
        row->after_a[index] = 0u;
        row->after_b[index] = 0u;
        row->cached_final_a[index] = 0u;
        row->cached_final_b[index] = 0u;
        row->cleanup_a[index] = 0u;
        row->cleanup_b[index] = 0u;
    }
    return 1;
}

static int write_record(Cache1bBfcRecord *out)
{
    SceUID fd = sceIoOpen("host0:/psprecomp_cache1b_bfc_miss_v2.bin",
                          PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0777);
    int written;
    int close_result;
    if (fd < 0) {
        out->fatal_stage = FATAL_WRITE_OPEN;
        return (int)fd;
    }
    written = sceIoWrite(fd, out, sizeof(Cache1bBfcRecord));
    close_result = sceIoClose(fd);
    if (close_result < 0) {
        out->fatal_stage = FATAL_WRITE_CLOSE;
        return close_result;
    }
    if (written != (int)sizeof(Cache1bBfcRecord)) {
        out->fatal_stage = FATAL_WRITE_SIZE;
        return -1;
    }
    return 0;
}

int module_start(SceSize args, void *argp)
{
    Cache1bBfcRecord *out = uncached_record();
    uint8_t *data_cached = (uint8_t *)aligned_data_window();
    uint8_t *data_uncached = (uint8_t *)uncached_pointer(data_cached);
    uint32_t repeat;
    (void)args;
    (void)argp;
    module_stop_allowed = 0;
    initialize_record_header(out, data_cached, data_uncached);
    if (((uintptr_t)data_cached & 0x7FFFu) != 0u) {
        return FATAL_BUFFER_ALIGNMENT;
    }
    if ((uintptr_t)(data_cached + 0x2A00u + CACHE_LINE_BYTES) >
        (uintptr_t)(((uint8_t *)cached_pointer(data_buffer)) + DATA_BUFFER_BYTES)) {
        return FATAL_BUFFER_BOUNDS;
    }
    for (repeat = 0; repeat < REPEAT_COUNT; ++repeat) {
        Cache1bBfcRow *row = &out->rows[repeat];
        if (!initialize_row(row, repeat, repeat, data_cached, data_uncached)) {
            return FATAL_BUFFER_BOUNDS;
        }
        psprecomp_cache1b_bfc_trial(row);
        if (row->fatal_stage != 0u || row->restored_interrupt != row->entry_interrupt) {
            return FATAL_ROW_GUARD;
        }
        out->completed_rows = repeat + 1u;
    }
    out->record_size = sizeof(Cache1bBfcRecord);
    out->end_magic = RECORD_END_MAGIC;
    module_stop_allowed = 1;
    return write_record(out);
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return module_stop_allowed ? 0 : -1;
}
