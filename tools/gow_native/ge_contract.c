/* SPDX-License-Identifier: GPL-3.0-only
 * Bounded synthetic GE device-contract caller for the owned GoW donor runtime.
 * This adapter contains no copied renderer implementation or game content.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rt_ge.h"
#include "rt_ge_internal.h"
#include "rt_internal.h"
#include "rt_kernel.h"

#define NATIVE_GE_ENTRY 0x0A000100u
#define FRAMEBUFFER_ADDRESS 0x04008000u
#define FRAMEBUFFER_WIDTH 512u
#define REGION_WIDTH 32u
#define REGION_HEIGHT 32u
#define FRAMEBUFFER_GUARD_ROWS 2u
#define SENTINEL 0xA5A5A5A5u
#define SOURCE_GUARD 0xDEADBEEFu
#define TEXTURE_WIDTH 8u
#define TEXTURE_HEIGHT 8u
#define TEXTURE_STRIDE_WORDS 16u
#define TEXTURE_GUARD_WORDS 4u
#define TEXTURE_STORAGE_WORDS (TEXTURE_GUARD_WORDS + TEXTURE_STRIDE_WORDS * TEXTURE_HEIGHT + TEXTURE_GUARD_WORDS)
#define HLE_NID_GE_LIST_ENQUEUE 0xAB49E76Au
#define HLE_LIBRARY_GE_USER "sceGe_user"
#define HLE_NAME_GE_LIST_ENQUEUE "sceGeListEnQueue"
#define TRANSFER_SOURCE_ADDRESS 0x08801000u

typedef struct {
    const char *name;
    uint32_t words[40];
    unsigned count;
} GePacket;

static int g_lookup_enabled;
static uint32_t g_list_address;
static uint32_t g_result;
static unsigned g_thread_entered;
static unsigned g_hle_entered;
static unsigned g_hle_returned;
static unsigned g_hle_calls;
static int g_thread_uid;
static int g_thread_status;
static int32_t g_thread_exit_status;
static uint32_t g_scheduler_result;
static uint32_t g_changed_pixels;
static int g_destination_guards_preserved;
static int g_source_guards_preserved;
static uint32_t g_texture_storage_base;
static uint32_t g_texture_address;
static int g_framebuffer_guards_preserved;
static int g_texture_contents_preserved;
static int g_texture_padding_guards_preserved;
static int g_texture_boundary_guards_preserved;
static const char *g_case;

static int is_transfer_case(const char *name) {
    return name && (!strcmp(name, "transfer") || !strcmp(name, "transfer-stride16"));
}

static int is_aligned_transfer_case(const char *name) {
    return name && !strcmp(name, "transfer-stride16");
}

static int is_textured_sprite_case(const char *name) {
    return name && !strcmp(name, "textured-sprite");
}

static unsigned transfer_stride_pixels(const char *name) {
    return is_aligned_transfer_case(name) ? 16u : 2u;
}

static unsigned transfer_storage_words(const char *name) {
    return is_aligned_transfer_case(name) ? 32u : 4u;
}

static int transfer_active_word(const char *name, unsigned index) {
    return is_aligned_transfer_case(name)
        ? (index == 0u || index == 1u || index == 16u || index == 17u)
        : (index < 4u);
}

static uint32_t ge_command(unsigned opcode, uint32_t data) {
    return ((uint32_t)opcode << 24) | (data & 0x00FFFFFFu);
}

static uint32_t ge_float_argument(float value) {
    union { float f; uint32_t u; } bits;
    bits.f = value;
    return bits.u >> 8;
}

static uint32_t texture_pixel(unsigned x, unsigned y) {
    return 0xFF000000u | ((x * 17u + y * 13u) << 16) | (y * 31u << 8) | (x * 29u);
}

static uint32_t expected_texture_storage_word(unsigned index) {
    int texel = (int)index - (int)TEXTURE_GUARD_WORDS;
    if (texel >= 0) {
        unsigned y = (unsigned)texel / TEXTURE_STRIDE_WORDS;
        unsigned x = (unsigned)texel % TEXTURE_STRIDE_WORDS;
        if (y < TEXTURE_HEIGHT && x < TEXTURE_WIDTH) return texture_pixel(x, y);
    }
    return SENTINEL;
}

static int packet_add(GePacket *packet, unsigned opcode, uint32_t data) {
    if (!packet || packet->count >= sizeof(packet->words) / sizeof(packet->words[0])) return 0;
    packet->words[packet->count++] = ge_command(opcode, data);
    return 1;
}

static int packet_build(const char *name, uint32_t vertex_address, uint32_t texture_address,
                        GePacket *packet) {
    uint32_t base = (vertex_address >> 8) & 0x000F0000u;
    memset(packet, 0, sizeof(*packet));
    packet->name = name;
    if (!strcmp(name, "sprite") || !strcmp(name, "clear-sprite")) {
        int clear = !strcmp(name, "clear-sprite");
        return packet_add(packet, 0x10, base) &&
               packet_add(packet, 0x9C, FRAMEBUFFER_ADDRESS & 0x00FFFFFFu) &&
               packet_add(packet, 0x9D, FRAMEBUFFER_WIDTH) &&
               packet_add(packet, 0xD2, 3) &&
               packet_add(packet, 0xD4, 0) &&
               packet_add(packet, 0xD5, 31u | (31u << 10)) &&
               packet_add(packet, 0x42, ge_float_argument(1.0f)) &&
               packet_add(packet, 0x43, ge_float_argument(1.0f)) &&
               packet_add(packet, 0x45, ge_float_argument(0.0f)) &&
               packet_add(packet, 0x46, ge_float_argument(0.0f)) &&
               packet_add(packet, 0x12, (1u << 23) | (3u << 7) | (7u << 2)) &&
               packet_add(packet, 0x01, vertex_address & 0x00FFFFFFu) &&
               (!clear || packet_add(packet, 0xD3, 1u | (1u << 8))) &&
               packet_add(packet, 0x04, (6u << 16) | 2u) &&
               (!clear || packet_add(packet, 0xD3, 0)) &&
               packet_add(packet, 0x0F, 0) && packet_add(packet, 0x0C, 0);
    }
    if (is_transfer_case(name)) {
        uint32_t stride = transfer_stride_pixels(name);
        return packet_add(packet, 0xB2, TRANSFER_SOURCE_ADDRESS & 0x00FFFFFFu) &&
               packet_add(packet, 0xB3, 0x00080000u | stride) &&
               packet_add(packet, 0xB4, FRAMEBUFFER_ADDRESS & 0x00FFFFFFu) &&
               packet_add(packet, 0xB5, 0x00040000u | stride) &&
               packet_add(packet, 0xEE, 0x401u) &&
               packet_add(packet, 0xEA, 1u) &&
               packet_add(packet, 0x0F, 0) && packet_add(packet, 0x0C, 0);
    }
    if (is_textured_sprite_case(name)) {
        uint32_t texture_buffer_width = ((texture_address >> 8) & 0x000F0000u) | TEXTURE_STRIDE_WORDS;
        uint32_t vertex_type = (1u << 23) | (3u << 7) | (7u << 2) | 3u;
        return packet_add(packet, 0x10, base) &&
               packet_add(packet, 0x9C, FRAMEBUFFER_ADDRESS & 0x00FFFFFFu) &&
               packet_add(packet, 0x9D, FRAMEBUFFER_WIDTH) &&
               packet_add(packet, 0xD2, 3u) &&
               packet_add(packet, 0xD4, 0u) &&
               packet_add(packet, 0xD5, 31u | (31u << 10)) &&
               packet_add(packet, 0x42, ge_float_argument(1.0f)) &&
               packet_add(packet, 0x43, ge_float_argument(1.0f)) &&
               packet_add(packet, 0x45, ge_float_argument(0.0f)) &&
               packet_add(packet, 0x46, ge_float_argument(0.0f)) &&
               packet_add(packet, 0x1E, 1u) &&
               packet_add(packet, 0xA0, texture_address & 0x00FFFFFFu) &&
               packet_add(packet, 0xA8, texture_buffer_width) &&
               packet_add(packet, 0xB8, 3u | (3u << 8)) &&
               packet_add(packet, 0xC0, 1u << 8) &&
               packet_add(packet, 0xC2, 0u) &&
               packet_add(packet, 0xC3, 3u) &&
               packet_add(packet, 0xC6, 0u) &&
               packet_add(packet, 0xC7, 1u | (1u << 8)) &&
               packet_add(packet, 0xC9, 3u | (1u << 8)) &&
               packet_add(packet, 0x12, vertex_type) &&
               packet_add(packet, 0x01, vertex_address & 0x00FFFFFFu) &&
               packet_add(packet, 0x04, (6u << 16) | 2u) &&
               packet_add(packet, 0x0F, 0u) && packet_add(packet, 0x0C, 0u);
    }
    return 0;
}

static int initialize_fixture_data(const GePacket *packet, uint32_t vertex_address) {
    uint32_t list_bytes = packet->count * 4u;
    uint32_t list = k_alloc(list_bytes, 0, 0x100u);
    if (!list || (list & 0x0F000000u) != 0x08000000u) return 0;
    g_list_address = list;
    for (unsigned i = 0; i < packet->count; ++i) rt_w32(list + i * 4u, packet->words[i]);

    if (!strcmp(packet->name, "sprite") || !strcmp(packet->name, "clear-sprite")) {
        const uint32_t vertices[8] = {
            0xFF0000FFu, 0x40000000u, 0x40000000u, 0x00000000u,
            0xFF0000FFu, 0x41000000u, 0x41000000u, 0x00000000u,
        };
        if (!vertex_address || (vertex_address & 0x0F000000u) != 0x08000000u) return 0;
        for (unsigned i = 0; i < 8u; ++i) rt_w32(vertex_address + i * 4u, vertices[i]);
    }

    if (is_textured_sprite_case(packet->name)) {
        const uint32_t vertices[12] = {
            0x3F000000u, 0x3F000000u, 0xFFFFFFFFu, 0x40000000u, 0x40000000u, 0x00000000u,
            0x40D00000u, 0x40D00000u, 0xFFFFFFFFu, 0x41000000u, 0x41000000u, 0x00000000u,
        };
        if (!vertex_address || !g_texture_storage_base || !g_texture_address ||
            (vertex_address & 0x0F000000u) != 0x08000000u || (g_texture_address & 0x0Fu)) return 0;
        for (unsigned i = 0; i < 12u; ++i) rt_w32(vertex_address + i * 4u, vertices[i]);
        for (unsigned i = 0; i < TEXTURE_STORAGE_WORDS; ++i)
            rt_w32(g_texture_storage_base + i * 4u, SENTINEL);
        for (unsigned y = 0; y < TEXTURE_HEIGHT; ++y)
            for (unsigned x = 0; x < TEXTURE_WIDTH; ++x)
                rt_w32(g_texture_address + (y * TEXTURE_STRIDE_WORDS + x) * 4u,
                       texture_pixel(x, y));
    }

    for (uint32_t i = 0; i < (REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH; ++i)
        rt_w32(FRAMEBUFFER_ADDRESS + i * 4u, SENTINEL);
    if (is_transfer_case(packet->name)) {
        static const uint32_t source[4] = {
            0x12345678u, 0x9ABCDEF0u, 0x0F1E2D3Cu, 0xA5B6C7D8u,
        };
        unsigned words = transfer_storage_words(packet->name);
        for (unsigned i = 0; i < words; ++i)
            rt_w32(TRANSFER_SOURCE_ADDRESS + i * 4u,
                   is_aligned_transfer_case(packet->name) ? SOURCE_GUARD : SENTINEL);
        const unsigned offsets[4] = { 0u, 1u, 16u, 17u };
        for (unsigned i = 0; i < 4u; ++i) {
            unsigned offset = is_aligned_transfer_case(packet->name) ? offsets[i] : i;
            rt_w32(TRANSFER_SOURCE_ADDRESS + offset * 4u, source[i]);
        }
    }
    return 1;
}

static void ge_contract_thread_entry(RtCtx *context) {
    if (!context || !k_cur) return;
    g_thread_entered++;
    g_hle_entered++;
    g_hle_calls++;
    context->r[4] = g_list_address;
    context->r[5] = 0u;
    context->r[6] = 0xFFFFFFFFu; /* Recorded fixture uses callback id -1 and no callback object. */
    context->r[7] = 0u;
    rt_hle(context, HLE_NID_GE_LIST_ENQUEUE, HLE_LIBRARY_GE_USER, HLE_NAME_GE_LIST_ENQUEUE);
    g_result = context->r[2];
    g_hle_returned++;
}

