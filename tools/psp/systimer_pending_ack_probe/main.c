#include <stdint.h>
#include <stddef.h>

#ifdef PSPRECOMP_SYSTIMER_PENDING_ACK_HOST_TEST
typedef unsigned int SceSize;
#define PSP_MODULE_KERNEL 0x1000
#define PSP_MODULE_SINGLE_LOAD 0x0002
#define PSP_MODULE_SINGLE_START 0x0004
#define PSP_O_WRONLY 0x0001
#define PSP_O_CREAT 0x0200
#define PSP_O_EXCL 0x0800
#define PSP_MODULE_INFO(name, attributes, major, minor)
#else
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#endif

#include "build_id.h"

typedef int32_t (*PsprecompSTimerCallback)(int32_t timer_id, uint32_t count, void *common, uint32_t unknown);

extern int32_t sceSTimerAlloc(void);
extern int32_t sceSTimerFree(int32_t timer_id);
extern int32_t sceSTimerStartCount(int32_t timer_id);
extern int32_t sceSTimerStopCount(int32_t timer_id);
extern int32_t sceSTimerSetHandler(int32_t timer_id, int32_t compare_value, PsprecompSTimerCallback callback, void *common);
extern int sceIoOpen(const char *file, int flags, int mode);
extern int sceIoWrite(int descriptor, const void *data, unsigned int size);
extern int sceIoClose(int descriptor);
extern int sceKernelGetModuleIdByAddress(const void *address);
extern unsigned int sceKernelCpuSuspendIntr(void);
extern void sceKernelCpuResumeIntr(unsigned int intr);

PSP_MODULE_INFO("pspstpendack", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START, 2, 0);

#define COMPARE_VALUE 65535u
#define EXPECTED_TIMER_INDEX 1u
#define LOOP_LIMIT 1000000u
#define COUNT_LIMIT 1000000u
#define POST_RESTORE_WAIT_ITERATIONS 2000000u
#define SYSTIMER1_PENDING_BIT 0x00010000u
#define RECORD_END_MAGIC 0x32415053u
#define RESULT_UNATTEMPTED ((int32_t)0x80000000u)
#define MODULE_STOP_REFUSE ((int32_t)-1)
#define RECORD_SIZE_BYTES 808u
#define STRUCTURAL_CHECKSUM_OFFSET 796u

#ifndef PSPRECOMP_SYSTIMER_PENDING_ACK_WAIT_HOOK
#define PSPRECOMP_SYSTIMER_PENDING_ACK_WAIT_HOOK() ((void)0)
#endif

enum Phase {
    PHASE_UNSTARTED = 0u,
    PHASE_INITIALIZED = 1u,
    PHASE_ALLOC_ATTEMPTED = 2u,
    PHASE_ALLOCATED = 3u,
    PHASE_CONFIGURED = 4u,
    PHASE_IRQ_SUSPENDED = 5u,
    PHASE_STARTED = 6u,
    PHASE_POLLED = 7u,
    PHASE_ACK_TESTED = 8u,
    PHASE_IRQ_RESTORED = 9u,
    PHASE_CLEANED = 10u,
    PHASE_RECORD_READY = 11u,
};

enum FailureStage {
    FAILURE_NONE = 0u,
    FAILURE_MODULE_UID = 1u,
    FAILURE_ALLOC = 2u,
    FAILURE_UNEXPECTED_TIMER_INDEX = 3u,
    FAILURE_SET_HANDLER = 4u,
    FAILURE_CPU_SUSPEND = 5u,
    FAILURE_START = 6u,
    FAILURE_PENDING_TIMEOUT = 7u,
    FAILURE_CLEANUP_CLEAR_HANDLER = 8u,
    FAILURE_CLEANUP_STOP = 9u,
    FAILURE_CLEANUP_FREE = 10u,
    FAILURE_IRQ_RESTORE = 11u,
    FAILURE_STALE_PENDING = 12u,
    FAILURE_EARLY_CALLBACK = 13u,
};

enum CleanupBits {
    CLEANUP_CLEAR_HANDLER = 1u,
    CLEANUP_STOP = 2u,
    CLEANUP_FREE = 4u,
};

