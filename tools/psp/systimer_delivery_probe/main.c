#include <stdint.h>
#include <stddef.h>
#ifdef PSPRECOMP_SYSTIMER_DELIVERY_HOST_TEST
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

/* Do not include pspsystimer.h here.  Its legacy declarations and NIDs do
 * not match the 6.60/6.61 SysTimerForKernel module being measured. */
typedef int32_t (*PsprecompSTimerCallback)(
    int32_t timer_id, uint32_t count, void *common, uint32_t unknown);
extern int32_t sceSTimerAlloc(void);
extern int32_t sceSTimerFree(int32_t timer_id);
extern int32_t sceSTimerStartCount(int32_t timer_id);
extern int32_t sceSTimerStopCount(int32_t timer_id);
extern int32_t sceSTimerSetHandler(int32_t timer_id, int32_t compare_value,
                                   PsprecompSTimerCallback callback,
                                   void *common);
extern int sceIoOpen(const char *file, int flags, int mode);
extern int sceIoWrite(int descriptor, const void *data, unsigned int size);
extern int sceIoClose(int descriptor);
extern int sceKernelGetModuleIdByAddress(const void *address);
extern void psprecomp_capture_callback_context(volatile uint32_t *destination);

PSP_MODULE_INFO("psprecomp_stimer", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

#define COMPARE_VALUE 65535u
#define WAIT_ITERATIONS 2000000u
#define EXPECTED_TIMER_INDEX 1u
#define RECORD_END_MAGIC 0x31525453u
#define STRUCTURAL_CHECKSUM_OFFSET 380u
#define RECORD_SIZE_BYTES 392u
#define RESULT_UNATTEMPTED ((int32_t)0x80000000u)
#define MODULE_STOP_REFUSE ((int32_t)-1)

#ifndef PSPRECOMP_SYSTIMER_DELIVERY_WAIT_HOOK
#define PSPRECOMP_SYSTIMER_DELIVERY_WAIT_HOOK() ((void)0)
#endif

enum {
    PHASE_UNSTARTED = 0u, PHASE_INITIALIZED = 1u, PHASE_ALLOC_ATTEMPTED = 2u,
    PHASE_ALLOCATED = 3u, PHASE_CONFIGURED = 4u, PHASE_WAITED = 5u,
    PHASE_CLEANED = 6u, PHASE_RECORD_READY = 7u,
};
enum {
    FAILURE_NONE = 0u, FAILURE_MODULE_UID = 1u, FAILURE_ALLOC = 2u,
    FAILURE_UNEXPECTED_TIMER_INDEX = 3u, FAILURE_SET_HANDLER = 4u,
    FAILURE_START = 5u, FAILURE_CLEANUP_CLEAR_HANDLER = 6u,
    FAILURE_CLEANUP_STOP = 7u, FAILURE_CLEANUP_FREE = 8u,
};
enum { CLEANUP_CLEAR_HANDLER = 1u, CLEANUP_STOP = 2u, CLEANUP_FREE = 4u };
enum {
    WAIT_NOT_REACHED = 0u, WAIT_CALLBACK_OBSERVED = 1u,
    WAIT_TIMEOUT = 2u, WAIT_SETUP_FAILED = 3u,
    WAIT_UNEXPECTED_TIMER_INDEX = 4u,
};

typedef struct SystimerDeliveryRecord {
    unsigned char magic[8];
    uint32_t schema_version, payload_version;
    unsigned char source_bundle_sha256[64], import_map_sha256[64], trace_profile_sha256[64];
    int32_t module_uid;
    uint32_t record_address;
    int32_t allocation_result;
    int32_t timer_id;
    uint32_t timer_index, compare_value, wait_iterations;
    int32_t set_handler_result, start_result;
    uint32_t callback_count;
    int32_t callback_first_timer_id;
    uint32_t callback_first_timer_count, callback_first_common, callback_first_unknown;
    uint32_t callback_first_status, callback_first_cause, callback_first_interrupt_latch;
    int32_t callback_last_timer_id;
    uint32_t callback_last_timer_count, callback_last_common, callback_last_unknown;
    uint32_t callback_last_status, callback_last_cause, callback_last_interrupt_latch;
    int32_t cleanup_clear_handler_result, cleanup_stop_result, cleanup_free_result;
    uint32_t cleanup_attempted, cleanup_succeeded, completed_phase, first_failure_stage;
    int32_t first_failure_result;
    uint32_t wait_outcome, output_open_attempted;
    int32_t output_open_result;
    uint32_t reserved[8];
    uint32_t structural_checksum, record_size, end_magic;
} SystimerDeliveryRecord;

_Static_assert(sizeof(SystimerDeliveryRecord) == RECORD_SIZE_BYTES, "record layout changed");
_Static_assert(offsetof(SystimerDeliveryRecord, structural_checksum) == STRUCTURAL_CHECKSUM_OFFSET,
               "checksum offset changed");

int module_start(SceSize args, void *argp);
static volatile SystimerDeliveryRecord record;
static volatile int32_t lifetime_retained_timer_id = RESULT_UNATTEMPTED;
static volatile uint32_t lifetime_handler_registered = 0u;
static volatile uint32_t lifetime_cleanup_failed = 0u;
static volatile uint32_t lifetime_output_failed = 0u;
static volatile uint32_t lifetime_unload_permitted = 0u;

static void copy_bytes(volatile unsigned char *destination, const unsigned char *source,
                       uint32_t size) {
    uint32_t index;
    for (index = 0; index < size; ++index) destination[index] = source[index];
}

static void clear_record(void) {
    volatile uint32_t *words = (volatile uint32_t *)&record;
    uint32_t index;
    for (index = 0; index < sizeof(record) / sizeof(uint32_t); ++index) words[index] = 0u;
}

static uint32_t structural_checksum(const volatile SystimerDeliveryRecord *value) {
    const volatile unsigned char *bytes = (const volatile unsigned char *)value;
    uint32_t hash = 2166136261u, index;
    for (index = 0; index < sizeof(*value); ++index) {
        unsigned char byte = (index >= STRUCTURAL_CHECKSUM_OFFSET &&
                              index < STRUCTURAL_CHECKSUM_OFFSET + 4u) ? 0u : bytes[index];
        hash ^= byte;
        hash *= 16777619u;
    }
    return hash;
}

static void note_first_failure(uint32_t stage, int32_t result) {
    if (record.first_failure_stage == FAILURE_NONE) {
        record.first_failure_stage = stage;
        record.first_failure_result = result;
    }
}

static void reset_lifetime_state(void) {
    lifetime_retained_timer_id = RESULT_UNATTEMPTED;
    lifetime_handler_registered = 0u;
    lifetime_cleanup_failed = 0u;
    lifetime_output_failed = 0u;
    lifetime_unload_permitted = 0u;
}

static void update_unload_permission(int32_t output_result) {
    if (output_result != 0) lifetime_output_failed = 1u;
    lifetime_unload_permitted =
        (lifetime_output_failed == 0u &&
         lifetime_cleanup_failed == 0u &&
         lifetime_handler_registered == 0u &&
         lifetime_retained_timer_id == RESULT_UNATTEMPTED) ? 1u : 0u;
}

static int32_t timer_callback(int32_t timer_id, uint32_t count, void *common,
                              uint32_t unknown) {
    uint32_t seen = record.callback_count;
    uint32_t status_context[3];
    psprecomp_capture_callback_context(status_context);
    if (seen == 0u) {
        record.callback_first_timer_id = timer_id;
        record.callback_first_timer_count = count;
        record.callback_first_common = (uint32_t)(uintptr_t)common;
        record.callback_first_unknown = unknown;
        record.callback_first_status = status_context[0];
        record.callback_first_cause = status_context[1];
        record.callback_first_interrupt_latch = status_context[2];
    }
    record.callback_last_timer_id = timer_id;
    record.callback_last_timer_count = count;
    record.callback_last_common = (uint32_t)(uintptr_t)common;
    record.callback_last_unknown = unknown;
    record.callback_last_status = status_context[0];
    record.callback_last_cause = status_context[1];
    record.callback_last_interrupt_latch = status_context[2];
    record.callback_count = seen + 1u;
    /* A non--1 return requests one bounded invocation.  Cleanup remains in
     * module_start and still clears the handler, stops, then frees the timer. */
    return 0;
}

static void initialize_record(void) {
    static const unsigned char magic[8] = {'P','S','P','S','T','D','0','1'};
    static const unsigned char source_hash[65] = PSPRECOMP_SYSTIMER_DELIVERY_SOURCE_BUNDLE_SHA256;
    static const unsigned char import_hash[65] = PSPRECOMP_SYSTIMER_DELIVERY_IMPORT_MAP_SHA256;
    static const unsigned char profile_hash[65] = PSPRECOMP_SYSTIMER_DELIVERY_TRACE_PROFILE_SHA256;
    clear_record();
    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1u;
    record.payload_version = PSPRECOMP_SYSTIMER_DELIVERY_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64u);
    copy_bytes(record.import_map_sha256, import_hash, 64u);
    copy_bytes(record.trace_profile_sha256, profile_hash, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start);
    record.record_address = (uint32_t)(uintptr_t)&record;
    record.allocation_result = RESULT_UNATTEMPTED;
    record.timer_id = RESULT_UNATTEMPTED;
    record.timer_index = 0xffffffffu;
    record.compare_value = COMPARE_VALUE;
    record.wait_iterations = WAIT_ITERATIONS;
    record.set_handler_result = RESULT_UNATTEMPTED;
    record.start_result = RESULT_UNATTEMPTED;
    record.callback_first_timer_id = RESULT_UNATTEMPTED;
    record.callback_last_timer_id = RESULT_UNATTEMPTED;
    record.cleanup_clear_handler_result = RESULT_UNATTEMPTED;
    record.cleanup_stop_result = RESULT_UNATTEMPTED;
    record.cleanup_free_result = RESULT_UNATTEMPTED;
    record.first_failure_result = 0;
    record.wait_outcome = WAIT_NOT_REACHED;
    record.output_open_result = RESULT_UNATTEMPTED;
    record.completed_phase = PHASE_INITIALIZED;
    record.record_size = sizeof(record);
    record.end_magic = RECORD_END_MAGIC;
}

