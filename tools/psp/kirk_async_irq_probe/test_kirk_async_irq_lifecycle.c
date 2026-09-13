/*
 * Host lifecycle test for the KIRK asynchronous-IRQ probe module.
 *
 * main.c is compiled into this translation unit with
 * -DPSPRECOMP_KIRK_ASYNC_IRQ_HOST_TEST=1 so that the real module_start /
 * module_stop bodies run against mocked SDK calls and a mocked leaf.  The
 * assertions below are about the exact bytes handed to sceIoWrite, the
 * ordering of the structural checksum against every other field, the source
 * block the module builds for KIRK, and the failure paths that must refuse
 * host I/O or refuse unload.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PSPRECOMP_KIRK_ASYNC_IRQ_HOST_TEST 1
#include "main.c"

#define REQUIRE(expr)                                                        \
    do {                                                                     \
        if (!(expr)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);  \
            exit(1);                                                         \
        }                                                                    \
    } while (0)

const unsigned char psprecomp_kirk_async_irq_leaf_start[4] = {0, 0, 0, 0};
const unsigned char psprecomp_kirk_async_irq_leaf_end[4] = {0, 0, 0, 0};

enum LeafMode {
    LEAF_CLEAN = 0,
    LEAF_FATAL_ROW = 1,
    LEAF_BAD_LATCH = 2,
    LEAF_NO_RESTORE_FLAG = 3,
    LEAF_KIRK_NOT_IDLE = 4,
    LEAF_PENDING_LEFT_SET = 5,
    LEAF_NO_DIGEST = 6,
    LEAF_CORRUPT_GUARD = 7,
    LEAF_BUSCLOCK_NOT_RESTORED = 8
};

struct MockState {
    uint32_t record_address;
    uint32_t buffer_address;
    uint32_t leaf_start;
    uint32_t leaf_end;
    int32_t module_id;
    int open_result;
    int write_result_override;
    int close_result;

    uint32_t leaf_mode;
    uint32_t leaf_event_row;
    uint32_t leaf_fatal_stage;
    uint32_t leaf_final_status;
    uint32_t busclock_before;

    uint32_t leaf_calls;
    uint32_t dcache_calls;
    const void *dcache_address[4];
    unsigned int dcache_size[4];
    uint32_t open_calls;
    uint32_t write_calls;
    uint32_t close_calls;
    int open_flags;
    int open_mode;
    char open_path[128];
    unsigned int write_size;
    int write_descriptor;
    unsigned char written[KAI_REC_SIZE];
};

static struct MockState mock;

static void reset_mock(void)
{
    memset(&mock, 0, sizeof(mock));
    mock.record_address = 0x88100000u;
    mock.buffer_address = 0x88200000u;
    mock.leaf_start = 0x88000100u;
    mock.leaf_end = 0x88000900u;
    mock.module_id = 0x04083F55;
    mock.open_result = 17;
    mock.write_result_override = 0;
    mock.close_result = 0;
    mock.leaf_mode = LEAF_CLEAN;
    mock.leaf_event_row = 0u;
    mock.leaf_fatal_stage = (uint32_t)KAI_FATAL_POLL_TIMEOUT;
    mock.leaf_final_status = 0u;
    mock.busclock_before = 0x00000203u;
    memset((void *)&record, 0, sizeof(record));
    memset(owned_buffer, 0, sizeof(owned_buffer));
}

uint32_t psprecomp_kirk_async_irq_host_address_of(const volatile void *object)
{
    const unsigned char *pointer = (const unsigned char *)object;
    const unsigned char *record_base = (const unsigned char *)&record;

    if (pointer >= record_base && pointer < record_base + sizeof(record)) {
        return mock.record_address + (uint32_t)(pointer - record_base);
    }
    if (pointer >= owned_buffer && pointer < owned_buffer + sizeof(owned_buffer)) {
        return mock.buffer_address + (uint32_t)(pointer - owned_buffer);
    }
    if (pointer == psprecomp_kirk_async_irq_leaf_start) {
        return mock.leaf_start;
    }
    if (pointer == psprecomp_kirk_async_irq_leaf_end) {
        return mock.leaf_end;
    }
    return 0u;
}

volatile void *psprecomp_kirk_async_irq_host_uncached_ptr(volatile void *object)
{
    return object;
}

int sceKernelGetModuleIdByAddress(const void *address)
{
    (void)address;
    return mock.module_id;
}

void sceKernelDcacheWritebackInvalidateRange(const void *address, unsigned int size)
{
    if (mock.dcache_calls < 4u) {
        mock.dcache_address[mock.dcache_calls] = address;
        mock.dcache_size[mock.dcache_calls] = size;
    }
    mock.dcache_calls++;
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

static void mock_sample(volatile KirkAsyncIrqRow *row, uint32_t slot, uint32_t bit,
                        uint32_t status, uint32_t result, uint32_t raw, uint32_t masked,
                        uint32_t mfic, uint32_t count)
{
    row->samples[slot][0] = status;
    row->samples[slot][1] = result;
    row->samples[slot][2] = raw;
    row->samples[slot][3] = masked;
    row->samples[slot][4] = 0u;
    row->samples[slot][5] = 0x00008600u;
    row->samples[slot][6] = mfic;
    row->samples[slot][7] = count;
    row->sample_valid_mask |= bit;
}

/* Simulate KIRK: write the SHA-1 the host expects into the destination line. */
static void mock_kirk_dma(void)
{
    volatile unsigned char *destination =
        buffer_k1 + (uint32_t)KAI_OFF_DST_DATA;
    uint32_t index;

    for (index = 0u; index < (uint32_t)KAI_SHA1_DIGEST_BYTES; ++index) {
        destination[index] = kai_expected_sha1[index];
    }
}

