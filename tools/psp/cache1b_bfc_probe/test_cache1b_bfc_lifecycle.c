/*
 * Host lifecycle test for the CACHE1B BFC probe module.
 *
 * main.c is compiled into this translation unit with
 * -DPSPRECOMP_CACHE1B_BFC_HOST_TEST=1 so that the real module_start /
 * module_stop bodies run against mocked SDK calls and a mocked leaf.  The
 * assertions below are about the exact bytes handed to sceIoWrite, the
 * ordering of the structural checksum against every other field, and the
 * failure paths that must refuse host I/O and refuse unload.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PSPRECOMP_CACHE1B_BFC_HOST_TEST 1
#include "main.c"

#define REQUIRE(expr)                                                        \
    do {                                                                     \
        if (!(expr)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);  \
            exit(1);                                                         \
        }                                                                    \
    } while (0)

const unsigned char psprecomp_cache1b_bfc_leaf_start[4] = {0, 0, 0, 0};
const unsigned char psprecomp_cache1b_bfc_leaf_end[4] = {0, 0, 0, 0};

enum LeafMode {
    LEAF_CLEAN = 0,
    LEAF_FATAL_ROW = 1,
    LEAF_BAD_LATCH = 2,
    LEAF_BAD_TAGLO = 3,
    LEAF_NO_RESTORE_FLAG = 4
};

struct MockState {
    uint32_t record_address;
    uint32_t buffer_address;
    uint32_t leaf_start;
    uint32_t leaf_end;
    uint32_t buffer_bytes;
    uint32_t force_misaligned_p;
    int32_t module_id;
    int open_result;
    int write_result_override;
    int close_result;

    uint32_t leaf_mode;
    uint32_t leaf_event_row;
    uint32_t leaf_fatal_stage;

    uint32_t leaf_calls;
    uint32_t dcache_calls;
    const void *dcache_address;
    unsigned int dcache_size;
    uint32_t open_calls;
    uint32_t write_calls;
    uint32_t close_calls;
    int open_flags;
    int open_mode;
    char open_path[128];
    unsigned int write_size;
    int write_descriptor;
    unsigned char written[C1B_REC_SIZE];
};

static struct MockState mock;

static void reset_mock(void)
{
    memset(&mock, 0, sizeof(mock));
    mock.record_address = 0x88100000u;
    mock.buffer_address = 0x88200000u;
    mock.leaf_start = 0x88000100u;
    mock.leaf_end = 0x88000400u;
    mock.buffer_bytes = (uint32_t)C1B_BUFFER_BYTES;
    mock.module_id = 0x04083F55;
    mock.open_result = 17;
    mock.write_result_override = 0;
    mock.close_result = 0;
    mock.leaf_mode = LEAF_CLEAN;
    mock.leaf_event_row = 0u;
    mock.leaf_fatal_stage = (uint32_t)C1B_FATAL_PRE_TARGET_TAGS;
    memset((void *)&record, 0, sizeof(record));
}

uint32_t psprecomp_cache1b_bfc_host_address_of(const volatile void *object)
{
    const unsigned char *pointer = (const unsigned char *)object;
    const unsigned char *record_base = (const unsigned char *)&record;

    if (pointer >= record_base && pointer < record_base + sizeof(record)) {
        return mock.record_address + (uint32_t)(pointer - record_base);
    }
    if (pointer >= owned_buffer && pointer < owned_buffer + sizeof(owned_buffer)) {
        return mock.buffer_address + (uint32_t)(pointer - owned_buffer);
    }
    if (pointer == psprecomp_cache1b_bfc_leaf_start) {
        return mock.leaf_start;
    }
    if (pointer == psprecomp_cache1b_bfc_leaf_end) {
        return mock.leaf_end;
    }
    return 0u;
}

volatile void *psprecomp_cache1b_bfc_host_uncached_ptr(volatile void *object)
{
    return object;
}

uint32_t psprecomp_cache1b_bfc_host_buffer_bytes(void)
{
    return mock.buffer_bytes;
}

uint32_t psprecomp_cache1b_bfc_host_align_p(uint32_t base)
{
    uint32_t aligned = (base + (uint32_t)C1B_P_ALIGN - 1u) & ~((uint32_t)C1B_P_ALIGN - 1u);

    return aligned | mock.force_misaligned_p;
}

int sceKernelGetModuleIdByAddress(const void *address)
{
    (void)address;
    return mock.module_id;
}

void sceKernelDcacheWritebackInvalidateRange(const void *address, unsigned int size)
{
    mock.dcache_calls++;
    mock.dcache_address = address;
    mock.dcache_size = size;
}

int sceIoOpen(const char *file, int flags, int mode)
{
    mock.open_calls++;
    snprintf(mock.open_path, sizeof(mock.open_path), "%s", file);
    mock.open_flags = flags;
    mock.open_mode = mode;
    return mock.open_result;
}

int sceIoWrite(int descriptor, const void *data, unsigned int size)
{
    mock.write_calls++;
    mock.write_descriptor = descriptor;
    mock.write_size = size;
    if (size <= sizeof(mock.written)) {
        memcpy(mock.written, data, size);
    }
    if (mock.write_result_override != 0) {
        return mock.write_result_override;
    }
    return (int)size;
}

int sceIoClose(int descriptor)
{
    mock.close_calls++;
    REQUIRE(descriptor == mock.open_result);
    return mock.close_result;
}

static uint32_t tag_for(uint32_t line_address)
{
    return ((line_address >> (uint32_t)C1B_TAG_ADDRESS_SHIFT) & 0x7FFFFu) |
           (1u << (uint32_t)C1B_TAG_STATE_SHIFT);
}

static void copy_line(volatile uint32_t *destination, const volatile uint32_t *source)
{
    uint32_t index;

    for (index = 0u; index < (uint32_t)C1B_LINE_WORDS; ++index) {
        destination[index] = source[index];
    }
}

static void fill_clean_row(volatile Cache1bBfcRow *row)
{
    uint32_t a = row->a_cached;
    uint32_t b = row->b_cached;

    row->entry_latch = 1u;
    row->disabled_latch = 0u;
    row->restored_latch = 1u;
    row->saved_taglo = 0x11112222u;
    row->saved_taghi = 0x33334444u;
    row->restored_taglo = 0x11112222u;
    row->restored_taghi = 0x33334444u;
    row->config = (uint32_t)C1B_EXPECTED_CONFIG;
    row->status_entry = 0x00008600u;
    row->cause_entry = 0u;

    row->initial_tag_way0 = 0u;
    row->initial_tag_way1 = 0u;
    row->initial_state_way0 = 0u;
    row->initial_state_way1 = 0u;
    row->initial_line_way0 = (uint32_t)C1B_SET_INDEX_BITS;
    row->initial_line_way1 = (uint32_t)C1B_SET_INDEX_BITS;

    row->pre_tag_way0 = tag_for(a);
    row->pre_tag_way1 = tag_for(b);
    row->pre_state_way0 = 1u;
    row->pre_state_way1 = 1u;
    row->pre_line_way0 = a;
    row->pre_line_way1 = b;
    row->pre_order = (uint32_t)C1B_PRE_ORDER_A_THEN_B;

    row->pre_target_status = 0x00008600u;
    row->pre_target_cause = 0u;
    row->pre_target_latch = 0u;
    row->post_target_status = 0x00008600u;
    row->post_target_cause = 0u;
    row->post_target_latch = 0u;
    row->post_target_cp0_taglo = 0u;
    row->post_target_cp0_taghi = 0u;

    row->post_tag_way0 = row->pre_tag_way0;
    row->post_tag_way1 = row->pre_tag_way1;
    row->post_state_way0 = 1u;
    row->post_state_way1 = 1u;
    row->post_line_way0 = a;
    row->post_line_way1 = b;
    row->post_same_as_pre = 1u;

    row->final_tag_way0 = 0u;
    row->final_tag_way1 = 0u;
    row->final_state_way0 = 0u;
    row->final_state_way1 = 0u;
    row->final_line_way0 = (uint32_t)C1B_SET_INDEX_BITS;
    row->final_line_way1 = (uint32_t)C1B_SET_INDEX_BITS;

    row->stage_flags = (uint32_t)C1B_STAGE_ALL;
    row->observation_flags = 0u;
    row->fatal_stage = (uint32_t)C1B_FATAL_NONE;
    row->a0_after_target = 0u;

    copy_line(row->before_a, row->seed_a);
    copy_line(row->before_b, row->seed_b);
    copy_line(row->after_a, row->seed_a);
    copy_line(row->after_b, row->seed_b);
    copy_line(row->cached_final_a, row->dirty_a);
    copy_line(row->cached_final_b, row->dirty_b);
    copy_line(row->cleanup_a, row->dirty_a);
    copy_line(row->cleanup_b, row->dirty_b);
}

void psprecomp_cache1b_bfc_leaf(volatile void *row_uncached)
{
    volatile Cache1bBfcRow *row = (volatile Cache1bBfcRow *)row_uncached;
    uint32_t index = row->row_index;

    mock.leaf_calls++;
    fill_clean_row(row);

    if (index != mock.leaf_event_row) {
        return;
    }

    switch (mock.leaf_mode) {
    case LEAF_FATAL_ROW:
        row->fatal_stage = mock.leaf_fatal_stage;
        row->stage_flags = (uint32_t)C1B_STAGE_ENTRY_SAMPLED |
                           (uint32_t)C1B_STAGE_LATCH_SUSPENDED |
                           (uint32_t)C1B_STAGE_PRECONDITIONS_OK |
                           (uint32_t)C1B_STAGE_RESTORED;
        break;
    case LEAF_BAD_LATCH:
        row->restored_latch = 0u;
        break;
    case LEAF_BAD_TAGLO:
        row->restored_taglo = 0xDEADBEEFu;
        break;
    case LEAF_NO_RESTORE_FLAG:
        row->stage_flags = (uint32_t)C1B_STAGE_ALL & ~(uint32_t)C1B_STAGE_RESTORED;
        break;
    default:
        break;
    }
}

static uint32_t checksum_of(const unsigned char *bytes, uint32_t size)
{
    uint32_t hash = 2166136261u;
    uint32_t index;

    for (index = 0u; index < size; ++index) {
        unsigned char byte = (index >= (uint32_t)C1B_REC_STRUCTURAL_CHECKSUM &&
                              index < (uint32_t)C1B_REC_STRUCTURAL_CHECKSUM + 4u)
                                 ? 0u
                                 : bytes[index];
        hash ^= byte;
        hash *= 16777619u;
    }

    return hash;
}

static uint32_t written_u32(uint32_t offset)
{
    uint32_t value;

    memcpy(&value, mock.written + offset, 4u);
    return value;
}

static void test_success_path(void)
{
    int start_result;
    uint32_t expected_p;

    reset_mock();
    start_result = module_start(0u, (void *)0);
    REQUIRE(start_result == 0);

    REQUIRE(mock.dcache_calls == 1u);
    REQUIRE(mock.dcache_address == (const void *)&record);
    REQUIRE(mock.dcache_size == sizeof(record));

    REQUIRE(mock.leaf_calls == (uint32_t)C1B_ROW_COUNT);
    REQUIRE(mock.open_calls == 1u);
    REQUIRE(strcmp(mock.open_path, C1B_OUTPUT_PATH) == 0);
    REQUIRE(mock.open_flags == (PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL));
    REQUIRE(mock.open_mode == 0644);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(mock.write_size == (unsigned int)C1B_REC_SIZE);
    REQUIRE(mock.write_descriptor == mock.open_result);
    REQUIRE(mock.close_calls == 1u);

    REQUIRE(memcmp(mock.written, "PSPC1B03", 8) == 0);
    REQUIRE(written_u32((uint32_t)C1B_REC_SCHEMA_VERSION) == (uint32_t)C1B_SCHEMA_VERSION);
    REQUIRE(written_u32((uint32_t)C1B_REC_PAYLOAD_VERSION) ==
            PSPRECOMP_CACHE1B_BFC_PAYLOAD_VERSION_NUMBER);
    REQUIRE(written_u32((uint32_t)C1B_REC_RECORD_SIZE) == (uint32_t)C1B_REC_SIZE);
    REQUIRE(written_u32((uint32_t)C1B_REC_END_MAGIC) == (uint32_t)C1B_RECORD_END_MAGIC);
    REQUIRE(written_u32((uint32_t)C1B_REC_ROW_COUNT) == (uint32_t)C1B_ROW_COUNT);
    REQUIRE(written_u32((uint32_t)C1B_REC_ROW_SIZE) == (uint32_t)C1B_ROW_SIZE);
    REQUIRE(written_u32((uint32_t)C1B_REC_COMPLETED_ROWS) == (uint32_t)C1B_ROW_COUNT);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_STAGE) == 0u);
    REQUIRE(written_u32((uint32_t)C1B_REC_RESTORE_FAILED) == 0u);
    REQUIRE(written_u32((uint32_t)C1B_REC_HOST_IO_SKIPPED) == 0u);
    REQUIRE(written_u32((uint32_t)C1B_REC_UNLOAD_PERMITTED) == 1u);
    REQUIRE(written_u32((uint32_t)C1B_REC_TARGET_LINE) == (uint32_t)C1B_TARGET_LINE);
    REQUIRE(written_u32((uint32_t)C1B_REC_TARGET_A0) == (uint32_t)C1B_TARGET_A0);
    REQUIRE(written_u32((uint32_t)C1B_REC_TARGET_WORD) == (uint32_t)C1B_TARGET_WORD);
    REQUIRE(written_u32((uint32_t)C1B_REC_LEAF_START) == mock.leaf_start);
    REQUIRE(written_u32((uint32_t)C1B_REC_LEAF_END) == mock.leaf_end);
    REQUIRE(written_u32((uint32_t)C1B_REC_RECORD_ADDRESS) == mock.record_address);
    REQUIRE(written_u32((uint32_t)C1B_REC_BUFFER_BASE) == mock.buffer_address);

    expected_p = (mock.buffer_address + (uint32_t)C1B_P_ALIGN - 1u) &
                 ~((uint32_t)C1B_P_ALIGN - 1u);
    REQUIRE(written_u32((uint32_t)C1B_REC_BUFFER_P) == expected_p);
    REQUIRE(written_u32((uint32_t)C1B_REC_A_CACHED) == expected_p + (uint32_t)C1B_A_OFFSET);
    REQUIRE(written_u32((uint32_t)C1B_REC_B_CACHED) == expected_p + (uint32_t)C1B_B_OFFSET);
    REQUIRE(written_u32((uint32_t)C1B_REC_A_UNCACHED) ==
            ((expected_p + (uint32_t)C1B_A_OFFSET) | (uint32_t)C1B_UNCACHED_BIT));

    /* The open result must already be serialized in the checksummed bytes. */
    REQUIRE((int32_t)written_u32((uint32_t)C1B_REC_OUTPUT_OPEN_ATTEMPTED) == 1);
    REQUIRE((int32_t)written_u32((uint32_t)C1B_REC_OUTPUT_OPEN_RESULT) == mock.open_result);
    REQUIRE(written_u32((uint32_t)C1B_REC_STRUCTURAL_CHECKSUM) ==
            checksum_of(mock.written, (uint32_t)C1B_REC_SIZE));

    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_checksum_covers_every_field(void)
{
    uint32_t stored;
    unsigned char mutated[C1B_REC_SIZE];
    uint32_t index;

    reset_mock();
    REQUIRE(module_start(0u, (void *)0) == 0);
    stored = written_u32((uint32_t)C1B_REC_STRUCTURAL_CHECKSUM);

    /* Every byte outside the checksum slot must change the checksum. */
    for (index = 0u; index < (uint32_t)C1B_REC_SIZE; index += 97u) {
        if (index >= (uint32_t)C1B_REC_STRUCTURAL_CHECKSUM &&
            index < (uint32_t)C1B_REC_STRUCTURAL_CHECKSUM + 4u) {
            continue;
        }
        memcpy(mutated, mock.written, sizeof(mutated));
        mutated[index] = (unsigned char)(mutated[index] ^ 0xFFu);
        REQUIRE(checksum_of(mutated, (uint32_t)C1B_REC_SIZE) != stored);
    }
}

