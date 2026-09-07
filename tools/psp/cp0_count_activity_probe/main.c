#include <stdint.h>

#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspthreadman.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_cp0_cntact",
                PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

#define MODE_BASELINE_NO_WORKER 0u
#define MODE_WORKER_ACTIVE 1u
#define MODE_COUNT 2u
#define REPEAT_COUNT 4u
#define ROW_COUNT (MODE_COUNT * REPEAT_COUNT)
#define DELAY_MICROSECONDS 10000u
#define WAIT_TIMEOUT_US 1000000u
#define WORKER_MAX_ITERATIONS 0x01000000u
#define STATUS_NOT_RUN ((int32_t)0x80000001u)
#define RECORD_END_MAGIC 0x31414354u
#define FATAL_BAD_PRIORITY 1u
#define FATAL_CREATE_WORKER 2u
#define FATAL_START_WORKER 3u
#define FATAL_WRITE_OPEN 5u
#define FATAL_WRITE_SIZE 6u
#define FATAL_WRITE_CLOSE 7u
#define FATAL_CLEANUP_INCOMPLETE 8u
#define WORKER_EXIT_STOP 0u
#define WORKER_EXIT_MAX_ITERATIONS 1u

typedef struct WorkerState {
    volatile uint32_t stop;
    volatile uint32_t iterations;
    volatile uint32_t max_iterations;
    volatile uint32_t observed_uid;
    volatile uint32_t observed_priority;
    volatile uint32_t exit_reason;
} WorkerState;

typedef struct Cp0CountActivityLifecycle {
    int32_t parent_thread_uid;
    int32_t parent_priority;
    int32_t requested_worker_priority;
    int32_t worker_thread_uid;
    int32_t worker_observed_uid;
    int32_t worker_observed_priority;
    int32_t worker_start_status;
    int32_t wait_thread_end_status;
    int32_t terminate_thread_status;
    int32_t fallback_wait_thread_end_status;
    int32_t worker_exit_status;
    int32_t delete_thread_status;
    uint32_t final_stop_flag;
    uint32_t final_worker_iterations;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t worker_cleanup_complete;
    uint32_t worker_thread_owned;
    uint32_t worker_max_iterations;
    uint32_t worker_exit_reason;
    uint32_t reserved0;
    uint32_t reserved1;
} Cp0CountActivityLifecycle;

typedef struct Cp0CountActivityRow {
    uint32_t mode;
    uint32_t repeat_index;
    uint32_t execution_ordinal;
    uint32_t delay_microseconds;
    uint32_t raw_before;
    uint32_t system_time_before_low;
    uint32_t system_time_before_high;
    uint32_t worker_iterations_before;
    uint32_t delay_status;
    uint32_t raw_after;
    uint32_t system_time_after_low;
    uint32_t system_time_after_high;
    uint32_t worker_iterations_after;
    uint32_t worker_iteration_delta;
    uint32_t cpu_freq_before_mhz;
    uint32_t bus_freq_before_mhz;
    uint32_t cpu_freq_after_mhz;
    uint32_t bus_freq_after_mhz;
    uint32_t worker_thread_uid;
} Cp0CountActivityRow;

typedef struct Cp0CountActivityRecord {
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
    uint32_t mode_count;
    uint32_t repeat_count;
    uint32_t row_count;
    uint32_t delay_microseconds;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t read_count32_address;
    uint32_t worker_spin_address;
    uint32_t worker_state_address;
    uint32_t row_array_address;
    uint32_t lifecycle_address;
    uint32_t reserved[12];
    Cp0CountActivityLifecycle lifecycle;
    Cp0CountActivityRow rows[ROW_COUNT];
    uint32_t record_size;
    uint32_t end_magic;
} Cp0CountActivityRecord;

_Static_assert(sizeof(WorkerState) == 24, "worker state layout changed");
_Static_assert(sizeof(Cp0CountActivityLifecycle) == 88, "lifecycle layout changed");
_Static_assert(sizeof(Cp0CountActivityRow) == 76, "activity row layout changed");
_Static_assert(sizeof(Cp0CountActivityRecord) == 1024, "activity record layout changed");

