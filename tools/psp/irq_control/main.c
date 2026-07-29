#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_irq_control",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

enum { CASE_COUNT = 8, REPEAT_COUNT = 16 };

typedef struct IrqObservation {
    unsigned int entry_state;
    unsigned int after_disable;
    unsigned int after_restore;
    unsigned int settled_state;
} IrqObservation;

typedef struct IrqTrial {
    unsigned int case_index;
    unsigned int spacing;
    unsigned int repeat_index;
    unsigned int execution_ordinal;
    IrqObservation observation;
} IrqTrial;

typedef struct IrqRecord {
    unsigned char magic[8];
    unsigned int schema_version;
    unsigned int payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int module_uid;
    unsigned int case_count;
    unsigned int repeat_count;
    unsigned int completed_trial_count;
    unsigned int fatal_stage;
    IrqTrial trials[CASE_COUNT][REPEAT_COUNT];
    unsigned int record_size;
    unsigned int end_magic;
} IrqRecord;

typedef void (*IrqLeaf)(IrqObservation *);

extern void irq_case_0(IrqObservation *);
extern void irq_case_1(IrqObservation *);
extern void irq_case_2(IrqObservation *);
extern void irq_case_4(IrqObservation *);
extern void irq_case_8(IrqObservation *);
extern void irq_case_12(IrqObservation *);
extern void irq_case_16(IrqObservation *);
extern void irq_case_20(IrqObservation *);

static IrqRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       unsigned int size)
{
    unsigned int index;
    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

int module_start(SceSize args, void *argp)
{
    static const unsigned char magic[8] = {
        'P', 'S', 'P', 'I', 'R', 'Q', '0', '1'
    };
    static const unsigned int spacings[CASE_COUNT] =
        {0, 1, 2, 4, 8, 12, 16, 20};
    static const IrqLeaf leaves[CASE_COUNT] = {
        irq_case_0, irq_case_1, irq_case_2, irq_case_4,
        irq_case_8, irq_case_12, irq_case_16, irq_case_20
    };
    static const unsigned char source_hash[65] =
        PSPRECOMP_IRQ_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] =
        PSPRECOMP_IRQ_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] =
        PSPRECOMP_IRQ_TRACE_PROFILE_SHA256;
    unsigned int repeat;
    unsigned int order;
    unsigned int case_index;
    unsigned int phase = 0;
    int descriptor;
    int written;
    int closed;

    (void)args;
    (void)argp;
    record.module_uid =
        sceKernelGetModuleIdByAddress((const void *)module_start);
    if (record.module_uid < 0) return record.module_uid;
    descriptor = sceIoOpen("host0:/psprecomp_irq_control_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return descriptor;

    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_IRQ_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64);
    copy_bytes(record.sequence_words_sha256, sequence_hash, 64);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64);
    record.case_count = CASE_COUNT;
    record.repeat_count = REPEAT_COUNT;
    record.completed_trial_count = 0;
    record.fatal_stage = 0;

    for (repeat = 0; repeat < REPEAT_COUNT; ++repeat) {
        for (order = 0; order < CASE_COUNT; ++order) {
            IrqTrial *trial;
            case_index = phase + order;
            if (case_index >= CASE_COUNT) case_index -= CASE_COUNT;
            trial = &record.trials[case_index][repeat];
            trial->case_index = case_index;
            trial->spacing = spacings[case_index];
            trial->repeat_index = repeat;
            trial->execution_ordinal = record.completed_trial_count;
            leaves[case_index](&trial->observation);
            ++record.completed_trial_count;
        }
        ++phase;
        if (phase == CASE_COUNT) phase = 0;
    }
    record.record_size = sizeof(record);
    record.end_magic = 0x31444e45U;

    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) {
        return written < 0 ? written : -1;
    }
    return closed < 0 ? closed : 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
