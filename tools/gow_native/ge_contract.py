#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare a recorded external GE fixture with the donor's actual software GE path.

The runner builds a tiny native adapter against the existing corrected-profile
objects, then drives the real rt_hle::sceGeListEnQueue handler on an actual
donor kernel thread. The only renderer mutation is a separate negative binary
that flips one byte after the original rt_gesoft write_fb operation.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
from datetime import datetime, timezone
from typing import Any

sys.dont_write_bytecode = True

PIN = "ef886b037bf936921835f563e03008dea87dfa3e"
PINNED_ELF_SHA256 = "7498bed2471b920040108077a0141c7dd3126c0d1c98c3b529e3d274ea89d9a2"
PINNED_IMAGE_SHA256 = "32edfaf9a10cd3e8a03eb2bc7b47db6f9f267afe9b2528653d3855aed0741eeb"
PINNED_RT_GESOFT_SHA256 = "287a93191645a9ac90fdba2ba6bcf8741742298c025cd94272cbb242692606ff"
REFERENCE_REVISION = "cd20cf312b358b4260f26f6754f9c62926c70ba6"
REFERENCE_ARCHIVE_SHA256 = "e9ccee62d314db6e5e869b002f6a0493f200f28fcac955340b4cf19a98462297"
REFERENCE_RUNTIME_SHA256 = "cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d"
SDK_CONTRACT_COMMIT = "6ef2b21dc440ef8d4125f000301faaa2a470975e"
SDK_CONTRACT_FILE = "src/gu/sceGuCopyImage.c"
TASK_ROOT_DEFAULT = Path(r"G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022")
OUTPUT_PREFIX = "ge-contract-native-"
CASES = ("sprite", "clear-sprite", "transfer", "transfer-stride16", "textured-sprite")
PRIMARY_CASES = ("sprite", "clear-sprite", "transfer-stride16", "textured-sprite")
TEXTURE_CASE = "textured-sprite"
TEXTURE_WIDTH = 8
TEXTURE_HEIGHT = 8
TEXTURE_STRIDE_WORDS = 16
TEXTURE_GUARD_WORDS = 4
TEXTURE_STORAGE_WORDS = TEXTURE_GUARD_WORDS + TEXTURE_STRIDE_WORDS * TEXTURE_HEIGHT + TEXTURE_GUARD_WORDS
TRANSFER_LAYOUTS = {
    "transfer": {"fixture_class": "unsupported-differential-only", "stride": 2,
                  "storage_words": 4, "active_words": (0, 1, 2, 3)},
    "transfer-stride16": {"fixture_class": "sdk-contract-valid", "stride": 16,
                          "storage_words": 32, "active_words": (0, 1, 16, 17)},
}
VADDR_OPCODE = 0x01
FRAMEBUFFER_REGION_BYTES = 32 * 32 * 4


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def is_under(path: Path, root: Path) -> bool:
    try:
        path.resolve().relative_to(root.resolve())
        return True
    except ValueError:
        return False


def write_json(path: Path, value: Any) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8", newline="\n")


def import_build_tools():
    helper_dir = Path(__file__).resolve().parent
    if str(helper_dir) not in sys.path:
        sys.path.insert(0, str(helper_dir))
    import sysmem_contract as build_tools
    return build_tools


