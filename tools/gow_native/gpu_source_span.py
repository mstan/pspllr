#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build/run the bounded GPU RTT packet with a final full source-span dump.

The build derives only the partial RTT adapter from its frozen through-rect
build. The optional run command delegates packet execution to the existing
run_gpu_contract.py and adds exact full-span source and destination compares.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from datetime import datetime, timezone
from typing import Any

sys.dont_write_bytecode = True

TASK_ROOT = Path(r"G:\Temp\Codex\psprecomp\gpu-source-span-20261023")
BASE_RECEIPT = Path(r"G:\Temp\Codex\psprecomp\gpu-sprite-public\public-exact-root-02\receipt.json")
BASE_RECEIPT_SHA256 = "ad16a63b8c4df48feb3ff9d21818e607b63b12e5c0834eb81cacb44a38348067"
DONOR_PIN = "ef886b037bf936921835f563e03008dea87dfa3e"
PARTIAL_CASE = "cpu-write-rtt-partial-preserve"
SPAN_BYTES = 512 * 512 * 4
GPU_CONTRACT_PY_SHA256 = "88e81b2f1ce8752c90fc3f5a95675e5c219886de5b81849309eea1811cf4db54"
GPU_THROUGH_RECT_PY_SHA256 = "da224e6de59384c04eb91778ed19b26c2e8f1693c06729b4406a525cbc6b825c"
GPU_PARTIAL_C_SHA256 = "f90075a9da6caa418b93d952884234c5a7bb80abde52b56a5e2338b1f0717e8a"
RUN_GPU_CONTRACT_PY_SHA256 = "f70313f7b242dd22b1815d30f4445130abddd16a5e2e28ca46bb35e3024e35f8"
PARTIAL_REFERENCE_PY_SHA256 = "66bb05094796a94b2de448c019f0a212df771827e92505641476a1f5029321a9"
PARTIAL_REFERENCE_JAVA_SHA256 = "e70fdc7ebcadf211fd69e651ebfd525d5ca1dc8ab154970980b0bc407246e258"
BASE_ADAPTER_SHA256 = "125a888485f4bbc0581b0e7fe7ac43129303f959c4500f1072ded735bb879696"
BASE_ADAPTER_OBJECT_SHA256 = "5df0dc81fbf177650f40b2f1390b5a13e8d2542fd5b7ce0d47e7f407532ca4a0"
ANCHOR = (
    "    rt_gpu_sync_span(FB_SOURCE, BACKEND_TARGET_SPAN_BYTES);\n"
    "    rt_gpu_sync_span(FB_DEST, BACKEND_TARGET_SPAN_BYTES);\n"
    "    uint32_t output_words[FB_WIDTH_WORDS * FB_HEIGHT];"
)
INJECTION = (
    "    rt_gpu_sync_span(FB_SOURCE, BACKEND_TARGET_SPAN_BYTES);\n"
    "    rt_gpu_sync_span(FB_DEST, BACKEND_TARGET_SPAN_BYTES);\n"
    "    /* Dump only after the existing final syncs; do not add an intermediate readback. */\n"
    "    char source_span_path[4096];\n"
    "    int source_span_path_length = snprintf(source_span_path, sizeof(source_span_path),\n"
    "                                           \"%s.source-span.bin\", raw_path);\n"
    "    int source_span_dump_ok = source_span_path_length > 0 &&\n"
    "                              (size_t)source_span_path_length < sizeof(source_span_path);\n"
    "    FILE *source_span_file = NULL;\n"
    "    if (source_span_dump_ok) {\n"
    "        source_span_file = fopen(source_span_path, \"wb\");\n"
    "        source_span_dump_ok = source_span_file &&\n"
    "            fwrite(rt_ptr(FB_SOURCE), 1u, BACKEND_TARGET_SPAN_BYTES, source_span_file) ==\n"
    "                BACKEND_TARGET_SPAN_BYTES;\n"
    "        if (source_span_file)\n"
    "            source_span_dump_ok = fclose(source_span_file) == 0 && source_span_dump_ok;\n"
    "    }\n"
    "    uint32_t output_words[FB_WIDTH_WORDS * FB_HEIGHT];"
)


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def digest_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def write_json(path: Path, value: Any) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8", newline="\n")


def load_tools() -> tuple[Any, Path]:
    tools = Path(__file__).resolve().parent
    if str(tools) not in sys.path:
        sys.path.insert(0, str(tools))
    import gpu_contract as gc
    return gc, tools


