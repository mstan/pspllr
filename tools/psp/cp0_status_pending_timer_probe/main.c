#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_c0pt",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

#define CP0PT_ROW_COUNT 3u
#define CP0PT_RECORD_END_MAGIC 0x30505443u
#define CP0PT_TEMP_DELTA 0x00020000u
#define CP0PT_POLL_AFTER_DEADLINE_DELTA 0x00020000u
#define CP0PT_POLL_ITERATION_MAX 0x00010000u
#define CP0PT_PREFLIGHT_COUNT_SAMPLE_MAX 0x00010000u
#define CP0PT_ORIG_MIN_DELTA 0x00400000u
#define CP0PT_CAUSE_IP_MASK 0x0000FF00u
#define CP0PT_CAUSE_IP7 0x00008000u
#define CP0PT_REBOOT_STATUS_MASK 0xFFBFFFF9u

#define CP0PT_VALIDATION_MODULE_UID_INVALID 0x00000001u
#define CP0PT_VALIDATION_ROW_COUNT_MISMATCH 0x00000002u
#define CP0PT_VALIDATION_TAIL_MISMATCH 0x00000004u
#define CP0PT_VALIDATION_FINAL_IRQ_MISMATCH 0x00000008u
#define CP0PT_VALIDATION_POST_STATUS_RESTORE_MISMATCH 0x00000010u
#define CP0PT_VALIDATION_FINAL_STATUS_MISMATCH 0x00000020u
#define CP0PT_VALIDATION_FINAL_COMPARE_MISMATCH 0x00000040u

#define CP0PT_HEADER_WORDS 81u
#define CP0PT_ROW_WORDS 16u
#define CP0PT_RECORD_SIZE_BYTES ((8u + 3u * 4u + 3u * 64u + CP0PT_HEADER_WORDS * 4u) + CP0PT_ROW_COUNT * CP0PT_ROW_WORDS * 4u + 8u)

typedef struct Cp0StatusPendingTimerRow {
    uint32_t form_id;
    uint32_t reserved0;
    uint32_t input_status;
    uint32_t input_cause;
    uint32_t input_count;
    uint32_t input_irq;
    uint32_t requested_status;
    uint32_t observed_status_0nop;
    uint32_t observed_cause_0nop;
    uint32_t observed_count_0nop;
    uint32_t observed_status_later;
    uint32_t observed_cause_later;
    uint32_t observed_count_later;
    uint32_t observed_irq_after;
    uint32_t fatal_stage;
    uint32_t reserved1;
} Cp0StatusPendingTimerRow;

typedef struct Cp0StatusPendingTimerRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    uint32_t constants_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t row_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t completed_phase;
    uint32_t entry_irq;
    uint32_t entry_status;
    uint32_t entry_cause;
    uint32_t entry_compare;
    uint32_t entry_count0;
    uint32_t entry_count1;
    uint32_t preflight_count_delta;
    uint32_t pre_mutation_count;
    uint32_t orig_delta_pre;
    uint32_t temp_compare;
    uint32_t poll_iterations;
    uint32_t poll_elapsed_count;
    uint32_t first_pending_count;
    uint32_t first_pending_cause;
    uint32_t last_poll_count;
    uint32_t last_poll_cause;
    uint32_t post_status_restore_status;
    uint32_t post_status_restore_cause;
    uint32_t post_status_restore_count;
    uint32_t post_compare_restore_status;
    uint32_t post_compare_restore_cause;
    uint32_t post_compare_restore_count;
    uint32_t post_compare_restore_compare;
    uint32_t post_compare_restore_delta;
    uint32_t final_irq;
    uint32_t final_status;
    uint32_t final_cause;
    uint32_t final_count;
    uint32_t final_compare;
    uint32_t temp_delta;
    uint32_t poll_after_deadline_delta;
    uint32_t poll_iteration_max;
    uint32_t preflight_count_sample_max;
    uint32_t orig_min_delta;
    uint32_t cause_ip_mask;
    uint32_t cause_ip7;
    uint32_t reboot_status_mask;
    uint32_t reserved[39];
    Cp0StatusPendingTimerRow rows[CP0PT_ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} Cp0StatusPendingTimerRecord;

#define STATIC_ASSERT(name, condition) typedef char static_assert_##name[(condition) ? 1 : -1]
STATIC_ASSERT(row_count, CP0PT_ROW_COUNT == PSPRECOMP_CP0_STATUS_PENDING_TIMER_ROW_COUNT);
STATIC_ASSERT(row_size, sizeof(Cp0StatusPendingTimerRow) == PSPRECOMP_CP0_STATUS_PENDING_TIMER_ROW_SIZE_BYTES);
STATIC_ASSERT(record_size, sizeof(Cp0StatusPendingTimerRecord) == PSPRECOMP_CP0_STATUS_PENDING_TIMER_RECORD_SIZE_BYTES);

