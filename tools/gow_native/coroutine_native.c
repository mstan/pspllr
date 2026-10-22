/* SPDX-License-Identifier: GPL-3.0-only
 * Private-runner fixture for the donor's actual rt_co_switch on its Kernel
 * scheduler, thread fiber, UID and allocator. Generated copies stay on G:.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rt_kernel.h"

#define NATIVE_PARENT_ENTRY 0x0A000100u
#define NATIVE_CHILD_TARGET 0x088E45F0u
#define NATIVE_CHILD_YIELD_RA 0x088E3C8Cu
#define NATIVE_CALLER_RA 0x088DF1F8u
#define NATIVE_SWAP_SLOT 0x08B36148u
#define NATIVE_OBJECT_SLOT 0x08B36150u
#define NATIVE_FRAME_BYTES 0x60u
#define NATIVE_FRAME_WORDS 24u
#define NATIVE_STACK_BYTES 0x1000u
#define NATIVE_FIXTURE_ID 2u

typedef struct NativeObservation {
    const char *phase;
    uint32_t uid;
    uint32_t gpr[32];
    uint32_t fpr[32];
    uint32_t swap_slot;
    uint32_t object_slot;
    uint32_t parent_frame;
    uint32_t child_frame;
    uint32_t parent_words[NATIVE_FRAME_WORDS];
    uint32_t child_words[NATIVE_FRAME_WORDS];
    int scheduler_thread_matches;
    int parent_fiber_active;
} NativeObservation;

static NativeObservation g_observations[4];
static unsigned g_observation_count;
static KThread *g_parent_thread;
static RtFiber *g_parent_fiber;
static uint32_t g_parent_uid;
static uint32_t g_parent_frame;
static uint32_t g_child_frame;
static uint32_t g_child_initial_frame;
static uint32_t g_child_yield_frame;
static uint32_t g_child_stack_base;
static uint32_t g_child_stack_bytes;
static uint32_t g_object_address;
static uint32_t g_switch_calls;
static uint32_t g_child_entries;
static int g_lookup_enabled;
static int g_parent_done;
static int g_failed;
static const char *g_injection = "none";
static const char *g_scenario = "frozen";
static char g_failure[192];

static void native_fail(const char *message) {
    if (!g_failed) {
        g_failed = 1;
        strncpy(g_failure, message, sizeof(g_failure) - 1u);
        g_failure[sizeof(g_failure) - 1u] = '\0';
    }
}

static int native_require(int condition, const char *message) {
    if (!condition) native_fail(message);
    return condition;
}

static void native_capture(const char *phase, RtCtx *context) {
    NativeObservation *out;
    unsigned index;
    if (g_observation_count >= sizeof(g_observations) / sizeof(g_observations[0])) {
        native_fail("too many observation events");
        return;
    }
    out = &g_observations[g_observation_count++];
    memset(out, 0, sizeof(*out));
    out->phase = phase;
    out->uid = k_cur ? (uint32_t)k_cur->uid : 0u;
    for (index = 0; index < 32u; ++index) {
        out->gpr[index] = context->r[index];
        out->fpr[index] = context->fpr[index].i;
    }
    out->swap_slot = rt_r32(NATIVE_SWAP_SLOT);
    out->object_slot = rt_r32(NATIVE_OBJECT_SLOT);
    out->parent_frame = g_parent_frame;
    out->child_frame = g_child_frame;
    for (index = 0; index < NATIVE_FRAME_WORDS; ++index) {
        out->parent_words[index] = rt_r32(g_parent_frame + index * 4u);
        out->child_words[index] = rt_r32(g_child_frame + index * 4u);
    }
    out->scheduler_thread_matches = k_cur != NULL && k_cur == g_parent_thread &&
                                    (uint32_t)k_cur->uid == g_parent_uid;
    out->parent_fiber_active = k_cur != NULL && k_cur->fiber == g_parent_fiber;
}

static void native_seed_parent(RtCtx *context) {
    uint32_t stack_pointer = context->r[29];
    unsigned index;
    for (index = 1; index < 32u; ++index) {
        context->r[index] = 0x11000000u + NATIVE_FIXTURE_ID * 0x00100000u + index * 0x101u;
        context->fpr[index].i = 0x3F000000u + NATIVE_FIXTURE_ID * 0x00010000u + index * 0x101u;
    }
    context->r[4] = 0xA0001000u + NATIVE_FIXTURE_ID;
    context->r[5] = 0xA0002000u + NATIVE_FIXTURE_ID;
    context->r[29] = stack_pointer;
    context->r[31] = NATIVE_CALLER_RA;
}

static void native_seed_parent_frame(uint32_t frame) {
    unsigned index;
    for (index = 0; index < NATIVE_FRAME_WORDS; ++index)
        rt_w32(frame + index * 4u, 0xCCCCCCCCu);
}

static void native_seed_child_frame(uint32_t frame) {
    uint32_t words[NATIVE_FRAME_WORDS];
    unsigned index;
    memset(words, 0, sizeof(words));
    words[0] = 0xB0001000u + NATIVE_FIXTURE_ID;
    words[1] = NATIVE_CHILD_TARGET;
    for (index = 0; index < 8u; ++index)
        words[2u + index] = 0xB1000000u + NATIVE_FIXTURE_ID * 0x10000u + index * 0x101u;
    words[10] = 0xB2000000u + NATIVE_FIXTURE_ID;
    words[11] = NATIVE_CHILD_TARGET;
    for (index = 0; index < 12u; ++index)
        words[12u + index] = 0x3F800000u + NATIVE_FIXTURE_ID * 0x10000u + index * 0x101u;
    for (index = 0; index < NATIVE_FRAME_WORDS; ++index)
        rt_w32(frame + index * 4u, words[index]);
}

static int native_range_contains(uint32_t base, uint32_t size, uint32_t address,
                                 uint32_t length) {
    uint64_t end = (uint64_t)base + size;
    uint64_t requested_end = (uint64_t)address + length;
    return size != 0u && requested_end >= address && address >= base && requested_end <= end;
}

static void native_child_entry(RtCtx *context) {
    ++g_child_entries;
    native_require(k_cur != NULL && k_cur == g_parent_thread, "child did not run on the actual parent Kernel thread");
    native_require((uint32_t)k_cur->uid == g_parent_uid, "child Kernel thread UID changed");
    native_require(k_cur->fiber != g_parent_fiber, "child did not enter on the donor coroutine fiber");
    native_require(context->r[29] == g_child_frame + NATIVE_FRAME_BYTES, "restored child SP does not point to its allocated frame end");
    native_require(context->r[5] == NATIVE_CHILD_TARGET && context->r[31] == NATIVE_CHILD_TARGET,
                   "child entry continuation differs from the selected LLE callsite");
    if (strcmp(g_injection, "wrong-register") == 0) context->r[16] ^= 1u;
    native_capture("child_entry", context);

    /* Match the second strict-LLE call: B's restored context calls the switch
     * again at a distinct real continuation and returns to saved A. */
    context->r[31] = NATIVE_CHILD_YIELD_RA;
    if (strcmp(g_scenario, "different-sp") == 0) {
        unsigned index;
        if (!native_require(g_child_yield_frame + NATIVE_FRAME_BYTES == g_child_initial_frame,
                            "second child frame is not exactly one frame below its initial frame")) return;
        if (!native_require(native_range_contains(g_child_stack_base, g_child_stack_bytes,
                                                  g_child_yield_frame, NATIVE_FRAME_BYTES),
                            "second child frame is outside its k_alloc-owned stack")) return;
        g_child_frame = g_child_yield_frame;
        context->r[29] = g_child_frame + NATIVE_FRAME_BYTES;
        for (index = 0; index < NATIVE_FRAME_WORDS; ++index)
            rt_w32(g_child_frame + index * 4u, 0u);
    }
    native_capture("child_yield", context);
    ++g_switch_calls;
    rt_co_switch(context, NATIVE_SWAP_SLOT, NATIVE_OBJECT_SLOT);
    native_fail("child coroutine unexpectedly resumed during the bounded pair");
}