enum PollExitReason {
    POLL_NONE = 0u,
    POLL_PENDING = 1u,
    POLL_COUNT_LIMIT = 2u,
    POLL_LOOP_LIMIT = 3u,
};

typedef struct IntcSnapshot {
    uint32_t count_before;
    uint32_t status;
    uint32_t cause;
    uint32_t interrupt_latch;
    uint32_t bank0_pending_004;
    uint32_t bank0_enabled_008;
    uint32_t count_after;
} IntcSnapshot;

typedef struct TimerRead {
    uint32_t count_before;
    uint32_t value;
    uint32_t count_after;
} TimerRead;

typedef struct PollResult {
    uint32_t count_start;
    uint32_t count_end;
    uint32_t iterations;
    uint32_t pending_seen;
    uint32_t last_bank0_pending_004;
    uint32_t exit_reason;
} PollResult;

typedef struct SystimerPendingAckRecord {
    unsigned char magic[8];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[64];
    unsigned char import_map_sha256[64];
    unsigned char trace_profile_sha256[64];

    int32_t module_uid;
    uint32_t record_address;
    int32_t allocation_result;
    int32_t timer_id;
    uint32_t timer_index;
    uint32_t compare_value;
    uint32_t loop_limit;
    uint32_t count_limit;
    uint32_t post_restore_wait_iterations;
    int32_t set_handler_result;
    int32_t cpu_suspend_token;
    int32_t start_result;

    uint32_t cpu_suspend_attempted;
    uint32_t cpu_suspend_latch_matches_pre_start;
    uint32_t cpu_suspend_latch_observed_zero;
    uint32_t cpu_restore_attempted;
    uint32_t cpu_restore_completed;
    uint32_t cpu_restore_latch_matches_token;

    uint32_t callback_count;
    uint32_t callback_count_before_suspend;
    uint32_t callback_count_at_pending;
    uint32_t callback_count_before_restore;
    int32_t callback_timer_id;
    uint32_t callback_timer_count;
    uint32_t callback_common;
    uint32_t callback_unknown;

    IntcSnapshot entry_snapshot;
    IntcSnapshot pre_start_snapshot;
    IntcSnapshot after_suspend_snapshot;
    IntcSnapshot pending_snapshot;
    IntcSnapshot before_base_read_snapshot;
    TimerRead base_read;
    IntcSnapshot after_base_read_snapshot;
    IntcSnapshot before_data_read_snapshot;
    TimerRead data_read;
    IntcSnapshot after_data_read_snapshot;
    IntcSnapshot before_restore_snapshot;
    IntcSnapshot after_restore_snapshot;
    IntcSnapshot callback_snapshot;
    IntcSnapshot post_restore_snapshot;
    PollResult poll;

    uint32_t base_read_attempted;
    uint32_t data_read_attempted;
    uint32_t data_read_skipped_not_pending_after_base;
    int32_t cleanup_clear_handler_result;
    int32_t cleanup_stop_result;
    int32_t cleanup_free_result;
    uint32_t cleanup_attempted;
    uint32_t cleanup_succeeded;
    uint32_t completed_phase;
    uint32_t first_failure_stage;
    int32_t first_failure_result;
    uint32_t output_open_attempted;
    int32_t output_open_result;

    uint32_t stale_pending_refused;
    uint32_t early_callback_refused;
    uint32_t pending_claim_disqualified;
    uint32_t reserved_reason;
    uint32_t reserved[8];
    uint32_t structural_checksum;
    uint32_t record_size;
    uint32_t end_magic;
} SystimerPendingAckRecord;

_Static_assert(sizeof(IntcSnapshot) == 28, "snapshot layout changed");
_Static_assert(sizeof(TimerRead) == 12, "timer read layout changed");
_Static_assert(sizeof(PollResult) == 24, "poll layout changed");
_Static_assert(sizeof(SystimerPendingAckRecord) == RECORD_SIZE_BYTES, "record layout changed");
_Static_assert(offsetof(SystimerPendingAckRecord, structural_checksum) == STRUCTURAL_CHECKSUM_OFFSET, "checksum offset changed");

