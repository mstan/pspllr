#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psploadcore.h>
#include <pspmoduleinfo.h>
#include <pspsysmem.h>
#include <pspmodulemgr.h>

#include "build_id.h"

extern void sceKernelDcacheWBinvAll(void);

PSP_MODULE_INFO("psprecomp_allegrex_cache",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

#define CACHE_SPAN_COUNT 4u
#define CACHE_OFFSET_COUNT 3u
#define CACHE_REPEAT_COUNT 2u
#define DCACHE_WAY_TRIAL_COUNT 240u
#define DCACHE_FAMILY_PAIR2 2u
#define DCACHE_FAMILY_TRIPLE3 3u
#define DCACHE_REFILL_A 0u
#define DCACHE_REFILL_B 1u
#define DCACHE_REFILL_C 2u
#define DCACHE_REFILL_X 3u
#define HIT_SELECTOR_COUNT 3u
#define CACHE18_STATE_COUNT 3u
#define CACHE18_OBSERVATION_MODE_COUNT 2u
#define CACHE18_OPERAND_ALIAS_COUNT 2u
#define CACHE18_LINE_TRIAL_COUNT 72u
#define CACHE18_STATE_CLEAN 0u
#define CACHE18_STATE_DIRTY 1u
#define CACHE18_STATE_COLD 2u
#define CACHE18_MODE_DIRECT_READ 0u
#define CACHE18_MODE_REFILL_PROBE 1u
#define CACHE18_OPERAND_CACHED 0u
#define CACHE18_OPERAND_UNCACHED 1u
#define CACHE18_WORDS_PER_LINE 16u
#define CACHE18_BASE_OFFSET 0x30000u
#define DATA_BUFFER_BYTES 262144u
#define DATA_BUFFER_ALIGNMENT 4096u
#define DATA_BUFFER_ALLOCATION_BYTES (DATA_BUFFER_BYTES + DATA_BUFFER_ALIGNMENT - 1u)
#define EXECUTABLE_BUFFER_BYTES 8192u
#define CACHE_PHYS_MASK 0x1FFFFFFFu
#define CACHE_USER_RAM_BASE 0x08800000u
#define CACHE_USER_RAM_END 0x0A000000u
#define CACHE_RECORD_END_MAGIC 0x31484341u

/*
 * CacheControlObservation offsets are part of cache_sequences.S:
 *   0 entry_interrupt, 4 disabled_interrupt, 8 restored_interrupt,
 *   12 taglo_before, 16 taghi_before, 20 reserved, 24 span.
 */
typedef struct CacheControlObservation {
    uint32_t entry_interrupt;
    uint32_t disabled_interrupt;
    uint32_t restored_interrupt;
    uint32_t taglo_before;
    uint32_t taghi_before;
    uint32_t reserved;
    uint32_t span;
} CacheControlObservation;

typedef struct IcacheTrial {
    uint32_t offset;
    uint32_t span;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t initial_return;
    uint32_t modified_return_before_call;
    uint32_t pre_cache_return;
    uint32_t after_return;
    uint32_t expected_initial_return;
    uint32_t expected_modified_return;
    uint32_t call_address;
    CacheControlObservation control;
} IcacheTrial;

typedef struct DcacheTrial {
    uint32_t offset;
    uint32_t span;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t backing_seed;
    uint32_t written_value;
    uint32_t uncached_before;
    uint32_t uncached_after;
    uint32_t cached_after;
    CacheControlObservation control;
} DcacheTrial;

typedef struct DcacheWayTrial {
    uint32_t family;
    uint32_t offset;
    uint32_t span;
    uint32_t operation_count;
    uint32_t refill_target;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t a_cached;
    uint32_t b_cached;
    uint32_t c_cached;
    uint32_t x_cached;
    uint32_t a_uncached;
    uint32_t b_uncached;
    uint32_t c_uncached;
    uint32_t x_uncached;
    uint32_t index_address;
    uint32_t seed_a;
    uint32_t seed_b;
    uint32_t seed_c;
    uint32_t seed_x;
    uint32_t dirty_a;
    uint32_t dirty_b;
    uint32_t dirty_c;
    uint32_t dirty_x;
    uint32_t before_a;
    uint32_t before_b;
    uint32_t before_c;
    uint32_t before_x;
    uint32_t after_first_a;
    uint32_t after_first_b;
    uint32_t after_first_c;
    uint32_t after_first_x;
    uint32_t after_second_a;
    uint32_t after_second_b;
    uint32_t after_second_c;
    uint32_t after_second_x;
    uint32_t refill_value;
    uint32_t selected_cached_refill;
    CacheControlObservation control;
} DcacheWayTrial;

typedef struct HitTrial {
    uint32_t selector;
    uint32_t offset;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t backing_seed;
    uint32_t written_value;
    uint32_t uncached_before;
    uint32_t uncached_after;
    uint32_t cached_after;
    CacheControlObservation control;
} HitTrial;

/*
 * Cache18LineTrial offsets are part of cache_sequences.S:
 *   0 state, 4 observation_mode, 8 offset, 12 repeat_index,
 *   16 execution_ordinal, 20/24 cached/uncached target line,
 *   28/32 previous-line sentinel, 36/40 next-line sentinel,
 *   44 CACHE operand base for the encoded cache 0x18,63($t3),
 *   48..623 line arrays and sentinels, 624 control observation,
 *   652..723 SDK cleanup readback, 724 effective address, 728 operand alias.
 */
typedef struct Cache18LineTrial {
    uint32_t state;
    uint32_t observation_mode;
    uint32_t offset;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t line_cached;
    uint32_t line_uncached;
    uint32_t previous_cached;
    uint32_t previous_uncached;
    uint32_t next_cached;
    uint32_t next_uncached;
    uint32_t cache_operand_base;
    uint32_t seed_line[CACHE18_WORDS_PER_LINE];
    uint32_t dirty_line[CACHE18_WORDS_PER_LINE];
    uint32_t warm_line[CACHE18_WORDS_PER_LINE];
    uint32_t before_uncached_line[CACHE18_WORDS_PER_LINE];
    uint32_t after_uncached_line[CACHE18_WORDS_PER_LINE];
    uint32_t cached_after_cache_line[CACHE18_WORDS_PER_LINE];
    uint32_t refill_line[CACHE18_WORDS_PER_LINE];
    uint32_t cached_after_refill_line[CACHE18_WORDS_PER_LINE];
    uint32_t seed_previous;
    uint32_t seed_next;
    uint32_t dirty_previous;
    uint32_t dirty_next;
    uint32_t warm_previous;
    uint32_t warm_next;
    uint32_t before_previous;
    uint32_t before_next;
    uint32_t after_previous;
    uint32_t after_next;
    uint32_t cached_after_cache_previous;
    uint32_t cached_after_cache_next;
    uint32_t refill_previous;
    uint32_t refill_next;
    uint32_t cached_after_refill_previous;
    uint32_t cached_after_refill_next;
    CacheControlObservation control;
    uint32_t sdk_cleanup_uncached_line[CACHE18_WORDS_PER_LINE];
    uint32_t sdk_cleanup_previous;
    uint32_t sdk_cleanup_next;
    uint32_t cache_effective_address;
    uint32_t cache_operand_alias;
} Cache18LineTrial;

typedef struct CacheProbeRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t span_count;
    uint32_t offset_count;
    uint32_t repeat_count;
    uint32_t hit_selector_count;
    uint32_t cache18_state_count;
    uint32_t cache18_observation_mode_count;
    uint32_t cache18_operand_alias_count;
    uint32_t completed_icache_trials;
    uint32_t completed_dcache_trials;
    uint32_t completed_dcache_way_trials;
    uint32_t completed_hit_trials;
    uint32_t completed_cache18_trials;
    uint32_t fatal_stage;
    IcacheTrial icache[CACHE_SPAN_COUNT][CACHE_OFFSET_COUNT][CACHE_REPEAT_COUNT];
    DcacheTrial dcache[CACHE_SPAN_COUNT][CACHE_OFFSET_COUNT][CACHE_REPEAT_COUNT];
    DcacheWayTrial dcache_way[DCACHE_WAY_TRIAL_COUNT];
    HitTrial hit[HIT_SELECTOR_COUNT][CACHE_OFFSET_COUNT][CACHE_REPEAT_COUNT];
    Cache18LineTrial cache18[CACHE_REPEAT_COUNT][CACHE_OFFSET_COUNT][CACHE18_OPERAND_ALIAS_COUNT][CACHE18_STATE_COUNT][CACHE18_OBSERVATION_MODE_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} CacheProbeRecord;

typedef int (*GeneratedFunction)(void);

typedef void (*HitSequence)(volatile uint32_t *, volatile uint32_t *,
                            uint32_t, HitTrial *);

extern void allegrex_reboot_icache_0103_trial(uint32_t span,
                                              IcacheTrial *trial,
                                              volatile uint32_t *code);
extern void allegrex_reboot_dcache_14_trial(volatile uint32_t *target,
                                            volatile uint32_t *backing,
                                            uint32_t span, DcacheTrial *trial);
extern void allegrex_dcache_14_way_trial(DcacheWayTrial *trial);
extern void allegrex_cache_hit_19_trial(volatile uint32_t *target,
                                        volatile uint32_t *backing,
                                        uint32_t unused, HitTrial *trial);
extern void allegrex_cache_hit_1a_trial(volatile uint32_t *target,
                                        volatile uint32_t *backing,
                                        uint32_t unused, HitTrial *trial);
extern void allegrex_cache_hit_1b_trial(volatile uint32_t *target,
                                        volatile uint32_t *backing,
                                        uint32_t unused, HitTrial *trial);
extern void allegrex_cache_18_line_trial(Cache18LineTrial *trial);

static CacheProbeRecord record;
static SceUID data_buffer_block_id = -1;
static uintptr_t data_buffer_allocation_base = 0;
static uintptr_t data_buffer_allocation_end = 0;
static uint32_t *data_buffer = 0;
static uint32_t executable_buffer[EXECUTABLE_BUFFER_BYTES / sizeof(uint32_t)]
    __attribute__((aligned(4096)));


static int range_inside(uintptr_t base, uint32_t size,
                        uintptr_t container_base, uint32_t container_size)
{
    uintptr_t end = base + size;
    uintptr_t container_end = container_base + container_size;
    return end >= base && container_end >= container_base &&
        base >= container_base && end <= container_end;
}

static int direct_user_ram_range_is_valid(uintptr_t base, uint32_t size)
{
    uintptr_t end = base + size;
    return end >= base && base >= CACHE_USER_RAM_BASE &&
        end <= CACHE_USER_RAM_END;
}

static void zero_words(volatile uint32_t *destination, uint32_t words)
{
    uint32_t index;
    for (index = 0; index < words; ++index) {
        destination[index] = 0;
    }
}

static int release_data_buffer(void)
{
    int status;
    if (data_buffer_block_id < 0) {
        data_buffer = 0;
        data_buffer_allocation_base = 0;
        data_buffer_allocation_end = 0;
        return 0;
    }
    if (data_buffer != 0) {
        sceKernelDcacheWBinvAll();
    }
    status = sceKernelFreePartitionMemory(data_buffer_block_id);
    if (status < 0) {
        return status;
    }
    data_buffer_block_id = -1;
    data_buffer = 0;
    data_buffer_allocation_base = 0;
    data_buffer_allocation_end = 0;
    return 0;
}

static int finish_with_cleanup(int result)
{
    int cleanup = release_data_buffer();
    if (result < 0) {
        return result;
    }
    return cleanup < 0 ? cleanup : result;
}

static int allocate_data_buffer(void)
{
    uintptr_t raw;
    uintptr_t aligned;
    void *head;
    int cleanup;

    if (data_buffer_block_id >= 0 || data_buffer != 0 ||
            data_buffer_allocation_base != 0 ||
            data_buffer_allocation_end != 0) {
        return -1;
    }
    data_buffer_block_id = sceKernelAllocPartitionMemory(
        PSP_MEMORY_PARTITION_USER, "psprecomp_cache_data", PSP_SMEM_Low,
        DATA_BUFFER_ALLOCATION_BYTES, 0);
    if (data_buffer_block_id < 0) {
        return data_buffer_block_id;
    }
    head = sceKernelGetBlockHeadAddr(data_buffer_block_id);
    if (head == 0) {
        cleanup = release_data_buffer();
        return cleanup < 0 ? cleanup : -1;
    }
    raw = (uintptr_t)head;
    aligned = (raw + DATA_BUFFER_ALIGNMENT - 1u) & ~(uintptr_t)(DATA_BUFFER_ALIGNMENT - 1u);
    if (!direct_user_ram_range_is_valid(raw, DATA_BUFFER_ALLOCATION_BYTES) ||
            !range_inside(aligned, DATA_BUFFER_BYTES, raw,
                          DATA_BUFFER_ALLOCATION_BYTES) ||
            !direct_user_ram_range_is_valid(aligned, DATA_BUFFER_BYTES)) {
        cleanup = release_data_buffer();
        return cleanup < 0 ? cleanup : -1;
    }
    data_buffer_allocation_base = raw;
    data_buffer_allocation_end = raw + DATA_BUFFER_ALLOCATION_BYTES;
    data_buffer = (uint32_t *)aligned;
    if (!range_inside((uintptr_t)data_buffer, DATA_BUFFER_BYTES,
                      data_buffer_allocation_base,
                      DATA_BUFFER_ALLOCATION_BYTES)) {
        cleanup = release_data_buffer();
        return cleanup < 0 ? cleanup : -1;
    }
    zero_words((volatile uint32_t *)data_buffer,
               DATA_BUFFER_BYTES / sizeof(uint32_t));
    sceKernelDcacheWBinvAll();
    return 0;
}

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

static uint32_t make_icache_value(uint32_t base, uint32_t span_index,
                                  uint32_t offset_index, uint32_t repeat)
{
    return base | (span_index << 12) | (offset_index << 4) | repeat;
}

static uint32_t make_data_value(uint32_t base, uint32_t major_index,
                                uint32_t offset_index, uint32_t repeat)
{
    return base | (major_index << 12) | (offset_index << 4) | repeat;
}

static void emit_return_function(volatile uint32_t *code, uint32_t value)
{
    code[0] = 0x3C020000u | ((value >> 16) & 0xFFFFu); /* lui v0, hi */
    code[1] = 0x34420000u | (value & 0xFFFFu);         /* ori v0, v0, lo */
    code[2] = 0x03E00008u;                             /* jr ra */
    code[3] = 0x00000000u;                             /* nop */
}

static int call_generated(volatile uint32_t *code)
{
    GeneratedFunction function = (GeneratedFunction)(uintptr_t)code;
    return function();
}

static void run_icache_trial(uint32_t span_index, uint32_t offset_index,
                             uint32_t repeat, uint32_t ordinal)
{
    static const uint32_t spans[CACHE_SPAN_COUNT] = {
        0x1000u, 0x2000u, 0x4000u, 0x8000u
    };
    static const uint32_t offsets[CACHE_OFFSET_COUNT] = {
        0u, 64u, 4096u
    };
    volatile uint32_t *code = cached_alias(
        &executable_buffer[offsets[offset_index] / sizeof(uint32_t)]);
    IcacheTrial *trial = &record.icache[span_index][offset_index][repeat];
    uint32_t initial = make_icache_value(0x11000000u, span_index,
                                         offset_index, repeat);
    uint32_t modified = make_icache_value(0x22000000u, span_index,
                                          offset_index, repeat);

    emit_return_function(code, initial);
    sceKernelDcacheWBinvAll();
    sceKernelIcacheClearAll();
    trial->initial_return = (uint32_t)call_generated(code);

    emit_return_function(code, modified);
    sceKernelDcacheWBinvAll();

    trial->offset = offsets[offset_index];
    trial->span = spans[span_index];
    trial->repeat_index = repeat;
    trial->execution_ordinal = ordinal;
    trial->modified_return_before_call = modified;
    trial->expected_initial_return = initial;
    trial->expected_modified_return = modified;
    trial->call_address = (uint32_t)(uintptr_t)code;
    sceKernelDcacheWBinvAll();
    allegrex_reboot_icache_0103_trial(spans[span_index],
        (IcacheTrial *)uncached_pointer(trial), code);
    ++record.completed_icache_trials;
}

static void run_dcache_trial(uint32_t span_index, uint32_t offset_index,
                             uint32_t repeat, uint32_t ordinal)
{
    static const uint32_t spans[CACHE_SPAN_COUNT] = {
        0x1000u, 0x2000u, 0x4000u, 0x8000u
    };
    static const uint32_t offsets[CACHE_OFFSET_COUNT] = {
        0u, 64u, 4096u
    };
    volatile uint32_t *target = cached_alias(
        &data_buffer[offsets[offset_index] / sizeof(uint32_t)]);
    volatile uint32_t *backing = uncached_alias(target);
    DcacheTrial *trial = &record.dcache[span_index][offset_index][repeat];
    uint32_t backing_seed = make_data_value(0x33000000u, span_index,
                                            offset_index, repeat);
    uint32_t written = make_data_value(0x44000000u, span_index,
                                       offset_index, repeat);

    sceKernelDcacheWBinvAll();
    *backing = backing_seed;
    __asm__ volatile(".word 0x0000000F" ::: "memory");

    trial->offset = offsets[offset_index];
    trial->span = spans[span_index];
    trial->repeat_index = repeat;
    trial->execution_ordinal = ordinal;
    trial->backing_seed = backing_seed;
    trial->written_value = written;
    sceKernelDcacheWBinvAll();
    allegrex_reboot_dcache_14_trial(target, backing, spans[span_index],
        (DcacheTrial *)uncached_pointer(trial));
    ++record.completed_dcache_trials;
}

static void run_dcache_way_trial(uint32_t family, uint32_t span_index,
                                  uint32_t offset_index,
                                  uint32_t operation_count,
                                  uint32_t refill_target,
                                  uint32_t repeat, uint32_t ordinal)
{
    static const uint32_t spans[CACHE_SPAN_COUNT] = {
        0x1000u, 0x2000u, 0x4000u, 0x8000u
    };
    static const uint32_t offsets[CACHE_OFFSET_COUNT] = {
        0u, 64u, 4096u
    };
    static const uint32_t group_bases[CACHE_SPAN_COUNT] = {
        0x00000u, 0x04000u, 0x0A000u, 0x16000u
    };
    uint32_t span = spans[span_index];
    uint32_t base = group_bases[span_index] + offsets[offset_index];
    volatile uint32_t *a_cached = cached_alias(
        &data_buffer[base / sizeof(uint32_t)]);
    volatile uint32_t *b_cached = cached_alias(
        &data_buffer[(base + span) / sizeof(uint32_t)]);
    volatile uint32_t *c_cached = cached_alias(
        &data_buffer[(base + span + span) / sizeof(uint32_t)]);
    volatile uint32_t *x_cached = cached_alias(
        &data_buffer[(base + 64u) / sizeof(uint32_t)]);
    volatile uint32_t *a_uncached = uncached_alias(a_cached);
    volatile uint32_t *b_uncached = uncached_alias(b_cached);
    volatile uint32_t *c_uncached = uncached_alias(c_cached);
    volatile uint32_t *x_uncached = uncached_alias(x_cached);
    DcacheWayTrial *trial = &record.dcache_way[ordinal];
    uint32_t seed_a = make_data_value(0x70000000u, span_index,
                                      offset_index, repeat);
    uint32_t seed_b = make_data_value(0x71000000u, span_index,
                                      offset_index, repeat);
    uint32_t seed_c = make_data_value(0x72000000u, span_index,
                                      offset_index, repeat);
    uint32_t seed_x = make_data_value(0x73000000u, span_index,
                                      offset_index, repeat);
    uint32_t dirty_a = make_data_value(0x80000000u, operation_count,
                                       offset_index, repeat);
    uint32_t dirty_b = make_data_value(0x81000000u, operation_count,
                                       offset_index, repeat);
    uint32_t dirty_c = make_data_value(0x82000000u, operation_count,
                                       offset_index, repeat);
    uint32_t dirty_x = make_data_value(0x83000000u, operation_count,
                                       offset_index, repeat);
    uint32_t refill = make_data_value(0x84000000u, refill_target,
                                      offset_index, repeat);

    sceKernelDcacheWBinvAll();
    *a_uncached = seed_a;
    *b_uncached = seed_b;
    *c_uncached = seed_c;
    *x_uncached = seed_x;
    __asm__ volatile(".word 0x0000000F" ::: "memory");

    trial->family = family;
    trial->offset = offsets[offset_index];
    trial->span = span;
    trial->operation_count = operation_count;
    trial->refill_target = refill_target;
    trial->repeat_index = repeat;
    trial->execution_ordinal = ordinal;
    trial->a_cached = (uint32_t)(uintptr_t)a_cached;
    trial->b_cached = (uint32_t)(uintptr_t)b_cached;
    trial->c_cached = (uint32_t)(uintptr_t)c_cached;
    trial->x_cached = (uint32_t)(uintptr_t)x_cached;
    trial->a_uncached = (uint32_t)(uintptr_t)a_uncached;
    trial->b_uncached = (uint32_t)(uintptr_t)b_uncached;
    trial->c_uncached = (uint32_t)(uintptr_t)c_uncached;
    trial->x_uncached = (uint32_t)(uintptr_t)x_uncached;
    trial->index_address = (uint32_t)(uintptr_t)a_cached;
    trial->seed_a = seed_a;
    trial->seed_b = seed_b;
    trial->seed_c = seed_c;
    trial->seed_x = seed_x;
    trial->dirty_a = dirty_a;
    trial->dirty_b = dirty_b;
    trial->dirty_c = dirty_c;
    trial->dirty_x = dirty_x;
    trial->refill_value = refill;

    sceKernelDcacheWBinvAll();
    allegrex_dcache_14_way_trial((DcacheWayTrial *)uncached_pointer(trial));
    ++record.completed_dcache_way_trials;
}


static void run_cache18_line_trial(uint32_t state, uint32_t observation_mode,
                                   uint32_t operand_alias,
                                   uint32_t offset_index, uint32_t repeat,
                                   uint32_t ordinal)
{
    static const uint32_t offsets[CACHE_OFFSET_COUNT] = {
        0u, 64u, 4096u
    };
    uint32_t word_index;
    uint32_t base = CACHE18_BASE_OFFSET + offsets[offset_index];
    volatile uint32_t *line_cached = cached_alias(
        &data_buffer[base / sizeof(uint32_t)]);
    volatile uint32_t *line_uncached = uncached_alias(line_cached);
    volatile uint32_t *previous_cached = cached_alias(
        &data_buffer[(base - 4u) / sizeof(uint32_t)]);
    volatile uint32_t *previous_uncached = uncached_alias(previous_cached);
    volatile uint32_t *next_cached = cached_alias(
        &data_buffer[(base + 64u) / sizeof(uint32_t)]);
    volatile uint32_t *next_uncached = uncached_alias(next_cached);
    volatile uint32_t *cache_operand =
        operand_alias == CACHE18_OPERAND_UNCACHED ? line_uncached : line_cached;
    Cache18LineTrial *trial =
        &record.cache18[repeat][offset_index][operand_alias][state][observation_mode];

    sceKernelDcacheWBinvAll();
    for (word_index = 0; word_index < CACHE18_WORDS_PER_LINE; ++word_index) {
        uint32_t line_seed = make_data_value(0x90000000u | (word_index << 16),
                                             state, offset_index, repeat);
        uint32_t dirty = make_data_value(0xA0000000u | (word_index << 16),
                                         state, offset_index, repeat);
        uint32_t refill = make_data_value(0xB0000000u | (word_index << 16),
                                          state, offset_index, repeat);
        line_uncached[word_index] = line_seed;
        trial->seed_line[word_index] = line_seed;
        trial->dirty_line[word_index] = dirty;
        trial->refill_line[word_index] = refill;
    }
    *previous_uncached = make_data_value(0xC0000000u, state, offset_index, repeat);
    *next_uncached = make_data_value(0xC1000000u, state, offset_index, repeat);
    __asm__ volatile(".word 0x0000000F" ::: "memory");

    trial->state = state;
    trial->observation_mode = observation_mode;
    trial->offset = offsets[offset_index];
    trial->repeat_index = repeat;
    trial->execution_ordinal = ordinal;
    trial->line_cached = (uint32_t)(uintptr_t)line_cached;
    trial->line_uncached = (uint32_t)(uintptr_t)line_uncached;
    trial->previous_cached = (uint32_t)(uintptr_t)previous_cached;
    trial->previous_uncached = (uint32_t)(uintptr_t)previous_uncached;
    trial->next_cached = (uint32_t)(uintptr_t)next_cached;
    trial->next_uncached = (uint32_t)(uintptr_t)next_uncached;
    trial->cache_operand_base = (uint32_t)(uintptr_t)cache_operand;
    trial->cache_effective_address =
        (uint32_t)(uintptr_t)cache_operand + 63u;
    trial->cache_operand_alias = operand_alias;
    trial->seed_previous = make_data_value(0xC0000000u, state, offset_index, repeat);
    trial->seed_next = make_data_value(0xC1000000u, state, offset_index, repeat);
    trial->dirty_previous = make_data_value(0xD0000000u, state, offset_index, repeat);
    trial->dirty_next = make_data_value(0xD1000000u, state, offset_index, repeat);
    trial->refill_previous = make_data_value(0xE0000000u, state, offset_index, repeat);
    trial->refill_next = make_data_value(0xE1000000u, state, offset_index, repeat);
    sceKernelDcacheWBinvAll();
    allegrex_cache_18_line_trial((Cache18LineTrial *)uncached_pointer(trial));
    sceKernelDcacheWBinvAll();
    for (word_index = 0; word_index < CACHE18_WORDS_PER_LINE; ++word_index) {
        trial->sdk_cleanup_uncached_line[word_index] = line_uncached[word_index];
    }
    trial->sdk_cleanup_previous = *previous_uncached;
    trial->sdk_cleanup_next = *next_uncached;
    ++record.completed_cache18_trials;
}

static void run_hit_trial(uint32_t selector_index, uint32_t offset_index,
                          uint32_t repeat, uint32_t ordinal)
{
    static const uint32_t selectors[HIT_SELECTOR_COUNT] = {
        0x19u, 0x1Au, 0x1Bu
    };
    static const HitSequence sequences[HIT_SELECTOR_COUNT] = {
        allegrex_cache_hit_19_trial, allegrex_cache_hit_1a_trial,
        allegrex_cache_hit_1b_trial
    };
    static const uint32_t offsets[CACHE_OFFSET_COUNT] = {
        0u, 64u, 4096u
    };
    volatile uint32_t *target = cached_alias(
        &data_buffer[(offsets[offset_index] + 128u) / sizeof(uint32_t)]);
    volatile uint32_t *backing = uncached_alias(target);
    HitTrial *trial = &record.hit[selector_index][offset_index][repeat];
    uint32_t backing_seed = make_data_value(0x55000000u, selector_index,
                                            offset_index, repeat);
    uint32_t written = make_data_value(0x66000000u, selector_index,
                                       offset_index, repeat);

    sceKernelDcacheWBinvAll();
    *backing = backing_seed;
    __asm__ volatile(".word 0x0000000F" ::: "memory");

    trial->selector = selectors[selector_index];
    trial->offset = offsets[offset_index];
    trial->repeat_index = repeat;
    trial->execution_ordinal = ordinal;
    trial->backing_seed = backing_seed;
    trial->written_value = written;
    sceKernelDcacheWBinvAll();
    sequences[selector_index](target, backing, 0u,
        (HitTrial *)uncached_pointer(trial));
    ++record.completed_hit_trials;
}

int module_start(SceSize args, void *argp)
{
    static const unsigned char magic[8] = {
        'P', 'S', 'P', 'A', 'C', 'H', 'E', '1'
    };
    static const unsigned char source_hash[65] =
        PSPRECOMP_CACHE_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] =
        PSPRECOMP_CACHE_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] =
        PSPRECOMP_CACHE_TRACE_PROFILE_SHA256;
    uint32_t repeat;
    uint32_t phase;
    uint32_t order;
    uint32_t span_index;
    uint32_t offset_index;
    uint32_t selector_index;
    uint32_t operand_alias;
    int descriptor;
    int written;
    int closed;
    int status;

    (void)args;
    (void)argp;
    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_CACHE_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64);
    copy_bytes(record.sequence_words_sha256, sequence_hash, 64);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64);
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start);
    if (record.module_uid < 0) return record.module_uid;
    status = allocate_data_buffer();
    if (status < 0) return status;
    record.span_count = CACHE_SPAN_COUNT;
    record.offset_count = CACHE_OFFSET_COUNT;
    record.repeat_count = CACHE_REPEAT_COUNT;
    record.hit_selector_count = HIT_SELECTOR_COUNT;
    record.cache18_state_count = CACHE18_STATE_COUNT;
    record.cache18_observation_mode_count = CACHE18_OBSERVATION_MODE_COUNT;
    record.cache18_operand_alias_count = CACHE18_OPERAND_ALIAS_COUNT;
    record.completed_icache_trials = 0;
    record.completed_dcache_trials = 0;
    record.completed_dcache_way_trials = 0;
    record.completed_hit_trials = 0;
    record.completed_cache18_trials = 0;
    record.fatal_stage = 0;

    for (repeat = 0; repeat < CACHE_REPEAT_COUNT; ++repeat) {
        phase = repeat;
        for (span_index = 0; span_index < CACHE_SPAN_COUNT; ++span_index) {
            for (order = 0; order < CACHE_OFFSET_COUNT; ++order) {
                offset_index = phase + order;
                if (offset_index >= CACHE_OFFSET_COUNT) {
                    offset_index -= CACHE_OFFSET_COUNT;
                }
                run_icache_trial(span_index, offset_index, repeat,
                    record.completed_icache_trials);
            }
        }
    }

    for (repeat = 0; repeat < CACHE_REPEAT_COUNT; ++repeat) {
        phase = repeat;
        for (span_index = 0; span_index < CACHE_SPAN_COUNT; ++span_index) {
            for (order = 0; order < CACHE_OFFSET_COUNT; ++order) {
                offset_index = phase + order;
                if (offset_index >= CACHE_OFFSET_COUNT) {
                    offset_index -= CACHE_OFFSET_COUNT;
                }
                run_dcache_trial(span_index, offset_index, repeat,
                    record.completed_dcache_trials);
            }
        }
    }

    for (repeat = 0; repeat < CACHE_REPEAT_COUNT; ++repeat) {
        phase = repeat + 1u;
        for (span_index = 0; span_index < CACHE_SPAN_COUNT; ++span_index) {
            for (order = 0; order < CACHE_OFFSET_COUNT; ++order) {
                offset_index = phase + order;
                if (offset_index >= CACHE_OFFSET_COUNT) {
                    offset_index -= CACHE_OFFSET_COUNT;
                }
                run_dcache_way_trial(DCACHE_FAMILY_PAIR2, span_index,
                    offset_index, 1u, DCACHE_REFILL_A, repeat,
                    record.completed_dcache_way_trials);
                run_dcache_way_trial(DCACHE_FAMILY_PAIR2, span_index,
                    offset_index, 1u, DCACHE_REFILL_B, repeat,
                    record.completed_dcache_way_trials);
                run_dcache_way_trial(DCACHE_FAMILY_PAIR2, span_index,
                    offset_index, 1u, DCACHE_REFILL_X, repeat,
                    record.completed_dcache_way_trials);
                run_dcache_way_trial(DCACHE_FAMILY_PAIR2, span_index,
                    offset_index, 2u, DCACHE_REFILL_A, repeat,
                    record.completed_dcache_way_trials);
                run_dcache_way_trial(DCACHE_FAMILY_PAIR2, span_index,
                    offset_index, 2u, DCACHE_REFILL_B, repeat,
                    record.completed_dcache_way_trials);
                run_dcache_way_trial(DCACHE_FAMILY_PAIR2, span_index,
                    offset_index, 2u, DCACHE_REFILL_X, repeat,
                    record.completed_dcache_way_trials);
            }
        }
    }

    for (span_index = 0; span_index < CACHE_SPAN_COUNT; ++span_index) {
        for (offset_index = 0; offset_index < CACHE_OFFSET_COUNT;
             ++offset_index) {
            run_dcache_way_trial(DCACHE_FAMILY_TRIPLE3, span_index,
                offset_index, 1u, DCACHE_REFILL_A, 0u,
                record.completed_dcache_way_trials);
            run_dcache_way_trial(DCACHE_FAMILY_TRIPLE3, span_index,
                offset_index, 1u, DCACHE_REFILL_B, 0u,
                record.completed_dcache_way_trials);
            run_dcache_way_trial(DCACHE_FAMILY_TRIPLE3, span_index,
                offset_index, 1u, DCACHE_REFILL_C, 0u,
                record.completed_dcache_way_trials);
            run_dcache_way_trial(DCACHE_FAMILY_TRIPLE3, span_index,
                offset_index, 1u, DCACHE_REFILL_X, 0u,
                record.completed_dcache_way_trials);
            run_dcache_way_trial(DCACHE_FAMILY_TRIPLE3, span_index,
                offset_index, 2u, DCACHE_REFILL_A, 0u,
                record.completed_dcache_way_trials);
            run_dcache_way_trial(DCACHE_FAMILY_TRIPLE3, span_index,
                offset_index, 2u, DCACHE_REFILL_B, 0u,
                record.completed_dcache_way_trials);
            run_dcache_way_trial(DCACHE_FAMILY_TRIPLE3, span_index,
                offset_index, 2u, DCACHE_REFILL_C, 0u,
                record.completed_dcache_way_trials);
            run_dcache_way_trial(DCACHE_FAMILY_TRIPLE3, span_index,
                offset_index, 2u, DCACHE_REFILL_X, 0u,
                record.completed_dcache_way_trials);
        }
    }

    for (repeat = 0; repeat < CACHE_REPEAT_COUNT; ++repeat) {
        phase = repeat == 0u ? 1u : 2u;
        for (order = 0; order < CACHE_OFFSET_COUNT; ++order) {
            offset_index = phase + order;
            if (offset_index >= CACHE_OFFSET_COUNT) {
                offset_index -= CACHE_OFFSET_COUNT;
            }
            for (operand_alias = 0; operand_alias < CACHE18_OPERAND_ALIAS_COUNT;
                 ++operand_alias) {
                run_cache18_line_trial(CACHE18_STATE_CLEAN,
                    CACHE18_MODE_DIRECT_READ, operand_alias, offset_index,
                    repeat, record.completed_cache18_trials);
                run_cache18_line_trial(CACHE18_STATE_CLEAN,
                    CACHE18_MODE_REFILL_PROBE, operand_alias, offset_index,
                    repeat, record.completed_cache18_trials);
                run_cache18_line_trial(CACHE18_STATE_DIRTY,
                    CACHE18_MODE_DIRECT_READ, operand_alias, offset_index,
                    repeat, record.completed_cache18_trials);
                run_cache18_line_trial(CACHE18_STATE_DIRTY,
                    CACHE18_MODE_REFILL_PROBE, operand_alias, offset_index,
                    repeat, record.completed_cache18_trials);
                run_cache18_line_trial(CACHE18_STATE_COLD,
                    CACHE18_MODE_DIRECT_READ, operand_alias, offset_index,
                    repeat, record.completed_cache18_trials);
                run_cache18_line_trial(CACHE18_STATE_COLD,
                    CACHE18_MODE_REFILL_PROBE, operand_alias, offset_index,
                    repeat, record.completed_cache18_trials);
            }
        }
    }

    for (repeat = 0; repeat < CACHE_REPEAT_COUNT; ++repeat) {
        phase = repeat == 0u ? 2u : 0u;
        for (selector_index = 0; selector_index < HIT_SELECTOR_COUNT;
             ++selector_index) {
            for (order = 0; order < CACHE_OFFSET_COUNT; ++order) {
                offset_index = phase + order;
                if (offset_index >= CACHE_OFFSET_COUNT) {
                    offset_index -= CACHE_OFFSET_COUNT;
                }
                run_hit_trial(selector_index, offset_index, repeat,
                    record.completed_hit_trials);
            }
        }
    }

    record.record_size = sizeof(record);
    record.end_magic = CACHE_RECORD_END_MAGIC;

    descriptor = sceIoOpen("host0:/psprecomp_allegrex_cache_v3.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return finish_with_cleanup(descriptor);
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) {
        return finish_with_cleanup(written < 0 ? written : -1);
    }
    return finish_with_cleanup(closed < 0 ? closed : 0);
}

int module_stop(SceSize args, void *argp)
{
    int cleanup;
    (void)args;
    (void)argp;
    cleanup = release_data_buffer();
    return cleanup < 0 ? cleanup : 0;
}
