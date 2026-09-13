/*
 * KIRK asynchronous-IRQ probe: kernel module wrapper around the measured leaf.
 *
 * The module owns one 448-byte, 64-byte-aligned Main RAM buffer holding, in
 * order, a guard line, the 128-byte KIRK command-11 source block, a guard
 * line, a guard line, the 64-byte destination line, and a guard line.  It
 * issues KIRK command 0x0B (SHA-1) twelve times - six row kinds, two
 * repetitions - and publishes one lossless row per issue.
 *
 * Coherency.  KIRK is a bus master: it reads the source block and writes the
 * destination line in physical memory without consulting the D-cache, and
 * neither memlmd path invalidates afterwards.  The module therefore issues one
 * targeted sceKernelDcacheWritebackInvalidateRange over the whole owned buffer
 * (owned Main RAM, 64-byte aligned, a whole number of cache lines, never a
 * global flush) and from then on touches the buffer exclusively through its K1
 * alias.  The record is handled the same way, because the leaf publishes every
 * row word through K1.
 *
 * Addressing.  memlmd masks both addresses with 0x1FFFFFFF before writing them
 * to KIRK (memlmd_02.c:1023-1024 and :1084-1085; memlmd.c loc_000018BC), so
 * KIRK is programmed with physical addresses.  This module does the same and
 * records both the virtual and the physical form.
 */

#include <stdint.h>
#include <stddef.h>

#ifdef PSPRECOMP_KIRK_ASYNC_IRQ_HOST_TEST
typedef unsigned int SceSize;
#define PSP_MODULE_KERNEL 0x1000
#define PSP_MODULE_SINGLE_LOAD 0x0002
#define PSP_MODULE_SINGLE_START 0x0004
#define PSP_O_WRONLY 0x0001
#define PSP_O_CREAT 0x0200
#define PSP_O_EXCL 0x0800
#define PSP_MODULE_INFO(name, attributes, major, minor)
#else
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#endif

#include "build_id.h"
#include "kirk_async_irq_layout.h"

#ifdef PSPRECOMP_KIRK_ASYNC_IRQ_HOST_TEST
/* The host build has no MIPS segment map.  The reported address of an object
 * is supplied by the test so that the alignment and segment guards stay
 * reachable, while the pointer used for real accesses stays the host one. */
extern uint32_t psprecomp_kirk_async_irq_host_address_of(const volatile void *object);
extern volatile void *psprecomp_kirk_async_irq_host_uncached_ptr(volatile void *object);
#define KAI_ADDRESS_OF(object) psprecomp_kirk_async_irq_host_address_of(object)
#define KAI_UNCACHED_PTR(object) psprecomp_kirk_async_irq_host_uncached_ptr((volatile void *)(object))
#else
#define KAI_ADDRESS_OF(object) ((uint32_t)(uintptr_t)(object))
#define KAI_UNCACHED_PTR(object) \
    ((volatile void *)(((uintptr_t)(object)) | (uintptr_t)KAI_UNCACHED_BIT))
#endif

extern int sceIoOpen(const char *file, int flags, int mode);
extern int sceIoWrite(int descriptor, const void *data, unsigned int size);
extern int sceIoClose(int descriptor);
extern int sceKernelGetModuleIdByAddress(const void *address);
extern void sceKernelDcacheWritebackInvalidateRange(const void *address, unsigned int size);

extern void psprecomp_kirk_async_irq_leaf(volatile void *row_uncached);
extern const unsigned char psprecomp_kirk_async_irq_leaf_start[];
extern const unsigned char psprecomp_kirk_async_irq_leaf_end[];

PSP_MODULE_INFO("pspkirkasyncirq",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START, 3, 0);

#define KAI_OUTPUT_PATH "host0:/psprecomp_kirk_async_irq_v3.bin"
#define KAI_MODULE_STOP_REFUSE ((int)-1)
#define KAI_RESULT_UNATTEMPTED ((int32_t)0x80000000)

typedef struct KirkAsyncIrqRow {
    uint32_t row_index;
    uint32_t row_kind;
    uint32_t repetition;
    uint32_t command;
    uint32_t source_phys;
    uint32_t dest_phys;
    uint32_t arm_enable;
    uint32_t arm_value;
    uint32_t end_async_enable;
    uint32_t end_async_value;
    uint32_t ack_fixed_enable;
    uint32_t ack_fixed_value;
    uint32_t ack_status_enable;
    uint32_t poll_loop_budget;
    uint32_t poll_count_budget;
    uint32_t expected_config;

    uint32_t entry_latch;
    uint32_t disabled_latch;
    uint32_t restored_latch;
    uint32_t config;
    uint32_t busclock_before;
    uint32_t busclock_enabled_read;
    uint32_t busclock_restored_read;
    uint32_t precheck_status_1c;
    uint32_t precheck_intc_raw;
    uint32_t precheck_intc_masked;
    uint32_t count_before_start;
    uint32_t count_after_start;
    uint32_t count_at_poll_exit;
    uint32_t count_delta;
    uint32_t poll_iterations;
    uint32_t poll_exit_reason;
    uint32_t status_at_poll_exit;
    uint32_t result_at_poll_exit;
    uint32_t ack_fixed_written;
    uint32_t ack_status_written;
    uint32_t ack_status_value;
    uint32_t end_async_written;
    uint32_t recovery_ack_used;
    uint32_t recovery_ack_value;
    uint32_t final_status_1c;
    uint32_t final_intc_raw;
    uint32_t final_intc_masked;
    uint32_t stage_flags;
    uint32_t observation_flags;
    uint32_t fatal_stage;
    uint32_t sample_valid_mask;

    uint32_t host_leaf_called;
    uint32_t host_restore_ok;
    uint32_t host_guard_ok;
    uint32_t host_digest_ok;
    uint32_t host_reserved0;
    uint32_t host_reserved1;

    uint32_t samples[KAI_SAMPLE_SLOTS][KAI_SAMPLE_WORDS];
    uint32_t dest_line[KAI_LINE_WORDS];
    uint32_t guard_src_pre[KAI_LINE_WORDS];
    uint32_t guard_src_post[KAI_LINE_WORDS];
    uint32_t guard_dst_pre[KAI_LINE_WORDS];
    uint32_t guard_dst_post[KAI_LINE_WORDS];
} KirkAsyncIrqRow;

