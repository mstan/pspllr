#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_cp0_status",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

enum { REBOOT_STATUS_MASK = 0xffbffff9U };

typedef struct Cp0StatusObservation {
    unsigned int entry_status;
    unsigned int requested_status;
    unsigned int observed_after_mask;
    unsigned int observed_after_restore;
} Cp0StatusObservation;

typedef struct Cp0StatusRecord {
    unsigned char magic[8];
    unsigned int schema_version;
    unsigned int payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int module_uid;
    unsigned int reboot_status_mask;
    unsigned int completed;
    unsigned int fatal_stage;
    Cp0StatusObservation observation;
    unsigned int record_size;
    unsigned int end_magic;
} Cp0StatusRecord;

extern void cp0_status_reboot_mask_case(Cp0StatusObservation *observation);
static Cp0StatusRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       unsigned int size)
{
    unsigned int index;
    for (index = 0; index < size; ++index) destination[index] = source[index];
}

int module_start(SceSize args, void *argp)
{
    static const unsigned char magic[8] = {'P', 'S', 'P', 'C', '0', 'S', '0', '1'};
    static const unsigned char source_hash[65] = PSPRECOMP_CP0_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] = PSPRECOMP_CP0_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] = PSPRECOMP_CP0_TRACE_PROFILE_SHA256;
    int descriptor;
    int written;
    int closed;

    (void)args;
    (void)argp;
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start);
    if (record.module_uid < 0) return record.module_uid;
    descriptor = sceIoOpen("host0:/psprecomp_cp0_status_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return descriptor;
    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_CP0_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64);
    copy_bytes(record.sequence_words_sha256, sequence_hash, 64);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64);
    record.reboot_status_mask = REBOOT_STATUS_MASK;
    record.completed = 0;
    record.fatal_stage = 0;
    cp0_status_reboot_mask_case(&record.observation);
    record.completed = 1;
    record.record_size = sizeof(record);
    record.end_magic = 0x31444e45U;
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) return written < 0 ? written : -1;
    return closed < 0 ? closed : 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