static void fill_clean_row(volatile KirkAsyncIrqRow *row)
{
    uint32_t stage;
    uint32_t observation = 0u;
    uint32_t count = 0x00010000u;

    row->entry_latch = 1u;
    row->disabled_latch = 0u;
    row->restored_latch = 1u;
    row->config = (uint32_t)KAI_EXPECTED_CONFIG;
    row->busclock_before = mock.busclock_before;
    row->busclock_enabled_read = mock.busclock_before | (uint32_t)KAI_BUSCLOCK_KIRK_BIT;
    row->busclock_restored_read = mock.busclock_before;
    row->precheck_status_1c = 0u;
    row->precheck_intc_raw = 0u;
    row->precheck_intc_masked = 0u;
    row->count_before_start = count;
    row->count_after_start = count + 0x20u;
    row->count_at_poll_exit = count + 0x420u;
    row->count_delta = 0x400u;
    row->poll_iterations = 3u;
    row->poll_exit_reason = (uint32_t)KAI_POLL_EXIT_STATUS;
    row->status_at_poll_exit = (uint32_t)KAI_KIRK_STATUS_PHASE1;
    row->result_at_poll_exit = (uint32_t)KAI_KIRK_RESULT_SUCCESS;
    row->ack_fixed_written = 0u;
    row->ack_status_written = 0u;
    row->ack_status_value = 0u;
    row->end_async_written = 0u;
    row->recovery_ack_used = 0u;
    row->recovery_ack_value = 0u;
    row->final_status_1c = mock.leaf_final_status;
    row->final_intc_raw = 0u;
    row->final_intc_masked = 0u;
    row->sample_valid_mask = 0u;

    stage = (uint32_t)KAI_STAGE_ENTRY_SAMPLED | (uint32_t)KAI_STAGE_LATCH_SUSPENDED |
            (uint32_t)KAI_STAGE_PRECONDITIONS_OK | (uint32_t)KAI_STAGE_COMMAND_WRITTEN |
            (uint32_t)KAI_STAGE_ADDRESSES_WRITTEN | (uint32_t)KAI_STAGE_STARTED |
            (uint32_t)KAI_STAGE_POLL_DONE | (uint32_t)KAI_STAGE_COMPLETE_SAMPLED |
            (uint32_t)KAI_STAGE_FINAL_SAMPLED |
            (uint32_t)KAI_STAGE_SAFE_STATE_VERIFIED |
            (uint32_t)KAI_STAGE_BUSCLOCK_ENABLED |
            (uint32_t)KAI_STAGE_BUSCLOCK_RESTORED |
            (uint32_t)KAI_STAGE_RESTORED | (uint32_t)KAI_STAGE_RESTORED_SAMPLED;
    if (mock.leaf_final_status == 0u) {
        stage |= (uint32_t)KAI_STAGE_IDLE_VERIFIED;
    }

    mock_sample(row, (uint32_t)KAI_SLOT_PRE, (uint32_t)KAI_SLOT_BIT_PRE,
                0u, 0u, 0u, 0u, 0u, count - 0x40u);
    mock_sample(row, (uint32_t)KAI_SLOT_STARTED, (uint32_t)KAI_SLOT_BIT_STARTED,
                0u, 0u, 0u, 0u, 0u, count + 0x30u);
    mock_sample(row, (uint32_t)KAI_SLOT_COMPLETE, (uint32_t)KAI_SLOT_BIT_COMPLETE,
                (uint32_t)KAI_KIRK_STATUS_PHASE1, 0u, (uint32_t)KAI_KIRK_IRQ_BIT,
                (uint32_t)KAI_KIRK_IRQ_BIT, 0u, count + 0x430u);
    observation |= (uint32_t)KAI_OBS_PENDING_RAW_AT_COMPLETE;
    observation |= (uint32_t)KAI_OBS_PENDING_MSK_AT_COMPLETE;

    if (row->arm_enable != 0u) {
        stage |= (uint32_t)KAI_STAGE_ARM_WRITTEN;
        observation |= (uint32_t)KAI_OBS_ARM_WRITTEN;
    }
    if (row->ack_fixed_enable != 0u) {
        row->ack_fixed_written = 1u;
        stage |= (uint32_t)KAI_STAGE_ACK_FIXED;
        observation |= (uint32_t)KAI_OBS_ACK_FIXED_WRITTEN;
        mock_sample(row, (uint32_t)KAI_SLOT_ACK_FIXED, (uint32_t)KAI_SLOT_BIT_ACK_FIXED,
                    0u, 0u, 0u, 0u, 0u, count + 0x440u);
    }
    if (row->ack_status_enable != 0u) {
        row->ack_status_written = 1u;
        row->ack_status_value = (uint32_t)KAI_KIRK_STATUS_PHASE1;
        stage |= (uint32_t)KAI_STAGE_ACK_STATUS;
        observation |= (uint32_t)KAI_OBS_ACK_STATUS_WRITTEN;
        mock_sample(row, (uint32_t)KAI_SLOT_ACK_STATUS, (uint32_t)KAI_SLOT_BIT_ACK_STATUS,
                    0u, 0u, 0u, 0u, 0u, count + 0x450u);
    }
    if (row->end_async_enable != 0u) {
        row->end_async_written = 1u;
        stage |= (uint32_t)KAI_STAGE_END_ASYNC;
        observation |= (uint32_t)KAI_OBS_END_ASYNC_WRITTEN;
        mock_sample(row, (uint32_t)KAI_SLOT_END_ASYNC, (uint32_t)KAI_SLOT_BIT_END_ASYNC,
                    0u, 0u, 0u, 0u, 0u, count + 0x460u);
    }

    mock_sample(row, (uint32_t)KAI_SLOT_FINAL, (uint32_t)KAI_SLOT_BIT_FINAL,
                0u, 0u, 0u, 0u, 0u, count + 0x470u);
    mock_sample(row, (uint32_t)KAI_SLOT_RESTORED, (uint32_t)KAI_SLOT_BIT_RESTORED,
                0u, 0u, 0u, 0u, 1u, count + 0x480u);

    row->stage_flags = stage;
    row->observation_flags = observation;
    row->fatal_stage = (uint32_t)KAI_FATAL_NONE;
}