def require_digest(path: Path, expected: str, label: str) -> None:
    actual = digest(path)
    if actual != expected:
        raise ValueError(f"{label} hash mismatch: {path}; expected {expected}, got {actual}")


def norm(path: Path) -> str:
    return os.path.normcase(str(path.resolve()))


def compare_span(expected: bytes, observed: bytes) -> dict[str, Any]:
    first = next((i for i, (left, right) in enumerate(zip(expected, observed)) if left != right), None)
    if first is None and len(expected) != len(observed):
        first = min(len(expected), len(observed))
    return {
        "matched": expected == observed and len(expected) == SPAN_BYTES,
        "expected_bytes": len(expected), "observed_bytes": len(observed),
        "expected_sha256": digest_bytes(expected), "observed_sha256": digest_bytes(observed),
        "first_difference_offset": first,
        "expected_span_size_bytes": SPAN_BYTES,
    }


def validate_reference(gc: Any, ref_receipt_path: Path, adapter_source: Path) -> tuple[dict[str, Any], dict[str, Path]]:
    reference = gc.validate_partial_rtt_reference(ref_receipt_path, adapter_source)
    spans = {item["name"]: Path(item["path"]).resolve(strict=True)
             for item in reference["raw_spans"]}
    needed = {"source-texture-after-cpu-and-second-list.bin", "destination-after-second-list.bin"}
    if len(spans) != len(reference["raw_spans"]) or not needed.issubset(spans):
        raise ValueError("Independent partial-write reference lacks final full source/destination spans")
    for name in needed:
        if spans[name].stat().st_size != SPAN_BYTES:
            raise ValueError(f"Independent reference span has the wrong size: {name}")
    return reference, spans


def comparator_self_test(source_reference: Path) -> dict[str, Any]:
    expected = source_reference.read_bytes()
    positive = compare_span(expected, expected)
    if not positive["matched"]:
        raise ValueError("Source-span comparator rejected identical reference bytes")
    mutant = bytearray(expected)
    mutation_offset = 0
    mutant[mutation_offset] ^= 1
    negative = compare_span(expected, bytes(mutant))
    if negative["matched"] or negative["first_difference_offset"] != mutation_offset:
        raise ValueError("Source-span comparator failed to reject a one-byte mutation")
    return {
        "scope": "offline comparator logic only; no GPU candidate output was read",
        "positive_fixture_self_comparison": positive,
        "mutated_source_byte_rejection": {
            "rejected": True, "offset": mutation_offset,
            "expected_sha256": digest_bytes(expected),
            "mutant_sha256": digest_bytes(bytes(mutant)),
            "comparison": negative,
        },
    }


def parse_response_inputs(text: str, build_dir: Path) -> list[Path]:
    lines = text.splitlines()
    if len(lines) < 2:
        raise ValueError("Frozen link response is incomplete")
    tokens: list[str] = []
    tokens.extend(match.group(1) for match in re.finditer(
        r'(?i)"([^"\r\n]+\.(?:obj|res))"', lines[0]))
    tokens.extend(match.group(1) for match in re.finditer(
        r'(?i)(?:^|\s)([^"\s]+\.(?:obj|res))(?=\s|$)', lines[0]))
    for line in lines[1:]:
        value = line.strip().strip('"')
        if Path(value).suffix.lower() not in {".obj", ".res"}:
            raise ValueError(f"Unexpected non-object link response row: {line}")
        tokens.append(value)
    result = []
    for value in tokens:
        path = Path(value)
        if not path.is_absolute():
            path = build_dir / path
        result.append(path.resolve(strict=True))
    if len(result) != len({norm(path) for path in result}):
        raise ValueError("Frozen response contains duplicate object/resource paths")
    return result


def validate_single_object_replacement(base: dict[str, Any], receipt: dict[str, Any]) -> None:
    old_items = base["build"]["linked_inputs"]
    new_items = receipt["build"]["linked_inputs"]
    old_map = {norm(Path(item["path"])): (item["sha256"], item["role"]) for item in old_items}
    new_map = {norm(Path(item["path"])): (item["sha256"], item["role"]) for item in new_items}
    old_path = norm(Path(base["rtt_selection"]["selected_adapter_object"]["object"]))
    new_path = norm(Path(receipt["rtt_selection"]["selected_adapter_object"]["object"]))
    if (len(old_map) != len(old_items) or len(new_map) != len(new_items) or
            old_path not in old_map or new_path not in new_map or old_path == new_path):
        raise ValueError("Base/new packet receipts do not bind unique old and derived adapter inputs")
    expected_paths = (set(old_map) - {old_path}) | {new_path}
    if set(new_map) != expected_paths:
        raise ValueError("Source-span build changed the frozen packet link-input path set beyond one adapter")
    for path in set(old_map) - {old_path}:
        if old_map[path] != new_map[path]:
            raise ValueError("Source-span build changed a non-adapter link input or role")
    selected = receipt["rtt_selection"]["selected_adapter_object"]
    if new_map[new_path][0] != selected["object_sha256"]:
        raise ValueError("Selected source-span adapter object is not the object in the link closure")


