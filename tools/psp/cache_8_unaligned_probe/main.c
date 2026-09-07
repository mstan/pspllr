#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psploadcore.h>
#include <pspmoduleinfo.h>

#include "build_id.h"

extern void sceKernelDcacheWBinvAll(void);
extern void sceKernelIcacheClearAll(void);

PSP_MODULE_INFO("psprecomp_c8u", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                                    PSP_MODULE_SINGLE_START, 1, 0);

#define OPERAND_OFFSET_COUNT 3u
#define TARGET_MODE_COUNT 2u
#define FILL_ORDER_COUNT 2u
#define TOUCH_COUNT 2u
#define REPEAT_COUNT 2u
#define ROW_COUNT (OPERAND_OFFSET_COUNT * TARGET_MODE_COUNT * FILL_ORDER_COUNT * TOUCH_COUNT * REPEAT_COUNT)
#define CODE_BUFFER_BYTES 32768u
#define CACHE_LINE_BYTES 64u
#define LINE_WORD_COUNT 16u
#define CACHE_WAY_DELTA 0x2000u
#define CACHE_INDEX_MASK 0x00001FC0u
#define CACHE_PHYS_MASK 0x1FFFFFFFu
#define RECORD_END_MAGIC 0x3843575Au

#define TARGET_HIT_A 0u
#define TARGET_MISS_M 1u
#define OPERAND_OFFSET_ALIGNED 0u
#define OPERAND_OFFSET_REACHED_28 1u
#define OPERAND_OFFSET_LAST_WORD_3C 2u
#define FILL_A_THEN_B 0u
#define FILL_B_THEN_A 1u
#define TOUCH_NONE 0u
#define TOUCH_A 1u

#define OLD_ADDIU 0x24420001u
#define NEW_ADDIU 0x24420002u
#define M_NEW_ADDIU 0x24420003u
#define EXPECTED_OLD_SUM 16u
#define EXPECTED_NEW_SUM 32u
#define EXPECTED_M_NEW_SUM 48u

#define FATAL_BUFFER_ALIGNMENT 1u
#define FATAL_BUFFER_BOUNDS 2u
#define FATAL_LEAF_INDEX_CONFLICT 3u
#define FATAL_WRITE_OPEN 5u
#define FATAL_WRITE_CLOSE 6u
#define FATAL_WRITE_SIZE 7u

#define GUARD_A_B_SAME_INDEX 0x00000001u
#define GUARD_C_OFF_INDEX 0x00000002u
#define GUARD_M_SAME_INDEX 0x00000004u
#define GUARD_D_OFF_INDEX 0x00000008u
#define GUARD_RETURNS_CLEAR 0x00000010u
#define GUARD_LEAF_CLEAR 0x00000020u
#define REQUIRED_GUARD_FLAGS 0x0000003Fu

#define PRECONDITION_WARM_C 0x00000001u
#define PRECONDITION_WARM_A_B 0x00000002u
#define PRECONDITION_MUTATED_ABC 0x00000004u
#define PRECONDITION_STALE_ABC 0x00000008u
#define PRECONDITION_TOUCHED_A 0x00000010u
#define PRECONDITION_DIRTY_D 0x00000020u
#define PRECONDITION_M_LEFT_COLD 0x00000040u

#define RUNTIME_CACHE8_EXECUTED 0x00000001u
#define RUNTIME_D_CONTROL_READ 0x00000002u
#define RUNTIME_M_MUTATED_AND_FETCHED 0x00000004u
#define RUNTIME_TAG_ZERO_WRITTEN 0x00000008u
#define RUNTIME_IRQ_RESTORED 0x00000010u

#define A_OFFSET 0x1800u
#define B_OFFSET (A_OFFSET + CACHE_WAY_DELTA)
#define M_OFFSET (A_OFFSET + 2u * CACHE_WAY_DELTA)
#define C_OFFSET (A_OFFSET + 0x80u)
#define D_OFFSET (A_OFFSET + 0x180u)

#if M_OFFSET + 2u * CACHE_LINE_BYTES > CODE_BUFFER_BYTES
#error code buffer too small
#endif

