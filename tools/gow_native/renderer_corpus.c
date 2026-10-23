/* SPDX-License-Identifier: GPL-3.0-only
 * Included at the end of a private copy of the pinned rt_gesoft.c for an
 * executable pixel/depth/stencil equivalence corpus. */
#if defined(RT_PIXEL_CORPUS)

#include <stdint.h>
#include <stdlib.h>
#include <time.h>

/* The included donor TU contains the complete runtime renderer. These dependencies
 * satisfy uncalled GE/GPU setup sections in the standalone corpus. Any
 * accidental call aborts; the exercised pixel/read/write/stencil path is pure. */
uint8_t *rt_mem;
Ge ge;
GeStats ge_stats;
int ge_setup_dirty;
int rt_ge_skip_draw;
float rt_gpu_aspect_squeeze(void) { abort(); }
int rt_gpu_shown_fb(uint32_t addr) { abort(); }
int rt_gpu_texture_resident(uint64_t key) { abort(); }
void rt_gpu_texture_upload(uint64_t key, int w, int h, int levels, const uint32_t *rgba) { abort(); }
int rt_gpu_texture_is_target(uint32_t addr, uint32_t pitch, int bpp) { abort(); }
void rt_gpu_draw(const GpuDraw *draw, const GpuVertex *vertices, uint32_t count) { abort(); }
void rt_gpu_transfer_begin(uint32_t src, uint32_t spitch, int sx, int sy, uint32_t dst,
                           uint32_t dpitch, int dx, int dy, int w, int h, int bpp, int readback) { abort(); }
void rt_gpu_transfer_end(uint32_t dst, uint32_t dpitch, int dx, int dy, int w, int h, int bpp) { abort(); }
void rt_gpu_memory_written(uint32_t dst, uint32_t dpitch, int dx, int dy, int w, int h, int bpp) { abort(); }
void rt_gpu_sync_span(uint32_t addr, uint32_t size) { abort(); }
void rt_gpu_debug_compare_texture(uint32_t addr, uint32_t pitch, int bpp, int fmt, int w, int h) { abort(); }

#define RC_GUARD 32
#define RC_WIDTH 7
#define RC_HEIGHT 5
#define RC_STRIDE 9
#define RC_FB_BYTES (RC_STRIDE * RC_HEIGHT * 4)
#define RC_Z_BYTES (RC_STRIDE * RC_HEIGHT * 2)
#define RC_BUFFER_CAPACITY (RC_GUARD + RC_FB_BYTES + RC_GUARD)

typedef union { uint64_t align; uint8_t bytes[RC_BUFFER_CAPACITY]; } RcBytes;
typedef union { uint64_t align; uint8_t bytes[RC_GUARD + RC_Z_BYTES + RC_GUARD]; } RcZBytes;

static uint32_t rc_rng = 0x6D2B79F5u;
static uint64_t rc_case_count;

#ifdef RT_PIXEL_CORPUS_CANDIDATE
/* Defined with internal linkage by the candidate wrapper included above this file. */
#endif

static uint32_t rc_next(void) {
    uint32_t x = rc_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rc_rng = x;
    return x;
}

static uint8_t rc_byte(void) { return (uint8_t)rc_next(); }

static int rc_component(void) {
    static const int boundary[] = { -1, 0, 1, 127, 254, 255, 256, 511 };
    uint32_t choice = rc_next() % 4;
    return choice ? boundary[rc_next() % (sizeof(boundary) / sizeof(boundary[0]))]
                  : (int)(rc_next() % 513) - 128;
}

static void rc_fill(uint8_t *data, size_t size, uint8_t canary) {
    memset(data, canary, size);
}

