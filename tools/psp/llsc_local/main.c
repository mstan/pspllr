#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_llsc_local",
                PSP_MODULE_USER | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

enum {
    CASE_BASELINE = 0,
    CASE_LOAD_CONTROL = 1,
    CASE_SAME_STORE = 2,
    CASE_NEAR_STORE = 3,
    CASE_FAR_STORE = 4,
    CASE_COUNT = 5,
    REPEAT_COUNT = 32
};

typedef struct __attribute__((packed)) Trial {
    unsigned int ll_value;
    unsigned int sc_result;
    unsigned int target_after;
    unsigned int side_after;
} Trial;

typedef struct __attribute__((packed)) LLSCRecord {
    unsigned char magic[8];
    unsigned int schema_version;
    unsigned int payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int module_uid;
    unsigned int case_count;
    unsigned int repeat_count;
    unsigned int undefined_mask;
    Trial trials[CASE_COUNT][REPEAT_COUNT];
    unsigned int record_size;
    unsigned int end_magic;
} LLSCRecord;

_Static_assert(sizeof(Trial) == 16, "LL/SC trial layout changed");
_Static_assert(sizeof(LLSCRecord) == 2792, "LL/SC record layout changed");

extern void llsc_baseline(Trial *out, volatile unsigned int *target,
                          unsigned int side_value,
                          unsigned int sc_value);
extern void llsc_load_control(Trial *out, volatile unsigned int *target,
                              unsigned int side_value,
                              unsigned int sc_value);
extern void llsc_same_store(Trial *out, volatile unsigned int *target,
                            unsigned int side_value,
                            unsigned int sc_value);
extern void llsc_near_store(Trial *out, volatile unsigned int *target,
                            unsigned int side_value,
                            unsigned int sc_value);
extern void llsc_far_store(Trial *out, volatile unsigned int *target,
                           unsigned int side_value,
                           unsigned int sc_value);

static volatile unsigned int test_memory[2048]
    __attribute__((aligned(4096)));
static LLSCRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       unsigned int size)
{
    unsigned int index;

    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

static unsigned int trial_value(unsigned int prefix, unsigned int case_index,
                                unsigned int trial_index)
{
    return prefix | (case_index << 12) | trial_index;
}

static void run_case(unsigned int case_index, unsigned int trial_index)
{
    volatile unsigned int *target = &test_memory[0];
    volatile unsigned int *side = &test_memory[1];
    unsigned int initial =
        trial_value(0x11000000U, case_index, trial_index);
    unsigned int sc_value =
        trial_value(0x22000000U, case_index, trial_index);
    unsigned int side_value =
        trial_value(0x33000000U, case_index, trial_index);
    Trial *out = &record.trials[case_index][trial_index];

    if (case_index == CASE_NEAR_STORE) {
        side = &test_memory[1];
    } else if (case_index == CASE_FAR_STORE) {
        side = &test_memory[1024];
    }

    *target = initial;
    *side = side_value;

    switch (case_index) {
    case CASE_BASELINE:
        llsc_baseline(out, target, side_value, sc_value);
        break;
    case CASE_LOAD_CONTROL:
        llsc_load_control(out, target, side_value, sc_value);
        break;
    case CASE_SAME_STORE:
        llsc_same_store(out, target, side_value, sc_value);
        break;
    case CASE_NEAR_STORE:
        llsc_near_store(out, target, side_value, sc_value);
        break;
    default:
        llsc_far_store(out, target, side_value, sc_value);
        break;
    }
}

int module_start(SceSize args, void *argp)
{
    static const unsigned char magic[8] = {
        'P', 'S', 'P', 'L', 'L', 'S', '0', '1'
    };
    static const unsigned char source_bundle_sha256[65] =
        PSPRECOMP_LLSC_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_words_sha256[65] =
        PSPRECOMP_LLSC_SEQUENCE_WORDS_SHA256;
    static const unsigned char trace_profile_sha256[65] =
        PSPRECOMP_LLSC_TRACE_PROFILE_SHA256;
    unsigned int case_index;
    unsigned int order_index;
    unsigned int phase;
    unsigned int trial_index;
    int descriptor;
    int written;
    int closed;

    (void)args;
    (void)argp;

    record.module_uid =
        sceKernelGetModuleIdByAddress((const void *)module_start);
    if (record.module_uid < 0) {
        return record.module_uid;
    }
    descriptor = sceIoOpen("host0:/psprecomp_llsc_local_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) {
        return descriptor;
    }

    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_LLSC_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_bundle_sha256, 64);
    copy_bytes(record.sequence_words_sha256, sequence_words_sha256, 64);
    copy_bytes(record.trace_profile_sha256, trace_profile_sha256, 64);
    record.case_count = CASE_COUNT;
    record.repeat_count = REPEAT_COUNT;
    record.undefined_mask = 0;

    phase = 0;
    for (trial_index = 0; trial_index < REPEAT_COUNT; ++trial_index) {
        for (order_index = 0; order_index < CASE_COUNT; ++order_index) {
            case_index = phase + order_index;
            if (case_index >= CASE_COUNT) {
                case_index -= CASE_COUNT;
            }
            run_case(case_index, trial_index);
        }
        ++phase;
        if (phase == CASE_COUNT) {
            phase = 0;
        }
    }

    record.record_size = sizeof(record);
    record.end_magic = 0x31444E45U;

    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) {
        return written < 0 ? written : -1;
    }
    if (closed < 0) {
        return closed;
    }

    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
