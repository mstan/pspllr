#include <stdint.h>
#include <stddef.h>
#include <pspkernel.h>
#include <pspthreadman.h>
#include <pspmoduleinfo.h>

/* User module only. Callback API calls run in the explicit USER owner thread. */
PSP_MODULE_INFO("psprecomp_cbprobe", PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START,
                1, 0);

#define PROBE_MAGIC 0x32424350u /* PCB2 */
#define PROBE_SCHEMA 2u
#define CALLBACK_EVENT_CAPACITY 16u
#define RESULT_UNATTEMPTED ((int32_t)0x80000000u)
#define OWNER_PRIORITY 0x20
#define OWNER_STACK_SIZE 0x4000
#define OWNER_WAIT_TIMEOUT_USEC 2000000u
#define OWNER_ATTRIBUTES PSP_THREAD_ATTR_USER
#define CALLBACK_RETURN_INPUT 0
#define CALLBACK_ARG_FIRST 0x13579BDF
#define CALLBACK_ARG_SECOND ((int32_t)0xA2468ACEu)
#define CALLBACK_NAME "psprecomp_cbprobe"
#define CALLBACK_COMMON_TAG 0xC0BCA11Du
#define GUARD_A 0xCB51A001u
#define GUARD_B 0xCB51A002u
#define GUARD_C 0xCB51B001u
#define GUARD_D 0xCB51B002u
#define EVENT_GUARD_A 0xCB51E001u
#define EVENT_GUARD_B 0xCB51E002u
#define EVENT_GUARD_C 0xCB51E101u
#define EVENT_GUARD_D 0xCB51E102u
#define STALE_SKIP_UID_REUSE_RISK 1u
#define STALE_SKIP_NO_HANDLE 2u
#define STALE_SKIP_RETIREMENT_UNPROVEN 3u

#define STATIC_ASSERT(name, expression) typedef char static_assert_##name[(expression) ? 1 : -1]

/* These declarations and layouts are from pinned PSPSDK sources. */
typedef struct ThreadContext {
    uint32_t gp;
    uint32_t sp;
    uint32_t ra;
    uint32_t s[8];
    uint32_t fp;
} ThreadContext;

typedef struct CallbackEvent {
    uint32_t published_sequence;
    uint32_t callback_arg1;
    uint32_t callback_arg2;
    uint32_t callback_common;
    int32_t helper_thread_uid;
    uint32_t entry_gp;
    uint32_t entry_sp;
    uint32_t entry_ra;
    uint32_t entry_s[8];
    uint32_t entry_fp;
    int32_t callback_return_value;
} CallbackEvent;

typedef struct CallbackCommonHeader {
    uint32_t tag;
    uint32_t sequence;
    int32_t owner_thread_uid;
    uint32_t reserved;
} CallbackCommonHeader;

/* The assembly trampoline addresses these fields by fixed byte offsets.
 * Keep the first 32 counter/header bytes and event layout pinned. */
typedef struct CallbackCommonState {
    uint32_t tag;                         /* 0  */
    uint32_t sequence;                    /* 4  */
    int32_t owner_thread_uid;             /* 8  */
    uint32_t reserved;                    /* 12 */
    volatile uint32_t event_count;        /* 16 */
    volatile uint32_t event_overflow_count; /* 20 */
    volatile uint32_t event_active_count; /* 24 */
    uint32_t callback_return_value_input; /* 28 */
    uint32_t event_guard_before[2];       /* 32 */
    CallbackEvent events[CALLBACK_EVENT_CAPACITY]; /* 40 */
    uint32_t event_guard_after[2];        /* 40 + 16 * 72 */
} CallbackCommonState;

STATIC_ASSERT(callback_info_size_is_56, sizeof(SceKernelCallbackInfo) == 56u);
STATIC_ASSERT(callback_event_size_is_72, sizeof(CallbackEvent) == 72u);
STATIC_ASSERT(callback_common_count_offset_is_16,
              offsetof(CallbackCommonState, event_count) == 16u);
STATIC_ASSERT(callback_common_overflow_offset_is_20,
              offsetof(CallbackCommonState, event_overflow_count) == 20u);
STATIC_ASSERT(callback_common_active_offset_is_24,
              offsetof(CallbackCommonState, event_active_count) == 24u);
STATIC_ASSERT(callback_common_before_guard_offset_is_32,
              offsetof(CallbackCommonState, event_guard_before) == 32u);