extern uint32_t psprecomp_cp0_count_activity_read32(void);
extern uint32_t psprecomp_cp0_count_activity_worker_spin(WorkerState *state);
extern int scePowerGetCpuClockFrequencyInt(void);
extern int scePowerGetBusClockFrequencyInt(void);

static void refresh_lifecycle_worker_observations(void);

static Cp0CountActivityRecord record;
static WorkerState worker_state;
static volatile int32_t owned_worker_uid = STATUS_NOT_RUN;
static volatile uint32_t worker_cleanup_complete = 1u;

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

static void initialize_lifecycle(void)
{
    record.lifecycle.parent_thread_uid = STATUS_NOT_RUN;
    record.lifecycle.parent_priority = STATUS_NOT_RUN;
    record.lifecycle.requested_worker_priority = STATUS_NOT_RUN;
    record.lifecycle.worker_thread_uid = STATUS_NOT_RUN;
    record.lifecycle.worker_observed_uid = STATUS_NOT_RUN;
    record.lifecycle.worker_observed_priority = STATUS_NOT_RUN;
    record.lifecycle.worker_start_status = STATUS_NOT_RUN;
    record.lifecycle.wait_thread_end_status = STATUS_NOT_RUN;
    record.lifecycle.terminate_thread_status = STATUS_NOT_RUN;
    record.lifecycle.fallback_wait_thread_end_status = STATUS_NOT_RUN;
    record.lifecycle.worker_exit_status = STATUS_NOT_RUN;
    record.lifecycle.delete_thread_status = STATUS_NOT_RUN;
    record.lifecycle.final_stop_flag = 0u;
    record.lifecycle.final_worker_iterations = 0u;
    record.lifecycle.completed_rows = 0u;
    record.lifecycle.fatal_stage = 0u;
    record.lifecycle.worker_cleanup_complete = 1u;
    record.lifecycle.worker_thread_owned = 0u;
    record.lifecycle.worker_max_iterations = WORKER_MAX_ITERATIONS;
    record.lifecycle.worker_exit_reason = 0u;
    record.lifecycle.reserved0 = 0u;
    record.lifecycle.reserved1 = 0u;
    worker_state.stop = 0u;
    worker_state.iterations = 0u;
    worker_state.max_iterations = WORKER_MAX_ITERATIONS;
    worker_state.observed_uid = 0u;
    worker_state.observed_priority = 0u;
    worker_state.exit_reason = 0u;
    owned_worker_uid = STATUS_NOT_RUN;
    worker_cleanup_complete = 1u;
}

static int worker_main(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    worker_state.observed_uid = (uint32_t)sceKernelGetThreadId();
    worker_state.observed_priority = (uint32_t)sceKernelGetThreadCurrentPriority();
    worker_state.exit_reason = psprecomp_cp0_count_activity_worker_spin(&worker_state);
    return (int)worker_state.exit_reason;
}

static int create_worker(void)
{
    int parent_priority = sceKernelGetThreadCurrentPriority();
    int worker_priority;
    record.lifecycle.parent_thread_uid = sceKernelGetThreadId();
    record.lifecycle.parent_priority = parent_priority;
    if (parent_priority < 0 || parent_priority >= 0x77) {
        record.lifecycle.fatal_stage = FATAL_BAD_PRIORITY;
        return -1;
    }
    worker_priority = parent_priority + 1;
    record.lifecycle.requested_worker_priority = worker_priority;
    record.lifecycle.worker_thread_uid = sceKernelCreateThread(
        "cp0cntact_worker", worker_main, worker_priority, 0x1000, 0, 0);
    if (record.lifecycle.worker_thread_uid < 0) {
        record.lifecycle.fatal_stage = FATAL_CREATE_WORKER;
        return record.lifecycle.worker_thread_uid;
    }
    owned_worker_uid = record.lifecycle.worker_thread_uid;
    worker_cleanup_complete = 0u;
    record.lifecycle.worker_cleanup_complete = 0u;
    record.lifecycle.worker_thread_owned = 1u;
    record.lifecycle.worker_start_status = sceKernelStartThread(
        record.lifecycle.worker_thread_uid, 0, 0);
    if (record.lifecycle.worker_start_status < 0) {
        record.lifecycle.fatal_stage = FATAL_START_WORKER;
        return record.lifecycle.worker_start_status;
    }
    return 0;
}

