/*
 * MTIC / Status.IE coupling probe: kernel module wrapper around the measured
 * leaf.
 *
 * The module runs the register-only leaf twelve times - six row kinds (three
 * operation classes x two sample orders), two repetitions - and publishes one
 * lossless row per run.  It owns no device buffer and touches no MMIO
 * address; the only state the leaf changes is the CPU interrupt latch and
 * CP0 Status bit 0, and every row puts both back to the values it read at
 * entry before the leaf returns.
 *
 * Coherency.  The leaf publishes every row word through the record's K1
 * alias, so the module issues one targeted
 * sceKernelDcacheWritebackInvalidateRange over the record (owned kernel RAM,
 * 64-byte aligned, a whole number of cache lines, never a global flush) and
 * from then on touches the record exclusively through K1.
 */

#include <stdint.h>
#include <stddef.h>

#ifdef PSPRECOMP_MTIC_STATUS_IE_HOST_TEST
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
#include "mtic_status_ie_layout.h"

#ifdef PSPRECOMP_MTIC_STATUS_IE_HOST_TEST
/* The host build has no MIPS segment map.  The reported address of an object
 * is supplied by the test so that the alignment and segment guards stay
 * reachable, while the pointer used for real accesses stays the host one. */
extern uint32_t psprecomp_mtic_status_ie_host_address_of(const volatile void *object);
extern volatile void *psprecomp_mtic_status_ie_host_uncached_ptr(volatile void *object);
#define MSI_ADDRESS_OF(object) psprecomp_mtic_status_ie_host_address_of(object)
#define MSI_UNCACHED_PTR(object) psprecomp_mtic_status_ie_host_uncached_ptr((volatile void *)(object))
#else
#define MSI_ADDRESS_OF(object) ((uint32_t)(uintptr_t)(object))
#define MSI_UNCACHED_PTR(object) \
    ((volatile void *)(((uintptr_t)(object)) | (uintptr_t)MSI_UNCACHED_BIT))
#endif

extern int sceIoOpen(const char *file, int flags, int mode);
extern int sceIoWrite(int descriptor, const void *data, unsigned int size);
extern int sceIoClose(int descriptor);
extern int sceKernelGetModuleIdByAddress(const void *address);
extern void sceKernelDcacheWritebackInvalidateRange(const void *address, unsigned int size);

extern void psprecomp_mtic_status_ie_leaf(volatile void *row_uncached);
extern const unsigned char psprecomp_mtic_status_ie_leaf_start[];
extern const unsigned char psprecomp_mtic_status_ie_leaf_end[];

PSP_MODULE_INFO("pspmticstatusie",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START, 1, 0);

#define MSI_OUTPUT_PATH "host0:/psprecomp_mtic_status_ie_v1.bin"
#define MSI_MODULE_STOP_REFUSE ((int)-1)
#define MSI_RESULT_UNATTEMPTED ((int32_t)0x80000000)

typedef struct MticStatusIeRow {
    uint32_t row_index;
    uint32_t row_kind;
    uint32_t repetition;
    uint32_t op_class;
    uint32_t sample_order;
    uint32_t expected_entry_latch;
    uint32_t settle_nops;
    uint32_t input_reserved;

    uint32_t entry_latch;
    uint32_t entry_status;
    uint32_t entry_cause;
    uint32_t entry_config;
    uint32_t latch0_status;
    uint32_t op1_written;
    uint32_t op2_written;
    uint32_t op3_written;
    uint32_t op4_written;
    uint32_t restored_latch;
    uint32_t restored_status;
    uint32_t restored_cause;
    uint32_t stage_flags;
    uint32_t observation_flags;
    uint32_t fatal_stage;
    uint32_t sample_valid_mask;

    uint32_t host_leaf_called;
    uint32_t host_restore_ok;
    uint32_t host_reserved0;
    uint32_t host_reserved1;

    uint32_t samples[MSI_SAMPLE_SLOTS][MSI_SAMPLE_WORDS];
} MticStatusIeRow;

