/*
 * Host lifecycle test for the MTIC / Status.IE coupling probe module.
 *
 * main.c is compiled into this translation unit with
 * -DPSPRECOMP_MTIC_STATUS_IE_HOST_TEST=1 so that the real module_start /
 * module_stop bodies run against mocked SDK calls and a mocked leaf.  The
 * assertions below are about the exact bytes handed to sceIoWrite, the
 * ordering of the structural checksum against every other field, the row
 * inputs the module hands the leaf, and the failure paths that must refuse
 * host I/O or refuse unload.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PSPRECOMP_MTIC_STATUS_IE_HOST_TEST 1
#include "main.c"

#define REQUIRE(expr)                                                        \
    do {                                                                     \
        if (!(expr)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);  \
            exit(1);                                                         \
        }                                                                    \
    } while (0)

const unsigned char psprecomp_mtic_status_ie_leaf_start[4] = {0, 0, 0, 0};
const unsigned char psprecomp_mtic_status_ie_leaf_end[4] = {0, 0, 0, 0};

#define ENTRY_STATUS 0x00088601u
#define LATCH0_STATUS 0x00088600u

enum LeafMode {
    LEAF_CLEAN = 0,
    LEAF_FATAL_ROW = 1,
    LEAF_BAD_LATCH = 2,
    LEAF_BAD_STATUS = 3,
    LEAF_NO_EXIT_FLAG = 4,
    LEAF_PENDING_IP_GATE = 5
};

struct MockState {
    uint32_t record_address;
    uint32_t leaf_start;
    uint32_t leaf_end;
    int32_t module_id;
    int open_result;
    int write_result_override;
    int close_result;

    uint32_t leaf_mode;
    uint32_t leaf_event_row;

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
    unsigned char written[MSI_REC_SIZE];
    uint32_t seen_op_class[MSI_ROW_COUNT];
    uint32_t seen_sample_order[MSI_ROW_COUNT];
    uint32_t seen_row_kind[MSI_ROW_COUNT];
};

static struct MockState mock;

static void reset_mock(void)
{
    memset(&mock, 0, sizeof(mock));
    mock.record_address = 0x88100000u;
    mock.leaf_start = 0x88000100u;
    mock.leaf_end = 0x88001900u;
    mock.module_id = 0x04083F55;
    mock.open_result = 17;
    mock.write_result_override = 0;
    mock.close_result = 0;
    mock.leaf_mode = LEAF_CLEAN;
    mock.leaf_event_row = 0u;
    memset((void *)&record, 0, sizeof(record));
}

uint32_t psprecomp_mtic_status_ie_host_address_of(const volatile void *object)
{
    const unsigned char *pointer = (const unsigned char *)object;
    const unsigned char *record_base = (const unsigned char *)&record;

    if (pointer >= record_base && pointer < record_base + sizeof(record)) {
        return mock.record_address + (uint32_t)(pointer - record_base);
    }
    if (pointer == psprecomp_mtic_status_ie_leaf_start) {
        return mock.leaf_start;
    }
    if (pointer == psprecomp_mtic_status_ie_leaf_end) {
        return mock.leaf_end;
    }
    return 0u;
}

volatile void *psprecomp_mtic_status_ie_host_uncached_ptr(volatile void *object)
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
    mock.dcache_address = address;
    mock.dcache_size = size;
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

static void mock_sample(volatile MticStatusIeRow *row, uint32_t slot, uint32_t bit,
                        uint32_t status, uint32_t mfic, uint32_t count)
{
    row->samples[slot][0] = status;
    row->samples[slot][1] = mfic;
    row->samples[slot][2] = status;
    row->samples[slot][3] = mfic;
    row->samples[slot][4] = 0u;
    row->samples[slot][5] = count;
    row->samples[slot][6] = 0u;
    row->samples[slot][7] = 0u;
    row->sample_valid_mask |= bit;
}

/* A clean row under the "Status.IE is the latch" model. */
static void fill_clean_row(volatile MticStatusIeRow *row)
{
    uint32_t count = 0x00010000u;
    uint32_t stage;

    row->entry_latch = 1u;
    row->entry_status = ENTRY_STATUS;
    row->entry_cause = 0u;
    row->entry_config = 0x00000480u;
    row->latch0_status = 0u;
    row->op1_written = 0u;
    row->op2_written = 0u;
    row->op3_written = 0u;
    row->op4_written = 0u;
    row->restored_latch = 1u;
    row->restored_status = ENTRY_STATUS;
    row->restored_cause = 0u;
    row->observation_flags = (uint32_t)MSI_OBS_ENTRY_IE_SET;
    row->fatal_stage = (uint32_t)MSI_FATAL_NONE;
    row->sample_valid_mask = 0u;

    mock_sample(row, (uint32_t)MSI_SLOT_ENTRY, (uint32_t)MSI_SLOT_BIT_ENTRY,
                ENTRY_STATUS, 1u, count);
    if (row->op_class == (uint32_t)MSI_OP_CLASS_MTIC_ZERO_MTC0_SET_IE) {
        row->latch0_status = LATCH0_STATUS;
        row->op1_written = 0u;
        row->op2_written = LATCH0_STATUS | (uint32_t)MSI_STATUS_IE_BIT;
        row->op3_written = LATCH0_STATUS;
        row->op4_written = 1u;
        mock_sample(row, (uint32_t)MSI_SLOT_OP1_IMMEDIATE, (uint32_t)MSI_SLOT_BIT_OP1_IMMEDIATE,
                    LATCH0_STATUS, 0u, count + 0x40u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP1_SETTLED, (uint32_t)MSI_SLOT_BIT_OP1_SETTLED,
                    LATCH0_STATUS, 0u, count + 0x60u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP2_IMMEDIATE, (uint32_t)MSI_SLOT_BIT_OP2_IMMEDIATE,
                    ENTRY_STATUS, 1u, count + 0x80u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP2_SETTLED, (uint32_t)MSI_SLOT_BIT_OP2_SETTLED,
                    ENTRY_STATUS, 1u, count + 0xA0u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP3_IMMEDIATE, (uint32_t)MSI_SLOT_BIT_OP3_IMMEDIATE,
                    LATCH0_STATUS, 0u, count + 0xC0u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP3_SETTLED, (uint32_t)MSI_SLOT_BIT_OP3_SETTLED,
                    LATCH0_STATUS, 0u, count + 0xE0u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP4_IMMEDIATE, (uint32_t)MSI_SLOT_BIT_OP4_IMMEDIATE,
                    ENTRY_STATUS, 1u, count + 0x100u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP4_SETTLED, (uint32_t)MSI_SLOT_BIT_OP4_SETTLED,
                    ENTRY_STATUS, 1u, count + 0x120u);
        stage = (uint32_t)MSI_STAGE_REQUIRED_FOUR_OPS;
    } else {
        if (row->op_class == (uint32_t)MSI_OP_CLASS_MTC0_CLEAR_IE) {
            row->op1_written = ENTRY_STATUS & ~(uint32_t)MSI_STATUS_IE_BIT;
            row->op2_written = ENTRY_STATUS;
        } else {
            row->op1_written = 0u;
            row->op2_written = 1u;
        }
        mock_sample(row, (uint32_t)MSI_SLOT_OP1_IMMEDIATE, (uint32_t)MSI_SLOT_BIT_OP1_IMMEDIATE,
                    LATCH0_STATUS, 0u, count + 0x40u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP1_SETTLED, (uint32_t)MSI_SLOT_BIT_OP1_SETTLED,
                    LATCH0_STATUS, 0u, count + 0x60u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP2_IMMEDIATE, (uint32_t)MSI_SLOT_BIT_OP2_IMMEDIATE,
                    ENTRY_STATUS, 1u, count + 0x80u);
        mock_sample(row, (uint32_t)MSI_SLOT_OP2_SETTLED, (uint32_t)MSI_SLOT_BIT_OP2_SETTLED,
                    ENTRY_STATUS, 1u, count + 0xA0u);
        stage = (uint32_t)MSI_STAGE_REQUIRED_TWO_OPS;
    }
    row->stage_flags = stage;
}