STATIC_ASSERT(callback_common_events_offset_is_40,
              offsetof(CallbackCommonState, events) == 40u);
STATIC_ASSERT(callback_common_after_guard_offset_is_1192,
              offsetof(CallbackCommonState, event_guard_after) == 1192u);
STATIC_ASSERT(callback_event_sequence_offset_is_zero,
              offsetof(CallbackEvent, published_sequence) == 0u);
STATIC_ASSERT(callback_event_arg1_offset_is_4,
              offsetof(CallbackEvent, callback_arg1) == 4u);
STATIC_ASSERT(callback_event_arg2_offset_is_8,
              offsetof(CallbackEvent, callback_arg2) == 8u);
STATIC_ASSERT(callback_event_common_offset_is_12,
              offsetof(CallbackEvent, callback_common) == 12u);
STATIC_ASSERT(callback_event_gp_offset_is_20,
              offsetof(CallbackEvent, entry_gp) == 20u);
STATIC_ASSERT(callback_event_sp_offset_is_24,
              offsetof(CallbackEvent, entry_sp) == 24u);
STATIC_ASSERT(callback_event_ra_offset_is_28,
              offsetof(CallbackEvent, entry_ra) == 28u);
STATIC_ASSERT(callback_event_saved_registers_offset_is_32,
              offsetof(CallbackEvent, entry_s) == 32u);
STATIC_ASSERT(callback_event_fp_offset_is_64,
              offsetof(CallbackEvent, entry_fp) == 64u);
STATIC_ASSERT(callback_event_return_offset_is_68,
              offsetof(CallbackEvent, callback_return_value) == 68u);
STATIC_ASSERT(thread_context_size_is_48, sizeof(ThreadContext) == 48u);

/* Guarded output windows preserve both input bytes and post-call bytes. */
typedef struct ReferCallbackObservation {
    int32_t result;
    uint32_t attempted;
    uint32_t event_count_before;
    uint32_t event_count_after;
    int32_t caller_thread_uid;
    int32_t callback_uid_input;
    uint32_t before_initial[2];
    uint32_t before_after[2];
    uint32_t after_initial[2];
    uint32_t after_after[2];
    uint8_t input_info[sizeof(SceKernelCallbackInfo)];
    uint8_t output_info[sizeof(SceKernelCallbackInfo)];
} ReferCallbackObservation;

typedef struct ReferThreadObservation {
    int32_t result;
    uint32_t attempted;
    int32_t caller_thread_uid;
    int32_t thread_uid_input;
    uint32_t before_initial[2];
    uint32_t before_after[2];
    uint32_t after_initial[2];
    uint32_t after_after[2];
    uint8_t input_info[sizeof(SceKernelThreadInfo)];
    uint8_t output_info[sizeof(SceKernelThreadInfo)];
} ReferThreadObservation;

typedef struct ApiObservation {
    int32_t result;
    uint32_t attempted;
    int32_t caller_thread_uid;
    int32_t subject_uid_input;
    uint32_t argument_input;
    uint32_t event_count_before;
    uint32_t event_count_after;
} ApiObservation;

typedef struct GuardedCallbackInfo {
    uint32_t before[2];
    SceKernelCallbackInfo info;
    uint32_t after[2];
} GuardedCallbackInfo;

typedef struct GuardedThreadInfo {
    uint32_t before[2];
    SceKernelThreadInfo info;
    uint32_t after[2];
} GuardedThreadInfo;