def validate_base(base_path: Path, gc: Any, tools: Path) -> tuple[dict[str, Any], Path, Path, Path, dict[str, Path]]:
    if base_path.drive.upper() != "G:":
        raise ValueError("Frozen exact packet receipt must remain on G:")
    require_digest(base_path, BASE_RECEIPT_SHA256, "Frozen public exact packet receipt")
    base = json.loads(base_path.read_bytes())
    if (base.get("schema") != "psprecomp.gow.gpu-contract-build.v1" or
            base.get("status") != "built-unexecuted" or base.get("pin") != DONOR_PIN):
        raise ValueError("Expected the frozen built, unexecuted GoW exact packet receipt")
    source = Path(base["source"]).resolve(strict=True)
    build_dir = source / "build/cmake_full"
    profile_path = Path(base["profile_receipt"]["path"]).resolve(strict=True)
    adaptation_path = Path(base["adaptation_receipt"]["path"]).resolve(strict=True)
    if (base.get("source_identity", {}).get("head") != DONOR_PIN or
            digest(profile_path) != base["profile_receipt"]["sha256"] or
            digest(adaptation_path) != base["adaptation_receipt"]["sha256"]):
        raise ValueError("Frozen donor/profile/adaptation identities differ")
    helper = gc.import_build_tools()
    git = shutil_which_git()
    source_identity = helper.require_prepared_donor(source, git, adaptation_path)
    if source_identity != base["source_identity"]:
        raise ValueError("Prepared donor source identity differs from the frozen packet receipt")
    pinned_sources = gc.require_pinned_sources(source, git)

    for relative, expected in (("gpu_contract.py", GPU_CONTRACT_PY_SHA256),
                               ("gpu_through_rect.py", GPU_THROUGH_RECT_PY_SHA256),
                               ("gpu_contract_partial.c", GPU_PARTIAL_C_SHA256),
                               ("run_gpu_contract.py", RUN_GPU_CONTRACT_PY_SHA256),
                               ("../pspref/ge/run_partial_reference.py", PARTIAL_REFERENCE_PY_SHA256),
                               ("../pspref/ge/GeRttPartialPreserveFixture.java", PARTIAL_REFERENCE_JAVA_SHA256)):
        path = (tools / relative).resolve(strict=True)
        require_digest(path, expected, f"Frozen helper {relative}")

    selected = base.get("rtt_selection", {})
    if selected.get("case") != PARTIAL_CASE:
        raise ValueError("Frozen build is not the partial-write RTT packet selection")
    adapter_source = Path(selected["selected_adapter_source"]["path"]).resolve(strict=True)
    adapter_object = Path(selected["selected_adapter_object"]["object"]).resolve(strict=True)
    require_digest(adapter_source, BASE_ADAPTER_SHA256, "Frozen through-rect partial adapter")
    require_digest(adapter_object, BASE_ADAPTER_OBJECT_SHA256, "Frozen through-rect partial object")
    if digest(adapter_source) != selected["selected_adapter_source"]["sha256"]:
        raise ValueError("Frozen partial adapter source receipt does not match bytes")
    if digest(adapter_object) != selected["selected_adapter_object"]["object_sha256"]:
        raise ValueError("Frozen partial adapter object receipt does not match bytes")

    reference_path = Path(selected["software_reference_receipt"]["path"]).resolve(strict=True)
    if digest(reference_path) != selected["software_reference_receipt"]["sha256"]:
        raise ValueError("Pinned independent partial software GE receipt changed")
    _reference, spans = validate_reference(gc, reference_path, tools / "gpu_contract_partial.c")
    build = base.get("build", {})
    response = Path(build.get("response", "")).resolve(strict=True)
    executable = Path(build.get("executable", "")).resolve(strict=True)
    if (digest(response) != build.get("response_sha256") or
            digest(executable) != build.get("executable_sha256")):
        raise ValueError("Frozen executable/link response changed")
    if digest(build_dir / "gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog") != base["toolchain"]["compile_tlog"]["sha256"]:
        raise ValueError("Frozen compile tlog changed")
    if digest(build_dir / "gow_rt.dir/Release/gow_rt.tlog/link.command.1.tlog") != base["toolchain"]["link_tlog"]["sha256"]:
        raise ValueError("Frozen link tlog changed")
    linked_inputs = build.get("linked_inputs", [])
    if len(linked_inputs) != 134 or len({norm(Path(item["path"])) for item in linked_inputs}) != len(linked_inputs):
        raise ValueError("Frozen packet link closure is not the exact 134-input response")
    for item in linked_inputs:
        require_digest(Path(item["path"]).resolve(strict=True), item["sha256"], "Frozen linked input")
    matches = [item for item in linked_inputs if norm(Path(item["path"])) == norm(adapter_object)]
    if len(matches) != 1 or matches[0]["sha256"] != BASE_ADAPTER_OBJECT_SHA256:
        raise ValueError("Frozen partial adapter object is not uniquely linked")
    response_inputs = parse_response_inputs(response.read_text(encoding="utf-8"), build_dir)
    if {norm(path) for path in response_inputs} != {norm(Path(item["path"])) for item in linked_inputs}:
        raise ValueError("Frozen response rows do not match the hashed linked-input closure")

    profile = json.loads(profile_path.read_bytes())
    selected_profile = build.get("selected_profile", {})
    if (selected_profile.get("path") != str(profile_path) or
            selected_profile.get("sha256") != digest(profile_path) or
            selected_profile.get("game_id") != "UCUS98653"):
        raise ValueError("Frozen executable did not select the corrected UCUS98653 profile")
    for name, expected_hash in profile.get("objects", {}).items():
        object_path = (profile_path.parent / (Path(name).stem + ".obj")).resolve(strict=True)
        require_digest(object_path, expected_hash, f"Selected profile object {name}")
        if sum(norm(Path(item["path"])) == norm(object_path) and item["sha256"] == expected_hash
               for item in linked_inputs) != 1:
            raise ValueError(f"Corrected profile object is not uniquely linked: {name}")
    image = Path(base["runtime_image"]["path"]).resolve(strict=True)
    require_digest(image, base["runtime_image"]["sha256"], "Selected runtime image")
    return base, source, build_dir, profile_path, spans