int module_start(SceSize args, void *argp);
extern void cp0_status_pending_timer_probe_leaf(Cp0StatusPendingTimerRecord *record);
static Cp0StatusPendingTimerRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source, uint32_t size)
{
    uint32_t index;
    for (index = 0; index < size; ++index) destination[index] = source[index];
}

static void initialize_record(void)
{
    static const unsigned char magic[8] = {'P', 'S', 'P', 'C', '0', 'P', 'T', '1'};
    static const unsigned char source_hash[65] = PSPRECOMP_CP0_STATUS_PENDING_TIMER_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] = PSPRECOMP_CP0_STATUS_PENDING_TIMER_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] = PSPRECOMP_CP0_STATUS_PENDING_TIMER_TRACE_PROFILE_SHA256;
    uint32_t *words = (uint32_t *)&record;
    uint32_t word_count = sizeof(record) / sizeof(uint32_t);
    uint32_t index;
    for (index = 0u; index < word_count; ++index) words[index] = 0u;
    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1u;
    record.payload_version = PSPRECOMP_CP0_STATUS_PENDING_TIMER_PAYLOAD_VERSION_NUMBER;
    record.constants_version = 1u;
    copy_bytes(record.source_bundle_sha256, source_hash, 64u);
    copy_bytes(record.sequence_words_sha256, sequence_hash, 64u);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start);
    record.row_count = CP0PT_ROW_COUNT;
    record.temp_delta = CP0PT_TEMP_DELTA;
    record.poll_after_deadline_delta = CP0PT_POLL_AFTER_DEADLINE_DELTA;
    record.poll_iteration_max = CP0PT_POLL_ITERATION_MAX;
    record.preflight_count_sample_max = CP0PT_PREFLIGHT_COUNT_SAMPLE_MAX;
    record.orig_min_delta = CP0PT_ORIG_MIN_DELTA;
    record.cause_ip_mask = CP0PT_CAUSE_IP_MASK;
    record.cause_ip7 = CP0PT_CAUSE_IP7;
    record.reboot_status_mask = CP0PT_REBOOT_STATUS_MASK;
    record.record_size = sizeof(record);
    record.end_magic = CP0PT_RECORD_END_MAGIC;
}

static void validate_record_before_output(void)
{
    uint32_t validation_flags = 0u;
    uint32_t validation_fatal = 0u;
    if (record.module_uid < 0) {
        validation_flags |= CP0PT_VALIDATION_MODULE_UID_INVALID;
        if (validation_fatal == 0u) validation_fatal = 1u;
    }
    if (record.row_count != CP0PT_ROW_COUNT) {
        validation_flags |= CP0PT_VALIDATION_ROW_COUNT_MISMATCH;
        if (validation_fatal == 0u) validation_fatal = 2u;
    }
    if (record.record_size != sizeof(record) || record.end_magic != CP0PT_RECORD_END_MAGIC) {
        validation_flags |= CP0PT_VALIDATION_TAIL_MISMATCH;
        if (validation_fatal == 0u) validation_fatal = 3u;
    }
    if (record.final_irq != record.entry_irq) {
        validation_flags |= CP0PT_VALIDATION_FINAL_IRQ_MISMATCH;
        if (validation_fatal == 0u) validation_fatal = 4u;
    }
    if (record.completed_phase >= 100u) {
        if (record.post_status_restore_status != record.entry_status) {
            validation_flags |= CP0PT_VALIDATION_POST_STATUS_RESTORE_MISMATCH;
            if (validation_fatal == 0u) validation_fatal = 5u;
        }
        if (record.final_status != record.entry_status) {
            validation_flags |= CP0PT_VALIDATION_FINAL_STATUS_MISMATCH;
            if (validation_fatal == 0u) validation_fatal = 6u;
        }
        if (record.final_compare != record.entry_compare) {
            validation_flags |= CP0PT_VALIDATION_FINAL_COMPARE_MISMATCH;
            if (validation_fatal == 0u) validation_fatal = 7u;
        }
    }
    record.reserved[0] = validation_flags;
    if (record.fatal_stage == 0u && validation_fatal != 0u) record.fatal_stage = validation_fatal;
}

static int write_record_file(void)
{
    int descriptor;
    int written;
    int closed;
    descriptor = sceIoOpen("host0:/psprecomp_cp0_status_pending_timer_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return descriptor;
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) return written < 0 ? written : -1;
    return closed < 0 ? closed : 0;
}

int module_start(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    initialize_record();
    if (record.module_uid < 0) return record.module_uid;
    cp0_status_pending_timer_probe_leaf(&record);
    validate_record_before_output();
    return write_record_file();
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