RtFunc rt_ge_contract_lookup(uint32_t address) {
    if (!g_lookup_enabled) return NULL;
    if ((address & RT_ADDR_MASK) == (NATIVE_GE_ENTRY & RT_ADDR_MASK)) return ge_contract_thread_entry;
    return NULL;
}

static int write_raw_region(const char *path) {
    FILE *raw = fopen(path, "wb");
    if (!raw) return 0;
    g_changed_pixels = 0;
    if (is_transfer_case(g_case)) {
        unsigned words = transfer_storage_words(g_case);
        g_destination_guards_preserved = 1;
        g_source_guards_preserved = 1;
        for (unsigned i = 0; i < words; ++i) {
            uint32_t value = rt_r32(FRAMEBUFFER_ADDRESS + i * 4u);
            if (value != SENTINEL) ++g_changed_pixels;
            if (!transfer_active_word(g_case, i) && value != SENTINEL)
                g_destination_guards_preserved = 0;
            if (is_aligned_transfer_case(g_case) && !transfer_active_word(g_case, i) &&
                rt_r32(TRANSFER_SOURCE_ADDRESS + i * 4u) != SOURCE_GUARD)
                g_source_guards_preserved = 0;
        }
        if (fwrite(rt_ptr(FRAMEBUFFER_ADDRESS), 4u, words, raw) != words) {
            fclose(raw);
            return 0;
        }
    } else {
        if (is_textured_sprite_case(g_case)) {
            g_framebuffer_guards_preserved = 1;
            for (unsigned y = 0; y < REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS; ++y) {
                uint32_t row_address = FRAMEBUFFER_ADDRESS + (y * FRAMEBUFFER_WIDTH) * 4u;
                unsigned first_guard_x = y < REGION_HEIGHT ? REGION_WIDTH : 0u;
                for (unsigned x = first_guard_x; x < FRAMEBUFFER_WIDTH; ++x)
                    if (rt_r32(row_address + x * 4u) != SENTINEL)
                        g_framebuffer_guards_preserved = 0;
            }
        }
        for (unsigned y = 0; y < REGION_HEIGHT; ++y) {
            uint32_t row_address = FRAMEBUFFER_ADDRESS + (y * FRAMEBUFFER_WIDTH) * 4u;
            for (unsigned x = 0; x < REGION_WIDTH; ++x)
                if (rt_r32(row_address + x * 4u) != SENTINEL) ++g_changed_pixels;
            if (fwrite(rt_ptr(row_address), 4u, REGION_WIDTH, raw) != REGION_WIDTH) {
                fclose(raw);
                return 0;
            }
        }
    }
    return fclose(raw) == 0;
}