void psprecomp_mtic_status_ie_leaf(volatile void *row_uncached)
{
    volatile MticStatusIeRow *row = (volatile MticStatusIeRow *)row_uncached;
    uint32_t index = row->row_index;

    mock.leaf_calls++;
    if (index < (uint32_t)MSI_ROW_COUNT) {
        mock.seen_op_class[index] = row->op_class;
        mock.seen_sample_order[index] = row->sample_order;
        mock.seen_row_kind[index] = row->row_kind;
    }
    fill_clean_row(row);

    if (index != mock.leaf_event_row) {
        return;
    }

    switch (mock.leaf_mode) {
    case LEAF_FATAL_ROW:
        row->fatal_stage = (uint32_t)MSI_FATAL_ENTRY_LATCH;
        break;
    case LEAF_BAD_LATCH:
        row->restored_latch = 0u;
        break;
    case LEAF_BAD_STATUS:
        row->restored_status = LATCH0_STATUS;
        break;
    case LEAF_NO_EXIT_FLAG:
        row->stage_flags &= ~(uint32_t)MSI_STAGE_RESTORED_SAMPLED;
        break;
    case LEAF_PENDING_IP_GATE:
        row->fatal_stage = (uint32_t)MSI_FATAL_PENDING_IP_AT_SET;
        row->observation_flags |= (uint32_t)MSI_OBS_PENDING_IP_AT_SET;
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
        unsigned char byte = (index >= (uint32_t)MSI_REC_STRUCTURAL_CHECKSUM &&
                              index < (uint32_t)MSI_REC_STRUCTURAL_CHECKSUM + 4u)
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

static uint32_t written_row_u32(uint32_t row, uint32_t field)
{
    return written_u32((uint32_t)MSI_REC_ROWS + row * (uint32_t)MSI_ROW_SIZE + field);
}

static void test_success_path(void)
{
    int start_result;
    uint32_t index;

    reset_mock();
    start_result = module_start(0u, NULL);
    REQUIRE(start_result == 0);
    REQUIRE(mock.leaf_calls == (uint32_t)MSI_ROW_COUNT);
    REQUIRE(mock.dcache_calls == 1u);
    REQUIRE(mock.dcache_address == (const void *)&record);
    REQUIRE(mock.dcache_size == sizeof(record));
    REQUIRE(mock.open_calls == 1u);
    REQUIRE(strcmp(mock.open_path, MSI_OUTPUT_PATH) == 0);
    REQUIRE(mock.open_flags == (PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL));
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(mock.write_descriptor == mock.open_result);
    REQUIRE(mock.write_size == (unsigned int)MSI_REC_SIZE);
    REQUIRE(mock.close_calls == 1u);
    REQUIRE(module_stop(0u, NULL) == 0);

    REQUIRE(memcmp(mock.written, "PSPMSI01", 8) == 0);
    REQUIRE(written_u32((uint32_t)MSI_REC_SCHEMA_VERSION) == (uint32_t)MSI_SCHEMA_VERSION);
    REQUIRE(written_u32((uint32_t)MSI_REC_PAYLOAD_VERSION) ==
            PSPRECOMP_MTIC_STATUS_IE_PAYLOAD_VERSION_NUMBER);
    REQUIRE(written_u32((uint32_t)MSI_REC_MODULE_UID) == (uint32_t)mock.module_id);
    REQUIRE(written_u32((uint32_t)MSI_REC_RECORD_ADDRESS) == mock.record_address);
    REQUIRE(written_u32((uint32_t)MSI_REC_LEAF_START) == mock.leaf_start);
    REQUIRE(written_u32((uint32_t)MSI_REC_LEAF_END) == mock.leaf_end);
    REQUIRE(written_u32((uint32_t)MSI_REC_ROW_COUNT) == (uint32_t)MSI_ROW_COUNT);
    REQUIRE(written_u32((uint32_t)MSI_REC_ROW_SIZE) == (uint32_t)MSI_ROW_SIZE);
    REQUIRE(written_u32((uint32_t)MSI_REC_REPEAT_COUNT) == (uint32_t)MSI_REPEAT_COUNT);
    REQUIRE(written_u32((uint32_t)MSI_REC_COMPLETED_ROWS) == (uint32_t)MSI_ROW_COUNT);
    REQUIRE(written_u32((uint32_t)MSI_REC_FATAL_STAGE) == 0u);
    REQUIRE(written_u32((uint32_t)MSI_REC_RESTORE_FAILED) == 0u);
    REQUIRE(written_u32((uint32_t)MSI_REC_HOST_IO_SKIPPED) == 0u);
    REQUIRE(written_u32((uint32_t)MSI_REC_OUTPUT_OPEN_ATTEMPTED) == 1u);
    REQUIRE(written_u32((uint32_t)MSI_REC_OUTPUT_OPEN_RESULT) == (uint32_t)mock.open_result);
    REQUIRE(written_u32((uint32_t)MSI_REC_UNLOAD_PERMITTED) == 1u);
    REQUIRE(written_u32((uint32_t)MSI_REC_EXPECTED_ENTRY_LATCH) == (uint32_t)MSI_EXPECTED_ENTRY_LATCH);
    REQUIRE(written_u32((uint32_t)MSI_REC_SETTLE_NOPS) == (uint32_t)MSI_SETTLE_NOPS);
    REQUIRE(written_u32((uint32_t)MSI_REC_RECORD_SIZE) == (uint32_t)MSI_REC_SIZE);
    REQUIRE(written_u32((uint32_t)MSI_REC_END_MAGIC) == (uint32_t)MSI_RECORD_END_MAGIC);
    REQUIRE(written_u32((uint32_t)MSI_REC_STRUCTURAL_CHECKSUM) ==
            checksum_of(mock.written, (uint32_t)MSI_REC_SIZE));
    for (index = 0u; index < (uint32_t)MSI_REC_RESERVED_WORDS; ++index) {
        REQUIRE(written_u32((uint32_t)MSI_REC_RESERVED + 4u * index) == 0u);
    }
    REQUIRE(memcmp(mock.written + MSI_REC_SOURCE_BUNDLE_SHA256,
                   PSPRECOMP_MTIC_STATUS_IE_SOURCE_BUNDLE_SHA256, 64) == 0);
    REQUIRE(memcmp(mock.written + MSI_REC_SEQUENCE_WORDS_SHA256,
                   PSPRECOMP_MTIC_STATUS_IE_SEQUENCE_WORDS_SHA256, 64) == 0);
    REQUIRE(memcmp(mock.written + MSI_REC_TRACE_PROFILE_SHA256,
                   PSPRECOMP_MTIC_STATUS_IE_TRACE_PROFILE_SHA256, 64) == 0);

    for (index = 0u; index < (uint32_t)MSI_ROW_COUNT; ++index) {
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_ROW_INDEX) == index);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_HOST_LEAF_CALLED) == 1u);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_HOST_RESTORE_OK) == 1u);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_HOST_RESERVED0) == 0u);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_HOST_RESERVED1) == 0u);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_INPUT_RESERVED) == 0u);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_ENTRY_STATUS) == ENTRY_STATUS);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_RESTORED_STATUS) == ENTRY_STATUS);
    }
}