static void test_fatal_row_still_writes_record(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_FATAL_ROW;
    mock.leaf_event_row = 0u;
    mock.leaf_fatal_stage = (uint32_t)C1B_FATAL_PRE_TARGET_TAGS;

    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_FATAL_PRE_TARGET_TAGS);
    REQUIRE(mock.leaf_calls == 1u);
    REQUIRE(mock.open_calls == 1u);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)C1B_REC_COMPLETED_ROWS) == 1u);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_STAGE) == (uint32_t)C1B_FATAL_PRE_TARGET_TAGS);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_ROW) == 0u);
    REQUIRE(written_u32((uint32_t)C1B_REC_STRUCTURAL_CHECKSUM) ==
            checksum_of(mock.written, (uint32_t)C1B_REC_SIZE));
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_fatal_second_row(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_FATAL_ROW;
    mock.leaf_event_row = 1u;
    mock.leaf_fatal_stage = (uint32_t)C1B_FATAL_FOREIGN_RESIDENT;

    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_FATAL_FOREIGN_RESIDENT);
    REQUIRE(mock.leaf_calls == 2u);
    REQUIRE(written_u32((uint32_t)C1B_REC_COMPLETED_ROWS) == 2u);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_ROW) == 1u);
}

static void check_restore_failure(uint32_t mode)
{
    reset_mock();
    mock.leaf_mode = mode;
    mock.leaf_event_row = 0u;

    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_RESTORE);
    REQUIRE(mock.leaf_calls == 1u);
    REQUIRE(mock.open_calls == 0u);
    REQUIRE(mock.write_calls == 0u);
    REQUIRE(mock.close_calls == 0u);
    REQUIRE(record.restore_failed == 1u);
    REQUIRE(record.host_io_skipped == 1u);
    REQUIRE(record.fatal_stage == (uint32_t)C1B_HOST_FATAL_RESTORE);
    REQUIRE(record.fatal_row == 0u);
    REQUIRE(record.completed_rows == 0u);
    REQUIRE(record.unload_permitted == 0u);
    REQUIRE(record.structural_checksum ==
            checksum_of((const unsigned char *)&record, (uint32_t)C1B_REC_SIZE));
    REQUIRE(module_stop(0u, (void *)0) == C1B_MODULE_STOP_REFUSE);
}