static int write_report(const char *path, const GePacket *packet) {
    FILE *out = fopen(path, "wb");
    if (!out) return 0;
    fprintf(out, "{\"schema\":\"psprecomp.gow.ge-contract-native.v1\",\"case\":\"%s\",", g_case);
    if (is_transfer_case(g_case)) {
        fprintf(out, "\"fixture_class\":\"%s\",\"transfer_stride_pixels\":%u,"
                    "\"guard_words_preserved\":%s,\"source_guard_words_preserved\":%s,",
                is_aligned_transfer_case(g_case) ? "sdk-contract-valid" : "unsupported-differential-only",
                transfer_stride_pixels(g_case),
                g_destination_guards_preserved ? "true" : "false",
                g_source_guards_preserved ? "true" : "false");
    }
    if (is_textured_sprite_case(g_case))
        fputs("\"fixture_class\":\"sdk-contract-valid\",", out);
    fprintf(out, "\"backend\":\"rt_ge+rt_gesoft\",\"dispatch\":\"rt_hle\",\"software_only\":true,");
    fprintf(out, "\"gpu_initialized\":false,\"firmware_booted\":false,\"hle_nid\":\"0x%08X\",", HLE_NID_GE_LIST_ENQUEUE);
    fprintf(out, "\"hle_library\":\"%s\",\"hle_name\":\"%s\",", HLE_LIBRARY_GE_USER, HLE_NAME_GE_LIST_ENQUEUE);
    fprintf(out, "\"hle_call_count\":%u,\"hle_result\":%u,\"kernel_thread_uid\":%d,", g_hle_calls, g_result, g_thread_uid);
    fprintf(out, "\"thread_entered\":%s,\"hle_entered\":%s,\"hle_returned\":%s,",
            g_thread_entered == 1 ? "true" : "false", g_hle_entered == 1 ? "true" : "false",
            g_hle_returned == 1 ? "true" : "false");
    fprintf(out, "\"thread_status\":%d,\"thread_exit_status\":%d,\"scheduler_result\":%u,",
            g_thread_status, g_thread_exit_status, g_scheduler_result);
    fprintf(out, "\"list_address\":\"0x%08X\",\"list_count\":%u,\"list_done_by_end_command\":%s,",
            g_list_address, ge_stats.lists, ge_stats.cmds[0x0C] == 1u ? "true" : "false");
    fprintf(out, "\"list_finished_by_finish_command\":%s,\"list_end_flush_jobs\":%llu,",
            ge_stats.cmds[0x0F] == 1u ? "true" : "false",
            (unsigned long long)ge_stats.flush_why[FLUSH_LIST_END]);
    fprintf(out, "\"primitives\":%u,\"clears\":%u,\"transfers\":%u,\"flushes\":%llu,",
            ge_stats.prims, ge_stats.clears, ge_stats.transfers, (unsigned long long)ge_stats.flushes);
    fprintf(out, "\"changed_pixels\":%u,\"rt_ge_threads_env\":\"%s\",", g_changed_pixels,
            getenv("RT_GE_THREADS") ? getenv("RT_GE_THREADS") : "unset");
    if (is_textured_sprite_case(g_case)) {
        g_texture_contents_preserved = 1;
        g_texture_padding_guards_preserved = 1;
        g_texture_boundary_guards_preserved = 1;
        for (unsigned i = 0; i < TEXTURE_STORAGE_WORDS; ++i) {
            uint32_t observed = rt_r32(g_texture_storage_base + i * 4u);
            uint32_t expected = expected_texture_storage_word(i);
            if (observed != expected) g_texture_contents_preserved = 0;
            int texel = (int)i - (int)TEXTURE_GUARD_WORDS;
            int row = texel >= 0 ? texel / (int)TEXTURE_STRIDE_WORDS : -1;
            int column = texel >= 0 ? texel % (int)TEXTURE_STRIDE_WORDS : -1;
            int padding = i < TEXTURE_GUARD_WORDS || row >= (int)TEXTURE_HEIGHT ||
                          (row >= 0 && column >= (int)TEXTURE_WIDTH);
            if (padding && observed != SENTINEL) g_texture_padding_guards_preserved = 0;
            if ((i < TEXTURE_GUARD_WORDS ||
                 i >= TEXTURE_GUARD_WORDS + TEXTURE_STRIDE_WORDS * TEXTURE_HEIGHT) &&
                observed != SENTINEL)
                g_texture_boundary_guards_preserved = 0;
        }
        fprintf(out, "\"framebuffer_guards_preserved\":%s,\"texture\":{"
                    "\"allocation_base\":\"0x%08X\",\"address\":\"0x%08X\","
                    "\"width\":%u,\"height\":%u,\"stride_words\":%u,"
                    "\"format_code\":3,\"format\":\"ABGR8888\",\"swizzled\":false,"
                    "\"min_filter\":\"nearest\",\"mag_filter\":\"nearest\",\"function\":\"replace_rgba\","
                    "\"contents_preserved\":%s,\"padding_guards_preserved\":%s,"
                    "\"boundary_guards_preserved\":%s,\"storage_words\":[",
                g_framebuffer_guards_preserved ? "true" : "false",
                g_texture_storage_base, g_texture_address, TEXTURE_WIDTH, TEXTURE_HEIGHT,
                TEXTURE_STRIDE_WORDS, g_texture_contents_preserved ? "true" : "false",
                g_texture_padding_guards_preserved ? "true" : "false",
                g_texture_boundary_guards_preserved ? "true" : "false");
        for (unsigned i = 0; i < TEXTURE_STORAGE_WORDS; ++i) {
            if (i) fputc(',', out);
            fprintf(out, "\"0x%08X\"", rt_r32(g_texture_storage_base + i * 4u));
        }
        fputs("]},", out);
    }
    fprintf(out, "\"commands\":[");
    for (unsigned i = 0; i < packet->count; ++i) {
        if (i) fputc(',', out);
        fprintf(out, "\"0x%08X\"", packet->words[i]);
    }
    fprintf(out, "],\"command_counts\":[");
    int first = 1;
    for (unsigned i = 0; i < 256; ++i) {
        if (!ge_stats.cmds[i]) continue;
        if (!first) fputc(',', out);
        first = 0;
        fprintf(out, "{\"opcode\":\"0x%02X\",\"count\":%u}", i, ge_stats.cmds[i]);
    }
    fprintf(out, "],\"completion_order\":[\"kernel_thread_enter\",\"rt_hle_ge_list_enqueue_enter\",\"rt_hle_ge_list_enqueue_return_after_rt_ge_run_and_list_end_flush\",\"kernel_thread_dormant_after_scheduler\",\"guest_memory_snapshot\"],");
    int texture_ok = !is_textured_sprite_case(g_case) ||
                     (g_framebuffer_guards_preserved && g_texture_contents_preserved &&
                      g_texture_padding_guards_preserved && g_texture_boundary_guards_preserved);
    fprintf(out, "\"passed\":%s}\n",
            (texture_ok && g_thread_entered == 1 && g_hle_entered == 1 && g_hle_returned == 1 &&
             g_thread_status == TS_DORMANT && g_scheduler_result == RT_ABORT_DEADLOCK &&
             ge_stats.lists == 1u && ge_stats.cmds[0x0F] == 1u && ge_stats.cmds[0x0C] == 1u &&
             ge_stats.flush_why[FLUSH_LIST_END] == (is_transfer_case(g_case) ? 0u : 1u)) ? "true" : "false");
    return fclose(out) == 0;
}