void psprecomp_kirk_async_irq_leaf(volatile void *row_uncached)
{
    volatile KirkAsyncIrqRow *row = (volatile KirkAsyncIrqRow *)row_uncached;
    uint32_t index = row->row_index;

    mock.leaf_calls++;
    fill_clean_row(row);
    if (mock.leaf_mode != LEAF_NO_DIGEST || index != mock.leaf_event_row) {
        mock_kirk_dma();
    }

    if (index != mock.leaf_event_row) {
        return;
    }

    switch (mock.leaf_mode) {
    case LEAF_FATAL_ROW:
        row->fatal_stage = mock.leaf_fatal_stage;
        break;
    case LEAF_BAD_LATCH:
        row->restored_latch = 0u;
        break;
    case LEAF_NO_RESTORE_FLAG:
        row->stage_flags &= ~(uint32_t)KAI_STAGE_RESTORED_SAMPLED;
        break;
    case LEAF_KIRK_NOT_IDLE:
        /* A status bit OUTSIDE the idle mask is what makes the state unsafe. */
        row->stage_flags &= ~((uint32_t)KAI_STAGE_IDLE_VERIFIED |
                              (uint32_t)KAI_STAGE_SAFE_STATE_VERIFIED);
        row->final_status_1c = 0x22u;
        row->fatal_stage = (uint32_t)KAI_FATAL_KIRK_NOT_IDLE;
        break;
    case LEAF_PENDING_LEFT_SET:
        row->stage_flags &= ~((uint32_t)KAI_STAGE_IDLE_VERIFIED |
                              (uint32_t)KAI_STAGE_SAFE_STATE_VERIFIED);
        row->final_intc_raw = (uint32_t)KAI_KIRK_IRQ_BIT;
        row->fatal_stage = (uint32_t)KAI_FATAL_PENDING_LEFT_SET;
        break;
    case LEAF_BUSCLOCK_NOT_RESTORED:
        row->stage_flags &= ~(uint32_t)KAI_STAGE_BUSCLOCK_RESTORED;
        row->busclock_restored_read =
            mock.busclock_before | (uint32_t)KAI_BUSCLOCK_KIRK_BIT;
        break;
    case LEAF_CORRUPT_GUARD: {
        volatile uint32_t *guard =
            (volatile uint32_t *)(void *)(buffer_k1 + (uint32_t)KAI_OFF_DST_GUARD_POST);
        guard[3] ^= 0xFFFFFFFFu;
        break;
    }
    default:
        break;
    }
}