static void cleanup_timer(void) {
    record.cleanup_attempted |= CLEANUP_CLEAR_HANDLER;
    record.cleanup_clear_handler_result = sceSTimerSetHandler(record.timer_id, 0,
                                                               (PsprecompSTimerCallback)0,
                                                               (void *)0);
    if (record.cleanup_clear_handler_result == 0) {
        record.cleanup_succeeded |= CLEANUP_CLEAR_HANDLER;
    } else {
        lifetime_cleanup_failed = 1u;
        note_first_failure(FAILURE_CLEANUP_CLEAR_HANDLER,
                           record.cleanup_clear_handler_result);
    }
    if (record.cleanup_clear_handler_result == 0) lifetime_handler_registered = 0u;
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

static int32_t finalize_and_write_record(void) {
    int write_result;
    int close_result;
    record.completed_phase = PHASE_RECORD_READY;
    record.output_open_attempted = 1u;
    int descriptor = sceIoOpen("host0:/psprecomp_systimer1_delivery_v1.bin",
                               PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    record.output_open_result = descriptor;
    if (descriptor < 0) {
        return descriptor;
    }
    record.structural_checksum = structural_checksum(&record);
    write_result = sceIoWrite(descriptor, (const void *)&record, sizeof(record));
    if (write_result != (int)sizeof(record)) {
        (void)sceIoClose(descriptor);
        return write_result < 0 ? write_result : -1;
    }
    close_result = sceIoClose(descriptor);
    if (close_result < 0) {
        return close_result;
    }
    return 0;
}

int module_start(SceSize args, void *argp) {
    uint32_t index;
    volatile uint32_t spin;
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
    index = (uint32_t)record.allocation_result & 3u;
    record.timer_index = index;
    if (index != EXPECTED_TIMER_INDEX) {
        record.wait_outcome = WAIT_UNEXPECTED_TIMER_INDEX;
        note_first_failure(FAILURE_UNEXPECTED_TIMER_INDEX, record.allocation_result);
        goto cleanup;
    }
    record.set_handler_result = sceSTimerSetHandler(record.allocation_result,
                                                     (int32_t)COMPARE_VALUE,
                                                     timer_callback, (void *)&record);
    if (record.set_handler_result != 0) {
        record.wait_outcome = WAIT_SETUP_FAILED;
        note_first_failure(FAILURE_SET_HANDLER, record.set_handler_result);
        goto cleanup;
    }
    lifetime_handler_registered = 1u;
    record.completed_phase = PHASE_CONFIGURED;
    record.start_result = sceSTimerStartCount(record.allocation_result);
    if (record.start_result != 0) {
        record.wait_outcome = WAIT_SETUP_FAILED;
        note_first_failure(FAILURE_START, record.start_result);
        goto cleanup;
    }
    for (spin = 0u; spin < WAIT_ITERATIONS && record.callback_count == 0u; ++spin) {
        PSPRECOMP_SYSTIMER_DELIVERY_WAIT_HOOK();
        __asm__ volatile ("" ::: "memory");
    }
    record.wait_outcome = record.callback_count == 0u ? WAIT_TIMEOUT : WAIT_CALLBACK_OBSERVED;
    record.completed_phase = PHASE_WAITED;
cleanup:
    cleanup_timer();
finish:
    output_result = finalize_and_write_record();
    update_unload_permission(output_result);
    return output_result != 0 ? output_result : 0;
}

int module_stop(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    return lifetime_unload_permitted ? 0 : MODULE_STOP_REFUSE;
}