typedef struct KirkAsyncIrqRecord {
    unsigned char magic[KAI_REC_MAGIC_BYTES];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[KAI_REC_DIGEST_BYTES];
    unsigned char sequence_words_sha256[KAI_REC_DIGEST_BYTES];
    unsigned char trace_profile_sha256[KAI_REC_DIGEST_BYTES];

    int32_t module_uid;
    uint32_t record_address;
    uint32_t buffer_base;
    uint32_t buffer_size;
    uint32_t src_data_base;
    uint32_t src_data_phys;
    uint32_t dst_data_base;
    uint32_t dst_data_phys;
    uint32_t src_guard_pre_base;
    uint32_t src_guard_post_base;
    uint32_t dst_guard_pre_base;
    uint32_t dst_guard_post_base;
    uint32_t input_bytes;
    uint32_t input_total_bytes;
    uint32_t kirk_command;
    uint32_t kirk_base;
    uint32_t intc_base;
    uint32_t kirk_irq_bit;
    uint32_t sysreg_busclock_addr;
    uint32_t busclock_kirk_bit;
    uint32_t expected_config;
    unsigned char expected_sha1[KAI_REC_EXPECTED_SHA1_BYTES];
    uint32_t leaf_start;
    uint32_t leaf_end;
    uint32_t row_count;
    uint32_t row_size;
    uint32_t repeat_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t fatal_row;
    uint32_t restore_failed;
    uint32_t kirk_left_non_idle;
    uint32_t pending_left_set;
    uint32_t guard_failed;
    uint32_t busclock_restore_failed;
    uint32_t host_io_skipped;
    uint32_t output_open_attempted;
    int32_t output_open_result;
    uint32_t unload_permitted;
    uint32_t reserved[KAI_REC_RESERVED_WORDS];

    KirkAsyncIrqRow rows[KAI_ROW_COUNT];

    uint32_t structural_checksum;
    uint32_t record_size;
    uint32_t end_magic;
} KirkAsyncIrqRecord;

