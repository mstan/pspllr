#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>
#include <pspthreadman.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_llsc_xthread",
                PSP_MODULE_USER | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

enum {
    CASE_DIRECT = 0,
    CASE_SYSCALL_ONLY = 1,
    CASE_HANDOFF_CONTROL = 2,
    CASE_WORKER_LOAD = 3,
    CASE_WORKER_SAME_STORE = 4,
    CASE_WORKER_NEAR_STORE = 5,
    CASE_WORKER_FAR_STORE = 6,
    CASE_COUNT = 7,
    REPEAT_COUNT = 32,
    ACTION_CONTROL = 0,
    ACTION_LOAD = 1,
    ACTION_SAME_STORE = 2,
    ACTION_NEAR_STORE = 3,
    ACTION_FAR_STORE = 4,
    ACTION_STOP = 0x7fffffff,
    WAIT_TIMEOUT_US = 5000000,
    STATUS_NOT_RUN = (int)0x80000001U
};

typedef struct __attribute__((packed)) Trial {
    unsigned int ll_value;
    unsigned int sc_result;
    unsigned int target_after;
    unsigned int side_after;
    int operation_status;
    int request_signal_status;
    int worker_wait_status;
    unsigned int worker_generation;
    int done_wait_status;
    int worker_signal_status;
    unsigned int worker_observation;
} Trial;

typedef struct __attribute__((packed)) Lifecycle {
    int parent_thread_uid;
    int worker_observed_uid;
    int parent_priority;
    int worker_priority;
    int request_sema_uid;
    int done_sema_uid;
    int worker_thread_uid;
    int worker_start_status;
    int worker_ready_signal_status;
    int parent_ready_wait_status;
    int stop_request_signal_status;
    int stop_done_wait_status;
    int wait_thread_end_status;
    int terminate_thread_status;
    int fallback_wait_thread_end_status;
    int worker_exit_status;
    int delete_thread_status;
    int delete_request_sema_status;
    int delete_done_sema_status;
    unsigned int completed_trials;
    unsigned int fatal_stage;
} Lifecycle;

typedef struct __attribute__((packed)) LLSCCrossRecord {
    unsigned char magic[8];
    unsigned int schema_version;
    unsigned int payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char sequence_contract_sha256[64];
    unsigned char trace_profile_sha256[64];
    int module_uid;
    unsigned int case_count;
    unsigned int repeat_count;
    unsigned int undefined_mask;
    Lifecycle lifecycle;
    Trial trials[CASE_COUNT][REPEAT_COUNT];
    unsigned int record_size;
    unsigned int end_magic;
} LLSCCrossRecord;

typedef struct WorkerCommand {
    volatile int action;
    volatile unsigned int *target;
    volatile unsigned int value;
    volatile int worker_status;
    volatile int worker_wait_status;
    volatile int worker_signal_status;
    volatile unsigned int generation;
    volatile unsigned int observation;
} WorkerCommand;

_Static_assert(sizeof(Trial) == 44, "cross-thread trial layout changed");
_Static_assert(sizeof(Lifecycle) == 84, "lifecycle layout changed");
_Static_assert(sizeof(LLSCCrossRecord) == 10172,
               "cross-thread record layout changed");

extern void llsc_direct_baseline(Trial *, volatile unsigned int *,
                                 unsigned int, unsigned int);
extern void llsc_syscall_only(Trial *, volatile unsigned int *,
                              unsigned int, unsigned int);
extern void llsc_cross_handoff(Trial *, volatile unsigned int *,
                               unsigned int, unsigned int, unsigned int);
extern unsigned int worker_action_control(volatile unsigned int *,
                                          unsigned int);
extern unsigned int worker_action_load(volatile unsigned int *, unsigned int);
extern unsigned int worker_action_same_store(volatile unsigned int *,
                                              unsigned int);
extern unsigned int worker_action_near_store(volatile unsigned int *,
                                              unsigned int);
extern unsigned int worker_action_far_store(volatile unsigned int *,
                                             unsigned int);

static volatile unsigned int test_memory[2048]
    __attribute__((aligned(4096)));