static int rc_emit(FILE *output, uint32_t case_id, int fmt, int mask_index,
                   int zfunc, int zwrite, int depth_range, int mismatch) {
    static const uint32_t masks[] = {
        0xFF000000u, 0x00FFFFFFu, 0xFFFFFFFFu, 0x00000000u,
        0x00FF00FFu, 0xA55A3CC3u
    };
    static const int positions[][2] = {
        { 0, 0 }, { RC_WIDTH - 1, 0 }, { 0, RC_HEIGHT - 1 },
        { RC_WIDTH - 1, RC_HEIGHT - 1 }, { RC_WIDTH / 2, RC_HEIGHT / 2 }
    };
    RcBytes fb;
    RcZBytes zb;
    Raster rs;
    Ctx cx;
    int color[4];
    int bpp = fmt == 3 ? 4 : 2;
    size_t fb_size = (size_t)RC_STRIDE * RC_HEIGHT * bpp;
    size_t z_size = (size_t)RC_STRIDE * RC_HEIGHT * 2;
    uint8_t *fb_data = fb.bytes + RC_GUARD;
    uint8_t *zb_data = zb.bytes + RC_GUARD;
    int x, y, z, fog;
    uint32_t header[3];

    rc_fill(fb.bytes, sizeof(fb.bytes), 0xA5u);
    rc_fill(zb.bytes, sizeof(zb.bytes), 0x5Au);
    for (size_t i = 0; i < fb_size; i++) fb_data[i] = rc_byte();
    for (size_t i = 0; i < z_size; i++) zb_data[i] = rc_byte();

    memset(&rs, 0, sizeof(rs));
    rs.fb = fb_data;
    rs.zb = zb_data;
    rs.fbstride = RC_STRIDE;
    rs.zbstride = RC_STRIDE;
    rs.fmt = fmt;
    rs.bpp = bpp;
    rs.sx1 = 0;
    rs.sy1 = 0;
    rs.sx2 = RC_WIDTH - 1;
    rs.sy2 = RC_HEIGHT - 1;
    rs.depth_range = depth_range;
    rs.minz = 0x3210;
    rs.maxz = 0xCDEF;
    rs.zfunc = zfunc;
    rs.zwrite = zwrite;
    rs.afunc = CMP_ALWAYS;
    rs.aref = 0x7Fu;
    rs.amask = 0xFFu;
    rs.smask = 0xFFu;
    rs.cmask = 0x00FFFFFFu;
    rs.cref = 0x00654321u;
    rs.wmask = masks[mask_index % (sizeof(masks) / sizeof(masks[0]))];
    rs.bsrc = 1;
    rs.bdst = 1;
    rs.beq = 0;

    x = positions[case_id % (sizeof(positions) / sizeof(positions[0]))][0];
    y = positions[(case_id / 3) % (sizeof(positions) / sizeof(positions[0]))][1];
    if ((case_id & 7u) >= 5u) {
        x = (int)(rc_next() % RC_WIDTH);
        y = (int)(rc_next() % RC_HEIGHT);
    }
    z = (int)(rc_next() & 0xFFFFu);
    fog = (int)(rc_next() & 0xFFu);
    for (int i = 0; i < 4; i++) color[i] = rc_component();

    if (mismatch == 1) rs.clear = 1;
    else if (mismatch == 2) rs.afunc = CMP_LESS;
    else if (mismatch == 3) rs.fog = 1;
    else if (mismatch == 4) { rs.ctest = 1; rs.cfunc = CMP_NOTEQUAL; }
    else if (mismatch == 5) { rs.stest = 1; rs.sfunc = CMP_LEQUAL; rs.sref = 0x42; }
    else if (mismatch == 6) { rs.blend = 1; rs.bsrc = 2; rs.bdst = 3; rs.beq = 1; }
    else if (mismatch == 7) { rs.logic = 1; rs.lop = (int)(rc_next() & 15u); }
    else if (mismatch == 8) {
        rs.clear = (int)(rc_next() & 1u);
        rs.afunc = (int)(rc_next() & 7u);
        rs.fog = (int)(rc_next() & 1u);
        rs.ctest = (int)(rc_next() & 1u);
        rs.stest = (int)(rc_next() & 1u);
        rs.blend = (int)(rc_next() & 1u);
        rs.logic = (int)(rc_next() & 1u);
        rs.zfunc = (int)(rc_next() & 7u);
        rs.depth_range = (int)(rc_next() & 1u);
        rs.zwrite = (int)(rc_next() & 1u);
        rs.clear_color = (int)(rc_next() & 1u);
        rs.clear_depth = (int)(rc_next() & 1u);
        rs.clear_stencil = (int)(rc_next() & 1u);
        rs.cfunc = (int)(rc_next() & 7u);
        rs.sfunc = (int)(rc_next() & 7u);
        rs.sref = (int)(rc_next() & 0xFFu);
        rs.sfail = (int)(rc_next() & 7u);
        rs.zfail = (int)(rc_next() & 7u);
        rs.zpass = (int)(rc_next() & 7u);
        rs.bsrc = (int)(rc_next() & 15u);
        rs.bdst = (int)(rc_next() & 15u);
        rs.beq = (int)(rc_next() % 6u);
        rs.fixa = rc_next();
        rs.fixb = rc_next();
        rs.lop = (int)(rc_next() & 15u);
    }

    memset(&cx, 0, sizeof(cx));
    cx.rs = &rs;
    cx.ylo = 0;
    cx.yhi = RC_HEIGHT - 1;
#ifdef RT_PIXEL_CORPUS_CANDIDATE
    cx.renderer_simple = renderer_simple_pixel_state(&rs);
#endif
    put_pixel(&cx, x, y, z, fog, color);

    header[0] = case_id;
    header[1] = (uint32_t)fmt;
    header[2] = (uint32_t)fb_size;
    if (fwrite(header, sizeof(header), 1, output) != 1 ||
        fwrite(fb.bytes, sizeof(fb.bytes), 1, output) != 1 ||
        fwrite(zb.bytes, sizeof(zb.bytes), 1, output) != 1 ||
        fwrite(&cx.shaded, sizeof(cx.shaded), 1, output) != 1 ||
        fwrite(&cx.written, sizeof(cx.written), 1, output) != 1)
        return 0;
    rc_case_count++;
    return 1;
}

