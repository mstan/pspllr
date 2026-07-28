#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_div_edge",
                PSP_MODULE_USER | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

enum {
    OPERATION_ROUNDTRIP = 0,
    OPERATION_SIGNED = 1,
    OPERATION_UNSIGNED = 2,
    CASE_HILO_ROUNDTRIP = 0,
    CASE_SIGNED_ZERO_DIV_ZERO = 1,
    CASE_SIGNED_ONE_DIV_ZERO = 2,
    CASE_SIGNED_1234_DIV_ZERO = 3,
    CASE_SIGNED_NEG16_DIV_ZERO = 4,
    CASE_SIGNED_MIN_DIV_ZERO = 5,
    CASE_UNSIGNED_ZERO_DIV_ZERO = 6,
    CASE_UNSIGNED_ONE_DIV_ZERO = 7,
    CASE_UNSIGNED_FFFF_DIV_ZERO = 8,
    CASE_UNSIGNED_10000_DIV_ZERO = 9,
    CASE_UNSIGNED_HIGH_BIT_DIV_ZERO = 10,
    CASE_UNSIGNED_MAX_DIV_ZERO = 11,
    CASE_SIGNED_MIN_DIV_NEG_ONE = 12,
    CASE_SIGNED_ONE_DIV_NEG_ONE = 13,
    CASE_SIGNED_NORMAL_POS_POS = 14,
    CASE_SIGNED_NORMAL_POS_NEG = 15,
    CASE_SIGNED_NORMAL_NEG_POS = 16,
    CASE_SIGNED_NORMAL_NEG_NEG = 17,
    CASE_UNSIGNED_NORMAL = 18,
    CASE_UNSIGNED_PROMOTED_RUNTIME = 19,
    CASE_COUNT = 20,
    REPEAT_COUNT = 32
};

typedef struct DivOutput {
    unsigned int hi;
    unsigned int lo;
} DivOutput;

typedef struct DivTrial {
    unsigned int case_id;
    unsigned int trial_index;
    unsigned int execution_ordinal;
    unsigned int operation;
    unsigned int numerator;
    unsigned int denominator;
    unsigned int seed_hi;
    unsigned int seed_lo;
    unsigned int output_hi;
    unsigned int output_lo;
} DivTrial;

typedef struct DivRecord {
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
    unsigned int completed_trial_count;
    unsigned int fatal_stage;
    DivTrial trials[CASE_COUNT][REPEAT_COUNT];
    unsigned int record_size;
    unsigned int end_magic;
} DivRecord;

typedef struct CaseSpec {
    unsigned int operation;
    unsigned int numerator;
    unsigned int denominator;
} CaseSpec;

static const CaseSpec case_specs[CASE_COUNT] = {
    {OPERATION_ROUNDTRIP, 0x13579bdfU, 0x2468ace0U},
    {OPERATION_SIGNED, 0x00000000U, 0x00000000U},
    {OPERATION_SIGNED, 0x00000001U, 0x00000000U},
    {OPERATION_SIGNED, 0x00001234U, 0x00000000U},
    {OPERATION_SIGNED, 0xfffffff0U, 0x00000000U},
    {OPERATION_SIGNED, 0x80000000U, 0x00000000U},
    {OPERATION_UNSIGNED, 0x00000000U, 0x00000000U},
    {OPERATION_UNSIGNED, 0x00000001U, 0x00000000U},
    {OPERATION_UNSIGNED, 0x0000ffffU, 0x00000000U},
    {OPERATION_UNSIGNED, 0x00010000U, 0x00000000U},
    {OPERATION_UNSIGNED, 0x80000000U, 0x00000000U},
    {OPERATION_UNSIGNED, 0xffffffffU, 0x00000000U},
    {OPERATION_SIGNED, 0x80000000U, 0xffffffffU},
    {OPERATION_SIGNED, 0x00000001U, 0xffffffffU},
    {OPERATION_SIGNED, 0x00000064U, 0x00000003U},
    {OPERATION_SIGNED, 0x00000064U, 0xfffffffdU},
    {OPERATION_SIGNED, 0xffffff9cU, 0x00000003U},
    {OPERATION_SIGNED, 0xffffff9cU, 0xfffffffdU},
    {OPERATION_UNSIGNED, 0xf0000001U, 0x00000011U},
    {OPERATION_UNSIGNED, 0x80000000U, 0xffffffffU},
};