static LLSCCrossRecord record;
static WorkerCommand command;
static SceUID request_sema;
static SceUID done_sema;

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       unsigned int size)
{
    unsigned int index;
    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

static void initialize_statuses(void)
{
    unsigned int trial;
    unsigned int case_index;

    request_sema = -1;
    done_sema = -1;
    record.lifecycle.parent_thread_uid = STATUS_NOT_RUN;
    record.lifecycle.worker_observed_uid = STATUS_NOT_RUN;
    record.lifecycle.parent_priority = STATUS_NOT_RUN;
    record.lifecycle.worker_priority = STATUS_NOT_RUN;
    record.lifecycle.request_sema_uid = STATUS_NOT_RUN;
    record.lifecycle.done_sema_uid = STATUS_NOT_RUN;
    record.lifecycle.worker_thread_uid = STATUS_NOT_RUN;
    record.lifecycle.worker_start_status = STATUS_NOT_RUN;
    record.lifecycle.worker_ready_signal_status = STATUS_NOT_RUN;
    record.lifecycle.parent_ready_wait_status = STATUS_NOT_RUN;
    record.lifecycle.stop_request_signal_status = STATUS_NOT_RUN;
    record.lifecycle.stop_done_wait_status = STATUS_NOT_RUN;
    record.lifecycle.wait_thread_end_status = STATUS_NOT_RUN;
    record.lifecycle.terminate_thread_status = STATUS_NOT_RUN;
    record.lifecycle.fallback_wait_thread_end_status = STATUS_NOT_RUN;
    record.lifecycle.worker_exit_status = STATUS_NOT_RUN;
    record.lifecycle.delete_thread_status = STATUS_NOT_RUN;
    record.lifecycle.delete_request_sema_status = STATUS_NOT_RUN;
    record.lifecycle.delete_done_sema_status = STATUS_NOT_RUN;
    record.lifecycle.completed_trials = 0;
    record.lifecycle.fatal_stage = 0;
    for (case_index = 0; case_index < CASE_COUNT; ++case_index) {
        for (trial = 0; trial < REPEAT_COUNT; ++trial) {
            Trial *out = &record.trials[case_index][trial];
            out->operation_status = STATUS_NOT_RUN;
            out->request_signal_status = STATUS_NOT_RUN;
            out->worker_wait_status = STATUS_NOT_RUN;
            out->worker_generation = 0;
            out->done_wait_status = STATUS_NOT_RUN;
            out->worker_signal_status = STATUS_NOT_RUN;
        }
    }
}

static int worker_main(SceSize args, void *argp)
{
    int status;
    (void)args;
    (void)argp;

    record.lifecycle.worker_observed_uid = sceKernelGetThreadId();
    record.lifecycle.worker_priority = sceKernelGetThreadCurrentPriority();
    record.lifecycle.worker_ready_signal_status =
        sceKernelSignalSema(done_sema, 1);
    if (record.lifecycle.worker_ready_signal_status < 0) {
        return record.lifecycle.worker_ready_signal_status;
    }
    for (;;) {
        unsigned int timeout = WAIT_TIMEOUT_US;
        status = sceKernelWaitSema(request_sema, 1, &timeout);
        command.worker_wait_status = status;
        if (status < 0) {
            return status;
        }
        ++command.generation;
        if (command.action == ACTION_STOP) {
            command.worker_status = 0;
            command.worker_signal_status =
                sceKernelSignalSema(done_sema, 1);
            return command.worker_signal_status;
        }
        command.worker_status = 0;
        command.observation = 0;
        switch (command.action) {
        case ACTION_CONTROL:
            command.observation =
                worker_action_control(command.target, command.value);
            break;
        case ACTION_LOAD:
            command.observation =
                worker_action_load(command.target, command.value);
            break;
        case ACTION_SAME_STORE:
            command.observation =
                worker_action_same_store(command.target, command.value);
            break;
        case ACTION_NEAR_STORE:
            command.observation =
                worker_action_near_store(command.target, command.value);
            break;
        case ACTION_FAR_STORE:
            command.observation =
                worker_action_far_store(command.target, command.value);
            break;
        default:
            command.worker_status = -1;
            break;
        }
        command.worker_signal_status = sceKernelSignalSema(done_sema, 1);
        if (command.worker_signal_status < 0) {
            return command.worker_signal_status;
        }
    }
}

int cross_thread_handoff(Trial *out, int action)
{
    unsigned int timeout = WAIT_TIMEOUT_US;
    int status;

    command.action = action;
    command.worker_status = STATUS_NOT_RUN;
    command.worker_wait_status = STATUS_NOT_RUN;
    command.worker_signal_status = STATUS_NOT_RUN;
    command.observation = 0;
    status = sceKernelSignalSema(request_sema, 1);
    out->request_signal_status = status;
    if (status < 0) {
        out->done_wait_status = STATUS_NOT_RUN;
        out->worker_wait_status = STATUS_NOT_RUN;
        out->worker_generation = 0;
        out->worker_signal_status = STATUS_NOT_RUN;
        out->worker_observation = 0;
        return status;
    }
    status = sceKernelWaitSema(done_sema, 1, &timeout);
    out->done_wait_status = status;
    out->worker_wait_status = command.worker_wait_status;
    out->worker_generation = command.generation;
    out->worker_signal_status = command.worker_signal_status;
    out->worker_observation = command.observation;
    if (status < 0) {
        return status;
    }
    if (command.worker_wait_status < 0) {
        return command.worker_wait_status;
    }
    if (command.worker_signal_status < 0) {
        return command.worker_signal_status;
    }
    return command.worker_status;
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
    unsigned int initial = trial_value(0x11000000U, case_index, trial_index);
    unsigned int sc_value = trial_value(0x22000000U, case_index, trial_index);
    unsigned int side_value = trial_value(0x33000000U, case_index, trial_index);
    unsigned int worker_value =
        trial_value(0x44000000U, case_index, trial_index);
    Trial *out = &record.trials[case_index][trial_index];
    int action = ACTION_CONTROL;

    if (case_index == CASE_WORKER_FAR_STORE) {
        side = &test_memory[1024];
    }
    *target = initial;
    *side = side_value;
    command.target = target;
    command.value = worker_value;

    if (case_index == CASE_DIRECT) {
        llsc_direct_baseline(out, target, side_value, sc_value);
    } else if (case_index == CASE_SYSCALL_ONLY) {
        llsc_syscall_only(out, target, side_value, sc_value);
    } else {
        if (case_index == CASE_WORKER_LOAD) {
            action = ACTION_LOAD;
        } else if (case_index == CASE_WORKER_SAME_STORE) {
            action = ACTION_SAME_STORE;
        } else if (case_index == CASE_WORKER_NEAR_STORE) {
            action = ACTION_NEAR_STORE;
        } else if (case_index == CASE_WORKER_FAR_STORE) {
            action = ACTION_FAR_STORE;
        }
        llsc_cross_handoff(out, target, action, worker_value, sc_value);
    }
    ++record.lifecycle.completed_trials;
}

static void stop_worker_and_cleanup(void)
{
    unsigned int timeout;
    int status;
    int worker_deleted = 0;

    if (record.lifecycle.worker_start_status == 0) {
        command.action = ACTION_STOP;
        status = sceKernelSignalSema(request_sema, 1);
        record.lifecycle.stop_request_signal_status = status;
        if (status == 0) {
            timeout = WAIT_TIMEOUT_US;
            record.lifecycle.stop_done_wait_status =
                sceKernelWaitSema(done_sema, 1, &timeout);
            timeout = WAIT_TIMEOUT_US;
            record.lifecycle.wait_thread_end_status =
                sceKernelWaitThreadEnd(
                    record.lifecycle.worker_thread_uid, &timeout);
        }
        if (record.lifecycle.wait_thread_end_status != 0) {
            record.lifecycle.terminate_thread_status =
                sceKernelTerminateThread(
                    record.lifecycle.worker_thread_uid);
            if (record.lifecycle.terminate_thread_status == 0) {
                timeout = WAIT_TIMEOUT_US;
                record.lifecycle.fallback_wait_thread_end_status =
                    sceKernelWaitThreadEnd(
                        record.lifecycle.worker_thread_uid, &timeout);
            }
        }
        if (record.lifecycle.wait_thread_end_status == 0 ||
                record.lifecycle.fallback_wait_thread_end_status == 0) {
            record.lifecycle.worker_exit_status =
                sceKernelGetThreadExitStatus(
                    record.lifecycle.worker_thread_uid);
            record.lifecycle.delete_thread_status =
                sceKernelDeleteThread(record.lifecycle.worker_thread_uid);
            worker_deleted = record.lifecycle.delete_thread_status == 0;
        }
    } else if (record.lifecycle.worker_thread_uid >= 0) {
        record.lifecycle.delete_thread_status =
            sceKernelDeleteThread(record.lifecycle.worker_thread_uid);
        worker_deleted = record.lifecycle.delete_thread_status == 0;
    } else {
        worker_deleted = 1;
    }

    if (worker_deleted && request_sema >= 0) {
        record.lifecycle.delete_request_sema_status =
            sceKernelDeleteSema(request_sema);
    }
    if (worker_deleted && done_sema >= 0) {
        record.lifecycle.delete_done_sema_status =
            sceKernelDeleteSema(done_sema);
    }
}

int module_start(SceSize args, void *argp)
{
    static const unsigned char magic[8] =
        {'P', 'S', 'P', 'X', 'L', 'S', '0', '1'};
    static const unsigned char source_hash[65] =
        PSPRECOMP_LLSC_XTHREAD_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] =
        PSPRECOMP_LLSC_XTHREAD_SEQUENCE_CONTRACT_SHA256;
    static const unsigned char profile_hash[65] =
        PSPRECOMP_LLSC_XTHREAD_TRACE_PROFILE_SHA256;
    unsigned int trial_index;
    unsigned int order_index;
    unsigned int case_index;
    unsigned int phase = 0;
    int descriptor;
    int written;
    int closed;

    (void)args;
    (void)argp;
    initialize_statuses();
    copy_bytes(record.magic, magic, 8);
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_LLSC_XTHREAD_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64);
    copy_bytes(record.sequence_contract_sha256, sequence_hash, 64);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64);
    record.case_count = CASE_COUNT;
    record.repeat_count = REPEAT_COUNT;
    record.undefined_mask = 0;
    record.module_uid =
        sceKernelGetModuleIdByAddress((const void *)module_start);
    record.lifecycle.parent_thread_uid = sceKernelGetThreadId();
    record.lifecycle.parent_priority = sceKernelGetThreadCurrentPriority();

    descriptor = sceIoOpen("host0:/psprecomp_llsc_xthread_v1.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) {
        return descriptor;
    }
    request_sema = sceKernelCreateSema("llsc_x_req", 0, 0, 1, 0);
    record.lifecycle.request_sema_uid = request_sema;
    done_sema = sceKernelCreateSema("llsc_x_done", 0, 0, 1, 0);
    record.lifecycle.done_sema_uid = done_sema;
    if (request_sema < 0 || done_sema < 0) {
        record.lifecycle.fatal_stage = 1;
    } else {
        if (record.lifecycle.parent_priority < 0x09 ||
                record.lifecycle.parent_priority > 0x77) {
            record.lifecycle.fatal_stage = 2;
        } else {
            record.lifecycle.worker_thread_uid = sceKernelCreateThread(
                "llsc_x_worker", worker_main,
                record.lifecycle.parent_priority - 1, 0x1000, 0, 0);
            if (record.lifecycle.worker_thread_uid < 0) {
                record.lifecycle.fatal_stage = 3;
            } else {
                record.lifecycle.worker_start_status = sceKernelStartThread(
                    record.lifecycle.worker_thread_uid, 0, 0);
                if (record.lifecycle.worker_start_status < 0) {
                    record.lifecycle.fatal_stage = 4;
                } else {
                    unsigned int timeout = WAIT_TIMEOUT_US;
                    record.lifecycle.parent_ready_wait_status =
                        sceKernelWaitSema(done_sema, 1, &timeout);
                    if (record.lifecycle.parent_ready_wait_status < 0 ||
                            record.lifecycle.worker_ready_signal_status < 0 ||
                            record.lifecycle.worker_observed_uid !=
                                record.lifecycle.worker_thread_uid ||
                            record.lifecycle.worker_priority !=
                                record.lifecycle.parent_priority - 1) {
                        record.lifecycle.fatal_stage = 5;
                    }
                }
            }
        }
    }

    if (record.lifecycle.fatal_stage == 0) {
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
    }
    stop_worker_and_cleanup();

    record.record_size = sizeof(record);
    record.end_magic = 0x31444E45U;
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