static void native_parent_entry(RtCtx *context) {
    uint32_t original_sp;
    KThread *thread;
    if (!native_require(k_cur != NULL, "parent entry ran outside a Kernel thread")) return;
    thread = k_cur;
    if (!native_require((uint32_t)thread->uid == g_parent_uid && thread == g_parent_thread,
                        "scheduler did not enter the created parent UID")) return;
    original_sp = context->r[29];
    if (!native_require(native_range_contains(thread->stack_addr, thread->stack_size,
                                             original_sp, 1u),
                        "parent SP is outside the Kernel-allocated thread stack")) return;
    g_parent_frame = original_sp - NATIVE_FRAME_BYTES;
    if (!native_require((g_parent_frame & 15u) == 0u &&
                        native_range_contains(thread->stack_addr, thread->stack_size,
                                              g_parent_frame, NATIVE_FRAME_BYTES),
                        "parent save frame is not legal allocated stack memory")) return;

    g_parent_fiber = thread->fiber;
    native_seed_parent_frame(g_parent_frame);
    native_seed_parent(context);
    native_capture("parent_before", context);
    ++g_switch_calls;
    rt_co_switch(context, NATIVE_SWAP_SLOT, NATIVE_OBJECT_SLOT);

    if (strcmp(g_injection, "wrong-frame") == 0)
        rt_w32(g_parent_frame + 8u, rt_r32(g_parent_frame + 8u) ^ 1u);
    native_capture("parent_after", context);
    native_require(k_cur == thread && (uint32_t)k_cur->uid == g_parent_uid,
                   "reciprocal switch returned on a different Kernel thread");
    native_require(k_cur->fiber == g_parent_fiber,
                   "reciprocal switch did not return to the scheduler-owned parent fiber");
    native_require(context->r[29] == original_sp && context->r[5] == NATIVE_CALLER_RA &&
                   context->r[31] == NATIVE_CALLER_RA,
                   "parent SP or JRa1 continuation was not restored");
    g_parent_done = 1;
}