def shutil_which_git() -> str:
    import shutil
    result = shutil.which("git")
    if not result:
        raise FileNotFoundError("git.exe is required to verify pinned donor sources")
    return result


def derive_adapter_text(text: str) -> str:
    if text.count(ANCHOR) != 1:
        raise ValueError("Frozen partial adapter lost the unique post-sync capture anchor")
    original = text
    text = text.replace(ANCHOR, INJECTION, 1)
    report_anchor = "    int report_ok = raw_ok && write_json(report_path,"
    if text.count(report_anchor) != 1:
        raise ValueError("Frozen partial adapter lost the unique report success guard")
    guarded_anchor = "    int report_ok = raw_ok && source_span_dump_ok && write_json(report_path,"
    text = text.replace(report_anchor, guarded_anchor, 1)
    if (text.count("int source_span_dump_ok =") != 1 or
            text.count("raw_ok && source_span_dump_ok") != 1):
        raise ValueError("Derived source-span write guard is incomplete or duplicated")
    round_trip = text.replace(INJECTION, ANCHOR, 1).replace(guarded_anchor, report_anchor, 1)
    if round_trip != original:
        raise ValueError("Source-span derivation changed bytes outside the two exact capture anchors")
    return text


def derive_adapter(source: Path, output: Path) -> Path:
    text = derive_adapter_text(source.read_text(encoding="utf-8"))
    path = output / "gpu_contract_through_rect_partial_source_span.c"
    path.write_text(text, encoding="utf-8", newline="\n")
    return path