static uint32_t checksum_of(const unsigned char *bytes, uint32_t size)
{
    uint32_t hash = 2166136261u;
    uint32_t index;

    for (index = 0u; index < size; ++index) {
        unsigned char byte = (index >= (uint32_t)KAI_REC_STRUCTURAL_CHECKSUM &&
                              index < (uint32_t)KAI_REC_STRUCTURAL_CHECKSUM + 4u)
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
    uint32_t index;

    reset_mock();
    start_result = module_start(0u, (void *)0);
    REQUIRE(start_result == 0);

    REQUIRE(mock.dcache_calls == 2u);
    REQUIRE(mock.dcache_address[0] == (const void *)&record);
    REQUIRE(mock.dcache_size[0] == sizeof(record));
    REQUIRE(mock.dcache_address[1] == (const void *)owned_buffer);
    REQUIRE(mock.dcache_size[1] == sizeof(owned_buffer));

    REQUIRE(mock.leaf_calls == (uint32_t)KAI_ROW_COUNT);
    REQUIRE(mock.open_calls == 1u);
    REQUIRE(strcmp(mock.open_path, KAI_OUTPUT_PATH) == 0);
    REQUIRE(mock.open_flags == (PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL));
    REQUIRE(mock.open_mode == 0644);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(mock.write_size == (unsigned int)KAI_REC_SIZE);
    REQUIRE(mock.write_descriptor == mock.open_result);
    REQUIRE(mock.close_calls == 1u);

    REQUIRE(memcmp(mock.written, "PSPKAI03", 8) == 0);
    REQUIRE(written_u32((uint32_t)KAI_REC_SCHEMA_VERSION) == (uint32_t)KAI_SCHEMA_VERSION);
    REQUIRE(written_u32((uint32_t)KAI_REC_PAYLOAD_VERSION) ==
            PSPRECOMP_KIRK_ASYNC_IRQ_PAYLOAD_VERSION_NUMBER);
    REQUIRE(written_u32((uint32_t)KAI_REC_RECORD_SIZE) == (uint32_t)KAI_REC_SIZE);
    REQUIRE(written_u32((uint32_t)KAI_REC_END_MAGIC) == (uint32_t)KAI_RECORD_END_MAGIC);
    REQUIRE(written_u32((uint32_t)KAI_REC_ROW_COUNT) == (uint32_t)KAI_ROW_COUNT);
    REQUIRE(written_u32((uint32_t)KAI_REC_ROW_SIZE) == (uint32_t)KAI_ROW_SIZE);
    REQUIRE(written_u32((uint32_t)KAI_REC_REPEAT_COUNT) == (uint32_t)KAI_REPEAT_COUNT);
    REQUIRE(written_u32((uint32_t)KAI_REC_COMPLETED_ROWS) == (uint32_t)KAI_ROW_COUNT);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_STAGE) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_RESTORE_FAILED) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_KIRK_LEFT_NON_IDLE) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_PENDING_LEFT_SET) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_GUARD_FAILED) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_HOST_IO_SKIPPED) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_UNLOAD_PERMITTED) == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_KIRK_BASE) == (uint32_t)KAI_KIRK_BASE);
    REQUIRE(written_u32((uint32_t)KAI_REC_INTC_BASE) == (uint32_t)KAI_INTC_BASE);
    REQUIRE(written_u32((uint32_t)KAI_REC_KIRK_IRQ_BIT) == (uint32_t)KAI_KIRK_IRQ_BIT);
    REQUIRE(written_u32((uint32_t)KAI_REC_KIRK_COMMAND) == (uint32_t)KAI_KIRK_COMMAND_SHA1);
    REQUIRE(written_u32((uint32_t)KAI_REC_INPUT_BYTES) == (uint32_t)KAI_INPUT_BYTES);
    REQUIRE(written_u32((uint32_t)KAI_REC_INPUT_TOTAL_BYTES) == (uint32_t)KAI_INPUT_TOTAL_BYTES);
    REQUIRE(written_u32((uint32_t)KAI_REC_LEAF_START) == mock.leaf_start);
    REQUIRE(written_u32((uint32_t)KAI_REC_LEAF_END) == mock.leaf_end);
    REQUIRE(written_u32((uint32_t)KAI_REC_RECORD_ADDRESS) == mock.record_address);
    REQUIRE(written_u32((uint32_t)KAI_REC_BUFFER_BASE) == mock.buffer_address);
    REQUIRE(written_u32((uint32_t)KAI_REC_SRC_DATA_BASE) ==
            mock.buffer_address + (uint32_t)KAI_OFF_SRC_DATA);
    REQUIRE(written_u32((uint32_t)KAI_REC_SRC_DATA_PHYS) ==
            ((mock.buffer_address + (uint32_t)KAI_OFF_SRC_DATA) & (uint32_t)KAI_PHYS_MASK));
    REQUIRE(written_u32((uint32_t)KAI_REC_DST_DATA_PHYS) ==
            ((mock.buffer_address + (uint32_t)KAI_OFF_DST_DATA) & (uint32_t)KAI_PHYS_MASK));
    REQUIRE(memcmp(mock.written + (uint32_t)KAI_REC_EXPECTED_SHA1, kai_expected_sha1,
                   (size_t)KAI_SHA1_DIGEST_BYTES) == 0);

    /* The open result must already be serialized in the checksummed bytes. */
    REQUIRE((int32_t)written_u32((uint32_t)KAI_REC_OUTPUT_OPEN_ATTEMPTED) == 1);
    REQUIRE((int32_t)written_u32((uint32_t)KAI_REC_OUTPUT_OPEN_RESULT) == mock.open_result);
    REQUIRE(written_u32((uint32_t)KAI_REC_STRUCTURAL_CHECKSUM) ==
            checksum_of(mock.written, (uint32_t)KAI_REC_SIZE));

    for (index = 0u; index < (uint32_t)KAI_ROW_COUNT; ++index) {
        const volatile KirkAsyncIrqRow *row = &record.rows[index];

        REQUIRE(row->row_index == index);
        REQUIRE(row->row_kind == index % (uint32_t)KAI_ROW_KIND_COUNT);
        REQUIRE(row->repetition == index / (uint32_t)KAI_ROW_KIND_COUNT);
        REQUIRE(row->host_leaf_called == 1u);
        REQUIRE(row->host_restore_ok == 1u);
        REQUIRE(row->host_guard_ok == 1u);
        REQUIRE(row->host_digest_ok == 1u);
        REQUIRE(row->command == (uint32_t)KAI_KIRK_COMMAND_SHA1);
        REQUIRE(row->poll_loop_budget == (uint32_t)KAI_POLL_LOOP_BUDGET);
        REQUIRE(row->poll_count_budget == (uint32_t)KAI_POLL_COUNT_BUDGET);
    }

    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_row_plan_is_the_documented_one(void)
{
    reset_mock();
    REQUIRE(module_start(0u, (void *)0) == 0);

    /* R0 firmware shape. */
    REQUIRE(record.rows[0].arm_enable == 1u);
    REQUIRE(record.rows[0].arm_value == 0x33u);
    REQUIRE(record.rows[0].ack_fixed_enable == 0u);
    REQUIRE(record.rows[0].ack_status_enable == 1u);
    REQUIRE(record.rows[0].end_async_enable == 1u);
    REQUIRE(record.rows[0].end_async_value == 0x33u);
    /* R1 arm 0. */
    REQUIRE(record.rows[1].arm_enable == 1u);
    REQUIRE(record.rows[1].arm_value == 0x00u);
    /* R2 arm 1. */
    REQUIRE(record.rows[2].arm_enable == 1u);
    REQUIRE(record.rows[2].arm_value == 0x01u);
    /* R3 partial acknowledge. */
    REQUIRE(record.rows[3].arm_value == 0x33u);
    REQUIRE(record.rows[3].ack_fixed_enable == 1u);
    REQUIRE(record.rows[3].ack_fixed_value == 0x10u);
    REQUIRE(record.rows[3].ack_status_enable == 1u);
    /* R4 superset acknowledge only. */
    REQUIRE(record.rows[4].arm_value == 0x33u);
    REQUIRE(record.rows[4].ack_fixed_enable == 1u);
    REQUIRE(record.rows[4].ack_fixed_value == 0x33u);
    REQUIRE(record.rows[4].ack_status_enable == 0u);
    /* R5 polled: no 0x20 and no 0x24 write at all. */
    REQUIRE(record.rows[5].arm_enable == 0u);
    REQUIRE(record.rows[5].end_async_enable == 0u);
    REQUIRE(record.rows[5].ack_status_enable == 1u);

    /* The second repetition repeats the plan exactly. */
    REQUIRE(record.rows[6].arm_value == record.rows[0].arm_value);
    REQUIRE(record.rows[11].arm_enable == record.rows[5].arm_enable);
    REQUIRE(record.rows[11].end_async_enable == record.rows[5].end_async_enable);
}