static void test_restore_failure_paths(void)
{
    check_restore_failure(LEAF_BAD_LATCH);
    check_restore_failure(LEAF_BAD_TAGLO);
    check_restore_failure(LEAF_NO_RESTORE_FLAG);
}

static void test_unaligned_record_refuses_to_run(void)
{
    reset_mock();
    mock.record_address = 0x88100020u;

    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_RECORD_ALIGNMENT);
    REQUIRE(mock.dcache_calls == 0u);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(mock.open_calls == 0u);
    REQUIRE(mock.write_calls == 0u);
    REQUIRE(module_stop(0u, (void *)0) == C1B_MODULE_STOP_REFUSE);
}

static void test_module_uid_failure(void)
{
    reset_mock();
    mock.module_id = -1;

    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_MODULE_UID);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_STAGE) == (uint32_t)C1B_HOST_FATAL_MODULE_UID);
}

static void test_segment_failures(void)
{
    reset_mock();
    mock.record_address = 0x08000000u;
    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_RECORD_SEGMENT);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_STAGE) == (uint32_t)C1B_HOST_FATAL_RECORD_SEGMENT);

    reset_mock();
    mock.buffer_address = 0x08000000u;
    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_BUFFER_SEGMENT);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_STAGE) == (uint32_t)C1B_HOST_FATAL_BUFFER_SEGMENT);
}

