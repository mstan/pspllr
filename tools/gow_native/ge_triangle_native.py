#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Derive bounded authored through-triangle cases for the pinned GE packet adapter."""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import re


BASE_RECEIPT = Path(r"G:\Temp\Codex\psprecomp\gpu-sprite-public\public-exact-root-02\receipt.json")
BASE_RECEIPT_SHA256 = "ad16a63b8c4df48feb3ff9d21818e607b63b12e5c0834eb81cacb44a38348067"
BASE_SOURCE = Path(r"G:\Temp\Codex\psprecomp\gpu-sprite-public\public-exact-root-02\ge_contract_through_rect.c")
BASE_SOURCE_SHA256 = "da5443b026b5552d6bf2c3b315ec39488c2c4ca37b59ac028bc47e88f62dd719"
CASE_NAMES = ("triangle-cw", "triangle-ccw", "triangle-quarter", "triangle-skew")
U32_MAX = 0xFFFFFFFF


def _sha256(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def _replace_once(source: str, old: str, new: str, label: str) -> str:
    count = source.count(old)
    if count != 1:
        raise ValueError(f"{label}: expected one pinned source anchor, found {count}")
    return source.replace(old, new, 1)


def _validate_cases(cases: dict) -> dict[str, tuple[int, ...]]:
    if not isinstance(cases, dict) or set(cases) != set(CASE_NAMES):
        raise ValueError(f"cases must contain exactly the four authored names: {CASE_NAMES}")
    validated: dict[str, tuple[int, ...]] = {}
    for name in CASE_NAMES:
        words = cases[name]
        if not isinstance(words, (list, tuple)) or len(words) != 12:
            raise ValueError(f"{name} must provide exactly 12 raw u32 vertex words")
        checked: list[int] = []
        for word in words:
            if isinstance(word, bool) or not isinstance(word, int) or not 0 <= word <= U32_MAX:
                raise ValueError(f"{name} contains a non-u32 vertex word")
            checked.append(word)
        validated[name] = tuple(checked)
    return validated


def _triangle_tables(cases: dict[str, tuple[int, ...]]) -> str:
    lines: list[str] = []
    for name in CASE_NAMES:
        identifier = name.replace("-", "_")
        words = cases[name]
        lines.append(f"static const uint32_t g_{identifier}_vertices[12] = {{")
        for index in range(0, 12, 4):
            row = ", ".join(f"0x{word:08X}u" for word in words[index:index + 4])
            lines.append(f"    {row},")
        lines.append("};")
    lines.extend([
        "",
        "static const uint32_t *triangle_vertices_for_case(const char *name) {",
        "    if (!name) return NULL;",
    ])
    for name in CASE_NAMES:
        identifier = name.replace("-", "_")
        lines.append(f'    if (!strcmp(name, "{name}")) return g_{identifier}_vertices;')
    lines.extend([
        "    return NULL;",
        "}",
        "",
        "static int is_triangle_case(const char *name) {",
        "    return triangle_vertices_for_case(name) != NULL;",
        "}",
    ])
    return "\n".join(lines) + "\n\n"


def derive(source: Path, output: Path, cases: dict) -> Path:
    """Write a source-derived adapter with four bounded raw-word triangle inputs."""
    source = Path(source).resolve(strict=True)
    output = Path(output).resolve()
    if output.drive.upper() != "G:":
        raise ValueError("Derived triangle adapter output must remain on G:")
    if output.exists():
        raise FileExistsError(f"Refusing to overwrite existing derived source: {output}")
    if _sha256(BASE_RECEIPT) != BASE_RECEIPT_SHA256:
        raise ValueError("Pinned public exact packet receipt changed")
    receipt = json.loads(BASE_RECEIPT.read_bytes())
    ge_source = receipt.get("private_derived_sources", {}).get("ge", {})
    if (receipt.get("schema") != "psprecomp.gow.gpu-contract-build.v1" or
            os.path.normcase(str(Path(ge_source.get("path", "")).resolve())) !=
            os.path.normcase(str(source)) or
            ge_source.get("sha256") != BASE_SOURCE_SHA256 or
            _sha256(source) != BASE_SOURCE_SHA256):
        raise ValueError("Source is not the pinned GE adapter from the public exact packet build")

    validated = _validate_cases(cases)
    text = source.read_text(encoding="utf-8")

    globals_anchor = "static const char *g_case;\n"
    globals_addition = (
        "static uint32_t g_triangle_vertex_words[12];\n"
        "static uint32_t g_triangle_vertex_address;\n"
    )
    text = _replace_once(text, globals_anchor, globals_anchor + globals_addition,
                         "triangle witness globals")

    transfer_anchor = "static int is_transfer_case(const char *name) {\n"
    text = _replace_once(text, transfer_anchor, _triangle_tables(validated) + transfer_anchor,
                         "authored triangle case table")

    sprite_block = (
        '    if (!strcmp(name, "sprite") || !strcmp(name, "clear-sprite")) {\n'
        '        int clear = !strcmp(name, "clear-sprite");\n'
        '        return packet_add(packet, 0x10, base) &&\n'
        '               packet_add(packet, 0x9C, FRAMEBUFFER_ADDRESS & 0x00FFFFFFu) &&\n'
        '               packet_add(packet, 0x9D, FRAMEBUFFER_WIDTH) &&\n'
        '               packet_add(packet, 0xD2, 3) &&\n'
        '               packet_add(packet, 0xD4, 0) &&\n'
        '               packet_add(packet, 0xD5, 31u | (31u << 10)) &&\n'
        '               packet_add(packet, 0x42, ge_float_argument(1.0f)) &&\n'
        '               packet_add(packet, 0x43, ge_float_argument(1.0f)) &&\n'
        '               packet_add(packet, 0x45, ge_float_argument(0.0f)) &&\n'
        '               packet_add(packet, 0x46, ge_float_argument(0.0f)) &&\n'
        '               packet_add(packet, 0x12, (1u << 23) | (3u << 7) | (7u << 2)) &&\n'
        '               packet_add(packet, 0x01, vertex_address & 0x00FFFFFFu) &&\n'
        '               (!clear || packet_add(packet, 0xD3, 1u | (1u << 8))) &&\n'
        '               packet_add(packet, 0x04, (6u << 16) | 2u) &&\n'
        '               (!clear || packet_add(packet, 0xD3, 0)) &&\n'
        '               packet_add(packet, 0x0F, 0) && packet_add(packet, 0x0C, 0);\n'
        '    }\n'
    )
    triangle_sprite_block = (
        '    if (!strcmp(name, "sprite") || !strcmp(name, "clear-sprite") ||\n'
        '        is_triangle_case(name)) {\n'
        '        int clear = !strcmp(name, "clear-sprite");\n'
        '        int triangle = is_triangle_case(name);\n'
        '        return packet_add(packet, 0x10, base) &&\n'
        '               packet_add(packet, 0x9C, FRAMEBUFFER_ADDRESS & 0x00FFFFFFu) &&\n'
        '               packet_add(packet, 0x9D, FRAMEBUFFER_WIDTH) &&\n'
        '               packet_add(packet, 0xD2, 3) &&\n'
        '               packet_add(packet, 0xD4, 0) &&\n'
        '               packet_add(packet, 0xD5, 31u | (31u << 10)) &&\n'
        '               packet_add(packet, 0x42, ge_float_argument(1.0f)) &&\n'
        '               packet_add(packet, 0x43, ge_float_argument(1.0f)) &&\n'
        '               packet_add(packet, 0x45, ge_float_argument(0.0f)) &&\n'
        '               packet_add(packet, 0x46, ge_float_argument(0.0f)) &&\n'
        '               packet_add(packet, 0x12, (1u << 23) | (3u << 7) | (7u << 2)) &&\n'
        '               packet_add(packet, 0x01, vertex_address & 0x00FFFFFFu) &&\n'
        '               (!clear || packet_add(packet, 0xD3, 1u | (1u << 8))) &&\n'
        '               packet_add(packet, 0x04, triangle ? ((3u << 16) | 3u) : ((6u << 16) | 2u)) &&\n'
        '               (!clear || packet_add(packet, 0xD3, 0)) &&\n'
        '               packet_add(packet, 0x0F, 0) && packet_add(packet, 0x0C, 0);\n'
        '    }\n'
    )
    text = _replace_once(text, sprite_block, triangle_sprite_block, "triangle PRIM packet branch")

    vertex_write_anchor = (
        "    for (uint32_t i = 0; i < (REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH; ++i)\n"
        "        rt_w32(FRAMEBUFFER_ADDRESS + i * 4u, SENTINEL);\n"
    )
    triangle_vertex_write = (
        "    if (is_triangle_case(packet->name)) {\n"
        "        const uint32_t *words = triangle_vertices_for_case(packet->name);\n"
        "        if (!words || !vertex_address ||\n"
        "            (vertex_address & 0x0F000000u) != 0x08000000u) return 0;\n"
        "        g_triangle_vertex_address = vertex_address;\n"
        "        for (unsigned i = 0; i < 12u; ++i) {\n"
        "            g_triangle_vertex_words[i] = words[i];\n"
        "            rt_w32(vertex_address + i * 4u, words[i]);\n"
        "        }\n"
        "    }\n\n"
    )
    text = _replace_once(text, vertex_write_anchor, triangle_vertex_write + vertex_write_anchor,
                         "triangle vertex memory initialization")
    text = _replace_once(text,
        "    for (uint32_t i = 0; i < (REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH; ++i)",
        "    for (uint32_t i = 0; i < (is_triangle_case(packet->name) ? FRAMEBUFFER_WIDTH :\n"
        "                               REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH; ++i)",
        "initialize full triangle framebuffer guard span")
    text = _replace_once(text,
        "        rt_gpu_sync_span(FRAMEBUFFER_ADDRESS, (REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH * 4u);",
        "        rt_gpu_sync_span(FRAMEBUFFER_ADDRESS, (is_triangle_case(g_case) ? FRAMEBUFFER_WIDTH :\n"
        "                                            REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH * 4u);",
        "read back full triangle framebuffer guard span")

    guard_anchor = (
        "        if (is_textured_sprite_case(g_case)) {\n"
        "            g_framebuffer_guards_preserved = 1;\n"
    )
    guard_replacement = (
        "        if (is_textured_sprite_case(g_case) || is_triangle_case(g_case)) {\n"
        "            g_framebuffer_guards_preserved = 1;\n"
    )
    text = _replace_once(text, guard_anchor, guard_replacement,
                         "triangle framebuffer guard scan")
    text = _replace_once(text,
        "            for (unsigned y = 0; y < REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS; ++y) {",
        "            for (unsigned y = 0; y < (is_triangle_case(g_case) ? FRAMEBUFFER_WIDTH :\n"
        "                                      REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS); ++y) {",
        "check full triangle framebuffer guard span")

    triangle_result_anchor = "static int write_report(const char *path, const GePacket *packet) {\n"
    triangle_result = (
        "static int triangle_vertex_contents_preserved(void) {\n"
        "    if (!g_triangle_vertex_address) return 0;\n"
        "    for (unsigned i = 0; i < 12u; ++i)\n"
        "        if (rt_r32(g_triangle_vertex_address + i * 4u) != g_triangle_vertex_words[i])\n"
        "            return 0;\n"
        "    return 1;\n"
        "}\n\n"
        "static int triangle_case_result_ok(void) {\n"
        "    if (!is_triangle_case(g_case)) return 1;\n"
        "    if (!g_triangle_vertex_address || !g_framebuffer_guards_preserved ||\n"
        "        !g_changed_pixels || !ge_stats.prims || !rt_gpu_contract_draws() ||\n"
        "        rt_gpu_contract_exact_rect_metadata_batches() != 0u) return 0;\n"
        "    return triangle_vertex_contents_preserved();\n"
        "}\n\n"
    )
    text = _replace_once(text, triangle_result_anchor,
                         triangle_result + triangle_result_anchor,
                         "triangle result and input-preservation gate")

    triangle_report_anchor = '    fprintf(out, "\\\"commands\\\":[");\n'
    triangle_report = (
        "    if (is_triangle_case(g_case)) {\n"
        '        fprintf(out, "\\\"framebuffer_guards_preserved\\\":%s,\\\"vertex_address\\\":\\\"0x%08X\\\",\\\"vertex_contents_preserved\\\":%s,\\\"triangle_vertices\\\":[",\n'
        "                g_framebuffer_guards_preserved ? \"true\" : \"false\",\n"
        "                g_triangle_vertex_address, triangle_vertex_contents_preserved() ? \"true\" : \"false\");\n"
        "        for (unsigned i = 0; i < 12u; ++i) {\n"
        "            if (i) fputc(',', out);\n"
        '            fprintf(out, "\\\"0x%08X\\\"", rt_r32(g_triangle_vertex_address + i * 4u));\n'
        "        }\n"
        '        fputs("],", out);\n'
        "    }\n"
    )
    text = _replace_once(text, triangle_report_anchor, triangle_report + triangle_report_anchor,
                         "triangle input and framebuffer guard report")

    texture_gate = (
        "    int texture_ok = rt_gpu_contract_ok() && (!is_textured_sprite_case(g_case) ||\n"
        "                     (g_framebuffer_guards_preserved && g_texture_contents_preserved &&\n"
        "                      g_texture_padding_guards_preserved && g_texture_boundary_guards_preserved));\n"
    )
    texture_gate_new = (
        "    int texture_ok = rt_gpu_contract_ok() && (!is_textured_sprite_case(g_case) ||\n"
        "                     (g_framebuffer_guards_preserved && g_texture_contents_preserved &&\n"
        "                      g_texture_padding_guards_preserved && g_texture_boundary_guards_preserved)) &&\n"
        "                     (!is_triangle_case(g_case) || g_framebuffer_guards_preserved);\n"
    )
    text = _replace_once(text, texture_gate, texture_gate_new,
                         "triangle framebuffer guard result")

    report_pass_anchor = (
        "            (texture_ok && g_thread_entered == 1 && g_hle_entered == 1 && g_hle_returned == 1 &&\n"
    )
    report_pass_replacement = (
        "            (texture_ok && triangle_case_result_ok() && g_thread_entered == 1 &&\n"
        "             g_hle_entered == 1 && g_hle_returned == 1 &&\n"
    )
    text = _replace_once(text, report_pass_anchor, report_pass_replacement,
                         "triangle report pass gate")

    allowed_anchor = (
        '    if (strcmp(case_name, "sprite") && strcmp(case_name, "clear-sprite") &&\n'
        '        strcmp(case_name, "transfer") && strcmp(case_name, "transfer-stride16") &&\n'
        '        strcmp(case_name, "textured-sprite")) return 64;\n'
    )
    allowed_replacement = (
        '    if (strcmp(case_name, "sprite") && strcmp(case_name, "clear-sprite") &&\n'
        '        strcmp(case_name, "transfer") && strcmp(case_name, "transfer-stride16") &&\n'
        '        strcmp(case_name, "textured-sprite") && !is_triangle_case(case_name)) return 64;\n'
    )
    text = _replace_once(text, allowed_anchor, allowed_replacement,
                         "authored triangle case selection")

    allocation_anchor = (
        '    if (!strcmp(case_name, "sprite") || !strcmp(case_name, "clear-sprite") ||\n'
        '        is_textured_sprite_case(case_name)) {\n'
        '        vertex_address = k_alloc(is_textured_sprite_case(case_name) ? 48u : 32u, 0, 0x100u);\n'
    )
    allocation_replacement = (
        '    if (!strcmp(case_name, "sprite") || !strcmp(case_name, "clear-sprite") ||\n'
        '        is_textured_sprite_case(case_name) || is_triangle_case(case_name)) {\n'
        '        vertex_address = k_alloc((is_textured_sprite_case(case_name) ||\n'
        '                                 is_triangle_case(case_name)) ? 48u : 32u, 0, 0x100u);\n'
    )
    text = _replace_once(text, allocation_anchor, allocation_replacement,
                         "triangle vertex allocation size")

    run_pass_anchor = (
        "    int passed = g_thread_entered == 1 && g_hle_returned == 1 && g_thread_status == TS_DORMANT &&\n"
        "           g_scheduler_result == RT_ABORT_DEADLOCK && ge_stats.cmds[0x0F] == 1u &&\n"
    )
    run_pass_replacement = (
        "    int passed = triangle_case_result_ok() && g_thread_entered == 1 && g_hle_returned == 1 &&\n"
        "           g_thread_status == TS_DORMANT && g_scheduler_result == RT_ABORT_DEADLOCK &&\n"
        "           ge_stats.cmds[0x0F] == 1u &&\n"
    )
    text = _replace_once(text, run_pass_anchor, run_pass_replacement,
                         "triangle runtime return gate")

    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(text, encoding="utf-8", newline="\n")
    return output


def derive_software(source: Path, output: Path) -> Path:
    """Derive the CPU-only counterpart from an already-derived triangle adapter."""
    source = Path(source).resolve(strict=True)
    output = Path(output).resolve()
    if source.drive.upper() != "G:":
        raise ValueError("Triangle adapter input must remain on G:")
    if output.drive.upper() != "G:":
        raise ValueError("Derived software adapter output must remain on G:")
    if source == output:
        raise ValueError("Software derivation must not replace its input")
    if output.exists():
        raise FileExistsError(f"Refusing to overwrite existing derived source: {output}")

    text = source.read_text(encoding="utf-8")
    required = (
        "static int is_triangle_case(const char *name) {",
        "static int triangle_case_result_ok(void) {",
        "g_triangle_vertex_words[12]",
        "triangle_vertex_contents_preserved",
    )
    missing = [anchor for anchor in required if anchor not in text]
    if missing:
        raise ValueError(f"Input is not the derived triangle adapter; missing anchors: {missing}")

    text = _replace_once(
        text,
        "    if (!rt_gpu_contract_begin()) return 9;\n",
        "",
        "omit GPU device initialization",
    )
    text = _replace_once(
        text,
        "    rt_ge_set_renderer(0, 1);\n",
        "    rt_ge_set_renderer(1, 0);\n",
        "select the software GE renderer",
    )

    gpu_readback = (
        "    if (!is_transfer_case(g_case))\n"
        "        rt_gpu_sync_span(FRAMEBUFFER_ADDRESS, (is_triangle_case(g_case) ? FRAMEBUFFER_WIDTH :\n"
        "                                            REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH * 4u);\n"
    )
    text = _replace_once(text, gpu_readback, "", "remove GPU framebuffer readback")

    text = _replace_once(
        text,
        '    fprintf(out, "\\\"backend\\\":\\\"rt_ge+rt_gesoft+rt_gpu\\\",\\\"dispatch\\\":\\\"rt_hle\\\",\\\"software_only\\\":false,");\n',
        '    fprintf(out, "\\\"backend\\\":\\\"rt_ge+rt_gesoft\\\",\\\"dispatch\\\":\\\"rt_hle\\\",\\\"software_only\\\":true,");\n',
        "report the actual software backend",
    )

    triangle_gate = (
        "    if (!g_triangle_vertex_address || !g_framebuffer_guards_preserved ||\n"
        "        !g_changed_pixels || !ge_stats.prims || !rt_gpu_contract_draws() ||\n"
        "        rt_gpu_contract_exact_rect_metadata_batches() != 0u) return 0;\n"
    )
    software_triangle_gate = (
        "    if (!g_triangle_vertex_address || !g_framebuffer_guards_preserved ||\n"
        "        !g_changed_pixels || !ge_stats.prims || rt_gpu_active() ||\n"
        "        rt_gpu_contract_draws() != 0u ||\n"
        "        rt_gpu_contract_exact_rect_metadata_batches() != 0u) return 0;\n"
    )
    text = _replace_once(text, triangle_gate, software_triangle_gate,
                         "require nonempty software output and no active GPU")

    gpu_flush_gate = "ge_stats.flush_why[FLUSH_LIST_END] == 0u &&\n"
    software_flush_gate = (
        "ge_stats.flush_why[FLUSH_LIST_END] == (is_transfer_case(g_case) ? 0u : 1u) &&\n"
    )
    if text.count(gpu_flush_gate) != 2:
        raise ValueError("Expected exactly the report and process-result GPU flush predicates")
    text = text.replace(gpu_flush_gate, software_flush_gate, 2)

    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(text, encoding="utf-8", newline="\n")
    return output
