#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psploadcore.h>
#include <pspmoduleinfo.h>

#include "build_id.h"

extern void sceKernelDcacheWBinvAll(void);
extern void sceKernelIcacheClearAll(void);

PSP_MODULE_INFO("psprecomp_c4elv3", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                                      PSP_MODULE_SINGLE_START, 1, 0);

#define SELECTOR_MODE_COUNT 2u
#define OPERAND_COUNT 2u
#define FILL_ORDER_COUNT 2u
#define TOUCH_COUNT 2u
#define TARGET_OFFSET_COUNT 2u
#define REPEAT_COUNT 2u
#define ROW_COUNT (SELECTOR_MODE_COUNT * OPERAND_COUNT * FILL_ORDER_COUNT * TOUCH_COUNT * TARGET_OFFSET_COUNT * REPEAT_COUNT)
#define CODE_BUFFER_BYTES 32768u
#define CACHE_LINE_BYTES 64u
#define CACHE_WAY_DELTA 0x2000u
#define CACHE_INDEX_MASK 0x00001FC0u
#define CACHE_INDEX_WAY_MASK 0x00003FC0u
#define CACHE_PHYS_MASK 0x1FFFFFFFu
#define RECORD_END_MAGIC 0x3345345Au
#define SELECTION_STRATEGY_RUNTIME_NONALIAS_V1 0x56334E41u
#define EXPECTED_OLD_SUM 16u
#define EXPECTED_NEW_SUM 32u
#define OLD_ADDIU 0x24420001u
#define NEW_ADDIU 0x24420002u
#define JR_RA 0x03E00008u

#define SELECTOR_SINGLE4 0u
#define SELECTOR_DOUBLE4 1u
#define OPERAND_LOW_INDEX 0u
#define OPERAND_HIGH_INDEX 1u
#define FILL_A_THEN_B 0u
#define FILL_B_THEN_A 1u
#define TOUCH_NONE 0u
#define TOUCH_A 1u

#define FATAL_TARGET_SELECTION 1u
#define FATAL_LEAF_INDEX_CONFLICT 2u
#define FATAL_WRITE_OPEN 5u
#define FATAL_WRITE_CLOSE 6u
#define FATAL_WRITE_SIZE 7u

#define GUARD_BUFFER_ALIGNED 0x00000010u
#define GUARD_LEAF_CLEAR 0x00000020u
#define GUARD_RETURNS_CLEAR 0x00000040u
#define GUARD_BOUNDS 0x00000080u
#define GUARD_C_CONTROL 0x00000100u

#define PRECONDITION_WARM_A_OLD 0x00000001u
#define PRECONDITION_WARM_B_OLD 0x00000002u
#define PRECONDITION_STALE_A_OLD 0x00000004u
#define PRECONDITION_STALE_B_OLD 0x00000008u
#define PRECONDITION_TOUCH_A_OLD 0x00000010u
#define PRECONDITION_WARM_C_OLD 0x00000020u
#define PRECONDITION_STALE_C_OLD 0x00000040u

#define RUNTIME_SINGLE4_EXECUTED 0x00000001u
#define RUNTIME_DOUBLE4_EXECUTED 0x00000002u
#define RUNTIME_TAG_ZERO_WRITTEN 0x00000004u
#define RUNTIME_IRQ_RESTORED 0x00000008u

#define REQUIRED_GUARD_FLAGS (GUARD_BUFFER_ALIGNED | GUARD_LEAF_CLEAR | GUARD_RETURNS_CLEAR | GUARD_BOUNDS | GUARD_C_CONTROL)

typedef uint32_t (*GeneratedFunction)(void);

typedef struct Cache4IndexRow {
    uint32_t selector_mode;
    uint32_t operand_kind;
    uint32_t fill_order;
    uint32_t touch_kind;
    uint32_t target_offset;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t a_cached;
    uint32_t a_uncached;
    uint32_t b_cached;
    uint32_t b_uncached;
    uint32_t c_cached;
    uint32_t c_uncached;
    uint32_t a_return_cached;
    uint32_t b_return_cached;
    uint32_t c_return_cached;
    uint32_t operand_low_index;
    uint32_t operand_high_index;
    uint32_t executed_operand;
    uint32_t old_instruction;
    uint32_t new_instruction;
    uint32_t expected_old_sum;
    uint32_t expected_new_sum;
    uint32_t warm_c_result;
    uint32_t warm_first_result;
    uint32_t warm_second_result;
    uint32_t stale_c_result;
    uint32_t stale_a_result;
    uint32_t stale_b_result;
    uint32_t touch_result;
    uint32_t after_c_result;
    uint32_t after_a_result;
    uint32_t after_b_result;
    uint32_t entry_interrupt;
    uint32_t disabled_interrupt;
    uint32_t restored_interrupt;
    uint32_t taglo_before;
    uint32_t taghi_before;
    uint32_t precondition_flags;
    uint32_t runtime_guard_flags;
    uint32_t fatal_stage;
    uint32_t status_before;
    uint32_t cause_before;
    uint32_t latch_before;
    uint32_t status_after;
    uint32_t cause_after;
    uint32_t latch_after;
} Cache4IndexRow;

