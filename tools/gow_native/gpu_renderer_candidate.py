#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build, but never execute, the GoW through-rectangle GAME candidate.

This derives the public through-rectangle transformation from the pinned,
unmodified donor runtime sources. It retains the corrected game profile and
coroutine selection from the frozen game-renderer receipt, replaces only the
GE-soft/GPU vertex-layout consumers, and emits a GAME-specific receipt that is
not a GPU-packet contract receipt.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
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
GAME_BASE_RECEIPT_SHA256 = "2c8a3aaa27a11fc0f63aa5d762226348b1ad58987c718d7c9189dd75c445becd"
GAME_BASE_LINK_RESPONSE_SHA256 = "15f441ee921ca6e4f763f48ffaab7aacd8eb85728d56a569bf803dfffde128f0"
GAME_BASE_EXE_SHA256 = "aafc9e5075f624695679a6f99ac54e2ef90fa899a5f0c6a719cc7e290af86f81"
GAME_PROFILE_RECEIPT_SHA256 = "ef614dbd517969f12da4d426ff714e7e40eff3676083a1eed5edb419942b80e3"
PACKET_BASE_RECEIPT_SHA256 = "f1ec6d06685149eeb2646981110e2f7a48609aca855b6f9793d0e62b97819a43"
COMPILE_TLOG_SHA256 = "070a67f5215d1ae2a7df1eca110a466b96442d15df2296f7fac7a0efee411802"
LINK_TLOG_SHA256 = "c47bff0819b8781b20af063bdcc54e149e1d6a7755afb87139350fa192381541"
BUILD_TOOL_HELPER_SHA256 = "3e232edfd0f1dcbcf7403e08da8f5ddba1922c439fe4447da4b49fa9b505e84a"
TASK_ROOT = Path(r"G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022")
DEFAULT_GAME_BASE = TASK_ROOT / "renderer-closure-root-review-01" / "receipt.json"
DEFAULT_PACKET_BASE = TASK_ROOT / "gpu-contract-build-partial-final-gpu-root-01" / "receipt.json"
DEFAULT_VCPKG = Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\vcpkg")
VULKAN_DXC_DEFAULT = Path(r"C:\VulkanSDK\1.4.341.1\Bin\dxc.exe")
WINDOWS_DXC_DEFAULT = Path(
    r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.22621.0\x64\dxc.exe")


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def write_json(path: Path, value: Any) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8", newline="\n")


def sha_record(path: Path) -> dict[str, Any]:
    path = path.resolve(strict=True)
    return {"path": str(path), "sha256": digest(path), "size_bytes": path.stat().st_size}


def replace_once(text: str, old: str, new: str, label: str) -> str:
    count = text.count(old)
    if count != 1:
        raise ValueError(f"{label}: expected exactly one source site, found {count}")
    return text.replace(old, new, 1)


def remove_packet_counter_hook(path: Path, require_clean: bool = True) -> dict[str, Any]:
    text = path.read_text(encoding="utf-8")
    declaration = "extern void rt_gpu_contract_note_exact_rect(void);\n"
    call = "    if (exact_rect_used) rt_gpu_contract_note_exact_rect();\n"
    before = text.count("rt_gpu_contract_note_exact_rect")
    if before != 2:
        raise ValueError(f"Expected the public generator's declaration and one call, got {before}")
    text = replace_once(text, declaration, "", "packet-only exact-rect counter declaration")
    text = replace_once(text, call, "", "packet-only exact-rect counter call")
    if require_clean and "rt_gpu_contract_" in text:
        raise ValueError("A packet-only contract hook remains in the GAME GPU source")
    path.write_text(text, encoding="utf-8", newline="")
    return {"removed_declaration": True, "removed_call": True,
            "remaining_packet_contract_symbols": 0,
            "source_sha256_after_removal": digest(path)}


def extract_after(text: str, begin: str, end: str, label: str) -> str:
    start = text.find(begin)
    if start < 0:
        raise ValueError(f"Could not locate {label} start marker")
    finish = text.find(end, start + len(begin))
    if finish < 0:
        raise ValueError(f"Could not locate {label} end marker")
    return text[start:finish]


def gpu_vertex_zero_init(text: str) -> bool:
    start = text.find("static void gpu_vertex(")
    if start < 0 or text.find("static void gpu_vertex(", start + 1) >= 0:
        return False
    end = text.find("/* every primitive of the draw so far", start)
    if end < 0:
        return False
    body = text[start:end]
    memset = "    memset(o, 0, sizeof(*o));"
    first_write = body.find("    o->x =")
    return body.count(memset) == 1 and first_write > body.find(memset) >= 0


def compare_functional_patch(game: dict[str, Path], packet: dict[str, Path]) -> dict[str, Any]:
    game_gesoft = game["gesoft"].read_text(encoding="utf-8")
    packet_gesoft = packet["gesoft"].read_text(encoding="utf-8")
    metadata_begin = "        float xy[4] = { (float)v0->x"
    metadata_end = "\n    }\n}"
    game_metadata = extract_after(game_gesoft, metadata_begin, metadata_end,
                                  "GAME rectangle metadata block")
    packet_metadata = extract_after(packet_gesoft, metadata_begin, metadata_end,
                                    "packet rectangle metadata block")

    game_gpu = game["gpu"].read_text(encoding="utf-8")
    packet_gpu = packet["gpu"].read_text(encoding="utf-8")
    eligibility_begin = "    int exact_rect_eligible ="
    eligibility_end = "    g_nverts += n;"
    game_eligibility = extract_after(game_gpu, eligibility_begin, eligibility_end,
                                     "GAME eligibility/grouping block")
    packet_eligibility = extract_after(packet_gpu, eligibility_begin, eligibility_end,
                                       "packet eligibility/grouping block")
    counter_call = "    if (exact_rect_used) rt_gpu_contract_note_exact_rect();\n"
    if packet_eligibility.count(counter_call) == 1:
        packet_eligibility = packet_eligibility.replace(counter_call, "", 1)
    elif packet_eligibility.count(counter_call) != 0:
        raise ValueError("Packet comparison has an ambiguous exact-rect counter call")

    checks = {
        "rectangle_metadata_block_byte_identical": game_metadata == packet_metadata,
        "eligibility_dimension_and_linear_group_block_byte_identical":
            game_eligibility == packet_eligibility,
        "extended_vertex_header_byte_identical":
            game["header"].read_bytes() == packet["header"].read_bytes(),
        "generated_hlsl_byte_identical":
            game["shader"].read_bytes() == packet["shader"].read_bytes(),
        "packet_contract_symbols_absent_from_game_gpu_source":
            "rt_gpu_contract_" not in game_gpu and "rt_gpu_contract_" not in game_gesoft,
        "gpu_vertex_zero_initializes_extended_fields_before_writes":
            gpu_vertex_zero_init(game_gesoft) and gpu_vertex_zero_init(packet_gesoft),
    }
    if not all(checks.values()):
        raise ValueError("The GAME functional derivation differs from the pinned packet candidate")
    return {"schema": "psprecomp.gow.through-rect-functional-source-equivalence.v1",
            "comparisons": checks,
            "game_functional_blocks": {
                "rectangle_metadata_sha256": hashlib.sha256(game_metadata.encode()).hexdigest(),
                "eligibility_grouping_sha256": hashlib.sha256(game_eligibility.encode()).hexdigest(),
                "header_sha256": digest(game["header"]), "hlsl_sha256": digest(game["shader"])},
            "packet_functional_blocks": {
                "rectangle_metadata_sha256": hashlib.sha256(packet_metadata.encode()).hexdigest(),
                "eligibility_grouping_sha256": hashlib.sha256(packet_eligibility.encode()).hexdigest(),
                "header_sha256": digest(packet["header"]), "hlsl_sha256": digest(packet["shader"])},
            "difference": "packet-only rect counter declaration/call is removed from GAME; packet contract guards and fixture sources are not linked into GAME"}


def normalized_output_flags(flags: str) -> str:
    result = flags
    for option in ("OUT", "PDB", "IMPLIB"):
        result, count = re.subn(rf'(?i)/{option}:"[^"\r\n]+"',
                                f"/{option}:<output>", result, count=1)
        if count != 1:
            raise ValueError(f"Link flags do not contain exactly one /{option} path")
    return result


def response_paths(flags: str, object_lines: list[str], build_dir: Path) -> list[Path]:
    pattern = re.compile(r'(?i)(?:"([^"\r\n]+\.(?:obj|res))"|([^\s]+\.res))')
    candidates = list(object_lines)
    for match in pattern.finditer(flags):
        candidates.append(match.group(1) or match.group(2))
    result: list[Path] = []
    seen: set[str] = set()
    for candidate in candidates:
        value = candidate.strip().strip('"')
        if Path(value).suffix.lower() not in {".obj", ".res"}:
            continue
        path = Path(value)
        if not path.is_absolute():
            path = build_dir / path
        path = path.resolve(strict=True)
        key = os.path.normcase(str(path))
        if key in seen:
            raise ValueError(f"Duplicate direct object/resource in link response: {path}")
        seen.add(key)
        result.append(path)
    return result


def verify_link_response(path: Path, expected_inputs: list[dict[str, str]],
                         build_dir: Path) -> None:
    lines = path.read_text(encoding="utf-8").splitlines()
    actual = response_paths(lines[0], lines[1:], build_dir)
    expected = [Path(item["path"]).resolve(strict=True) for item in expected_inputs]
    if {os.path.normcase(str(x)) for x in actual} != {
            os.path.normcase(str(x)) for x in expected}:
        raise ValueError("Hash-recorded direct inputs differ from the exact emitted link response")


def link_library_records(flags: str, build_dir: Path, env: dict[str, str]) -> list[dict[str, Any]]:
    pattern = re.compile(r'(?i)(?:^|\s)(?:"([^"\r\n]+\.lib)"|([^\s"]+\.lib))(?=\s|$)')
    library_dirs = [Path(item.strip('"')) for item in env.get("LIB", "").split(os.pathsep)
                    if item.strip()]
    records: list[dict[str, Any]] = []
    for index, match in enumerate(pattern.finditer(flags)):
        token = match.group(1) or match.group(2)
        value = Path(token)
        if value.is_absolute():
            candidates = [value]
        elif len(value.parts) > 1:
            candidates = [build_dir / value]
        else:
            candidates = [build_dir / value, *(directory / value for directory in library_dirs)]
        resolved = next((candidate.resolve() for candidate in candidates if candidate.is_file()), None)
        if resolved is None:
            raise FileNotFoundError(f"Could not resolve link archive input {token!r}")
        records.append({"order": index, "token": token, "path": str(resolved),
                        "sha256": digest(resolved), "size_bytes": resolved.stat().st_size,
                        "search_candidates_checked": [str(candidate.resolve()) for candidate in candidates]})
    if not records:
        raise ValueError("No static/import library arguments found in frozen link flags")
    return records


def replacement_plan(base: dict[str, Any], new_objects: dict[str, Path]) -> dict[str, Path]:
    old = base.get("production_link_replacements", {})
    expected_names = {"code_059", "module_info", "rt_coro", "rt_gesoft"}
    if set(old) != expected_names:
        raise ValueError("Frozen GAME renderer receipt has an unexpected prior replacement set")
    result: dict[str, Path] = {}
    for name in ("code_059", "module_info", "rt_coro"):
        item = old[name]
        path = Path(item["replacement_path"]).resolve(strict=True)
        if digest(path) != item["replacement_sha256"]:
            raise ValueError(f"Selected corrected-game input changed: {name}")
        result[name + ".obj"] = path
    for name in ("rt_gesoft", "rt_gpu"):
        if name not in new_objects:
            raise ValueError(f"Missing derived renderer object: {name}")
        result[name + ".obj"] = new_objects[name].resolve(strict=True)
    return result


def build_game_link(helper: Any, gc: Any, link_tlog: Path, build_dir: Path,
                    output: Path, linker: Path, env: dict[str, str], base: dict[str, Any],
                    profile_path: Path, source_identity: dict[str, Any],
                    replacements: dict[str, Path]) -> dict[str, Any]:
    lines = helper.read_tlog(link_tlog)
    if len(lines) < 4:
        raise ValueError("Pinned GAME Release link log is incomplete")
    flags = lines[1]
    for option, extension in (("OUT", "exe"), ("PDB", "pdb"), ("IMPLIB", "lib")):
        replacement = f'/{option}:"{output / ("gow-renderer-game-candidate." + extension)}"'
        flags, count = re.subn(rf'(?i)/{option}:"[^"\r\n]+"',
                               lambda _match, value=replacement: value, flags, count=1)
        if count != 1:
            raise ValueError(f"Pinned GAME link flags lack one /{option} output")
    prior_flags = Path(base["candidate_executable"]).parent / "renderer-link.rsp"
    prior_lines = prior_flags.read_text(encoding="utf-8").splitlines()
    if (len(prior_lines) < 2 or digest(prior_flags) != GAME_BASE_LINK_RESPONSE_SHA256 or
            normalized_output_flags(prior_lines[0]) != normalized_output_flags(lines[1])):
        raise ValueError("New GAME link does not preserve the frozen base's flags/library inputs")

    object_lines = list(lines[2:])
    for name, replacement in replacements.items():
        suffix = f"gow_rt.dir\\release\\{name}".lower()
        matches = [i for i, value in enumerate(object_lines)
                   if value.replace("/", "\\").lower().endswith(suffix)]
        if len(matches) != 1:
            raise ValueError(f"Expected one original {name} input, found {len(matches)}")
        object_lines[matches[0]] = f'"{replacement.resolve()}"'

    response = output / "renderer-game-link.rsp"
    response.write_text("\n".join([flags, *object_lines]) + "\n",
                        encoding="utf-8", newline="\n")
    original_inputs = helper.direct_link_inputs(link_tlog, build_dir)
    expected_baseline = base["baseline_direct_link_inputs"]
    actual_keys = {os.path.normcase(str(path.resolve())) for path in original_inputs}
    expected_keys = {os.path.normcase(str(Path(path).resolve())) for path in expected_baseline}
    if len(original_inputs) != 132 or actual_keys != expected_keys:
        raise ValueError("Current frozen link tlog differs from the corrected GAME base's 132 inputs")
    for path in original_inputs:
        expected_hash = next(value for key, value in expected_baseline.items()
                             if os.path.normcase(str(Path(key).resolve())) ==
                             os.path.normcase(str(path.resolve())))
        if digest(path) != expected_hash:
            raise ValueError(f"Frozen direct GAME input changed: {path}")

    replacements_by_name = {name.lower(): path.resolve() for name, path in replacements.items()}
    linked: list[dict[str, str]] = []
    profile_objects = {Path(name).stem.lower() + ".obj"
                       for name in json.loads(profile_path.read_bytes()).get("objects", {})}
    roles = {"code_059.obj": "selected-game-profile",
             "module_info.obj": "selected-game-profile",
             "rt_coro.obj": "selected-corrected-coroutine",
             "rt_gesoft.obj": "through-rectangle-ge-soft-consumer",
             "rt_gpu.obj": "through-rectangle-gpu-consumer"}
    for path in original_inputs:
        actual = replacements_by_name.get(path.name.lower(), path.resolve())
        role = roles.get(path.name.lower(), "frozen-game-link-input")
        if path.name.lower() in profile_objects:
            role = "selected-game-profile"
        linked.append({"path": str(actual), "sha256": digest(actual), "role": role})
    if len(linked) != 132:
        raise ValueError("GAME link closure lost a direct donor input")

    previous_replacements = base["production_link_replacements"]
    base_actual = {os.path.normcase(str(Path(item["baseline_path"]).resolve())):
                   (Path(item["replacement_path"]).resolve(), item["replacement_sha256"])
                   for item in previous_replacements.values()}
    expected_by_key = {os.path.normcase(str(Path(path).resolve())): digest_value
                       for path, digest_value in expected_baseline.items()}
    final_by_baseline: dict[str, tuple[Path, str]] = {}
    for path in original_inputs:
        key = os.path.normcase(str(path.resolve()))
        actual = replacements_by_name.get(path.name.lower(), path.resolve())
        final_by_baseline[key] = (actual, digest(actual))
    changed_from_base: list[str] = []
    for path in original_inputs:
        key = os.path.normcase(str(path.resolve()))
        if key not in expected_by_key:
            raise ValueError(f"Could not find frozen hash for base link input: {path}")
        base_value = base_actual.get(key, (path.resolve(), expected_by_key[key]))
        if final_by_baseline[key] != base_value:
            changed_from_base.append(path.name.lower())
    if sorted(changed_from_base) != ["rt_gesoft.obj", "rt_gpu.obj"]:
        raise ValueError(f"GAME candidate changed unexpected base objects: {sorted(changed_from_base)}")

    verify_link_response(response, linked, build_dir)
    selected_profile = helper.select_profile(response, linked, profile_path, source_identity)
    if not selected_profile:
        raise ValueError("Corrected UCUS98653 profile is absent from the GAME link response")
    libraries = link_library_records(flags, build_dir, env)
    log = gc.run_logged([str(linker), "/MACHINE:X64", "@" + str(response)],
                        cwd=build_dir, env=env, output=output, label="link-renderer-game")
    exe = output / "gow-renderer-game-candidate.exe"
    if not exe.is_file():
        raise FileNotFoundError(f"MSVC did not produce the GAME candidate: {exe}")
    return {"response": sha_record(response), "executable": sha_record(exe),
            "selected_profile": selected_profile, "linked_inputs": linked,
            "linked_input_count": len(linked), "unchanged_from_corrected_base_count": 130,
            "changed_from_corrected_base": sorted(changed_from_base),
            "link_libraries": libraries, "run": log}


def load_and_validate_inputs(args: argparse.Namespace, gc: Any, through: Any,
                             helper: Any) -> tuple[dict[str, Any], Path, Path, dict[str, Any],
                                                  dict[str, str], dict[str, Any]]:
    base_path = args.base_game_receipt.resolve(strict=True)
    if digest(base_path) != GAME_BASE_RECEIPT_SHA256:
        raise ValueError("Frozen corrected GAME renderer receipt changed")
    base = json.loads(base_path.read_bytes())
    if (base.get("schema") != "psprecomp.gow.renderer-candidate.v1" or
            base.get("donor_commit") != PIN or base.get("candidate_executable_sha256") != GAME_BASE_EXE_SHA256):
        raise ValueError("Expected the frozen corrected UCUS98653 GAME renderer candidate")
    base_exe = Path(base["candidate_executable"]).resolve(strict=True)
    if digest(base_exe) != GAME_BASE_EXE_SHA256:
        raise ValueError("Frozen corrected GAME renderer candidate executable changed")
    base_rsp = base_exe.parent / "renderer-link.rsp"
    if digest(base_rsp) != GAME_BASE_LINK_RESPONSE_SHA256:
        raise ValueError("Frozen corrected GAME renderer link response changed")
    previous_replacements = base.get("production_link_replacements", {})
    for name, item in previous_replacements.items():
        if digest(Path(item["baseline_path"]).resolve(strict=True)) != item["baseline_sha256"]:
            raise ValueError(f"Frozen base original link input changed: {name}")
        if digest(Path(item["replacement_path"]).resolve(strict=True)) != item["replacement_sha256"]:
            raise ValueError(f"Frozen base selected replacement changed: {name}")
    if (base["candidate_object_sha256"] != previous_replacements["rt_gesoft"]["replacement_sha256"] or
            digest(Path(base["candidate_source"]).resolve(strict=True)) != base["candidate_source_sha256"]):
        raise ValueError("Frozen base renderer source/object identity is inconsistent")

    source_file = Path(base["source"]).resolve(strict=True)
    source_root = source_file.parent.parent
    if source_file != (source_root / "runtime/rt_gesoft.c").resolve():
        raise ValueError("Frozen GAME base does not point to the pinned donor runtime")
    git = shutil.which("git")
    if not git:
        raise FileNotFoundError("git is required to verify the pinned donor source")
    head = subprocess.run([git, "-C", str(source_root), "rev-parse", "HEAD"],
                          capture_output=True, check=True, text=True).stdout.strip()
    if head != PIN:
        raise ValueError(f"Donor checkout HEAD differs from the frozen source pin: {head}")
    donor_pins = gc.require_pinned_sources(source_root, git)
    vertex_use = subprocess.run([git, "-C", str(source_root), "grep", "-l", "GpuVertex",
                                 PIN, "--", "runtime"], capture_output=True, check=True, text=True)
    prefix = PIN + ":"
    vertex_lines = [line.strip() for line in vertex_use.stdout.splitlines()]
    if any(not line.startswith(prefix) for line in vertex_lines):
        raise ValueError(f"Unexpected git grep output for GpuVertex consumers: {vertex_lines}")
    vertex_consumers = sorted(line[len(prefix):] for line in vertex_lines)
    if vertex_consumers != ["runtime/rt_gesoft.c", "runtime/rt_gpu.c", "runtime/rt_gpu.h"]:
        raise ValueError(f"Unexpected GpuVertex source inventory: {vertex_consumers}")

    build_dir = source_root / "build/cmake_full"
    compile_tlog = build_dir / "gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog"
    link_tlog = build_dir / "gow_rt.dir/Release/gow_rt.tlog/link.command.1.tlog"
    if digest(compile_tlog) != COMPILE_TLOG_SHA256 or digest(link_tlog) != LINK_TLOG_SHA256:
        raise ValueError("Frozen donor compile/link tool logs changed")
    prior_lines = base_rsp.read_text(encoding="utf-8").splitlines()
    if len(prior_lines) < 2 or str(base_exe) not in prior_lines[0]:
        raise ValueError("Frozen base response does not name its recorded GAME executable")
    prior_actual: dict[str, Path] = {}
    for item in previous_replacements.values():
        prior_actual[os.path.normcase(str(Path(item["baseline_path"]).resolve()))] = \
            Path(item["replacement_path"]).resolve(strict=True)
    prior_expected = [prior_actual.get(os.path.normcase(str(Path(path).resolve())),
                                      Path(path).resolve(strict=True))
                      for path in base["baseline_direct_link_inputs"]]
    prior_response_paths = response_paths(prior_lines[0], prior_lines[1:], build_dir)
    if {os.path.normcase(str(path)) for path in prior_expected} != {
            os.path.normcase(str(path)) for path in prior_response_paths}:
        raise ValueError("Frozen corrected GAME response differs from its recorded 132-input closure")

    profile_path = Path(base["profile_receipt"]).resolve(strict=True)
    if digest(profile_path) != GAME_PROFILE_RECEIPT_SHA256 or \
            base.get("profile_receipt_sha256") != GAME_PROFILE_RECEIPT_SHA256:
        raise ValueError("Selected UCUS98653 game profile receipt changed")
    profile = json.loads(profile_path.read_bytes())
    if profile.get("pin") != PIN or profile.get("game_id") != "UCUS98653":
        raise ValueError("Selected profile does not match the pinned donor/game")
    for name, expected in profile.get("objects", {}).items():
        object_path = profile_path.parent / (Path(name).stem + ".obj")
        if digest(object_path) != expected:
            raise ValueError(f"Selected game profile object changed: {name}")
    for item in base.get("selected_game_profile_objects", {}).values():
        if digest(Path(item["path"]).resolve(strict=True)) != item["sha256"]:
            raise ValueError("Selected game profile object differs from the frozen base receipt")
    coroutine = base["selected_coroutine_object"]
    if digest(Path(coroutine["object"]).resolve(strict=True)) != coroutine["object_sha256"]:
        raise ValueError("Selected corrected coroutine object changed")
    if digest(Path(coroutine["source"]).resolve(strict=True)) != coroutine["source_sha256"]:
        raise ValueError("Selected corrected coroutine source changed")
    if digest(Path(coroutine["source_receipt"]).resolve(strict=True)) != base["coroutine_receipt_sha256"]:
        raise ValueError("Selected corrected coroutine source receipt changed")

    packet_path = args.packet_comparison_receipt.resolve(strict=True)
    if digest(packet_path) != PACKET_BASE_RECEIPT_SHA256:
        raise ValueError("Frozen packet comparison receipt changed")
    packet, packet_source, _packet_build, packet_donor_pins = through.load_and_validate_base(packet_path, gc)
    if packet_source.resolve() != source_root.resolve() or packet_donor_pins != donor_pins:
        raise ValueError("GAME and packet candidates do not share the pinned donor source inputs")
    return base, source_root, build_dir, profile, donor_pins, {
        "path": str(packet_path), "sha256": digest(packet_path),
        "source_base": packet, "source_root": packet_source,
        "vertex_abi_consumers": vertex_consumers}


def build(args: argparse.Namespace, output: Path) -> dict[str, Any]:
    here = Path(__file__).resolve().parent
    if str(here) not in sys.path:
        sys.path.insert(0, str(here))
    import gpu_contract as gc
    import gpu_through_rect as through
    helper = gc.import_build_tools()
    if gc.PIN != PIN or digest(Path(gc.__file__).resolve()) != "88e81b2f1ce8752c90fc3f5a95675e5c219886de5b81849309eea1811cf4db54":
        raise ValueError("Pinned donor build helper changed")
    if digest(Path(helper.__file__).resolve()) != BUILD_TOOL_HELPER_SHA256:
        raise ValueError("Pinned compiler/link helper changed")
    if digest(Path(through.__file__).resolve()) != "da224e6de59384c04eb91778ed19b26c2e8f1693c06729b4406a525cbc6b825c":
        raise ValueError("Public through-rectangle derivation changed")
    if through.BASE_RECEIPT_SHA256 != PACKET_BASE_RECEIPT_SHA256:
        raise ValueError("Public derivation no longer names the frozen packet comparison build")
    base, source_root, build_dir, profile, donor_pins, packet_info = load_and_validate_inputs(
        args, gc, through, helper)
    packet_base = packet_info["source_base"]
    runtime = source_root / "runtime"

    environment_root = output / "environment"
    env = gc.make_environment(environment_root)
    for name in ("TEMP", "TMP", "TMPDIR", "APPDATA", "LOCALAPPDATA", "USERPROFILE", "HOME",
                 "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "PYTHONPYCACHEPREFIX"):
        os.environ[name] = env[name]
    vcpkg = args.vcpkg_root.resolve(strict=True) if args.vcpkg_root else DEFAULT_VCPKG
    env["VCPKG_ROOT"] = str(vcpkg)
    toolchain_dir = environment_root / "toolchain"
    toolchain_dir.mkdir(parents=True)
    initialized_env, cl, linker = helper.vs_environment(toolchain_dir, env.copy())
    base_cl = Path(base["candidate_compile_command"][0]).resolve(strict=True)
    base_linker = Path(base["candidate_link_command"][0]).resolve(strict=True)
    if (os.path.normcase(str(cl.resolve())) != os.path.normcase(str(base_cl)) or
            os.path.normcase(str(linker.resolve())) != os.path.normcase(str(base_linker))):
        raise ValueError("Current MSVC tools differ from the frozen GAME renderer toolchain")

    vulkan_dxc = args.vulkan_dxc.resolve(strict=True)
    windows_dxc = args.windows_dxc.resolve(strict=True)
    if (digest(vulkan_dxc) != through.VULKAN_DXC_SHA256 or
            digest(windows_dxc) != through.WINDOWS_DXC_SHA256):
        raise ValueError("Pinned DXC tool hash changed")
    initialized_env["VULKAN_SDK"] = str(vulkan_dxc.parent.parent)

    runtime_out = output / "runtime"
    runtime_out.mkdir()
    shader_source_dir = runtime_out / "shaders"
    shader_source_dir.mkdir()
    verification_dir = output / "functional-equivalence"
    packet_out = verification_dir / "packet-derived"
    packet_out.mkdir(parents=True)
    (packet_out / "shaders").mkdir()
    for name in ("rt_gpu.h", "gpu_shaders.h"):
        shutil.copyfile(runtime / name, runtime_out / name)
        shutil.copyfile(runtime / name, packet_out / name)

    header = through.derive_vertex_header(runtime / "rt_gpu.h", runtime_out)
    gesoft = through.derive_gesoft(runtime / "rt_gesoft.c", runtime_out, "exact")
    gpu = through.derive_gpu(runtime / "rt_gpu.c", runtime_out, "exact")
    hook = remove_packet_counter_hook(gpu)
    shader = through.derive_shader(runtime / "shaders/ge.hlsl", shader_source_dir, "exact")

    packet_sources = packet_base["private_derived_sources"]
    packet_header = through.derive_vertex_header(runtime / "rt_gpu.h", packet_out)
    packet_gesoft = through.derive_gesoft(Path(packet_sources["gesoft"]["path"]), packet_out, "exact")
    packet_gpu = through.derive_gpu(Path(packet_sources["gpu"]["path"]), packet_out, "exact")
    remove_packet_counter_hook(packet_gpu, require_clean=False)
    packet_shader = through.derive_shader(runtime / "shaders/ge.hlsl", packet_out / "shaders", "exact")
    functional_equivalence = compare_functional_patch(
        {"header": header, "gesoft": gesoft, "gpu": gpu, "shader": shader},
        {"header": packet_header, "gesoft": packet_gesoft, "gpu": packet_gpu, "shader": packet_shader})

    shader_binary_dir = output / "shaders"
    shader_binary_dir.mkdir()
    shader_compiles: list[dict[str, Any]] = []
    for entry, profile_name, stem in (("vs_main", "vs_6_0", "ge_vs"),
                                      ("fs_main", "ps_6_0", "ge_fs")):
        for flavor, dxc, spirv in (("spirv", vulkan_dxc, True), ("dxil", windows_dxc, False)):
            shader_compiles.append(through.compile_shader(
                dxc, shader, entry, profile_name, spirv,
                shader_binary_dir / f"{stem}.{flavor}.bin", initialized_env,
                output, f"{stem}-{flavor}"))
    shader_header = (runtime_out / "gpu_shaders.h").read_text(encoding="utf-8")
    for stem in ("ge_vs", "ge_fs"):
        for flavor in ("spirv", "dxil"):
            binary = (shader_binary_dir / f"{stem}.{flavor}.bin").read_bytes()
            shader_header = through.replace_shader_array(shader_header, f"{stem}_{flavor}", binary)
    (runtime_out / "gpu_shaders.h").write_text(shader_header, encoding="utf-8", newline="\n")

    objects_dir = output / "objects"
    objects_dir.mkdir()
    compile_tlog = build_dir / "gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog"
    link_tlog = build_dir / "gow_rt.dir/Release/gow_rt.tlog/link.command.1.tlog"
    compiled = {}
    for original, derived, stem in ((runtime / "rt_gesoft.c", gesoft, "rt_gesoft_through_rect_game"),
                                    (runtime / "rt_gpu.c", gpu, "rt_gpu_through_rect_game")):
        compiled[Path(original).stem] = gc.compile_object(
            helper, compile_tlog, original, derived, objects_dir, stem, cl, initialized_env, build_dir)
    replacements = replacement_plan(base, {
        "rt_gesoft": Path(compiled["rt_gesoft"]["object"]),
        "rt_gpu": Path(compiled["rt_gpu"]["object"]),
    })
    linked = build_game_link(helper, gc, link_tlog, build_dir, output, linker,
                             initialized_env, base, Path(base["profile_receipt"]).resolve(strict=True),
                             profile["prepared_identity"], replacements)
    preserved_roles = {}
    for name in ("rt_main.obj", "rt_core.obj"):
        matches = [item for item in linked["linked_inputs"]
                   if Path(item["path"]).name.lower() == name]
        if len(matches) != 1:
            raise ValueError(f"Expected one retained game object {name}")
        preserved_roles[name] = matches[0]
    preserved_roles["aot_code_objects"] = [item for item in linked["linked_inputs"]
                                             if re.fullmatch(r"code_[0-9]{3}\.obj",
                                                             Path(item["path"]).name.lower())]
    if len(preserved_roles["aot_code_objects"]) != 107:
        raise ValueError("GAME link closure does not retain the complete 107-object AOT set")
    linked["preserved_game_objects"] = preserved_roles
    post_build_donor_pins = gc.require_pinned_sources(source_root, shutil.which("git"))
    if post_build_donor_pins != donor_pins:
        raise ValueError("Donor runtime sources changed while preparing the GAME candidate")

    source_records = {
        name: {"path": str((source_root / name).resolve()), "sha256": sha}
        for name, sha in donor_pins.items()}
    derived_records = {name: sha_record(path) for name, path in {
        "vertex_header": header, "gesoft": gesoft, "gpu": gpu,
        "shader": shader, "embedded_shader_header": runtime_out / "gpu_shaders.h",
        "packet_comparison_gesoft": packet_gesoft, "packet_comparison_gpu": packet_gpu,
        "packet_comparison_header": packet_header, "packet_comparison_shader": packet_shader}.items()}
    source_files = {
        "game_builder": sha_record(Path(__file__)),
        "public_through_rect_derivation": sha_record(Path(through.__file__)),
        "packet_contract_builder_dependency": sha_record(Path(gc.__file__)),
        "build_tool_helper": sha_record(Path(helper.__file__)),
        "base_game_receipt": sha_record(args.base_game_receipt),
        "packet_comparison_receipt": sha_record(args.packet_comparison_receipt),
        "profile_receipt": sha_record(Path(base["profile_receipt"])),
        "packet_comparison_source_inputs": {
            name: {"path": item["path"], "sha256": item["sha256"]}
            for name, item in packet_info["source_base"]["private_derived_sources"].items()
            if name in {"gesoft", "gpu"}},
        "donor_source_pins": source_records,
    }
    return {
        "schema": "psprecomp.gow.gpu-renderer-game-candidate.v1",
        "status": "built-not-executed",
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "candidate_kind": "actual-game-renderer-link",
        "donor_commit": PIN,
        "scope": {
            "binary_executed": False,
            "gpu_device_initialized": False,
            "game_launched": False,
            "claims": [
                "source-pinned GAME executable compiled and linked with the through-rectangle renderer candidate",
                "same rectangle metadata, exact-dimension fallback, and linear six-vertex grouping logic as the public packet derivation",
                "the packet-only analytic draw counter was removed; no packet guard hooks or success/no-op stubs are linked",
                "the preserved game main still offers --renderer soft|gpu|both; runtime selection and default behavior were not executed or qualified",
                "not a runtime, game-correctness, performance, or renderer-default qualification",
            ],
        },
        "source_files": source_files,
        "functional_source_equivalence": functional_equivalence,
        "packet_counter_hook_removal": hook,
        "derived_sources": derived_records,
        "shader_compiles": shader_compiles,
        "toolchain": {
            "compiler": str(cl.resolve()), "linker": str(linker.resolve()),
            "vulkan_dxc": sha_record(vulkan_dxc), "windows_dxc": sha_record(windows_dxc),
            "vcpkg_root": str(vcpkg),
            "scratch_environment": {name: env[name] for name in (
                "TEMP", "TMP", "TMPDIR", "APPDATA", "LOCALAPPDATA", "USERPROFILE", "HOME",
                "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "PYTHONPYCACHEPREFIX")},
            "compile_tlog": sha_record(compile_tlog), "link_tlog": sha_record(link_tlog),
        },
        "game_base": {
            "receipt": sha_record(args.base_game_receipt),
            "candidate_executable": sha_record(Path(base["candidate_executable"])),
            "previous_link_response": sha_record(Path(base["candidate_executable"]).parent / "renderer-link.rsp"),
            "previous_base_named_archive_hashes_available": False,
            "archive_provenance_limit": "the corrected base receipt did not hash named static/import libraries; this candidate re-resolves the identical frozen link flag tokens in the pinned local tool environment and records every resolved path and hash below",
            "baseline_executable_sha256": base["baseline_executable_sha256"],
            "image_sha256": base["image_sha256"],
            "profile_receipt": sha_record(Path(base["profile_receipt"])),
            "selected_game_profile_objects": base["selected_game_profile_objects"],
            "selected_corrected_coroutine": base["selected_coroutine_object"],
            "base_replacements_preserved": {
                name: item for name, item in base["production_link_replacements"].items()
                if name in {"code_059", "module_info", "rt_coro"}},
            "main_core_and_aot_inputs": "rt_main/rt_core and 106 AOT code objects are baseline-hash-identical; code_059 remains the selected corrected profile object; all are retained in the link closure",
            "vertex_abi_consumers": packet_info["vertex_abi_consumers"],
            "direct_input_count": 132,
        },
        "compiled_objects": compiled,
        "build": linked,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-game-receipt", type=Path, default=DEFAULT_GAME_BASE)
    parser.add_argument("--packet-comparison-receipt", type=Path, default=DEFAULT_PACKET_BASE)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--vulkan-dxc", type=Path, default=VULKAN_DXC_DEFAULT)
    parser.add_argument("--windows-dxc", type=Path, default=WINDOWS_DXC_DEFAULT)
    parser.add_argument("--vcpkg-root", type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() != "G:":
        parser.error("Generated GAME candidate output must remain on G:")
    if output.exists():
        parser.error(f"Refusing to overwrite existing output: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.mkdir()
    try:
        receipt = build(args, output)
        write_json(output / "receipt.json", receipt)
        print(json.dumps({"status": receipt["status"], "schema": receipt["schema"],
                          "output": str(output),
                          "executable": receipt["build"]["executable"]["path"],
                          "executable_sha256": receipt["build"]["executable"]["sha256"],
                          "linked_input_count": receipt["build"]["linked_input_count"]},
                         sort_keys=True))
        return 0
    except Exception as exc:
        write_json(output / "error.json", {"status": "error", "error_type": type(exc).__name__,
                                           "error": str(exc)})
        print(f"ERROR: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