int rt_ge_contract_run(const char *image_path, const char *case_name,
                       const char *report_path, const char *raw_path) {
    GePacket packet;
    KThread *thread;
    uint32_t vertex_address = 0u;
    if (!image_path || !case_name || !report_path || !raw_path) return 64;
    if (strcmp(case_name, "sprite") && strcmp(case_name, "clear-sprite") &&
        strcmp(case_name, "transfer") && strcmp(case_name, "transfer-stride16") &&
        strcmp(case_name, "textured-sprite")) return 64;
    g_case = case_name;
    g_lookup_enabled = 1;
    if (!rt_load_image(image_path, NULL)) return 1;
    rt_hle_init(RT_HLE_BOOT, RT_IMAGE_BASE + RT_IMAGE_SIZE, 0u);
    rt_ge_set_renderer(1, 0);
    rt_ge_skip_draw = 0;

    if (!strcmp(case_name, "sprite") || !strcmp(case_name, "clear-sprite") ||
        is_textured_sprite_case(case_name)) {
        vertex_address = k_alloc(is_textured_sprite_case(case_name) ? 48u : 32u, 0, 0x100u);
        if (!vertex_address || (vertex_address & 0x0F000000u) != 0x08000000u) return 1;
    }
    if (is_textured_sprite_case(case_name)) {
        g_texture_storage_base = k_alloc(TEXTURE_STORAGE_WORDS * 4u, 0, 0x10u);
        if (!g_texture_storage_base || (g_texture_storage_base & 0x0F000000u) != 0x08000000u) return 1;
        g_texture_address = g_texture_storage_base + TEXTURE_GUARD_WORDS * 4u;
        if (g_texture_address & 0x0Fu) return 1;
    }
    if (!packet_build(case_name, vertex_address, g_texture_address, &packet) ||
        !initialize_fixture_data(&packet, vertex_address)) return 1;
    thread = k_thread_create("ge-contract", NATIVE_GE_ENTRY, 0x20, 0x4000u, 0x80000000u);
    if (!thread || thread->uid <= 0) return 1;
    g_thread_uid = thread->uid;
    k_thread_start(thread, 0u, 0u);
    g_scheduler_result = (uint32_t)k_run_scheduler(5000u);
    g_thread_status = thread->status;
    g_thread_exit_status = thread->exit_status;
    if (!write_raw_region(raw_path)) return 1;
    if (!write_report(report_path, &packet)) return 1;
    return g_thread_entered == 1 && g_hle_returned == 1 && g_thread_status == TS_DORMANT &&
           g_scheduler_result == RT_ABORT_DEADLOCK && ge_stats.cmds[0x0F] == 1u &&
           ge_stats.cmds[0x0C] == 1u &&
           ge_stats.flush_why[FLUSH_LIST_END] == (is_transfer_case(g_case) ? 0u : 1u) ? 0 : 2;
}