static void native_write_hex(FILE *output, uint32_t value) {
    fprintf(output, "\"0x%08X\"", (unsigned)value);
}

static void native_write_words(FILE *output, const uint32_t *values, unsigned count) {
    unsigned index;
    fputc('[', output);
    for (index = 0; index < count; ++index) {
        if (index) fputc(',', output);
        native_write_hex(output, values[index]);
    }
    fputc(']', output);
}

static void native_write_observation(FILE *output, const NativeObservation *item) {
    fprintf(output, "{\"phase\":\"%s\",\"uid\":%u,\"gpr\":", item->phase, item->uid);
    native_write_words(output, item->gpr, 32u);
    fprintf(output, ",\"fpr\":");
    native_write_words(output, item->fpr, 32u);
    fprintf(output, ",\"swap_slot\":");
    native_write_hex(output, item->swap_slot);
    fprintf(output, ",\"object_slot\":");
    native_write_hex(output, item->object_slot);
    fprintf(output, ",\"parent_frame\":");
    native_write_hex(output, item->parent_frame);
    fprintf(output, ",\"child_frame\":");
    native_write_hex(output, item->child_frame);
    fprintf(output, ",\"parent_frame_words\":");
    native_write_words(output, item->parent_words, NATIVE_FRAME_WORDS);
    fprintf(output, ",\"child_frame_words\":");
    native_write_words(output, item->child_words, NATIVE_FRAME_WORDS);
    fprintf(output, ",\"scheduler_thread_matches\":%s,\"parent_fiber_active\":%s}",
            item->scheduler_thread_matches ? "true" : "false",
            item->parent_fiber_active ? "true" : "false");
}

static int native_write_report(const char *path, int scheduler_result) {
    FILE *output = fopen(path, "wb");
    unsigned index;
    int pass;
    if (!output) return 0;
    pass = !g_failed && g_parent_done && g_observation_count == 4u &&
           g_switch_calls == 2u && g_child_entries == 1u &&
           scheduler_result == RT_ABORT_DEADLOCK;
    fprintf(output, "{\"schema\":\"psprecomp.gow-coroutine.native.v1\",\"status\":\"%s\","
                    "\"injection\":\"%s\",\"scenario\":\"roundtrip-a-to-b\","
                    "\"yield_frame_scenario\":\"%s\","
                    "\"dispatch\":\"KernelScheduler+rt_co_switch+co_main\","
                    "\"routine_image_start\":\"0x08A157B8\",\"routine_image_end\":\"0x08A158A0\","
                    "\"guest_mips_steps\":0,\"actual_rt_co_switch_calls\":%u,"
                    "\"co_main_child_entries\":%u,\"event_order\":[",
            pass ? "pass" : "fail", g_injection, g_scenario, g_switch_calls, g_child_entries);
    for (index = 0; index < g_observation_count; ++index) {
        if (index) fputc(',', output);
        fprintf(output, "\"%s\"", g_observations[index].phase);
    }
    fprintf(output, "],\"parent_uid\":%u,\"parent_stack_base\":", g_parent_uid);
    native_write_hex(output, g_parent_thread ? g_parent_thread->stack_addr : 0u);
    fprintf(output, ",\"parent_stack_size\":%u,\"child_stack_base\":",
            g_parent_thread ? g_parent_thread->stack_size : 0u);
    native_write_hex(output, g_child_stack_base);
    fprintf(output, ",\"child_stack_size\":%u,\"child_initial_frame\":", g_child_stack_bytes);
    native_write_hex(output, g_child_initial_frame);
    fprintf(output, ",\"object_allocation\":");
    native_write_hex(output, g_object_address);
    fprintf(output, ",\"scheduler_result\":%d,\"scheduler_drain\":\"expected_no_ready_threads_after_parent_exit\","
                    "\"failure\":\"%s\",\"events\":[", scheduler_result, g_failure);
    for (index = 0; index < g_observation_count; ++index) {
        if (index) fputc(',', output);
        native_write_observation(output, &g_observations[index]);
    }
    fprintf(output, "]}\n");
    if (fclose(output) != 0) return 0;
    return pass;
}

