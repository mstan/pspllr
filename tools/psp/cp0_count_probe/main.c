#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspthreadman.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_cp0_count",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

#define SPACING_COUNT 4u
#define SPACING_REPEAT_COUNT 8u
#define SPACING_ROW_COUNT (SPACING_COUNT * SPACING_REPEAT_COUNT)
#define SANDWICH_KIND_COUNT 3u
#define SANDWICH_REPEAT_COUNT 4u
#define SANDWICH_ROW_COUNT (SANDWICH_KIND_COUNT * SANDWICH_REPEAT_COUNT)
#define INTERVAL_KIND_COUNT 4u
#define INTERVAL_REPEAT_COUNT 4u
#define INTERVAL_ROW_COUNT (INTERVAL_KIND_COUNT * INTERVAL_REPEAT_COUNT)
#define RECORD_END_MAGIC 0x31435443u

#define SANDWICH_KERNEL_COUNT32 0u
#define SANDWICH_KERNEL_COUNT64 1u
#define SANDWICH_SYSTEM_TIME_WIDE 2u
#define INTERVAL_BUSY_1000 0u
#define INTERVAL_BUSY_10000 1u
#define INTERVAL_DELAY_1000 2u
#define INTERVAL_DELAY_10000 3u
#define FATAL_WRITE_OPEN 5u
#define FATAL_WRITE_SIZE 6u
#define FATAL_WRITE_CLOSE 7u

typedef struct Cp0CountSpacingRow {
    uint32_t spacing_nops;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t count0;
    uint32_t count1;
    uint32_t count2;
    uint32_t delta01;
    uint32_t delta12;
} Cp0CountSpacingRow;

typedef struct Cp0CountSandwichRow {
    uint32_t kind;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t raw_before;
    uint32_t value_low;
    uint32_t value_high;
    uint32_t raw_after;
    uint32_t system_time_before_low;
    uint32_t system_time_before_high;
    uint32_t system_time_after_low;
    uint32_t system_time_after_high;
    uint32_t cpu_freq_mhz;
    uint32_t bus_freq_mhz;
    uint32_t status;
} Cp0CountSandwichRow;

typedef struct Cp0CountIntervalRow {
    uint32_t kind;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t parameter;
    uint32_t cpu_freq_before_mhz;
    uint32_t bus_freq_before_mhz;
    uint32_t raw_before;
    uint32_t system_time_before_low;
    uint32_t system_time_before_high;
    uint32_t raw_after;
    uint32_t system_time_after_low;
    uint32_t system_time_after_high;
    uint32_t cpu_freq_after_mhz;
    uint32_t bus_freq_after_mhz;
    uint32_t status;
    uint32_t reserved;
} Cp0CountIntervalRow;

typedef struct Cp0CountRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_words_sha256[64];
    unsigned char trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t cpu_freq_start_mhz;
    uint32_t bus_freq_start_mhz;
    uint32_t cpu_freq_end_mhz;
    uint32_t bus_freq_end_mhz;
    uint32_t spacing_row_count;
    uint32_t sandwich_row_count;
    uint32_t interval_row_count;
    uint32_t completed_spacing_rows;
    uint32_t completed_sandwich_rows;
    uint32_t completed_interval_rows;
    uint32_t fatal_stage;
    uint32_t read_count32_address;
    uint32_t spacing0_address;
    uint32_t spacing1_address;
    uint32_t spacing4_address;
    uint32_t spacing16_address;
    uint32_t busy_loop_address;
    uint32_t spacing_values[SPACING_COUNT];
    uint32_t busy_iterations[2];
    uint32_t delay_microseconds[2];
    uint32_t reserved[16];
    Cp0CountSpacingRow spacing_rows[SPACING_ROW_COUNT];
    Cp0CountSandwichRow sandwich_rows[SANDWICH_ROW_COUNT];
    Cp0CountIntervalRow interval_rows[INTERVAL_ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} Cp0CountRecord;

