#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a private, device-unexecuted GPU packet contract binary for GoW.

The binary routes the existing synthetic sprite/texture/transfer packet corpus
through the donor's actual rt_hle GE enqueue path. A separate entry adds a CPU
write into a live render target, target-texture sampling, and explicit readback.
This script compiles and links only; it never executes the resulting binary.
"""
from __future__ import annotations

import argparse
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

PIN = "ef886b037bf936921835f563e03008dea87dfa3e"
PINNED_ELF_SHA256 = "7498bed2471b920040108077a0141c7dd3126c0d1c98c3b529e3d274ea89d9a2"
PINNED_IMAGE_SHA256 = "32edfaf9a10cd3e8a03eb2bc7b47db6f9f267afe9b2528653d3855aed0741eeb"
REFERENCE_REVISION = "cd20cf312b358b4260f26f6754f9c62926c70ba6"
REFERENCE_ARCHIVE_SHA256 = "e9ccee62d314db6e5e869b002f6a0493f200f28fcac955340b4cf19a98462297"
REFERENCE_RUNTIME_SHA256 = "cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d"
TASK_ROOT_DEFAULT = Path(r"G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022")
OUTPUT_PREFIX = "gpu-contract-build-"
CORPUS = ("sprite", "clear-sprite", "transfer", "transfer-stride16", "textured-sprite")
RTT_CASE = "cpu-write-rtt-readback"
RTT_PARTIAL_CASE = "cpu-write-rtt-partial-preserve"
GPU_DRIVER = "vulkan"
PARTIAL_REFERENCE_SCHEMA = "jpcsp-ge-rtt-partial-preserve-reference-receipt-v1"
PARTIAL_ADAPTER_SHA256 = "3d8c3a63a7a59ef4ebec0386c8221b2654d88dd8572edeebbf339c0ce72dd9ee"
PARTIAL_REFERENCE_DERIVATION = {
    "public_gpu_contract_c_sha256": "bf25f061029e29918ccbfbdffdef2431b0f2f066c6009a71e30f5ae1b64a9127",
    "public_reference_fixture_java_sha256": "ad7891a575c38c00bfbe080f1093eda6f4b4548b8b9a3b6610b464a1c89a1c9c",
    "public_reference_runner_py_sha256": "d5dcddd44e5d4cde8808b46ec2fe6859c668832af60350303bcddaac878fc221",
    "public_gpu_contract_builder_py_sha256": "3bfaad11d7384b74ad20438e0b57d8a3f6c092d0fa8453abe710994d9c5fa19c",
}
PARTIAL_CASE_DEFINITION = {
    "cpu_patch": {"x": 0, "y": 0, "width": 4, "height": 4},
    "source_first_draw": {"x": 2, "y": 2, "width": 6, "height": 6,
                           "observed_word": "0xA50000FF"},
    "destination_draw": {"x": 2, "y": 2, "width": 6, "height": 6},
    "expected_destination_regions": {
        "cpu_patch_pixels": 9, "retained_first_draw_pixels": 21,
        "source_background_pixels": 6, "untouched_destination_pixels": 28,
    },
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


def under(path: Path, root: Path) -> bool:
    try:
        path.resolve().relative_to(root.resolve())
        return True
    except ValueError:
        return False


def run_logged(command: list[str], *, cwd: Path, env: dict[str, str], output: Path,
               label: str, timeout: int = 240) -> dict[str, Any]:
    result = subprocess.run(command, cwd=str(cwd), env=env, capture_output=True,
                            timeout=timeout, check=False,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    stdout = output / f"{label}.stdout.log"
    stderr = output / f"{label}.stderr.log"
    stdout.write_bytes(result.stdout)
    stderr.write_bytes(result.stderr)
    if result.returncode:
        tail = result.stderr.decode("mbcs", errors="replace")[-2200:]
        raise RuntimeError(f"{label} exited {result.returncode}; see {stderr}: {tail}")
    return {"command": command, "exit_code": result.returncode,
            "stdout": str(stdout.resolve()), "stdout_sha256": digest(stdout),
            "stderr": str(stderr.resolve()), "stderr_sha256": digest(stderr)}


def make_environment(output: Path) -> dict[str, str]:
    names = ("tmp", "appdata", "localappdata", "home", "cache", "config", "data", "prefs")
    for name in names:
        (output / name).mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env.update({
        "TEMP": str(output / "tmp"), "TMP": str(output / "tmp"),
        "TMPDIR": str(output / "tmp"), "APPDATA": str(output / "appdata"),
        "LOCALAPPDATA": str(output / "localappdata"), "USERPROFILE": str(output / "home"),
        "HOME": str(output / "home"), "XDG_CACHE_HOME": str(output / "cache"),
        "XDG_CONFIG_HOME": str(output / "config"), "XDG_DATA_HOME": str(output / "data"),
        "PYTHONPYCACHEPREFIX": str(output / "cache" / "pycache"),
        "PYTHONDONTWRITEBYTECODE": "1", "RT_GE_THREADS": "1",
    })
    for name in ("CL", "_CL_", "LINK", "_LINK_"):
        env.pop(name, None)
    redirected = ("TEMP", "TMP", "TMPDIR", "APPDATA", "LOCALAPPDATA", "USERPROFILE",
                  "HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME",
                  "PYTHONPYCACHEPREFIX")
    if any(Path(env[name]).drive.upper() == "C:" for name in redirected):
        raise ValueError("Build, temp, profile, and cache paths must stay off C:")
    return env


def import_build_tools():
    helper_dir = Path(__file__).resolve().parent
    if str(helper_dir) not in sys.path:
        sys.path.insert(0, str(helper_dir))
    import sysmem_contract as helper
    return helper


def require_pinned_sources(source: Path, git: str) -> dict[str, str]:
    paths = (
        "runtime/rt_main.c", "runtime/rt_core.c", "runtime/rt_ge.c",
        "runtime/rt_gesoft.c", "runtime/rt_gpu.c", "runtime/rt_gpu.h",
        "runtime/rt_ge.h", "runtime/rt_ge_internal.h", "runtime/rt_internal.h",
        "runtime/rt_kernel.h", "runtime/psp_rt.h", "runtime/rt_frames.h",
        "runtime/gpu_shaders.h", "runtime/shaders/ge.hlsl",
    )
    result: dict[str, str] = {}
    for relative in paths:
        expected = subprocess.run([git, "-C", str(source), "show", f"{PIN}:{relative}"],
                                  capture_output=True, check=True).stdout
        actual_path = source / relative
        if not actual_path.is_file() or actual_path.read_bytes() != expected:
            raise ValueError(f"Pinned renderer/runtime input changed: {relative}")
        result[relative] = hash_bytes(expected)
    return result


def derive_main(source: Path, output: Path) -> Path:
    original = source.read_text(encoding="utf-8")
    anchor = "int main(int argc, char **argv) {\n"
    replacement = (
        "int rt_ge_contract_run(const char *, const char *, const char *, const char *);\n"
        "int rt_gpu_contract_run_rtt(const char *, const char *, const char *);\n\n"
        "int main(int argc, char **argv) {\n"
        "    if (argc == 6 && !strcmp(argv[1], \"--gpu-ge-contract\")) {\n"
        "        rt_mem_init();\n"
        "        return rt_ge_contract_run(argv[2], argv[3], argv[4], argv[5]);\n"
        "    }\n"
        "    if (argc == 5 && !strcmp(argv[1], \"--gpu-rtt-contract\")) {\n"
        "        rt_mem_init();\n"
        "        return rt_gpu_contract_run_rtt(argv[2], argv[3], argv[4]);\n"
        "    }\n"
    )
    if original.count(anchor) != 1:
        raise ValueError("Pinned rt_main.c main anchor is absent or ambiguous")
    derived = output / "rt_main_gpu_contract.c"
    derived.write_text(original.replace(anchor, replacement, 1), encoding="utf-8", newline="\n")
    return derived


def derive_core(source: Path, output: Path) -> Path:
    original = source.read_text(encoding="utf-8")
    anchor = "RtFunc rt_lookup(uint32_t addr) {\n    size_t lo = 0, hi = rt_funcs_count;\n    addr &= RT_ADDR_MASK;\n"
    replacement = (
        "extern RtFunc rt_ge_contract_lookup(uint32_t address);\n"
        "extern RtFunc rt_gpu_contract_lookup(uint32_t address);\n\n"
        "RtFunc rt_lookup(uint32_t addr) {\n    size_t lo = 0, hi = rt_funcs_count;\n"
        "    addr &= RT_ADDR_MASK;\n"
        "    RtFunc native_ge_entry = rt_ge_contract_lookup(addr);\n"
        "    if (native_ge_entry) return native_ge_entry;\n"
        "    RtFunc native_gpu_entry = rt_gpu_contract_lookup(addr);\n"
        "    if (native_gpu_entry) return native_gpu_entry;\n"
    )
    if original.count(anchor) != 1:
        raise ValueError("Pinned rt_core.c native lookup anchor is absent or ambiguous")
    derived = output / "rt_core_gpu_contract.c"
    derived.write_text(original.replace(anchor, replacement, 1), encoding="utf-8", newline="\n")
    return derived


def derive_ge_contract(source: Path, output: Path) -> Path:
    original = source.read_text(encoding="utf-8")
    changes = (
        ('#include "rt_ge.h"\n', '#include "rt_ge.h"\n#include "rt_gpu.h"\n'),
        ('    rt_ge_set_renderer(1, 0);', '    rt_ge_set_renderer(0, 1);'),
        ('    rt_hle_init(RT_HLE_BOOT, RT_IMAGE_BASE + RT_IMAGE_SIZE, 0u);\n',
         '    rt_hle_init(RT_HLE_BOOT, RT_IMAGE_BASE + RT_IMAGE_SIZE, 0u);\n'
         '    if (!rt_gpu_contract_begin()) return 9;\n'),
        ('    FILE *raw = fopen(path, "wb");\n',
         '    if (!is_transfer_case(g_case))\n'
         '        rt_gpu_sync_span(FRAMEBUFFER_ADDRESS, (REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH * 4u);\n'
         '    FILE *raw = fopen(path, "wb");\n'),
        ('    fprintf(out, "\\\"backend\\\":\\\"rt_ge+rt_gesoft\\\",\\\"dispatch\\\":\\\"rt_hle\\\",\\\"software_only\\\":true,");\n',
         '    fprintf(out, "\\\"backend\\\":\\\"rt_ge+rt_gesoft+rt_gpu\\\",\\\"dispatch\\\":\\\"rt_hle\\\",\\\"software_only\\\":false,");\n'
         '    fprintf(out, "\\\"gpu_guard_errors\\\":%u,\\\"gpu_draws\\\":%u,\\\"gpu_target_texture_draws\\\":%u,",\n'
         '            rt_gpu_contract_errors(),\n'
         '            rt_gpu_contract_draws(), rt_gpu_contract_target_texture_draws());\n'),
        ('    fprintf(out, "\\\"gpu_initialized\\\":false,\\\"firmware_booted\\\":false,\\\"hle_nid\\\":\\\"0x%08X\\\",", HLE_NID_GE_LIST_ENQUEUE);\n',
         '    fprintf(out, "\\\"gpu_initialized\\\":%s,\\\"firmware_booted\\\":false,\\\"hle_nid\\\":\\\"0x%08X\\\",",\n'
         '            rt_gpu_active() ? "true" : "false", HLE_NID_GE_LIST_ENQUEUE);\n'),
        ('    int texture_ok = !is_textured_sprite_case(g_case) ||\n',
         '    int texture_ok = rt_gpu_contract_ok() && (!is_textured_sprite_case(g_case) ||\n'),
        ('                      g_texture_padding_guards_preserved && g_texture_boundary_guards_preserved);\n',
         '                      g_texture_padding_guards_preserved && g_texture_boundary_guards_preserved));\n'),
        ('             ge_stats.flush_why[FLUSH_LIST_END] == (is_transfer_case(g_case) ? 0u : 1u)) ? "true" : "false");\n',
         '             ge_stats.flush_why[FLUSH_LIST_END] == 0u &&\n'
         '             rt_gpu_contract_ok()) ? "true" : "false");\n'),
        ('    return g_thread_entered == 1 && g_hle_returned == 1 && g_thread_status == TS_DORMANT &&\n',
         '    int passed = g_thread_entered == 1 && g_hle_returned == 1 && g_thread_status == TS_DORMANT &&\n'),
        ('           ge_stats.flush_why[FLUSH_LIST_END] == (is_transfer_case(g_case) ? 0u : 1u) ? 0 : 2;\n',
         '           ge_stats.flush_why[FLUSH_LIST_END] == 0u &&\n'
         '           rt_gpu_contract_ok();\n'
         '    rt_gpu_contract_end();\n'
         '    return passed ? 0 : 2;\n'),
    )
    derived = original
    for anchor, replacement in changes:
        if derived.count(anchor) != 1:
            raise ValueError(f"Frozen GE contract source anchor absent or ambiguous: {anchor[:54]!r}")
        derived = derived.replace(anchor, replacement, 1)
    # The base adapter is reused without changing its packet bytes or HLE flow.
    path = output / "ge_contract_gpu.c"
    path.write_text(derived, encoding="utf-8", newline="\n")
    return path


def derive_gesoft(source: Path, output: Path) -> Path:
    original = source.read_text(encoding="utf-8")
    include_anchor = '#include "rt_ge_internal.h"\n'
    draw_anchor = "    if (g_gpu) { gpu_setup(&gd); g_ngv = 0; g_pm = 1; }"
    include_replacement = (
        include_anchor +
        "\nextern int rt_gpu_contract_validate_state(int, int, int, int, int, int, int, int, int, int, int);\n"
    )
    draw_replacement = (
        "    if (g_gpu) {\n"
        "        if (!rt_gpu_contract_validate_state(R.logic, R.blend, R.fog, R.stest, R.ctest, R.tex,\n"
        "                R.tfmt, R.swz, R.proj, R.dbl, R.mipf)) { g_ngv = 0; g_pm = 1; }\n"
        "        else { gpu_setup(&gd); g_ngv = 0; g_pm = 1; }\n"
        "    }"
    )
    if original.count(include_anchor) != 1 or original.count(draw_anchor) != 1:
        raise ValueError("Pinned rt_gesoft.c GPU packet guard anchors changed or are ambiguous")
    derived = original.replace(include_anchor, include_replacement, 1).replace(draw_anchor, draw_replacement, 1)
    path = output / "rt_gesoft_gpu_contract.c"
    path.write_text(derived, encoding="utf-8", newline="\n")
    return path


def derive_gpu(source: Path, output: Path) -> Path:
    original = source.read_text(encoding="utf-8")
    include_anchor = '#include "rt_gpu.h"\n'
    draw_anchor = "void rt_gpu_draw(const GpuDraw *d, const GpuVertex *v, uint32_t n) {\n    if (!g_dev || !n) return;\n"
    texture_anchor = "    /* blending */\n"
    if (original.count(include_anchor) != 1 or original.count(draw_anchor) != 1 or
            original.count(texture_anchor) != 1):
        raise ValueError("Pinned rt_gpu.c fail-closed texture anchors changed or are ambiguous")
    derived = original.replace(
        include_anchor,
        include_anchor +
        "\nextern void rt_gpu_contract_note_failure(unsigned);\n"
        "extern void rt_gpu_contract_note_draw(int, int);\n",
        1,
    )
    derived = derived.replace(
        draw_anchor,
        "void rt_gpu_draw(const GpuDraw *d, const GpuVertex *v, uint32_t n) {\n"
        "    if (!g_dev) { rt_gpu_contract_note_failure(2u); return; }\n"
        "    if (!n) return;\n",
        1,
    )
    derived = derived.replace(
        texture_anchor,
        "    /* Contract-only guard: never turn a missing texture into an untextured draw. */\n"
        "    if (d->textured && !tex) { rt_gpu_contract_note_failure(3u); return; }\n"
        "    rt_gpu_contract_note_draw(d->textured, d->tex_target);\n"
        + texture_anchor,
        1,
    )
    path = output / "rt_gpu_gpu_contract.c"
    path.write_text(derived, encoding="utf-8", newline="\n")
    return path


def compile_object(helper: Any, compile_tlog: Path, original: Path, derived: Path,
                   output: Path, stem: str, cl: Path, env: dict[str, str], build: Path) -> dict[str, Any]:
    command, flags = helper.compile_command_from_tlog(compile_tlog, original, derived, output, stem=stem)
    command[0] = str(cl)
    log = run_logged(command, cwd=build, env=env, output=output, label=f"compile-{stem}")
    obj = output / (derived.stem + ".obj")
    if not obj.is_file():
        raise FileNotFoundError(f"MSVC did not produce {obj}")
    return {"source": str(derived.resolve()), "source_sha256": digest(derived),
            "object": str(obj.resolve()), "object_sha256": digest(obj),
            "compiler_flags": flags, "run": log}


def validate_baseline_link_inputs(original_inputs: list[Path],
                                  expected_baseline: dict[str, str]) -> None:
    current_by_key = {os.path.normcase(str(path.resolve())): path for path in original_inputs}
    if len(current_by_key) != len(original_inputs):
        raise ValueError("Frozen Release link closure contains duplicate direct inputs")
    expected_by_key: dict[str, tuple[str, str]] = {}
    for path, digest_value in expected_baseline.items():
        key = os.path.normcase(str(Path(path).resolve()))
        if key in expected_by_key:
            raise ValueError("Profile receipt contains duplicate normalized direct-input paths")
        expected_by_key[key] = (path, digest_value)
    if set(current_by_key) != set(expected_by_key):
        missing_expected = sorted(str(current_by_key[key]) for key in set(current_by_key) - set(expected_by_key))
        stale_expected = sorted(path for key, (path, _digest) in expected_by_key.items()
                                if key not in current_by_key)
        raise ValueError(f"Direct link closure differs from profile receipt; missing expected entries: "
                         f"{missing_expected[:3]}; stale expected entries: {stale_expected[:3]}")
    for key, path in current_by_key.items():
        expected = expected_by_key[key][1]
        if not isinstance(expected, str) or digest(path) != expected:
            raise ValueError(f"Pinned baseline link input changed since profile selection: {path.name}")


def validate_partial_rtt_reference(path: Path, adapter: Path) -> dict[str, Any]:
    if path.drive.upper() != "G:":
        raise ValueError("Partial-preserve software reference receipt must remain on G:")
    reference = json.loads(path.read_bytes())
    if (reference.get("schema") != PARTIAL_REFERENCE_SCHEMA or
            reference.get("case") != RTT_PARTIAL_CASE or reference.get("status") != "passed" or
            reference.get("reference_revision") != REFERENCE_REVISION or
            reference.get("reference_source_archive_sha256") != REFERENCE_ARCHIVE_SHA256 or
            reference.get("reference_runtime_jar_sha256") != REFERENCE_RUNTIME_SHA256 or
            reference.get("derived_from") != PARTIAL_REFERENCE_DERIVATION or
            reference.get("partial_case_definition") != PARTIAL_CASE_DEFINITION):
        raise ValueError("Partial-preserve reference identity or measured case definition does not match")
    if reference.get("source_files", {}).get("adapter_sha256") != digest(
            Path(__file__).resolve().parents[1] / "pspref/ge/GeRttPartialPreserveFixture.java"):
        raise ValueError("Partial-preserve Java reference fixture hash does not match the selected case")
    reference_runner = Path(__file__).resolve().parents[1] / "pspref/ge/run_partial_reference.py"
    legacy_runner = Path(__file__).resolve().parents[1] / "pspref/ge/run_rtt_reference.py"
    if (reference.get("source_files", {}).get("runner_sha256") != digest(reference_runner) or
            reference.get("source_files", {}).get("legacy_runner_sha256") != digest(legacy_runner)):
        raise ValueError("Partial-preserve reference runner or imported helper hash changed")
    if reference.get("fixture_input_source", {}).get("sha256") != digest(adapter):
        raise ValueError("Partial-preserve reference was produced from a different native adapter source")
    pattern = reference.get("independent_full_span_pattern_validation", {})
    destination_pattern = pattern.get("destination_pattern", {})
    if (pattern.get("exact") is not True or pattern.get("destination_full_span_exact") is not True or
            pattern.get("source_before_first_draw_pixels") != 36 or
            pattern.get("source_after_cpu_patch_pixels") != 16 or
            pattern.get("source_after_cpu_retained_draw_pixels") != 32 or
            destination_pattern.get("exact") is not True or
            destination_pattern.get("region_counts") != {
                "cpu_patch": PARTIAL_CASE_DEFINITION["expected_destination_regions"]["cpu_patch_pixels"],
                "retained_first_draw": PARTIAL_CASE_DEFINITION["expected_destination_regions"][
                    "retained_first_draw_pixels"],
                "source_background": PARTIAL_CASE_DEFINITION["expected_destination_regions"][
                    "source_background_pixels"],
                "untouched_destination": PARTIAL_CASE_DEFINITION["expected_destination_regions"][
                    "untouched_destination_pixels"],
            }):
        raise ValueError("Partial-preserve reference lacks the complete exact-span pixel pattern")
    mutation = reference.get("negative_mutation", {})
    if (mutation.get("rejected") is not True or mutation.get("pixel_xy") != [5, 3] or
            mutation.get("offset") != 6164 or mutation.get("original_word") != "0x5A0000FF" or
            mutation.get("mutant_word") != "0x5A0000FE"):
        raise ValueError("Partial-preserve reference lacks the required corrupted-pixel rejection")
    output_root = Path(reference.get("output_root", "")).resolve(strict=True)
    if output_root.drive.upper() != "G:":
        raise ValueError("Partial-preserve reference data must remain on G:")
    required_names = {
        "source-initial-before-first-list.bin", "destination-initial-before-first-list.bin",
        "source-after-first-list-before-cpu.bin", "source-texture-after-cpu-and-second-list.bin",
        "destination-after-second-list.bin",
    }
    raw_spans = reference.get("raw_spans", [])
    if {item.get("name") for item in raw_spans} != required_names or len(raw_spans) != len(required_names):
        raise ValueError("Partial-preserve reference must bind all five complete raw spans")
    for item in raw_spans:
        raw_path = Path(item.get("path", "")).resolve(strict=True)
        expected_raw_path = (output_root / str(item.get("name", ""))).resolve(strict=True)
        if (raw_path.drive.upper() != "G:" or raw_path != expected_raw_path or
                item.get("size_bytes") != 512 * 512 * 4 or
                raw_path.stat().st_size != 512 * 512 * 4 or digest(raw_path) != item.get("sha256")):
            raise ValueError(f"Partial-preserve raw span changed or escaped its output root: {item.get('name')}")
    mutant_path = Path(mutation.get("mutant_path", "")).resolve(strict=True)
    expected_mutant_path = output_root / "destination-after-second-list-mutant.bin"
    if (mutant_path.drive.upper() != "G:" or mutant_path != expected_mutant_path.resolve(strict=True) or
            mutant_path.stat().st_size != 512 * 512 * 4 or digest(mutant_path) != mutation.get("mutant_sha256")):
        raise ValueError("Partial-preserve negative-test artifact changed or escaped its output root")
    ge_tools_dir = str(Path(__file__).resolve().parents[1] / "pspref/ge")
    if ge_tools_dir not in sys.path:
        sys.path.insert(0, ge_tools_dir)
    import run_partial_reference as partial_reference_tools
    measured_pattern = partial_reference_tools.validate_partial_spans(output_root)
    if measured_pattern.get("exact") is not True:
        raise ValueError("Recomputed partial-preserve full-span pattern does not match expected pixels")
    destination = (output_root / "destination-after-second-list.bin").read_bytes()
    mutant = mutant_path.read_bytes()
    differences = [index for index, (left, right) in enumerate(zip(destination, mutant)) if left != right]
    if (len(differences) != 1 or differences[0] != 6164 or
            destination[6164] ^ mutant[6164] != 0x01 or
            partial_reference_tools.destination_pattern(mutant).get("exact") is not False):
        raise ValueError("Recomputed partial-preserve one-byte corruption was not rejected")
    if digest(adapter) != PARTIAL_ADAPTER_SHA256:
        raise ValueError("Selected partial-preserve native adapter source hash changed")
    return reference


def build_link(helper: Any, link_tlog: Path, build: Path, output: Path,
               linker: Path, env: dict[str, str], profile_path: Path,
               source_info: dict[str, Any], replacements: dict[str, Path],
               extra_objects: list[tuple[Path, str]]) -> dict[str, Any]:
    lines = helper.read_tlog(link_tlog)
    if len(lines) < 4:
        raise ValueError("Pinned Release link log is incomplete")
    stem = "gow-gpu-contract"
    flags = lines[1]
    for option, extension in (("OUT", "exe"), ("PDB", "pdb"), ("IMPLIB", "lib")):
        replacement = f'/{option}:"{output / (stem + "." + extension)}"'
        flags, count = re.subn(rf'(?i)/{option}:"[^"]+"',
                               lambda _match, value=replacement: value, flags, count=1)
        if count != 1:
            raise ValueError(f"Pinned link flags lack one /{option} output")
    object_lines = list(lines[2:])
    for name, replacement in replacements.items():
        suffix = f"gow_rt.dir\\release\\{name}".lower()
        matches = [i for i, value in enumerate(object_lines)
                   if value.replace("/", "\\").lower().endswith(suffix)]
        if len(matches) != 1:
            raise ValueError(f"Expected exactly one baseline {name} link input, found {len(matches)}")
        object_lines[matches[0]] = f'"{replacement.resolve()}"'
    for obj, _role in extra_objects:
        object_lines.append(f'"{obj.resolve()}"')

    response = output / "gpu-contract-link.rsp"
    response.write_text("\n".join([flags, *object_lines]) + "\n", encoding="utf-8", newline="\n")
    direct = helper.direct_link_inputs(link_tlog, build)
    replacements_by_name = {name.lower(): path.resolve() for name, path in replacements.items()}
    linked: list[dict[str, str]] = []
    profile_object_names = {Path(name).stem.lower() + ".obj"
                            for name in json.loads(profile_path.read_bytes()).get("objects", {})}
    for path in direct:
        actual = replacements_by_name.get(path.name.lower(), path.resolve())
        role = "pinned-release-object" if actual == path.resolve() else "private-derived-object"
        if path.name.lower() in profile_object_names:
            role = "selected-profile-pending"
        linked.append({"path": str(actual), "sha256": digest(actual), "role": role})
    for obj, role in extra_objects:
        linked.append({"path": str(obj.resolve()), "sha256": digest(obj), "role": role})

    selected_profile = helper.select_profile(response, linked, profile_path, source_info)
    if not selected_profile:
        raise ValueError("Corrected UCUS98653 profile was not bound to the GPU test link response")
    response_lines = response.read_text(encoding="utf-8").splitlines()
    response_paths: list[Path] = []
    for value in response_lines[1:]:
        path = Path(value.strip().strip('"'))
        if path.suffix.lower() in {".obj", ".res"}:
            if not path.is_absolute():
                path = build / path
            response_paths.append(path.resolve())
    for match in re.finditer(r'(?i)"([^"\r\n]+\.(?:obj|res))"', response_lines[0]):
        path = Path(match.group(1))
        if not path.is_absolute():
            path = build / path
        response_paths.append(path.resolve())
    for match in re.finditer(r'(?i)(?:^|\s)([^"\s]+\.(?:obj|res))(?=\s|$)', response_lines[0]):
        path = Path(match.group(1))
        if not path.is_absolute():
            path = build / path
        response_paths.append(path.resolve())
    expected_paths = [Path(item["path"]).resolve() for item in linked]
    if len(response_paths) != len({os.path.normcase(str(path)) for path in response_paths}):
        raise ValueError("GPU link response contains duplicate object/resource paths")
    if {os.path.normcase(str(path)) for path in response_paths} != {
            os.path.normcase(str(path)) for path in expected_paths}:
        raise ValueError("Hashed link closure differs from the emitted GPU link response")

    link_run = run_logged([str(linker), "/MACHINE:X64", "@" + str(response)],
                          cwd=build, env=env, output=output, label="link-gpu-contract")
    exe = output / f"{stem}.exe"
    if not exe.is_file():
        raise FileNotFoundError(f"MSVC did not produce {exe}")
    return {"response": str(response.resolve()), "response_sha256": digest(response),
            "executable": str(exe.resolve()), "executable_sha256": digest(exe),
            "selected_profile": selected_profile, "linked_inputs": linked,
            "run": link_run}


def build(args: argparse.Namespace, output: Path) -> dict[str, Any]:
    helper = import_build_tools()
    source = args.source.resolve(strict=True)
    build_dir = args.build.resolve(strict=True)
    task_root = args.task_root.resolve(strict=True)
    profile_path = args.profile_receipt.resolve(strict=True)
    adaptation_path = args.adaptation_receipt.resolve(strict=True)
    reference_path = args.reference_receipt.resolve(strict=True)
    partial_reference_path = (args.partial_rtt_reference_receipt.resolve(strict=True)
                              if args.partial_rtt_reference_receipt is not None else None)
    if not under(build_dir, source / "build"):
        raise ValueError("Build inputs must remain inside the pinned donor build tree")
    git = shutil.which("git")
    if not git:
        raise FileNotFoundError("git.exe is required to verify pinned donor sources")
    source_info = helper.require_prepared_donor(source, git, adaptation_path)
    source_hashes = require_pinned_sources(source, git)
    profile = json.loads(profile_path.read_bytes())
    if (profile.get("schema") != "psprecomp.gow.profile-build.v1" or profile.get("pin") != PIN or
            profile.get("prepared_identity") != source_info or profile.get("game_id") != "UCUS98653" or
            profile.get("owned_elf_sha256") != PINNED_ELF_SHA256 or
            profile.get("owned_image_sha256") != PINNED_IMAGE_SHA256 or
            profile.get("changed_generated_files") != ["code_059.c", "module_info.c"]):
        raise ValueError("Selected profile receipt does not describe the corrected UCUS98653 image")
    image = source / "build/gen/UCUS98653_full/image.bin"
    if digest(image) != PINNED_IMAGE_SHA256:
        raise ValueError("Corrected UCUS98653 image hash changed")
    profile_objects: dict[str, dict[str, str]] = {}
    for name, expected in profile.get("objects", {}).items():
        path = profile_path.parent / (Path(name).stem + ".obj")
        if not under(path, task_root) or not path.is_file() or digest(path) != expected:
            raise ValueError(f"Selected profile object changed or escaped private G: output: {name}")
        profile_objects[name] = {"path": str(path.resolve()), "sha256": expected}
    reference = json.loads(reference_path.read_bytes())
    if (reference.get("schema") != "recorded-ge-reference-receipt-v1" or
            reference.get("status") != "passed" or reference.get("reference_revision") != REFERENCE_REVISION or
            reference.get("reference_archive_sha256") != REFERENCE_ARCHIVE_SHA256 or
            reference.get("reference_runtime_jar_sha256") != REFERENCE_RUNTIME_SHA256 or
            {item.get("case") for item in reference.get("cases", [])} != set(CORPUS)):
        raise ValueError("Recorded external software GE reference is not the exact five-case corpus")

    if args.rtt_case == RTT_PARTIAL_CASE:
        if partial_reference_path is None:
            raise ValueError("The partial-preserve RTT case requires --partial-rtt-reference-receipt")
        selected_ge_driver = Path(__file__).with_name("gpu_contract_partial.c").resolve(strict=True)
        partial_reference = validate_partial_rtt_reference(partial_reference_path, selected_ge_driver)
    else:
        if partial_reference_path is not None:
            raise ValueError("--partial-rtt-reference-receipt is only valid with the partial-preserve RTT case")
        selected_ge_driver = Path(__file__).with_name("gpu_contract.c").resolve(strict=True)
        partial_reference = None

    link_tlog = build_dir / "gow_rt.dir/Release/gow_rt.tlog/link.command.1.tlog"
    compile_tlog = build_dir / "gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog"
    original_inputs = helper.direct_link_inputs(link_tlog, build_dir)
    expected_baseline = profile.get("baseline_direct_inputs", {})
    validate_baseline_link_inputs(original_inputs, expected_baseline)
    for required in ("rt_ge.obj", "rt_gesoft.obj", "rt_gpu.obj", "rt_hle.obj", "rt_core.obj", "rt_main.obj"):
        if sum(path.name.lower() == required for path in original_inputs) != 1:
            raise ValueError(f"Frozen Release link closure lacks exactly one {required}")

    env = make_environment(output)
    initialized_env, cl, linker = helper.vs_environment(output, env.copy())
    ge_source = Path(__file__).with_name("ge_contract.c").resolve(strict=True)
    gpu_driver = Path(__file__).resolve(strict=True)
    ge_driver = selected_ge_driver
    adapter_source = ge_driver.read_text(encoding="utf-8")
    if f'#define GPU_CONTRACT_DRIVER "{GPU_DRIVER}"' not in adapter_source:
        raise ValueError("GPU contract adapter driver does not match the receipt's explicit Vulkan selection")
    derived = {
        "main": derive_main(source / "runtime/rt_main.c", output),
        "core": derive_core(source / "runtime/rt_core.c", output),
        "ge": derive_ge_contract(ge_source, output),
        "gesoft": derive_gesoft(source / "runtime/rt_gesoft.c", output),
        "gpu": derive_gpu(source / "runtime/rt_gpu.c", output),
    }
    compile_specs = [
        (source / "runtime/rt_main.c", derived["main"], "rt_main_gpu_contract"),
        (source / "runtime/rt_core.c", derived["core"], "rt_core_gpu_contract"),
        (source / "runtime/rt_gesoft.c", derived["gesoft"], "rt_gesoft_gpu_contract"),
        (source / "runtime/rt_gpu.c", derived["gpu"], "rt_gpu_gpu_contract"),
        (source / "runtime/rt_core.c", derived["ge"], "ge_contract_gpu"),
        (source / "runtime/rt_core.c", ge_driver, "gpu_contract"),
    ]
    compiled: dict[str, dict[str, Any]] = {}
    for original, derived_source, stem in compile_specs:
        compiled[stem] = compile_object(helper, compile_tlog, original, derived_source,
                                        output, stem, cl, initialized_env, build_dir)
    replacements = {
        "rt_main.obj": Path(compiled["rt_main_gpu_contract"]["object"]),
        "rt_core.obj": Path(compiled["rt_core_gpu_contract"]["object"]),
        "rt_gesoft.obj": Path(compiled["rt_gesoft_gpu_contract"]["object"]),
        "rt_gpu.obj": Path(compiled["rt_gpu_gpu_contract"]["object"]),
    }
    extra_objects = [
        (Path(compiled["ge_contract_gpu"]["object"]), "native-rt-hle-ge-packet-adapter"),
        (Path(compiled["gpu_contract"]["object"]),
         "native-gpu-rtt-partial-preserve-adapter" if args.rtt_case == RTT_PARTIAL_CASE
         else "native-gpu-rtt-adapter"),
    ]
    linked = build_link(helper, link_tlog, build_dir, output, linker, initialized_env,
                        profile_path, source_info, replacements, extra_objects)
    receipt = {
        "schema": "psprecomp.gow.gpu-contract-build.v1",
        "status": "built-unexecuted",
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "scope": {
            "binary_execution": False, "gpu_device_initialized": False,
            "driver_cache_storage_qualified": False,
            "future_runtime_gpu_driver": GPU_DRIVER,
            "software_renderer_baseline_modified": False,
            "claims": ["MSVC compile/link success", "exact donor HLE/GE packet path linked",
                       "existing five-case software reference fixture identity verified",
                        "GPU path runtime behavior unverified until separately authorized",
                        "RTT output is observations-only and requires independent pixel comparison"],
        },
        "pin": PIN, "source": str(source), "source_identity": source_info,
        "pinned_source_hashes": source_hashes,
        "adaptation_receipt": {"path": str(adaptation_path), "sha256": digest(adaptation_path)},
        "profile_receipt": {"path": str(profile_path), "sha256": digest(profile_path),
                            "selected_objects": profile_objects},
        "reference_receipt": {"path": str(reference_path), "sha256": digest(reference_path),
                              "revision": REFERENCE_REVISION,
                              "archive_sha256": REFERENCE_ARCHIVE_SHA256,
                              "runtime_jar_sha256": REFERENCE_RUNTIME_SHA256,
                              "cases": list(CORPUS)},
        "runtime_image": {"path": str(image.resolve()), "sha256": digest(image)},
        "tracked_adapters": {
            "gpu_contract_c": {"path": str(ge_driver), "sha256": digest(ge_driver)},
            "ge_contract_c_reused_as_private_derived_source": {"path": str(ge_source), "sha256": digest(ge_source)},
            "gpu_contract_py": {"path": str(gpu_driver), "sha256": digest(gpu_driver)},
        },
        "private_derived_sources": {name: {"path": str(path.resolve()), "sha256": digest(path)}
                                    for name, path in derived.items()},
        "compiled_objects": compiled,
        "baseline_link_inputs": [{"path": str(path.resolve()), "sha256": digest(path)}
                                  for path in original_inputs],
        "toolchain": {"compiler": str(cl), "linker": str(linker),
                      "compile_tlog": {"path": str(compile_tlog), "sha256": digest(compile_tlog)},
                      "link_tlog": {"path": str(link_tlog), "sha256": digest(link_tlog)},
                      "environment_paths": {name: env[name] for name in
                                            ("TEMP", "TMP", "TMPDIR", "APPDATA", "LOCALAPPDATA",
                                             "USERPROFILE", "HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME")}},
        "build": linked,
        "future_runtime_entries": {"existing_packet_corpus": "--gpu-ge-contract IMAGE CASE REPORT RAW",
                                   "cpu_write_rtt_readback": "--gpu-rtt-contract IMAGE REPORT RAW",
                                    "rtt_gpu_driver": GPU_DRIVER,
                                    "rtt_semantics": {
                                        "steps": ["GE-list target draw", "CPU write plus rt_ge_cpu_wrote",
                                                  "GE-list target-texture draw", "rt_gpu_sync_span readback"],
                                        "ge_transfer_invoked": False,
                                        "pixel_correctness": "unqualified; compare the raw readback independently",
                                        "raw_readback_bytes": 512 * 512 * 4,
                                    },
                                   "available_existing_cases": list(CORPUS),
                                   "rtt_case": args.rtt_case},
    }
    if partial_reference is not None and partial_reference_path is not None:
        receipt["rtt_selection"] = {
            "case": RTT_PARTIAL_CASE,
            "selected_adapter_source": {"path": str(ge_driver), "sha256": digest(ge_driver)},
            "selected_adapter_object": compiled["gpu_contract"],
            "software_reference_receipt": {
                "path": str(partial_reference_path), "sha256": digest(partial_reference_path),
                "schema": PARTIAL_REFERENCE_SCHEMA, "case": RTT_PARTIAL_CASE,
                "raw_spans": partial_reference["raw_spans"],
                "independent_full_span_pattern_validation": partial_reference[
                    "independent_full_span_pattern_validation"],
                "negative_mutation": partial_reference["negative_mutation"],
            },
            "cpu_patch": PARTIAL_CASE_DEFINITION["cpu_patch"],
            "retained_first_draw_pixels": 32,
            "gpu_execution": False,
        }
    return receipt


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--task-root", type=Path, default=TASK_ROOT_DEFAULT)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--build", type=Path)
    parser.add_argument("--profile-receipt", type=Path)
    parser.add_argument("--adaptation-receipt", type=Path)
    parser.add_argument("--reference-receipt", type=Path, required=True)
    parser.add_argument("--rtt-case", choices=(RTT_CASE, RTT_PARTIAL_CASE), default=RTT_CASE)
    parser.add_argument("--partial-rtt-reference-receipt", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    try:
        task_root = args.task_root.resolve(strict=True)
        args.task_root = task_root
        args.source = (args.source or (task_root / "upstream")).resolve(strict=True)
        args.build = (args.build or (args.source / "build/cmake_full")).resolve(strict=True)
        args.profile_receipt = (args.profile_receipt or (task_root / "profile-correct-01/receipt.json")).resolve(strict=True)
        args.adaptation_receipt = (args.adaptation_receipt or (task_root / "adaptation-01/receipt.json")).resolve(strict=True)
        args.reference_receipt = args.reference_receipt.resolve(strict=True)
        if args.partial_rtt_reference_receipt is not None:
            args.partial_rtt_reference_receipt = args.partial_rtt_reference_receipt.resolve(strict=True)
        output = args.output.resolve()
        output_prefix = OUTPUT_PREFIX if args.rtt_case == RTT_CASE else OUTPUT_PREFIX + "partial-"
        if (output.drive.upper() != "G:" or output.parent != task_root or
                not output.name.startswith(output_prefix)):
            parser.error(f"Output must be a fresh {output_prefix} child of the private G: task root")
        if output.exists():
            parser.error(f"Refusing to overwrite existing build directory {output}")
        output.mkdir(parents=True)
        for name in ("tmp", "appdata", "localappdata", "home", "cache", "config", "data", "prefs"):
            (output / name).mkdir()
        receipt = build(args, output)
        write_json(output / "receipt.json", receipt)
        print(json.dumps({"status": receipt["status"], "output": str(output),
                          "executable": receipt["build"]["executable"],
                          "executable_sha256": receipt["build"]["executable_sha256"],
                          "compiled_objects": len(receipt["compiled_objects"]),
                          "binary_executed": False, "gpu_initialized": False}, indent=2))
        return 0
    except Exception as error:
        output = locals().get("output")
        if isinstance(output, Path) and output.is_dir():
            write_json(output / "receipt.json", {
                "schema": "psprecomp.gow.gpu-contract-build.v1", "status": "failed",
                "error": str(error), "binary_executed": False, "gpu_initialized": False,
            })
        print(f"GPU contract build failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