def update_link_response(base: dict[str, Any], build_dir: Path, new_object: Path,
                         output: Path) -> tuple[Path, list[dict[str, str]]]:
    old_obj = Path(base["rtt_selection"]["selected_adapter_object"]["object"]).resolve(strict=True)
    old_text = Path(base["build"]["response"]).read_text(encoding="utf-8")
    lines = old_text.splitlines()
    response_inputs = parse_response_inputs(old_text, build_dir)
    object_matches = [i for i, line in enumerate(lines) if i and
                      norm(build_dir / Path(line.strip().strip('"'))) == norm(old_obj)]
    if len(object_matches) != 1:
        raise ValueError("Expected exactly one old partial adapter in frozen response")
    lines[object_matches[0]] = f'"{new_object.resolve()}"'
    first = lines[0]
    for option, extension in (("OUT", "exe"), ("PDB", "pdb"), ("IMPLIB", "lib")):
        value = f'/{option}:"{output / ("gow-gpu-contract-source-span." + extension)}"'
        first, count = re.subn(rf'(?i)/{option}:"[^"]+"', lambda _m, v=value: v,
                               first, count=1)
        if count != 1:
            raise ValueError(f"Frozen linker flags lack one /{option} path")
    if re.search(r"(?i)/(?:OUT|PDB|IMPLIB):\"[^\"]+\"", first) is None:
        raise ValueError("Rewritten linker output flags are incomplete")
    response = output / "gpu-source-span-link.rsp"
    lines[0] = first
    response.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    expected = []
    for item in base["build"]["linked_inputs"]:
        path = Path(item["path"]).resolve()
        if norm(path) == norm(old_obj):
            expected.append({"path": str(new_object.resolve()), "sha256": digest(new_object),
                             "role": item["role"]})
        else:
            expected.append(copy.deepcopy(item))
    actual = parse_response_inputs(response.read_text(encoding="utf-8"), build_dir)
    if {norm(path) for path in actual} != {norm(Path(item["path"])) for item in expected}:
        raise ValueError("Derived linker response changed inputs beyond the one adapter object")
    return response, expected


def build(args: argparse.Namespace, output: Path) -> dict[str, Any]:
    gc, tools = load_tools()
    base_path = args.base_receipt.resolve(strict=True)
    base, source, build_dir, profile_path, spans = validate_base(base_path, gc, tools)
    base_build = base["build"]
    helper = gc.import_build_tools()
    env_root = output / "toolchain"
    env = gc.make_environment(env_root)
    initialized_env, cl, linker = helper.vs_environment(env_root, env.copy())
    if (norm(cl) != norm(Path(base["toolchain"]["compiler"])) or
            norm(linker) != norm(Path(base["toolchain"]["linker"]))):
        raise ValueError("Current MSVC tools differ from the frozen packet build")
    derived = derive_adapter(Path(base["rtt_selection"]["selected_adapter_source"]["path"]), output)
    compile_tlog = Path(base["toolchain"]["compile_tlog"]["path"]).resolve(strict=True)
    compiled = gc.compile_object(helper, compile_tlog, source / "runtime/rt_core.c", derived,
                                 output, "gpu_contract_source_span", cl, initialized_env, build_dir)
    new_object = Path(compiled["object"]).resolve(strict=True)
    response, linked_inputs = update_link_response(base, build_dir, new_object, output)
    link_log = gc.run_logged([str(linker), "/MACHINE:X64", "@" + str(response)],
                             cwd=build_dir, env=initialized_env, output=output,
                             label="link-gpu-source-span", timeout=240)
    executable = output / "gow-gpu-contract-source-span.exe"
    if not executable.is_file():
        raise FileNotFoundError("Source-span GPU contract link produced no executable")
    expected_reference = spans["source-texture-after-cpu-and-second-list.bin"]
    comparison_test = comparator_self_test(expected_reference)
    receipt = copy.deepcopy(base)
    receipt["created_utc"] = datetime.now(timezone.utc).isoformat()
    receipt["scope"]["binary_execution"] = False
    receipt["scope"]["gpu_device_initialized"] = False
    receipt["scope"]["claims"] = [
        "one partial RTT adapter object rebuilt and linked against the exact frozen packet closure",
        "source span is copied to a file only after the existing two final rt_gpu_sync_span calls",
        "build did not execute the GPU candidate or initialize a GPU device",
        "runtime full-span comparison is available but remains unrun",
    ]
    receipt["build"] = {
        "response": str(response.resolve()), "response_sha256": digest(response),
        "executable": str(executable.resolve()), "executable_sha256": digest(executable),
        "selected_profile": copy.deepcopy(base_build["selected_profile"]),
        "linked_inputs": linked_inputs, "run": link_log,
    }
    receipt["compiled_objects"]["gpu_contract_through_rect_partial"] = compiled
    receipt["through_rect_selection"]["compiled_objects"]["gpu_contract_through_rect_partial"] = compiled
    receipt["tracked_adapters"]["gpu_contract_c"] = {
        "derived_from": str(tools / "gpu_contract_partial.c"),
        "derived_from_sha256": digest(tools / "gpu_contract_partial.c"),
        "path": str(derived.resolve()), "sha256": digest(derived),
    }
    receipt["private_derived_sources"]["gpu_contract_source_span"] = {
        "path": str(derived.resolve()), "sha256": digest(derived),
    }
    receipt["through_rect_selection"]["source_span_capture"] = {
        "schema": "psprecomp.gow.gpu-source-span-capture.v1",
        "raw_file_suffix": ".source-span.bin",
        "bytes": SPAN_BYTES,
        "capture_point": "after the preexisting source and destination rt_gpu_sync_span calls, before memory scan and output-file serialization",
        "extra_rt_gpu_sync_span_calls": 0,
        "extra_packet_or_cpu_writes": 0,
        "runtime_comparison": "not run by the builder",
    }
    receipt["source_span_build"] = {
        "schema": "psprecomp.gow.gpu-source-span-build.v1",
        "base_receipt": {"path": str(base_path), "sha256": digest(base_path)},
        "builder": {"path": str(Path(__file__).resolve()), "sha256": digest(Path(__file__))},
        "frozen_helper_hashes": {
            name: digest(tools / name) for name in ("gpu_contract.py", "gpu_through_rect.py",
                                                    "gpu_contract_partial.c", "run_gpu_contract.py")},
        "partial_reference_helper_hashes": {
            "run_partial_reference.py": digest(tools.parent / "pspref/ge/run_partial_reference.py"),
            "GeRttPartialPreserveFixture.java": digest(tools.parent / "pspref/ge/GeRttPartialPreserveFixture.java"),
        },
        "compiled_object": compiled,
        "replaced_link_input": {"path": base["rtt_selection"]["selected_adapter_object"]["object"],
                                "sha256": BASE_ADAPTER_OBJECT_SHA256},
        "unchanged_link_inputs": len(linked_inputs) - 1,
        "comparator_logic_self_test": comparison_test,
        "software_reference_receipt": base["rtt_selection"]["software_reference_receipt"],
        "full_source_span_reference": {
            "name": "source-texture-after-cpu-and-second-list.bin",
            "path": str(expected_reference), "sha256": digest(expected_reference),
            "bytes": expected_reference.stat().st_size,
        },
        "binary_executed": False, "gpu_initialized": False,
    }
    receipt["rtt_selection"]["selected_adapter_source"] = {
        "path": str(derived.resolve()), "sha256": digest(derived),
    }
    receipt["rtt_selection"]["selected_adapter_object"] = compiled
    receipt["status"] = "built-unexecuted"
    validate_single_object_replacement(base, receipt)
    return receipt