def run_logged(command: list[str], *, cwd: Path, env: dict[str, str], output: Path,
               label: str, timeout: int = 180, check: bool = True) -> subprocess.CompletedProcess[bytes]:
    result = subprocess.run(command, cwd=str(cwd), env=env, capture_output=True,
                            timeout=timeout, check=False,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    (output / f"{label}.stdout.log").write_bytes(result.stdout)
    (output / f"{label}.stderr.log").write_bytes(result.stderr)
    if check and result.returncode:
        tail = result.stderr.decode("mbcs", errors="replace")[-1800:]
        raise RuntimeError(f"{label} exited {result.returncode}; see {output / (label + '.stderr.log')}: {tail}")
    return result


def make_environment(output: Path) -> dict[str, str]:
    env = os.environ.copy()
    for name in ("tmp", "appdata", "localappdata", "home", "cache", "prefs"):
        (output / name).mkdir(parents=True, exist_ok=True)
    env.update({
        "TEMP": str(output / "tmp"),
        "TMP": str(output / "tmp"),
        "TMPDIR": str(output / "tmp"),
        "APPDATA": str(output / "appdata"),
        "LOCALAPPDATA": str(output / "localappdata"),
        "USERPROFILE": str(output / "home"),
        "HOME": str(output / "home"),
        "XDG_CACHE_HOME": str(output / "cache"),
        "XDG_CONFIG_HOME": str(output / "appdata"),
        "XDG_DATA_HOME": str(output / "localappdata"),
        "PYTHONPYCACHEPREFIX": str(output / "cache" / "pycache"),
        "RT_GE_THREADS": "1",
    })
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    for name in ("CL", "_CL_", "LINK", "_LINK_"):
        env.pop(name, None)
    if any(Path(env[name]).drive.upper() == "C:" for name in
           ("TEMP", "TMP", "TMPDIR", "APPDATA", "LOCALAPPDATA", "HOME")):
        raise ValueError("Native GE build and process-local data must stay off C:")
    return env


def derive_main(source: Path, output: Path) -> Path:
    original = source.read_text(encoding="utf-8")
    anchor = "int main(int argc, char **argv) {\n"
    if original.count(anchor) != 1:
        raise ValueError("Pinned rt_main.c main anchor is absent or ambiguous")
    replacement = (
        "int rt_ge_contract_run(const char *image_path, const char *case_name, "
        "const char *report_path, const char *raw_path);\n\n"
        "int main(int argc, char **argv) {\n"
        "    if (argc == 6 && !strcmp(argv[1], \"--ge-contract\")) {\n"
        "        rt_mem_init();\n"
        "        return rt_ge_contract_run(argv[2], argv[3], argv[4], argv[5]);\n"
        "    }\n"
    )
    derived = output / "rt_main_ge_contract.c"
    derived.write_text(original.replace(anchor, replacement, 1), encoding="utf-8", newline="\n")
    return derived


def derive_core(source: Path, output: Path) -> Path:
    original = source.read_text(encoding="utf-8")
    anchor = "RtFunc rt_lookup(uint32_t addr) {\n    size_t lo = 0, hi = rt_funcs_count;\n    addr &= RT_ADDR_MASK;\n"
    replacement = (
        "extern RtFunc rt_ge_contract_lookup(uint32_t address);\n\n"
        "RtFunc rt_lookup(uint32_t addr) {\n    size_t lo = 0, hi = rt_funcs_count;\n"
        "    addr &= RT_ADDR_MASK;\n"
        "    RtFunc native_ge_entry = rt_ge_contract_lookup(addr);\n"
        "    if (native_ge_entry) return native_ge_entry;\n"
    )
    if original.count(anchor) != 1:
        raise ValueError("Pinned rt_core.c lookup anchor is absent or ambiguous")
    derived = output / "rt_core_ge_contract.c"
    derived.write_text(original.replace(anchor, replacement, 1), encoding="utf-8", newline="\n")
    return derived


def derive_bad_write(source: Path, output: Path) -> Path:
    original = source.read_text(encoding="utf-8")
    include_anchor = '#include "rt_ge_internal.h"\n'
    write_anchor = "    write_fb(rs, fp, nc, raw_old, R.wmask);\n    cx->written++;"
    if original.count(include_anchor) != 1 or original.count(write_anchor) != 1:
        raise ValueError("Pinned rt_gesoft.c bad-write anchors are absent or ambiguous")
    injected = original.replace(
        include_anchor,
        include_anchor + "\n/* Negative contract binary: mutate one actual renderer write. */\n"
        "static int g_ge_contract_bad_write_pending = 1;\n",
        1,
    )
    injected = injected.replace(
        write_anchor,
        "    write_fb(rs, fp, nc, raw_old, R.wmask);\n"
        "    if (g_ge_contract_bad_write_pending) { fp[0] ^= 1u; g_ge_contract_bad_write_pending = 0; }\n"
        "    cx->written++;",
        1,
    )
    derived = output / "rt_gesoft_ge_contract_bad_write.c"
    derived.write_text(injected, encoding="utf-8", newline="\n")
    return derived


def verify_source(source: Path, git: str, build_tools: Any) -> dict[str, str]:
    expected = {
        "runtime/rt_main.c": "f0b658e6d5db4e9b2187127a05255991dfa72db4a8a8ada4a90aae43ceae502e",
        "runtime/rt_core.c": None,
        "runtime/rt_ge.c": None,
        "runtime/rt_gesoft.c": None,
    }
    actual: dict[str, str] = {}
    for relative, fixed in expected.items():
        data = subprocess.run([git, "-C", str(source), "show", f"{PIN}:{relative}"],
                              capture_output=True, check=True).stdout
        source_hash = hashlib.sha256(data).hexdigest()
        file_hash = digest(source / relative)
        if file_hash != source_hash or (fixed is not None and fixed != source_hash):
            raise ValueError(f"Pinned donor source identity changed: {relative}")
        actual[relative] = source_hash
    return actual


def compile_object(build_tools: Any, compile_tlog: Path, original: Path,
                   derived: Path, output: Path, stem: str, cl: Path,
                   env: dict[str, str], build: Path) -> dict[str, Any]:
    command, compiler_flags = build_tools.compile_command_from_tlog(
        compile_tlog, original, derived, output, stem=stem)
    command[0] = str(cl)
    run_logged(command, cwd=build, env=env, output=output,
               label=f"compile-{stem}")
    obj = output / f"{Path(derived).stem}.obj"
    if not obj.is_file():
        raise FileNotFoundError(f"MSVC did not produce {obj}")
    return {"source": str(derived.resolve()), "source_sha256": digest(derived),
            "object": str(obj.resolve()), "object_sha256": digest(obj),
            "compiler_flags": compiler_flags, "command": command}


def profile_link_response(build_tools: Any, source_info: dict[str, Any], profile_path: Path,
                          build: Path, output: Path, stem: str, link_tlog: Path,
                          linker: Path, replacements: dict[str, Path], driver_obj: Path,
                          env: dict[str, str]) -> dict[str, Any]:
    lines = build_tools.read_tlog(link_tlog)
    if len(lines) < 4:
        raise ValueError("Frozen Release link log is incomplete")
    flags = lines[1]
    for option, extension in (("OUT", "exe"), ("PDB", "pdb"), ("IMPLIB", "lib")):
        flags, count = re.subn(
            rf'(?i)/{option}:"[^"]+"',
            lambda _, option=option, extension=extension:
                f'/{option}:"{output / (stem + "." + extension)}"',
            flags, count=1,
        )
        if count != 1:
            raise ValueError(f"Frozen link flags do not contain one /{option}")

    objects = list(lines[2:])
    for object_name, replacement in replacements.items():
        suffix = f"gow_rt.dir\\release\\{object_name}".lower()
        matches = [i for i, path in enumerate(objects)
                   if path.replace("/", "\\").lower().endswith(suffix)]
        if len(matches) != 1:
            raise ValueError(f"Expected one {object_name} link input; found {len(matches)}")
        objects[matches[0]] = str(replacement.resolve())
    objects.append(str(driver_obj.resolve()))
    response = output / f"link-{stem}.rsp"
    response.write_text("\n".join([flags, *objects]) + "\n", encoding="utf-8", newline="\n")

    direct = build_tools.direct_link_inputs(link_tlog, build)
    linked: list[dict[str, str]] = []
    replacement_names = {name.lower(): path.resolve() for name, path in replacements.items()}
    profile = json.loads(profile_path.read_bytes())
    profile_object_names = {Path(name).stem.lower() + ".obj" for name in profile.get("objects", {})}
    for path in direct:
        actual = replacement_names.get(path.name.lower(), path.resolve())
        role = "private-derived-" + path.stem if actual != path.resolve() else "pinned-release-object"
        if path.name.lower() in profile_object_names:
            role = "profile-object-pending-selection"
        linked.append({"path": str(actual), "sha256": digest(actual), "role": role})
    linked.append({"path": str(driver_obj.resolve()), "sha256": digest(driver_obj),
                   "role": "native-ge-contract-adapter"})

    selected_profile = build_tools.select_profile(response, linked, profile_path, source_info)
    if not selected_profile:
        raise ValueError("Corrected game profile was not bound to the native link response")

    response_lines = response.read_text(encoding="utf-8").splitlines()
    response_paths: list[Path] = []
    response_candidates = list(response_lines[1:])
    for match in re.finditer(r'(?i)"([^"\r\n]+\.(?:obj|res))"|([^\s]+\.res)', response_lines[0]):
        response_candidates.append(match.group(1) or match.group(2))
    for candidate in response_candidates:
        value = candidate.strip().strip('"')
        if Path(value).suffix.lower() not in {".obj", ".res"}:
            continue
        path = Path(value)
        if not path.is_absolute():
            path = build / path
        response_paths.append(path.resolve())
    linked_paths = [Path(item["path"]).resolve() for item in linked]
    if len(response_paths) != len(set(os.path.normcase(str(path)) for path in response_paths)):
        raise ValueError("Native link response includes duplicate object/resource paths")
    if {os.path.normcase(str(path)) for path in response_paths} != {
        os.path.normcase(str(path)) for path in linked_paths
    }:
        raise ValueError("Hashed link closure differs from the emitted response file")

    command = [str(linker), "/MACHINE:X64", "@" + str(response)]
    run_logged(command, cwd=build, env=env, output=output, label=f"link-{stem}")
    executable = output / f"{stem}.exe"
    if not executable.is_file():
        raise FileNotFoundError(f"Linker did not produce {executable}")
    return {"response": str(response.resolve()), "response_sha256": digest(response),
            "executable": str(executable.resolve()), "executable_sha256": digest(executable),
            "selected_profile": selected_profile, "linked_inputs": linked,
            "command": command}


def command_words(result: dict[str, Any]) -> list[int]:
    words = []
    for event in result.get("commands", []):
        text = event.get("word") if isinstance(event, dict) else event
        words.append(int(text, 16))
    return words


def normalize_packet(reference_words: list[int], native_words: list[int],
                     case: str) -> list[dict[str, Any]]:
    differences = []
    if len(reference_words) != len(native_words):
        return [{"field": "command_count", "expected": len(reference_words), "observed": len(native_words)}]
    for index, (reference, native) in enumerate(zip(reference_words, native_words)):
        ref_opcode, native_opcode = reference >> 24, native >> 24
        if ref_opcode != native_opcode:
            differences.append({"index": index, "field": "opcode", "expected": f"0x{ref_opcode:02X}",
                               "observed": f"0x{native_opcode:02X}"})
        elif ref_opcode == VADDR_OPCODE:
            if (native & 0x00FFFFFF) == 0:
                differences.append({"index": index, "field": "vertex_address", "expected": "nonzero allocated guest address",
                                   "observed": f"0x{native & 0x00FFFFFF:06X}"})
        elif case == TEXTURE_CASE and ref_opcode == 0xA0:
            if (native & 0x0000000F) != 0:
                differences.append({"index": index, "field": "texture_address_alignment",
                                   "expected": "16-byte aligned", "observed": f"0x{native & 0x00FFFFFF:06X}"})
        elif case == TEXTURE_CASE and ref_opcode == 0xA8:
            if (native & 0x000007FC) != (reference & 0x000007FC):
                differences.append({"index": index, "field": "texture_stride_words",
                                   "expected": f"{reference & 0x7FC}",
                                   "observed": f"{native & 0x7FC}"})
        elif reference != native:
            differences.append({"index": index, "field": "word", "expected": f"0x{reference:08X}",
                               "observed": f"0x{native:08X}"})
    return differences


def parse_native_run(executable: Path, image: Path, case: str, output: Path,
                     env: dict[str, str], timeout: int,
                     run_name: str | None = None) -> tuple[dict[str, Any], bytes]:
    case_dir = output / (run_name or case)
    case_dir.mkdir()
    case_env = make_environment(case_dir)
    case_env.update({key: env[key] for key in ("RT_GE_THREADS", "PYTHONDONTWRITEBYTECODE")})
    report = case_dir / "native.json"
    raw = case_dir / "vram.bin"
    command = [str(executable), "--ge-contract", str(image), case, str(report), str(raw)]
    run_logged(command, cwd=case_dir, env=case_env, output=case_dir,
               label="native-run", timeout=timeout)
    if not report.is_file() or not raw.is_file():
        raise RuntimeError(f"Native {case} run omitted its report or memory snapshot")
    native = json.loads(report.read_bytes())
    return native, raw.read_bytes()


def compare_case(case: str, reference: dict[str, Any], native: dict[str, Any],
                 raw: bytes) -> dict[str, Any]:
    differences: list[dict[str, Any]] = []

    def check(field: str, expected: Any, observed: Any) -> None:
        if expected != observed:
            differences.append({"field": field, "expected": expected, "observed": observed})

    if not reference.get("passed"):
        raise ValueError(f"Pinned Java reference case did not pass: {case}")
    ref = reference.get("stdout_json")
    if not isinstance(ref, dict) or ref.get("case") != case:
        raise ValueError(f"Pinned Java reference receipt is missing case {case}")
    transfer_layout = TRANSFER_LAYOUTS.get(case)
    expected_raw_bytes = (transfer_layout["storage_words"] * 4
                          if transfer_layout else FRAMEBUFFER_REGION_BYTES)
    if len(raw) != expected_raw_bytes:
        differences.append({"field": "raw_byte_length", "expected": expected_raw_bytes, "observed": len(raw)})
    raw_hash = hashlib.sha256(raw).hexdigest()
    ref_hash = ref.get("region_sha256") if transfer_layout is None else None
    if transfer_layout is None:
        check("framebuffer_region_sha256", ref_hash, raw_hash)
        pixels = [struct.unpack_from("<I", raw, i)[0] for i in range(0, len(raw), 4)]
        native_samples = [f"{(i % 32)},{(i // 32)}:{value:08X}"
                          for i, value in enumerate(pixels) if value != 0xA5A5A5A5]
        check("changed_pixels", ref.get("changed_pixels"), len(native_samples))
        check("changed_samples", ref.get("changed_samples"), native_samples)
        if case == TEXTURE_CASE:
            check("fixture_class", "sdk-contract-valid", ref.get("fixture_class"))
            check("native_fixture_class", "sdk-contract-valid", native.get("fixture_class"))
            reference_texture = ref.get("texture")
            native_texture = native.get("texture")
            if not isinstance(reference_texture, dict) or not isinstance(native_texture, dict):
                differences.append({"field": "texture_contract_report", "expected": "present in reference and native",
                                   "observed": {"reference": isinstance(reference_texture, dict),
                                                "native": isinstance(native_texture, dict)}})
            else:
                texture_fields = ("width", "height", "stride_words", "format_code", "format", "swizzled",
                                  "min_filter", "mag_filter", "function")
                for field in texture_fields:
                    check(f"texture.{field}", reference_texture.get(field), native_texture.get(field))
                check("reference_texture_source_preserved", True, reference_texture.get("contents_preserved"))
                check("native_texture_source_preserved", True, native_texture.get("contents_preserved"))
                check("reference_texture_padding_guards_preserved", True,
                      reference_texture.get("padding_guards_preserved"))
                check("native_texture_padding_guards_preserved", True,
                      native_texture.get("padding_guards_preserved"))
                check("reference_texture_boundary_guards_preserved", True,
                      reference_texture.get("boundary_guards_preserved"))
                check("native_texture_boundary_guards_preserved", True,
                      native_texture.get("boundary_guards_preserved"))
                check("framebuffer_guard_preserved", True, ref.get("framebuffer_guards_preserved"))
                check("native_framebuffer_guard_preserved", True, native.get("framebuffer_guards_preserved"))
                reference_storage = [int(word, 16) for word in reference_texture.get("storage_words", [])]
                native_storage = [int(word, 16) for word in native_texture.get("storage_words", [])]
                check("texture_storage_word_count", TEXTURE_STORAGE_WORDS, len(reference_storage))
                check("native_texture_storage_word_count", TEXTURE_STORAGE_WORDS, len(native_storage))
                check("texture_storage_bytes", reference_storage, native_storage)
                reference_address = int(reference_texture.get("address", "0"), 16)
                native_address = int(native_texture.get("address", "0"), 16)
                allocation_base = int(native_texture.get("allocation_base", "0"), 16)
                check("reference_texture_base_alignment", 0, reference_address & 0xF)
                check("native_texture_base_alignment", 0, native_address & 0xF)
                check("native_texture_guard_base_offset", TEXTURE_GUARD_WORDS * 4,
                      native_address - allocation_base)
                if (native_address & 0x1F000000) != 0x08000000:
                    differences.append({"field": "native_texture_main_ram_address",
                                       "expected": "PSP main-RAM allocation", "observed": native_texture.get("address")})
                native_packet_by_opcode = {word >> 24: word & 0x00FFFFFF for word in
                                           [int(word, 16) for word in native.get("commands", [])]}
                decoded_native_address = ((native_packet_by_opcode.get(0xA0, 0) & 0x00FFFFF0) |
                                          ((native_packet_by_opcode.get(0xA8, 0) << 8) & 0x0F000000))
                check("native_texture_address_command", native_address, decoded_native_address)
                check("native_texture_stride_command", TEXTURE_STRIDE_WORDS,
                      native_packet_by_opcode.get(0xA8, 0) & 0x7FC)
    else:
        source_words = [int(word, 16) for word in ref.get("source_words", [])]
        reference_destination = [int(word, 16) for word in ref.get("destination_words", [])]
        native_destination = list(struct.unpack(f"<{transfer_layout['storage_words']}I", raw)) \
            if len(raw) == expected_raw_bytes else []
        check("transfer_source_words", [0x12345678, 0x9ABCDEF0, 0x0F1E2D3C, 0xA5B6C7D8], source_words)
        check("transfer_destination_words", reference_destination, native_destination)
        check("changed_pixels", ref.get("changed_pixels"), native.get("changed_pixels"))
        check("fixture_class", transfer_layout["fixture_class"], ref.get("fixture_class"))
        check("native_fixture_class", transfer_layout["fixture_class"], native.get("fixture_class"))
        check("transfer_stride_pixels", transfer_layout["stride"], ref.get("transfer_stride_pixels"))
        check("native_transfer_stride_pixels", transfer_layout["stride"],
              native.get("transfer_stride_pixels"))
        check("reference_destination_guards_preserved", True, ref.get("guard_words_preserved"))
        check("native_destination_guards_preserved", True, native.get("guard_words_preserved"))
        if case == "transfer-stride16":
            check("reference_source_guards_preserved", True, ref.get("source_guard_words_preserved"))
            check("native_source_guards_preserved", True, native.get("source_guard_words_preserved"))

    ref_words = command_words(ref)
    native_words = [int(word, 16) for word in native.get("commands", [])]
    differences.extend(normalize_packet(ref_words, native_words, case))
    counts = {int(item["opcode"], 16): int(item["count"])
              for item in native.get("command_counts", [])}
    expected_counts: dict[int, int] = {}
    for word in ref_words:
        opcode = word >> 24
        expected_counts[opcode] = expected_counts.get(opcode, 0) + 1
    check("executed_command_counts", {f"0x{k:02X}": v for k, v in sorted(expected_counts.items())},
          {f"0x{k:02X}": v for k, v in sorted(counts.items())})
    check("list_done", True, native.get("list_done_by_end_command"))
    check("finish_command_counted", True, native.get("list_finished_by_finish_command"))
    check("list_end_flush_jobs", 0 if transfer_layout else 1,
          native.get("list_end_flush_jobs"))
    check("rt_ge_list_count", 1, native.get("list_count"))
    check("hle_dispatch_returned", True, native.get("hle_returned"))
    check("kernel_thread_entered", True, native.get("thread_entered"))
    check("kernel_thread_dormant", 16, native.get("thread_status"))
    check("kernel_thread_exit_status", native.get("hle_result"), native.get("thread_exit_status"))
    check("software_only", True, native.get("software_only"))
    check("gpu_initialized", False, native.get("gpu_initialized"))
    check("rt_ge_threads_env", "1", native.get("rt_ge_threads_env"))
    check("native_primitive_count", ref.get("draw_arrays_calls"), native.get("primitives"))
    expected_clear = 1 if case == "clear-sprite" else 0
    check("clear_mode_seen_at_primitive", expected_clear, native.get("clears"))
    check("transfers", 1 if transfer_layout else 0, native.get("transfers"))
    check("native_fixture_status", True, native.get("passed"))
    check("reference_finish_callback_attempted", True, ref.get("finish_callback_attempted"))
    check("reference_sync_callback_attempted", True, ref.get("sync_callback_attempted"))

    return {
        "schema": "psprecomp.gow.ge-contract-comparison.v1",
        "case": case,
        "fixture_class": transfer_layout["fixture_class"] if transfer_layout else "contract",
        "eligible_for_contract": case in PRIMARY_CASES,
        "matched": not differences,
        "reference_commands": len(ref_words),
        "native_commands_in_order": len(native_words),
        "native_executed_command_counts": {f"0x{k:02X}": v for k, v in sorted(counts.items())},
        "native_memory_sha256": raw_hash,
        "native_memory_bytes": len(raw),
        "native_changed_pixels": native.get("changed_pixels"),
        "reference_status": {"done": ref.get("list_done"), "finished": ref.get("list_finished"),
                             "ended": ref.get("list_ended"), "status": ref.get("list_status")},
        "native_completion_order": native.get("completion_order"),
        "callbacks_qualified": False,
        "differences": differences,
    }


def validate_renderer_candidate(receipt_path: Path, task_root: Path, source: Path,
                                profile_path: Path, image: Path) -> dict[str, Any]:
    receipt_path = receipt_path.resolve(strict=True)
    if not is_under(receipt_path, task_root):
        raise ValueError("Renderer receipt must remain inside the private G: task root")
    receipt = json.loads(receipt_path.read_bytes())
    if receipt.get("schema") != "psprecomp.gow.renderer-candidate.v1":
        raise ValueError("Renderer receipt schema is not the pinned candidate receipt")
    if receipt.get("donor_commit") != PIN:
        raise ValueError("Renderer candidate donor commit differs from the owned donor")
    if Path(receipt.get("source", "")).resolve(strict=True) != source.resolve(strict=True):
        raise ValueError("Renderer candidate was derived from a different rt_gesoft.c")
    if receipt.get("source_sha256") != digest(source) or digest(source) != PINNED_RT_GESOFT_SHA256:
        raise ValueError("Renderer candidate original source hash does not match the pinned donor")
    if Path(receipt.get("profile_receipt", "")).resolve(strict=True) != profile_path.resolve(strict=True):
        raise ValueError("Renderer candidate uses a different corrected-profile receipt")
    if receipt.get("profile_receipt_sha256") != digest(profile_path):
        raise ValueError("Renderer candidate corrected-profile receipt hash changed")
    if receipt.get("image_sha256") != digest(image) or digest(image) != PINNED_IMAGE_SHA256:
        raise ValueError("Renderer candidate image identity differs from this native fixture")

    candidate_source = Path(receipt.get("candidate_source", "")).resolve(strict=True)
    candidate_object = candidate_source.parent / "rt_gesoft.obj"
    candidate_executable = Path(receipt.get("candidate_executable", "")).resolve(strict=True)
    for label, path in (("candidate source", candidate_source),
                        ("candidate object", candidate_object),
                        ("candidate executable", candidate_executable)):
        if not is_under(path, task_root) or not path.is_file():
            raise ValueError(f"Renderer {label} is missing or outside the private task root")
    if receipt.get("candidate_source_sha256") != digest(candidate_source):
        raise ValueError("Renderer candidate source failed its receipt hash")
    if receipt.get("candidate_object_sha256") != digest(candidate_object):
        raise ValueError("Renderer candidate object failed its receipt hash")
    if receipt.get("candidate_executable_sha256") != digest(candidate_executable):
        raise ValueError("Renderer candidate executable failed its receipt hash")

    corpus = receipt.get("corpus")
    if not isinstance(corpus, dict) or corpus.get("candidate_matches_reference_exactly") is not True:
        raise ValueError("Renderer candidate corpus receipt does not report exact reference equality")
    if corpus.get("injected_wrong_write_detected") is not True:
        raise ValueError("Renderer candidate corpus did not detect its injected bad write")
    candidate_record = corpus.get("candidate", {})
    reference_record = corpus.get("reference", {})
    mutant_record = corpus.get("injected_wrong_write", {})
    candidate_stats = candidate_record.get("stats", {})
    if candidate_stats.get("cases") != 1344 or candidate_stats.get("fastpath_hits", 0) <= 0:
        raise ValueError("Renderer candidate corpus lacks the required cases or fast-path coverage")

    def verify_corpus_raw(label: str, record: dict[str, Any]) -> tuple[Path, bytes]:
        raw_path = Path(record.get("raw_path", "")).resolve(strict=True)
        if not is_under(raw_path, task_root) or not raw_path.is_file():
            raise ValueError(f"Renderer {label} corpus output is missing or escaped the private task root")
        raw = raw_path.read_bytes()
        if receipt_hash := record.get("raw_sha256"):
            if hashlib.sha256(raw).hexdigest() != receipt_hash:
                raise ValueError(f"Renderer {label} corpus output hash changed")
        else:
            raise ValueError(f"Renderer {label} corpus output has no receipt hash")
        return raw_path, raw

    reference_raw_path, reference_raw = verify_corpus_raw("reference", reference_record)
    candidate_raw_path, candidate_raw = verify_corpus_raw("candidate", candidate_record)
    mutant_raw_path, mutant_raw = verify_corpus_raw("mutant", mutant_record)
    if not reference_raw or candidate_raw != reference_raw:
        raise ValueError("Renderer candidate corpus bytes differ from the retained generic reference")
    if mutant_raw == reference_raw:
        raise ValueError("Renderer candidate wrong-write corpus output was not byte-distinct")

    return {
        "receipt_path": str(receipt_path),
        "receipt_sha256": digest(receipt_path),
        "donor_commit": receipt["donor_commit"],
        "source": str(source.resolve()),
        "source_sha256": receipt["source_sha256"],
        "candidate_source": str(candidate_source),
        "candidate_source_sha256": digest(candidate_source),
        "candidate_object": str(candidate_object.resolve()),
        "candidate_object_sha256": digest(candidate_object),
        "candidate_executable": str(candidate_executable),
        "candidate_executable_sha256": digest(candidate_executable),
        "corpus": {
            "cases": candidate_stats["cases"],
            "fastpath_hits": candidate_stats["fastpath_hits"],
            "candidate_reference_exact": True,
            "candidate_reference_raw_sha256": hashlib.sha256(candidate_raw).hexdigest(),
            "candidate_raw_path": str(candidate_raw_path),
            "reference_raw_path": str(reference_raw_path),
            "wrong_write_detected": True,
            "mutant_raw_path": str(mutant_raw_path),
            "mutant_raw_sha256": hashlib.sha256(mutant_raw).hexdigest(),
        },
    }


def prepare_and_run(args: argparse.Namespace, output: Path) -> dict[str, Any]:
    build_tools = import_build_tools()
    task_root = args.task_root.resolve(strict=True)
    source = args.source.resolve(strict=True)
    build = args.build.resolve(strict=True)
    profile_path = args.profile_receipt.resolve(strict=True)
    adaptation_path = args.adaptation_receipt.resolve(strict=True)
    reference_path = args.reference_receipt.resolve(strict=True)
    image = args.image.resolve(strict=True)
    git = shutil.which("git")
    if not git:
        raise FileNotFoundError("git.exe is required to verify the pinned native donor")
    source_info = build_tools.require_prepared_donor(source, git, adaptation_path)
    source_hashes = verify_source(source, git, source_info)
    profile = json.loads(profile_path.read_bytes())
    if (profile.get("schema") != "psprecomp.gow.profile-build.v1" or profile.get("pin") != PIN or
            profile.get("prepared_identity") != source_info or profile.get("game_id") != "UCUS98653" or
            profile.get("owned_elf_sha256") != PINNED_ELF_SHA256 or
            profile.get("owned_image_sha256") != PINNED_IMAGE_SHA256 or
            profile.get("changed_generated_files") != ["code_059.c", "module_info.c"]):
        raise ValueError("Selected corrected profile does not match the owned ELF/image and prepared runtime")
    if image != (source / "build/gen/UCUS98653_full/image.bin").resolve() or digest(image) != PINNED_IMAGE_SHA256:
        raise ValueError("Native runtime image is not the hash-verified corrected GoW profile image")
    for name, expected in profile.get("objects", {}).items():
        object_path = profile_path.parent / (Path(name).stem + ".obj")
        if not is_under(object_path, task_root) or not object_path.is_file() or digest(object_path) != expected:
            raise ValueError(f"Corrected profile object changed or escaped private G: task root: {name}")

    portable_renderer_source = source / "runtime/rt_gesoft.c"
    renderer_candidate = (validate_renderer_candidate(args.renderer_receipt, task_root,
                                                       portable_renderer_source, profile_path, image)
                          if args.renderer_receipt else None)
    normal_renderer_source = (Path(renderer_candidate["candidate_source"])
                              if renderer_candidate else portable_renderer_source)
    normal_renderer_stem = ("rt_gesoft_contract_candidate" if renderer_candidate
                            else "rt_gesoft_contract_original")

    reference = json.loads(reference_path.read_bytes())
    if (reference.get("schema") != "recorded-ge-reference-receipt-v1" or
            reference.get("status") != "passed" or
            reference.get("reference_revision") != REFERENCE_REVISION or
            reference.get("reference_archive_sha256") != REFERENCE_ARCHIVE_SHA256 or
            reference.get("reference_runtime_jar_sha256") != REFERENCE_RUNTIME_SHA256):
        raise ValueError("Recorded external reference receipt identity or status changed")
    references = {item.get("case"): item for item in reference.get("cases", [])}
    if set(references) != set(CASES):
        raise ValueError("Recorded external reference receipt must contain the expected four cases")

    link_tlog = build / "gow_rt.dir/Release/gow_rt.tlog/link.command.1.tlog"
    compile_tlog = build / "gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog"
    original_inputs = build_tools.direct_link_inputs(link_tlog, build)
    baseline_inputs = profile.get("baseline_direct_inputs", {})
    for path in original_inputs:
        expected = baseline_inputs.get(str(path.resolve()))
        if expected and expected != digest(path):
            raise ValueError(f"Pinned Release link input changed since corrected profile selection: {path.name}")
    for required in ("rt_ge.obj", "rt_gesoft.obj", "rt_hle.obj", "rt_thread.obj", "rt_core.obj", "rt_main.obj"):
        if sum(path.name.lower() == required for path in original_inputs) != 1:
            raise ValueError(f"Frozen Release link closure lacks exactly one {required}")

    env = make_environment(output)
    initialized_env, cl, linker = build_tools.vs_environment(output, env.copy())
    main_derived = derive_main(source / "runtime/rt_main.c", output)
    core_derived = derive_core(source / "runtime/rt_core.c", output)
    bad_write_derived = derive_bad_write(source / "runtime/rt_gesoft.c", output)
    driver = Path(__file__).with_name("ge_contract.c").resolve(strict=True)

    compile_specs = [
        (source / "runtime/rt_main.c", main_derived, "rt_main_ge_contract"),
        (source / "runtime/rt_core.c", core_derived, "rt_core_ge_contract"),
        (source / "runtime/rt_ge.c", source / "runtime/rt_ge.c", "rt_ge_contract_original"),
        (portable_renderer_source, normal_renderer_source, normal_renderer_stem),
        (source / "runtime/rt_gesoft.c", bad_write_derived, "rt_gesoft_contract_bad_write"),
        (source / "runtime/rt_core.c", driver, "ge_contract"),
    ]
    compiled: dict[str, dict[str, Any]] = {}
    for original, derived, stem in compile_specs:
        compiled[stem] = compile_object(build_tools, compile_tlog, original, derived,
                                        output, stem, cl, initialized_env, build)
    normal_renderer_compiled = compiled[normal_renderer_stem]
    if (renderer_candidate and
            normal_renderer_compiled.get("source_sha256") != renderer_candidate["candidate_source_sha256"]):
        raise ValueError("Native GE compile did not consume the exact validated renderer candidate source")

    core_replacements = {
        "rt_main.obj": Path(compiled["rt_main_ge_contract"]["object"]),
        "rt_core.obj": Path(compiled["rt_core_ge_contract"]["object"]),
        "rt_ge.obj": Path(compiled["rt_ge_contract_original"]["object"]),
    }
    base_replacements = dict(core_replacements)
    base_replacements["rt_gesoft.obj"] = Path(compiled[normal_renderer_stem]["object"])
    bad_replacements = dict(core_replacements)
    bad_replacements["rt_gesoft.obj"] = Path(compiled["rt_gesoft_contract_bad_write"]["object"])

    normal_link = profile_link_response(build_tools, source_info, profile_path, build, output,
                                        "gow-ge-contract", link_tlog, linker, base_replacements,
                                        Path(compiled["ge_contract"]["object"]), initialized_env)
    negative_link = profile_link_response(build_tools, source_info, profile_path, build, output,
                                          "gow-ge-contract-bad-write", link_tlog, linker, bad_replacements,
                                          Path(compiled["ge_contract"]["object"]), initialized_env)
    normal_exe = Path(normal_link["executable"])
    bad_exe = Path(negative_link["executable"])

    case_results = {}
    all_primary_cases_matched = True
    for case in CASES:
        native, raw = parse_native_run(normal_exe, image, case, output, env, args.run_timeout_seconds)
        comparison = compare_case(case, references[case], native, raw)
        write_json(output / case / "comparison.json", comparison)
        if case in PRIMARY_CASES:
            all_primary_cases_matched = all_primary_cases_matched and comparison["matched"]
        case_results[case] = {
            "native_report": str((output / case / "native.json").resolve()),
            "native_report_sha256": digest(output / case / "native.json"),
            "vram_dump": str((output / case / "vram.bin").resolve()),
            "vram_dump_sha256": digest(output / case / "vram.bin"),
            "reference_case_passed": references[case].get("passed"),
            "comparison": comparison,
        }

    negative_case = "sprite-negative"
    negative_native, negative_raw = parse_native_run(bad_exe, image, "sprite", output,
                                                       env, args.run_timeout_seconds,
                                                       run_name="sprite-negative")
    baseline_raw = (output / "sprite" / "vram.bin").read_bytes()
    byte_diffs = [(index, left ^ right) for index, (left, right) in
                  enumerate(zip(baseline_raw, negative_raw)) if left != right]
    neg_reference = references["sprite"].get("stdout_json", {})
    neg_hash = hashlib.sha256(negative_raw).hexdigest()
    negative_detected = (negative_native.get("passed") is True and
                         len(baseline_raw) == len(negative_raw) == FRAMEBUFFER_REGION_BYTES and
                         neg_hash != neg_reference.get("region_sha256") and
                         len(byte_diffs) == 1 and byte_diffs[0][1] == 1)
    negative_summary = {
        "schema": "psprecomp.gow.ge-contract-negative.v1",
        "mutation": "derived original rt_gesoft put_pixel path flips bit 0 of the first actual framebuffer write after write_fb",
        "source_anchor": "write_fb(rs, fp, nc, raw_old, R.wmask);",
        "renderer_source": str(bad_write_derived.resolve()),
        "renderer_source_sha256": digest(bad_write_derived),
        "uses_optional_candidate_source": False,
        "purpose": "negative comparison smoke on the original donor generic path; candidate-specific wrong-write detection is verified by the candidate receipt corpus",
        "native_run_passed_structurally": negative_native.get("passed"),
        "reference_match": neg_hash == neg_reference.get("region_sha256"),
        "baseline_vs_negative_changed_bytes": len(byte_diffs),
        "xor_values": [value for _, value in byte_diffs],
        "bad_write_caught": negative_detected,
    }
    write_json(output / "sprite-negative" / "comparison.json", negative_summary)
    if not negative_detected:
        raise RuntimeError("Injected raster byte corruption was not detected exactly once by the recorded-reference byte-region hash")

    status = "passed" if all_primary_cases_matched and negative_detected else "contract-mismatch"
    renderer_selection = {
        "mode": "validated-candidate" if renderer_candidate else "portable-default",
        "selected_source": normal_renderer_compiled["source"],
        "selected_source_sha256": normal_renderer_compiled["source_sha256"],
        "selected_object": normal_renderer_compiled["object"],
        "selected_object_sha256": normal_renderer_compiled["object_sha256"],
        "portable_default_source": str(portable_renderer_source.resolve()),
        "portable_default_source_sha256": digest(portable_renderer_source),
        "portable_default_path_unchanged": True,
        "candidate_receipt": renderer_candidate,
        "native_packet_fastpath_hit_count": None,
        "native_packet_fastpath_hit_limit": "The packet adapter records exact memory results but does not expose the renderer's internal simple-path hit counter.",
    }
    return {
        "schema": "psprecomp.gow.ge.ge-contract-native-receipt.v1",
        "status": status,
        "all_primary_cases_matched": all_primary_cases_matched,
        "differential_only_case_matched": case_results["transfer"]["comparison"]["matched"],
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "donor": {"pin": PIN, "prepared_identity": source_info,
                  "source_hashes": source_hashes, "image_sha256": digest(image),
                  "profile_receipt": str(profile_path), "profile_receipt_sha256": digest(profile_path),
                  "profile_game_id": profile.get("game_id"),
                  "owned_elf_sha256": profile.get("owned_elf_sha256")},
        "reference": {"path": str(reference_path), "sha256": digest(reference_path),
                      "reference_revision": reference["reference_revision"],
                      "reference_archive_sha256": reference["reference_archive_sha256"],
                      "reference_runtime_jar_sha256": reference["reference_runtime_jar_sha256"]},
        "execution": {"backend": "actual donor rt_ge + selected portable software renderer",
                      "dispatcher": "actual donor rt_hle sceGeListEnQueue handler",
                      "kernel_domain": "actual donor k_alloc, k_thread_create/start, scheduler, UID and fiber",
                      "rt_ge_threads": 1, "gpu_initialized": False, "firmware_booted": False,
                      "reference_queue_boundary": "The recorded external fixture directly constructs a graphics list and submits it to its software executor; this comparison qualifies packet execution only, not PSP GE UID/queue API ownership.",
                      "callbacks_qualified": False,
                      "callback_limit": "Reference observes FINISH/SYNC boundaries but suppresses callback bodies; donor HLE packet path does not register or invoke those callback lifetimes.",
                      "command_order_limit": "Linear no-branch packets are compared word-for-word (except the allocator-dependent VADDR operand); native executed opcode counts, FINISH/END, list-end flush, HLE return, thread exit and post-return memory capture establish completion order."},
        "stride_contract_reference": {
            "project": "PSPSDK",
            "commit": SDK_CONTRACT_COMMIT,
            "source_file": SDK_CONTRACT_FILE,
            "source_url": f"https://github.com/pspdev/pspsdk/blob/{SDK_CONTRACT_COMMIT}/{SDK_CONTRACT_FILE}",
            "debug_preconditions": "srcw and destw are >8, <=1024, and divisible by 8",
            "use_limit": "Open-source SDK argument contract only; not Sony SDK or hardware proof",
        },
        "texture_contract_reference": {
            "project": "PSPSDK",
            "commit": SDK_CONTRACT_COMMIT,
            "source_file": "src/gu/sceGuTexImage.c",
            "source_url": f"https://github.com/pspdev/pspsdk/blob/{SDK_CONTRACT_COMMIT}/src/gu/sceGuTexImage.c",
            "preconditions": "texture pointer 16-byte aligned; width/height are powers of two in 1..512; buffer width is in 1..1024",
            "fixture": {"width": TEXTURE_WIDTH, "height": TEXTURE_HEIGHT,
                        "stride_words": TEXTURE_STRIDE_WORDS, "format": "ABGR8888",
                        "swizzled": False, "min_filter": "nearest", "mag_filter": "nearest"},
            "use_limit": "Open-source SDK API argument contract only; not Sony SDK or hardware proof",
        },
        "build": {"compiled_objects": compiled, "normal_link": normal_link, "negative_link": negative_link,
                  "normal_executable_sha256": normal_link["executable_sha256"],
                  "negative_executable_sha256": negative_link["executable_sha256"],
                  "temp_and_cache_root": str(output), "RT_GE_THREADS": "1"},
        "contract_source_hashes": {
            "native_comparator": {"path": str(Path(__file__).resolve()), "sha256": digest(Path(__file__))},
            "native_adapter": {"path": str(driver), "sha256": digest(driver)},
            "reference_fixture": reference.get("fixture_source_sha256"),
            "reference_runner": reference.get("runner_source_sha256"),
        },
        "renderer_selection": renderer_selection,
        "cases": case_results,
        "negative": negative_summary,
        "limitations": [
            "The fixture uses only synthetic packet and vertex data; it never launches the game, opens a window, initializes a GPU, or reads firmware/disc content.",
            "The selected donor software GE path is paired here. An optional candidate receipt proves source identity and prior corpus equivalence, while this run compares only the listed synthetic packet outputs; neither establishes PSP hardware behavior or full-game acceptance.",
            "Sprite VRAM is compared as SHA-256 of the full 32x32 region plus every changed-pixel sample. The texture case compares an exact nearest-filtered, non-swizzled 8x8 ABGR8888 sprite output and all 136 guarded source words; it checks the 16-word pitch, 16-byte texture alignment, framebuffer scissor guards, and multiple sampled colors. The contract transfer uses 2x2 pixels with 16-pixel aligned source/destination strides and compares all 32 destination words, including row-padding sentinels. The stride-2 case is differential-only because the pinned SDK debug contract requires widths greater than 8 and divisible by 8.",
        ],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--task-root", type=Path, default=TASK_ROOT_DEFAULT)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--build", type=Path)
    parser.add_argument("--profile-receipt", type=Path)
    parser.add_argument("--adaptation-receipt", type=Path)
    parser.add_argument("--image", type=Path)
    parser.add_argument("--reference-receipt", type=Path, required=True,
                        help="fresh or frozen receipt containing every current packet case")
    parser.add_argument("--renderer-receipt", type=Path,
                        help="Optional hash-verified renderer candidate receipt; omitted keeps the original portable path")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--run-timeout-seconds", type=int, default=30)
    args = parser.parse_args()

    if not 10 <= args.run_timeout_seconds <= 120:
        parser.error("--run-timeout-seconds must be in 10..120")
    task_root = args.task_root.resolve(strict=True)
    args.task_root = task_root
    args.source = args.source or (task_root / "upstream")
    args.build = args.build or (args.source / "build/cmake_full")
    args.profile_receipt = args.profile_receipt or (task_root / "profile-correct-01/receipt.json")
    args.adaptation_receipt = args.adaptation_receipt or (task_root / "adaptation-01/receipt.json")
    args.image = args.image or (args.source / "build/gen/UCUS98653_full/image.bin")
    output = args.output.resolve()
    if (output.drive.upper() != "G:" or output.parent != task_root or
            not output.name.startswith(OUTPUT_PREFIX)):
        parser.error(f"Output must be a fresh {OUTPUT_PREFIX} child of the private G: task root")
    if output.exists():
        parser.error(f"Refusing to overwrite existing output {output}")
    output.mkdir(parents=True)
    for directory in ("tmp", "appdata", "localappdata", "home", "cache", "prefs"):
        (output / directory).mkdir()
    try:
        receipt = prepare_and_run(args, output)
        write_json(output / "receipt.json", receipt)
        print(json.dumps({"status": receipt["status"], "output": str(output),
                          "renderer_mode": receipt["renderer_selection"]["mode"],
                          "cases": {name: value["comparison"]["matched"] for name, value in receipt["cases"].items()},
                          "bad_write_caught": receipt["negative"]["bad_write_caught"]}, indent=2))
        return 0 if receipt["status"] == "passed" else 1
    except Exception as error:
        failure = {"schema": "psprecomp.gow.ge.ge-contract-native-receipt.v1",
                   "status": "failed", "error": str(error), "output": str(output)}
        try:
            write_json(output / "receipt.json", failure)
        except Exception as receipt_error:
            print(f"native GE contract failed: {error}; failure receipt write also failed: {receipt_error}",
                  file=sys.stderr)
            raise error from receipt_error
        print(f"native GE contract: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
