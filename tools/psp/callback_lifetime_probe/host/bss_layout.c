/* SPDX-License-Identifier: MIT
 * Emit offsets from the real probe declarations. Including host_test.c keeps
 * CallbackProbeRecord and related types in one translation unit with their
 * actual definitions; its main is renamed and never executed.
 */
#define main psprecomp_host_test_main_not_run
#include "host_test.c"
#undef main

#include <stdio.h>

static void emit_number(const char *name, size_t value, int *first) {
    printf("%s\"%s\":%zu", *first ? "" : ",", name, value);
    *first = 0;
}

#define EMIT_FIELD(type, field) emit_number(#field, offsetof(type, field), &first)

int main(void) {
    int first;
    printf("{\"schema\":1,\"module_name\":\"psprecomp_cbprobe\",");
    first = 1;
    printf("\"types\":{");
    emit_number("record_size", sizeof(CallbackProbeRecord), &first);
    emit_number("common_size", sizeof(CallbackCommonState), &first);
    emit_number("common_header_size", sizeof(CallbackCommonHeader), &first);
    emit_number("event_size", sizeof(CallbackEvent), &first);
    emit_number("event_capacity", CALLBACK_EVENT_CAPACITY, &first);
    emit_number("callback_info_size", sizeof(SceKernelCallbackInfo), &first);
    printf("},\"constants\":{");
    first = 1;
    emit_number("probe_magic", PROBE_MAGIC, &first);
    emit_number("probe_schema", PROBE_SCHEMA, &first);
    emit_number("common_tag", CALLBACK_COMMON_TAG, &first);
    emit_number("event_guard_a", EVENT_GUARD_A, &first);
    emit_number("event_guard_b", EVENT_GUARD_B, &first);
    emit_number("event_guard_c", EVENT_GUARD_C, &first);
    emit_number("event_guard_d", EVENT_GUARD_D, &first);
    printf("},\"record_fields\":{");
    first = 1;
    EMIT_FIELD(CallbackProbeRecord, magic);
    EMIT_FIELD(CallbackProbeRecord, schema);
    EMIT_FIELD(CallbackProbeRecord, record_size);
    EMIT_FIELD(CallbackProbeRecord, completed);
    EMIT_FIELD(CallbackProbeRecord, owner_create_result);
    EMIT_FIELD(CallbackProbeRecord, owner_thread_created);
    EMIT_FIELD(CallbackProbeRecord, owner_thread_started);
    EMIT_FIELD(CallbackProbeRecord, owner_thread_retired);
    EMIT_FIELD(CallbackProbeRecord, owner_thread_uid);
    EMIT_FIELD(CallbackProbeRecord, owner_start_result);
    EMIT_FIELD(CallbackProbeRecord, owner_wait_result);
    EMIT_FIELD(CallbackProbeRecord, owner_delete_result);
    EMIT_FIELD(CallbackProbeRecord, owner_delete_attempted);
    EMIT_FIELD(CallbackProbeRecord, owner_completed);
    EMIT_FIELD(CallbackProbeRecord, callback_create_result);
    EMIT_FIELD(CallbackProbeRecord, callback_created);
    EMIT_FIELD(CallbackProbeRecord, callback_retired);
    EMIT_FIELD(CallbackProbeRecord, callback_uid);
    EMIT_FIELD(CallbackProbeRecord, callback_function_address);
    EMIT_FIELD(CallbackProbeRecord, callback_common_address);
    EMIT_FIELD(CallbackProbeRecord, callback_common_initial);
    EMIT_FIELD(CallbackProbeRecord, callback_common_after);
    EMIT_FIELD(CallbackProbeRecord, delete_callback);
    EMIT_FIELD(CallbackProbeRecord, event_count);
    EMIT_FIELD(CallbackProbeRecord, event_overflow_count);
    EMIT_FIELD(CallbackProbeRecord, event_guard_before_initial);
    EMIT_FIELD(CallbackProbeRecord, event_guard_before_after);
    EMIT_FIELD(CallbackProbeRecord, event_guard_after_initial);
    EMIT_FIELD(CallbackProbeRecord, event_guard_after_after);
    EMIT_FIELD(CallbackProbeRecord, events);
    EMIT_FIELD(CallbackProbeRecord, checksum);
    emit_number("delete_callback_result",
                offsetof(CallbackProbeRecord, delete_callback) +
                    offsetof(ApiObservation, result), &first);
    printf("},\"common_fields\":{");
    first = 1;
    EMIT_FIELD(CallbackCommonState, tag);
    EMIT_FIELD(CallbackCommonState, sequence);
    EMIT_FIELD(CallbackCommonState, owner_thread_uid);
    EMIT_FIELD(CallbackCommonState, reserved);
    EMIT_FIELD(CallbackCommonState, event_count);
    EMIT_FIELD(CallbackCommonState, event_overflow_count);
    EMIT_FIELD(CallbackCommonState, event_active_count);
    EMIT_FIELD(CallbackCommonState, event_guard_before);
    EMIT_FIELD(CallbackCommonState, events);
    EMIT_FIELD(CallbackCommonState, event_guard_after);
    printf("},\"event_fields\":{");
    first = 1;
    EMIT_FIELD(CallbackEvent, published_sequence);
    EMIT_FIELD(CallbackEvent, callback_arg1);
    EMIT_FIELD(CallbackEvent, callback_arg2);
    EMIT_FIELD(CallbackEvent, callback_common);
    EMIT_FIELD(CallbackEvent, helper_thread_uid);
    EMIT_FIELD(CallbackEvent, entry_gp);
    EMIT_FIELD(CallbackEvent, entry_sp);
    EMIT_FIELD(CallbackEvent, entry_ra);
    EMIT_FIELD(CallbackEvent, entry_s);
    EMIT_FIELD(CallbackEvent, entry_fp);
    EMIT_FIELD(CallbackEvent, callback_return_value);
    printf("},\"private_flags\":[");
    printf("{\"name\":\"g_probe_sequence_resolved\",\"size\":%zu},",
           sizeof(g_probe_sequence_resolved));
    printf("{\"name\":\"g_module_start_completed\",\"size\":%zu},",
           sizeof(g_module_start_completed));
    printf("{\"name\":\"g_owner_thread_created\",\"size\":%zu},",
           sizeof(g_owner_thread_created));
    printf("{\"name\":\"g_owner_thread_retired\",\"size\":%zu},",
           sizeof(g_owner_thread_retired));
    printf("{\"name\":\"g_callback_created\",\"size\":%zu},",
           sizeof(g_callback_created));
    printf("{\"name\":\"g_callback_retired\",\"size\":%zu}",
           sizeof(g_callback_retired));
    printf("]}\n");
    return ferror(stdout) ? 1 : 0;
}

#undef EMIT_FIELD