int module_start(SceSize args, void *argp);
extern void psprecomp_capture_intc_snapshot(volatile IntcSnapshot *destination);
extern void psprecomp_read_timer1_base_once(volatile TimerRead *destination);
extern void psprecomp_read_timer1_data_once(volatile TimerRead *destination);
extern void psprecomp_poll_systimer1_pending(volatile PollResult *destination, uint32_t loop_limit, uint32_t count_limit);

static volatile SystimerPendingAckRecord record;
static volatile int32_t lifetime_retained_timer_id = RESULT_UNATTEMPTED;
static volatile uint32_t lifetime_handler_registered = 0u;
static volatile uint32_t lifetime_cleanup_failed = 0u;
static volatile uint32_t lifetime_output_failed = 0u;
static volatile uint32_t lifetime_irq_suspended = 0u;
static volatile uint32_t lifetime_irq_restore_failed = 0u;
static volatile uint32_t lifetime_unload_permitted = 0u;
static volatile uint32_t lifetime_restore_attempted = 0u;
static volatile uint32_t lifetime_host_io_skipped = 0u;

static void copy_bytes(volatile unsigned char *dst, const unsigned char *src, uint32_t n)
{
    uint32_t i;
    for (i = 0u; i < n; ++i) {
        dst[i] = src[i];
    }
}

static void clear_record(void)
{
    volatile uint32_t *words = (volatile uint32_t *)&record;
    uint32_t i;
    for (i = 0u; i < sizeof(record) / 4u; ++i) {
        words[i] = 0u;
    }
}

static uint32_t structural_checksum(const volatile SystimerPendingAckRecord *value)
{
    const volatile unsigned char *bytes = (const volatile unsigned char *)value;
    uint32_t h = 2166136261u;
    uint32_t i;

    for (i = 0u; i < sizeof(*value); ++i) {
        unsigned char c = (i >= STRUCTURAL_CHECKSUM_OFFSET && i < STRUCTURAL_CHECKSUM_OFFSET + 4u) ? 0u : bytes[i];
        h ^= c;
        h *= 16777619u;
    }

    return h;
}

static void note_first_failure(uint32_t stage, int32_t result)
{
    if (record.first_failure_stage == FAILURE_NONE) {
        record.first_failure_stage = stage;
        record.first_failure_result = result;
    }
}

static uint32_t pending_bit(uint32_t pending)
{
    return (pending & SYSTIMER1_PENDING_BIT) != 0u;
}

static void reset_lifetime_state(void)
{
    lifetime_retained_timer_id = RESULT_UNATTEMPTED;
    lifetime_handler_registered = 0u;
    lifetime_cleanup_failed = 0u;
    lifetime_output_failed = 0u;
    lifetime_irq_suspended = 0u;
    lifetime_irq_restore_failed = 0u;
    lifetime_unload_permitted = 0u;
    lifetime_restore_attempted = 0u;
    lifetime_host_io_skipped = 0u;
}

static void update_unload_permission(int32_t output_result)
{
    if (output_result != 0) {
        lifetime_output_failed = 1u;
    }

    lifetime_unload_permitted =
        lifetime_output_failed == 0u &&
        lifetime_cleanup_failed == 0u &&
        lifetime_irq_restore_failed == 0u &&
        lifetime_handler_registered == 0u &&
        lifetime_retained_timer_id == RESULT_UNATTEMPTED &&
        lifetime_irq_suspended == 0u;
}

static int32_t timer_callback(int32_t timer_id, uint32_t count, void *common, uint32_t unknown)
{
    uint32_t seen = record.callback_count;

    if (seen == 0u) {
        record.callback_timer_id = timer_id;
        record.callback_timer_count = count;
        record.callback_common = (uint32_t)(uintptr_t)common;
        record.callback_unknown = unknown;
        psprecomp_capture_intc_snapshot(&record.callback_snapshot);
    }

    record.callback_count = seen + 1u;
    return 0;
}

