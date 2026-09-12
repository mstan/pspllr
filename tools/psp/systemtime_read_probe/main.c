#include <stdint.h>
#include <stddef.h>
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspthreadman.h>
#include "build_id.h"

PSP_MODULE_INFO("psprecomp_strate", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

#define SYSTEMTIME_READ_ADDRESS 0xBC600000u
#define INTERVAL_KIND_COUNT 4u
#define INTERVAL_REPEAT_COUNT 3u
#define INTERVAL_ROW_COUNT (INTERVAL_KIND_COUNT * INTERVAL_REPEAT_COUNT)
#define INTERVAL_BUSY_1000 0u
#define INTERVAL_BUSY_10000 1u
#define INTERVAL_DELAY_1000 2u
#define INTERVAL_DELAY_10000 3u
#define BUSY_ITERATION_SMALL 1000u
#define BUSY_ITERATION_LARGE 10000u
#define DELAY_US_SMALL 1000u
#define DELAY_US_LARGE 10000u
#define RECORD_END_MAGIC 0x32525453u
#define RECORD_SIZE_BYTES 1700u
#define STRUCTURAL_CHECKSUM_OFFSET 1696u
#define RESULT_UNATTEMPTED ((int32_t)0x80000001u)
#define FATAL_MODULE_UID 1u
#define FATAL_WRITE_OPEN 5u
#define FATAL_WRITE_SIZE 6u
#define FATAL_WRITE_CLOSE 7u

extern int scePowerGetCpuClockFrequencyInt(void);
extern int scePowerGetBusClockFrequencyInt(void);

int module_start(SceSize args, void *argp);

typedef struct SystemTimeDirectSample {
    uint32_t count_before;
    uint32_t systemtime;
    uint32_t count_after;
    uint32_t status;
    uint32_t cause;
    uint32_t interrupt_latch;
} SystemTimeDirectSample;

typedef struct SystemTimeRateRow {
    uint32_t kind;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t parameter;
    uint32_t cpu_freq_before_mhz;
    uint32_t bus_freq_before_mhz;
    uint32_t api_system_before_low;
    uint32_t api_system_before_high;
    SystemTimeDirectSample direct_before;
    int32_t operation_status;
    SystemTimeDirectSample direct_after;
    uint32_t api_system_after_low;
    uint32_t api_system_after_high;
    uint32_t cpu_freq_after_mhz;
    uint32_t bus_freq_after_mhz;
    uint32_t reserved[3];
} SystemTimeRateRow;

typedef struct SystemTimeRateRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t read_address;
    uint32_t cpu_freq_start_mhz;
    uint32_t bus_freq_start_mhz;
    uint32_t cpu_freq_end_mhz;
    uint32_t bus_freq_end_mhz;
    uint32_t interval_kind_count;
    uint32_t interval_repeat_count;
    uint32_t interval_row_count;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t sample_function_address;
    uint32_t busy_loop_address;
    uint32_t busy_iterations[2];
    uint32_t delay_microseconds[2];
    int32_t host0_open_result;
    int32_t host0_write_result;
    int32_t host0_close_result;
    uint32_t entry_status;
    uint32_t entry_cause;
    uint32_t entry_interrupt_latch;
    uint32_t final_status;
    uint32_t final_cause;
    uint32_t final_interrupt_latch;
    uint32_t reserved[8];
    SystemTimeRateRow rows[INTERVAL_ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
    uint32_t structural_checksum;
} SystemTimeRateRecord;

_Static_assert(sizeof(SystemTimeDirectSample) == 24, "direct sample layout changed");
_Static_assert(sizeof(SystemTimeRateRow) == 112, "rate row layout changed");
_Static_assert(sizeof(SystemTimeRateRecord) == RECORD_SIZE_BYTES, "record layout changed");
_Static_assert(offsetof(SystemTimeRateRecord, structural_checksum) == STRUCTURAL_CHECKSUM_OFFSET,
               "checksum offset changed");
_Static_assert(offsetof(SystemTimeRateRow, direct_before) == 32, "direct_before offset changed");
_Static_assert(offsetof(SystemTimeRateRow, direct_after) == 60, "direct_after offset changed");

extern void psprecomp_systemtime_direct_sample(SystemTimeDirectSample *sample);
extern void psprecomp_systemtime_busy_loop(uint32_t iterations);

static SystemTimeRateRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source, uint32_t size) {
    uint32_t index;
    for (index = 0; index < size; ++index) destination[index] = source[index];
}

static void clear_record(void) {
    uint32_t *words = (uint32_t *)&record;
    uint32_t index;
    for (index = 0; index < sizeof(record) / sizeof(uint32_t); ++index) words[index] = 0u;
}

static uint32_t low32(uint64_t value) { return (uint32_t)value; }
static uint32_t high32(uint64_t value) { return (uint32_t)(value >> 32); }

static uint32_t read_status(void) { uint32_t value; __asm__ volatile("mfc0 %0, $12" : "=r"(value)); return value; }
static uint32_t read_cause(void) { uint32_t value; __asm__ volatile("mfc0 %0, $13" : "=r"(value)); return value; }
static uint32_t read_interrupt_latch(void) { uint32_t value; __asm__ volatile("mfic %0, $0" : "=r"(value)); return value; }

static uint32_t structural_checksum(const SystemTimeRateRecord *value) {
    const unsigned char *bytes = (const unsigned char *)value;
    uint32_t hash = 2166136261u;
    uint32_t index;
    for (index = 0; index < sizeof(*value); ++index) {
        unsigned char byte = (index >= STRUCTURAL_CHECKSUM_OFFSET &&
                              index < STRUCTURAL_CHECKSUM_OFFSET + 4u) ? 0u : bytes[index];
        hash ^= byte;
        hash *= 16777619u;
    }
    return hash;
}

