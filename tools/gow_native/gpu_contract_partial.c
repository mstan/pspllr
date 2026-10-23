/* SPDX-License-Identifier: GPL-3.0-only
 * Bounded GPU packet contract driver for the pinned GoW donor runtime.
 * It only constructs synthetic GE packets and dispatches them through rt_hle.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rt_ge.h"
#include "rt_gpu.h"
#include "rt_internal.h"
#include "rt_kernel.h"

#define NATIVE_GPU_RTT_ENTRY 0x0A000200u
#define VRAM_LOW 0x04000000u
#define VRAM_HIGH 0x04200000u
#define FB_STRIDE_WORDS 512u
/* Pinned rt_gpu.c new_target() caps a VRAM target at 512 rows. */
#define BACKEND_TARGET_ROWS 512u
#define BACKEND_TARGET_SPAN_BYTES (FB_STRIDE_WORDS * 4u * BACKEND_TARGET_ROWS)
#define FB_SOURCE VRAM_LOW
#define FB_DEST (VRAM_LOW + BACKEND_TARGET_SPAN_BYTES)
#define FB_WIDTH_WORDS 32u
#define FB_HEIGHT 32u
#define CPU_WRITE_WIDTH 4u
#define CPU_WRITE_HEIGHT 4u
#define FB_SOURCE_GUARD 0xA5A5A5A5u
#define FB_DEST_GUARD 0x5A5A5A5Au
#define GPU_CONTRACT_DRIVER "vulkan"
#define HLE_NID_GE_LIST_ENQUEUE 0xAB49E76Au
#define HLE_LIBRARY_GE_USER "sceGe_user"
#define HLE_NAME_GE_LIST_ENQUEUE "sceGeListEnQueue"

typedef struct {
    uint32_t words[48];
    unsigned count;
} GpuContractPacket;

static unsigned g_contract_errors;
static unsigned g_draw_calls;
static unsigned g_target_texture_draw_calls;
static unsigned g_hle_calls;
static unsigned g_thread_entries;
static uint32_t g_hle_results[2];
static int g_gpu_rtt_lookup_enabled;

enum {
    GPU_CONTRACT_UNSUPPORTED_STATE = 1,
    GPU_CONTRACT_DRAW_WITHOUT_DEVICE = 2,
    GPU_CONTRACT_MISSING_TEXTURE = 3,
    GPU_CONTRACT_HLE_FAILURE = 4,
    GPU_CONTRACT_BAD_TARGET = 5
};

static const char *gpu_contract_error_name(void) {
    if (!g_contract_errors) return "none";
    return "gpu-contract-guard";
}

void rt_gpu_contract_note_failure(unsigned code) {
    (void)code;
    ++g_contract_errors;
}

void rt_gpu_contract_note_draw(int textured, int target_texture) {
    ++g_draw_calls;
    if (textured && target_texture) ++g_target_texture_draw_calls;
}

int rt_gpu_contract_validate_state(int logic, int blend, int fog, int stencil,
                                   int color_test, int textured, int texture_format,
                                   int swizzled, int projected, int double_color,
                                   int mip_filter) {
    /* The packet corpus uses plain color draws and nearest 32-bit textures only. */
    if (logic || blend || fog || stencil || color_test || double_color || mip_filter ||
        (textured && (texture_format != 3 || swizzled || projected))) {
        rt_gpu_contract_note_failure(GPU_CONTRACT_UNSUPPORTED_STATE);
        return 0;
    }
    return 1;
}

int rt_gpu_contract_begin(void) {
    g_contract_errors = 0;
    g_draw_calls = 0;
    g_target_texture_draw_calls = 0;
    g_hle_calls = 0;
    g_thread_entries = 0;
    g_hle_results[0] = g_hle_results[1] = 0;
    if (!rt_gpu_init(NULL, GPU_CONTRACT_DRIVER) || !rt_gpu_active()) {
        rt_gpu_contract_note_failure(GPU_CONTRACT_DRAW_WITHOUT_DEVICE);
        return 0;
    }
    return 1;
}

void rt_gpu_contract_end(void) {
    if (rt_gpu_active()) rt_gpu_shutdown();
}

int rt_gpu_contract_ok(void) { return g_contract_errors == 0; }
unsigned rt_gpu_contract_errors(void) { return g_contract_errors; }
unsigned rt_gpu_contract_draws(void) { return g_draw_calls; }
unsigned rt_gpu_contract_target_texture_draws(void) { return g_target_texture_draw_calls; }

static uint32_t command_word(unsigned opcode, uint32_t value) {
    return ((uint32_t)opcode << 24) | (value & 0x00FFFFFFu);
}