def validate_build_receipt(path: Path, gc: Any) -> tuple[dict[str, Any], dict[str, Path]]:
    receipt = json.loads(path.read_bytes())
    span_meta = receipt.get("source_span_build", {})
    if (receipt.get("schema") != "psprecomp.gow.gpu-contract-build.v1" or
            receipt.get("status") != "built-unexecuted" or
            span_meta.get("schema") != "psprecomp.gow.gpu-source-span-build.v1" or
            span_meta.get("binary_executed") is not False or span_meta.get("gpu_initialized") is not False):
        raise ValueError("Expected a fresh built-unexecuted source-span packet receipt")
    base_path = Path(span_meta["base_receipt"]["path"]).resolve(strict=True)
    require_digest(base_path, span_meta["base_receipt"]["sha256"], "Frozen base receipt")
    tools = Path(__file__).resolve().parent
    base, _source, build_dir, _profile, _spans = validate_base(base_path, gc, tools)
    validate_single_object_replacement(base, receipt)
    for field in ("runtime_image", "reference_receipt"):
        if receipt[field] != base[field]:
            raise ValueError(f"Source-span packet receipt changed its frozen {field}")
    if (receipt["rtt_selection"]["software_reference_receipt"] !=
            base["rtt_selection"]["software_reference_receipt"]):
        raise ValueError("Source-span packet receipt changed its frozen RTT reference")
    adapter = Path(receipt["rtt_selection"]["selected_adapter_source"]["path"]).resolve(strict=True)
    require_digest(adapter, receipt["rtt_selection"]["selected_adapter_source"]["sha256"], "Derived adapter source")
    original_adapter = Path(base["rtt_selection"]["selected_adapter_source"]["path"])
    if adapter.read_text(encoding="utf-8") != derive_adapter_text(original_adapter.read_text(encoding="utf-8")):
        raise ValueError("Source-span adapter differs from the two approved capture edits")
    obj = Path(receipt["rtt_selection"]["selected_adapter_object"]["object"]).resolve(strict=True)
    require_digest(obj, receipt["rtt_selection"]["selected_adapter_object"]["object_sha256"], "Derived adapter object")
    build = receipt["build"]
    require_digest(Path(build["response"]).resolve(strict=True), build["response_sha256"], "Derived response file")
    require_digest(Path(build["executable"]).resolve(strict=True), build["executable_sha256"], "Derived executable")
    if len(build.get("linked_inputs", [])) != 134:
        raise ValueError("Derived packet link closure no longer has 134 direct inputs")
    for item in build["linked_inputs"]:
        require_digest(Path(item["path"]).resolve(strict=True), item["sha256"], "Derived linked input")
    response_inputs = parse_response_inputs(Path(build["response"]).read_text(encoding="utf-8"), build_dir)
    if {norm(path) for path in response_inputs} != {norm(Path(item["path"])) for item in build["linked_inputs"]}:
        raise ValueError("Source-span response differs from the recorded packet link closure")
    reference_path = Path(receipt["rtt_selection"]["software_reference_receipt"]["path"]).resolve(strict=True)
    if digest(reference_path) != receipt["rtt_selection"]["software_reference_receipt"]["sha256"]:
        raise ValueError("Independent software reference receipt changed")
    _, spans = validate_reference(gc, reference_path, Path(__file__).resolve().with_name("gpu_contract_partial.c"))
    return receipt, spans


