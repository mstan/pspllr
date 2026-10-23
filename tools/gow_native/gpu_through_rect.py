#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Derive a source-pinned, build-selected exact-through-rectangle GPU candidate.

The ordinary GPU packet build remains the default.  This separate builder
starts from its frozen partial-RTT build receipt, derives one consistent
GpuVertex/shader/renderer ABI, and emits another ordinary GPU-contract receipt
that can be consumed by run_gpu_contract.py.  It never runs the executable.

Modes ``sample-control`` and ``dimension-fallback`` are diagnostic builds only:
the former leaves rectangle metadata clear; the latter deliberately makes the
logical width disagree after CPU eligibility so the shader must select the
existing Sample path.  Neither mode changes the exact candidate's inputs.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from datetime import datetime, timezone
from typing import Any

sys.dont_write_bytecode = True

BASE_RECEIPT_SHA256 = "f1ec6d06685149eeb2646981110e2f7a48609aca855b6f9793d0e62b97819a43"
VULKAN_DXC_SHA256 = "74b2ab9fb05270ca1f1d7b6ced979b40cb65afdfb5842eeda1f98c5181859661"
WINDOWS_DXC_SHA256 = "e51ba98aee7656b05ecea156107398d2b62224eb185d90d0fea9d45d62733ad5"
VULKAN_DXC_DEFAULT = Path(r"C:\VulkanSDK\1.4.341.1\Bin\dxc.exe")
WINDOWS_DXC_DEFAULT = Path(
    r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.22621.0\x64\dxc.exe")
PARTIAL_ADAPTER_SHA256 = "f90075a9da6caa418b93d952884234c5a7bb80abde52b56a5e2338b1f0717e8a"
MODES = ("exact", "sample-control", "dimension-fallback")
UV_REFERENCE_SHA256 = {
    "uv025": "77830f443220a42a3414df68aa1ea42ae1e5765b3cb90ee06ef21e38e16e3572",
    "uv075": "c4bb59557113041ea872dc8eea35eddf06398c47277aaa1f8770ff587f5ac29d",
}


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def hash_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def write_json(path: Path, value: Any) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8", newline="\n")


def replace_once(text: str, anchor: str, replacement: str, label: str) -> str:
    count = text.count(anchor)
    if count != 1:
        raise ValueError(f"{label}: expected one source anchor, found {count}: {anchor[:90]!r}")
    return text.replace(anchor, replacement, 1)


def replace_shader_array(header: str, name: str, data: bytes) -> str:
    rows = [", ".join(f"0x{byte:02X}" for byte in data[index:index + 16])
            for index in range(0, len(data), 16)]
    replacement = (f"static const unsigned char {name}[{len(data)}] = {{\n    " +
                  ",\n    ".join(rows) + "\n};")
    pattern = re.compile(rf"static const unsigned char {re.escape(name)}\[\d+\] = \{{.*?\n\}};", re.S)
    result, count = pattern.subn(replacement, header)
    if count != 1:
        raise ValueError(f"Expected exactly one embedded shader array {name}, found {count}")
    return result


def compile_shader(dxc: Path, source: Path, entry: str, profile: str,
                   spirv: bool, output: Path, env: dict[str, str],
                   log_dir: Path, label: str) -> dict[str, Any]:
    command = [str(dxc), "-nologo", "-T", profile, "-E", entry, "-O3", "-Fo", str(output), str(source)]
    if spirv:
        command[1:1] = ["-spirv", "-fspv-target-env=vulkan1.0"]
    result = subprocess.run(command, cwd=log_dir, env=env, capture_output=True,
                            timeout=40, check=False,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    stdout = log_dir / f"shader-{label}.stdout.log"
    stderr = log_dir / f"shader-{label}.stderr.log"
    stdout.write_bytes(result.stdout)
    stderr.write_bytes(result.stderr)
    if result.returncode:
        detail = result.stderr.decode("mbcs", errors="replace")[-3000:]
        raise RuntimeError(f"DXC {label} exited {result.returncode}; {stderr}: {detail}")
    if not output.is_file():
        raise FileNotFoundError(output)
    return {"command": command, "exit_code": result.returncode,
            "output": str(output.resolve()), "output_sha256": digest(output),
            "output_bytes": output.stat().st_size,
            "stdout": str(stdout.resolve()), "stdout_sha256": digest(stdout),
            "stderr": str(stderr.resolve()), "stderr_sha256": digest(stderr)}


def derive_vertex_header(source: Path, output: Path) -> Path:
    text = source.read_text(encoding="utf-8")
    text = replace_once(
        text, "    float fog;\n} GpuVertex;",
        "    float fog;\n"
        "    float rect_xy[4];   /* raw (x0,y0,x1,y1), PSP fixed-16 sprite endpoints */\n"
        "    float rect_st[4];   /* raw (s0,t0,s1,t1) PSP texture endpoints, source order */\n"
        "    float rect_meta[4]; /* x: flags; y/z: logical texture width/height; w reserved */\n"
        "} GpuVertex;", "GpuVertex layout")
    path = output / "rt_gpu.h"
    path.write_text(text, encoding="utf-8", newline="\n")
    return path


def derive_gesoft(source: Path, output: Path, mode: str) -> Path:
    text = source.read_text(encoding="utf-8")
    text = replace_once(
        text, "static void gpu_vertex(GpuVertex *o, const Vtx *v, float w, int off) {\n",
        "static void gpu_vertex(GpuVertex *o, const Vtx *v, float w, int off) {\n"
        "    memset(o, 0, sizeof(*o));\n", "vertex initialization")
    text = replace_once(text, "static void gpu_rect(const Vtx *v0, const Vtx *v1) {\n",
                        "static void gpu_rect(const Vtx *v0, const Vtx *v1, int allow_exact_rect) {\n",
                        "rectangle signature")
    old = (
        "    grow((void **)&g_gv, &g_gvcap, g_ngv + 6, sizeof(GpuVertex));\n"
        "    static const int order[6] = { 0, 1, 2, 2, 1, 3 };\n"
        "    for (int i = 0; i < 6; i++) gpu_vertex(&g_gv[g_ngv++], &c[order[i]], 1.0f, 0);\n"
        "}"
    )
    allow = "allow_exact_rect" if mode != "sample-control" else "(0 && allow_exact_rect)"
    new = (
        "    grow((void **)&g_gv, &g_gvcap, g_ngv + 6, sizeof(GpuVertex));\n"
        "    size_t rect_first = g_ngv;\n"
        "    static const int order[6] = { 0, 1, 2, 2, 1, 3 };\n"
        "    for (int i = 0; i < 6; i++) gpu_vertex(&g_gv[g_ngv++], &c[order[i]], 1.0f, 0);\n"
        f"    if ({allow} && R.tex && R.through && !R.proj &&\n"
        "        !R.minf && !R.magf && !R.mipf && R.maxlevel == 0) {\n"
        "        uint32_t mode = 1u | (v0->x < v1->x ? 2u : 0u) | (v0->y < v1->y ? 4u : 0u) |\n"
        "                        (R.clampS ? 8u : 0u) | (R.clampT ? 16u : 0u);\n"
        "        float xy[4] = { (float)v0->x, (float)v0->y, (float)v1->x, (float)v1->y };\n"
        "        float st[4] = { v0->s, v0->t, v1->s, v1->t };\n"
        "        for (int i = 0; i < 6; i++) {\n"
        "            GpuVertex *o = &g_gv[rect_first + (size_t)i];\n"
        "            memcpy(o->rect_xy, xy, sizeof(xy));\n"
        "            memcpy(o->rect_st, st, sizeof(st));\n"
        "            o->rect_meta[0] = (float)mode;\n"
        "            o->rect_meta[1] = (float)R.tw[0];\n"
        "            o->rect_meta[2] = (float)R.th[0];\n"
        "        }\n"
        "    }\n"
        "}"
    )
    text = replace_once(text, old, new, "rectangle endpoint metadata")
    text = replace_once(text, "if (g_gpu) gpu_rect(a, b);",
                        "if (g_gpu) gpu_rect(a, b, 1);", "sprite-only metadata")
    text = replace_once(text, "gpu_rect(&a, &b);", "gpu_rect(&a, &b, 0);", "point exclusion")
    path = output / "rt_gesoft_through_rect.c"
    path.write_text(text, encoding="utf-8", newline="\n")
    return path


SHADER_HELPER = r"""
int exact_wrap_clamp(int v, int size, bool clamp_mode) {
    if (clamp_mode) {
        if (v >= size - 1) v = size - 1;
        if (v >= 511) v = 511;
        return v < 0 ? 0 : v;
    }
    return (v & (size - 1)) & 511;
}

float4 sample_exact_through_rect(VSOut i, float2 original_uv) {
    uint width, height;
    u_tex.GetDimensions(width, height);
    if ((uint)i.rect_meta.y != width || (uint)i.rect_meta.z != height)
        return u_tex.Sample(u_smp, original_uv);
    uint mode = (uint)i.rect_meta.x;
    int x0 = (int)i.rect_xy.x;
    int y0 = (int)i.rect_xy.y;
    int x1 = (int)i.rect_xy.z;
    int y1 = (int)i.rect_xy.w;
    int left = min(x0, x1), right = max(x0, x1);
    int top = min(y0, y1), bottom = max(y0, y1);
    int raster_x = (int)floor(i.pos.x);
    int raster_y = (int)floor(i.pos.y);
    int px16 = raster_x * 16 + 8;
    int py16 = raster_y * 16 + 8;
    precise float dx = (float)(right - left);
    precise float dy = (float)(bottom - top);
    precise float fx_numerator = (float)(px16 - left);
    precise float fy_numerator = (float)(py16 - top);
    precise float fx = fx_numerator / dx;
    precise float fy = fy_numerator / dy;
    precise float s0 = i.rect_st.x / (float)width;
    precise float t0 = i.rect_st.y / (float)height;
    precise float s1 = i.rect_st.z / (float)width;
    precise float t1 = i.rect_st.w / (float)height;
    precise float ds = s1 - s0;
    precise float dt = t1 - t0;
    precise float s_step_x = fx * ds;
    precise float s_step_y = fy * ds;
    precise float t_step_x = fx * dt;
    precise float t_step_y = fy * dt;
    precise float s = 0.0;
    precise float t = 0.0;
    if ((mode & 2u) != 0u) {
        if ((mode & 4u) != 0u) { s = s0 + s_step_x; t = t0 + t_step_y; }
        else { s = s1 - s_step_y; t = t0 + t_step_x; }
    } else {
        if ((mode & 4u) != 0u) { s = s0 + s_step_y; t = t1 - t_step_x; }
        else { s = s1 - s_step_x; t = t1 - t_step_y; }
    }
    precise float scaled_s = s * (float)width;
    precise float s_256 = scaled_s * 256.0;
    precise float scaled_t = t * (float)height;
    precise float t_256 = scaled_t * 256.0;
    int u = (int)s_256;
    int v = (int)t_256;
    u >>= 8;
    v >>= 8;
    u = exact_wrap_clamp(u, (int)width, (mode & 8u) != 0u);
    v = exact_wrap_clamp(v, (int)height, (mode & 16u) != 0u);
    return u_tex.Load(int3(u, v, 0));
}
"""


def derive_shader(source: Path, output: Path, mode: str) -> Path:
    text = source.read_text(encoding="utf-8")
    text = replace_once(text,
        "    float fog : TEXCOORD4;\n};\n\nstruct VSOut {",
        "    float fog : TEXCOORD4;\n"
        "    float4 rect_xy : TEXCOORD5;\n"
        "    float4 rect_st : TEXCOORD6;\n"
        "    float4 rect_meta : TEXCOORD7;\n};\n\nstruct VSOut {", "vertex shader input ABI")
    text = replace_once(text,
        "    noperspective float fog : TEXCOORD1;\n};",
        "    noperspective float fog : TEXCOORD1;\n"
        "    nointerpolation float4 rect_xy : TEXCOORD2;\n"
        "    nointerpolation float4 rect_st : TEXCOORD3;\n"
        "    nointerpolation float4 rect_meta : TEXCOORD4;\n};", "vertex shader output ABI")
    text = replace_once(text, "    o.fog = i.fog;\n    return o;",
        "    o.fog = i.fog;\n"
        "    o.rect_xy = i.rect_xy;\n"
        "    o.rect_st = i.rect_st;\n"
        "    o.rect_meta = i.rect_meta;\n"
        "    return o;", "vertex metadata handoff")
    text = replace_once(text, "bool alpha_test(uint func, uint a, uint ref) {",
                        SHADER_HELPER + "\nbool alpha_test(uint func, uint a, uint ref) {",
                        "exact sample helper")
    selection = ("        float4 t = i.rect_meta.x >= 1.0 ? sample_exact_through_rect(i, uv) : u_tex.Sample(u_smp, uv);"
                 if mode != "sample-control" else "        float4 t = u_tex.Sample(u_smp, uv);")
    text = replace_once(text, "        float4 t = u_tex.Sample(u_smp, uv);", selection,
                        "sample path selection")
    path = output / "ge_through_rect.hlsl"
    path.write_text(text, encoding="utf-8", newline="\n")
    return path


def derive_gpu(source: Path, output: Path, mode: str) -> Path:
    text = source.read_text(encoding="utf-8")
    text = replace_once(text, "#include <math.h>\n",
                        "#include <math.h>\n#include <stddef.h>\n", "offsetof include")
    old = (
        "    SDL_GPUVertexAttribute va[5] = {\n"
        "        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0 },\n"
        "        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 16 },\n"
        "        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 28 },\n"
        "        { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 32 },\n"
        "        { 4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, 36 },\n"
        "    };"
    )
    new = (
        "    SDL_GPUVertexAttribute va[8] = {\n"
        "        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0 },\n"
        "        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 16 },\n"
        "        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 28 },\n"
        "        { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 32 },\n"
        "        { 4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, 36 },\n"
        "        { 5, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(GpuVertex, rect_xy) },\n"
        "        { 6, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(GpuVertex, rect_st) },\n"
        "        { 7, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(GpuVertex, rect_meta) },\n"
        "    };"
    )
    text = replace_once(text, old, new, "GPU vertex attributes")
    text = replace_once(text, "ci.vertex_input_state.num_vertex_attributes = 5;",
                        "ci.vertex_input_state.num_vertex_attributes = 8;", "GPU vertex attribute count")
    text = replace_once(text, "#include \"gpu_shaders.h\"\n",
        "#include \"gpu_shaders.h\"\n\n"
        "extern void rt_gpu_contract_note_exact_rect(void);\n", "analytic draw witness declaration")
    old_tail = (
        "    float sq = rt_gpu_aspect_squeeze();\n"
        "    if (sq != 1.0f && d->through && !d->tex_target && !(d->flags & GPU_F_CLEAR) && bx1 - bx0 < DISP_W - 8 && rt_gpu_shown_fb(t->addr)) {\n"
        "        float cx = (float)ox + DISP_W / 2.0f;\n"
        "        for (uint32_t i = 0; i < n; i++) o[i].x = cx + (o[i].x - cx) * sq;\n"
        "    }\n"
        "    g_nverts += n;"
    )
    mutation = ("                for (uint32_t k = 0; k < 6u; k++) o[first + k].rect_meta[1] += 1.0f;\n"
                if mode == "dimension-fallback" else "")
    new_tail = (
        "    float sq = rt_gpu_aspect_squeeze();\n"
        "    if (sq != 1.0f && d->through && !d->tex_target && !(d->flags & GPU_F_CLEAR) && bx1 - bx0 < DISP_W - 8 && rt_gpu_shown_fb(t->addr)) {\n"
        "        float cx = (float)ox + DISP_W / 2.0f;\n"
        "        for (uint32_t i = 0; i < n; i++) o[i].x = cx + (o[i].x - cx) * sq;\n"
        "    }\n"
        "    int exact_rect_eligible = d->through && d->textured && !(d->flags & GPU_F_PROJ) &&\n"
        "                              !d->minf && !d->magf && !d->mipf && d->levels == 1 && tex &&\n"
        "                              sample_dimensions_known && sample_width > 0 && sample_height > 0 &&\n"
        "                              t->s == 1 && sq == 1.0f;\n"
        "    int exact_rect_used = 0;\n"
        "    if (!exact_rect_eligible) {\n"
        "        for (uint32_t i = 0; i < n; i++)\n"
        "            if (o[i].rect_meta[0] >= 1.0f) o[i].rect_meta[0] = 0.0f;\n"
        "    } else {\n"
        "        uint32_t run = 0;\n"
        "        while (run < n) {\n"
        "            if (o[run].rect_meta[0] < 1.0f) { run++; continue; }\n"
        "            uint32_t end = run;\n"
        "            while (end < n && o[end].rect_meta[0] >= 1.0f) end++;\n"
        "            uint32_t run_length = end - run;\n"
        "            if (run_length % 6u) {\n"
        "                for (uint32_t j = run; j < end; j++) o[j].rect_meta[0] = 0.0f;\n"
        "                run = end;\n"
        "                continue;\n"
        "            }\n"
        "            for (uint32_t first = run; first < end; first += 6u) {\n"
        "                int rect_width = (int)o[first].rect_meta[1];\n"
        "                int rect_height = (int)o[first].rect_meta[2];\n"
        "                int group_valid = rect_width > 0 && rect_height > 0 &&\n"
        "                                  (float)rect_width == o[first].rect_meta[1] &&\n"
        "                                  (float)rect_height == o[first].rect_meta[2];\n"
        "                for (uint32_t k = 1; k < 6u; k++) {\n"
        "                    GpuVertex *a = &o[first], *b = &o[first + k];\n"
        "                    if (b->rect_meta[0] != a->rect_meta[0] ||\n"
        "                        b->rect_meta[1] != a->rect_meta[1] ||\n"
        "                        b->rect_meta[2] != a->rect_meta[2] ||\n"
        "                        b->rect_meta[3] != a->rect_meta[3] ||\n"
        "                        memcmp(a->rect_xy, b->rect_xy, sizeof(a->rect_xy)) ||\n"
        "                        memcmp(a->rect_st, b->rect_st, sizeof(a->rect_st))) group_valid = 0;\n"
        "                }\n"
        "                if (!group_valid || sample_width != rect_width || sample_height != rect_height) {\n"
        "                    for (uint32_t k = 0; k < 6u; k++) o[first + k].rect_meta[0] = 0.0f;\n"
        "                    continue;\n"
        "                }\n"
        "                for (uint32_t k = 0; k < 6u; k++) {\n"
        "                    o[first + k].rect_xy[0] += (float)ox * 16.0f;\n"
        "                    o[first + k].rect_xy[2] += (float)ox * 16.0f;\n"
        "                    o[first + k].rect_xy[1] += (float)oy * 16.0f;\n"
        "                    o[first + k].rect_xy[3] += (float)oy * 16.0f;\n"
        "                }\n"
        + mutation +
        "                exact_rect_used = 1;\n"
        "            }\n"
        "            run = end;\n"
        "        }\n"
        "    }\n"
        "    if (exact_rect_used) rt_gpu_contract_note_exact_rect();\n"
        "    g_nverts += n;"
    )
    text = replace_once(text, old_tail, new_tail, "linear rectangle eligibility and endpoint offsets")
    text = replace_once(text,
        "    SDL_GPUTexture *tex = NULL;\n    uint32_t extra = 0;\n    if (d->textured) {",
        "    SDL_GPUTexture *tex = NULL;\n"
        "    int sample_width = 0, sample_height = 0, sample_dimensions_known = 0;\n"
        "    uint32_t extra = 0;\n    if (d->textured) {", "sample dimension state")
    text = replace_once(text,
        "            if (s >= 0) tex = snapshot(s, tx, ty, d->tex_w, d->tex_h);",
        "            if (s >= 0) {\n"
        "                tex = snapshot(s, tx, ty, d->tex_w, d->tex_h);\n"
        "                if (tex && g_targets[s].s == 1 && d->tex_w > 0 && d->tex_h > 0) {\n"
        "                    sample_width = d->tex_w;\n"
        "                    sample_height = d->tex_h;\n"
        "                    sample_dimensions_known = 1;\n"
        "                }\n            }", "scale-one target snapshot dimensions")
    text = replace_once(text,
        "                tex = e->tex;\n                e->used = g_frame;",
        "                tex = e->tex;\n                e->used = g_frame;\n"
        "                if (!e->replaced && e->w > 0 && e->h > 0) {\n"
        "                    sample_width = e->w;\n"
        "                    sample_height = e->h;\n"
        "                    sample_dimensions_known = 1;\n                }", "decoded texture dimensions")
    path = output / "rt_gpu_through_rect.c"
    path.write_text(text, encoding="utf-8", newline="\n")
    return path


def derive_ge_adapter(source: Path, output: Path, uv_endpoints: str) -> Path:
    text = source.read_text(encoding="utf-8")
    text = replace_once(text, '#include "rt_gpu.h"\n',
        '#include "rt_gpu.h"\nextern unsigned rt_gpu_contract_exact_rect_metadata_batches(void);\n',
        "analytic counter declaration")
    text = replace_once(text,
        r'\"gpu_guard_errors\":%u,\"gpu_draws\":%u,\"gpu_target_texture_draws\":%u,',
        r'\"analytic_rect_metadata_batches\":%u,\"gpu_guard_errors\":%u,\"gpu_draws\":%u,\"gpu_target_texture_draws\":%u,',
        "packet analytic counter field")
    text = replace_once(text,
        "            rt_gpu_contract_errors(),\n",
        "            rt_gpu_contract_exact_rect_metadata_batches(), rt_gpu_contract_errors(),\n",
        "packet analytic counter argument")
    endpoint_words = {
        "uv025": ("0x3E800000u", "0x40C80000u"),
        "uv075": ("0x3F400000u", "0x40D80000u"),
    }
    if uv_endpoints != "baseline":
        if uv_endpoints not in endpoint_words:
            raise ValueError(f"Unsupported fixture UV endpoint selection {uv_endpoints}")
        for original, replacement in zip(("0x3F000000u", "0x40D00000u"),
                                          endpoint_words[uv_endpoints]):
            if text.count(original) != 2:
                raise ValueError(f"Expected exactly two fixture endpoint words {original}")
            text = text.replace(original, replacement)
    path = output / "ge_contract_through_rect.c"
    path.write_text(text, encoding="utf-8", newline="\n")
    return path


def derive_rtt_adapter(source: Path, output: Path) -> Path:
    text = source.read_text(encoding="utf-8")
    text = replace_once(text, "static unsigned g_target_texture_draw_calls;\n",
        "static unsigned g_target_texture_draw_calls;\nstatic unsigned g_exact_rect_metadata_batches;\n",
        "RTT analytic counter")
    text = replace_once(text, "void rt_gpu_contract_note_draw(int textured, int target_texture) {\n",
        "void rt_gpu_contract_note_exact_rect(void) { ++g_exact_rect_metadata_batches; }\n\n"
        "unsigned rt_gpu_contract_exact_rect_metadata_batches(void) { return g_exact_rect_metadata_batches; }\n\n"
        "void rt_gpu_contract_note_draw(int textured, int target_texture) {\n", "RTT counter functions")
    text = replace_once(text, "    g_target_texture_draw_calls = 0;\n",
        "    g_target_texture_draw_calls = 0;\n    g_exact_rect_metadata_batches = 0;\n", "RTT counter reset")
    text = replace_once(text,
        r'\"guard_errors\":%u,\"guard_error_name\":\"%s\",\"source_guards_preserved\":%s,',
        r'\"analytic_rect_metadata_batches\":%u,\"guard_errors\":%u,\"guard_error_name\":\"%s\",\"source_guards_preserved\":%s,',
        "RTT analytic report field")
    text = replace_once(text,
        "            g_target_texture_draw_calls, g_contract_errors, gpu_contract_error_name(),\n",
        "            g_target_texture_draw_calls, g_exact_rect_metadata_batches, g_contract_errors, gpu_contract_error_name(),\n",
        "RTT analytic report argument")
    path = output / "gpu_contract_through_rect_partial.c"
    path.write_text(text, encoding="utf-8", newline="\n")
    return path


def load_and_validate_base(path: Path, gc: Any) -> tuple[dict[str, Any], Path, Path, dict[str, str]]:
    if digest(path) != BASE_RECEIPT_SHA256:
        raise ValueError("Frozen guarded base GPU receipt hash changed")
    base = json.loads(path.read_bytes())
    if (base.get("schema") != "psprecomp.gow.gpu-contract-build.v1" or
            base.get("status") != "built-unexecuted" or
            base.get("pin") != gc.PIN or
            base.get("rtt_selection", {}).get("case") != gc.RTT_PARTIAL_CASE):
        raise ValueError("Expected the frozen guarded partial-RTT GPU build receipt")
    source = Path(base["source"]).resolve(strict=True)
    build = source / "build/cmake_full"
    profile_path = Path(base["profile_receipt"]["path"]).resolve(strict=True)
    for field in ("response", "executable"):
        item = base["build"]
        path_value = Path(item[field]).resolve(strict=True)
        if digest(path_value) != item[f"{field}_sha256"]:
            raise ValueError(f"Frozen base {field} changed")
    for item in base["build"]["linked_inputs"]:
        path_value = Path(item["path"]).resolve(strict=True)
        if digest(path_value) != item["sha256"]:
            raise ValueError(f"Frozen base linked input changed: {path_value}")
    for item in base["baseline_link_inputs"]:
        path_value = Path(item["path"]).resolve(strict=True)
        if digest(path_value) != item["sha256"]:
            raise ValueError(f"Pinned donor link input changed: {path_value}")
    for name, item in base["private_derived_sources"].items():
        path_value = Path(item["path"]).resolve(strict=True)
        if digest(path_value) != item["sha256"]:
            raise ValueError(f"Guarded base derived source changed: {name}")
    source_info = base["source_identity"]
    tracked_builder = base.get("tracked_adapters", {}).get("gpu_contract_py", {})
    builder_path = Path(gc.__file__).resolve(strict=True)
    if (Path(tracked_builder.get("path", "")).resolve(strict=True) != builder_path or
            digest(builder_path) != tracked_builder.get("sha256")):
        raise ValueError("Public GPU contract builder differs from the frozen base build")
    if not (source / "runtime/rt_gpu.c").is_file():
        raise FileNotFoundError(source / "runtime/rt_gpu.c")
    git = shutil.which("git")
    if not git:
        raise FileNotFoundError("git.exe is required for pinned donor source verification")
    donor_pins = gc.require_pinned_sources(source, git)
    image = Path(base["runtime_image"]["path"]).resolve(strict=True)
    if digest(image) != base["runtime_image"]["sha256"]:
        raise ValueError("Frozen corrected runtime image changed")
    profile = json.loads(profile_path.read_bytes())
    if profile.get("prepared_identity") != source_info or profile.get("pin") != gc.PIN:
        raise ValueError("Selected source profile no longer matches the prepared donor")
    profile_objects = profile.get("objects", {})
    for name, expected in profile_objects.items():
        object_path = profile_path.parent / (Path(name).stem + ".obj")
        if digest(object_path) != expected:
            raise ValueError(f"Selected game profile object changed: {name}")
    adapter = Path(__file__).with_name("gpu_contract_partial.c").resolve(strict=True)
    if digest(adapter) != PARTIAL_ADAPTER_SHA256:
        raise ValueError("Tracked partial-preserve RTT adapter hash changed")
    partial_reference = base["rtt_selection"]["software_reference_receipt"]
    gc.validate_partial_rtt_reference(Path(partial_reference["path"]).resolve(strict=True), adapter)
    return base, source, build, donor_pins


def validate_uv_reference(path: Path, uv_endpoints: str, gc: Any) -> dict[str, Any]:
    expected_hash = UV_REFERENCE_SHA256.get(uv_endpoints)
    if expected_hash is None or digest(path) != expected_hash:
        raise ValueError(f"Pinned {uv_endpoints} software reference receipt hash changed")
    reference = json.loads(path.read_bytes())
    if (reference.get("schema") != "recorded-ge-reference-receipt-v1" or
            reference.get("status") != "passed" or
            reference.get("reference_revision") != gc.REFERENCE_REVISION or
            reference.get("reference_archive_sha256") != gc.REFERENCE_ARCHIVE_SHA256 or
            reference.get("reference_runtime_jar_sha256") != gc.REFERENCE_RUNTIME_SHA256 or
            {item.get("case") for item in reference.get("cases", [])} != set(gc.CORPUS) or
            len(reference.get("cases", [])) != len(gc.CORPUS)):
        raise ValueError(f"Pinned {uv_endpoints} software reference identity is incomplete")
    root = Path(reference.get("output_root", "")).resolve(strict=True)
    if root.drive.upper() != "G:":
        raise ValueError("UV-control software reference data must remain on G:")
    for case in reference["cases"]:
        if case.get("passed") is not True or case.get("stdout_json", {}).get("case") != case.get("case"):
            raise ValueError(f"UV-control reference case is incomplete: {case.get('case')}")
    return reference


def build(args: argparse.Namespace, output: Path) -> dict[str, Any]:
    here = Path(__file__).resolve().parent
    if str(here) not in sys.path:
        sys.path.insert(0, str(here))
    import gpu_contract as gc
    helper = gc.import_build_tools()
    base_path = args.base_build_receipt.resolve(strict=True)
    base, source, build_dir, donor_pins = load_and_validate_base(base_path, gc)
    if args.mode not in MODES:
        raise ValueError(f"Unsupported derivation mode {args.mode}")
    source_runtime = source / "runtime"
    environment_root = output / "toolchain"
    env = gc.make_environment(environment_root)
    if args.vcpkg_root:
        vcpkg = args.vcpkg_root.resolve(strict=True)
    else:
        vcpkg = Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\vcpkg")
    env["VCPKG_ROOT"] = str(vcpkg)
    initialized_env, cl, linker = helper.vs_environment(environment_root, env.copy())
    base_toolchain = base["toolchain"]
    if (os.path.normcase(str(cl.resolve())) != os.path.normcase(str(Path(base_toolchain["compiler"]).resolve())) or
            os.path.normcase(str(linker.resolve())) != os.path.normcase(str(Path(base_toolchain["linker"]).resolve()))):
        raise ValueError("Current MSVC tools differ from the frozen guarded base build")

    vulkan_dxc = args.vulkan_dxc.resolve(strict=True)
    windows_dxc = args.windows_dxc.resolve(strict=True)
    if digest(vulkan_dxc) != VULKAN_DXC_SHA256 or digest(windows_dxc) != WINDOWS_DXC_SHA256:
        raise ValueError("Pinned DXC tool hash changed")
    initialized_env["VULKAN_SDK"] = str(vulkan_dxc.parent.parent)

    runtime_out = output / "runtime"
    runtime_out.mkdir()
    (runtime_out / "shaders").mkdir()
    for name in ("rt_gpu.h", "gpu_shaders.h"):
        shutil.copyfile(source_runtime / name, runtime_out / name)
    header = derive_vertex_header(runtime_out / "rt_gpu.h", runtime_out)
    base_sources = base["private_derived_sources"]
    gesoft_base = Path(base_sources["gesoft"]["path"]).resolve(strict=True)
    gpu_base = Path(base_sources["gpu"]["path"]).resolve(strict=True)
    ge_base = Path(base_sources["ge"]["path"]).resolve(strict=True)
    gesoft = derive_gesoft(gesoft_base, runtime_out, args.mode)
    gpu = derive_gpu(gpu_base, runtime_out, args.mode)

    shader = derive_shader(source_runtime / "shaders/ge.hlsl", runtime_out / "shaders", args.mode)
    shader_out = output / "shaders"
    shader_out.mkdir()
    shader_commands = []
    for entry, profile, stem in (("vs_main", "vs_6_0", "ge_vs"), ("fs_main", "ps_6_0", "ge_fs")):
        for flavor, dxc, spirv in (("spirv", vulkan_dxc, True), ("dxil", windows_dxc, False)):
            shader_commands.append(compile_shader(
                dxc, shader, entry, profile, spirv, shader_out / f"{stem}.{flavor}.bin",
                initialized_env, output, f"{stem}-{flavor}"))
    shader_header = (runtime_out / "gpu_shaders.h").read_text(encoding="utf-8")
    for stem in ("ge_vs", "ge_fs"):
        for flavor in ("spirv", "dxil"):
            data = (shader_out / f"{stem}.{flavor}.bin").read_bytes()
            shader_header = replace_shader_array(shader_header, f"{stem}_{flavor}", data)
    (runtime_out / "gpu_shaders.h").write_text(shader_header, encoding="utf-8", newline="\n")

    ge_adapter = derive_ge_adapter(ge_base, output, args.uv_endpoints)
    partial_adapter_path = Path(__file__).with_name("gpu_contract_partial.c").resolve(strict=True)
    partial_adapter = derive_rtt_adapter(partial_adapter_path, output)
    compile_tlog = build_dir / "gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog"
    link_tlog = build_dir / "gow_rt.dir/Release/gow_rt.tlog/link.command.1.tlog"
    for key, path in (("compile_tlog", compile_tlog), ("link_tlog", link_tlog)):
        expected = base["toolchain"][key]
        if digest(path) != expected["sha256"]:
            raise ValueError(f"Frozen base {key} changed")
    compiled = {}
    specs = (
        (source_runtime / "rt_gesoft.c", gesoft, "rt_gesoft_through_rect"),
        (source_runtime / "rt_gpu.c", gpu, "rt_gpu_through_rect"),
        (source_runtime / "rt_core.c", ge_adapter, "ge_contract_through_rect"),
        (source_runtime / "rt_core.c", partial_adapter, "gpu_contract_through_rect_partial"),
    )
    for original, derived, stem in specs:
        compiled[stem] = gc.compile_object(helper, compile_tlog, original, derived,
                                           output, stem, cl, initialized_env, build_dir)
    base_compiled = base["compiled_objects"]
    frozen_packet_objects = {}
    for key, expected_name in (("rt_main_gpu_contract", "rt_main.obj"),
                               ("rt_core_gpu_contract", "rt_core.obj")):
        item = base_compiled.get(key)
        if not isinstance(item, dict):
            raise ValueError(f"Frozen base packet object is missing: {key}")
        object_path = Path(item["object"]).resolve(strict=True)
        if digest(object_path) != item["object_sha256"]:
            raise ValueError(f"Frozen base packet object changed: {key}")
        linked_match = [entry for entry in base["build"]["linked_inputs"]
                        if Path(entry["path"]).resolve(strict=True) == object_path]
        if len(linked_match) != 1 or linked_match[0]["sha256"] != item["object_sha256"]:
            raise ValueError(f"Base packet object is not the exact authenticated link input: {key}")
        frozen_packet_objects[expected_name] = object_path
    replacements = {
        "rt_main.obj": frozen_packet_objects["rt_main.obj"],
        "rt_core.obj": frozen_packet_objects["rt_core.obj"],
        "rt_gesoft.obj": Path(compiled["rt_gesoft_through_rect"]["object"]),
        "rt_gpu.obj": Path(compiled["rt_gpu_through_rect"]["object"]),
    }
    extras = [
        (Path(compiled["ge_contract_through_rect"]["object"]), "native-rt-hle-ge-packet-adapter-through-rect"),
        (Path(compiled["gpu_contract_through_rect_partial"]["object"]), "native-gpu-rtt-partial-adapter-through-rect"),
    ]
    linked = gc.build_link(helper, link_tlog, build_dir, output, linker, initialized_env,
                           Path(base["profile_receipt"]["path"]).resolve(strict=True),
                           base["source_identity"], replacements, extras)
    for object_name, expected_path in frozen_packet_objects.items():
        linked_match = [entry for entry in linked["linked_inputs"]
                        if Path(entry["path"]).resolve(strict=True) == expected_path]
        if len(linked_match) != 1 or digest(expected_path) != linked_match[0]["sha256"]:
            raise ValueError(f"Final packet link did not preserve authenticated {object_name}")
    replaced_base_paths = {
        os.path.normcase(str(Path(base_compiled[key]["object"]).resolve()))
        for key in ("rt_gesoft_gpu_contract", "rt_gpu_gpu_contract",
                    "ge_contract_gpu", "gpu_contract")
    }
    base_unchanged = [item for item in base["build"]["linked_inputs"]
                      if os.path.normcase(str(Path(item["path"]).resolve()))
                      not in replaced_base_paths]
    final_by_path = {os.path.normcase(str(Path(item["path"]).resolve())): item
                     for item in linked["linked_inputs"]}
    for item in base_unchanged:
        key = os.path.normcase(str(Path(item["path"]).resolve()))
        current = final_by_path.get(key)
        if current is None or current["sha256"] != item["sha256"]:
            raise ValueError(f"Unchanged base link input did not remain byte-identical: {item['path']}")

    source_files = {
        "builder": {"path": str(Path(__file__).resolve()), "sha256": digest(Path(__file__))},
        "gpu_contract_builder": {"path": str(Path(gc.__file__).resolve()), "sha256": digest(Path(gc.__file__))},
        "donor_source_pins": donor_pins,
        "base_build_receipt": {"path": str(base_path), "sha256": digest(base_path)},
        "base_guarded_sources": {
            name: {"path": item["path"], "sha256": item["sha256"]}
            for name, item in base_sources.items()},
        "partial_rtt_adapter": {"path": str(partial_adapter_path), "sha256": digest(partial_adapter_path)},
    }
    uv_reference = None
    if args.uv_endpoints == "baseline":
        selected_reference_path = Path(base["reference_receipt"]["path"]).resolve(strict=True)
        if digest(selected_reference_path) != base["reference_receipt"]["sha256"]:
            raise ValueError("Frozen baseline software GE reference receipt changed")
        selected_reference = json.loads(selected_reference_path.read_bytes())
    else:
        if args.uv_reference_receipt is None:
            raise ValueError("UV-control endpoint builds require --uv-reference-receipt")
        selected_reference_path = args.uv_reference_receipt.resolve(strict=True)
        selected_reference = validate_uv_reference(selected_reference_path, args.uv_endpoints, gc)
        uv_reference = {"path": str(selected_reference_path), "sha256": digest(selected_reference_path),
                        "endpoint_words": ["0x3E800000u", "0x40C80000u"] if args.uv_endpoints == "uv025"
                        else ["0x3F400000u", "0x40D80000u"]}
    derived_sources = {
        "vertex_header": header, "gesoft": gesoft, "gpu": gpu, "ge_shader": shader,
        "shader_header": runtime_out / "gpu_shaders.h", "ge_adapter": ge_adapter,
        "partial_rtt_adapter": partial_adapter,
    }
    receipt = copy.deepcopy(base)
    receipt["created_utc"] = datetime.now(timezone.utc).isoformat()
    receipt["scope"]["binary_execution"] = False
    receipt["scope"]["gpu_device_initialized"] = False
    receipt["scope"]["claims"] = [
        "MSVC/DXC compile and link of a source-derived through-rectangle candidate",
        "source-selected rect metadata is restricted to eligible through textured rectangles",
        "candidate not executed by this builder; use the pinned packet comparison runner",
        "not a full-game or performance qualification",
    ]
    receipt["through_rect_selection"] = {
        "schema": "psprecomp.gow.through-rect-build-selection.v1",
        "mode": args.mode,
        "uv_endpoints": args.uv_endpoints,
        "mode_scope": ("exact through-rectangle sampling candidate" if args.mode == "exact" else
                       "diagnostic old-Sample control; no analytic metadata" if args.mode == "sample-control" else
                       "diagnostic shader-dimension-mismatch fallback; not a production path"),
        "metadata_grouping": "single linear scan over contiguous tagged runs; validate each six-vertex gpu_rect group from immutable fields before changing all six; malformed/mixed groups clear all six flags",
        "logical_dimensions": "R.tw/R.th metadata; CPU eligibility requires known equal actual source dims and scale-one target snapshots; shader GetDimensions mismatch returns existing Sample",
        "other_modes": "zero metadata keeps existing Sample path; other primitive modes unchanged",
        "vertex_abi_consumers": {"rebuilt": ["runtime/rt_gesoft.c", "runtime/rt_gpu.c"],
                                 "source_search": "only these two pinned runtime C files and rt_gpu.h contain GpuVertex declarations/usages"},
        "private_attempt09_source_identity": {
            "builder_sha256": "2538e76901077dcbff87ed8520a74912b830cfb0f1b0a1bd6b65c172f0eaab93",
            "role": "historical source-byte comparison only; not a build input",
        },
        "source_files": source_files,
        "frozen_packet_objects": {
            name: {"path": str(path), "sha256": digest(path)}
            for name, path in frozen_packet_objects.items()},
        "unchanged_base_link_inputs": base_unchanged,
        "uv_control_reference": uv_reference,
        "derived_sources": {name: {"path": str(path.resolve()), "sha256": digest(path)}
                             for name, path in derived_sources.items()},
        "shader_compiles": shader_commands,
        "toolchain": {"vulkan_dxc": str(vulkan_dxc), "vulkan_dxc_sha256": digest(vulkan_dxc),
                      "windows_dxc": str(windows_dxc), "windows_dxc_sha256": digest(windows_dxc),
                      "cl": str(cl), "linker": str(linker), "vcpkg_root": str(vcpkg)},
        "compiled_objects": compiled,
    }
    receipt["private_derived_sources"].update({
        "gesoft": {"path": str(gesoft.resolve()), "sha256": digest(gesoft)},
        "gpu": {"path": str(gpu.resolve()), "sha256": digest(gpu)},
        "ge": {"path": str(ge_adapter.resolve()), "sha256": digest(ge_adapter)},
    })
    receipt["compiled_objects"] = compiled
    receipt["tracked_adapters"]["gpu_contract_c"] = {
        "path": str(partial_adapter.resolve()), "sha256": digest(partial_adapter),
        "derived_from": str(partial_adapter_path), "derived_from_sha256": digest(partial_adapter_path)}
    receipt["rtt_selection"]["selected_adapter_source"] = {
        "path": str(partial_adapter.resolve()), "sha256": digest(partial_adapter)}
    receipt["rtt_selection"]["selected_adapter_object"] = compiled["gpu_contract_through_rect_partial"]
    receipt["reference_receipt"] = {
        "path": str(selected_reference_path), "sha256": digest(selected_reference_path),
        "revision": selected_reference.get("reference_revision"),
        "archive_sha256": selected_reference.get("reference_archive_sha256"),
        "runtime_jar_sha256": selected_reference.get("reference_runtime_jar_sha256"),
        "cases": list(gc.CORPUS),
    }
    receipt["build"] = linked
    receipt["through_rect_selection"]["linked_source_hashes"] = {
        item["path"]: item["sha256"] for item in linked["linked_inputs"]
        if item["role"] in {"private-derived-object", "native-rt-hle-ge-packet-adapter-through-rect",
                             "native-gpu-rtt-partial-adapter-through-rect"}}
    return receipt


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-build-receipt", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--mode", choices=MODES, default="exact")
    parser.add_argument("--uv-endpoints", choices=("baseline", "uv025", "uv075"), default="baseline")
    parser.add_argument("--uv-reference-receipt", type=Path,
                        help="Frozen original-software receipt for uv025/uv075 endpoint controls")
    parser.add_argument("--vulkan-dxc", type=Path, default=VULKAN_DXC_DEFAULT)
    parser.add_argument("--windows-dxc", type=Path, default=WINDOWS_DXC_DEFAULT)
    parser.add_argument("--vcpkg-root", type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() != "G:":
        parser.error("Generated build output must remain on G:")
    if output.exists():
        parser.error(f"Refusing to overwrite existing output directory: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.mkdir()
    try:
        receipt = build(args, output)
        write_json(output / "receipt.json", receipt)
        print(json.dumps({"status": receipt["status"], "mode": args.mode,
                          "output": str(output),
                          "executable": receipt["build"]["executable"],
                          "executable_sha256": receipt["build"]["executable_sha256"],
                          "compiled_objects": len(receipt["compiled_objects"])}, sort_keys=True))
        return 0
    except Exception as exc:
        write_json(output / "error.json", {"status": "error", "mode": args.mode,
                                             "error_type": type(exc).__name__,
                                             "error": str(exc)})
        print(f"ERROR: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