static int packet_add(GpuContractPacket *packet, unsigned opcode, uint32_t value) {
    if (!packet || packet->count >= sizeof(packet->words) / sizeof(packet->words[0])) return 0;
    packet->words[packet->count++] = command_word(opcode, value);
    return 1;
}

static uint32_t float_command(float value) {
    union { float f; uint32_t u; } bits;
    bits.f = value;
    return bits.u >> 8;
}

static uint32_t texel(unsigned x, unsigned y) {
    return 0xFF000000u | ((x * 23u + y * 7u) << 16) | ((y * 29u + 3u) << 8) | (x * 31u + 5u);
}

static int build_source_draw(uint32_t vertex_address, GpuContractPacket *packet) {
    uint32_t base = (vertex_address >> 8) & 0x000F0000u;
    memset(packet, 0, sizeof(*packet));
    return packet_add(packet, 0x10, base) &&
           packet_add(packet, 0x9C, FB_SOURCE & 0x00FFFFFFu) &&
           packet_add(packet, 0x9D, FB_STRIDE_WORDS) &&
           packet_add(packet, 0x9E, 3u) &&
           packet_add(packet, 0xD2, 3u) &&
           packet_add(packet, 0xD4, 0u) &&
           packet_add(packet, 0xD5, 31u | (31u << 10)) &&
           packet_add(packet, 0x42, float_command(1.0f)) &&
           packet_add(packet, 0x43, float_command(1.0f)) &&
           packet_add(packet, 0x45, float_command(0.0f)) &&
           packet_add(packet, 0x46, float_command(0.0f)) &&
           packet_add(packet, 0x12, (1u << 23) | (3u << 7) | (7u << 2)) &&
           packet_add(packet, 0x01, vertex_address & 0x00FFFFFFu) &&
           packet_add(packet, 0x04, (6u << 16) | 2u) &&
           packet_add(packet, 0x0F, 0u) && packet_add(packet, 0x0C, 0u);
}