static void refresh_lifecycle_worker_observations(void)
{
    record.lifecycle.worker_observed_uid = (int32_t)worker_state.observed_uid;
    record.lifecycle.worker_observed_priority = (int32_t)worker_state.observed_priority;
    record.lifecycle.final_stop_flag = worker_state.stop;
    record.lifecycle.final_worker_iterations = worker_state.iterations;
    record.lifecycle.worker_exit_reason = worker_state.exit_reason;
    record.lifecycle.worker_cleanup_complete = worker_cleanup_complete;
    record.lifecycle.worker_thread_owned = owned_worker_uid >= 0 ? 1u : 0u;
}

static int cleanup_worker(void)
{
    SceUInt timeout;
    int32_t uid = owned_worker_uid;
    int ended = 0;
    int deleted = 0;
    if (uid >= 0 && record.lifecycle.worker_start_status == 0) {
        if (record.lifecycle.worker_exit_status != STATUS_NOT_RUN) {
            ended = 1;
        } else {
            worker_state.stop = 1u;
            timeout = WAIT_TIMEOUT_US;
            record.lifecycle.wait_thread_end_status = sceKernelWaitThreadEnd(uid, &timeout);
            if (record.lifecycle.wait_thread_end_status == 0) {
                ended = 1;
            } else {
                record.lifecycle.terminate_thread_status = sceKernelTerminateThread(uid);
                if (record.lifecycle.terminate_thread_status == 0) {
                    timeout = WAIT_TIMEOUT_US;
                    record.lifecycle.fallback_wait_thread_end_status = sceKernelWaitThreadEnd(uid, &timeout);
                    if (record.lifecycle.fallback_wait_thread_end_status == 0) {
                        ended = 1;
                    }
                }
            }
        }
        if (!ended && worker_state.exit_reason != 0u) {
            worker_state.stop = 1u;
            timeout = WAIT_TIMEOUT_US;
            record.lifecycle.fallback_wait_thread_end_status = sceKernelWaitThreadEnd(uid, &timeout);
            if (record.lifecycle.fallback_wait_thread_end_status == 0) {
                ended = 1;
            }
        }
        if (ended) {
            if (record.lifecycle.worker_exit_status == STATUS_NOT_RUN) {
                record.lifecycle.worker_exit_status = sceKernelGetThreadExitStatus(uid);
            }
            record.lifecycle.delete_thread_status = sceKernelDeleteThread(uid);
            if (record.lifecycle.delete_thread_status == 0) {
                deleted = 1;
            }
        }
    } else if (uid >= 0) {
        record.lifecycle.delete_thread_status = sceKernelDeleteThread(uid);
        if (record.lifecycle.delete_thread_status == 0) {
            deleted = 1;
        } else if (record.lifecycle.worker_start_status == 0) {
            worker_state.stop = 1u;
            if (record.lifecycle.worker_exit_status == STATUS_NOT_RUN) {
                timeout = WAIT_TIMEOUT_US;
                record.lifecycle.fallback_wait_thread_end_status =
                    sceKernelWaitThreadEnd(uid, &timeout);
                if (record.lifecycle.fallback_wait_thread_end_status == 0) {
                    record.lifecycle.worker_exit_status =
                        sceKernelGetThreadExitStatus(uid);
                }
            }
        }
    } else {
        deleted = 1;
    }
    if (deleted) {
        owned_worker_uid = STATUS_NOT_RUN;
        worker_cleanup_complete = 1u;
    } else {
        worker_cleanup_complete = 0u;
        if (record.lifecycle.fatal_stage == 0u) {
            record.lifecycle.fatal_stage = FATAL_CLEANUP_INCOMPLETE;
        }
    }
    refresh_lifecycle_worker_observations();
    return worker_cleanup_complete ? 0 : -1;
}

static int start_return_status(int status)
{
    refresh_lifecycle_worker_observations();
    if (owned_worker_uid >= 0) {
        return 0;
    }
    return status;
}