static void test_source_block_is_the_kirk_command11_layout(void)
{
    const unsigned char *source;
    uint32_t index;

    reset_mock();
    REQUIRE(module_start(0u, (void *)0) == 0);
    source = owned_buffer + (uint32_t)KAI_OFF_SRC_DATA;

    /* Four-byte little-endian data length, then the data. */
    REQUIRE(source[0] == (unsigned char)((uint32_t)KAI_INPUT_BYTES & 0xFFu));
    REQUIRE(source[1] == (unsigned char)(((uint32_t)KAI_INPUT_BYTES >> 8) & 0xFFu));
    REQUIRE(source[2] == 0u);
    REQUIRE(source[3] == 0u);
    for (index = 0u; index < (uint32_t)KAI_INPUT_BYTES; ++index) {
        REQUIRE(source[(uint32_t)KAI_INPUT_HEADER_BYTES + index] ==
                (unsigned char)((index * (uint32_t)KAI_INPUT_STEP +
                                 (uint32_t)KAI_INPUT_BIAS) & 0xFFu));
    }
    REQUIRE(guards_intact() == 1u);
}

static void test_checksum_covers_every_field(void)
{
    uint32_t stored;
    unsigned char mutated[KAI_REC_SIZE];
    uint32_t index;

    reset_mock();
    REQUIRE(module_start(0u, (void *)0) == 0);
    stored = written_u32((uint32_t)KAI_REC_STRUCTURAL_CHECKSUM);

    /* Every byte outside the checksum slot must change the checksum. */
    for (index = 0u; index < (uint32_t)KAI_REC_SIZE; index += 97u) {
        if (index >= (uint32_t)KAI_REC_STRUCTURAL_CHECKSUM &&
            index < (uint32_t)KAI_REC_STRUCTURAL_CHECKSUM + 4u) {
            continue;
        }
        memcpy(mutated, mock.written, sizeof(mutated));
        mutated[index] = (unsigned char)(mutated[index] ^ 0xFFu);
        REQUIRE(checksum_of(mutated, (uint32_t)KAI_REC_SIZE) != stored);
    }
}