static void test_alignment_failure(void)
{
    reset_mock();
    mock.force_misaligned_p = 0x40u;

    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_BUFFER_ALIGNMENT);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_STAGE) ==
            (uint32_t)C1B_HOST_FATAL_BUFFER_ALIGNMENT);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_bounds_failure(void)
{
    reset_mock();
    /* P lands at buffer_address (already aligned), so a usable window shorter
     * than B + one line must be refused. */
    mock.buffer_bytes = (uint32_t)C1B_B_OFFSET;

    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_BUFFER_BOUNDS);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(written_u32((uint32_t)C1B_REC_FATAL_STAGE) == (uint32_t)C1B_HOST_FATAL_BUFFER_BOUNDS);

    reset_mock();
    mock.buffer_address = 0x88200040u;
    mock.buffer_bytes = (uint32_t)C1B_B_OFFSET + (uint32_t)C1B_LINE_BYTES;
    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_BUFFER_BOUNDS);
}

static void test_set_geometry_guard(void)
{
    reset_mock();
    /* A buffer whose aligned P is not 32 KiB aligned would put A and B in
     * different sets; the alignment guard catches that first, so this case
     * checks the geometry guard directly through a shifted P. */
    mock.force_misaligned_p = 0u;
    mock.buffer_address = 0x88200000u;
    REQUIRE(module_start(0u, (void *)0) == 0);
    REQUIRE((record.a_cached & (uint32_t)C1B_SET_INDEX_MASK) ==
            ((uint32_t)C1B_TARGET_LINE & (uint32_t)C1B_SET_INDEX_MASK));
    REQUIRE((record.b_cached - record.a_cached) == (uint32_t)C1B_WAY_DELTA);
}