typedef struct Cache8Row {
    uint32_t operand_offset;
    uint32_t target_mode;
    uint32_t fill_order;
    uint32_t touch_kind;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t a_cached;
    uint32_t a_uncached;
    uint32_t b_cached;
    uint32_t b_uncached;
    uint32_t c_cached;
    uint32_t c_uncached;
    uint32_t m_cached;
    uint32_t m_uncached;
    uint32_t d_cached;
    uint32_t d_uncached;
    uint32_t a_return_cached;
    uint32_t b_return_cached;
    uint32_t c_return_cached;
    uint32_t m_return_cached;
    uint32_t operand_base;
    uint32_t executed_ea;
    uint32_t line_bytes;
    uint32_t expected_old_sum;
    uint32_t expected_new_sum;
    uint32_t entry_interrupt;
    uint32_t disabled_interrupt;
    uint32_t restored_interrupt;
    uint32_t taglo_before;
    uint32_t taghi_before;
    uint32_t precondition_flags;
    uint32_t runtime_guard_flags;
    uint32_t fatal_stage;
    uint32_t d_seed[LINE_WORD_COUNT];
    uint32_t d_dirty[LINE_WORD_COUNT];
    uint32_t before_d[LINE_WORD_COUNT];
    uint32_t cached_after_d[LINE_WORD_COUNT];
    uint32_t after_d[LINE_WORD_COUNT];
    uint32_t warm_c_result;
    uint32_t warm_first_result;
    uint32_t warm_second_result;
    uint32_t stale_c_result;
    uint32_t stale_a_result;
    uint32_t stale_b_result;
    uint32_t touch_result;
    uint32_t after_c_result;
    uint32_t after_b_result;
    uint32_t after_a_result;
    uint32_t after_m_result;
} Cache8Row;

