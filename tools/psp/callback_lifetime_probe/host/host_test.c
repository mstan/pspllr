/*
 * Host lifecycle shim for the actual callback_probe.c implementation.
 * PSP API calls below are controlled stubs; the EABI callback assembly is not
 * linked or invoked. This tests lifecycle gates and query copying only.
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../callback_probe.c"

typedef struct HostConfig {
    SceUID caller_uid;
    SceUID created_thread_uid;
    SceUID callback_uid;
    int32_t create_thread_result;
    int32_t start_result;
    int32_t wait_result;
    int32_t delete_thread_result;
    int32_t create_callback_result;
    int32_t delete_callback_result;
    int32_t callback_result;
    int32_t count_result;
    int32_t notify_result;
    int32_t check_result;
    uint32_t run_owner_on_start;
    uint32_t thread_delete_calls;
    uint32_t callback_delete_calls;
    uint32_t callback_entry_calls;
    uint32_t wait_calls;
    SceKernelThreadEntry owner_entry;
    SceKernelCallbackFunction callback_entry;
    void *callback_common;
} HostConfig;

static HostConfig host;

static void host_reset(void) {
    memset(&host, 0, sizeof(host));
    host.caller_uid = 10;
    host.created_thread_uid = 21;
    host.callback_uid = 31;
    host.create_thread_result = 21;
    host.start_result = 0;
    host.wait_result = 0;
    host.delete_thread_result = 0;
    host.create_callback_result = 31;
    host.delete_callback_result = 0;
    host.callback_result = 0;
    host.count_result = 0;
    host.notify_result = 0;
    host.check_result = 0;
    host.run_owner_on_start = 1;
}

SceUID sceKernelGetThreadId(void) {
    return host.caller_uid;
}

SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry,
                             int initPriority, int stackSize, SceUInt attr,
                             SceKernelThreadOptParam *option) {
    if (name == NULL || initPriority != 0x20 || stackSize != 0x4000 ||
        attr != PSP_THREAD_ATTR_USER || option != NULL)
        return -90;
    host.owner_entry = entry;
    return host.create_thread_result;
}

int sceKernelStartThread(SceUID thread, SceSize arglen, void *argp) {
    int result;
    if (thread != host.created_thread_uid || arglen != 0 || argp != NULL)
        return -91;
    result = host.start_result;
    if (result == 0 && host.run_owner_on_start != 0u) {
        SceUID previous = host.caller_uid;
        host.caller_uid = host.created_thread_uid;
        (void)host.owner_entry(0u, NULL);
        host.caller_uid = previous;
    }
    return result;
}

int sceKernelWaitThreadEnd(SceUID thread, SceUInt *timeout) {
    if (thread != host.created_thread_uid || timeout == NULL || *timeout != 2000000u)
        return -92;
    ++host.wait_calls;
    *timeout = 123456u;
    return host.wait_result;
}

int sceKernelDeleteThread(SceUID thread) {
    if (thread != host.created_thread_uid) return -93;
    ++host.thread_delete_calls;
    return host.delete_thread_result;
}

int sceKernelReferThreadStatus(SceUID thread, SceKernelThreadInfo *info) {
    uint8_t *bytes = (uint8_t *)info;
    if (thread != host.created_thread_uid || info == NULL ||
        info->size != sizeof(*info))
        return -94;
    memset(bytes + sizeof(info->size), 0x37,
           sizeof(*info) - sizeof(info->size));
    return 0;
}

int sceKernelCreateCallback(const char *name, SceKernelCallbackFunction func,
                            void *arg) {
    if (name == NULL || func == NULL || arg != (void *)&g_callback_common)
        return -95;
    host.callback_entry = func;
    host.callback_common = arg;
    return host.create_callback_result;
}

int sceKernelReferCallbackStatus(SceUID callback, SceKernelCallbackInfo *info) {
    uint8_t *bytes = (uint8_t *)info;
    if (callback != host.callback_uid || info == NULL ||
        info->size != sizeof(*info))
        return -96;
    memset(bytes + sizeof(info->size), 0x63,
           sizeof(*info) - sizeof(info->size));
    return host.callback_result;
}

int sceKernelDeleteCallback(SceUID callback) {
    if (callback != host.callback_uid) return -97;
    ++host.callback_delete_calls;
    return host.delete_callback_result;
}

int sceKernelNotifyCallback(SceUID callback, int arg2) {
    if (callback != host.callback_uid ||
        ((uint32_t)arg2 != CALLBACK_ARG_FIRST &&
         (uint32_t)arg2 != (uint32_t)CALLBACK_ARG_SECOND))
        return -98;
    return host.notify_result;
}

int sceKernelGetCallbackCount(SceUID callback) {
    if (callback != host.callback_uid) return -99;
    return host.count_result;
}

int sceKernelCheckCallback(void) {
    return host.check_result;
}

void psprecomp_capture_thread_context(uint32_t *destination) {
    uint32_t *words = destination;
    unsigned index;
    for (index = 0; index < sizeof(ThreadContext) / sizeof(uint32_t); ++index)
        words[index] = 0xC0000000u + index;
}

int psprecomp_callback_entry(int arg1, int arg2, void *common) {
    (void)arg1;
    (void)arg2;
    (void)common;
    ++host.callback_entry_calls;
    return 0;
}

static int failures;

#define CHECK(condition, label) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL %s at %s:%d\n", label, __FILE__, __LINE__); \
        ++failures; \
    } \
} while (0)

typedef struct GuardedRecord {
    uint32_t before[2];
    CallbackProbeRecord record;
    uint32_t after[2];
} GuardedRecord;

static void test_start_failure(void) {
    host_reset();
    host.start_result = -0x1234;
    host.run_owner_on_start = 0u;
    CHECK(module_start(0u, NULL) == 0, "start-failure module_start");
    CHECK(g_record.owner_start_result == -0x1234, "start-failure result recorded");
    CHECK(g_record.owner_delete_attempted == 1u, "start-failure delete attempted");
    CHECK(g_record.owner_thread_retired == 1u, "start-failure successful retirement");
    CHECK(host.thread_delete_calls == 1u, "start-failure deleted only created UID");
    CHECK(host.wait_calls == 0u, "start-failure did not wait");
    CHECK(module_stop(0u, NULL) == 0, "start-failure safe stop");
}

static void test_start_failure_query(void) {
    GuardedRecord output;
    int result;
    host_reset();
    host.start_result = -0x1234;
    host.run_owner_on_start = 0u;
    CHECK(module_start(0u, NULL) == 0, "start-failure query module_start");
    memset(&output, 0xA9, sizeof(output));
    output.before[0] = 0x12345678u;
    output.before[1] = 0x9ABCDEF0u;
    output.after[0] = 0x11223344u;
    output.after[1] = 0x55667788u;
    result = psprecomp_callback_probe_query(&output.record, sizeof(output.record));
    CHECK(result == (int)sizeof(output.record), "start-failure query length");
    CHECK(output.before[0] == 0x12345678u && output.before[1] == 0x9ABCDEF0u,
          "query preserves leading canary");
    CHECK(output.after[0] == 0x11223344u && output.after[1] == 0x55667788u,
          "query preserves trailing canary");
    CHECK(output.record.checksum == checksum_record(&output.record),
          "query returns checksum of copied snapshot");
    CHECK(module_stop(0u, NULL) == 0, "start-failure query safe stop");
}

static void test_normal_and_query(void) {
    GuardedRecord first;
    GuardedRecord second;
    GuardedRecord repeated;
    int result;
    host_reset();
    CHECK(module_start(0u, NULL) == 0, "normal module_start");
    CHECK(host.wait_calls == 1u, "normal successful join attempted");
    CHECK(host.thread_delete_calls == 1u && g_record.owner_thread_retired == 1u,
          "normal owner retired after zero join");
    CHECK(host.callback_delete_calls == 1u && g_record.callback_retired == 1u,
          "normal owned callback retired");
    CHECK(host.callback_entry_calls == 0u,
          "assembly callback entry was not invoked by host API stub");
    CHECK(host.callback_entry == psprecomp_callback_entry &&
          host.callback_common == (void *)&g_callback_common,
          "actual owner supplied callback registration arguments");
    CHECK(g_record.owner_thread_uid == host.created_thread_uid,
          "owner GetThreadId matches created thread UID");
    CHECK(g_record.owner_thread_info_before.result == 0 &&
          g_record.owner_thread_info_after.result == 0,
          "owner before/after ReferThreadStatus succeed for owner UID");
    CHECK(g_record.owner_thread_info_before.caller_thread_uid == host.created_thread_uid &&
          g_record.owner_thread_info_after.caller_thread_uid == host.created_thread_uid,
          "owner status references execute under created owner UID");

    memset(&first, 0xA9, sizeof(first));
    first.before[0] = 0x12345678u;
    first.before[1] = 0x9ABCDEF0u;
    first.after[0] = 0x11223344u;
    first.after[1] = 0x55667788u;
    result = psprecomp_callback_probe_query(&first.record, sizeof(first.record));
    CHECK(result == (int)sizeof(first.record), "normal query length");
    CHECK(first.before[0] == 0x12345678u && first.before[1] == 0x9ABCDEF0u,
          "normal query preserves leading canary");
    CHECK(first.after[0] == 0x11223344u && first.after[1] == 0x55667788u,
          "normal query preserves trailing canary");
    CHECK(first.record.checksum == checksum_record(&first.record),
          "normal query checksum");
    CHECK(first.record.refer_after_create.before_after[0] == GUARD_A &&
          first.record.refer_after_create.after_after[1] == GUARD_D,
          "callback status stub leaves adjacent guards intact");
    CHECK(first.record.owner_thread_info_before.before_after[0] == 0xCB71A001u &&
          first.record.owner_thread_info_before.after_after[1] == 0xCB71B002u,
          "thread status stub leaves adjacent guards intact");
    result = psprecomp_callback_probe_query(&repeated.record, sizeof(repeated.record));
    CHECK(result == (int)sizeof(repeated.record) &&
          memcmp(&first.record, &repeated.record, sizeof(first.record)) == 0,
          "unchanged quiescent state yields identical copied snapshot");

    g_callback_common.event_count = 1u;
    g_callback_common.event_overflow_count = 23u;
    g_callback_common.events[0].published_sequence = 7u;
    g_callback_common.events[0].callback_arg1 = 0xAA55AA55u;
    g_callback_common.event_guard_before[0] = EVENT_GUARD_A;
    g_callback_common.event_guard_before[1] = EVENT_GUARD_B;
    g_callback_common.event_guard_after[0] = EVENT_GUARD_C;
    g_callback_common.event_guard_after[1] = EVENT_GUARD_D;
    result = psprecomp_callback_probe_query(&second.record, sizeof(second.record));
    CHECK(result == (int)sizeof(second.record), "seeded-ring query length");
    CHECK(second.record.event_count == 1u && second.record.event_overflow_count == 23u,
          "query copies seeded count and overflow observation");
    CHECK(second.record.events[0].published_sequence == 7u &&
          second.record.events[0].callback_arg1 == 0xAA55AA55u,
          "query copies seeded event bytes");
    CHECK(second.record.event_guard_before_after[0] == EVENT_GUARD_A &&
          second.record.event_guard_after_after[1] == EVENT_GUARD_D,
          "query copies ring guard observations");
    CHECK(second.record.checksum == checksum_record(&second.record),
          "seeded-ring query checksum");

    CHECK(psprecomp_callback_probe_query(NULL, sizeof(second.record)) == -1,
          "query rejects null destination");
    CHECK(psprecomp_callback_probe_query(&second.record, sizeof(second.record) - 1u) == -2,
          "query rejects undersized destination");
    g_callback_common.event_active_count = 1u;
    CHECK(psprecomp_callback_probe_query(&second.record, sizeof(second.record)) == -4,
          "query refuses active callback writer");
    g_callback_common.event_active_count = 0u;

    CHECK(module_stop(0u, NULL) == 0, "normal safe stop after callback retirement");
}

static void test_unresolved_join(void) {
    GuardedRecord output;
    host_reset();
    host.run_owner_on_start = 0u;
    host.wait_result = -0x5678;
    CHECK(module_start(0u, NULL) == 0, "unresolved join module_start returns");
    CHECK(g_record.owner_wait_result == -0x5678, "unresolved wait result recorded");
    CHECK(g_record.owner_delete_attempted == 0u && host.thread_delete_calls == 0u,
          "unresolved owner is not deleted");
    CHECK(psprecomp_callback_probe_query(&output.record, sizeof(output.record)) == -3,
          "unresolved owner blocks query");
    CHECK(module_stop(0u, NULL) != 0, "unresolved owner blocks unload");
}

static void test_completed_worker_timeout(void) {
    host_reset();
    host.wait_result = -0x5678;
    CHECK(module_start(0u, NULL) == 0, "completed-worker timeout module_start");
    CHECK(g_record.owner_completed == 1u && g_record.owner_thread_retired == 0u,
          "worker completion does not imply thread retirement");
    CHECK(host.thread_delete_calls == 0u, "timed-out owner is not deleted");
    CHECK(module_stop(0u, NULL) != 0, "completed but unjoined owner blocks unload");
}

static void test_live_callback_refusal(void) {
    host_reset();
    host.delete_callback_result = -0x6789;
    CHECK(module_start(0u, NULL) == 0, "callback-delete failure module_start");
    CHECK(g_record.callback_created == 1u && g_record.callback_retired == 0u,
          "failed callback delete remains live");
    CHECK(g_record.owner_thread_retired == 1u, "owner thread retired after callback delete failure");
    CHECK(module_stop(0u, NULL) != 0, "live owned callback blocks unload");
}

static void test_live_thread_refusal(void) {
    host_reset();
    host.delete_thread_result = -0x789A;
    CHECK(module_start(0u, NULL) == 0, "thread-delete failure module_start");
    CHECK(g_record.callback_retired == 1u && g_record.owner_thread_retired == 0u,
          "failed thread delete preserves live thread state");
    CHECK(module_stop(0u, NULL) != 0, "live owned thread blocks unload");
}

static void test_active_callback_refusal(void) {
    host_reset();
    CHECK(module_start(0u, NULL) == 0, "active callback module_start");
    g_callback_common.event_active_count = 1u;
    CHECK(module_stop(0u, NULL) != 0, "active callback count blocks unload");
    g_callback_common.event_active_count = 0u;
    CHECK(module_stop(0u, NULL) == 0, "quiescent retired module may stop");
}

int main(void) {
    test_start_failure();
    test_start_failure_query();
    test_normal_and_query();
    test_unresolved_join();
    test_completed_worker_timeout();
    test_live_callback_refusal();
    test_live_thread_refusal();
    test_active_callback_refusal();
    if (failures != 0) {
        fprintf(stderr, "{\"status\":\"failed\",\"failures\":%d}\n", failures);
        return 1;
    }
    printf("{\"status\":\"passed\",\"cases\":8,\"callback_assembly_executed\":false,\"callback_api_stubs\":true,\"source\":\"callback_probe.c\"}\n");
    return 0;
}