static void test_row_plan_is_the_documented_one(void)
{
    uint32_t index;

    reset_mock();
    REQUIRE(module_start(0u, NULL) == 0);
    for (index = 0u; index < (uint32_t)MSI_ROW_COUNT; ++index) {
        uint32_t kind = index % (uint32_t)MSI_ROW_KIND_COUNT;

        REQUIRE(mock.seen_row_kind[index] == kind);
        REQUIRE(mock.seen_op_class[index] == kind / 2u);
        REQUIRE(mock.seen_sample_order[index] == kind % 2u);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_ROW_KIND) == kind);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_REPETITION) ==
                index / (uint32_t)MSI_ROW_KIND_COUNT);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_OP_CLASS) == kind / 2u);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_SAMPLE_ORDER) == kind % 2u);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_EXPECTED_ENTRY_LATCH) ==
                (uint32_t)MSI_EXPECTED_ENTRY_LATCH);
        REQUIRE(written_row_u32(index, (uint32_t)MSI_ROW_SETTLE_NOPS) == (uint32_t)MSI_SETTLE_NOPS);
    }
    /* Kinds 0/1 are the mtic pair, 2/3 the mtc0 clear pair, 4/5 the set path. */
    REQUIRE(mock.seen_op_class[0] == (uint32_t)MSI_OP_CLASS_MTIC_SUSPEND_RESTORE);
    REQUIRE(mock.seen_op_class[3] == (uint32_t)MSI_OP_CLASS_MTC0_CLEAR_IE);
    REQUIRE(mock.seen_op_class[5] == (uint32_t)MSI_OP_CLASS_MTIC_ZERO_MTC0_SET_IE);
    REQUIRE(mock.seen_sample_order[4] == (uint32_t)MSI_ORDER_STATUS_FIRST);
    REQUIRE(mock.seen_sample_order[5] == (uint32_t)MSI_ORDER_MFIC_FIRST);
}

