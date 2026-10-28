/* SPDX-License-Identifier: GPL-3.0-only
 * Build-selected observer for one real, synchronous software-GE job.
 * Captures are private input/output reports, not firmware reset state.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GE_JOB_CAPTURE_ORDINAL
#error Select one bounded GE job at build time
#endif

_Static_assert(sizeof(Ge) == 2708, "GE observation layout changed");
extern unsigned psp_ge_job_vertex_state(float out[5]);
static uint32_t *psp_job_words;
static unsigned psp_job_count, psp_job_active, psp_job_ordinal;
static uint32_t psp_job_meta[16];

static void psp_job_write(const char *name, const void *data, size_t bytes) {
    FILE *f = fopen(name, "wb");
    if (!f) { psp_job_meta[10] |= 1u; return; }
    if (fwrite(data, 1, bytes, f) != bytes) psp_job_meta[10] |= 2u;
    if (fclose(f)) psp_job_meta[10] |= 4u;
}

static void psp_job_state(int after) {
    float attributes[5];
    psp_job_meta[11] = psp_ge_job_vertex_state(attributes);
    psp_job_write(after ? "ge-job-post.state" : "ge-job-pre.state", &ge, sizeof(ge));
    psp_job_write(after ? "ge-job-post.vertex" : "ge-job-pre.vertex", attributes, sizeof(attributes));
    psp_job_write(after ? "ge-job-post.ram" : "ge-job-pre.ram", rt_ptr(0x08000000u), 0x02000000u);
    psp_job_write(after ? "ge-job-post.vram" : "ge-job-pre.vram", rt_ptr(0x04000000u), 0x00200000u);
}

static void psp_job_before(uint32_t list, uint32_t stall) {
    if (++psp_job_ordinal != GE_JOB_CAPTURE_ORDINAL) return;
    psp_job_meta[0] = 0x314A4547u; /* GEJ1, little endian */
    psp_job_meta[1] = psp_job_ordinal;
    psp_job_meta[2] = list;
    psp_job_meta[3] = stall;
    psp_job_meta[4] = sizeof(Ge);
    psp_job_meta[5] = 0x08000000u;
    psp_job_meta[6] = 0x02000000u;
    psp_job_meta[7] = 0x04000000u;
    psp_job_meta[8] = 0x00200000u;
    psp_job_meta[12] = ge_stats.runaway;
    psp_job_meta[13] = ge_stats.stalls;
    psp_job_words = (uint32_t *)malloc(1000000u * 2u * sizeof(uint32_t));
    if (!psp_job_words) psp_job_meta[10] |= 8u;
    psp_job_state(0);
    psp_job_active = 1;
}

static void psp_job_command(uint32_t pc, uint32_t op) {
    if (!psp_job_active) return;
    if (psp_job_count == 1000000u || !psp_job_words) { psp_job_meta[10] |= 16u; return; }
    psp_job_words[psp_job_count * 2u] = pc;
    psp_job_words[psp_job_count * 2u + 1u] = op;
    ++psp_job_count;
}

static void psp_job_after(void) {
    if (!psp_job_active) return;
    psp_job_active = 0;
    psp_job_state(1);
    psp_job_meta[9] = psp_job_count;
    psp_job_meta[14] = ge_stats.runaway;
    psp_job_meta[15] = ge_stats.stalls;
    psp_job_write("ge-job-commands.bin", psp_job_words, psp_job_count * 8u);
    free(psp_job_words);
    psp_job_words = NULL;
    psp_job_write("ge-job-meta.bin", psp_job_meta, sizeof(psp_job_meta));
}