#if defined(RT_PIXEL_CORPUS_BENCHMARK)
#define RC_BENCH_WIDTH 480
#define RC_BENCH_HEIGHT 272
#define RC_BENCH_STRIDE 512
#define RC_BENCH_PIXELS (RC_BENCH_WIDTH * RC_BENCH_HEIGHT)
#define RC_BENCH_GUARD 32
#define RC_BENCH_MAX_PROFILES 20
#define RC_BENCH_MAX_SAMPLE_MS 250
#define RC_BENCH_MAX_BATCHES 4096

typedef struct {
    double share;
    int fmt, clear, blend, zfunc, zwrite, atest, fog, stest, ctest, logic, mask;
    uint32_t weight;
    Raster rs;
    Ctx cx;
    uint8_t *fb_storage, *zb_storage;
    size_t fb_size, zb_size;
} RcBenchProfile;

typedef struct {
    int x, y, z, fog;
    int color[4];
    uint8_t profile;
} RcBenchOp;

typedef void (*RcPixelFn)(Ctx *, int, int, int, int, const int[4]);
/* The volatile indirect call keeps both implementations as callable optimized routines. */
static RcPixelFn volatile rc_bench_pixel = put_pixel;

static uint64_t rc_bench_now(void) {
#ifdef _WIN32
    LARGE_INTEGER value;
    QueryPerformanceCounter(&value);
    return (uint64_t)value.QuadPart;
#else
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull + (uint64_t)value.tv_nsec;
#endif
}

static uint64_t rc_bench_frequency(void) {
#ifdef _WIN32
    LARGE_INTEGER value;
    if (!QueryPerformanceFrequency(&value)) return 0;
    return (uint64_t)value.QuadPart;
#else
    return 1000000000ull;
#endif
}

static uint64_t rc_bench_delta_ns(uint64_t begin, uint64_t end, uint64_t frequency) {
    if (end < begin || !frequency) return 0;
#ifdef _WIN32
    return (uint64_t)(((long double)(end - begin) * 1000000000.0L) / (long double)frequency);
#else
    (void)frequency;
    return end - begin;
#endif
}