def run_packet(args: argparse.Namespace, output: Path) -> dict[str, Any]:
    gc, tools = load_tools()
    build_path = args.build_receipt.resolve(strict=True)
    receipt, spans = validate_build_receipt(build_path, gc)
    if output.drive.upper() != "G:" or output.exists():
        raise ValueError("Run output must be a fresh directory on G:")
    output.mkdir(parents=True)
    env = gc.make_environment(output / "process-env")
    runner = tools / "run_gpu_contract.py"
    command = [sys.executable, "-B", str(runner), "--build-receipt", str(build_path),
               "--output", str(output / "packet-run"), "--case", "rtt-partial"]
    proc = subprocess.run(command, cwd=tools, env=env, capture_output=True,
                          timeout=100, check=False,
                          creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    (output / "runner.stdout.log").write_bytes(proc.stdout)
    (output / "runner.stderr.log").write_bytes(proc.stderr)
    runner_receipt_path = output / "packet-run" / "receipt.json"
    if not runner_receipt_path.is_file():
        raise RuntimeError(f"Existing bounded GPU runner produced no receipt (exit {proc.returncode})")
    runner_receipt = json.loads(runner_receipt_path.read_bytes())
    rows = [row for row in runner_receipt.get("results", []) if row.get("case") == "rtt-partial"]
    if len(rows) != 1:
        raise ValueError("Existing GPU runner did not produce exactly one partial RTT observation")
    raw_dir = output / "packet-run" / "rtt-partial"
    observation_path = raw_dir / "observation.json"
    observation = json.loads(observation_path.read_bytes()) if observation_path.is_file() else {}
    destination_path = raw_dir / "pixels.bin"
    source_path = Path(str(destination_path) + ".source-span.bin")
    destination_compare = compare_span(spans["destination-after-second-list.bin"].read_bytes(),
                                       destination_path.read_bytes()) if destination_path.is_file() else {
                                           "matched": False, "reason": "candidate destination span missing"}
    source_compare = compare_span(spans["source-texture-after-cpu-and-second-list.bin"].read_bytes(),
                                  source_path.read_bytes()) if source_path.is_file() else {
                                      "matched": False, "reason": "candidate final source span missing"}
    runner_match = rows[0].get("comparison_match") is True
    accepted = proc.returncode == 0 and runner_match and destination_compare.get("matched") is True and source_compare.get("matched") is True
    result = {
        "schema": "psprecomp.gow.gpu-source-span-run.v1",
        "status": "matched" if accepted else "mismatch-or-runner-rejected",
        "build_receipt": {"path": str(build_path), "sha256": digest(build_path)},
        "runner_receipt": {"path": str(runner_receipt_path), "sha256": digest(runner_receipt_path)},
        "runner_exit_code": proc.returncode, "runner_comparison_match": runner_match,
        "candidate_destination": {"path": str(destination_path), "comparison": destination_compare},
        "candidate_final_source": {"path": str(source_path), "comparison": source_compare},
        "reference_spans": {
            "destination": {"path": str(spans["destination-after-second-list.bin"]),
                            "sha256": digest(spans["destination-after-second-list.bin"])},
            "final_source": {"path": str(spans["source-texture-after-cpu-and-second-list.bin"]),
                             "sha256": digest(spans["source-texture-after-cpu-and-second-list.bin"])},
        },
        "device_initialization_attempted": True,
        "device_initialized": observation.get("device_initialized"),
        "full_game_started": False,
        "callbacks_qualified": False, "queue_order_qualified": False,
        "accepted": accepted,
    }
    write_json(output / "source-span-run-receipt.json", result)
    return result


def compare_files(args: argparse.Namespace, output: Path) -> dict[str, Any]:
    gc, tools = load_tools()
    ref_path = args.reference_receipt.resolve(strict=True)
    reference, spans = validate_reference(gc, ref_path, tools / "gpu_contract_partial.c")
    source_path = args.candidate_source.resolve(strict=True)
    destination_path = args.candidate_destination.resolve(strict=True)
    if source_path.drive.upper() != "G:" or destination_path.drive.upper() != "G:":
        raise ValueError("Candidate raw spans must remain on G:")
    source_compare = compare_span(spans["source-texture-after-cpu-and-second-list.bin"].read_bytes(),
                                  source_path.read_bytes())
    destination_compare = compare_span(spans["destination-after-second-list.bin"].read_bytes(),
                                       destination_path.read_bytes())
    result = {
        "schema": "psprecomp.gow.gpu-source-span-compare.v1",
        "reference_receipt": {"path": str(ref_path), "sha256": digest(ref_path)},
        "candidate_source": {"path": str(source_path), "comparison": source_compare},
        "candidate_destination": {"path": str(destination_path), "comparison": destination_compare},
        "reference_identity": {"case": reference["case"], "status": reference["status"]},
        "accepted": source_compare["matched"] and destination_compare["matched"],
    }
    write_json(output, result)
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    build_parser = sub.add_parser("build", help="derive, compile, and link without running GPU code")
    build_parser.add_argument("--base-receipt", type=Path, default=BASE_RECEIPT)
    build_parser.add_argument("--output", required=True, type=Path)
    run_parser = sub.add_parser("run", help="run only the bounded partial RTT case and compare both spans")
    run_parser.add_argument("--build-receipt", required=True, type=Path)
    run_parser.add_argument("--output", required=True, type=Path)
    compare_parser = sub.add_parser("compare", help="offline exact compare of captured raw spans")
    compare_parser.add_argument("--reference-receipt", required=True, type=Path)
    compare_parser.add_argument("--candidate-source", required=True, type=Path)
    compare_parser.add_argument("--candidate-destination", required=True, type=Path)
    compare_parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    try:
        if args.command == "build":
            output = args.output.resolve()
            if output.drive.upper() != "G:" or output.parent != TASK_ROOT.resolve():
                raise ValueError("Build output must be a direct G: task-root child")
            output.mkdir(parents=True, exist_ok=False)
            receipt = build(args, output)
            write_json(output / "receipt.json", receipt)
            print(json.dumps({"status": receipt["status"], "receipt": str(output / "receipt.json"),
                              "executable": receipt["build"]["executable"],
                              "executable_sha256": receipt["build"]["executable_sha256"],
                              "relinked_inputs": 134, "replaced_adapter_objects": 1,
                              "binary_executed": False, "gpu_initialized": False,
                              "reference_source_span": receipt["source_span_build"]["full_source_span_reference"]["path"]},
                             indent=2))
            return 0
        if args.command == "run":
            output = args.output.resolve()
            result = run_packet(args, output)
            print(json.dumps({"status": result["status"], "accepted": result["accepted"],
                              "source_match": result["candidate_final_source"]["comparison"].get("matched"),
                              "destination_match": result["candidate_destination"]["comparison"].get("matched"),
                              "receipt": str(output / "source-span-run-receipt.json")}, indent=2))
            return 0 if result["accepted"] else 1
        output = args.output.resolve()
        if output.drive.upper() != "G:" or output.exists():
            raise ValueError("Compare receipt output must be a fresh path on G:")
        result = compare_files(args, output)
        print(json.dumps({"accepted": result["accepted"], "source_match": result["candidate_source"]["comparison"]["matched"],
                          "destination_match": result["candidate_destination"]["comparison"]["matched"],
                          "receipt": str(output)}, indent=2))
        return 0 if result["accepted"] else 1
    except Exception as error:
        print(f"GPU source-span helper failed: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