static void initialize_record(void) {
    static const unsigned char magic[8] = {'P','S','P','S','T','R','0','2'};
    static const unsigned char source_hash[65] = PSPRECOMP_SYSTEMTIME_READ_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] = PSPRECOMP_SYSTEMTIME_READ_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] = PSPRECOMP_SYSTEMTIME_READ_TRACE_PROFILE_SHA256;
    clear_record();
    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 2u;
    record.payload_version = PSPRECOMP_SYSTEMTIME_READ_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64u);
    copy_bytes(record.sequence_words_sha256, sequence_hash, 64u);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start);
    record.read_address = SYSTEMTIME_READ_ADDRESS;
    record.cpu_freq_start_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    record.bus_freq_start_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    record.interval_kind_count = INTERVAL_KIND_COUNT;
    record.interval_repeat_count = INTERVAL_REPEAT_COUNT;
    record.interval_row_count = INTERVAL_ROW_COUNT;
    record.completed_rows = 0u;
    record.fatal_stage = 0u;
    record.sample_function_address = (uint32_t)(uintptr_t)psprecomp_systemtime_direct_sample;
    record.busy_loop_address = (uint32_t)(uintptr_t)psprecomp_systemtime_busy_loop;
    record.busy_iterations[0] = BUSY_ITERATION_SMALL;
    record.busy_iterations[1] = BUSY_ITERATION_LARGE;
    record.delay_microseconds[0] = DELAY_US_SMALL;
    record.delay_microseconds[1] = DELAY_US_LARGE;
    record.host0_open_result = RESULT_UNATTEMPTED;
    record.host0_write_result = RESULT_UNATTEMPTED;
    record.host0_close_result = RESULT_UNATTEMPTED;
    record.entry_status = read_status();
    record.entry_cause = read_cause();
    record.entry_interrupt_latch = read_interrupt_latch();
    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;
}

static uint32_t parameter_for_kind(uint32_t kind) {
    if (kind == INTERVAL_BUSY_1000 || kind == INTERVAL_DELAY_1000) return 1000u;
    return 10000u;
}

static void run_interval(uint32_t kind, uint32_t repeat, uint32_t ordinal) {
    SystemTimeRateRow *row = &record.rows[ordinal];
    uint64_t api_before;
    uint64_t api_after;
    uint32_t parameter = parameter_for_kind(kind);
    row->kind = kind;
    row->repeat_index = repeat;
    row->execution_ordinal = ordinal;
    row->parameter = parameter;
    row->cpu_freq_before_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    row->bus_freq_before_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    api_before = (uint64_t)sceKernelGetSystemTimeWide();
    row->api_system_before_low = low32(api_before);
    row->api_system_before_high = high32(api_before);
    psprecomp_systemtime_direct_sample(&row->direct_before);
    if (kind == INTERVAL_DELAY_1000 || kind == INTERVAL_DELAY_10000) {
        row->operation_status = sceKernelDelayThread(parameter);
    } else {
        psprecomp_systemtime_busy_loop(parameter);
        row->operation_status = 0;
    }
    psprecomp_systemtime_direct_sample(&row->direct_after);
    api_after = (uint64_t)sceKernelGetSystemTimeWide();
    row->api_system_after_low = low32(api_after);
    row->api_system_after_high = high32(api_after);
    row->cpu_freq_after_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    row->bus_freq_after_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    record.completed_rows = ordinal + 1u;
}

static void run_rows(void) {
    uint32_t repeat;
    uint32_t kind;
    uint32_t ordinal = 0u;
    for (repeat = 0; repeat < INTERVAL_REPEAT_COUNT; ++repeat) {
        for (kind = 0; kind < INTERVAL_KIND_COUNT; ++kind) {
            run_interval(kind, repeat, ordinal);
            ++ordinal;
        }
    }
}

int module_start(SceSize args, void *argp) {
    int descriptor;
    int written;
    int closed;
    (void)args; (void)argp;
    initialize_record();
    if (record.module_uid < 0) {
        record.fatal_stage = FATAL_MODULE_UID;
        record.final_status = read_status();
        record.final_cause = read_cause();
        record.final_interrupt_latch = read_interrupt_latch();
        record.cpu_freq_end_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
        record.bus_freq_end_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
        record.structural_checksum = structural_checksum(&record);
        return record.module_uid;
    }
    run_rows();
    record.final_status = read_status();
    record.final_cause = read_cause();
    record.final_interrupt_latch = read_interrupt_latch();
    record.cpu_freq_end_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    record.bus_freq_end_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    descriptor = sceIoOpen("host0:/psprecomp_systemtime_rate_v2.bin", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    record.host0_open_result = descriptor;
    if (descriptor < 0) {
        record.fatal_stage = FATAL_WRITE_OPEN;
        record.structural_checksum = structural_checksum(&record);
        return descriptor;
    }
    record.structural_checksum = structural_checksum(&record);
    written = sceIoWrite(descriptor, &record, sizeof(record));
    record.host0_write_result = written;
    closed = sceIoClose(descriptor);
    record.host0_close_result = closed;
    if (written != (int)sizeof(record)) {
        record.fatal_stage = FATAL_WRITE_SIZE;
        return written < 0 ? written : -1;
    }
    if (closed < 0) {
        record.fatal_stage = FATAL_WRITE_CLOSE;
        return closed;
    }
    return 0;
}

int module_stop(SceSize args, void *argp) { (void)args; (void)argp; return 0; }