static void test_checksum_covers_every_field(void)
{
    unsigned char baseline[MSI_REC_SIZE];
    uint32_t offset;

    reset_mock();
    REQUIRE(module_start(0u, NULL) == 0);
    memcpy(baseline, mock.written, sizeof(baseline));

    for (offset = 0u; offset < (uint32_t)MSI_REC_SIZE; ++offset) {
        unsigned char copy[MSI_REC_SIZE];

        if (offset >= (uint32_t)MSI_REC_STRUCTURAL_CHECKSUM &&
            offset < (uint32_t)MSI_REC_STRUCTURAL_CHECKSUM + 4u) {
            continue;
        }
        memcpy(copy, baseline, sizeof(copy));
        copy[offset] ^= 0x5Au;
        REQUIRE(checksum_of(copy, (uint32_t)MSI_REC_SIZE) !=
                checksum_of(baseline, (uint32_t)MSI_REC_SIZE));
    }
}

static void test_fatal_row_still_writes_record(void)
{
    int start_result;

    reset_mock();
    mock.leaf_mode = LEAF_FATAL_ROW;
    mock.leaf_event_row = 3u;
    start_result = module_start(0u, NULL);
    REQUIRE(start_result == -(int)MSI_FATAL_ENTRY_LATCH);
    REQUIRE(mock.leaf_calls == 4u);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)MSI_REC_FATAL_STAGE) == (uint32_t)MSI_FATAL_ENTRY_LATCH);
    REQUIRE(written_u32((uint32_t)MSI_REC_FATAL_ROW) == 3u);
    REQUIRE(written_u32((uint32_t)MSI_REC_COMPLETED_ROWS) == 4u);
    REQUIRE(written_u32((uint32_t)MSI_REC_RESTORE_FAILED) == 0u);
    REQUIRE(written_u32((uint32_t)MSI_REC_UNLOAD_PERMITTED) == 1u);
    REQUIRE(written_u32((uint32_t)MSI_REC_STRUCTURAL_CHECKSUM) ==
            checksum_of(mock.written, (uint32_t)MSI_REC_SIZE));
    /* The rows after the fatal one were never initialized: all zero. */
    REQUIRE(written_row_u32(4u, (uint32_t)MSI_ROW_HOST_LEAF_CALLED) == 0u);
    REQUIRE(written_row_u32(4u, (uint32_t)MSI_ROW_STAGE_FLAGS) == 0u);
    /* A leaf fatal with a verified restore is safe to unload. */
    REQUIRE(module_stop(0u, NULL) == 0);
}