static void test_fatal_row_still_writes_record(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_FATAL_ROW;
    mock.leaf_event_row = 2u;
    mock.leaf_fatal_stage = (uint32_t)KAI_FATAL_POLL_TIMEOUT;

    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_FATAL_POLL_TIMEOUT);
    REQUIRE(mock.leaf_calls == 3u);
    REQUIRE(mock.open_calls == 1u);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_COMPLETED_ROWS) == 3u);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_STAGE) == (uint32_t)KAI_FATAL_POLL_TIMEOUT);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_ROW) == 2u);
    REQUIRE(written_u32((uint32_t)KAI_REC_STRUCTURAL_CHECKSUM) ==
            checksum_of(mock.written, (uint32_t)KAI_REC_SIZE));
    /* A row-level fatal that left the machine idle is still safe to unload. */
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void check_restore_failure(uint32_t mode)
{
    reset_mock();
    mock.leaf_mode = mode;
    mock.leaf_event_row = 1u;

    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_HOST_FATAL_RESTORE);
    REQUIRE(mock.leaf_calls == 2u);
    REQUIRE(mock.open_calls == 0u);
    REQUIRE(mock.write_calls == 0u);
    REQUIRE(mock.close_calls == 0u);
    REQUIRE(record.restore_failed == 1u);
    REQUIRE(record.host_io_skipped == 1u);
    REQUIRE(record.fatal_stage == (uint32_t)KAI_HOST_FATAL_RESTORE);
    REQUIRE(record.fatal_row == 1u);
    REQUIRE(record.completed_rows == 1u);
    REQUIRE(record.unload_permitted == 0u);
    REQUIRE(record.structural_checksum ==
            checksum_of((const unsigned char *)&record, (uint32_t)KAI_REC_SIZE));
    REQUIRE(module_stop(0u, (void *)0) == KAI_MODULE_STOP_REFUSE);
}

static void test_restore_failure_paths(void)
{
    check_restore_failure(LEAF_BAD_LATCH);
    check_restore_failure(LEAF_NO_RESTORE_FLAG);
}