typedef struct CallbackProbeRecord {
    uint32_t magic;
    uint32_t schema;
    uint32_t record_size;
    uint32_t completed; /* scripted owner sequence ended; not callback quiescence */
    uint32_t module_start_args;
    uint32_t module_start_argp;
    int32_t module_start_thread_uid;
    ThreadContext module_start_context;

    int32_t owner_create_result;
    int32_t owner_lifecycle_caller_thread_uid;
    uint32_t owner_thread_created;
    uint32_t owner_thread_started;
    uint32_t owner_thread_retired;
    int32_t owner_thread_uid; /* value returned by GetThreadId inside owner */
    int32_t owner_start_result;
    int32_t owner_wait_result;
    int32_t owner_delete_result;
    uint32_t owner_delete_attempted;
    uint32_t owner_wait_timeout_input;
    uint32_t owner_wait_timeout_after;
    uint32_t owner_priority_input;
    uint32_t owner_stack_size_input;
    uint32_t owner_attributes_input;
    uint32_t owner_arg_length_input;
    uint32_t owner_arg_pointer_input;
    uint32_t owner_completed;
    ThreadContext owner_context; /* owner C call-site GP/SP/RA/S0-S8 */
    ReferThreadObservation owner_thread_info_before;
    ReferThreadObservation owner_thread_info_after;
    ReferThreadObservation owner_thread_info_after_wait;

    int32_t callback_create_result;
    int32_t callback_create_caller_thread_uid;
    uint32_t callback_created;
    uint32_t callback_retired;
    uint32_t stale_uid_action_attempted;
    uint32_t stale_uid_action_skip_reason;
    int32_t callback_uid;
    uint32_t callback_name_address;
    uint32_t callback_function_address;
    uint32_t callback_common_address;
    CallbackCommonHeader callback_common_initial;
    CallbackCommonHeader callback_common_after;
    uint32_t notify_first_arg2_input;
    uint32_t notify_second_arg2_input;
    uint32_t callback_return_value_input;

    ReferCallbackObservation refer_after_create;
    ApiObservation count_after_create;
    ApiObservation notify_first;
    ReferCallbackObservation refer_after_notify_first;
    ApiObservation count_after_notify_first;
    ApiObservation notify_second;
    ReferCallbackObservation refer_after_notify_second;
    ApiObservation count_after_notify_second;
    ApiObservation check_callback;
    ReferCallbackObservation refer_after_check;
    ApiObservation count_after_check;
    ApiObservation delete_callback;

    uint32_t event_count;
    uint32_t event_overflow_count;
    uint32_t event_guard_before_initial[2];
    uint32_t event_guard_before_after[2];
    uint32_t event_guard_after_initial[2];
    uint32_t event_guard_after_after[2];
    CallbackEvent events[CALLBACK_EVENT_CAPACITY];
    uint32_t checksum;
} CallbackProbeRecord;

STATIC_ASSERT(callback_probe_record_word_aligned, sizeof(CallbackProbeRecord) % 4u == 0u);

static CallbackProbeRecord g_record;
volatile CallbackCommonState g_callback_common;
static volatile uint32_t g_probe_sequence_resolved;
static volatile uint32_t g_module_start_completed;
static volatile uint32_t g_owner_thread_created;
static volatile uint32_t g_owner_thread_retired;
static volatile uint32_t g_callback_created;
static volatile uint32_t g_callback_retired;
static const char g_callback_name[] = CALLBACK_NAME;

extern void psprecomp_capture_thread_context(uint32_t *destination);
extern int psprecomp_callback_entry(int arg1, int arg2, void *common);
extern void psprecomp_callback_dispatch(CallbackEvent *event);

static void fill_bytes(void *destination, uint8_t value, uint32_t size) {
    uint8_t *bytes = (uint8_t *)destination;
    uint32_t index;
    for (index = 0; index < size; ++index) bytes[index] = value;
}

static void copy_bytes(void *destination, const void *source, uint32_t size) {
    uint8_t *out = (uint8_t *)destination;
    const uint8_t *in = (const uint8_t *)source;
    uint32_t index;
    for (index = 0; index < size; ++index) out[index] = in[index];
}

static void copy_volatile_bytes(void *destination, const volatile void *source,
                                uint32_t size) {
    uint8_t *out = (uint8_t *)destination;
    const volatile uint8_t *in = (const volatile uint8_t *)source;
    uint32_t index;
    for (index = 0; index < size; ++index) out[index] = in[index];
}

static uint32_t checksum_record(const CallbackProbeRecord *record) {
    const uint8_t *bytes = (const uint8_t *)record;
    uint32_t hash = 2166136261u;
    uint32_t index;
    uint32_t checksum_start = (uint32_t)offsetof(CallbackProbeRecord, checksum);
    for (index = 0; index < sizeof(*record); ++index) {
        uint8_t byte = (index >= checksum_start && index < checksum_start + 4u)
                           ? 0u : bytes[index];
        hash ^= byte;
        hash *= 16777619u;
    }
    return hash;
}