static uint64_t rc_bench_hash_bytes(uint64_t hash, const void *data, size_t size) {
    const uint8_t *bytes = (const uint8_t *)data;
    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

static int rc_bench_load_profiles(const char *path, RcBenchProfile *profiles,
                                  int *count_out, uint32_t *weight_out,
                                  double *area_out) {
    FILE *input = fopen(path, "r");
    char line[512];
    int count = 0;
    uint32_t total_weight = 0;
    double total_area = 0.0;
    if (!input) return 0;
    while (fgets(line, sizeof(line), input)) {
        RcBenchProfile *profile;
        if (line[0] == '#' || line[0] == '\n' || !line[0]) continue;
        if (strncmp(line, "share,", 6) == 0) continue;
        if (count >= RC_BENCH_MAX_PROFILES) { fclose(input); return 0; }
        profile = &profiles[count];
        if (sscanf(line, "%lf,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                   &profile->share, &profile->fmt, &profile->clear, &profile->blend,
                   &profile->zfunc, &profile->zwrite, &profile->atest, &profile->fog,
                   &profile->stest, &profile->ctest, &profile->logic, &profile->mask) != 12) {
            fclose(input); return 0;
        }
        if (!(profile->share > 0.0) || profile->fmt < 0 || profile->fmt > 3 ||
            profile->clear || profile->blend || profile->atest || profile->ctest || profile->logic ||
            profile->zfunc < 0 || profile->zfunc > 7 ||
            (profile->zwrite & ~1) || (profile->fog & ~1) || (profile->stest & ~1) ||
            (profile->mask & ~1)) {
            fclose(input); return 0;
        }
        profile->weight = (uint32_t)(profile->share * 10.0 + 0.5);
        if (!profile->weight) { fclose(input); return 0; }
        total_weight += profile->weight;
        total_area += profile->share;
        count++;
    }
    {
        int read_error = ferror(input);
        int close_error = fclose(input) != 0;
        if (read_error || close_error || !count || !total_weight) return 0;
    }
    *count_out = count;
    *weight_out = total_weight;
    *area_out = total_area;
    return 1;
}

static int rc_bench_init_profile(RcBenchProfile *profile, int index) {
    const int bpp = profile->fmt == 3 ? 4 : 2;
    profile->fb_size = (size_t)RC_BENCH_STRIDE * RC_BENCH_HEIGHT * bpp;
    profile->zb_size = (size_t)RC_BENCH_STRIDE * RC_BENCH_HEIGHT * 2;
    profile->fb_storage = (uint8_t *)malloc(profile->fb_size + 2 * RC_BENCH_GUARD);
    profile->zb_storage = (uint8_t *)malloc(profile->zb_size + 2 * RC_BENCH_GUARD);
    if (!profile->fb_storage || !profile->zb_storage) return 0;

    memset(&profile->rs, 0, sizeof(profile->rs));
    profile->rs.fb = profile->fb_storage + RC_BENCH_GUARD;
    profile->rs.zb = profile->zb_storage + RC_BENCH_GUARD;
    profile->rs.fbstride = RC_BENCH_STRIDE;
    profile->rs.zbstride = RC_BENCH_STRIDE;
    profile->rs.fmt = profile->fmt;
    profile->rs.bpp = bpp;
    profile->rs.sx1 = 0;
    profile->rs.sy1 = 0;
    profile->rs.sx2 = RC_BENCH_WIDTH - 1;
    profile->rs.sy2 = RC_BENCH_HEIGHT - 1;
    profile->rs.zfunc = profile->zfunc;
    profile->rs.zwrite = profile->zwrite;
    profile->rs.depth_range = 0;
    profile->rs.minz = 0;
    profile->rs.maxz = 0xFFFF;
    profile->rs.afunc = profile->atest ? CMP_LESS : CMP_ALWAYS;
    profile->rs.aref = 0x7F;
    profile->rs.amask = 0xFF;
    profile->rs.ctest = profile->ctest;
    profile->rs.cfunc = CMP_NOTEQUAL;
    profile->rs.cref = 0x00654321u;
    profile->rs.cmask = 0x00FFFFFFu;
    profile->rs.blend = profile->blend;
    profile->rs.bsrc = 2;
    profile->rs.bdst = 3;
    profile->rs.beq = 1;
    profile->rs.logic = profile->logic;
    profile->rs.lop = 5;
    profile->rs.fog = profile->fog;
    profile->rs.fogcol = 0x007F4020u;
    profile->rs.stest = profile->stest;
    profile->rs.sfunc = CMP_ALWAYS;
    profile->rs.sref = 0x7F;
    profile->rs.smask = 0xFF;
    profile->rs.sfail = 0;
    profile->rs.zfail = 0;
    profile->rs.zpass = 0;
    profile->rs.wmask = profile->mask ? 0x00FFFFFFu : 0xFF000000u;

    memset(&profile->cx, 0, sizeof(profile->cx));
    profile->cx.rs = &profile->rs;
    profile->cx.ylo = 0;
    profile->cx.yhi = RC_BENCH_HEIGHT - 1;
#if defined(RT_PIXEL_CORPUS_BENCH_CANDIDATE)
    profile->cx.renderer_simple = renderer_simple_pixel_state(&profile->rs);
    if (!profile->cx.renderer_simple) return 0;
#endif
    (void)index;
    return 1;
}

static void rc_bench_reset(RcBenchProfile *profiles, int profile_count) {
    for (int p = 0; p < profile_count; p++) {
        RcBenchProfile *profile = &profiles[p];
        memset(profile->fb_storage, 0xA5, profile->fb_size + 2 * RC_BENCH_GUARD);
        memset(profile->zb_storage, 0x5A, profile->zb_size + 2 * RC_BENCH_GUARD);
        for (size_t i = 0; i < profile->fb_size; i++)
            profile->rs.fb[i] = (uint8_t)(i * 37u + (unsigned)p * 29u + 0x5Au);
        for (size_t i = 0; i < profile->zb_size; i += 2) {
            uint16_t depth = (uint16_t)(((i / 2u) * 131u + 0x4A31u) & 0xFFFFu);
            profile->rs.zb[i] = (uint8_t)depth;
            profile->rs.zb[i + 1] = (uint8_t)(depth >> 8);
        }
        profile->cx.shaded = 0;
        profile->cx.written = 0;
    }
}

static int rc_bench_guards(RcBenchProfile *profiles, int profile_count) {
    for (int p = 0; p < profile_count; p++) {
        RcBenchProfile *profile = &profiles[p];
        for (int i = 0; i < RC_BENCH_GUARD; i++) {
            if (profile->fb_storage[i] != 0xA5u ||
                profile->fb_storage[RC_BENCH_GUARD + profile->fb_size + i] != 0xA5u ||
                profile->zb_storage[i] != 0x5Au ||
                profile->zb_storage[RC_BENCH_GUARD + profile->zb_size + i] != 0x5Au)
                return 0;
        }
    }
    return 1;
}

static uint64_t rc_bench_result_hash(RcBenchProfile *profiles, int profile_count) {
    uint64_t hash = 14695981039346656037ull;
    for (int p = 0; p < profile_count; p++) {
        RcBenchProfile *profile = &profiles[p];
        hash = rc_bench_hash_bytes(hash, profile->fb_storage,
                                   profile->fb_size + 2 * RC_BENCH_GUARD);
        hash = rc_bench_hash_bytes(hash, profile->zb_storage,
                                   profile->zb_size + 2 * RC_BENCH_GUARD);
        hash = rc_bench_hash_bytes(hash, &profile->cx.shaded, sizeof(profile->cx.shaded));
        hash = rc_bench_hash_bytes(hash, &profile->cx.written, sizeof(profile->cx.written));
    }
    return hash;
}

static void rc_bench_do_batch(RcBenchProfile *profiles, const RcBenchOp *ops) {
    for (uint32_t i = 0; i < RC_BENCH_PIXELS; i++) {
        const RcBenchOp *op = &ops[i];
        RcBenchProfile *profile = &profiles[op->profile];
        rc_bench_pixel(&profile->cx, op->x, op->y, op->z, op->fog, op->color);
    }
}

static int rc_benchmark(const char *output_path, const char *profile_path, int sample_ms) {
    RcBenchProfile profiles[RC_BENCH_MAX_PROFILES];
    RcBenchOp *ops = NULL;
    FILE *output = NULL;
    int profile_count = 0, status = 1;
    uint32_t total_weight = 0, *counts = NULL;
    double eligible_area = 0.0;
    uint64_t frequency = rc_bench_frequency(), workload_hash = 14695981039346656037ull;
    uint64_t warmup_ns, sample_ns = 0, calls = 0, batches = 0;
    uint64_t before, after;
    if (sample_ms < 1 || sample_ms > RC_BENCH_MAX_SAMPLE_MS || !frequency) return 64;
    memset(profiles, 0, sizeof(profiles));
    if (!rc_bench_load_profiles(profile_path, profiles, &profile_count,
                                &total_weight, &eligible_area)) return 65;
    counts = (uint32_t *)calloc((size_t)profile_count, sizeof(uint32_t));
    ops = (RcBenchOp *)calloc(RC_BENCH_PIXELS, sizeof(RcBenchOp));
    if (!counts || !ops) goto done;
    for (int p = 0; p < profile_count; p++)
        if (!rc_bench_init_profile(&profiles[p], p)) goto done;

    rc_rng = 0x6D2B79F5u;
    {
        double remainders[RC_BENCH_MAX_PROFILES] = {0};
        uint32_t assigned = 0, cursor = 0;
        for (int p = 0; p < profile_count; p++) {
            double exact = (double)RC_BENCH_PIXELS * profiles[p].weight / total_weight;
            counts[p] = (uint32_t)exact;
            remainders[p] = exact - counts[p];
            assigned += counts[p];
        }
        while (assigned < RC_BENCH_PIXELS) {
            int best = 0;
            for (int p = 1; p < profile_count; p++)
                if (remainders[p] > remainders[best]) best = p;
            counts[best]++;
            remainders[best] = -1.0;
            assigned++;
        }
        /* Keep each raster state contiguous, as a real GE draw keeps one state
         * active across its covered pixels. Largest-remainder allocation makes
         * the deterministic mix match the profiled share to within one call. */
        for (int p = 0; p < profile_count; p++) {
            for (uint32_t n = 0; n < counts[p]; n++) {
                RcBenchOp *op = &ops[cursor];
                op->x = (int)(cursor % RC_BENCH_WIDTH);
                op->y = (int)(cursor / RC_BENCH_WIDTH);
                op->profile = (uint8_t)p;
                op->z = (int)(rc_next() & 0xFFFFu);
                op->fog = (int)(rc_next() & 0xFFu);
                for (int c = 0; c < 4; c++) op->color[c] = (int)(rc_next() & 0xFFu);
                cursor++;
            }
        }
        if (cursor != RC_BENCH_PIXELS) { status = 75; goto done; }
    }
    workload_hash = rc_bench_hash_bytes(workload_hash, ops,
                                        (size_t)RC_BENCH_PIXELS * sizeof(RcBenchOp));

    rc_bench_reset(profiles, profile_count);
    before = rc_bench_now();
    rc_bench_do_batch(profiles, ops);
    after = rc_bench_now();
    warmup_ns = rc_bench_delta_ns(before, after, frequency);
    if (warmup_ns > 500000000ull) { status = 72; goto done; }
    if (!rc_bench_guards(profiles, profile_count)) { status = 66; goto done; }

    /* Each timed batch is one deterministic 480x272 fragment corpus. Buffer reset is
     * deliberately outside the timer; all code under the timer calls the pixel routine. */
    while (sample_ns < (uint64_t)sample_ms * 1000000ull) {
        uint64_t delta;
        if (batches >= RC_BENCH_MAX_BATCHES) { status = 67; goto done; }
        rc_bench_reset(profiles, profile_count);
        before = rc_bench_now();
        rc_bench_do_batch(profiles, ops);
        after = rc_bench_now();
        delta = rc_bench_delta_ns(before, after, frequency);
        if (!delta) { status = 68; goto done; }
        if (delta > 500000000ull) { status = 73; goto done; }
        sample_ns += delta;
        if (sample_ns > 550000000ull) { status = 74; goto done; }
        calls += RC_BENCH_PIXELS;
        batches++;
    }
    if (!rc_bench_guards(profiles, profile_count)) { status = 69; goto done; }

    output = fopen(output_path, "wb");
    if (!output) { status = 70; goto done; }
    fprintf(output,
            "{\"schema\":\"psprecomp.gow.renderer-kernel-benchmark.v1\","
            "\"status\":\"completed\",\"timer\":\"%s\",\"thread_count\":1,"
            "\"pixels_per_batch\":%u,\"batches\":%llu,\"calls\":%llu,"
            "\"warmup_calls\":%u,\"warmup_ns\":%llu,\"sample_target_ms\":%d,"
            "\"sample_ns\":%llu,\"calls_per_second\":%.3f,"
            "\"profile_rows\":%d,\"route_eligible_area_pct\":%.1f,"
            "\"workload_fnv1a64\":\"%016llx\",\"result_fnv1a64\":\"%016llx\","
            "\"guard_bytes_intact\":true,\"fastpath_dispatch\":%s,\"profile_counts\":[",
#ifdef _WIN32
            "QueryPerformanceCounter",
#else
            "CLOCK_MONOTONIC",
#endif
            (unsigned)RC_BENCH_PIXELS, (unsigned long long)batches,
            (unsigned long long)calls, (unsigned)RC_BENCH_PIXELS,
            (unsigned long long)warmup_ns, sample_ms,
            (unsigned long long)sample_ns,
            (double)calls * 1000000000.0 / (double)sample_ns,
            profile_count, eligible_area,
            (unsigned long long)workload_hash,
            (unsigned long long)rc_bench_result_hash(profiles, profile_count),
#if defined(RT_PIXEL_CORPUS_BENCH_CANDIDATE)
            "true"
#else
            "false"
#endif
            );
    for (int p = 0; p < profile_count; p++)
        fprintf(output, "%s{\"share_pct\":%.1f,\"fmt\":%d,\"zfunc\":%d,\"zwrite\":%d,"
                        "\"fog\":%d,\"stencil\":%d,\"mask\":%d,\"calls_per_batch\":%u,"
                        "\"calls_in_sample\":%llu}",
                p ? "," : "", profiles[p].share, profiles[p].fmt, profiles[p].zfunc,
                profiles[p].zwrite, profiles[p].fog, profiles[p].stest, profiles[p].mask,
                counts[p], (unsigned long long)counts[p] * batches);
    fprintf(output, "]}\n");
    if (fclose(output) != 0) { output = NULL; status = 71; goto done; }
    output = NULL;
    status = 0;

done:
    if (output) fclose(output);
    for (int p = 0; p < profile_count; p++) {
        free(profiles[p].fb_storage);
        free(profiles[p].zb_storage);
    }
    free(counts);
    free(ops);
    return status;
}
#endif /* RT_PIXEL_CORPUS_BENCHMARK */

int main(int argc, char **argv) {
    static const int zfuncs[] = {
        CMP_NEVER, CMP_ALWAYS, CMP_EQUAL, CMP_NOTEQUAL,
        CMP_LESS, CMP_LEQUAL, CMP_GREATER, CMP_GEQUAL
    };
    FILE *output, *stats;
    uint32_t case_id = 0;
#if defined(RT_PIXEL_CORPUS_BENCHMARK)
    if (argc == 5 && !strcmp(argv[1], "--benchmark"))
        return rc_benchmark(argv[2], argv[3], atoi(argv[4]));
#endif
    if (argc != 3) return 64;
    output = fopen(argv[1], "wb");
    if (!output) return 65;

    /* Eligible state family: all framebuffer formats/masks, every depth compare and
     * write mode, and with/without the GE's depth-range test. */
    for (int fmt = 0; fmt < 4; fmt++)
        for (int mask = 0; mask < 6; mask++)
            for (size_t zi = 0; zi < sizeof(zfuncs) / sizeof(zfuncs[0]); zi++)
                for (int zw = 0; zw < 2; zw++)
                    for (int range = 0; range < 2; range++)
                        if (!rc_emit(output, case_id++, fmt, mask, zfuncs[zi], zw, range, 0)) {
                            fclose(output); return 66;
                        }

    /* One-field near misses prove every fast-path guard falls back to the original path. */
    for (int mismatch = 1; mismatch <= 7; mismatch++)
        for (int fmt = 0; fmt < 4; fmt++)
            for (int sample = 0; sample < 16; sample++)
                if (!rc_emit(output, case_id++, fmt, sample, zfuncs[sample & 7],
                             sample & 1, (sample >> 1) & 1, mismatch)) {
                    fclose(output); return 67;
                }

    /* Seeded mixed states exercise interactions among the guarded features. */
    for (int sample = 0; sample < 128; sample++)
        if (!rc_emit(output, case_id++, sample & 3, sample % 6,
                     zfuncs[sample & 7], sample & 1, (sample >> 1) & 1, 8)) {
            fclose(output); return 68;
        }
    if (fclose(output) != 0) return 69;

    stats = fopen(argv[2], "wb");
    if (!stats) return 70;
#ifdef RT_PIXEL_CORPUS_CANDIDATE
    if (fprintf(stats, "{\"schema\":\"psprecomp.gow.renderer-corpus.v1\",\"seed\":\"6D2B79F5\",\"cases\":%llu,\"fastpath_hits\":%llu}\n",
                (unsigned long long)rc_case_count,
                (unsigned long long)g_renderer_corpus_fast_hits) < 0) {
#else
    if (fprintf(stats, "{\"schema\":\"psprecomp.gow.renderer-corpus.v1\",\"seed\":\"6D2B79F5\",\"cases\":%llu,\"fastpath_hits\":0}\n",
                (unsigned long long)rc_case_count) < 0) {
#endif
        fclose(stats); return 71;
    }
    if (fclose(stats) != 0) return 72;
    return 0;
}

#endif /* RT_PIXEL_CORPUS */