static void run_delay_row(uint32_t mode, uint32_t repeat, uint32_t ordinal)
{
    Cp0CountActivityRow *row = &record.rows[ordinal];
    uint64_t system_before;
    uint64_t system_after;
    row->mode = mode;
    row->repeat_index = repeat;
    row->execution_ordinal = ordinal;
    row->delay_microseconds = DELAY_MICROSECONDS;
    row->worker_thread_uid = mode == MODE_WORKER_ACTIVE ?
        (uint32_t)record.lifecycle.worker_thread_uid : 0u;
    row->cpu_freq_before_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    row->bus_freq_before_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    row->worker_iterations_before = worker_state.iterations;
    system_before = (uint64_t)sceKernelGetSystemTimeWide();
    row->raw_before = psprecomp_cp0_count_activity_read32();
    row->delay_status = (uint32_t)sceKernelDelayThread(DELAY_MICROSECONDS);
    row->raw_after = psprecomp_cp0_count_activity_read32();
    system_after = (uint64_t)sceKernelGetSystemTimeWide();
    row->worker_iterations_after = worker_state.iterations;
    row->worker_iteration_delta = row->worker_iterations_after - row->worker_iterations_before;
    row->system_time_before_low = low32(system_before);
    row->system_time_before_high = high32(system_before);
    row->system_time_after_low = low32(system_after);
    row->system_time_after_high = high32(system_after);
    row->cpu_freq_after_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    row->bus_freq_after_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    record.completed_rows = ordinal + 1u;
    record.lifecycle.completed_rows = record.completed_rows;
}

int module_start(SceSize args, void *argp)
{
    int descriptor;
    int written;
    int closed;
    uint32_t repeat;
    uint32_t ordinal = 0u;
    (void)args;
    (void)argp;

    initialize_lifecycle();
    copy_bytes(record.magic, (const unsigned char *)"PSPCTA01", 8u);
    record.schema_version = 1u;
    record.payload_version = PSPRECOMP_CP0_COUNT_ACTIVITY_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256,
               (const unsigned char *)PSPRECOMP_CP0_COUNT_ACTIVITY_SOURCE_BUNDLE_SHA256, 64u);
    copy_bytes(record.sequence_words_sha256,
               (const unsigned char *)PSPRECOMP_CP0_COUNT_ACTIVITY_SEQUENCE_WORDS_SHA256, 64u);
    copy_bytes(record.trace_profile_sha256,
               (const unsigned char *)PSPRECOMP_CP0_COUNT_ACTIVITY_TRACE_PROFILE_SHA256, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((void *)(uintptr_t)&module_start);
    record.cpu_freq_start_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    record.bus_freq_start_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    record.mode_count = MODE_COUNT;
    record.repeat_count = REPEAT_COUNT;
    record.row_count = ROW_COUNT;
    record.delay_microseconds = DELAY_MICROSECONDS;
    record.completed_rows = 0u;
    record.fatal_stage = 0u;
    record.read_count32_address = (uint32_t)(uintptr_t)psprecomp_cp0_count_activity_read32;
    record.worker_spin_address = (uint32_t)(uintptr_t)psprecomp_cp0_count_activity_worker_spin;
    record.worker_state_address = (uint32_t)(uintptr_t)&worker_state;
    record.row_array_address = (uint32_t)(uintptr_t)record.rows;
    record.lifecycle_address = (uint32_t)(uintptr_t)&record.lifecycle;

    for (repeat = 0; repeat < REPEAT_COUNT; ++repeat) {
        run_delay_row(MODE_BASELINE_NO_WORKER, repeat, ordinal++);
    }
    if (create_worker() == 0) {
        for (repeat = 0; repeat < REPEAT_COUNT; ++repeat) {
            run_delay_row(MODE_WORKER_ACTIVE, repeat, ordinal++);
        }
    }
    cleanup_worker();
    record.fatal_stage = record.lifecycle.fatal_stage;
    record.cpu_freq_end_mhz = (uint32_t)scePowerGetCpuClockFrequencyInt();
    record.bus_freq_end_mhz = (uint32_t)scePowerGetBusClockFrequencyInt();
    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;

    descriptor = sceIoOpen("host0:/psprecomp_cp0_count_activity_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return start_return_status(descriptor);
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) {
        return start_return_status(written < 0 ? written : -1);
    }
    if (closed < 0) return start_return_status(closed);
    return start_return_status(0);
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    if (owned_worker_uid >= 0) {
        cleanup_worker();
    } else {
        refresh_lifecycle_worker_observations();
    }
    return owned_worker_uid >= 0 ? -1 : 0;
}