static void initialize_record(SceSize args, void *argp) {
    uint32_t index;
    fill_bytes(&g_record, 0u, sizeof(g_record));
    fill_bytes((void *)(uintptr_t)&g_callback_common, 0u, sizeof(g_callback_common));
    g_record.magic = PROBE_MAGIC;
    g_record.schema = PROBE_SCHEMA;
    g_record.record_size = sizeof(g_record);
    g_record.module_start_args = args;
    g_record.module_start_argp = (uint32_t)(uintptr_t)argp;
    g_record.module_start_thread_uid = RESULT_UNATTEMPTED;
    g_record.owner_create_result = RESULT_UNATTEMPTED;
    g_record.owner_thread_created = 0u;
    g_record.owner_thread_started = 0u;
    g_record.owner_thread_retired = 0u;
    g_record.owner_thread_uid = RESULT_UNATTEMPTED;
    g_record.owner_thread_info_before.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.owner_thread_info_before.thread_uid_input = RESULT_UNATTEMPTED;
    g_record.owner_thread_info_after.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.owner_thread_info_after.thread_uid_input = RESULT_UNATTEMPTED;
    g_record.owner_thread_info_after_wait.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.owner_thread_info_after_wait.thread_uid_input = RESULT_UNATTEMPTED;
    g_record.owner_start_result = RESULT_UNATTEMPTED;
    g_record.owner_wait_result = RESULT_UNATTEMPTED;
    g_record.owner_delete_result = RESULT_UNATTEMPTED;
    g_record.owner_delete_attempted = 0u;
    g_record.owner_wait_timeout_input = OWNER_WAIT_TIMEOUT_USEC;
    g_record.owner_wait_timeout_after = RESULT_UNATTEMPTED;
    g_record.owner_priority_input = OWNER_PRIORITY;
    g_record.owner_stack_size_input = OWNER_STACK_SIZE;
    g_record.owner_attributes_input = OWNER_ATTRIBUTES;
    g_record.owner_arg_length_input = 0u;
    g_record.owner_arg_pointer_input = 0u;
    g_record.callback_create_result = RESULT_UNATTEMPTED;
    g_record.callback_created = 0u;
    g_record.callback_retired = 0u;
    g_record.stale_uid_action_attempted = 0u;
    g_record.stale_uid_action_skip_reason = RESULT_UNATTEMPTED;
    g_record.callback_create_caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.owner_lifecycle_caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.callback_uid = RESULT_UNATTEMPTED;
    g_record.callback_name_address = (uint32_t)(uintptr_t)g_callback_name;
    g_record.callback_function_address = (uint32_t)(uintptr_t)psprecomp_callback_entry;
    g_record.callback_common_address = (uint32_t)(uintptr_t)&g_callback_common;
    g_record.notify_first_arg2_input = (uint32_t)CALLBACK_ARG_FIRST;
    g_record.notify_second_arg2_input = (uint32_t)CALLBACK_ARG_SECOND;
    g_record.callback_return_value_input = CALLBACK_RETURN_INPUT;
    g_record.count_after_create.result = RESULT_UNATTEMPTED;
    g_record.count_after_create.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.count_after_create.subject_uid_input = RESULT_UNATTEMPTED;
    g_record.count_after_create.argument_input = RESULT_UNATTEMPTED;
    g_record.count_after_notify_first.result = RESULT_UNATTEMPTED;
    g_record.count_after_notify_first.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.count_after_notify_first.subject_uid_input = RESULT_UNATTEMPTED;
    g_record.count_after_notify_first.argument_input = RESULT_UNATTEMPTED;
    g_record.count_after_notify_second.result = RESULT_UNATTEMPTED;
    g_record.count_after_notify_second.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.count_after_notify_second.subject_uid_input = RESULT_UNATTEMPTED;
    g_record.count_after_notify_second.argument_input = RESULT_UNATTEMPTED;
    g_record.count_after_check.result = RESULT_UNATTEMPTED;
    g_record.count_after_check.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.count_after_check.subject_uid_input = RESULT_UNATTEMPTED;
    g_record.count_after_check.argument_input = RESULT_UNATTEMPTED;
    g_record.notify_first.result = RESULT_UNATTEMPTED;
    g_record.notify_first.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.notify_first.subject_uid_input = RESULT_UNATTEMPTED;
    g_record.notify_first.argument_input = RESULT_UNATTEMPTED;
    g_record.notify_second.result = RESULT_UNATTEMPTED;
    g_record.notify_second.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.notify_second.subject_uid_input = RESULT_UNATTEMPTED;
    g_record.notify_second.argument_input = RESULT_UNATTEMPTED;
    g_record.check_callback.result = RESULT_UNATTEMPTED;
    g_record.check_callback.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.check_callback.subject_uid_input = RESULT_UNATTEMPTED;
    g_record.check_callback.argument_input = RESULT_UNATTEMPTED;
    g_record.delete_callback.result = RESULT_UNATTEMPTED;
    g_record.delete_callback.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.delete_callback.subject_uid_input = RESULT_UNATTEMPTED;
    g_record.delete_callback.argument_input = RESULT_UNATTEMPTED;
    g_record.refer_after_create.result = RESULT_UNATTEMPTED;
    g_record.refer_after_create.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.refer_after_create.callback_uid_input = RESULT_UNATTEMPTED;
    g_record.refer_after_notify_first.result = RESULT_UNATTEMPTED;
    g_record.refer_after_notify_first.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.refer_after_notify_first.callback_uid_input = RESULT_UNATTEMPTED;
    g_record.refer_after_notify_second.result = RESULT_UNATTEMPTED;
    g_record.refer_after_notify_second.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.refer_after_notify_second.callback_uid_input = RESULT_UNATTEMPTED;
    g_record.refer_after_check.result = RESULT_UNATTEMPTED;
    g_record.refer_after_check.caller_thread_uid = RESULT_UNATTEMPTED;
    g_record.refer_after_check.callback_uid_input = RESULT_UNATTEMPTED;
    for (index = 0; index < CALLBACK_EVENT_CAPACITY; ++index)
        g_record.events[index].published_sequence = 0u;
    g_callback_common.tag = CALLBACK_COMMON_TAG;
    g_callback_common.sequence = 1u;
    g_callback_common.owner_thread_uid = RESULT_UNATTEMPTED;
    g_callback_common.reserved = 0x51A7C0DEu;
    g_callback_common.callback_return_value_input = CALLBACK_RETURN_INPUT;
    g_callback_common.event_guard_before[0] = EVENT_GUARD_A;
    g_callback_common.event_guard_before[1] = EVENT_GUARD_B;
    g_callback_common.event_guard_after[0] = EVENT_GUARD_C;
    g_callback_common.event_guard_after[1] = EVENT_GUARD_D;
    g_record.event_guard_before_initial[0] = EVENT_GUARD_A;
    g_record.event_guard_before_initial[1] = EVENT_GUARD_B;
    g_record.event_guard_after_initial[0] = EVENT_GUARD_C;
    g_record.event_guard_after_initial[1] = EVENT_GUARD_D;
    g_probe_sequence_resolved = 0u;
    g_module_start_completed = 0u;
    g_owner_thread_created = 0u;
    g_owner_thread_retired = 0u;
    g_callback_created = 0u;
    g_callback_retired = 0u;
}

