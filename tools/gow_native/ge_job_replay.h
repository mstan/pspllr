/* SPDX-License-Identifier: GPL-3.0-only
 * Replay an observed job through the original native GE. No guest data embedded.
 * Only the completed synchronous software-memory boundary is exercised here.
 */
#include <stdlib.h>

_Static_assert(sizeof(Ge) == 2708, "GE observation layout changed");
extern void rt_mem_init(void);
extern void psp_ge_job_restore_vertex(const float in[5]);
extern unsigned psp_ge_job_vertex_state(float out[5]);

static int psp_job_read(const char *root, const char *name, void *data, size_t bytes) {
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/%s", root, name);
    if (n < 0 || (size_t)n >= sizeof(path)) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int ok = fread(data, 1, bytes, f) == bytes && fgetc(f) == EOF;
    return fclose(f) == 0 && ok;
}

static int psp_job_save(const char *path, const void *data, size_t bytes) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, bytes, f) == bytes;
    return fclose(f) == 0 && ok;
}

int psp_ge_job_replay(const char *capture) {
    uint32_t meta[16];
    float attrs[5];
    if (!psp_job_read(capture, "ge-job-meta.bin", meta, sizeof(meta)) ||
        meta[0] != 0x314A4547u || meta[3] || meta[4] != sizeof(ge) || meta[10] || meta[11] != 1u ||
        meta[12] != meta[14] || meta[13] != meta[15]) return 2;
    rt_mem_init();
    if (!psp_job_read(capture, "ge-job-pre.state", &ge, sizeof(ge)) ||
        !psp_job_read(capture, "ge-job-pre.vertex", attrs, sizeof(attrs)) ||
        !psp_job_read(capture, "ge-job-pre.ram", rt_ptr(0x08000000u), 0x02000000u) ||
        !psp_job_read(capture, "ge-job-pre.vram", rt_ptr(0x04000000u), 0x00200000u)) return 2;
    psp_ge_job_restore_vertex(attrs);
    rt_ge_set_renderer(1, 0);
    rt_ge_run(meta[2], meta[3]);
    if (ge_stats.runaway || ge_stats.stalls || ge_stats.lists != 1u) return 3;
    if (psp_ge_job_vertex_state(attrs) != 1u ||
        !psp_job_save("replay-post.state", &ge, sizeof(ge)) ||
        !psp_job_save("replay-post.vertex", attrs, sizeof(attrs)) ||
        !psp_job_save("replay-post.ram", rt_ptr(0x08000000u), 0x02000000u) ||
        !psp_job_save("replay-post.vram", rt_ptr(0x04000000u), 0x00200000u)) return 2;
    return 0;
}