static int build_target_texture_draw(uint32_t vertex_address, GpuContractPacket *packet) {
    uint32_t base = (vertex_address >> 8) & 0x000F0000u;
    uint32_t texture_width = ((FB_SOURCE >> 8) & 0x000F0000u) | FB_STRIDE_WORDS;
    uint32_t vertex_type = (1u << 23) | (3u << 7) | (7u << 2) | 3u;
    memset(packet, 0, sizeof(*packet));
    return packet_add(packet, 0x10, base) &&
           packet_add(packet, 0x9C, FB_DEST & 0x00FFFFFFu) &&
           packet_add(packet, 0x9D, FB_STRIDE_WORDS) &&
           packet_add(packet, 0x9E, 3u) &&
           packet_add(packet, 0xD2, 3u) &&
           packet_add(packet, 0xD4, 0u) &&
           packet_add(packet, 0xD5, 31u | (31u << 10)) &&
           packet_add(packet, 0x42, float_command(1.0f)) &&
           packet_add(packet, 0x43, float_command(1.0f)) &&
           packet_add(packet, 0x45, float_command(0.0f)) &&
           packet_add(packet, 0x46, float_command(0.0f)) &&
           packet_add(packet, 0x1E, 1u) &&
           packet_add(packet, 0xA0, FB_SOURCE & 0x00FFFFFFu) &&
           packet_add(packet, 0xA8, texture_width) &&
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

static int write_packet(uint32_t address, const GpuContractPacket *packet) {
    if (!packet || !packet->count || (address & 3u)) return 0;
    for (unsigned i = 0; i < packet->count; ++i) rt_w32(address + i * 4u, packet->words[i]);
    return 1;
}

static void write_vertices(uint32_t address, int textured) {
    if (textured) {
        const uint32_t values[12] = {
            0x3F000000u, 0x3F000000u, 0xFFFFFFFFu, 0x40000000u, 0x40000000u, 0u,
            0x40D00000u, 0x40D00000u, 0xFFFFFFFFu, 0x41000000u, 0x41000000u, 0u,
        };
        for (unsigned i = 0; i < 12; ++i) rt_w32(address + i * 4u, values[i]);
    } else {
        const uint32_t values[8] = {
            0xFF0000FFu, 0x40000000u, 0x40000000u, 0u,
            0xFF0000FFu, 0x41000000u, 0x41000000u, 0u,
        };
        for (unsigned i = 0; i < 8; ++i) rt_w32(address + i * 4u, values[i]);
    }
}

static void gpu_rtt_thread_entry(RtCtx *context) {
    if (!context || !k_cur) return;
    ++g_thread_entries;
    for (unsigned i = 0; i < 2; ++i) {
        context->r[4] = i == 0 ? k_cur->ctx.r[16] : k_cur->ctx.r[17];
        context->r[5] = 0u;
        context->r[6] = 0xFFFFFFFFu;
        context->r[7] = 0u;
        rt_hle(context, HLE_NID_GE_LIST_ENQUEUE, HLE_LIBRARY_GE_USER, HLE_NAME_GE_LIST_ENQUEUE);
        g_hle_results[i] = context->r[2];
        ++g_hle_calls;
        if ((int32_t)context->r[2] < 0) {
            rt_gpu_contract_note_failure(GPU_CONTRACT_HLE_FAILURE);
            return;
        }
        if (i == 0) {
            /* Preserve part of the first draw, overwrite 4x4 CPU pixels, then publish the write. */
            for (unsigned y = 0; y < CPU_WRITE_HEIGHT; ++y)
                for (unsigned x = 0; x < CPU_WRITE_WIDTH; ++x)
                    rt_w32(FB_SOURCE + (y * FB_STRIDE_WORDS + x) * 4u, texel(x, y));
            rt_ge_cpu_wrote(FB_SOURCE, FB_STRIDE_WORDS * 4u, CPU_WRITE_WIDTH, CPU_WRITE_HEIGHT, 4);
        }
    }
}

RtFunc rt_gpu_contract_lookup(uint32_t address) {
    if (!g_gpu_rtt_lookup_enabled || (address & RT_ADDR_MASK) != NATIVE_GPU_RTT_ENTRY) return NULL;
    return gpu_rtt_thread_entry;
}

static int write_json(const char *path, const uint32_t *output_words, unsigned output_count,
                      const uint32_t *source_words, unsigned source_count,
                      int source_matches_cpu, unsigned source_gpu_pixels, int source_gpu_pixels_exact,
                      int thread_dormant, uint32_t scheduler_result, int source_guards,
                      int destination_guards, int target_spans_disjoint) {
    FILE *out = fopen(path, "wb");
    if (!out) return 0;
    unsigned changed_pixels = 0;
    unsigned unique_colors = 0;
    uint32_t colors[64];
    for (unsigned y = 0; y < 8; ++y) {
        for (unsigned x = 0; x < 8; ++x) {
            uint32_t value = output_words[y * FB_WIDTH_WORDS + x];
            if (value == FB_DEST_GUARD) continue;
            ++changed_pixels;
            int seen = 0;
            for (unsigned i = 0; i < unique_colors; ++i) seen |= colors[i] == value;
            if (!seen && unique_colors < sizeof(colors) / sizeof(colors[0]))
                colors[unique_colors++] = value;
        }
    }
    int observations_ok = rt_gpu_contract_ok() && g_thread_entries == 1 && g_hle_calls == 2 &&
                          (int32_t)g_hle_results[0] >= 0 && (int32_t)g_hle_results[1] >= 0 && thread_dormant &&
                          g_draw_calls == 2 && g_target_texture_draw_calls == 1 &&
                          source_guards && destination_guards && target_spans_disjoint && source_matches_cpu &&
                          source_gpu_pixels == 32u && source_gpu_pixels_exact;
    fprintf(out,
            "{\"schema\":\"psprecomp.gow.gpu-contract-rtt-partial.v1\",\"case\":\"cpu-write-rtt-partial-preserve\","
            "\"dispatch\":\"rt_hle.sceGeListEnQueue\",\"renderer\":\"rt_gesoft-to-rt_gpu\","
            "\"device_initialized\":true,\"gpu_driver\":\"%s\",\"software_renderer\":false,"
            "\"cpu_write_notified\":true,\"readback\":\"rt_gpu_sync_span\",\"ge_transfer_invoked\":false,"
            "\"pixel_comparison_performed\":false,\"independent_pixel_comparison_required\":true,"
            "\"qualification\":\"not-qualified-observations-only\",\"status\":\"%s\","
            "\"vram_range\":[\"0x%08X\",\"0x%08X\"],\"backend_target_rows\":%u,"
            "\"backend_target_span_bytes\":%u,\"target_spans_disjoint\":%s,"
            "\"source_target\":[\"0x%08X\",\"0x%08X\"],\"destination_target\":[\"0x%08X\",\"0x%08X\"],"
            "\"thread_entries\":%u,\"hle_calls\":%u,"
            "\"hle_results\":[\"0x%08X\",\"0x%08X\"],\"thread_dormant\":%s,"
            "\"scheduler_result\":%u,\"gpu_draws\":%u,\"target_texture_draws\":%u,"
            "\"guard_errors\":%u,\"guard_error_name\":\"%s\",\"source_guards_preserved\":%s,"
            "\"destination_guards_preserved\":%s,\"cpu_patch_width\":4,\"cpu_patch_height\":4,\"cpu_patch_exact\":%s,"
            "\"source_gpu_color_pixels_exact\":%s,\"source_gpu_color_pixels_preserved\":%u,"
            "\"observed_changed_pixels\":%u,\"observed_unique_output_colors\":%u,"
            "\"dispatch_and_guard_observations_ok\":%s,"
            "\"exit_semantics\":\"zero means fixture/guard observations completed; pixel correctness remains unqualified\","
            "\"source_pixels\":[",
            GPU_CONTRACT_DRIVER, observations_ok ? "observed-unqualified" : "rejected",
            VRAM_LOW, VRAM_HIGH, BACKEND_TARGET_ROWS, BACKEND_TARGET_SPAN_BYTES,
            target_spans_disjoint ? "true" : "false",
            FB_SOURCE, FB_SOURCE + BACKEND_TARGET_SPAN_BYTES,
            FB_DEST, FB_DEST + BACKEND_TARGET_SPAN_BYTES,
            g_thread_entries, g_hle_calls, g_hle_results[0], g_hle_results[1],
            thread_dormant ? "true" : "false", scheduler_result, g_draw_calls,
            g_target_texture_draw_calls, g_contract_errors, gpu_contract_error_name(),
            source_guards ? "true" : "false", destination_guards ? "true" : "false",
            source_matches_cpu ? "true" : "false", source_gpu_pixels_exact ? "true" : "false",
            source_gpu_pixels, changed_pixels, unique_colors, observations_ok ? "true" : "false");
    for (unsigned i = 0; i < source_count; ++i) {
        if (i) fputc(',', out);
        fprintf(out, "\"0x%08X\"", source_words[i]);
    }
    fputs("],\"destination_words\":[", out);
    for (unsigned i = 0; i < output_count; ++i) {
        if (i) fputc(',', out);
        fprintf(out, "\"0x%08X\"", output_words[i]);
    }
    fprintf(out, "]}\n");
    return fclose(out) == 0;
}

int rt_gpu_contract_run_rtt(const char *image_path, const char *report_path, const char *raw_path) {
    if (!image_path || !report_path || !raw_path || !rt_mem) return 64;
    if (FB_SOURCE < VRAM_LOW || FB_SOURCE + BACKEND_TARGET_SPAN_BYTES > FB_DEST ||
        FB_DEST + BACKEND_TARGET_SPAN_BYTES > VRAM_HIGH) return 65;
    if (!rt_load_image(image_path, NULL)) return 1;
    rt_hle_init(RT_HLE_BOOT, RT_IMAGE_BASE + RT_IMAGE_SIZE, 0u);
    if (!rt_gpu_contract_begin()) return 2;
    rt_ge_set_renderer(0, 1);
    rt_ge_skip_draw = 0;

    uint32_t source_list = k_alloc(48u * 4u, 0, 0x100u);
    uint32_t target_list = k_alloc(48u * 4u, 0, 0x100u);
    uint32_t source_vertices = k_alloc(32u, 0, 0x100u);
    uint32_t target_vertices = k_alloc(48u, 0, 0x100u);
    if (!source_list || !target_list || !source_vertices || !target_vertices ||
        (source_list & 0x0F000000u) != 0x08000000u ||
        (target_list & 0x0F000000u) != 0x08000000u ||
        (source_vertices & 0x0F000000u) != 0x08000000u ||
        (target_vertices & 0x0F000000u) != 0x08000000u) {
        rt_gpu_contract_end();
        return 3;
    }

    GpuContractPacket first, second;
    if (!build_source_draw(source_vertices, &first) || !build_target_texture_draw(target_vertices, &second) ||
        !write_packet(source_list, &first) || !write_packet(target_list, &second)) {
        rt_gpu_contract_end();
        return 4;
    }
    write_vertices(source_vertices, 0);
    write_vertices(target_vertices, 1);
    for (unsigned y = 0; y < BACKEND_TARGET_ROWS; ++y)
        for (unsigned x = 0; x < FB_STRIDE_WORDS; ++x) {
            rt_w32(FB_SOURCE + (y * FB_STRIDE_WORDS + x) * 4u, FB_SOURCE_GUARD);
            rt_w32(FB_DEST + (y * FB_STRIDE_WORDS + x) * 4u, FB_DEST_GUARD);
        }

    KThread *thread = k_thread_create("gpu-contract", NATIVE_GPU_RTT_ENTRY, 0x20, 0x4000u, 0x80000000u);
    if (!thread || thread->uid <= 0) {
        rt_gpu_contract_end();
        return 5;
    }
    g_gpu_rtt_lookup_enabled = 1;
    k_thread_start(thread, 0u, 0u);
    /* Start initializes the register bank; install fixture arguments afterward. */
    thread->ctx.r[16] = source_list;
    thread->ctx.r[17] = target_list;
    uint32_t scheduler_result = (uint32_t)k_run_scheduler(5000u);
    g_gpu_rtt_lookup_enabled = 0;

    /* Read back both full, non-overlapping targets before scanning guard and output bytes. */
    rt_gpu_sync_span(FB_SOURCE, BACKEND_TARGET_SPAN_BYTES);
    rt_gpu_sync_span(FB_DEST, BACKEND_TARGET_SPAN_BYTES);
    uint32_t output_words[FB_WIDTH_WORDS * FB_HEIGHT];
    uint32_t source_words[64];
    int source_guards = 1, destination_guards = 1;
    for (unsigned y = 0; y < BACKEND_TARGET_ROWS; ++y) {
        for (unsigned x = 0; x < FB_STRIDE_WORDS; ++x) {
            uint32_t source_value = rt_r32(FB_SOURCE + (y * FB_STRIDE_WORDS + x) * 4u);
            uint32_t destination_value = rt_r32(FB_DEST + (y * FB_STRIDE_WORDS + x) * 4u);
            if (x < 8u && y < 8u) source_words[y * 8u + x] = source_value;
            const int cpu_patch = x < CPU_WRITE_WIDTH && y < CPU_WRITE_HEIGHT;
            const int source_draw = x >= 2u && x < 8u && y >= 2u && y < 8u;
            const int target_draw = x >= 2u && x < 8u && y >= 2u && y < 8u;
            if (!cpu_patch && !source_draw && source_value != FB_SOURCE_GUARD) source_guards = 0;
            if (!target_draw && destination_value != FB_DEST_GUARD) destination_guards = 0;
            if (x < FB_WIDTH_WORDS && y < FB_HEIGHT)
                output_words[y * FB_WIDTH_WORDS + x] = destination_value;
        }
    }
    int source_matches_cpu = 1;
    for (unsigned y = 0; y < CPU_WRITE_HEIGHT; ++y)
        for (unsigned x = 0; x < CPU_WRITE_WIDTH; ++x)
            if (source_words[y * 8u + x] != texel(x, y)) source_matches_cpu = 0;
    unsigned source_gpu_pixels = 0;
    int source_gpu_pixels_exact = 1;
    for (unsigned y = 2u; y < 8u; ++y)
        for (unsigned x = 2u; x < 8u; ++x) {
            if (x < CPU_WRITE_WIDTH && y < CPU_WRITE_HEIGHT) continue;
            ++source_gpu_pixels;
            if (source_words[y * 8u + x] != 0xA50000FFu) source_gpu_pixels_exact = 0;
        }
    int thread_dormant = thread->status == TS_DORMANT;
    FILE *raw = fopen(raw_path, "wb");
    int raw_ok = raw && fwrite(rt_ptr(FB_DEST), 1u, BACKEND_TARGET_SPAN_BYTES, raw) == BACKEND_TARGET_SPAN_BYTES;
    if (raw) raw_ok = fclose(raw) == 0 && raw_ok;
    int target_spans_disjoint = FB_SOURCE + BACKEND_TARGET_SPAN_BYTES <= FB_DEST &&
                                FB_DEST + BACKEND_TARGET_SPAN_BYTES <= VRAM_HIGH;
    int report_ok = raw_ok && write_json(report_path, output_words, FB_WIDTH_WORDS * FB_HEIGHT,
                                         source_words, 64u, source_matches_cpu, source_gpu_pixels,
                                         source_gpu_pixels_exact, thread_dormant, scheduler_result,
                                         source_guards, destination_guards, target_spans_disjoint);
    int observations_ok = rt_gpu_contract_ok() && g_thread_entries == 1 && g_hle_calls == 2 &&
                          (int32_t)g_hle_results[0] >= 0 && (int32_t)g_hle_results[1] >= 0 && thread_dormant &&
                          g_draw_calls == 2 && g_target_texture_draw_calls == 1 &&
                          source_guards && destination_guards && target_spans_disjoint && source_matches_cpu &&
                          source_gpu_pixels == 32u && source_gpu_pixels_exact;
    rt_gpu_contract_end();
    return report_ok && observations_ok ? 0 : 6;
}