static void refer_callback(SceUID callback_uid,
                           ReferCallbackObservation *observation,
                           uint32_t before_a, uint32_t before_b,
                           uint32_t after_a, uint32_t after_b) {
    GuardedCallbackInfo window;
    observation->attempted = 1u;
    observation->result = RESULT_UNATTEMPTED;
    observation->caller_thread_uid = sceKernelGetThreadId();
    observation->callback_uid_input = callback_uid;
    observation->event_count_before = g_callback_common.event_count;
    observation->before_initial[0] = before_a;
    observation->before_initial[1] = before_b;
    observation->after_initial[0] = after_a;
    observation->after_initial[1] = after_b;
    fill_bytes(&window, 0xA5u, sizeof(window));
    window.before[0] = before_a;
    window.before[1] = before_b;
    window.after[0] = after_a;
    window.after[1] = after_b;
    window.info.size = sizeof(window.info);
    copy_bytes(observation->input_info, &window.info, sizeof(window.info));
    observation->result = sceKernelReferCallbackStatus(callback_uid, &window.info);
    copy_bytes(observation->output_info, &window.info, sizeof(window.info));
    observation->before_after[0] = window.before[0];
    observation->before_after[1] = window.before[1];
    observation->after_after[0] = window.after[0];
    observation->after_after[1] = window.after[1];
    observation->event_count_after = g_callback_common.event_count;
}