/* Every offset the assembly leaf uses is asserted against the shared header. */
#define KAI_ASSERT_ROW(field, macro) \
    _Static_assert(offsetof(KirkAsyncIrqRow, field) == (macro), \
                   "row offset " #field " disagrees with " #macro)
#define KAI_ASSERT_REC(field, macro) \
    _Static_assert(offsetof(KirkAsyncIrqRecord, field) == (macro), \
                   "record offset " #field " disagrees with " #macro)

KAI_ASSERT_ROW(row_index, KAI_ROW_ROW_INDEX);
KAI_ASSERT_ROW(row_kind, KAI_ROW_ROW_KIND);
KAI_ASSERT_ROW(repetition, KAI_ROW_REPETITION);
KAI_ASSERT_ROW(command, KAI_ROW_COMMAND);
KAI_ASSERT_ROW(source_phys, KAI_ROW_SOURCE_PHYS);
KAI_ASSERT_ROW(dest_phys, KAI_ROW_DEST_PHYS);
KAI_ASSERT_ROW(arm_enable, KAI_ROW_ARM_ENABLE);
KAI_ASSERT_ROW(arm_value, KAI_ROW_ARM_VALUE);
KAI_ASSERT_ROW(end_async_enable, KAI_ROW_END_ASYNC_ENABLE);
KAI_ASSERT_ROW(end_async_value, KAI_ROW_END_ASYNC_VALUE);
KAI_ASSERT_ROW(ack_fixed_enable, KAI_ROW_ACK_FIXED_ENABLE);
KAI_ASSERT_ROW(ack_fixed_value, KAI_ROW_ACK_FIXED_VALUE);
KAI_ASSERT_ROW(ack_status_enable, KAI_ROW_ACK_STATUS_ENABLE);
KAI_ASSERT_ROW(poll_loop_budget, KAI_ROW_POLL_LOOP_BUDGET);
KAI_ASSERT_ROW(poll_count_budget, KAI_ROW_POLL_COUNT_BUDGET);
KAI_ASSERT_ROW(expected_config, KAI_ROW_EXPECTED_CONFIG);
KAI_ASSERT_ROW(entry_latch, KAI_ROW_ENTRY_LATCH);
KAI_ASSERT_ROW(disabled_latch, KAI_ROW_DISABLED_LATCH);
KAI_ASSERT_ROW(restored_latch, KAI_ROW_RESTORED_LATCH);
KAI_ASSERT_ROW(config, KAI_ROW_CONFIG);
KAI_ASSERT_ROW(busclock_before, KAI_ROW_BUSCLOCK_BEFORE);
KAI_ASSERT_ROW(busclock_enabled_read, KAI_ROW_BUSCLOCK_ENABLED_READ);
KAI_ASSERT_ROW(busclock_restored_read, KAI_ROW_BUSCLOCK_RESTORED_READ);
KAI_ASSERT_ROW(precheck_status_1c, KAI_ROW_PRECHECK_STATUS_1C);
KAI_ASSERT_ROW(precheck_intc_raw, KAI_ROW_PRECHECK_INTC_RAW);
KAI_ASSERT_ROW(precheck_intc_masked, KAI_ROW_PRECHECK_INTC_MASKED);
KAI_ASSERT_ROW(count_before_start, KAI_ROW_COUNT_BEFORE_START);
KAI_ASSERT_ROW(count_after_start, KAI_ROW_COUNT_AFTER_START);
KAI_ASSERT_ROW(count_at_poll_exit, KAI_ROW_COUNT_AT_POLL_EXIT);
KAI_ASSERT_ROW(count_delta, KAI_ROW_COUNT_DELTA);
KAI_ASSERT_ROW(poll_iterations, KAI_ROW_POLL_ITERATIONS);
KAI_ASSERT_ROW(poll_exit_reason, KAI_ROW_POLL_EXIT_REASON);
KAI_ASSERT_ROW(status_at_poll_exit, KAI_ROW_STATUS_AT_POLL_EXIT);
KAI_ASSERT_ROW(result_at_poll_exit, KAI_ROW_RESULT_AT_POLL_EXIT);
KAI_ASSERT_ROW(ack_fixed_written, KAI_ROW_ACK_FIXED_WRITTEN);
KAI_ASSERT_ROW(ack_status_written, KAI_ROW_ACK_STATUS_WRITTEN);
KAI_ASSERT_ROW(ack_status_value, KAI_ROW_ACK_STATUS_VALUE);
KAI_ASSERT_ROW(end_async_written, KAI_ROW_END_ASYNC_WRITTEN);
KAI_ASSERT_ROW(recovery_ack_used, KAI_ROW_RECOVERY_ACK_USED);
KAI_ASSERT_ROW(recovery_ack_value, KAI_ROW_RECOVERY_ACK_VALUE);
KAI_ASSERT_ROW(final_status_1c, KAI_ROW_FINAL_STATUS_1C);
KAI_ASSERT_ROW(final_intc_raw, KAI_ROW_FINAL_INTC_RAW);
KAI_ASSERT_ROW(final_intc_masked, KAI_ROW_FINAL_INTC_MASKED);
KAI_ASSERT_ROW(stage_flags, KAI_ROW_STAGE_FLAGS);
KAI_ASSERT_ROW(observation_flags, KAI_ROW_OBSERVATION_FLAGS);
KAI_ASSERT_ROW(fatal_stage, KAI_ROW_FATAL_STAGE);
KAI_ASSERT_ROW(sample_valid_mask, KAI_ROW_SAMPLE_VALID_MASK);
KAI_ASSERT_ROW(host_leaf_called, KAI_ROW_HOST_LEAF_CALLED);
KAI_ASSERT_ROW(host_restore_ok, KAI_ROW_HOST_RESTORE_OK);
KAI_ASSERT_ROW(host_guard_ok, KAI_ROW_HOST_GUARD_OK);
KAI_ASSERT_ROW(host_digest_ok, KAI_ROW_HOST_DIGEST_OK);
KAI_ASSERT_ROW(host_reserved0, KAI_ROW_HOST_RESERVED0);
KAI_ASSERT_ROW(host_reserved1, KAI_ROW_HOST_RESERVED1);
KAI_ASSERT_ROW(samples, KAI_ROW_SAMPLES);
KAI_ASSERT_ROW(dest_line, KAI_ROW_DEST_LINE);
KAI_ASSERT_ROW(guard_src_pre, KAI_ROW_GUARD_SRC_PRE);
KAI_ASSERT_ROW(guard_src_post, KAI_ROW_GUARD_SRC_POST);
KAI_ASSERT_ROW(guard_dst_pre, KAI_ROW_GUARD_DST_PRE);
KAI_ASSERT_ROW(guard_dst_post, KAI_ROW_GUARD_DST_POST);
_Static_assert(sizeof(KirkAsyncIrqRow) == KAI_ROW_SIZE, "row size disagrees with KAI_ROW_SIZE");

KAI_ASSERT_REC(magic, KAI_REC_MAGIC);
KAI_ASSERT_REC(schema_version, KAI_REC_SCHEMA_VERSION);
KAI_ASSERT_REC(payload_version, KAI_REC_PAYLOAD_VERSION);
KAI_ASSERT_REC(source_bundle_sha256, KAI_REC_SOURCE_BUNDLE_SHA256);
KAI_ASSERT_REC(sequence_words_sha256, KAI_REC_SEQUENCE_WORDS_SHA256);
KAI_ASSERT_REC(trace_profile_sha256, KAI_REC_TRACE_PROFILE_SHA256);
KAI_ASSERT_REC(module_uid, KAI_REC_MODULE_UID);
KAI_ASSERT_REC(record_address, KAI_REC_RECORD_ADDRESS);
KAI_ASSERT_REC(buffer_base, KAI_REC_BUFFER_BASE);
KAI_ASSERT_REC(buffer_size, KAI_REC_BUFFER_SIZE);
KAI_ASSERT_REC(src_data_base, KAI_REC_SRC_DATA_BASE);
KAI_ASSERT_REC(src_data_phys, KAI_REC_SRC_DATA_PHYS);
KAI_ASSERT_REC(dst_data_base, KAI_REC_DST_DATA_BASE);
KAI_ASSERT_REC(dst_data_phys, KAI_REC_DST_DATA_PHYS);
KAI_ASSERT_REC(src_guard_pre_base, KAI_REC_SRC_GUARD_PRE_BASE);
KAI_ASSERT_REC(src_guard_post_base, KAI_REC_SRC_GUARD_POST_BASE);
KAI_ASSERT_REC(dst_guard_pre_base, KAI_REC_DST_GUARD_PRE_BASE);
KAI_ASSERT_REC(dst_guard_post_base, KAI_REC_DST_GUARD_POST_BASE);
KAI_ASSERT_REC(input_bytes, KAI_REC_INPUT_BYTES);
KAI_ASSERT_REC(input_total_bytes, KAI_REC_INPUT_TOTAL_BYTES);
KAI_ASSERT_REC(kirk_command, KAI_REC_KIRK_COMMAND);
KAI_ASSERT_REC(kirk_base, KAI_REC_KIRK_BASE);
KAI_ASSERT_REC(intc_base, KAI_REC_INTC_BASE);
KAI_ASSERT_REC(kirk_irq_bit, KAI_REC_KIRK_IRQ_BIT);
KAI_ASSERT_REC(sysreg_busclock_addr, KAI_REC_SYSREG_BUSCLOCK_ADDR);
KAI_ASSERT_REC(busclock_kirk_bit, KAI_REC_BUSCLOCK_KIRK_BIT);
KAI_ASSERT_REC(expected_config, KAI_REC_EXPECTED_CONFIG);
KAI_ASSERT_REC(expected_sha1, KAI_REC_EXPECTED_SHA1);
KAI_ASSERT_REC(leaf_start, KAI_REC_LEAF_START);
KAI_ASSERT_REC(leaf_end, KAI_REC_LEAF_END);
KAI_ASSERT_REC(row_count, KAI_REC_ROW_COUNT);
KAI_ASSERT_REC(row_size, KAI_REC_ROW_SIZE);
KAI_ASSERT_REC(repeat_count, KAI_REC_REPEAT_COUNT);
KAI_ASSERT_REC(completed_rows, KAI_REC_COMPLETED_ROWS);
KAI_ASSERT_REC(fatal_stage, KAI_REC_FATAL_STAGE);
KAI_ASSERT_REC(fatal_row, KAI_REC_FATAL_ROW);
KAI_ASSERT_REC(restore_failed, KAI_REC_RESTORE_FAILED);
KAI_ASSERT_REC(kirk_left_non_idle, KAI_REC_KIRK_LEFT_NON_IDLE);
KAI_ASSERT_REC(pending_left_set, KAI_REC_PENDING_LEFT_SET);
KAI_ASSERT_REC(guard_failed, KAI_REC_GUARD_FAILED);
KAI_ASSERT_REC(busclock_restore_failed, KAI_REC_BUSCLOCK_RESTORE_FAILED);
KAI_ASSERT_REC(host_io_skipped, KAI_REC_HOST_IO_SKIPPED);
KAI_ASSERT_REC(output_open_attempted, KAI_REC_OUTPUT_OPEN_ATTEMPTED);
KAI_ASSERT_REC(output_open_result, KAI_REC_OUTPUT_OPEN_RESULT);
KAI_ASSERT_REC(unload_permitted, KAI_REC_UNLOAD_PERMITTED);
KAI_ASSERT_REC(reserved, KAI_REC_RESERVED);
KAI_ASSERT_REC(rows, KAI_REC_ROWS);
KAI_ASSERT_REC(structural_checksum, KAI_REC_STRUCTURAL_CHECKSUM);
KAI_ASSERT_REC(record_size, KAI_REC_RECORD_SIZE);
KAI_ASSERT_REC(end_magic, KAI_REC_END_MAGIC);
_Static_assert(sizeof(KirkAsyncIrqRecord) == KAI_REC_SIZE,
               "record size disagrees with KAI_REC_SIZE");
_Static_assert((KAI_REC_SIZE % KAI_LINE_BYTES) == 0,
               "record must be a whole number of cache lines");
_Static_assert((KAI_BUFFER_BYTES % KAI_LINE_BYTES) == 0,
               "owned buffer must be a whole number of cache lines");
_Static_assert(KAI_ROW_COUNT == KAI_ROW_KIND_COUNT * KAI_REPEAT_COUNT,
               "row count must be the kind count times the repetition count");
_Static_assert(KAI_INPUT_TOTAL_BYTES == KAI_INPUT_HEADER_BYTES + KAI_INPUT_BYTES,
               "source block size disagrees with its header and payload sizes");
_Static_assert(KAI_INPUT_TOTAL_BYTES <= KAI_SRC_DATA_BYTES,
               "source block does not fit the source region");
_Static_assert(KAI_SHA1_DIGEST_BYTES == KAI_REC_EXPECTED_SHA1_BYTES,
               "digest size disagrees between the record and the layout");
_Static_assert(KAI_SAMPLE_WORDS_TOTAL == KAI_SAMPLE_SLOTS * KAI_SAMPLE_WORDS,
               "sample word total disagrees with the slot geometry");

typedef struct KirkAsyncIrqPlan {
    uint32_t arm_enable;
    uint32_t arm_value;
    uint32_t ack_fixed_enable;
    uint32_t ack_fixed_value;
    uint32_t ack_status_enable;
    uint32_t end_async_enable;
    uint32_t end_async_value;
} KirkAsyncIrqPlan;

#define KAI_PLAN_ENTRY(n)                                                   \
    {                                                                       \
        KAI_PLAN##n##_ARM_ENABLE, KAI_PLAN##n##_ARM_VALUE,                  \
        KAI_PLAN##n##_ACK_FIXED_ENABLE, KAI_PLAN##n##_ACK_FIXED_VALUE,      \
        KAI_PLAN##n##_ACK_STATUS_ENABLE,                                    \
        KAI_PLAN##n##_END_ASYNC_ENABLE, KAI_PLAN##n##_END_ASYNC_VALUE       \
    }

static const KirkAsyncIrqPlan kai_plan[KAI_ROW_KIND_COUNT] = {
    KAI_PLAN_ENTRY(0),
    KAI_PLAN_ENTRY(1),
    KAI_PLAN_ENTRY(2),
    KAI_PLAN_ENTRY(3),
    KAI_PLAN_ENTRY(4),
    KAI_PLAN_ENTRY(5),
};

/* The plan must be the one the row-kind names describe, so a silent edit of a
 * single macro cannot quietly change which question a row answers. */
_Static_assert(KAI_PLAN0_ARM_VALUE == KAI_ARM_FIRMWARE, "row 0 is not the firmware arm pattern");
_Static_assert(KAI_PLAN1_ARM_VALUE == KAI_ARM_ZERO, "row 1 is not the zero arm pattern");
_Static_assert(KAI_PLAN2_ARM_VALUE == KAI_ARM_ONE, "row 2 is not the one arm pattern");
_Static_assert(KAI_PLAN3_ACK_FIXED_VALUE == KAI_ACK_NON_MATCHING, "row 3 is not the partial ack");
_Static_assert(KAI_PLAN4_ACK_FIXED_VALUE == KAI_ACK_SUPERSET, "row 4 is not the superset ack");
_Static_assert(KAI_PLAN5_ARM_ENABLE == 0 && KAI_PLAN5_END_ASYNC_ENABLE == 0,
               "row 5 must write neither 0x20 nor 0x24");

int module_start(SceSize args, void *argp);
int module_stop(SceSize args, void *argp);

static volatile KirkAsyncIrqRecord record __attribute__((aligned(KAI_LINE_BYTES)));
static unsigned char owned_buffer[KAI_BUFFER_BYTES] __attribute__((aligned(KAI_BUFFER_ALIGN)));
static volatile KirkAsyncIrqRecord *rec;
static volatile unsigned char *buffer_k1;

static volatile uint32_t lifetime_restore_failed;
static volatile uint32_t lifetime_host_io_skipped;
static volatile uint32_t lifetime_kirk_left_non_idle;
static volatile uint32_t lifetime_busclock_restore_failed;
static volatile uint32_t lifetime_pending_left_set;
static volatile uint32_t lifetime_output_failed;
static volatile int32_t lifetime_output_result;
static volatile uint32_t lifetime_unload_permitted;

static const unsigned char kai_expected_sha1[KAI_SHA1_DIGEST_BYTES] =
    PSPRECOMP_KIRK_ASYNC_IRQ_EXPECTED_SHA1;

/*
 * Unload policy.  Unload is refused ONLY when the machine state is unsafe:
 * an unverified restore of the interrupt latch, a KIRK block left holding a
 * status pattern, an INTC bank-0 IRQ-24 pending bit left set, or the
 * record-alignment refusal that leaves the record's cache coherency
 * unresolved.  A host0 open/write/close failure with a verified-restored
 * machine is safe to unload - stranding the module would force a device reset
 * for no safety benefit.  Such a failure stays observable in
 * output_open_result inside the record, in lifetime_output_failed and in
 * lifetime_output_result, and the record itself remains in RAM for as long as
 * the module is loaded.
 */
static void update_unload_permission(void)
{
    lifetime_unload_permitted =
        (lifetime_restore_failed == 0u && lifetime_host_io_skipped == 0u &&
         lifetime_kirk_left_non_idle == 0u && lifetime_pending_left_set == 0u)
            ? 1u
            : 0u;
}

static void copy_bytes(volatile unsigned char *destination, const unsigned char *source,
                       uint32_t count)
{
    uint32_t index;

    for (index = 0u; index < count; ++index) {
        destination[index] = source[index];
    }
}

static void clear_record(void)
{
    volatile uint32_t *words = (volatile uint32_t *)rec;
    uint32_t index;

    for (index = 0u; index < (uint32_t)(sizeof(*rec) / 4u); ++index) {
        words[index] = 0u;
    }
}

static uint32_t structural_checksum(const volatile KirkAsyncIrqRecord *value)
{
    const volatile unsigned char *bytes = (const volatile unsigned char *)value;
    uint32_t hash = 2166136261u;
    uint32_t index;

    for (index = 0u; index < (uint32_t)sizeof(*value); ++index) {
        unsigned char byte = (index >= (uint32_t)KAI_REC_STRUCTURAL_CHECKSUM &&
                              index < (uint32_t)KAI_REC_STRUCTURAL_CHECKSUM + 4u)
                                 ? 0u
                                 : bytes[index];
        hash ^= byte;
        hash *= 16777619u;
    }

    return hash;
}

/* Deterministic, distinct per guard kind and per word so that a misdirected
 * DMA write or a stale line is visible in the raw record. */
static uint32_t kai_guard_word(uint32_t kind, uint32_t index)
{
    uint32_t base = (uint32_t)KAI_GUARD_BASE | (kind << 8) | index;

    return base ^ (uint32_t)KAI_GUARD_XOR;
}

static uint32_t is_kernel_segment(uint32_t address)
{
    return (address >= 0x80000000u && address < 0xA0000000u) ? 1u : 0u;
}

static uint32_t is_main_ram_physical(uint32_t physical)
{
    return (physical >= (uint32_t)KAI_MAIN_RAM_PHYS_LOW &&
            physical < (uint32_t)KAI_MAIN_RAM_PHYS_HIGH)
               ? 1u
               : 0u;
}

static volatile unsigned char *buffer_region(uint32_t offset)
{
    return buffer_k1 + offset;
}

static void fill_guard(uint32_t offset, uint32_t kind)
{
    volatile uint32_t *words = (volatile uint32_t *)(void *)buffer_region(offset);
    uint32_t index;

    for (index = 0u; index < (uint32_t)KAI_LINE_WORDS; ++index) {
        words[index] = kai_guard_word(kind, index);
    }
}

static uint32_t guard_intact(uint32_t offset, uint32_t kind)
{
    const volatile uint32_t *words = (const volatile uint32_t *)(const void *)buffer_region(offset);
    uint32_t index;

    for (index = 0u; index < (uint32_t)KAI_LINE_WORDS; ++index) {
        if (words[index] != kai_guard_word(kind, index)) {
            return 0u;
        }
    }

    return 1u;
}

static void copy_region_to_row(uint32_t offset, volatile uint32_t *destination)
{
    const volatile uint32_t *words = (const volatile uint32_t *)(const void *)buffer_region(offset);
    uint32_t index;

    for (index = 0u; index < (uint32_t)KAI_LINE_WORDS; ++index) {
        destination[index] = words[index];
    }
}

/*
 * The KIRK command-11 source block: a four-byte little-endian data length
 * followed by the data (kirk-rom.c:2291-2301).  The bytes are written
 * explicitly so the layout does not depend on the compiler's word ordering,
 * and every write goes through the K1 alias after the module has dropped any
 * cached copies of the buffer.
 */
static void prepare_buffers(void)
{
    volatile unsigned char *source = buffer_region((uint32_t)KAI_OFF_SRC_DATA);
    volatile uint32_t *tail;
    uint32_t index;

    fill_guard((uint32_t)KAI_OFF_SRC_GUARD_PRE, (uint32_t)KAI_GUARD_SRC_PRE);
    fill_guard((uint32_t)KAI_OFF_SRC_GUARD_POST, (uint32_t)KAI_GUARD_SRC_POST);
    fill_guard((uint32_t)KAI_OFF_DST_GUARD_PRE, (uint32_t)KAI_GUARD_DST_PRE);
    fill_guard((uint32_t)KAI_OFF_DST_GUARD_POST, (uint32_t)KAI_GUARD_DST_POST);

    source[0] = (unsigned char)((uint32_t)KAI_INPUT_BYTES & 0xFFu);
    source[1] = (unsigned char)(((uint32_t)KAI_INPUT_BYTES >> 8) & 0xFFu);
    source[2] = (unsigned char)(((uint32_t)KAI_INPUT_BYTES >> 16) & 0xFFu);
    source[3] = (unsigned char)(((uint32_t)KAI_INPUT_BYTES >> 24) & 0xFFu);
    for (index = 0u; index < (uint32_t)KAI_INPUT_BYTES; ++index) {
        source[(uint32_t)KAI_INPUT_HEADER_BYTES + index] =
            (unsigned char)((index * (uint32_t)KAI_INPUT_STEP + (uint32_t)KAI_INPUT_BIAS) & 0xFFu);
    }

    tail = (volatile uint32_t *)(void *)(source + (uint32_t)KAI_INPUT_TOTAL_BYTES);
    for (index = 0u;
         index < (uint32_t)(KAI_SRC_DATA_BYTES - KAI_INPUT_TOTAL_BYTES) / 4u;
         ++index) {
        tail[index] = kai_guard_word((uint32_t)KAI_GUARD_SRC_TAIL, index);
    }
}

/* Poison the destination before every row so a row in which KIRK wrote
 * nothing can never be mistaken for a row that produced the right digest. */
static void poison_destination(void)
{
    volatile uint32_t *words =
        (volatile uint32_t *)(void *)buffer_region((uint32_t)KAI_OFF_DST_DATA);
    uint32_t index;

    for (index = 0u; index < (uint32_t)KAI_LINE_WORDS; ++index) {
        words[index] = kai_guard_word((uint32_t)KAI_GUARD_DST_POISON, index);
    }
}

static uint32_t destination_digest_ok(void)
{
    const volatile unsigned char *bytes = buffer_region((uint32_t)KAI_OFF_DST_DATA);
    const volatile uint32_t *words = (const volatile uint32_t *)(const void *)bytes;
    uint32_t index;

    for (index = 0u; index < (uint32_t)KAI_SHA1_DIGEST_BYTES; ++index) {
        if (bytes[index] != kai_expected_sha1[index]) {
            return 0u;
        }
    }
    /* KIRK writes exactly 0x14 bytes (kirk-rom.c:2304-2307); the rest of the
     * line must still hold the poison. */
    for (index = (uint32_t)KAI_SHA1_DIGEST_WORDS; index < (uint32_t)KAI_LINE_WORDS; ++index) {
        if (words[index] != kai_guard_word((uint32_t)KAI_GUARD_DST_POISON, index)) {
            return 0u;
        }
    }

    return 1u;
}

static void capture_buffers(volatile KirkAsyncIrqRow *row)
{
    copy_region_to_row((uint32_t)KAI_OFF_DST_DATA, row->dest_line);
    copy_region_to_row((uint32_t)KAI_OFF_SRC_GUARD_PRE, row->guard_src_pre);
    copy_region_to_row((uint32_t)KAI_OFF_SRC_GUARD_POST, row->guard_src_post);
    copy_region_to_row((uint32_t)KAI_OFF_DST_GUARD_PRE, row->guard_dst_pre);
    copy_region_to_row((uint32_t)KAI_OFF_DST_GUARD_POST, row->guard_dst_post);
}

static uint32_t guards_intact(void)
{
    return (guard_intact((uint32_t)KAI_OFF_SRC_GUARD_PRE, (uint32_t)KAI_GUARD_SRC_PRE) != 0u &&
            guard_intact((uint32_t)KAI_OFF_SRC_GUARD_POST, (uint32_t)KAI_GUARD_SRC_POST) != 0u &&
            guard_intact((uint32_t)KAI_OFF_DST_GUARD_PRE, (uint32_t)KAI_GUARD_DST_PRE) != 0u &&
            guard_intact((uint32_t)KAI_OFF_DST_GUARD_POST, (uint32_t)KAI_GUARD_DST_POST) != 0u)
               ? 1u
               : 0u;
}

static void finalize_record_in_ram(void)
{
    /* Mirrors the module_stop rule exactly; see update_unload_permission(). */
    rec->unload_permitted =
        (lifetime_restore_failed == 0u && lifetime_host_io_skipped == 0u &&
         lifetime_kirk_left_non_idle == 0u && lifetime_pending_left_set == 0u)
            ? 1u
            : 0u;
    rec->structural_checksum = 0u;
    rec->structural_checksum = structural_checksum(rec);
}

static int32_t write_record(void)
{
    int descriptor;
    int write_result;
    int close_result;

    rec->output_open_attempted = 1u;
    descriptor = sceIoOpen(KAI_OUTPUT_PATH, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    rec->output_open_result = descriptor;
    /* The open result is part of the record, so the structural checksum is
     * computed only here, over the exact bytes handed to sceIoWrite. */
    finalize_record_in_ram();
    if (descriptor < 0) {
        lifetime_output_failed = 1u;
        return descriptor;
    }

    write_result = sceIoWrite(descriptor, (const void *)rec, (unsigned int)sizeof(*rec));
    if (write_result != (int)sizeof(*rec)) {
        (void)sceIoClose(descriptor);
        lifetime_output_failed = 1u;
        return write_result < 0 ? write_result : -1;
    }

    close_result = sceIoClose(descriptor);
    if (close_result < 0) {
        lifetime_output_failed = 1u;
        return close_result;
    }

    return 0;
}

static void initialize_record(uint32_t record_address, uint32_t buffer_address)
{
    static const unsigned char magic[KAI_REC_MAGIC_BYTES] = {
        'P', 'S', 'P', 'K', 'A', 'I', '0', '3'};
    static const unsigned char source_hash[KAI_REC_DIGEST_BYTES + 1] =
        PSPRECOMP_KIRK_ASYNC_IRQ_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[KAI_REC_DIGEST_BYTES + 1] =
        PSPRECOMP_KIRK_ASYNC_IRQ_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[KAI_REC_DIGEST_BYTES + 1] =
        PSPRECOMP_KIRK_ASYNC_IRQ_TRACE_PROFILE_SHA256;

    clear_record();
    copy_bytes(rec->magic, magic, (uint32_t)KAI_REC_MAGIC_BYTES);
    rec->schema_version = (uint32_t)KAI_SCHEMA_VERSION;
    rec->payload_version = PSPRECOMP_KIRK_ASYNC_IRQ_PAYLOAD_VERSION_NUMBER;
    copy_bytes(rec->source_bundle_sha256, source_hash, (uint32_t)KAI_REC_DIGEST_BYTES);
    copy_bytes(rec->sequence_words_sha256, sequence_hash, (uint32_t)KAI_REC_DIGEST_BYTES);
    copy_bytes(rec->trace_profile_sha256, profile_hash, (uint32_t)KAI_REC_DIGEST_BYTES);
    copy_bytes(rec->expected_sha1, kai_expected_sha1, (uint32_t)KAI_SHA1_DIGEST_BYTES);

    rec->module_uid = (int32_t)sceKernelGetModuleIdByAddress((const void *)module_start);
    rec->record_address = record_address;
    rec->buffer_base = buffer_address;
    rec->buffer_size = (uint32_t)KAI_BUFFER_BYTES;
    rec->src_data_base = buffer_address + (uint32_t)KAI_OFF_SRC_DATA;
    rec->src_data_phys = rec->src_data_base & (uint32_t)KAI_PHYS_MASK;
    rec->dst_data_base = buffer_address + (uint32_t)KAI_OFF_DST_DATA;
    rec->dst_data_phys = rec->dst_data_base & (uint32_t)KAI_PHYS_MASK;
    rec->src_guard_pre_base = buffer_address + (uint32_t)KAI_OFF_SRC_GUARD_PRE;
    rec->src_guard_post_base = buffer_address + (uint32_t)KAI_OFF_SRC_GUARD_POST;
    rec->dst_guard_pre_base = buffer_address + (uint32_t)KAI_OFF_DST_GUARD_PRE;
    rec->dst_guard_post_base = buffer_address + (uint32_t)KAI_OFF_DST_GUARD_POST;
    rec->input_bytes = (uint32_t)KAI_INPUT_BYTES;
    rec->input_total_bytes = (uint32_t)KAI_INPUT_TOTAL_BYTES;
    rec->kirk_command = (uint32_t)KAI_KIRK_COMMAND_SHA1;
    rec->kirk_base = (uint32_t)KAI_KIRK_BASE;
    rec->intc_base = (uint32_t)KAI_INTC_BASE;
    rec->kirk_irq_bit = (uint32_t)KAI_KIRK_IRQ_BIT;
    rec->sysreg_busclock_addr = (uint32_t)KAI_SYSREG_BASE + (uint32_t)KAI_SYSREG_OFF_BUSCLOCK;
    rec->busclock_kirk_bit = (uint32_t)KAI_BUSCLOCK_KIRK_BIT;
    rec->expected_config = (uint32_t)KAI_EXPECTED_CONFIG;
    rec->leaf_start = KAI_ADDRESS_OF(psprecomp_kirk_async_irq_leaf_start);
    rec->leaf_end = KAI_ADDRESS_OF(psprecomp_kirk_async_irq_leaf_end);
    rec->row_count = (uint32_t)KAI_ROW_COUNT;
    rec->row_size = (uint32_t)KAI_ROW_SIZE;
    rec->repeat_count = (uint32_t)KAI_REPEAT_COUNT;
    rec->output_open_result = KAI_RESULT_UNATTEMPTED;
    rec->record_size = (uint32_t)sizeof(*rec);
    rec->end_magic = (uint32_t)KAI_RECORD_END_MAGIC;
}

static void initialize_row(uint32_t index)
{
    volatile KirkAsyncIrqRow *row = &rec->rows[index];
    uint32_t kind = index % (uint32_t)KAI_ROW_KIND_COUNT;
    const KirkAsyncIrqPlan *plan = &kai_plan[kind];

    row->row_index = index;
    row->row_kind = kind;
    row->repetition = index / (uint32_t)KAI_ROW_KIND_COUNT;
    row->command = (uint32_t)KAI_KIRK_COMMAND_SHA1;
    row->source_phys = rec->src_data_phys;
    row->dest_phys = rec->dst_data_phys;
    row->arm_enable = plan->arm_enable;
    row->arm_value = plan->arm_value;
    row->end_async_enable = plan->end_async_enable;
    row->end_async_value = plan->end_async_value;
    row->ack_fixed_enable = plan->ack_fixed_enable;
    row->ack_fixed_value = plan->ack_fixed_value;
    row->ack_status_enable = plan->ack_status_enable;
    row->poll_loop_budget = (uint32_t)KAI_POLL_LOOP_BUDGET;
    row->poll_count_budget = (uint32_t)KAI_POLL_COUNT_BUDGET;
    row->expected_config = (uint32_t)KAI_EXPECTED_CONFIG;
    row->fatal_stage = (uint32_t)KAI_FATAL_NONE;
}

static uint32_t row_restoration_ok(const volatile KirkAsyncIrqRow *row)
{
    return (row->restored_latch == row->entry_latch &&
            (row->stage_flags & (uint32_t)KAI_STAGE_RESTORED) != 0u &&
            (row->stage_flags & (uint32_t)KAI_STAGE_RESTORED_SAMPLED) != 0u)
               ? 1u
               : 0u;
}

static int fail_before_rows(uint32_t stage)
{
    rec->fatal_stage = stage;
    rec->fatal_row = (uint32_t)KAI_ROW_COUNT;
    lifetime_output_result = write_record();
    update_unload_permission();
    return -(int)stage;
}

int module_start(SceSize args, void *argp)
{
    uint32_t record_address;
    uint32_t buffer_address;
    uint32_t index;
    int32_t output_result;

    (void)args;
    (void)argp;

    lifetime_restore_failed = 0u;
    lifetime_host_io_skipped = 0u;
    lifetime_kirk_left_non_idle = 0u;
    lifetime_pending_left_set = 0u;
    lifetime_busclock_restore_failed = 0u;
    lifetime_output_failed = 0u;
    lifetime_output_result = KAI_RESULT_UNATTEMPTED;
    lifetime_unload_permitted = 0u;

    record_address = KAI_ADDRESS_OF(&record);
    buffer_address = KAI_ADDRESS_OF(owned_buffer);
    /* The compiler can prove the link-time alignment of `record` and
     * `owned_buffer` from their aligned attributes and would fold the guards
     * below away.  The guards are about the runtime load base, which the
     * compiler does not know, so make the addresses opaque and keep the checks
     * in the linked payload. */
    __asm__ volatile("" : "+r"(record_address));
    __asm__ volatile("" : "+r"(buffer_address));

    /* The targeted range writeback-invalidate refuses an address or size that
     * is not a whole number of cache lines, and it reports that refusal
     * through a return value the SDK prototype discards.  Refuse to run rather
     * than trust a record whose stale cached copies may survive.  The sizes
     * are forced by _Static_asserts above; only the module load base can make
     * this fail. */
    if (((record_address | (uint32_t)sizeof(record)) & ((uint32_t)KAI_LINE_BYTES - 1u)) != 0u) {
        lifetime_host_io_skipped = 1u;
        update_unload_permission();
        return -(int)KAI_HOST_FATAL_RECORD_ALIGNMENT;
    }

    /* Drop any cached copies of the record before switching to its uncached
     * alias: the leaf publishes every row word through K1. */
    sceKernelDcacheWritebackInvalidateRange((const void *)&record, (unsigned int)sizeof(record));
    rec = (volatile KirkAsyncIrqRecord *)KAI_UNCACHED_PTR(&record);

    initialize_record(record_address, buffer_address);

    if (rec->module_uid < 0) {
        return fail_before_rows((uint32_t)KAI_HOST_FATAL_MODULE_UID);
    }
    if (is_kernel_segment(record_address) == 0u) {
        return fail_before_rows((uint32_t)KAI_HOST_FATAL_RECORD_SEGMENT);
    }
    if (is_kernel_segment(buffer_address) == 0u) {
        return fail_before_rows((uint32_t)KAI_HOST_FATAL_BUFFER_SEGMENT);
    }
    if ((buffer_address & ((uint32_t)KAI_BUFFER_ALIGN - 1u)) != 0u) {
        return fail_before_rows((uint32_t)KAI_HOST_FATAL_BUFFER_ALIGNMENT);
    }
    if (is_main_ram_physical(rec->src_data_phys) == 0u ||
        is_main_ram_physical(rec->dst_data_phys) == 0u) {
        return fail_before_rows((uint32_t)KAI_HOST_FATAL_BUFFER_SEGMENT);
    }

    /* Both KIRK buffers are inside this one range.  After the writeback
     * invalidate no dirty cached copy shadows the DMA, and every later access
     * goes through the K1 alias only. */
    sceKernelDcacheWritebackInvalidateRange((const void *)owned_buffer,
                                            (unsigned int)sizeof(owned_buffer));
    buffer_k1 = (volatile unsigned char *)KAI_UNCACHED_PTR(owned_buffer);
    prepare_buffers();

    for (index = 0u; index < (uint32_t)KAI_ROW_COUNT; ++index) {
        volatile KirkAsyncIrqRow *row = &rec->rows[index];

        initialize_row(index);
        poison_destination();
        row->host_leaf_called = 1u;
        psprecomp_kirk_async_irq_leaf(KAI_UNCACHED_PTR(row));
        capture_buffers(row);
        row->host_restore_ok = row_restoration_ok(row);
        row->host_guard_ok = guards_intact();
        row->host_digest_ok = destination_digest_ok();

        if (row->host_restore_ok == 0u) {
            /* Never return into host I/O or unload with an unrestored latch.
             * The record stays in RAM as evidence. */
            lifetime_restore_failed = 1u;
            lifetime_host_io_skipped = 1u;
            rec->restore_failed = 1u;
            rec->host_io_skipped = 1u;
            rec->fatal_stage = (uint32_t)KAI_HOST_FATAL_RESTORE;
            rec->fatal_row = index;
            rec->completed_rows = index;
            finalize_record_in_ram();
            update_unload_permission();
            return -(int)KAI_HOST_FATAL_RESTORE;
        }

        rec->completed_rows = index + 1u;

        /* The safety gate, not the strict idle observation: a quiescent KIRK
         * reads 0xBDE0001C as KAI_STATUS_IDLE_MASK, so "status != 0" is not
         * an unsafe state.  See KAI_STATUS_IDLE_MASK for the measurement. */
        if ((row->stage_flags & (uint32_t)KAI_STAGE_SAFE_STATE_VERIFIED) == 0u) {
            if ((row->final_status_1c & ~(uint32_t)KAI_STATUS_IDLE_MASK) != 0u) {
                lifetime_kirk_left_non_idle = 1u;
                rec->kirk_left_non_idle = 1u;
            }
            if ((row->final_intc_raw & (uint32_t)KAI_KIRK_IRQ_BIT) != 0u) {
                lifetime_pending_left_set = 1u;
                rec->pending_left_set = 1u;
            }
        }

        /* An unrestored bus-clock mask is recorded and blocks the normalizer's
         * claim, but it does not refuse unload: leaving KIRK's clock running is
         * a state the firmware itself leaves behind (memlmd_02.c:946, StopSys
         * calls BusClock(KIRK_BUS_CLOCK, BUS_ENABLE)), so it is a deviation to
         * report, not a hazard to strand the module over. */
        if ((row->stage_flags & (uint32_t)KAI_STAGE_BUSCLOCK_ENABLED) != 0u &&
            (row->stage_flags & (uint32_t)KAI_STAGE_BUSCLOCK_RESTORED) == 0u) {
            lifetime_busclock_restore_failed = 1u;
            rec->busclock_restore_failed = 1u;
        }

        if (row->host_guard_ok == 0u) {
            rec->guard_failed = 1u;
            rec->fatal_stage = (uint32_t)KAI_HOST_FATAL_GUARD;
            rec->fatal_row = index;
            break;
        }
        if (row->fatal_stage != (uint32_t)KAI_FATAL_NONE) {
            rec->fatal_stage = row->fatal_stage;
            rec->fatal_row = index;
            break;
        }
    }

    output_result = write_record();
    lifetime_output_result = output_result;
    update_unload_permission();
    if (output_result != 0) {
        return (int)output_result;
    }
    if (rec->fatal_stage != 0u) {
        return -(int)rec->fatal_stage;
    }

    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;

    /* Refuses only for an unsafe machine state; see update_unload_permission(). */
    return lifetime_unload_permitted != 0u ? 0 : KAI_MODULE_STOP_REFUSE;
}