typedef struct MticStatusIeRecord {
    unsigned char magic[MSI_REC_MAGIC_BYTES];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[MSI_REC_DIGEST_BYTES];
    unsigned char sequence_words_sha256[MSI_REC_DIGEST_BYTES];
    unsigned char trace_profile_sha256[MSI_REC_DIGEST_BYTES];

    int32_t module_uid;
    uint32_t record_address;
    uint32_t leaf_start;
    uint32_t leaf_end;
    uint32_t row_count;
    uint32_t row_size;
    uint32_t repeat_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t fatal_row;
    uint32_t restore_failed;
    uint32_t host_io_skipped;
    uint32_t output_open_attempted;
    int32_t output_open_result;
    uint32_t unload_permitted;
    uint32_t expected_entry_latch;
    uint32_t settle_nops;
    uint32_t reserved[MSI_REC_RESERVED_WORDS];

    MticStatusIeRow rows[MSI_ROW_COUNT];

    uint32_t structural_checksum;
    uint32_t record_size;
    uint32_t end_magic;
} MticStatusIeRecord;

/* Every offset the assembly leaf uses is asserted against the shared header. */
#define MSI_ASSERT_ROW(field, macro) \
    _Static_assert(offsetof(MticStatusIeRow, field) == (macro), \
                   "row offset " #field " disagrees with " #macro)
#define MSI_ASSERT_REC(field, macro) \
    _Static_assert(offsetof(MticStatusIeRecord, field) == (macro), \
                   "record offset " #field " disagrees with " #macro)

MSI_ASSERT_ROW(row_index, MSI_ROW_ROW_INDEX);
MSI_ASSERT_ROW(row_kind, MSI_ROW_ROW_KIND);
MSI_ASSERT_ROW(repetition, MSI_ROW_REPETITION);
MSI_ASSERT_ROW(op_class, MSI_ROW_OP_CLASS);
MSI_ASSERT_ROW(sample_order, MSI_ROW_SAMPLE_ORDER);
MSI_ASSERT_ROW(expected_entry_latch, MSI_ROW_EXPECTED_ENTRY_LATCH);
MSI_ASSERT_ROW(settle_nops, MSI_ROW_SETTLE_NOPS);
MSI_ASSERT_ROW(input_reserved, MSI_ROW_INPUT_RESERVED);
MSI_ASSERT_ROW(entry_latch, MSI_ROW_ENTRY_LATCH);
MSI_ASSERT_ROW(entry_status, MSI_ROW_ENTRY_STATUS);
MSI_ASSERT_ROW(entry_cause, MSI_ROW_ENTRY_CAUSE);
MSI_ASSERT_ROW(entry_config, MSI_ROW_ENTRY_CONFIG);
MSI_ASSERT_ROW(latch0_status, MSI_ROW_LATCH0_STATUS);
MSI_ASSERT_ROW(op1_written, MSI_ROW_OP1_WRITTEN);
MSI_ASSERT_ROW(op2_written, MSI_ROW_OP2_WRITTEN);
MSI_ASSERT_ROW(op3_written, MSI_ROW_OP3_WRITTEN);
MSI_ASSERT_ROW(op4_written, MSI_ROW_OP4_WRITTEN);
MSI_ASSERT_ROW(restored_latch, MSI_ROW_RESTORED_LATCH);
MSI_ASSERT_ROW(restored_status, MSI_ROW_RESTORED_STATUS);
MSI_ASSERT_ROW(restored_cause, MSI_ROW_RESTORED_CAUSE);
MSI_ASSERT_ROW(stage_flags, MSI_ROW_STAGE_FLAGS);
MSI_ASSERT_ROW(observation_flags, MSI_ROW_OBSERVATION_FLAGS);
MSI_ASSERT_ROW(fatal_stage, MSI_ROW_FATAL_STAGE);
MSI_ASSERT_ROW(sample_valid_mask, MSI_ROW_SAMPLE_VALID_MASK);
MSI_ASSERT_ROW(host_leaf_called, MSI_ROW_HOST_LEAF_CALLED);
MSI_ASSERT_ROW(host_restore_ok, MSI_ROW_HOST_RESTORE_OK);
MSI_ASSERT_ROW(host_reserved0, MSI_ROW_HOST_RESERVED0);
MSI_ASSERT_ROW(host_reserved1, MSI_ROW_HOST_RESERVED1);
MSI_ASSERT_ROW(samples, MSI_ROW_SAMPLES);
_Static_assert(sizeof(MticStatusIeRow) == MSI_ROW_SIZE, "row size disagrees with MSI_ROW_SIZE");

MSI_ASSERT_REC(magic, MSI_REC_MAGIC);
MSI_ASSERT_REC(schema_version, MSI_REC_SCHEMA_VERSION);
MSI_ASSERT_REC(payload_version, MSI_REC_PAYLOAD_VERSION);
MSI_ASSERT_REC(source_bundle_sha256, MSI_REC_SOURCE_BUNDLE_SHA256);
MSI_ASSERT_REC(sequence_words_sha256, MSI_REC_SEQUENCE_WORDS_SHA256);
MSI_ASSERT_REC(trace_profile_sha256, MSI_REC_TRACE_PROFILE_SHA256);
MSI_ASSERT_REC(module_uid, MSI_REC_MODULE_UID);
MSI_ASSERT_REC(record_address, MSI_REC_RECORD_ADDRESS);
MSI_ASSERT_REC(leaf_start, MSI_REC_LEAF_START);
MSI_ASSERT_REC(leaf_end, MSI_REC_LEAF_END);
MSI_ASSERT_REC(row_count, MSI_REC_ROW_COUNT);
MSI_ASSERT_REC(row_size, MSI_REC_ROW_SIZE);
MSI_ASSERT_REC(repeat_count, MSI_REC_REPEAT_COUNT);
MSI_ASSERT_REC(completed_rows, MSI_REC_COMPLETED_ROWS);
MSI_ASSERT_REC(fatal_stage, MSI_REC_FATAL_STAGE);
MSI_ASSERT_REC(fatal_row, MSI_REC_FATAL_ROW);
MSI_ASSERT_REC(restore_failed, MSI_REC_RESTORE_FAILED);
MSI_ASSERT_REC(host_io_skipped, MSI_REC_HOST_IO_SKIPPED);
MSI_ASSERT_REC(output_open_attempted, MSI_REC_OUTPUT_OPEN_ATTEMPTED);
MSI_ASSERT_REC(output_open_result, MSI_REC_OUTPUT_OPEN_RESULT);
MSI_ASSERT_REC(unload_permitted, MSI_REC_UNLOAD_PERMITTED);
MSI_ASSERT_REC(expected_entry_latch, MSI_REC_EXPECTED_ENTRY_LATCH);
MSI_ASSERT_REC(settle_nops, MSI_REC_SETTLE_NOPS);
MSI_ASSERT_REC(reserved, MSI_REC_RESERVED);
MSI_ASSERT_REC(rows, MSI_REC_ROWS);
MSI_ASSERT_REC(structural_checksum, MSI_REC_STRUCTURAL_CHECKSUM);
MSI_ASSERT_REC(record_size, MSI_REC_RECORD_SIZE);
MSI_ASSERT_REC(end_magic, MSI_REC_END_MAGIC);
_Static_assert(sizeof(MticStatusIeRecord) == MSI_REC_SIZE,
               "record size disagrees with MSI_REC_SIZE");
_Static_assert((MSI_REC_SIZE % MSI_LINE_BYTES) == 0,
               "record must be a whole number of cache lines");
_Static_assert(MSI_ROW_COUNT == MSI_ROW_KIND_COUNT * MSI_REPEAT_COUNT,
               "row count must be the kind count times the repetition count");
_Static_assert(MSI_ROW_KIND_COUNT == MSI_OP_CLASS_COUNT * MSI_ORDER_COUNT,
               "row kinds must be the operation classes times the sample orders");
_Static_assert(MSI_SAMPLE_WORDS_TOTAL == MSI_SAMPLE_SLOTS * MSI_SAMPLE_WORDS,
               "sample word total disagrees with the slot geometry");
_Static_assert(MSI_ROW_KIND_MTIC_STATUS_FIRST ==
                   MSI_OP_CLASS_MTIC_SUSPEND_RESTORE * 2 + MSI_ORDER_STATUS_FIRST,
               "row kind 0 is not class 0 / status first");
_Static_assert(MSI_ROW_KIND_MTC0_CLEAR_MFIC_FIRST ==
                   MSI_OP_CLASS_MTC0_CLEAR_IE * 2 + MSI_ORDER_MFIC_FIRST,
               "row kind 3 is not class 1 / mfic first");
_Static_assert(MSI_ROW_KIND_MTC0_SET_MFIC_FIRST ==
                   MSI_OP_CLASS_MTIC_ZERO_MTC0_SET_IE * 2 + MSI_ORDER_MFIC_FIRST,
               "row kind 5 is not class 2 / mfic first");

int module_start(SceSize args, void *argp);
int module_stop(SceSize args, void *argp);

static volatile MticStatusIeRecord record __attribute__((aligned(MSI_LINE_BYTES)));
static volatile MticStatusIeRecord *rec;

static volatile uint32_t lifetime_restore_failed;
static volatile uint32_t lifetime_host_io_skipped;
static volatile uint32_t lifetime_output_failed;
static volatile int32_t lifetime_output_result;
static volatile uint32_t lifetime_unload_permitted;

/*
 * Unload policy.  Unload is refused ONLY when the machine state is unsafe: an
 * unverified restore of the interrupt latch or of CP0 Status, or the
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
        (lifetime_restore_failed == 0u && lifetime_host_io_skipped == 0u) ? 1u : 0u;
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

static uint32_t structural_checksum(const volatile MticStatusIeRecord *value)
{
    const volatile unsigned char *bytes = (const volatile unsigned char *)value;
    uint32_t hash = 2166136261u;
    uint32_t index;

    for (index = 0u; index < (uint32_t)sizeof(*value); ++index) {
        unsigned char byte = (index >= (uint32_t)MSI_REC_STRUCTURAL_CHECKSUM &&
                              index < (uint32_t)MSI_REC_STRUCTURAL_CHECKSUM + 4u)
                                 ? 0u
                                 : bytes[index];
        hash ^= byte;
        hash *= 16777619u;
    }

    return hash;
}

static uint32_t is_kernel_segment(uint32_t address)
{
    return (address >= 0x80000000u && address < 0xA0000000u) ? 1u : 0u;
}

static void finalize_record_in_ram(void)
{
    /* Mirrors the module_stop rule exactly; see update_unload_permission(). */
    rec->unload_permitted =
        (lifetime_restore_failed == 0u && lifetime_host_io_skipped == 0u) ? 1u : 0u;
    rec->structural_checksum = 0u;
    rec->structural_checksum = structural_checksum(rec);
}

static int32_t write_record(void)
{
    int descriptor;
    int write_result;
    int close_result;

    rec->output_open_attempted = 1u;
    descriptor = sceIoOpen(MSI_OUTPUT_PATH, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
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

static void initialize_record(uint32_t record_address)
{
    static const unsigned char magic[MSI_REC_MAGIC_BYTES] = {
        'P', 'S', 'P', 'M', 'S', 'I', '0', '1'};
    static const unsigned char source_hash[MSI_REC_DIGEST_BYTES + 1] =
        PSPRECOMP_MTIC_STATUS_IE_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[MSI_REC_DIGEST_BYTES + 1] =
        PSPRECOMP_MTIC_STATUS_IE_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[MSI_REC_DIGEST_BYTES + 1] =
        PSPRECOMP_MTIC_STATUS_IE_TRACE_PROFILE_SHA256;

    clear_record();
    copy_bytes(rec->magic, magic, (uint32_t)MSI_REC_MAGIC_BYTES);
    rec->schema_version = (uint32_t)MSI_SCHEMA_VERSION;
    rec->payload_version = PSPRECOMP_MTIC_STATUS_IE_PAYLOAD_VERSION_NUMBER;
    copy_bytes(rec->source_bundle_sha256, source_hash, (uint32_t)MSI_REC_DIGEST_BYTES);
    copy_bytes(rec->sequence_words_sha256, sequence_hash, (uint32_t)MSI_REC_DIGEST_BYTES);
    copy_bytes(rec->trace_profile_sha256, profile_hash, (uint32_t)MSI_REC_DIGEST_BYTES);

    rec->module_uid = (int32_t)sceKernelGetModuleIdByAddress((const void *)module_start);
    rec->record_address = record_address;
    rec->leaf_start = MSI_ADDRESS_OF(psprecomp_mtic_status_ie_leaf_start);
    rec->leaf_end = MSI_ADDRESS_OF(psprecomp_mtic_status_ie_leaf_end);
    rec->row_count = (uint32_t)MSI_ROW_COUNT;
    rec->row_size = (uint32_t)MSI_ROW_SIZE;
    rec->repeat_count = (uint32_t)MSI_REPEAT_COUNT;
    rec->output_open_result = MSI_RESULT_UNATTEMPTED;
    rec->expected_entry_latch = (uint32_t)MSI_EXPECTED_ENTRY_LATCH;
    rec->settle_nops = (uint32_t)MSI_SETTLE_NOPS;
    rec->record_size = (uint32_t)sizeof(*rec);
    rec->end_magic = (uint32_t)MSI_RECORD_END_MAGIC;
}

static void initialize_row(uint32_t index)
{
    volatile MticStatusIeRow *row = &rec->rows[index];
    uint32_t kind = index % (uint32_t)MSI_ROW_KIND_COUNT;

    row->row_index = index;
    row->row_kind = kind;
    row->repetition = index / (uint32_t)MSI_ROW_KIND_COUNT;
    row->op_class = kind / (uint32_t)MSI_ORDER_COUNT;
    row->sample_order = kind % (uint32_t)MSI_ORDER_COUNT;
    row->expected_entry_latch = (uint32_t)MSI_EXPECTED_ENTRY_LATCH;
    row->settle_nops = (uint32_t)MSI_SETTLE_NOPS;
    row->input_reserved = 0u;
    row->fatal_stage = (uint32_t)MSI_FATAL_NONE;
}

/* The row is restored when the latch AND CP0 Status read back exactly as they
 * did at entry, and the leaf reached its exit block.  The pre-write fatal
 * paths (entry latch, EXL/ERL, unknown kind) wrote nothing, so they satisfy
 * this trivially; every other path ends in its own restore operation. */
static uint32_t row_restoration_ok(const volatile MticStatusIeRow *row)
{
    return (row->restored_latch == row->entry_latch &&
            row->restored_status == row->entry_status &&
            (row->stage_flags & (uint32_t)MSI_STAGE_RESTORED_SAMPLED) != 0u)
               ? 1u
               : 0u;
}

static int fail_before_rows(uint32_t stage)
{
    rec->fatal_stage = stage;
    rec->fatal_row = (uint32_t)MSI_ROW_COUNT;
    lifetime_output_result = write_record();
    update_unload_permission();
    return -(int)stage;
}

int module_start(SceSize args, void *argp)
{
    uint32_t record_address;
    uint32_t index;
    int32_t output_result;

    (void)args;
    (void)argp;

    lifetime_restore_failed = 0u;
    lifetime_host_io_skipped = 0u;
    lifetime_output_failed = 0u;
    lifetime_output_result = MSI_RESULT_UNATTEMPTED;
    lifetime_unload_permitted = 0u;

    record_address = MSI_ADDRESS_OF(&record);
    /* The compiler can prove the link-time alignment of `record` from its
     * aligned attribute and would fold the guard below away.  The guard is
     * about the runtime load base, which the compiler does not know, so make
     * the address opaque and keep the check in the linked payload. */
    __asm__ volatile("" : "+r"(record_address));

    /* The targeted range writeback-invalidate refuses an address or size that
     * is not a whole number of cache lines, and it reports that refusal
     * through a return value the SDK prototype discards.  Refuse to run rather
     * than trust a record whose stale cached copies may survive. */
    if (((record_address | (uint32_t)sizeof(record)) & ((uint32_t)MSI_LINE_BYTES - 1u)) != 0u) {
        lifetime_host_io_skipped = 1u;
        update_unload_permission();
        return -(int)MSI_HOST_FATAL_RECORD_ALIGNMENT;
    }

    /* Drop any cached copies of the record before switching to its uncached
     * alias: the leaf publishes every row word through K1. */
    sceKernelDcacheWritebackInvalidateRange((const void *)&record, (unsigned int)sizeof(record));
    rec = (volatile MticStatusIeRecord *)MSI_UNCACHED_PTR(&record);

    initialize_record(record_address);

    if (rec->module_uid < 0) {
        return fail_before_rows((uint32_t)MSI_HOST_FATAL_MODULE_UID);
    }
    if (is_kernel_segment(record_address) == 0u) {
        return fail_before_rows((uint32_t)MSI_HOST_FATAL_RECORD_SEGMENT);
    }

    for (index = 0u; index < (uint32_t)MSI_ROW_COUNT; ++index) {
        volatile MticStatusIeRow *row = &rec->rows[index];

        initialize_row(index);
        row->host_leaf_called = 1u;
        psprecomp_mtic_status_ie_leaf(MSI_UNCACHED_PTR(row));
        row->host_restore_ok = row_restoration_ok(row);

        if (row->host_restore_ok == 0u) {
            /* Never return into host I/O or unload with an unrestored latch or
             * Status.  The record stays in RAM as evidence. */
            lifetime_restore_failed = 1u;
            lifetime_host_io_skipped = 1u;
            rec->restore_failed = 1u;
            rec->host_io_skipped = 1u;
            rec->fatal_stage = (uint32_t)MSI_HOST_FATAL_RESTORE;
            rec->fatal_row = index;
            rec->completed_rows = index;
            finalize_record_in_ram();
            update_unload_permission();
            return -(int)MSI_HOST_FATAL_RESTORE;
        }

        rec->completed_rows = index + 1u;

        if (row->fatal_stage != (uint32_t)MSI_FATAL_NONE) {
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
    return lifetime_unload_permitted != 0u ? 0 : MSI_MODULE_STOP_REFUSE;
}