static void refer_thread(SceUID thread_uid, ReferThreadObservation *observation) {
    GuardedThreadInfo window;
    const uint32_t before_a = 0xCB71A001u;
    const uint32_t before_b = 0xCB71A002u;
    const uint32_t after_a = 0xCB71B001u;
    const uint32_t after_b = 0xCB71B002u;
    observation->attempted = 1u;
    observation->result = RESULT_UNATTEMPTED;
    observation->caller_thread_uid = sceKernelGetThreadId();
    observation->thread_uid_input = thread_uid;
    fill_bytes(&window, 0x5Au, sizeof(window));
    window.before[0] = before_a;
    window.before[1] = before_b;
    window.after[0] = after_a;
    window.after[1] = after_b;
    window.info.size = sizeof(window.info);
    copy_bytes(observation->input_info, &window.info, sizeof(window.info));
    observation->result = sceKernelReferThreadStatus(thread_uid, &window.info);
    copy_bytes(observation->output_info, &window.info, sizeof(window.info));
    observation->before_initial[0] = before_a;
    observation->before_initial[1] = before_b;
    observation->before_after[0] = window.before[0];
    observation->before_after[1] = window.before[1];
    observation->after_initial[0] = after_a;
    observation->after_initial[1] = after_b;
    observation->after_after[0] = window.after[0];
    observation->after_after[1] = window.after[1];
}

static ApiObservation observe_count(SceUID callback_uid) {
    ApiObservation observation;
    observation.attempted = 1u;
    observation.caller_thread_uid = sceKernelGetThreadId();
    observation.subject_uid_input = callback_uid;
    observation.argument_input = RESULT_UNATTEMPTED;
    observation.event_count_before = g_callback_common.event_count;
    observation.result = sceKernelGetCallbackCount(callback_uid);
    observation.event_count_after = g_callback_common.event_count;
    return observation;
}

static ApiObservation observe_notify(SceUID callback_uid, int arg2) {
    ApiObservation observation;
    observation.attempted = 1u;
    observation.caller_thread_uid = sceKernelGetThreadId();
    observation.subject_uid_input = callback_uid;
    observation.argument_input = (uint32_t)arg2;
    observation.event_count_before = g_callback_common.event_count;
    observation.result = sceKernelNotifyCallback(callback_uid, arg2);
    observation.event_count_after = g_callback_common.event_count;
    return observation;
}

static ApiObservation observe_check_callback(void) {
    ApiObservation observation;
    observation.attempted = 1u;
    observation.caller_thread_uid = sceKernelGetThreadId();
    observation.subject_uid_input = RESULT_UNATTEMPTED;
    observation.argument_input = RESULT_UNATTEMPTED;
    observation.event_count_before = g_callback_common.event_count;
    observation.result = sceKernelCheckCallback();
    observation.event_count_after = g_callback_common.event_count;
    return observation;
}

static ApiObservation observe_delete(SceUID callback_uid) {
    ApiObservation observation;
    observation.attempted = 1u;
    observation.caller_thread_uid = sceKernelGetThreadId();
    observation.subject_uid_input = callback_uid;
    observation.argument_input = RESULT_UNATTEMPTED;
    observation.event_count_before = g_callback_common.event_count;
    observation.result = sceKernelDeleteCallback(callback_uid);
    observation.event_count_after = g_callback_common.event_count;
    return observation;
}