typedef struct Cache8Record {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t target_mode_count;
    uint32_t fill_order_count;
    uint32_t touch_count;
    uint32_t repeat_count;
    uint32_t row_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t code_buffer_storage_cached;
    uint32_t code_buffer_storage_end_cached;
    uint32_t code_buffer_cached;
    uint32_t code_buffer_uncached;
    uint32_t critical_leaf_start;
    uint32_t critical_leaf_end;
    uint32_t reserved0;
    uint32_t reserved1;
    Cache8Row rows[ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} Cache8Record;

extern void psprecomp_cache8_trial(Cache8Row *row_uncached);
extern unsigned char psprecomp_cache8_trial_start[];
extern unsigned char psprecomp_cache8_trial_end[];

static Cache8Record record;
static uint32_t code_buffer[CODE_BUFFER_BYTES / sizeof(uint32_t)]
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

static void *aligned_code_window(void)
{
    uintptr_t raw = (uintptr_t)cached_pointer(code_buffer);
    uintptr_t aligned = ((raw & CACHE_PHYS_MASK) + 0x1FFFu) & ~(uintptr_t)0x1FFFu;
    return (void *)(0x80000000u | aligned);
}

static uint32_t cache_low_index(const void *pointer)
{
    return (uint32_t)((uintptr_t)pointer & CACHE_INDEX_MASK);
}

static int line_range_conflicts(uintptr_t start, uintptr_t end, uint32_t low_index)
{
    uintptr_t cursor;
    for (cursor = start & ~(uintptr_t)(CACHE_LINE_BYTES - 1u);
         cursor < end;
         cursor += CACHE_LINE_BYTES) {
        if (((uint32_t)cursor & CACHE_INDEX_MASK) == low_index) {
            return 1;
        }
    }
    return 0;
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
    for (index = 0; index < 64u; ++index) destination[index] = (unsigned char)source[index];
}

static void write_line(volatile uint32_t *line, uint32_t word)
{
    uint32_t index;
    for (index = 0; index < LINE_WORD_COUNT; ++index) line[index] = word;
}

static void emit_generated_function(volatile uint32_t *line, volatile uint32_t *return_line)
{
    write_line(line, OLD_ADDIU);
    return_line[0] = 0x03E00008u;
    return_line[1] = 0x00000000u;
    return_line[2] = 0x00000000u;
    return_line[3] = 0x00000000u;
}

static uint32_t validate_layout(void *a_cached, void *b_cached, void *c_cached,
                                void *m_cached, void *d_cached, void *a_return,
                                void *b_return, void *c_return, void *m_return)
{
    uintptr_t base = (uintptr_t)cached_pointer(code_buffer);
    uintptr_t end = base + CODE_BUFFER_BYTES;
    uintptr_t a = (uintptr_t)a_cached;
    uintptr_t b = (uintptr_t)b_cached;
    uintptr_t c = (uintptr_t)c_cached;
    uintptr_t m = (uintptr_t)m_cached;
    uintptr_t d = (uintptr_t)d_cached;
    uintptr_t ar = (uintptr_t)a_return;
    uintptr_t br = (uintptr_t)b_return;
    uintptr_t cr = (uintptr_t)c_return;
    uintptr_t mr = (uintptr_t)m_return;
    uint32_t a_index = cache_low_index(a_cached);
    uint32_t guard = 0u;
    if (!(base <= a && a + 2u * CACHE_LINE_BYTES <= end &&
          base <= b && b + 2u * CACHE_LINE_BYTES <= end &&
          base <= c && c + 2u * CACHE_LINE_BYTES <= end &&
          base <= m && m + 2u * CACHE_LINE_BYTES <= end &&
          base <= d && d + CACHE_LINE_BYTES <= end)) {
        return 0u;
    }
    if (b == a + CACHE_WAY_DELTA && cache_low_index(a_cached) == cache_low_index(b_cached)) {
        guard |= GUARD_A_B_SAME_INDEX;
    }
    if (c == a + 0x80u && cache_low_index(a_cached) != cache_low_index(c_cached)) {
        guard |= GUARD_C_OFF_INDEX;
    }
    if (m == a + 2u * CACHE_WAY_DELTA && cache_low_index(a_cached) == cache_low_index(m_cached)) {
        guard |= GUARD_M_SAME_INDEX;
    }
    if (d == a + 0x180u && cache_low_index(a_cached) != cache_low_index(d_cached) &&
        cache_low_index(c_cached) != cache_low_index(d_cached)) {
        guard |= GUARD_D_OFF_INDEX;
    }
    if (ar == a + CACHE_LINE_BYTES && br == b + CACHE_LINE_BYTES &&
        cr == c + CACHE_LINE_BYTES && mr == m + CACHE_LINE_BYTES &&
        cache_low_index(a_return) != a_index && cache_low_index(b_return) != a_index &&
        cache_low_index(c_return) != a_index && cache_low_index(m_return) != a_index &&
        cache_low_index(a_return) != cache_low_index(c_cached) &&
        cache_low_index(b_return) != cache_low_index(c_cached) &&
        cache_low_index(c_return) != cache_low_index(c_cached) &&
        cache_low_index(m_return) != cache_low_index(c_cached)) {
        guard |= GUARD_RETURNS_CLEAR;
    }
    if (!line_range_conflicts((uintptr_t)psprecomp_cache8_trial_start,
                              (uintptr_t)psprecomp_cache8_trial_end, a_index) &&
        !line_range_conflicts((uintptr_t)psprecomp_cache8_trial_start,
                              (uintptr_t)psprecomp_cache8_trial_end, cache_low_index(c_cached)) &&
        !line_range_conflicts((uintptr_t)psprecomp_cache8_trial_start,
                              (uintptr_t)psprecomp_cache8_trial_end, cache_low_index(d_cached))) {
        guard |= GUARD_LEAF_CLEAR;
    }
    return guard;
}

static uint32_t operand_offset_value(uint32_t index)
{
    if (index == OPERAND_OFFSET_REACHED_28) return 0x28u;
    if (index == OPERAND_OFFSET_LAST_WORD_3C) return 0x3Cu;
    return 0u;
}

static int initialize_row(Cache8Row *row, uint32_t operand_offset_index,
                          uint32_t target_mode, uint32_t fill_order,
                          uint32_t touch_kind, uint32_t repeat, uint32_t ordinal,
                          uint8_t *code_cached, uint8_t *code_uncached)
{
    uint8_t *a_cached = code_cached + A_OFFSET;
    uint8_t *b_cached = code_cached + B_OFFSET;
    uint8_t *m_cached = code_cached + M_OFFSET;
    uint8_t *c_cached = code_cached + C_OFFSET;
    uint8_t *d_cached = code_cached + D_OFFSET;
    uint8_t *a_uncached = code_uncached + A_OFFSET;
    uint8_t *b_uncached = code_uncached + B_OFFSET;
    uint8_t *m_uncached = code_uncached + M_OFFSET;
    uint8_t *c_uncached = code_uncached + C_OFFSET;
    uint8_t *d_uncached = code_uncached + D_OFFSET;
    uint8_t *a_return = a_cached + CACHE_LINE_BYTES;
    uint8_t *b_return = b_cached + CACHE_LINE_BYTES;
    uint8_t *m_return = m_cached + CACHE_LINE_BYTES;
    uint8_t *c_return = c_cached + CACHE_LINE_BYTES;
    uint32_t index;
    uint8_t *target = target_mode == TARGET_MISS_M ? m_cached : a_cached;
    uint32_t operand_offset = operand_offset_value(operand_offset_index);

    row->operand_offset = operand_offset;
    row->target_mode = target_mode;
    row->fill_order = fill_order;
    row->touch_kind = touch_kind;
    row->repeat_index = repeat;
    row->execution_ordinal = ordinal;
    row->a_cached = (uint32_t)(uintptr_t)a_cached;
    row->a_uncached = (uint32_t)(uintptr_t)a_uncached;
    row->b_cached = (uint32_t)(uintptr_t)b_cached;
    row->b_uncached = (uint32_t)(uintptr_t)b_uncached;
    row->c_cached = (uint32_t)(uintptr_t)c_cached;
    row->c_uncached = (uint32_t)(uintptr_t)c_uncached;
    row->m_cached = (uint32_t)(uintptr_t)m_cached;
    row->m_uncached = (uint32_t)(uintptr_t)m_uncached;
    row->d_cached = (uint32_t)(uintptr_t)d_cached;
    row->d_uncached = (uint32_t)(uintptr_t)d_uncached;
    row->a_return_cached = (uint32_t)(uintptr_t)a_return;
    row->b_return_cached = (uint32_t)(uintptr_t)b_return;
    row->c_return_cached = (uint32_t)(uintptr_t)c_return;
    row->m_return_cached = (uint32_t)(uintptr_t)m_return;
    row->operand_base = (uint32_t)(uintptr_t)(target + operand_offset);
    row->executed_ea = row->operand_base;
    row->line_bytes = CACHE_LINE_BYTES;
    row->expected_old_sum = EXPECTED_OLD_SUM;
    row->expected_new_sum = EXPECTED_NEW_SUM;
    row->entry_interrupt = 0u;
    row->disabled_interrupt = 0u;
    row->restored_interrupt = 0u;
    row->taglo_before = 0u;
    row->taghi_before = 0u;
    row->precondition_flags = 0u;
    row->runtime_guard_flags = 0u;
    row->fatal_stage = 0u;
    fill_pattern(row->d_seed, 0xD5EED000u, ordinal, 0x000000D0u);
    fill_pattern(row->d_dirty, 0xD1770000u, ordinal, 0x000000D1u);
    for (index = 0; index < LINE_WORD_COUNT; ++index) {
        row->before_d[index] = 0u;
        row->cached_after_d[index] = 0u;
        row->after_d[index] = 0u;
    }
    row->warm_c_result = 0u;
    row->warm_first_result = 0u;
    row->warm_second_result = 0u;
    row->stale_c_result = 0u;
    row->stale_a_result = 0u;
    row->stale_b_result = 0u;
    row->touch_result = 0u;
    row->after_c_result = 0u;
    row->after_b_result = 0u;
    row->after_a_result = 0u;
    row->after_m_result = 0u;
    return validate_layout(a_cached, b_cached, c_cached, m_cached, d_cached,
                           a_return, b_return, c_return, m_return) == REQUIRED_GUARD_FLAGS;
}

static void initialize_record_header(Cache8Record *out, void *code_cached, void *code_uncached)
{
    const unsigned char magic[8] = {'P','S','P','C','8','U','0','1'};
    uint32_t index;
    for (index = 0; index < 8u; ++index) out->magic[index] = magic[index];
    out->schema_version = 1u;
    out->payload_version = PSPRECOMP_CACHE8_PAYLOAD_VERSION_NUMBER;
    copy_ascii64(out->source_bundle_sha256, PSPRECOMP_CACHE8_SOURCE_BUNDLE_SHA256);
    copy_ascii64(out->sequence_words_sha256, PSPRECOMP_CACHE8_SEQUENCE_WORDS_SHA256);
    copy_ascii64(out->trace_profile_sha256, PSPRECOMP_CACHE8_TRACE_PROFILE_SHA256);
    out->module_uid = sceKernelGetModuleIdByAddress(&module_info);
    out->target_mode_count = TARGET_MODE_COUNT;
    out->fill_order_count = FILL_ORDER_COUNT;
    out->touch_count = TOUCH_COUNT;
    out->repeat_count = REPEAT_COUNT;
    out->row_count = ROW_COUNT;
    out->completed_rows = 0u;
    out->fatal_stage = 0u;
    out->code_buffer_storage_cached = (uint32_t)(uintptr_t)cached_pointer(code_buffer);
    out->code_buffer_storage_end_cached = out->code_buffer_storage_cached + CODE_BUFFER_BYTES;
    out->code_buffer_cached = (uint32_t)(uintptr_t)code_cached;
    out->code_buffer_uncached = (uint32_t)(uintptr_t)code_uncached;
    out->critical_leaf_start = (uint32_t)(uintptr_t)psprecomp_cache8_trial_start;
    out->critical_leaf_end = (uint32_t)(uintptr_t)psprecomp_cache8_trial_end;
    out->reserved0 = 0u;
    out->reserved1 = 0u;
}

static int write_record_file(void)
{
    int descriptor;
    int written;
    int closed;
    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;
    sceKernelDcacheWBinvAll();
    descriptor = sceIoOpen("host0:/psprecomp_cache8_unaligned_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0666);
    if (descriptor < 0) return descriptor;
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) return written < 0 ? written : -1;
    if (closed < 0) return closed;
    return 0;
}

int module_start(SceSize args, void *argp)
{
    uint8_t *code_cached;
    uint8_t *code_uncached;
    uint32_t target_mode;
    uint32_t fill_order;
    uint32_t touch_kind;
    uint32_t repeat;
    uint32_t ordinal = 0u;
    int result;
    (void)args;
    (void)argp;

    code_cached = (uint8_t *)aligned_code_window();
    code_uncached = (uint8_t *)uncached_pointer(code_cached);
    initialize_record_header(&record, code_cached, code_uncached);
    if (((uintptr_t)code_cached & 0x1FFFu) != 0u) {
        record.fatal_stage = FATAL_BUFFER_ALIGNMENT;
        return write_record_file();
    }
    if ((uintptr_t)(code_cached + M_OFFSET + 2u * CACHE_LINE_BYTES) >
        (uintptr_t)cached_pointer(code_buffer) + CODE_BUFFER_BYTES) {
        record.fatal_stage = FATAL_BUFFER_BOUNDS;
        return write_record_file();
    }

    for (uint32_t operand_offset_index = 0u;
         operand_offset_index < OPERAND_OFFSET_COUNT; ++operand_offset_index) {
        for (target_mode = 0u; target_mode < TARGET_MODE_COUNT; ++target_mode) {
            for (fill_order = 0u; fill_order < FILL_ORDER_COUNT; ++fill_order) {
                for (touch_kind = 0u; touch_kind < TOUCH_COUNT; ++touch_kind) {
                    for (repeat = 0u; repeat < REPEAT_COUNT; ++repeat) {
                        Cache8Row *row = &record.rows[ordinal];
                        Cache8Row *row_uncached = (Cache8Row *)uncached_pointer(row);
                        volatile uint32_t *a_uncached = (volatile uint32_t *)(code_uncached + A_OFFSET);
                        volatile uint32_t *b_uncached = (volatile uint32_t *)(code_uncached + B_OFFSET);
                        volatile uint32_t *c_uncached = (volatile uint32_t *)(code_uncached + C_OFFSET);
                        volatile uint32_t *m_uncached = (volatile uint32_t *)(code_uncached + M_OFFSET);
                        volatile uint32_t *a_return_uncached = (volatile uint32_t *)(code_uncached + A_OFFSET + CACHE_LINE_BYTES);
                        volatile uint32_t *b_return_uncached = (volatile uint32_t *)(code_uncached + B_OFFSET + CACHE_LINE_BYTES);
                        volatile uint32_t *c_return_uncached = (volatile uint32_t *)(code_uncached + C_OFFSET + CACHE_LINE_BYTES);
                        volatile uint32_t *m_return_uncached = (volatile uint32_t *)(code_uncached + M_OFFSET + CACHE_LINE_BYTES);
                        sceKernelDcacheWBinvAll();
                        emit_generated_function(a_uncached, a_return_uncached);
                        emit_generated_function(b_uncached, b_return_uncached);
                        emit_generated_function(c_uncached, c_return_uncached);
                        emit_generated_function(m_uncached, m_return_uncached);
                        sceKernelDcacheWBinvAll();
                        sceKernelIcacheClearAll();
                        if (!initialize_row(row_uncached, operand_offset_index,
                                            target_mode, fill_order, touch_kind,
                                            repeat, ordinal, code_cached,
                                            code_uncached)) {
                            row_uncached->fatal_stage = FATAL_LEAF_INDEX_CONFLICT;
                            record.fatal_stage = FATAL_LEAF_INDEX_CONFLICT;
                            return write_record_file();
                        }
                        psprecomp_cache8_trial(row_uncached);
                        ++record.completed_rows;
                        sceKernelIcacheClearAll();
                        sceKernelDcacheWBinvAll();
                        ++ordinal;
                    }
                }
            }
        }
    }

    result = write_record_file();
    if (result < 0 && record.fatal_stage == 0u) record.fatal_stage = FATAL_WRITE_OPEN;
    return result;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