static void test_pending_ip_gate_is_a_row_fatal_not_a_hazard(void)
{
    reset_mock();
    mock.leaf_mode = LEAF_PENDING_IP_GATE;
    mock.leaf_event_row = 4u;
    REQUIRE(module_start(0u, NULL) == -(int)MSI_FATAL_PENDING_IP_AT_SET);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)MSI_REC_FATAL_STAGE) == (uint32_t)MSI_FATAL_PENDING_IP_AT_SET);
    REQUIRE(written_u32((uint32_t)MSI_REC_FATAL_ROW) == 4u);
    REQUIRE((written_row_u32(4u, (uint32_t)MSI_ROW_OBSERVATION_FLAGS) &
             (uint32_t)MSI_OBS_PENDING_IP_AT_SET) != 0u);
    REQUIRE(module_stop(0u, NULL) == 0);
}

static void expect_restore_failure(uint32_t mode, uint32_t row)
{
    int start_result;

    reset_mock();
    mock.leaf_mode = mode;
    mock.leaf_event_row = row;
    start_result = module_start(0u, NULL);
    REQUIRE(start_result == -(int)MSI_HOST_FATAL_RESTORE);
    REQUIRE(mock.leaf_calls == row + 1u);
    REQUIRE(mock.open_calls == 0u);
    REQUIRE(mock.write_calls == 0u);
    REQUIRE(module_stop(0u, NULL) == MSI_MODULE_STOP_REFUSE);
    REQUIRE(record.restore_failed == 1u);
    REQUIRE(record.host_io_skipped == 1u);
    REQUIRE(record.fatal_stage == (uint32_t)MSI_HOST_FATAL_RESTORE);
    REQUIRE(record.fatal_row == row);
    REQUIRE(record.completed_rows == row);
    REQUIRE(record.unload_permitted == 0u);
    REQUIRE(record.rows[row].host_restore_ok == 0u);
    REQUIRE(record.structural_checksum ==
            checksum_of((const unsigned char *)&record, (uint32_t)MSI_REC_SIZE));
}