static int owner_thread(SceSize args, void *argp) {
    SceUID owner_uid;
    (void)args;
    (void)argp;
    psprecomp_capture_thread_context((uint32_t *)&g_record.owner_context);
    owner_uid = sceKernelGetThreadId();
    g_record.owner_thread_uid = owner_uid;
    g_callback_common.owner_thread_uid = owner_uid;
    copy_volatile_bytes(&g_record.callback_common_initial, &g_callback_common,
                        sizeof(g_record.callback_common_initial));
    refer_thread(owner_uid, &g_record.owner_thread_info_before);

    g_record.callback_create_caller_thread_uid = sceKernelGetThreadId();
    g_record.callback_create_result = sceKernelCreateCallback(
        g_callback_name, psprecomp_callback_entry,
        (void *)(uintptr_t)&g_callback_common);
    if (g_record.callback_create_result >= 0) {
        g_record.callback_created = 1u;
        g_callback_created = 1u;
        g_record.callback_uid = g_record.callback_create_result;
        refer_callback(g_record.callback_uid, &g_record.refer_after_create,
                       GUARD_A, GUARD_B, GUARD_C, GUARD_D);
        g_record.count_after_create = observe_count(g_record.callback_uid);

        g_record.notify_first = observe_notify(g_record.callback_uid, CALLBACK_ARG_FIRST);
        refer_callback(g_record.callback_uid, &g_record.refer_after_notify_first,
                       GUARD_A + 0x10u, GUARD_B + 0x10u,
                       GUARD_C + 0x10u, GUARD_D + 0x10u);
        g_record.count_after_notify_first = observe_count(g_record.callback_uid);

        g_record.notify_second = observe_notify(g_record.callback_uid, CALLBACK_ARG_SECOND);
        refer_callback(g_record.callback_uid, &g_record.refer_after_notify_second,
                       GUARD_A + 0x20u, GUARD_B + 0x20u,
                       GUARD_C + 0x20u, GUARD_D + 0x20u);
        g_record.count_after_notify_second = observe_count(g_record.callback_uid);

        g_record.check_callback = observe_check_callback();
        refer_callback(g_record.callback_uid, &g_record.refer_after_check,
                       GUARD_A + 0x30u, GUARD_B + 0x30u,
                       GUARD_C + 0x30u, GUARD_D + 0x30u);
        g_record.count_after_check = observe_count(g_record.callback_uid);

        g_record.delete_callback = observe_delete(g_record.callback_uid);
        if (g_record.delete_callback.result == 0) {
            g_record.callback_retired = 1u;
            g_callback_retired = 1u;
            /* Do not reuse a deleted UID: the global allocator may recycle it. */
            g_record.stale_uid_action_skip_reason = STALE_SKIP_UID_REUSE_RISK;
        } else {
            g_record.stale_uid_action_skip_reason = STALE_SKIP_RETIREMENT_UNPROVEN;
        }
    } else {
        g_record.stale_uid_action_skip_reason = STALE_SKIP_NO_HANDLE;
    }

    refer_thread(owner_uid, &g_record.owner_thread_info_after);
    g_record.event_count = g_callback_common.event_count;
    g_record.event_overflow_count = g_callback_common.event_overflow_count;
    g_record.event_guard_before_after[0] = g_callback_common.event_guard_before[0];
    g_record.event_guard_before_after[1] = g_callback_common.event_guard_before[1];
    g_record.event_guard_after_after[0] = g_callback_common.event_guard_after[0];
    g_record.event_guard_after_after[1] = g_callback_common.event_guard_after[1];
    copy_volatile_bytes(g_record.events, g_callback_common.events,
                        sizeof(g_record.events));
    copy_volatile_bytes(&g_record.callback_common_after, &g_callback_common,
                        sizeof(g_record.callback_common_after));
    g_record.owner_completed = 1u;
    __sync_synchronize();
    g_probe_sequence_resolved = 1u;
    return 0;
}

/* The assembly entry records raw entry registers in the linked, owned ring.
 * Its raw a2 value is retained as an observation and is never dereferenced. */
void psprecomp_callback_dispatch(CallbackEvent *event) {
    event->helper_thread_uid = sceKernelGetThreadId();
    event->callback_return_value = CALLBACK_RETURN_INPUT;
}