_Static_assert(sizeof(DivOutput) == 8, "DIV output layout changed");
_Static_assert(sizeof(DivTrial) == 40, "DIV trial layout changed");
_Static_assert(sizeof(DivRecord) == 25840, "DIV record layout changed");

extern void div_edge_signed(DivOutput *out, unsigned int numerator,
                            unsigned int denominator, unsigned int seed_hi,
                            unsigned int seed_lo);
extern void div_edge_unsigned(DivOutput *out, unsigned int numerator,
                              unsigned int denominator, unsigned int seed_hi,
                              unsigned int seed_lo);
extern void div_edge_roundtrip(DivOutput *out, unsigned int numerator,
                               unsigned int denominator, unsigned int seed_hi,
                               unsigned int seed_lo);

static DivRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       unsigned int size)
{
    unsigned int index;

    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

static unsigned int trial_seed(unsigned int prefix, unsigned int case_index,
                               unsigned int trial_index)
{
    return prefix | (case_index << 8) | trial_index;
}

static void run_case(unsigned int case_index, unsigned int trial_index,
                     unsigned int execution_ordinal)
{
    const CaseSpec *spec = &case_specs[case_index];
    DivTrial *trial = &record.trials[case_index][trial_index];
    DivOutput output;

    trial->case_id = case_index;
    trial->trial_index = trial_index;
    trial->execution_ordinal = execution_ordinal;
    trial->operation = spec->operation;
    trial->numerator = spec->numerator;
    trial->denominator = spec->denominator;
    trial->seed_hi = trial_seed(0xa1000000U, case_index, trial_index);
    trial->seed_lo = trial_seed(0xb2000000U, case_index, trial_index);
    if (spec->operation == OPERATION_UNSIGNED) {
        div_edge_unsigned(&output, trial->numerator, trial->denominator,
                          trial->seed_hi, trial->seed_lo);
    } else if (spec->operation == OPERATION_SIGNED) {
        div_edge_signed(&output, trial->numerator, trial->denominator,
                        trial->seed_hi, trial->seed_lo);
    } else {
        div_edge_roundtrip(&output, trial->numerator, trial->denominator,
                           trial->seed_hi, trial->seed_lo);
    }
    trial->output_hi = output.hi;
    trial->output_lo = output.lo;
}

int module_start(SceSize args, void *argp)
{
    static const unsigned char magic[8] = {
        'P', 'S', 'P', 'D', 'I', 'V', '0', '1'
    };
    static const unsigned char source_bundle_sha256[65] =
        PSPRECOMP_DIV_EDGE_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_words_sha256[65] =
        PSPRECOMP_DIV_EDGE_SEQUENCE_WORDS_SHA256;
    static const unsigned char trace_profile_sha256[65] =
        PSPRECOMP_DIV_EDGE_TRACE_PROFILE_SHA256;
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
    descriptor = sceIoOpen("host0:/psprecomp_div_edge_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) {
        return descriptor;
    }

    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_DIV_EDGE_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_bundle_sha256, 64);
    copy_bytes(record.sequence_words_sha256, sequence_words_sha256, 64);
    copy_bytes(record.trace_profile_sha256, trace_profile_sha256, 64);
    record.case_count = CASE_COUNT;
    record.repeat_count = REPEAT_COUNT;
    record.undefined_mask = 0;
    record.completed_trial_count = 0;
    record.fatal_stage = 0;

    phase = 0;
    for (trial_index = 0; trial_index < REPEAT_COUNT; ++trial_index) {
        for (order_index = 0; order_index < CASE_COUNT; ++order_index) {
            case_index = phase + order_index;
            if (case_index >= CASE_COUNT) {
                case_index -= CASE_COUNT;
            }
            run_case(case_index, trial_index,
                     record.completed_trial_count);
            ++record.completed_trial_count;
        }
        ++phase;
        if (phase == CASE_COUNT) {
            phase = 0;
        }
    }

    record.record_size = sizeof(record);
    record.end_magic = 0x31444e45U;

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