RtFunc rt_coroutine_native_lookup(uint32_t address) {
    if (!g_lookup_enabled) return NULL;
    address &= RT_ADDR_MASK;
    if (address == (NATIVE_PARENT_ENTRY & RT_ADDR_MASK)) return native_parent_entry;
    if (address == (NATIVE_CHILD_TARGET & RT_ADDR_MASK)) return native_child_entry;
    return NULL;
}

int rt_coroutine_native_run(const char *image_path, const char *output_path,
                            const char *injection, const char *scenario) {
    KThread *parent;
    uint32_t child_stack, game_object;
    int scheduler_result;
    if (!image_path || !output_path || !injection || !scenario) return 64;
    if (strcmp(injection, "none") != 0 && strcmp(injection, "wrong-register") != 0 &&
        strcmp(injection, "wrong-frame") != 0) return 64;
    if (strcmp(scenario, "frozen") != 0 && strcmp(scenario, "different-sp") != 0) return 64;
    memset(g_observations, 0, sizeof(g_observations));
    g_observation_count = 0u;
    g_parent_thread = NULL;
    g_parent_fiber = NULL;
    g_parent_uid = 0u;
    g_parent_frame = 0u;
    g_child_frame = 0u;
    g_child_initial_frame = 0u;
    g_child_yield_frame = 0u;
    g_child_stack_base = 0u;
    g_child_stack_bytes = 0u;
    g_object_address = 0u;
    g_switch_calls = 0u;
    g_child_entries = 0u;
    g_lookup_enabled = 1;
    g_parent_done = 0;
    g_failed = 0;
    g_failure[0] = '\0';
    g_injection = injection;
    g_scenario = scenario;

    if (!rt_load_image(image_path, NULL)) return 1;
    rt_hle_init(RT_HLE_BOOT, RT_IMAGE_BASE + RT_IMAGE_SIZE, 0u);
    if (NATIVE_SWAP_SLOT < RT_IMAGE_BASE || NATIVE_OBJECT_SLOT + 4u > RT_IMAGE_BASE + RT_IMAGE_SIZE)
        return 1;

    parent = k_thread_create("coroutine-native-parent", NATIVE_PARENT_ENTRY,
                             0x20, 0x4000, 0x80000000u);
    if (!parent || parent->uid <= 0) return 1;
    g_parent_thread = parent;
    g_parent_uid = (uint32_t)parent->uid;
    if (k_obj_get(parent->uid, OBJ_THREAD) != parent) return 1;
    k_thread_start(parent, 0u, 0u);

    child_stack = k_alloc(NATIVE_STACK_BYTES, 0, 0x100u);
    game_object = k_alloc(0x100u, 0, 0x100u);
    if (!child_stack || !game_object) return 1;
    g_child_stack_base = child_stack;
    g_child_stack_bytes = NATIVE_STACK_BYTES;
    g_child_frame = child_stack + NATIVE_STACK_BYTES - NATIVE_FRAME_BYTES;
    g_child_initial_frame = g_child_frame;
    if (strcmp(g_scenario, "different-sp") == 0) {
        if (g_child_frame < child_stack + 2u * NATIVE_FRAME_BYTES) return 1;
        g_child_yield_frame = g_child_frame - NATIVE_FRAME_BYTES;
        if (!native_range_contains(child_stack, NATIVE_STACK_BYTES,
                                   g_child_yield_frame, NATIVE_FRAME_BYTES)) return 1;
    }
    g_object_address = game_object;
    if ((g_child_frame & 15u) != 0u ||
        !native_range_contains(child_stack, NATIVE_STACK_BYTES, g_child_frame, NATIVE_FRAME_BYTES)) return 1;
    native_seed_child_frame(g_child_frame);
    rt_w32(game_object, 0x434F524Fu);
    rt_w32(NATIVE_SWAP_SLOT, g_child_frame);
    rt_w32(NATIVE_OBJECT_SLOT, game_object);

    scheduler_result = k_run_scheduler(5000u);
    if (!g_parent_done) native_fail("Kernel scheduler exited before the parent returned from the fiber pair");
    if (scheduler_result != RT_ABORT_DEADLOCK)
        native_fail("Kernel scheduler did not drain in the expected no-ready-thread state");
    if (!native_write_report(output_path, scheduler_result)) return 1;
    return 0;
}