int module_start(SceSize args, void *argp) {
    SceUID owner_uid;
    SceUInt wait_timeout;
    initialize_record(args, argp);
    g_record.module_start_thread_uid = sceKernelGetThreadId();
    psprecomp_capture_thread_context((uint32_t *)&g_record.module_start_context);

    owner_uid = sceKernelCreateThread("psprecomp_cb_owner", owner_thread,
                                      OWNER_PRIORITY, OWNER_STACK_SIZE,
                                      OWNER_ATTRIBUTES, (SceKernelThreadOptParam *)0);
    g_record.owner_lifecycle_caller_thread_uid = g_record.module_start_thread_uid;
    g_record.owner_create_result = owner_uid;
    if (owner_uid >= 0) {
        g_record.owner_thread_created = 1u;
        g_owner_thread_created = 1u;
        g_record.owner_start_result = sceKernelStartThread(
            owner_uid, g_record.owner_arg_length_input,
            (void *)(uintptr_t)g_record.owner_arg_pointer_input);
        if (g_record.owner_start_result == 0) {
            g_record.owner_thread_started = 1u;
            wait_timeout = OWNER_WAIT_TIMEOUT_USEC;
            g_record.owner_wait_timeout_input = wait_timeout;
            g_record.owner_wait_result = sceKernelWaitThreadEnd(owner_uid, &wait_timeout);
            g_record.owner_wait_timeout_after = wait_timeout;
            if (g_record.owner_wait_result == 0) {
                refer_thread(owner_uid, &g_record.owner_thread_info_after_wait);
                g_record.owner_delete_attempted = 1u;
                g_record.owner_delete_result = sceKernelDeleteThread(owner_uid);
                if (g_record.owner_delete_result == 0) {
                    g_record.owner_thread_retired = 1u;
                    g_owner_thread_retired = 1u;
                }
            }
        } else if (g_record.owner_start_result < 0) {
            /* A reported start failure leaves this probe's thread dormant. */
            g_record.owner_wait_result = RESULT_UNATTEMPTED;
            g_record.owner_delete_attempted = 1u;
            g_record.owner_delete_result = sceKernelDeleteThread(owner_uid);
            if (g_record.owner_delete_result == 0) {
                g_record.owner_thread_retired = 1u;
                g_owner_thread_retired = 1u;
            }
            g_probe_sequence_resolved = 1u;
        } else {
            /* Unexpected positive status does not prove whether execution began. */
            g_record.owner_wait_result = RESULT_UNATTEMPTED;
            g_record.owner_delete_result = RESULT_UNATTEMPTED;
            /* Leave sequence unresolved; query/stop refuse uncertain lifetime. */
        }
    } else {
        g_record.owner_start_result = RESULT_UNATTEMPTED;
        g_record.owner_wait_result = RESULT_UNATTEMPTED;
        g_record.owner_delete_result = RESULT_UNATTEMPTED;
        g_probe_sequence_resolved = 1u;
    }

    /* A wait error does not authorize deleting a possibly live owner. The
     * query stays unavailable until the worker itself reports completion. */
    g_record.completed = 1u;
    if (g_probe_sequence_resolved != 0u)
        g_record.checksum = checksum_record(&g_record);
    else
        g_record.checksum = 0u; /* query computes a stable snapshot checksum */
    __sync_synchronize();
    g_module_start_completed = 1u;
    return 0;
}

int module_stop(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    __sync_synchronize();
    if (g_module_start_completed == 0u || g_probe_sequence_resolved == 0u) return -1;
    if (g_owner_thread_created != 0u && g_owner_thread_retired == 0u) return -1;
    if (g_callback_created != 0u && g_callback_retired == 0u) return -1;
    if (g_callback_common.event_active_count != 0u) return -1;
    /* Successful stop is allowed only after every owned execution/object is retired. */
    return 0;
}

/* Read after module_start returns. It never starts or arms the probe. This is
 * a copied snapshot guarded by unchanged event count and zero active writers;
 * a busy return means the copy overlapped callback activity. */
int psprecomp_callback_probe_query(void *destination, uint32_t capacity) {
    CallbackProbeRecord snapshot;
    uint32_t count_before;
    uint32_t count_after;
    if (destination == (void *)0) return -1;
    if (capacity < sizeof(g_record)) return -2;
    if (g_module_start_completed == 0u || g_probe_sequence_resolved == 0u) return -3;
    __sync_synchronize();
    if (g_callback_common.event_active_count != 0u) return -4;
    count_before = g_callback_common.event_count;
    copy_bytes(&snapshot, &g_record, sizeof(snapshot));
    copy_volatile_bytes(snapshot.events, g_callback_common.events,
                        sizeof(snapshot.events));
    snapshot.event_overflow_count = g_callback_common.event_overflow_count;
    snapshot.event_guard_before_after[0] = g_callback_common.event_guard_before[0];
    snapshot.event_guard_before_after[1] = g_callback_common.event_guard_before[1];
    snapshot.event_guard_after_after[0] = g_callback_common.event_guard_after[0];
    snapshot.event_guard_after_after[1] = g_callback_common.event_guard_after[1];
    copy_volatile_bytes(&snapshot.callback_common_after, &g_callback_common,
                        sizeof(snapshot.callback_common_after));
    __sync_synchronize();
    count_after = g_callback_common.event_count;
    if (g_callback_common.event_active_count != 0u || count_after != count_before) return -4;
    snapshot.event_count = count_after;
    snapshot.checksum = 0u;
    snapshot.checksum = checksum_record(&snapshot);
    copy_bytes(destination, &snapshot, sizeof(snapshot));
    return (int)sizeof(snapshot);
}