static void test_restore_failure_paths(void)
{
    expect_restore_failure(LEAF_BAD_LATCH, 2u);
    expect_restore_failure(LEAF_BAD_STATUS, 5u);
    expect_restore_failure(LEAF_NO_EXIT_FLAG, 11u);
}

static void test_unaligned_record_refuses_to_run(void)
{
    reset_mock();
    mock.record_address = 0x88100010u;
    REQUIRE(module_start(0u, NULL) == -(int)MSI_HOST_FATAL_RECORD_ALIGNMENT);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(mock.dcache_calls == 0u);
    REQUIRE(mock.open_calls == 0u);
    REQUIRE(module_stop(0u, NULL) == MSI_MODULE_STOP_REFUSE);
}

static void test_module_uid_failure(void)
{
    reset_mock();
    mock.module_id = -1;
    REQUIRE(module_start(0u, NULL) == -(int)MSI_HOST_FATAL_MODULE_UID);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)MSI_REC_FATAL_STAGE) == (uint32_t)MSI_HOST_FATAL_MODULE_UID);
    REQUIRE(written_u32((uint32_t)MSI_REC_FATAL_ROW) == (uint32_t)MSI_ROW_COUNT);
    REQUIRE(module_stop(0u, NULL) == 0);
}

static void test_segment_failure(void)
{
    reset_mock();
    mock.record_address = 0x08900000u;
    REQUIRE(module_start(0u, NULL) == -(int)MSI_HOST_FATAL_RECORD_SEGMENT);
    REQUIRE(mock.leaf_calls == 0u);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(written_u32((uint32_t)MSI_REC_FATAL_STAGE) == (uint32_t)MSI_HOST_FATAL_RECORD_SEGMENT);
    REQUIRE(module_stop(0u, NULL) == 0);
}

static void test_open_failure_permits_unload(void)
{
    reset_mock();
    mock.open_result = (int)0x80010002u;
    REQUIRE(module_start(0u, NULL) == mock.open_result);
    REQUIRE(mock.leaf_calls == (uint32_t)MSI_ROW_COUNT);
    REQUIRE(mock.write_calls == 0u);
    REQUIRE(mock.close_calls == 0u);
    REQUIRE(module_stop(0u, NULL) == 0);
    REQUIRE(record.output_open_attempted == 1u);
    REQUIRE(record.output_open_result == mock.open_result);
    REQUIRE(record.unload_permitted == 1u);
    REQUIRE(lifetime_output_failed == 1u);
}

static void test_short_write_permits_unload(void)
{
    reset_mock();
    mock.write_result_override = 100;
    REQUIRE(module_start(0u, NULL) == -1);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(mock.close_calls == 1u);
    REQUIRE(module_stop(0u, NULL) == 0);
    REQUIRE(lifetime_output_failed == 1u);
}

static void test_close_failure_permits_unload(void)
{
    reset_mock();
    mock.close_result = -5;
    REQUIRE(module_start(0u, NULL) == -5);
    REQUIRE(mock.write_calls == 1u);
    REQUIRE(module_stop(0u, NULL) == 0);
    REQUIRE(lifetime_output_failed == 1u);
}

static void test_record_size_is_cache_line_multiple(void)
{
    REQUIRE(sizeof(record) == (size_t)MSI_REC_SIZE);
    REQUIRE((sizeof(record) % (size_t)MSI_LINE_BYTES) == 0u);
}

int main(void)
{
    test_record_size_is_cache_line_multiple();
    test_success_path();
    test_row_plan_is_the_documented_one();
    test_checksum_covers_every_field();
    test_fatal_row_still_writes_record();
    test_pending_ip_gate_is_a_row_fatal_not_a_hazard();
    test_restore_failure_paths();
    test_unaligned_record_refuses_to_run();
    test_module_uid_failure();
    test_segment_failure();
    test_open_failure_permits_unload();
    test_short_write_permits_unload();
    test_close_failure_permits_unload();
    printf("mtic status ie lifecycle: all host tests passed\n");
    return 0;
}