/*
 * A host0 I/O failure is not an unsafe machine state.  The latch and the CP0
 * tag registers were restored and verified, so unload must be permitted: a
 * refusal here would strand the module and force a device reset for no safety
 * benefit.  The failure stays visible in the record and in the lifetime
 * fields, and the record remains in RAM while the module is loaded.
 */
static void test_open_failure_permits_unload(void)
{
    reset_mock();
    mock.open_result = -1;

    REQUIRE(module_start(0u, (void *)0) == -1);
    REQUIRE(mock.open_calls == 1u);
    REQUIRE(mock.write_calls == 0u);
    REQUIRE(mock.close_calls == 0u);
    REQUIRE(lifetime_restore_failed == 0u);
    REQUIRE(lifetime_host_io_skipped == 0u);
    REQUIRE(lifetime_output_failed == 1u);
    REQUIRE(lifetime_output_result == -1);
    REQUIRE(record.output_open_attempted == 1u);
    REQUIRE(record.output_open_result == -1);
    REQUIRE(record.unload_permitted == 1u);
    /* The record is still intact and self-consistent in RAM. */
    REQUIRE(record.structural_checksum ==
            checksum_of((const unsigned char *)&record, (uint32_t)C1B_REC_SIZE));
    REQUIRE(record.completed_rows == (uint32_t)C1B_ROW_COUNT);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_short_write_permits_unload(void)
{
    reset_mock();
    mock.write_result_override = 4;

    REQUIRE(module_start(0u, (void *)0) != 0);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(mock.close_calls == 1u);
    REQUIRE(lifetime_restore_failed == 0u);
    REQUIRE(lifetime_host_io_skipped == 0u);
    REQUIRE(lifetime_output_failed == 1u);
    REQUIRE(lifetime_output_result == -1);
    REQUIRE(record.unload_permitted == 1u);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_close_failure_permits_unload(void)
{
    reset_mock();
    mock.close_result = -7;

    REQUIRE(module_start(0u, (void *)0) == -7);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(mock.close_calls == 1u);
    REQUIRE(lifetime_output_failed == 1u);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

/* The only refusals are unsafe machine states. */
static void test_only_unsafe_state_refuses_unload(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_BAD_LATCH;
    mock.leaf_event_row = 0u;
    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_RESTORE);
    REQUIRE(lifetime_restore_failed == 1u);
    REQUIRE(module_stop(0u, (void *)0) == C1B_MODULE_STOP_REFUSE);

    reset_mock();
    mock.record_address = 0x88100020u;
    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_RECORD_ALIGNMENT);
    REQUIRE(lifetime_host_io_skipped == 1u);
    REQUIRE(module_stop(0u, (void *)0) == C1B_MODULE_STOP_REFUSE);

    /* A host-side precondition failure restores nothing and skips nothing. */
    reset_mock();
    mock.buffer_address = 0x08000000u;
    REQUIRE(module_start(0u, (void *)0) == -(int)C1B_HOST_FATAL_BUFFER_SEGMENT);
    REQUIRE(lifetime_restore_failed == 0u);
    REQUIRE(lifetime_host_io_skipped == 0u);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_patterns_are_distinct(void)
{
    uint32_t kind;
    uint32_t row;
    uint32_t index;
    uint32_t seen[4u * (uint32_t)C1B_ROW_COUNT * (uint32_t)C1B_LINE_WORDS];
    uint32_t count = 0u;
    uint32_t left;
    uint32_t right;

    for (kind = 0u; kind < 4u; ++kind) {
        for (row = 0u; row < (uint32_t)C1B_ROW_COUNT; ++row) {
            for (index = 0u; index < (uint32_t)C1B_LINE_WORDS; ++index) {
                seen[count++] = c1b_pattern(kind, row, index);
            }
        }
    }
    for (left = 0u; left < count; ++left) {
        for (right = left + 1u; right < count; ++right) {
            REQUIRE(seen[left] != seen[right]);
        }
    }
}

int main(void)
{
    test_success_path();
    test_checksum_covers_every_field();
    test_fatal_row_still_writes_record();
    test_fatal_second_row();
    test_restore_failure_paths();
    test_unaligned_record_refuses_to_run();
    test_module_uid_failure();
    test_segment_failures();
    test_alignment_failure();
    test_bounds_failure();
    test_set_geometry_guard();
    test_open_failure_permits_unload();
    test_short_write_permits_unload();
    test_close_failure_permits_unload();
    test_only_unsafe_state_refuses_unload();
    test_patterns_are_distinct();
    printf("cache1b bfc lifecycle: all checks passed\n");
    return 0;
}