typedef struct Cache4IndexRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t selector_mode_count;
    uint32_t operand_count;
    uint32_t fill_order_count;
    uint32_t touch_count;
    uint32_t target_offset_count;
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
    uint32_t selection_strategy;
    uint32_t selected_target_offsets[TARGET_OFFSET_COUNT];
    Cache4IndexRow rows[ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} Cache4IndexRecord;

extern void psprecomp_cache4_index_trial(Cache4IndexRow *row,
                                         void *a_function,
                                         void *b_function,
                                         void *c_function);
extern unsigned char psprecomp_cache4_index_trial_start[];
extern unsigned char psprecomp_cache4_index_trial_end[];

static Cache4IndexRecord record;
static uint32_t code_buffer[CODE_BUFFER_BYTES / sizeof(uint32_t)]
    __attribute__((aligned(8192)));

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       uint32_t size)
{
    uint32_t index;
    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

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

static uint32_t cache_index_way(void *pointer)
{
    return (uint32_t)((uintptr_t)pointer & CACHE_INDEX_WAY_MASK);
}

static uint32_t cache_low_index(void *pointer)
{
    return (uint32_t)((uintptr_t)pointer & CACHE_INDEX_MASK);
}

static void fill_line(volatile uint32_t *line, uint32_t word)
{
    uint32_t index;
    for (index = 0; index < CACHE_LINE_BYTES / sizeof(uint32_t); ++index) {
        line[index] = word;
    }
}

static void emit_generated_function(volatile uint32_t *first_line,
                                    volatile uint32_t *return_line)
{
    fill_line(first_line, OLD_ADDIU);
    fill_line(return_line, 0u);
    return_line[0] = JR_RA;
    return_line[1] = 0u;
}

static int line_range_conflicts(uintptr_t start, uintptr_t end,
                                 uint32_t operand_low, uint32_t operand_high)
{
    uintptr_t line;
    if (end <= start) return 1;
    start &= ~(uintptr_t)(CACHE_LINE_BYTES - 1u);
    end = (end + CACHE_LINE_BYTES - 1u) & ~(uintptr_t)(CACHE_LINE_BYTES - 1u);
    for (line = start; line < end; line += CACHE_LINE_BYTES) {
        uint32_t index = (uint32_t)(line & CACHE_INDEX_WAY_MASK);
        if (index == operand_low || index == operand_high) return 1;
    }
    return 0;
}

static int line_conflicts(uintptr_t start, uintptr_t end, void *address)
{
    uint32_t index = cache_index_way(address);
    return line_range_conflicts(start, end, index, index);
}

static uint32_t validate_row_layout(void *a_cached, void *b_cached,
                                    void *c_cached, void *a_return,
                                    void *b_return, void *c_return,
                                    uint32_t operand_low,
                                    uint32_t operand_high)
{
    uintptr_t storage_raw = (uintptr_t)cached_pointer(code_buffer);
    uintptr_t storage_end_raw = storage_raw + CODE_BUFFER_BYTES;
    uintptr_t window_raw = (uintptr_t)aligned_code_window();
    uintptr_t a_raw = (uintptr_t)a_cached;
    uintptr_t b_raw = (uintptr_t)b_cached;
    uintptr_t c_raw = (uintptr_t)c_cached;
    uint32_t guard = 0;
    if ((window_raw & 0x1FFFu) == 0u) guard |= GUARD_BUFFER_ALIGNED;
    {
        uintptr_t base_phys = storage_raw & CACHE_PHYS_MASK;
        uintptr_t end_phys = storage_end_raw & CACHE_PHYS_MASK;
        uintptr_t a_phys = a_raw & CACHE_PHYS_MASK;
        uintptr_t b_phys = b_raw & CACHE_PHYS_MASK;
        uintptr_t c_phys = c_raw & CACHE_PHYS_MASK;
        if (a_phys >= base_phys && b_phys >= base_phys &&
            a_phys + 2u * CACHE_LINE_BYTES <= end_phys &&
            b_phys + 2u * CACHE_LINE_BYTES <= end_phys &&
            a_phys + CACHE_WAY_DELTA == b_phys) {
            guard |= GUARD_BOUNDS;
        }
        if (c_phys >= base_phys &&
            c_phys + 2u * CACHE_LINE_BYTES <= end_phys &&
            c_phys == a_phys + 2u * CACHE_LINE_BYTES &&
            cache_index_way(c_cached) != operand_low &&
            cache_index_way(c_cached) != operand_high &&
            cache_index_way(c_return) != operand_low &&
            cache_index_way(c_return) != operand_high &&
            cache_low_index(c_return) != cache_low_index(c_cached)) {
            guard |= GUARD_C_CONTROL;
        }
    }
    if (!line_range_conflicts((uintptr_t)psprecomp_cache4_index_trial_start,
                              (uintptr_t)psprecomp_cache4_index_trial_end,
                              operand_low, operand_high) &&
        !line_conflicts((uintptr_t)psprecomp_cache4_index_trial_start,
                        (uintptr_t)psprecomp_cache4_index_trial_end, a_return) &&
        !line_conflicts((uintptr_t)psprecomp_cache4_index_trial_start,
                        (uintptr_t)psprecomp_cache4_index_trial_end, b_return) &&
        !line_conflicts((uintptr_t)psprecomp_cache4_index_trial_start,
                        (uintptr_t)psprecomp_cache4_index_trial_end, c_return)) {
        guard |= GUARD_LEAF_CLEAR;
    }
    if (cache_index_way(a_return) != operand_low &&
        cache_index_way(a_return) != operand_high &&
        cache_index_way(b_return) != operand_low &&
        cache_index_way(b_return) != operand_high &&
        cache_index_way(c_return) != operand_low &&
        cache_index_way(c_return) != operand_high &&
        cache_low_index(a_return) != cache_low_index(a_cached) &&
        cache_low_index(b_return) != cache_low_index(b_cached) &&
        cache_low_index(c_return) != cache_low_index(c_cached)) {
        guard |= GUARD_RETURNS_CLEAR;
    }
    return guard;
}

static int select_target_offsets(uint32_t selected[TARGET_OFFSET_COUNT])
{
    volatile uint32_t *base = (volatile uint32_t *)aligned_code_window();
    uint32_t offset;
    uint32_t selected_count = 0u;
    for (offset = 0u; offset < CODE_BUFFER_BYTES && selected_count < TARGET_OFFSET_COUNT;
         offset += CACHE_LINE_BYTES) {
        volatile uint32_t *a = base + offset / sizeof(uint32_t);
        volatile uint32_t *b = a + CACHE_WAY_DELTA / sizeof(uint32_t);
        volatile uint32_t *c = a + 2u * CACHE_LINE_BYTES / sizeof(uint32_t);
        volatile uint32_t *a_return = a + CACHE_LINE_BYTES / sizeof(uint32_t);
        volatile uint32_t *b_return = b + CACHE_LINE_BYTES / sizeof(uint32_t);
        volatile uint32_t *c_return = c + CACHE_LINE_BYTES / sizeof(uint32_t);
        uint32_t low = cache_low_index((void *)a);
        uint32_t high = low + CACHE_WAY_DELTA;
        if ((validate_row_layout((void *)a, (void *)b, (void *)c,
                                 (void *)a_return, (void *)b_return,
                                 (void *)c_return, low, high) &
             REQUIRED_GUARD_FLAGS) != REQUIRED_GUARD_FLAGS) {
            continue;
        }
        selected[selected_count++] = offset;
    }
    return selected_count == TARGET_OFFSET_COUNT;
}

static void run_row(uint32_t selector_mode, uint32_t operand_kind,
                    uint32_t fill_order, uint32_t touch_kind,
                    uint32_t target_offset, uint32_t repeat,
                    uint32_t ordinal)
{
    volatile uint32_t *base_cached = (volatile uint32_t *)aligned_code_window();
    volatile uint32_t *base_uncached = (volatile uint32_t *)uncached_pointer((void *)base_cached);
    volatile uint32_t *a_code = base_cached + target_offset / sizeof(uint32_t);
    volatile uint32_t *b_code = base_cached + (target_offset + CACHE_WAY_DELTA) / sizeof(uint32_t);
    volatile uint32_t *c_code = a_code + 2u * CACHE_LINE_BYTES / sizeof(uint32_t);
    volatile uint32_t *a_return = a_code + CACHE_LINE_BYTES / sizeof(uint32_t);
    volatile uint32_t *b_return = b_code + CACHE_LINE_BYTES / sizeof(uint32_t);
    volatile uint32_t *c_return = c_code + CACHE_LINE_BYTES / sizeof(uint32_t);
    volatile uint32_t *a_uncached = base_uncached + target_offset / sizeof(uint32_t);
    volatile uint32_t *b_uncached = base_uncached + (target_offset + CACHE_WAY_DELTA) / sizeof(uint32_t);
    volatile uint32_t *c_uncached = a_uncached + 2u * CACHE_LINE_BYTES / sizeof(uint32_t);
    volatile uint32_t *a_return_uncached = a_uncached + CACHE_LINE_BYTES / sizeof(uint32_t);
    volatile uint32_t *b_return_uncached = b_uncached + CACHE_LINE_BYTES / sizeof(uint32_t);
    volatile uint32_t *c_return_uncached = c_uncached + CACHE_LINE_BYTES / sizeof(uint32_t);
    uint32_t operand_low = cache_low_index((void *)a_code);
    uint32_t operand_high = operand_low + CACHE_WAY_DELTA;
    Cache4IndexRow *row = &record.rows[ordinal];
    Cache4IndexRow *row_uncached = (Cache4IndexRow *)uncached_pointer(row);
    uint32_t guard;

    sceKernelDcacheWBinvAll();
    emit_generated_function(a_uncached, a_return_uncached);
    emit_generated_function(b_uncached, b_return_uncached);
    emit_generated_function(c_uncached, c_return_uncached);
    sceKernelDcacheWBinvAll();
    sceKernelIcacheClearAll();

    row_uncached->selector_mode = selector_mode;
    row_uncached->operand_kind = operand_kind;
    row_uncached->fill_order = fill_order;
    row_uncached->touch_kind = touch_kind;
    row_uncached->target_offset = target_offset;
    row_uncached->repeat_index = repeat;
    row_uncached->execution_ordinal = ordinal;
    row_uncached->a_cached = (uint32_t)(uintptr_t)a_code;
    row_uncached->a_uncached = (uint32_t)(uintptr_t)a_uncached;
    row_uncached->b_cached = (uint32_t)(uintptr_t)b_code;
    row_uncached->b_uncached = (uint32_t)(uintptr_t)b_uncached;
    row_uncached->c_cached = (uint32_t)(uintptr_t)c_code;
    row_uncached->c_uncached = (uint32_t)(uintptr_t)c_uncached;
    row_uncached->a_return_cached = (uint32_t)(uintptr_t)a_return;
    row_uncached->b_return_cached = (uint32_t)(uintptr_t)b_return;
    row_uncached->c_return_cached = (uint32_t)(uintptr_t)c_return;
    row_uncached->operand_low_index = operand_low;
    row_uncached->operand_high_index = operand_high;
    row_uncached->executed_operand = operand_kind == OPERAND_HIGH_INDEX ? operand_high : operand_low;
    row_uncached->old_instruction = OLD_ADDIU;
    row_uncached->new_instruction = NEW_ADDIU;
    row_uncached->expected_old_sum = EXPECTED_OLD_SUM;
    row_uncached->expected_new_sum = EXPECTED_NEW_SUM;
    row_uncached->warm_c_result = 0u;
    row_uncached->warm_first_result = 0u;
    row_uncached->warm_second_result = 0u;
    row_uncached->stale_c_result = 0u;
    row_uncached->stale_a_result = 0u;
    row_uncached->stale_b_result = 0u;
    row_uncached->touch_result = 0u;
    row_uncached->after_c_result = 0u;
    row_uncached->after_a_result = 0u;
    row_uncached->after_b_result = 0u;
    row_uncached->entry_interrupt = 0u;
    row_uncached->disabled_interrupt = 0u;
    row_uncached->restored_interrupt = 0u;
    row_uncached->taglo_before = 0u;
    row_uncached->taghi_before = 0u;
    row_uncached->precondition_flags = 0u;
    row_uncached->runtime_guard_flags = 0u;
    row_uncached->fatal_stage = 0u;
    row_uncached->status_before = 0u;
    row_uncached->cause_before = 0u;
    row_uncached->latch_before = 0u;
    row_uncached->status_after = 0u;
    row_uncached->cause_after = 0u;
    row_uncached->latch_after = 0u;

    guard = validate_row_layout((void *)a_code, (void *)b_code,
                                (void *)c_code, (void *)a_return,
                                (void *)b_return, (void *)c_return,
                                operand_low, operand_high);
    row_uncached->runtime_guard_flags = guard;
    if ((guard & REQUIRED_GUARD_FLAGS) != REQUIRED_GUARD_FLAGS) {
        row_uncached->fatal_stage = FATAL_LEAF_INDEX_CONFLICT;
        record.fatal_stage = FATAL_LEAF_INDEX_CONFLICT;
        return;
    }

    psprecomp_cache4_index_trial(row_uncached, (void *)a_code,
                                 (void *)b_code, (void *)c_code);
    ++record.completed_rows;

    sceKernelIcacheClearAll();
    sceKernelDcacheWBinvAll();
}

int module_start(SceSize args, void *argp)
{
    int descriptor;
    int written;
    int closed;
    uint32_t selector_mode;
    uint32_t operand_kind;
    uint32_t fill_order;
    uint32_t touch_kind;
    uint32_t offset_index;
    uint32_t repeat;
    (void)args;
    (void)argp;

    copy_bytes(record.magic, (const unsigned char *)"PSPC4E03", 8u);
    record.schema_version = 3;
    record.payload_version = PSPRECOMP_CACHE4_INDEX_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256,
               (const unsigned char *)PSPRECOMP_CACHE4_INDEX_SOURCE_BUNDLE_SHA256, 64u);
    copy_bytes(record.sequence_words_sha256,
               (const unsigned char *)PSPRECOMP_CACHE4_INDEX_SEQUENCE_WORDS_SHA256, 64u);
    copy_bytes(record.trace_profile_sha256,
               (const unsigned char *)PSPRECOMP_CACHE4_INDEX_TRACE_PROFILE_SHA256, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((void *)(uintptr_t)&module_start);
    record.selector_mode_count = SELECTOR_MODE_COUNT;
    record.operand_count = OPERAND_COUNT;
    record.fill_order_count = FILL_ORDER_COUNT;
    record.touch_count = TOUCH_COUNT;
    record.target_offset_count = TARGET_OFFSET_COUNT;
    record.repeat_count = REPEAT_COUNT;
    record.row_count = ROW_COUNT;
    record.completed_rows = 0u;
    record.fatal_stage = 0u;
    record.code_buffer_storage_cached = (uint32_t)(uintptr_t)cached_pointer(code_buffer);
    record.code_buffer_storage_end_cached = record.code_buffer_storage_cached + CODE_BUFFER_BYTES;
    record.code_buffer_cached = (uint32_t)(uintptr_t)aligned_code_window();
    record.code_buffer_uncached = (uint32_t)(uintptr_t)uncached_pointer((void *)(uintptr_t)record.code_buffer_cached);
    record.critical_leaf_start = (uint32_t)(uintptr_t)psprecomp_cache4_index_trial_start;
    record.critical_leaf_end = (uint32_t)(uintptr_t)psprecomp_cache4_index_trial_end;
    record.selection_strategy = SELECTION_STRATEGY_RUNTIME_NONALIAS_V1;
    record.selected_target_offsets[0] = 0u;
    record.selected_target_offsets[1] = 0u;
    if (!select_target_offsets(record.selected_target_offsets)) {
        record.fatal_stage = FATAL_TARGET_SELECTION;
    }

    for (repeat = 0; repeat < REPEAT_COUNT && record.fatal_stage == 0u; ++repeat) {
        for (offset_index = 0; offset_index < TARGET_OFFSET_COUNT && record.fatal_stage == 0u; ++offset_index) {
            for (selector_mode = 0; selector_mode < SELECTOR_MODE_COUNT && record.fatal_stage == 0u; ++selector_mode) {
                for (operand_kind = 0; operand_kind < OPERAND_COUNT && record.fatal_stage == 0u; ++operand_kind) {
                    for (fill_order = 0; fill_order < FILL_ORDER_COUNT && record.fatal_stage == 0u; ++fill_order) {
                        for (touch_kind = 0; touch_kind < TOUCH_COUNT && record.fatal_stage == 0u; ++touch_kind) {
                            run_row(selector_mode, operand_kind, fill_order, touch_kind,
                                    record.selected_target_offsets[offset_index], repeat,
                                    record.completed_rows);
                        }
                    }
                }
            }
        }
    }

    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;
    sceKernelDcacheWBinvAll();

    descriptor = sceIoOpen("host0:/psprecomp_cache4_enabled_latch_v3.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) {
        record.fatal_stage = FATAL_WRITE_OPEN;
        return descriptor;
    }
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) {
        record.fatal_stage = FATAL_WRITE_SIZE;
        return written < 0 ? written : -1;
    }
    if (closed < 0) {
        record.fatal_stage = FATAL_WRITE_CLOSE;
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