static void initialize_record(void)
{
    static const unsigned char magic[8] = {'P', 'S', 'P', 'S', 'P', 'A', '0', '2'};
    static const unsigned char source_hash[65] = PSPRECOMP_SYSTIMER_PENDING_ACK_SOURCE_BUNDLE_SHA256;
    static const unsigned char import_hash[65] = PSPRECOMP_SYSTIMER_PENDING_ACK_IMPORT_MAP_SHA256;
    static const unsigned char profile_hash[65] = PSPRECOMP_SYSTIMER_PENDING_ACK_TRACE_PROFILE_SHA256;

    clear_record();
    copy_bytes(record.magic, magic, 8u);
    record.schema_version = 2u;
    record.payload_version = PSPRECOMP_SYSTIMER_PENDING_ACK_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64u);
    copy_bytes(record.import_map_sha256, import_hash, 64u);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64u);

    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start);
    record.record_address = (uint32_t)(uintptr_t)&record;
    record.allocation_result = RESULT_UNATTEMPTED;
    record.timer_id = RESULT_UNATTEMPTED;
    record.timer_index = 0xffffffffu;
    record.compare_value = COMPARE_VALUE;
    record.loop_limit = LOOP_LIMIT;
    record.count_limit = COUNT_LIMIT;
    record.post_restore_wait_iterations = POST_RESTORE_WAIT_ITERATIONS;
    record.set_handler_result = RESULT_UNATTEMPTED;
    record.cpu_suspend_token = RESULT_UNATTEMPTED;
    record.start_result = RESULT_UNATTEMPTED;
    record.callback_timer_id = RESULT_UNATTEMPTED;
    record.cleanup_clear_handler_result = RESULT_UNATTEMPTED;
    record.cleanup_stop_result = RESULT_UNATTEMPTED;
    record.cleanup_free_result = RESULT_UNATTEMPTED;
    record.output_open_result = RESULT_UNATTEMPTED;
    record.completed_phase = PHASE_INITIALIZED;
    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;

    psprecomp_capture_intc_snapshot(&record.entry_snapshot);
}

static void restore_cpu_latch_if_needed(void)
{
    if (lifetime_irq_suspended != 0u && lifetime_restore_attempted == 0u) {
        uint32_t expected_latch = (uint32_t)record.cpu_suspend_token;

        record.callback_count_before_restore = record.callback_count;
        psprecomp_capture_intc_snapshot(&record.before_restore_snapshot);
        record.cpu_restore_attempted = 1u;
        lifetime_restore_attempted = 1u;
        sceKernelCpuResumeIntr((unsigned int)record.cpu_suspend_token);
        psprecomp_capture_intc_snapshot(&record.after_restore_snapshot);

        if (record.after_restore_snapshot.interrupt_latch == expected_latch) {
            record.cpu_restore_completed = 1u;
            record.cpu_restore_latch_matches_token = 1u;
            lifetime_irq_suspended = 0u;
            record.completed_phase = PHASE_IRQ_RESTORED;
        } else {
            lifetime_irq_restore_failed = 1u;
            lifetime_host_io_skipped = 1u;
            note_first_failure(FAILURE_IRQ_RESTORE, (int32_t)record.after_restore_snapshot.interrupt_latch);
        }
    }
}

static void cleanup_timer(void)
{
    record.cleanup_attempted |= CLEANUP_CLEAR_HANDLER;
    record.cleanup_clear_handler_result = sceSTimerSetHandler(record.timer_id, 0, (PsprecompSTimerCallback)0, (void *)0);
    if (record.cleanup_clear_handler_result == 0) {
        record.cleanup_succeeded |= CLEANUP_CLEAR_HANDLER;
        lifetime_handler_registered = 0u;
    } else {
        lifetime_cleanup_failed = 1u;
        note_first_failure(FAILURE_CLEANUP_CLEAR_HANDLER, record.cleanup_clear_handler_result);
    }

    record.cleanup_attempted |= CLEANUP_STOP;
    record.cleanup_stop_result = sceSTimerStopCount(record.timer_id);
    if (record.cleanup_stop_result == 0) {
        record.cleanup_succeeded |= CLEANUP_STOP;
    } else {
        lifetime_cleanup_failed = 1u;
        note_first_failure(FAILURE_CLEANUP_STOP, record.cleanup_stop_result);
    }

    record.cleanup_attempted |= CLEANUP_FREE;
    record.cleanup_free_result = sceSTimerFree(record.timer_id);
    if (record.cleanup_free_result == 0) {
        record.cleanup_succeeded |= CLEANUP_FREE;
        lifetime_retained_timer_id = RESULT_UNATTEMPTED;
        lifetime_handler_registered = 0u;
    } else {
        lifetime_cleanup_failed = 1u;
        note_first_failure(FAILURE_CLEANUP_FREE, record.cleanup_free_result);
    }

    record.completed_phase = PHASE_CLEANED;
}

