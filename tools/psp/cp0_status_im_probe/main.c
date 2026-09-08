#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_c0im",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

enum { ROW_COUNT = 4u, STATUS_IM_MASK = 0x0000FF00u, RECORD_END_MAGIC = 0x30494D53u };

typedef struct Cp0StatusImRow {
    uint32_t observation_delay_nops;
    uint32_t repeat_index;
    uint32_t ordinal;
    uint32_t entry_status_snapshot;
    uint32_t entry_cause_snapshot;
    uint32_t entry_irq_snapshot;
    uint32_t status_before_prepare;
    uint32_t cause_before_prepare;
    uint32_t irq_before_prepare;
    uint32_t prepare_requested;
    uint32_t prepare_observed_status;
    uint32_t prepare_observed_cause;
    uint32_t status_before_init;
    uint32_t cause_before_init;
    uint32_t irq_before_init;
    uint32_t init_requested;
    uint32_t init_observed_status;
    uint32_t init_observed_cause;
    uint32_t status_before_enable;
    uint32_t cause_before_enable;
    uint32_t irq_before_enable;
    uint32_t enable_requested;
    uint32_t enable_observed_status;
    uint32_t enable_observed_cause;
    uint32_t restored_status;
    uint32_t restored_cause;
    uint32_t irq_after_status_restore;
    uint32_t fatal_stage;
} Cp0StatusImRow;

typedef struct Cp0StatusImRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t row_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t entry_irq;
    uint32_t entry_status;
    uint32_t entry_cause;
    uint32_t final_irq;
    uint32_t final_status;
    uint32_t final_cause;
    Cp0StatusImRow rows[ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} Cp0StatusImRecord;

int module_start(SceSize args, void *argp);
extern void cp0_status_im_probe_leaf(Cp0StatusImRecord *record);
static Cp0StatusImRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source, uint32_t size)
{
    uint32_t index;
    for (index = 0; index < size; ++index) destination[index] = source[index];
}

static void initialize_record(void)
{
    static const unsigned char magic[8] = {'P', 'S', 'P', 'C', '0', 'I', 'M', '1'};
    static const unsigned char source_hash[65] = PSPRECOMP_CP0_STATUS_IM_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] = PSPRECOMP_CP0_STATUS_IM_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] = PSPRECOMP_CP0_STATUS_IM_TRACE_PROFILE_SHA256;
    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1u;
    record.payload_version = PSPRECOMP_CP0_STATUS_IM_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64u);
    copy_bytes(record.sequence_words_sha256, sequence_hash, 64u);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start);
    record.row_count = ROW_COUNT;
    record.completed_rows = 0u;
    record.fatal_stage = 0u;
}

static void validate_record_before_output(void)
{
    uint32_t index;
    if (record.module_uid < 0) {
        record.fatal_stage = 1u;
        return;
    }
    if (record.completed_rows != ROW_COUNT) record.fatal_stage = 2u;
    if (record.final_status != record.entry_status) record.fatal_stage = 3u;
    if (record.final_irq != record.entry_irq) record.fatal_stage = 4u;
    for (index = 0u; index < ROW_COUNT; ++index) {
        Cp0StatusImRow *row = &record.rows[index];
        if (row->fatal_stage != 0u) record.fatal_stage = 5u;
        if (row->ordinal != index) record.fatal_stage = 6u;
        if ((row->prepare_requested & ~STATUS_IM_MASK) != (row->entry_status_snapshot & ~STATUS_IM_MASK)) record.fatal_stage = 7u;
        if ((row->init_requested & ~STATUS_IM_MASK) != (row->entry_status_snapshot & ~STATUS_IM_MASK)) record.fatal_stage = 8u;
        if ((row->enable_requested & ~STATUS_IM_MASK) != (row->entry_status_snapshot & ~STATUS_IM_MASK)) record.fatal_stage = 9u;
        if (row->restored_status != row->entry_status_snapshot) record.fatal_stage = 13u;
        if (row->irq_before_prepare != 0u || row->irq_before_init != 0u || row->irq_before_enable != 0u || row->irq_after_status_restore != 0u) record.fatal_stage = 14u;
    }
}

static int write_record_file(void)
{
    int descriptor;
    int written;
    int closed;
    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;
    descriptor = sceIoOpen("host0:/psprecomp_cp0_status_im_v1.bin",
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
    cp0_status_im_probe_leaf(&record);
    validate_record_before_output();
    return write_record_file();
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