static void test_kirk_left_non_idle_refuses_unload(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_KIRK_NOT_IDLE;
    mock.leaf_event_row = 4u;

    REQUIRE(module_start(0u, (void *)0) != 0);
    REQUIRE(mock.leaf_calls == 5u);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_KIRK_LEFT_NON_IDLE) == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_PENDING_LEFT_SET) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_UNLOAD_PERMITTED) == 0u);
    REQUIRE(module_stop(0u, (void *)0) == KAI_MODULE_STOP_REFUSE);
}

static void test_pending_left_set_refuses_unload(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_PENDING_LEFT_SET;
    mock.leaf_event_row = 0u;

    REQUIRE(module_start(0u, (void *)0) != 0);
    REQUIRE(mock.leaf_calls == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_PENDING_LEFT_SET) == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_UNLOAD_PERMITTED) == 0u);
    REQUIRE(module_stop(0u, (void *)0) == KAI_MODULE_STOP_REFUSE);
}

static void test_guard_corruption_stops_the_run(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_CORRUPT_GUARD;
    mock.leaf_event_row = 3u;

    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_HOST_FATAL_GUARD);
    REQUIRE(mock.leaf_calls == 4u);
    REQUIRE(written_u32((uint32_t)KAI_REC_GUARD_FAILED) == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_STAGE) == (uint32_t)KAI_HOST_FATAL_GUARD);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_ROW) == 3u);
    REQUIRE(record.rows[3].host_guard_ok == 0u);
    /* A corrupted guard is evidence, not an unsafe machine state. */
    REQUIRE(written_u32((uint32_t)KAI_REC_UNLOAD_PERMITTED) == 1u);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_missing_digest_is_recorded_but_not_fatal(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_NO_DIGEST;
    mock.leaf_event_row = 5u;

    REQUIRE(module_start(0u, (void *)0) == 0);
    REQUIRE(mock.leaf_calls == (uint32_t)KAI_ROW_COUNT);
    REQUIRE(record.rows[5].host_digest_ok == 0u);
    REQUIRE(record.rows[4].host_digest_ok == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_UNLOAD_PERMITTED) == 1u);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_unaligned_record_refuses_to_run(void)
{
    reset_mock();
    mock.record_address = 0x88100020u;

    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_HOST_FATAL_RECORD_ALIGNMENT);
    REQUIRE(mock.dcache_calls == 0u);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(mock.open_calls == 0u);
    REQUIRE(mock.write_calls == 0u);
    REQUIRE(module_stop(0u, (void *)0) == KAI_MODULE_STOP_REFUSE);
}

static void test_module_uid_failure(void)
{
    reset_mock();
    mock.module_id = -1;

    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_HOST_FATAL_MODULE_UID);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_STAGE) == (uint32_t)KAI_HOST_FATAL_MODULE_UID);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_segment_and_alignment_failures(void)
{
    reset_mock();
    mock.record_address = 0x08000000u;
    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_HOST_FATAL_RECORD_SEGMENT);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_STAGE) == (uint32_t)KAI_HOST_FATAL_RECORD_SEGMENT);

    reset_mock();
    mock.buffer_address = 0x08000000u;
    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_HOST_FATAL_BUFFER_SEGMENT);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_STAGE) == (uint32_t)KAI_HOST_FATAL_BUFFER_SEGMENT);

    reset_mock();
    mock.buffer_address = 0x88200020u;
    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_HOST_FATAL_BUFFER_ALIGNMENT);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_FATAL_STAGE) ==
            (uint32_t)KAI_HOST_FATAL_BUFFER_ALIGNMENT);

    /* A kernel virtual address whose physical form is outside Main RAM must be
     * refused as well: 0x8A000000 masks to 0x0A000000, one byte past the top
     * of the accepted window. */
    reset_mock();
    mock.buffer_address = 0x8A000000u;
    REQUIRE(module_start(0u, (void *)0) == -(int)KAI_HOST_FATAL_BUFFER_SEGMENT);
    REQUIRE(mock.leaf_calls == 0u);
}

/*
 * A host0 I/O failure is not an unsafe machine state.  The latch was restored
 * and verified and KIRK was left idle, so unload must be permitted: a refusal
 * here would strand the module and force a device reset for no safety benefit.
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
    REQUIRE(record.structural_checksum ==
            checksum_of((const unsigned char *)&record, (uint32_t)KAI_REC_SIZE));
    REQUIRE(record.completed_rows == (uint32_t)KAI_ROW_COUNT);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_short_write_permits_unload(void)
{
    reset_mock();
    mock.write_result_override = 4;

    REQUIRE(module_start(0u, (void *)0) != 0);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(mock.close_calls == 1u);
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

/*
 * Hardware idles with 0xBDE0001C == KAI_STATUS_IDLE_MASK.  A row that ends
 * with only that bit set is a SAFE state: it must not set kirk_left_non_idle
 * and must not refuse unload.  Any bit outside the mask must do both.
 */