extern uint32_t psprecomp_cp0_count_read32(void);
extern void psprecomp_cp0_count_spacing0(Cp0CountSpacingRow *row);
extern void psprecomp_cp0_count_spacing1(Cp0CountSpacingRow *row);
extern void psprecomp_cp0_count_spacing4(Cp0CountSpacingRow *row);
extern void psprecomp_cp0_count_spacing16(Cp0CountSpacingRow *row);
extern void psprecomp_cp0_count_busy_loop(Cp0CountIntervalRow *row,
                                          uint32_t iterations);
extern uint32_t sceKernelGetCpuClockCounter(void);
extern uint64_t sceKernelGetCpuClockCounterWide(void);
extern int scePowerGetCpuClockFrequencyInt(void);
extern int scePowerGetBusClockFrequencyInt(void);

static Cp0CountRecord record;

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       uint32_t size)
{
    uint32_t index;
    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

static uint32_t low32(uint64_t value) { return (uint32_t)value; }
static uint32_t high32(uint64_t value) { return (uint32_t)(value >> 32); }


static uint32_t call_spacing(uint32_t spacing, Cp0CountSpacingRow *row)
{
    if (spacing == 0u) {
        psprecomp_cp0_count_spacing0(row);
    } else if (spacing == 1u) {
        psprecomp_cp0_count_spacing1(row);
    } else if (spacing == 4u) {
        psprecomp_cp0_count_spacing4(row);
    } else {
        psprecomp_cp0_count_spacing16(row);
    }
    return row->delta12;
}

static void run_spacing_rows(void)
{
    static const uint32_t spacings[SPACING_COUNT] = {0u, 1u, 4u, 16u};
    uint32_t repeat;
    uint32_t index;
    uint32_t ordinal = 0u;
    for (repeat = 0; repeat < SPACING_REPEAT_COUNT; ++repeat) {
        for (index = 0; index < SPACING_COUNT; ++index) {
            Cp0CountSpacingRow *row = &record.spacing_rows[ordinal];
            row->spacing_nops = spacings[index];
            row->repeat_index = repeat;
            row->execution_ordinal = ordinal;
            (void)call_spacing(spacings[index], row);
            ++ordinal;
            record.completed_spacing_rows = ordinal;
        }
    }
}

static void run_sandwich_rows(void)
{
    uint32_t repeat;
    uint32_t kind;
    uint32_t ordinal = 0u;
    for (repeat = 0; repeat < SANDWICH_REPEAT_COUNT; ++repeat) {
        for (kind = 0; kind < SANDWICH_KIND_COUNT; ++kind) {
            Cp0CountSandwichRow *row = &record.sandwich_rows[ordinal];
            uint64_t value = 0u;
            uint64_t system_before;
            uint64_t system_after;
            row->kind = kind;
            row->repeat_index = repeat;
            row->execution_ordinal = ordinal;
            row->cpu_freq_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
            row->bus_freq_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
            system_before = (uint64_t)sceKernelGetSystemTimeWide();
            row->raw_before = psprecomp_cp0_count_read32();
            if (kind == SANDWICH_KERNEL_COUNT32) {
                value = (uint64_t)sceKernelGetCpuClockCounter();
            } else if (kind == SANDWICH_KERNEL_COUNT64) {
                value = sceKernelGetCpuClockCounterWide();
            } else {
                value = (uint64_t)sceKernelGetSystemTimeWide();
            }
            row->raw_after = psprecomp_cp0_count_read32();
            system_after = (uint64_t)sceKernelGetSystemTimeWide();
            row->value_low = low32(value);
            row->value_high = high32(value);
            row->system_time_before_low = low32(system_before);
            row->system_time_before_high = high32(system_before);
            row->system_time_after_low = low32(system_after);
            row->system_time_after_high = high32(system_after);
            row->status = 0u;
            ++ordinal;
            record.completed_sandwich_rows = ordinal;
        }
    }
}

static uint32_t interval_parameter(uint32_t kind)
{
    if (kind == INTERVAL_BUSY_1000 || kind == INTERVAL_DELAY_1000) return 1000u;
    return 10000u;
}

static void run_interval_rows(void)
{
    uint32_t repeat;
    uint32_t kind;
    uint32_t ordinal = 0u;
    for (repeat = 0; repeat < INTERVAL_REPEAT_COUNT; ++repeat) {
        for (kind = 0; kind < INTERVAL_KIND_COUNT; ++kind) {
            Cp0CountIntervalRow *row = &record.interval_rows[ordinal];
            uint32_t parameter = interval_parameter(kind);
            uint64_t system_before;
            uint64_t system_after;
            row->kind = kind;
            row->repeat_index = repeat;
            row->execution_ordinal = ordinal;
            row->parameter = parameter;
            row->cpu_freq_before_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
            row->bus_freq_before_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
            system_before = (uint64_t)sceKernelGetSystemTimeWide();
            row->raw_before = psprecomp_cp0_count_read32();
            if (kind == INTERVAL_BUSY_1000 || kind == INTERVAL_BUSY_10000) {
                psprecomp_cp0_count_busy_loop(row, parameter);
                row->status = 0u;
            } else {
                row->status = (uint32_t)sceKernelDelayThread(parameter);
                row->raw_after = psprecomp_cp0_count_read32();
            }
            system_after = (uint64_t)sceKernelGetSystemTimeWide();
            row->system_time_before_low = low32(system_before);
            row->system_time_before_high = high32(system_before);
            row->system_time_after_low = low32(system_after);
            row->system_time_after_high = high32(system_after);
            row->cpu_freq_after_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
            row->bus_freq_after_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
            ++ordinal;
            record.completed_interval_rows = ordinal;
        }
    }
}

int module_start(SceSize args, void *argp)
{
    int descriptor;
    int written;
    int closed;
    static const uint32_t spacings[SPACING_COUNT] = {0u, 1u, 4u, 16u};
    static const uint32_t busy_iterations[2] = {1000u, 10000u};
    static const uint32_t delay_microseconds[2] = {1000u, 10000u};
    (void)args;
    (void)argp;

    copy_bytes(record.magic, (const unsigned char *)"PSPCNT01", 8u);
    record.schema_version = 1u;
    record.payload_version = PSPRECOMP_CP0_COUNT_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256,
               (const unsigned char *)PSPRECOMP_CP0_COUNT_SOURCE_BUNDLE_SHA256, 64u);
    copy_bytes(record.sequence_words_sha256,
               (const unsigned char *)PSPRECOMP_CP0_COUNT_SEQUENCE_WORDS_SHA256, 64u);
    copy_bytes(record.trace_profile_sha256,
               (const unsigned char *)PSPRECOMP_CP0_COUNT_TRACE_PROFILE_SHA256, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((void *)(uintptr_t)&module_start);
    record.cpu_freq_start_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    record.bus_freq_start_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    record.spacing_row_count = SPACING_ROW_COUNT;
    record.sandwich_row_count = SANDWICH_ROW_COUNT;
    record.interval_row_count = INTERVAL_ROW_COUNT;
    record.completed_spacing_rows = 0u;
    record.completed_sandwich_rows = 0u;
    record.completed_interval_rows = 0u;
    record.fatal_stage = 0u;
    record.read_count32_address = (uint32_t)(uintptr_t)psprecomp_cp0_count_read32;
    record.spacing0_address = (uint32_t)(uintptr_t)psprecomp_cp0_count_spacing0;
    record.spacing1_address = (uint32_t)(uintptr_t)psprecomp_cp0_count_spacing1;
    record.spacing4_address = (uint32_t)(uintptr_t)psprecomp_cp0_count_spacing4;
    record.spacing16_address = (uint32_t)(uintptr_t)psprecomp_cp0_count_spacing16;
    record.busy_loop_address = (uint32_t)(uintptr_t)psprecomp_cp0_count_busy_loop;
    copy_bytes((unsigned char *)record.spacing_values,
               (const unsigned char *)spacings, sizeof(spacings));
    copy_bytes((unsigned char *)record.busy_iterations,
               (const unsigned char *)busy_iterations, sizeof(busy_iterations));
    copy_bytes((unsigned char *)record.delay_microseconds,
               (const unsigned char *)delay_microseconds, sizeof(delay_microseconds));

    run_spacing_rows();
    run_sandwich_rows();
    run_interval_rows();
    record.cpu_freq_end_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    record.bus_freq_end_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;

    descriptor = sceIoOpen("host0:/psprecomp_cp0_count_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) {
        record.fatal_stage = FATAL_WRITE_OPEN;
        return descriptor;
    }
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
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

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