static void finalize_record_in_ram(void)
{
    record.completed_phase = PHASE_RECORD_READY;
    record.structural_checksum = structural_checksum(&record);
}

static int32_t finalize_and_write_record(void)
{
    volatile IntcSnapshot output_snapshot;
    int descriptor;
    int write_result;
    int close_result;

    finalize_record_in_ram();
    psprecomp_capture_intc_snapshot(&output_snapshot);
    if (output_snapshot.interrupt_latch != 1u) {
        lifetime_host_io_skipped = 1u;
        lifetime_output_failed = 1u;
        return 0;
    }

    record.output_open_attempted = 1u;
    descriptor = sceIoOpen("host0:/psprecomp_systimer1_pending_ack_v2.bin", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    record.output_open_result = descriptor;
    // The serialized open fields are part of the checksum. Freeze them before
    // hashing the actual record passed to sceIoWrite, including failed opens.
    finalize_record_in_ram();
    if (descriptor < 0) {
        return descriptor;
    }

    write_result = sceIoWrite(descriptor, (const void *)&record, sizeof(record));
    if (write_result != (int)sizeof(record)) {
        (void)sceIoClose(descriptor);
        return write_result < 0 ? write_result : -1;
    }

    close_result = sceIoClose(descriptor);
    return close_result < 0 ? close_result : 0;
}

static void refuse_stale_pending(void)
{
    record.stale_pending_refused = 1u;
    record.pending_claim_disqualified = 1u;
    note_first_failure(FAILURE_STALE_PENDING, (int32_t)record.pre_start_snapshot.bank0_pending_004);
}

static void refuse_early_callback(uint32_t stage_count)
{
    record.early_callback_refused = 1u;
    record.pending_claim_disqualified = 1u;
    note_first_failure(FAILURE_EARLY_CALLBACK, (int32_t)stage_count);
}

int module_start(SceSize args, void *argp)
{
    uint32_t spin;
    int32_t output_result;

    (void)args;
    (void)argp;

    initialize_record();
    reset_lifetime_state();

    if (record.module_uid < 0) {
        note_first_failure(FAILURE_MODULE_UID, record.module_uid);
        output_result = finalize_and_write_record();
        update_unload_permission(output_result);
        return output_result != 0 ? output_result : record.module_uid;
    }

    record.allocation_result = sceSTimerAlloc();
    record.completed_phase = PHASE_ALLOC_ATTEMPTED;
    if (record.allocation_result < 0) {
        note_first_failure(FAILURE_ALLOC, record.allocation_result);
        goto finish;
    }

    record.timer_id = record.allocation_result;
    lifetime_retained_timer_id = record.timer_id;
    record.completed_phase = PHASE_ALLOCATED;
    record.timer_index = (uint32_t)record.timer_id & 3u;
    if (record.timer_index != EXPECTED_TIMER_INDEX) {
        note_first_failure(FAILURE_UNEXPECTED_TIMER_INDEX, record.timer_id);
        goto cleanup;
    }

    record.set_handler_result = sceSTimerSetHandler(record.timer_id, (int32_t)COMPARE_VALUE, timer_callback, (void *)&record);
    if (record.set_handler_result != 0) {
        note_first_failure(FAILURE_SET_HANDLER, record.set_handler_result);
        goto cleanup;
    }

    lifetime_handler_registered = 1u;
    record.completed_phase = PHASE_CONFIGURED;
    psprecomp_capture_intc_snapshot(&record.pre_start_snapshot);
    record.callback_count_before_suspend = record.callback_count;

    if (pending_bit(record.pre_start_snapshot.bank0_pending_004)) {
        refuse_stale_pending();
        goto cleanup;
    }

    if (record.callback_count_before_suspend != 0u) {
        refuse_early_callback(record.callback_count_before_suspend);
        goto cleanup;
    }

    if (record.pre_start_snapshot.interrupt_latch != 1u) {
        record.pending_claim_disqualified = 1u;
        record.reserved_reason = 1u;
        lifetime_host_io_skipped = 1u;
        note_first_failure(FAILURE_CPU_SUSPEND, (int32_t)record.pre_start_snapshot.interrupt_latch);
        goto cleanup;
    }

    record.cpu_suspend_attempted = 1u;
    record.cpu_suspend_token = (int32_t)sceKernelCpuSuspendIntr();
    lifetime_irq_suspended = 1u;
    record.completed_phase = PHASE_IRQ_SUSPENDED;
    psprecomp_capture_intc_snapshot(&record.after_suspend_snapshot);

    if ((uint32_t)record.cpu_suspend_token == record.pre_start_snapshot.interrupt_latch) {
        record.cpu_suspend_latch_matches_pre_start = 1u;
    }

    if (record.after_suspend_snapshot.interrupt_latch == 0u) {
        record.cpu_suspend_latch_observed_zero = 1u;
    }

    if (record.cpu_suspend_latch_matches_pre_start == 0u || record.cpu_suspend_latch_observed_zero == 0u) {
        note_first_failure(FAILURE_CPU_SUSPEND, (int32_t)record.after_suspend_snapshot.interrupt_latch);
        restore_cpu_latch_if_needed();
        goto cleanup;
    }

    record.start_result = sceSTimerStartCount(record.timer_id);
    if (record.start_result != 0) {
        note_first_failure(FAILURE_START, record.start_result);
        restore_cpu_latch_if_needed();
        goto cleanup;
    }

    record.completed_phase = PHASE_STARTED;
    psprecomp_poll_systimer1_pending(&record.poll, LOOP_LIMIT, COUNT_LIMIT);
    record.completed_phase = PHASE_POLLED;
    psprecomp_capture_intc_snapshot(&record.pending_snapshot);
    record.callback_count_at_pending = record.callback_count;

    if (record.callback_count_at_pending != 0u) {
        refuse_early_callback(record.callback_count_at_pending);
    } else if (record.poll.pending_seen == 0u) {
        record.pending_claim_disqualified = 1u;
        note_first_failure(FAILURE_PENDING_TIMEOUT, (int32_t)record.poll.exit_reason);
    } else {
        psprecomp_capture_intc_snapshot(&record.before_base_read_snapshot);
        record.base_read_attempted = 1u;
        psprecomp_read_timer1_base_once(&record.base_read);
        psprecomp_capture_intc_snapshot(&record.after_base_read_snapshot);

        if (pending_bit(record.after_base_read_snapshot.bank0_pending_004)) {
            psprecomp_capture_intc_snapshot(&record.before_data_read_snapshot);
            record.data_read_attempted = 1u;
            psprecomp_read_timer1_data_once(&record.data_read);
            psprecomp_capture_intc_snapshot(&record.after_data_read_snapshot);
        } else {
            record.data_read_skipped_not_pending_after_base = 1u;
        }
    }

    record.completed_phase = PHASE_ACK_TESTED;
    restore_cpu_latch_if_needed();
    if (lifetime_irq_restore_failed != 0u) {
        goto cleanup;
    }

    for (spin = 0u; spin < POST_RESTORE_WAIT_ITERATIONS && record.callback_count == 0u; ++spin) {
        PSPRECOMP_SYSTIMER_PENDING_ACK_WAIT_HOOK();
        __asm__ volatile("" ::: "memory");
    }

    psprecomp_capture_intc_snapshot(&record.post_restore_snapshot);

cleanup:
    restore_cpu_latch_if_needed();
    cleanup_timer();

finish:
    if (lifetime_host_io_skipped != 0u || lifetime_irq_restore_failed != 0u) {
        finalize_record_in_ram();
        lifetime_output_failed = 1u;
        update_unload_permission(0);
        return 0;
    }

    output_result = finalize_and_write_record();
    update_unload_permission(output_result);
    return output_result != 0 ? output_result : 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return lifetime_unload_permitted != 0u ? 0 : MODULE_STOP_REFUSE;
}