static void test_idle_mask_status_is_not_an_unsafe_state(void)
{
    reset_mock();
    mock.leaf_final_status = (uint32_t)KAI_STATUS_IDLE_MASK;

    REQUIRE(module_start(0u, (void *)0) == 0);
    REQUIRE(mock.leaf_calls == (uint32_t)KAI_ROW_COUNT);
    REQUIRE(written_u32((uint32_t)KAI_REC_KIRK_LEFT_NON_IDLE) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_PENDING_LEFT_SET) == 0u);
    REQUIRE(written_u32((uint32_t)KAI_REC_UNLOAD_PERMITTED) == 1u);
    REQUIRE(record.rows[0].final_status_1c == (uint32_t)KAI_STATUS_IDLE_MASK);
    REQUIRE((record.rows[0].stage_flags & (uint32_t)KAI_STAGE_SAFE_STATE_VERIFIED) != 0u);
    REQUIRE((record.rows[0].stage_flags & (uint32_t)KAI_STAGE_IDLE_VERIFIED) == 0u);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

/*
 * An unrestored bus-clock mask is recorded and is visible in the record, but
 * it is not an unsafe machine state: memlmd itself leaves KIRK's clock enabled
 * in StopSys (memlmd_02.c:946), so unload stays permitted.
 */
static void test_busclock_restore_failure_is_recorded_not_fatal(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_BUSCLOCK_NOT_RESTORED;
    mock.leaf_event_row = 2u;

    REQUIRE(module_start(0u, (void *)0) == 0);
    REQUIRE(mock.leaf_calls == (uint32_t)KAI_ROW_COUNT);
    REQUIRE(written_u32((uint32_t)KAI_REC_BUSCLOCK_RESTORE_FAILED) == 1u);
    REQUIRE(written_u32((uint32_t)KAI_REC_UNLOAD_PERMITTED) == 1u);
    REQUIRE(record.rows[2].busclock_restored_read !=
            record.rows[2].busclock_before);
    REQUIRE(record.rows[3].busclock_restored_read ==
            record.rows[3].busclock_before);
    REQUIRE(module_stop(0u, (void *)0) == 0);
}

static void test_busclock_constants_are_recorded(void)
{
    reset_mock();
    REQUIRE(module_start(0u, (void *)0) == 0);
    REQUIRE(written_u32((uint32_t)KAI_REC_SYSREG_BUSCLOCK_ADDR) == 0xBC100050u);
    REQUIRE(written_u32((uint32_t)KAI_REC_BUSCLOCK_KIRK_BIT) ==
            (uint32_t)KAI_BUSCLOCK_KIRK_BIT);
    REQUIRE((uint32_t)KAI_BUSCLOCK_KIRK_BIT == (1u << 7));
    REQUIRE(record.rows[0].busclock_before == mock.busclock_before);
    REQUIRE(written_u32((uint32_t)KAI_REC_BUSCLOCK_RESTORE_FAILED) == 0u);
}

static void test_guard_patterns_are_distinct(void)
{
    uint32_t seen[KAI_GUARD_KIND_COUNT * KAI_LINE_WORDS];
    uint32_t count = 0u;
    uint32_t kind;
    uint32_t index;
    uint32_t left;
    uint32_t right;

    for (kind = 0u; kind < (uint32_t)KAI_GUARD_KIND_COUNT; ++kind) {
        for (index = 0u; index < (uint32_t)KAI_LINE_WORDS; ++index) {
            seen[count++] = kai_guard_word(kind, index);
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
    test_row_plan_is_the_documented_one();
    test_source_block_is_the_kirk_command11_layout();
    test_checksum_covers_every_field();
    test_fatal_row_still_writes_record();
    test_restore_failure_paths();
    test_idle_mask_status_is_not_an_unsafe_state();
    test_kirk_left_non_idle_refuses_unload();
    test_pending_left_set_refuses_unload();
    test_guard_corruption_stops_the_run();
    test_missing_digest_is_recorded_but_not_fatal();
    test_unaligned_record_refuses_to_run();
    test_module_uid_failure();
    test_segment_and_alignment_failures();
    test_open_failure_permits_unload();
    test_short_write_permits_unload();
    test_close_failure_permits_unload();
    test_busclock_restore_failure_is_recorded_not_fatal();
    test_busclock_constants_are_recorded();
    test_guard_patterns_are_distinct();
    printf("kirk async irq lifecycle: all checks passed\n");
    return 0;
}
