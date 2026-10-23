#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare the original nine-call Registry key batch through the native Kernel."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shlex
import shutil
import sys


EXECUTION = "original-registry-prx-on-pinned-jpcsp-runtime-thread+exact-hle-import-dependencies"
WINDOW_SIZE = 328
OPEN_REGISTRY = "0x92e41280"
CLOSE_REGISTRY = "0xfa8a5739"
OPEN_CATEGORY = "0x1d8a762e"
CLOSE_CATEGORY = "0x0cae832b"
KEY_INFO = "0xc5768d02"
KEY_VALUE = "0x30be0259"
EXPECTED_CASES = (
    ("original.sceRegOpenRegistry.key_read_root_mode2", OPEN_REGISTRY),
    ("original.sceRegOpenCategory.live_a.mode2", OPEN_CATEGORY),
    ("original.sceRegGetKeyInfoByName.exh_mode", KEY_INFO),
    ("original.sceRegGetKeyValueByName.exh_mode.value", KEY_VALUE),
    ("original.sceRegGetKeyValueByName.exh_mode.small_capacity", KEY_VALUE),
    ("original.sceRegGetKeyInfoByName.missing_key", KEY_INFO),
    ("original.sceRegGetKeyValueByName.missing_key", KEY_VALUE),
    ("original.sceRegCloseCategory.CONFIG_SYSTEM", CLOSE_CATEGORY),
    ("original.sceRegCloseRegistry.key_read_root", CLOSE_REGISTRY),
)


def digest(path: Path) -> str:
    hasher = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            hasher.update(block)
    return hasher.hexdigest()


def write(path: Path, content: str | bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(content, bytes):
        path.write_bytes(content)
    else:
        path.write_text(content, encoding="utf-8", newline="\n")


def u32(value: str | int) -> int:
    return int(value, 0) if isinstance(value, str) else int(value)


def hex32(value: int) -> str:
    return f"0x{value & 0xFFFFFFFF:08x}"


def word(data: bytes, offset: int) -> int:
    if offset < 0 or offset + 4 > len(data):
        raise ValueError("typed Registry handle word is outside its guard window")
    return int.from_bytes(data[offset:offset + 4], "little")


def canonical_window(encoded: str, window_address: int,
                     output_slots: dict[int, int], bindings: dict[int, int]) -> bytes:
    result = bytearray.fromhex(encoded)
    end = window_address + len(result)
    for slot, reference_handle in output_slots.items():
        if slot < window_address or slot + 4 > end:
            continue
        offset = slot - window_address
        if word(result, offset) == reference_handle and reference_handle in bindings:
            result[offset:offset + 4] = bindings[reference_handle].to_bytes(4, "little")
    return bytes(result)


def _output_word(call: dict, address_field: str, word_field: str) -> int:
    value = call.get("output", {}).get(word_field)
    if value is not None:
        return u32(value)
    address = u32(call["output"][address_field])
    window = call["guards"]
    offset = address - u32(window["window_address"])
    encoded = window["after_hex"]
    return word(bytes.fromhex(encoded), offset)


def validate_reference(reference: dict, receipt: dict, reference_path: Path,
                       reference_runner: object, fixture_path: Path) -> list[dict]:
    errors: list[dict] = []

    def require(condition: bool, field: str) -> None:
        if not condition:
            errors.append({"field": field})

    require(receipt.get("reference_sha256") == digest(reference_path), "reference JSON receipt hash")
    require(receipt.get("base_jar_sha256") == reference_runner.JPCSP_JAR_SHA256,
            "pinned JPCSP archive identity")
    require(receipt.get("source_revision") == reference_runner.JPCSP_SOURCE_REVISION,
            "pinned JPCSP source revision")
    require(receipt.get("registry_prx_sha256") == reference_runner.REGISTRY_PRX_SHA256,
            "pinned Registry PRX identity")
    require(receipt.get("exit_code") == 0, "original reference command exit status")
    require(receipt.get("fixture_case") == "key-read-lifetime", "separate integer-key fixture identity")
    require(receipt.get("reference_status") == "complete", "reference receipt completion")
    require(receipt.get("reference_error") in (None, ""), "reference receipt error")

    provenance = receipt.get("fixture_provenance", {})
    pinned_base = provenance.get("pinned_reference_base", {})
    require(pinned_base.get("jpcsp_jar_sha256") == reference_runner.JPCSP_JAR_SHA256,
            "pinned base JAR in fixture provenance")
    require(pinned_base.get("source_hashes") == reference_runner.REFERENCE_BASE_SOURCES,
            "pinned base source hashes in fixture provenance")
    selected_fixture = provenance.get("selected_fixture", {})
    require(selected_fixture.get("sha256") == digest(fixture_path), "key fixture source identity")
    require(provenance.get("jpcsp_jar_sha256_expected") == reference_runner.JPCSP_JAR_SHA256,
            "expected pinned JAR provenance")
    require(provenance.get("registry_prx_sha256_expected") == reference_runner.REGISTRY_PRX_SHA256,
            "expected Registry PRX provenance")

    require(reference.get("schema") == "psprecomp.registry.subsystem-reference.v1", "reference schema")
    require(reference.get("status") == "complete", "reference status")
    require(reference.get("mode") == "scheduled", "scheduled original execution")
    require(reference.get("execution") == EXECUTION, "original execution identity")
    require(reference.get("case") == "category-lifetime", "category lifetime setup case")
    require(reference.get("caller_profile") == "vsh-created-worker", "original worker caller profile")
    thread = reference.get("scheduled_thread", {})
    require(thread.get("requested_attr") == "0x00104000", "actual child requested attribute")
    require(thread.get("resulting_attr") == "0x00105000", "original worker resulting attribute")
    require(thread.get("user_mode") is False, "original worker mode observation")

    calls = reference.get("registry_operations", [])
    require(len(calls) == len(EXPECTED_CASES), "exact nine executed Registry calls")
    require(all(item.get("executed", True) for item in calls), "all nine original calls executed")
    for index, (call, expected) in enumerate(zip(calls, EXPECTED_CASES)):
        case, nid = expected
        require(call.get("case") == case, f"ordered case {index}: {case}")
        require(call.get("library") == "sceReg", f"sceReg library: {case}")
        require(str(call.get("nid", "")).lower() == nid, f"NID: {case}")
        require(call.get("complete") is True, f"original export completed: {case}")
        require(len(call.get("args", [])) == 4, f"four captured arguments: {case}")
        guards = call.get("guards", {})
        require(guards.get("window_length") == WINDOW_SIZE, f"guard window size: {case}")
        before = bytes.fromhex(guards.get("before_hex", ""))
        after = bytes.fromhex(guards.get("after_hex", ""))
        require(len(before) == WINDOW_SIZE and len(after) == WINDOW_SIZE,
                f"complete before/after guard bytes: {case}")
        witness = call.get("witness", {})
        require(witness.get("instruction_count", 0) > 0, f"original instructions executed: {case}")
        require(witness.get("same_cpu_object") is True, f"same original CPU object: {case}")
        require(witness.get("callee_saved_preserved") is True, f"original callee-saved witness: {case}")
        require(witness.get("entry_sp") == witness.get("return_sp"), f"original SP preserved: {case}")
        require(witness.get("entry_gp") == witness.get("return_gp"), f"original GP preserved: {case}")
        require(witness.get("continuation_pc") == witness.get("actual_resume_pc"),
                f"original continuation: {case}")
        entry_bank = witness.get("execution_banks_entry", {}).get("compiled_cpu", {})
        return_bank = witness.get("execution_banks_return", {}).get("compiled_cpu", {})
        require("k1" in entry_bank and "k1" in return_bank and entry_bank.get("k1") == return_bank.get("k1"),
                f"original K1 preserved: {case}")

    if len(calls) == len(EXPECTED_CASES):
        open_registry, open_category, info, value, short_value, missing_info, missing_value, close_cat, close_reg = calls
        require(u32(open_registry.get("result", "0")) == 0, "root open result")
        require(_output_word(open_registry, "address", "after_word") == 0,
                "root open output handle is null")
        require(u32(open_category.get("result", "0")) == 0, "category open result")
        ref_handle = _output_word(open_category, "address", "after_word")
        require(ref_handle != 0, "successful category open returns opaque handle")
        require(info.get("handle_symbol") == "category_a", "key-info category identity")
        require(value.get("handle_symbol") == "category_a", "key-value category identity")
        require(short_value.get("handle_symbol") == "category_a", "short-value category identity")
        require(missing_info.get("handle_symbol") == "category_a", "missing-info category identity")
        require(missing_value.get("handle_symbol") == "category_a", "missing-value category identity")
        require(close_cat.get("handle_symbol") == "category_a", "close category identity")
        require(u32(info.get("result", "0")) == 0, "exh_mode metadata result")
        require(u32(info["output"]["before_type"]) == 0 and u32(info["output"]["before_size"]) == 0,
                "exh_mode metadata initial outputs")
        require(u32(info["output"]["after_type"]) == 2 and u32(info["output"]["after_size"]) == 4,
                "exh_mode type-2 size-4 metadata")
        require(u32(value.get("result", "0")) == 0 and value["output"]["after_hex"] == "00000000",
                "observed integer key value bytes")
        require(u32(short_value.get("result", "0")) == 0x80082723 and
                short_value["output"]["after_hex"] == short_value["output"]["before_hex"] == "02a5",
                "short-capacity result preserves output bytes")
        require(u32(missing_info.get("result", "0")) == 0x8008271D and
                u32(missing_info["output"]["after_type"]) == 0 and
                u32(missing_info["output"]["after_size"]) == 0,
                "missing metadata clears typed outputs")
        require(u32(missing_value.get("result", "0")) == 0x8008271D and
                missing_value["output"]["after_hex"] == missing_value["output"]["before_hex"] == "03a55aa5",
                "missing value preserves output bytes")
        require(u32(close_cat.get("result", "0")) == 0 and u32(close_reg.get("result", "0")) == 0,
                "category and root close results")

    flash = {item.get("path", "").replace("\\", "/"): item.get("sha256")
             for item in receipt.get("flash1_files", [])}
    require(flash.get("registry/system.ireg") == reference_runner.OWNED_SYSTEM_IREG_SHA256,
            "owned system.ireg hash")
    require(flash.get("registry/system.dreg") == reference_runner.OWNED_SYSTEM_DREG_SHA256,
            "owned system.dreg hash")
    require(receipt.get("owned_flash1_unchanged") is True, "owned Registry flash1 inputs unchanged")
    return errors


def compare(reference: dict, native: dict, expect_injected: bool = False) -> list[dict]:
    differences: list[dict] = []

    def check(case: str, field: str, expected, observed) -> None:
        if expected != observed:
            differences.append({"case": case, "field": field,
                                "expected": expected, "observed": observed})

    check("report", "reference.status", "complete", reference.get("status"))
    check("report", "reference.mode", "scheduled", reference.get("mode"))
    check("report", "reference.execution", EXECUTION, reference.get("execution"))
    check("report", "native.schema", "psprecomp.registry.key-native.v1", native.get("schema"))
    check("report", "native.status", "complete", native.get("status"))
    check("report", "native.dispatch", "Runtime.invoke_import", native.get("dispatch"))
    check("report", "native.caller_profile", "vsh-created-worker", native.get("caller_profile"))
    check("report", "native.injected", expect_injected, native.get("injected"))

    caller = native.get("caller", {})
    check("report", "native.caller.created_by", "Runtime.invoke_import", caller.get("created_by"))
    check("report", "native.caller.requested_attr", "0x00104000", caller.get("requested_attr"))
    check("report", "native.caller.attr", "0x00104000", caller.get("attr"))
    check("report", "native.caller.sp_in_owned_stack", True, caller.get("sp_in_owned_stack"))
    check("report", "native.caller.distinct_child", True,
          isinstance(caller.get("uid"), int) and caller.get("uid", -1) > 0
          and caller.get("uid") != caller.get("parent_uid"))
    # This selected raw 0x00104000 worker runs in the native Kernel's level-8
    # context; the reference separately records user_mode=false.
    check("report", "native.caller.user_level", 8, caller.get("user_level"))

    calls = reference.get("registry_operations", [])
    native_calls = native.get("operations", [])
    check("report", "native_operation_count", len(EXPECTED_CASES), len(native_calls))
    check("report", "reference_operation_count", len(EXPECTED_CASES), len(calls))

    bindings: dict[int, int] = {}
    live_counts: dict[int, int] = {}
    output_slots: dict[int, int] = {}
    for index, (left, right) in enumerate(zip(calls, native_calls)):
        expected_case, expected_nid = EXPECTED_CASES[index]
        case = left.get("case", expected_case)
        check(case, "case", expected_case, right.get("case"))
        check(case, "library", "sceReg", left.get("library"))
        check(case, "native.library", "sceReg", right.get("library"))
        reference_nid = str(left.get("nid", "")).lower()
        check(case, "nid", expected_nid, reference_nid)
        check(case, "native.nid", reference_nid, str(right.get("nid", "")).lower())
        check(case, "reference.complete", True, left.get("complete"))

        reference_args = [u32(item) for item in left.get("args", [])]
        native_args = [u32(item) for item in right.get("args", [])]
        check(case, "argument_count", 4, len(reference_args))
        check(case, "native.argument_count", 4, len(native_args))
        expected_args = list(reference_args)
        has_category_arg = reference_nid in {KEY_INFO, KEY_VALUE, CLOSE_CATEGORY}
        if has_category_arg:
            ref_handle = reference_args[0] if reference_args else 0
            if left.get("handle_symbol") != "category_a":
                differences.append({"case": case, "field": "reference_category_handle_symbol",
                                    "expected": "category_a", "observed": left.get("handle_symbol")})
            if ref_handle not in bindings or live_counts.get(ref_handle, 0) <= 0:
                differences.append({"case": case, "field": "category_handle_not_live",
                                    "expected": "previous successful category open still live",
                                    "observed": hex32(ref_handle)})
            else:
                expected_args[0] = bindings[ref_handle]
        check(case, "arguments", [hex32(item) for item in expected_args],
              [hex32(item) for item in native_args])

        reference_guards = left.get("guards", {})
        native_guards = right.get("guards", {})
        window_address = u32(reference_guards.get("window_address", "0"))
        check(case, "window_address", hex32(window_address), native_guards.get("window_address"))
        check(case, "window_length", WINDOW_SIZE, reference_guards.get("window_length"))
        check(case, "native.window_length", WINDOW_SIZE, native_guards.get("window_length"))
        expected_before = canonical_window(reference_guards.get("before_hex", ""),
                                           window_address, output_slots, bindings)
        check(case, "guards.before_hex", expected_before.hex(), native_guards.get("before_hex"))

        expected_result = u32(left.get("result", "0"))
        dispatch_result = u32(right.get("dispatch_result", "0"))
        actual_result = u32(right.get("result", "0"))
        check(case, "dispatch_result", hex32(expected_result), hex32(dispatch_result))
        check(case, "result", hex32(expected_result), hex32(actual_result))
        check(case, "handle_relation_valid", True, right.get("handle_relation_valid"))

        relation_valid = True
        if reference_nid == OPEN_CATEGORY and expected_result == 0 and dispatch_result == 0:
            args = [u32(item) for item in left.get("args", [])]
            slot_address = args[3]
            offset = slot_address - window_address
            ref_before = bytes.fromhex(reference_guards.get("before_hex", ""))
            ref_after = bytes.fromhex(reference_guards.get("after_hex", ""))
            native_after = bytes.fromhex(native_guards.get("after_hex", ""))
            if slot_address & 3 or offset < 0 or offset + 4 > WINDOW_SIZE:
                relation_valid = False
                differences.append({"case": case, "field": "category_output_range",
                                    "expected": "aligned four-byte word inside guarded window",
                                    "observed": hex32(slot_address)})
            else:
                ref_handle = word(ref_after, offset)
                native_handle = word(native_after, offset)
                check(case, "reference_category_output_changed", True,
                      ref_handle != word(ref_before, offset))
                check(case, "native_category_output_changed", True,
                      native_handle != word(expected_before, offset))
                relation_valid &= ref_handle != 0 and native_handle != 0
                if ref_handle in bindings:
                    relation_valid &= bindings[ref_handle] == native_handle and live_counts.get(ref_handle, 0) == 0
                else:
                    relation_valid &= native_handle not in {value for key, value in bindings.items()
                                                             if live_counts.get(key, 0) > 0}
                    bindings[ref_handle] = native_handle
                    live_counts[ref_handle] = 0
                if relation_valid:
                    live_counts[ref_handle] = live_counts.get(ref_handle, 0) + 1
                    output_slots[slot_address] = ref_handle
        elif has_category_arg:
            ref_handle = u32(left["args"][0])
            relation_valid = ref_handle in bindings and live_counts.get(ref_handle, 0) > 0

        check(case, "native.handle_relation_consistent", True, relation_valid)

        expected_after = canonical_window(reference_guards.get("after_hex", ""),
                                          window_address, output_slots, bindings)
        check(case, "guards.after_hex", expected_after.hex(), native_guards.get("after_hex"))

        witness = left.get("witness", {})
        check(case, "reference.callee_saved_preserved", True, witness.get("callee_saved_preserved"))
        check(case, "native.callee_saved_preserved", True,
              right.get("witness", {}).get("callee_saved_preserved"))
        check(case, "native.k1_preserved", True, right.get("witness", {}).get("k1_preserved"))
        check(case, "native.continuation", "0x0badf00c", right.get("witness", {}).get("continuation"))
        native_witness = right.get("witness", {})
        check(case, "reference.stack_preserved", witness.get("entry_sp"), witness.get("return_sp"))
        check(case, "reference.gp_preserved", witness.get("entry_gp"), witness.get("return_gp"))
        check(case, "reference.continuation", witness.get("continuation_pc"), witness.get("actual_resume_pc"))
        entry_bank = witness.get("execution_banks_entry", {}).get("compiled_cpu", {})
        return_bank = witness.get("execution_banks_return", {}).get("compiled_cpu", {})
        check(case, "reference.k1_preserved", entry_bank.get("k1"), return_bank.get("k1"))

        if reference_nid == CLOSE_CATEGORY and expected_result == 0 and dispatch_result == 0:
            ref_handle = u32(left["args"][0])
            if ref_handle in live_counts and live_counts[ref_handle] > 0:
                live_counts[ref_handle] -= 1
            else:
                differences.append({"case": case, "field": "close_without_live_handle",
                                    "expected": "one live category reference", "observed": hex32(ref_handle)})

    check("report", "native.handle_relations_valid", True, native.get("handle_relations_valid"))
    check("report", "all_category_handles_closed", True,
          all(count == 0 for count in live_counts.values()))
    return differences


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load module: {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def prepare_environment(output: Path) -> None:
    for key, relative in {
        "TEMP": "tmp", "TMP": "tmp", "APPDATA": "appdata",
        "LOCALAPPDATA": "localappdata", "USERPROFILE": "home",
        "PYTHONPYCACHEPREFIX": "pycache", "XDG_CACHE_HOME": "cache",
    }.items():
        location = output / relative
        location.mkdir(parents=True, exist_ok=True)
        os.environ[key] = str(location)
    scratch = output / "wsl-scratch"
    scratch.mkdir(parents=True, exist_ok=True)
    os.environ["PSPRECOMP_WSL_SCRATCH"] = str(scratch)


def validate_family(receipt: dict) -> None:
    required = {
        "registry-handle-candidate-v1",
        "registry-worker-caller-candidate-v1",
        "registry-category-candidate-v1",
        "registry-key-candidate-v1",
    }
    if receipt.get("schema") != "native-kernel-family-build.v1":
        raise ValueError("Unexpected native Kernel family receipt schema")
    capabilities = set(receipt.get("capabilities", []))
    if not required.issubset(capabilities):
        raise ValueError("Selected native family lacks the Registry key + category + worker capabilities")
    if "GPL-3.0.txt" not in {Path(item["path"]).name for item in receipt.get("licenses", [])}:
        raise ValueError("Selected Registry family receipt does not include the GPL-3.0 license text")
    if "REGISTRY_KEY_NOTICE.md" not in {Path(item["path"]).name for item in receipt.get("licenses", [])}:
        raise ValueError("Selected Registry family receipt does not include the key notice")

    header = Path(receipt.get("header", ""))
    source_paths = {Path(item["path"]).resolve() for item in receipt.get("sources", [])}
    if not header.is_file() or header.resolve() not in source_paths:
        raise ValueError("Selected family header is not a frozen, source-record-pinned build input")

    key_source = False
    key_object = False
    object_paths: set[Path] = set()
    for item in receipt.get("sources", []) + receipt.get("objects", []) + receipt.get("licenses", []):
        path = Path(item["path"])
        if digest(path) != item["sha256"]:
            raise ValueError("Selected native family identity changed: " + str(path))
        if path.name == "registry_key.cpp":
            key_source = True
            if item.get("license") != "GPL-3.0-or-later":
                raise ValueError("Derived integer-key source is missing its GPL-3.0-or-later declaration")
        if item.get("role") == "host:registry.cpp.o":
            key_object = True
        if item.get("role", "").startswith("host:"):
            object_paths.add(path.resolve())
    if not key_source or not key_object:
        raise ValueError("Selected native family lacks the derived key source or selected Registry object")
    linked_objects = {Path(item["path"]).resolve() for item in receipt.get("objects", [])}
    if not linked_objects or not linked_objects.issubset(object_paths):
        raise ValueError("Selected family object closure is incomplete or unpinned")

    linked_archives = 0
    for item in receipt.get("frozen_inputs", {}).get("artifacts", []):
        if item.get("role") not in ("archive:core", "archive:at3"):
            continue
        artifact = Path(receipt["candidate"]) / item["path"]
        if digest(artifact) != item["sha256"]:
            raise ValueError("Selected frozen native archive identity changed: " + str(artifact))
        linked_archives += 1
    if not linked_archives:
        raise ValueError("Selected frozen family lacks the core/archive objects linked by the dispatcher")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--family-build", type=Path, required=True)
    parser.add_argument("--reference", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    output = args.output.resolve()
    if output.drive.upper() != "G:":
        parser.error("Use a fresh G:/ output directory for this native fixture")
    if output.exists():
        parser.error("Output directory must be fresh; preserving existing evidence")
    output.mkdir(parents=True, exist_ok=False)
    prepare_environment(output)

    reference_path = args.reference.resolve()
    family_path = args.family_build.resolve()
    if reference_path.drive.upper() != "G:" or family_path.drive.upper() != "G:":
        raise ValueError("Reference and selected family receipt must remain on G:")
    reference_receipt_path = reference_path.with_name("receipt.json")
    if not reference_receipt_path.is_file():
        raise ValueError("Private original Registry key receipt is missing")

    registry_dir = Path(__file__).resolve().parent
    reference_runner_path = registry_dir / "run_key_reference.py"
    fixture_path = registry_dir / "key_fixture.py"
    reference_runner = load_module("registry_key_reference_identity", reference_runner_path)
    reference = json.loads(reference_path.read_bytes())
    reference_receipt = json.loads(reference_receipt_path.read_bytes())
    reference_errors = validate_reference(reference, reference_receipt, reference_path,
                                          reference_runner, fixture_path)
    if reference_errors:
        write(output / "input-rejection.json", json.dumps({"errors": reference_errors}, indent=2) + "\n")
        raise ValueError("Reference input failed identity/structure checks; see input-rejection.json")

    family_receipt = json.loads(family_path.read_bytes())
    validate_family(family_receipt)

    repo = Path(__file__).resolve().parents[3]
    builder_path = repo / "tools/native_player/build_player.py"
    builder = load_module("registry_key_native_builder", builder_path)

    source = registry_dir / "native_key_dispatcher.cpp"
    source_snapshot = output / source.name
    write(source_snapshot, source.read_bytes())
    source_sha256 = digest(source_snapshot)

    flash1_source = reference_path.parent / "work" / "flash1"
    if not flash1_source.is_dir():
        raise ValueError("Private original flash1 Registry inputs are missing")
    reference_files = {str(item["path"]).replace("\\", "/"): item["sha256"]
                       for item in reference_receipt.get("flash1_files", [])}
    flash1 = output / "flash1"
    staged_inputs = []
    for relative in ("registry/system.dreg", "registry/system.ireg"):
        original = flash1_source / Path(*relative.split("/"))
        if reference_files.get(relative) != digest(original):
            raise ValueError("Private Registry input does not match original receipt: " + relative)
        staged = flash1 / Path(*relative.split("/"))
        staged.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(original, staged)
        if digest(staged) != digest(original):
            raise ValueError("Private Registry input copy changed: " + relative)
        staged_inputs.append({"relative": relative, "source": str(original), "sha256": digest(original)})

    rows: list[str] = []
    for call in reference["registry_operations"]:
        guards = call["guards"]
        args_words = [u32(value) for value in call["args"]]
        window_address = u32(guards["window_address"])
        output_token = "-"
        if str(call["nid"]).lower() == OPEN_CATEGORY and u32(call["result"]) == 0:
            offset = args_words[3] - window_address
            output_token = hex32(word(bytes.fromhex(guards["after_hex"]), offset))
        rows.append(f"window {hex32(window_address)} {guards['before_hex']}")
        rows.append(" ".join(["call", call["case"], str(call["nid"]).lower(),
                              *(hex32(value) for value in args_words),
                              hex32(u32(call["result"])), output_token]))
    fixture = output / "fixture.txt"
    write(fixture, "\n".join(rows) + "\n")

    host = Path(family_receipt["header"]).parent
    candidate = Path(family_receipt["candidate"])
    overlay = candidate / "overlay" / "PSPRecomp"
    cflags = shlex.split(builder.run_wsl(["/usr/bin/pkg-config", "--cflags", "sdl2"], capture=True).stdout)
    libraries = shlex.split(builder.run_wsl(["/usr/bin/pkg-config", "--libs", "sdl2"], capture=True).stdout)
    compile_command = ["/usr/bin/c++", "-O2", "-std=c++20", "-Wall", "-Wextra",
                       "-I" + builder.wsl_path(host),
                       "-I" + builder.wsl_path(overlay / "include"), *cflags,
                       "-c", builder.wsl_path(source_snapshot),
                       "-o", builder.wsl_path(output / "native_key_dispatcher.o")]
    builder.run_wsl(compile_command)

    objects = [item["path"] for item in family_receipt["objects"]]
    archives: list[str] = []
    for item in family_receipt["frozen_inputs"]["artifacts"]:
        if item["role"] not in ("archive:core", "archive:at3"):
            continue
        archive = candidate / item["path"]
        if digest(archive) != item["sha256"]:
            raise ValueError("Selected native archive identity changed: " + str(archive))
        archives.append(str(archive))
    binary = output / "native-key-dispatcher"
    link_command = ["/usr/bin/c++", "-pthread", "-o", builder.wsl_path(binary),
                    builder.wsl_path(output / "native_key_dispatcher.o"),
                    *[builder.wsl_path(Path(path)) for path in objects + archives],
                    "-lEGL", "-lGLESv2", *libraries]
    builder.run_wsl(link_command)

    scenarios = (
        ("native", []),
        ("wrong-info-result", ["--inject-info-result"]),
        ("wrong-value-byte", ["--inject-value-byte"]),
        ("wrong-output-guard", ["--inject-output-guard"]),
    )
    results = []
    for name, extra in scenarios:
        json_path = output / (name + ".json")
        execute = [builder.wsl_path(binary), builder.wsl_path(fixture),
                   builder.wsl_path(json_path), builder.wsl_path(flash1), *extra]
        result = builder.run_wsl(execute, env={
            "SDL_AUDIODRIVER": "dummy", "SDL_VIDEODRIVER": "dummy",
            "RT_GE_GPU": "0", "RT_GE_THREADS": "1",
        }, capture=True, check=False)
        write(output / (name + ".stdout"), result.stdout)
        write(output / (name + ".stderr"), result.stderr)
        if result.returncode != 0:
            partial_native = None
            partial_path = output / (name + "-partial-observation.json")
            if json_path.is_file():
                try:
                    partial_native = json.loads(json_path.read_bytes())
                except (UnicodeDecodeError, json.JSONDecodeError):
                    partial_native = None
            if partial_native is not None:
                partial_summary = {
                    "schema": "psprecomp.registry.key-native-partial.v1",
                    "status": "incomplete_native_dispatch",
                    "completed_operation_count": len(partial_native.get("operations", [])),
                    "operations": [{key: operation.get(key) for key in
                                    ("case", "nid", "args", "dispatch_result", "result", "handle_relation_valid")}
                                   for operation in partial_native.get("operations", [])],
                    "native_report_sha256": digest(json_path),
                    "native_status": partial_native.get("status"),
                }
                write(partial_path, json.dumps(partial_summary, indent=2) + "\n")
            write(output / (name + "-command-result.json"), json.dumps({
                "exit_code": result.returncode, "command": execute,
                "stdout": result.stdout, "stderr": result.stderr,
                "partial_observation": str(partial_path) if partial_native is not None else None,
                "partial_observation_sha256": digest(partial_path) if partial_native is not None else None,
            }, indent=2) + "\n")
            raise RuntimeError("Native Registry key fixture did not complete; see preserved command output")
        native = json.loads(json_path.read_bytes())
        differences = compare(reference, native, expect_injected=(name != "native"))
        if name == "wrong-info-result":
            targeted = [item for item in differences
                        if item.get("field") == "result" and
                        item.get("case") == "original.sceRegGetKeyInfoByName.exh_mode"]
            if not native.get("injected") or len(targeted) != 1:
                differences.append({"case": "injection", "field": "wrong_info_result_negative",
                                    "expected": "one injected metadata result mismatch",
                                    "observed": {"injected": native.get("injected"),
                                                 "targeted_differences": len(targeted)}})
        elif name == "wrong-value-byte":
            targeted = [item for item in differences
                        if item.get("field") == "guards.after_hex" and
                        item.get("case") == "original.sceRegGetKeyValueByName.exh_mode.value"]
            if not native.get("injected") or len(targeted) != 1:
                differences.append({"case": "injection", "field": "wrong_value_byte_negative",
                                    "expected": "one successful key-value output mismatch",
                                    "observed": {"injected": native.get("injected"),
                                                 "targeted_differences": len(targeted)}})
        elif name == "wrong-output-guard":
            operations = native.get("operations", [])
            injected_ops = [item for item in operations
                            if item.get("injected_guard_offset", 0xFFFFFFFF) != 0xFFFFFFFF]
            targeted = [item for item in differences
                        if item.get("field") == "guards.after_hex" and
                        item.get("case") == "original.sceRegGetKeyValueByName.exh_mode.value"]
            if len(injected_ops) != 1:
                differences.append({"case": "injection", "field": "wrong_output_guard_injection_count",
                                    "expected": 1, "observed": len(injected_ops)})
            elif not 0 <= injected_ops[0]["injected_guard_offset"] < WINDOW_SIZE:
                differences.append({"case": "injection", "field": "wrong_output_guard_range",
                                    "expected": "offset within the 328-byte window",
                                    "observed": injected_ops[0]["injected_guard_offset"]})
            if not native.get("injected") or len(targeted) != 1:
                differences.append({"case": "injection", "field": "wrong_output_guard_not_caught",
                                    "expected": "one key-value guard mismatch",
                                    "observed": {"injected": native.get("injected"),
                                                 "targeted_differences": len(targeted)}})

        comparison = {
            "schema": "psprecomp.registry.key-native-comparison.v1",
            "run": name,
            "expected_match": name == "native",
            "matched": not differences,
            "differences": differences,
            "reference_sha256": digest(reference_path),
            "native_sha256": digest(json_path),
        }
        write(output / (name + "-comparison.json"), json.dumps(comparison, indent=2) + "\n")
        results.append(comparison)
        print(json.dumps({"run": name, "matched": not differences,
                          "difference_count": len(differences)}, sort_keys=True), flush=True)

    for item in staged_inputs:
        item["source_unchanged"] = digest(Path(item["source"])) == item["sha256"]
        item["staged_sha256"] = digest(flash1 / Path(*item["relative"].split("/")))

    receipt = {
        "schema": "psprecomp.registry.key-native-run.v1",
        "claim_scope": "actual nine-call sceReg integer-key batch through Runtime.invoke_import on a real Kernel-scheduled worker, including category lifetime, success, short-capacity preservation, and missing-key outputs; no full firmware/game boot, Registry mutation/persistence, callback/queue lifetime or broader key types/modes claim",
        "caller_profile": "vsh-created-worker",
        "reference": str(reference_path),
        "reference_sha256": digest(reference_path),
        "reference_receipt_sha256": digest(reference_receipt_path),
        "key_reference_runner_sha256": digest(reference_runner_path),
        "key_fixture_sha256": digest(fixture_path),
        "pinned_jpcsp_jar_sha256": reference_runner.JPCSP_JAR_SHA256,
        "registry_prx_sha256": reference_runner.REGISTRY_PRX_SHA256,
        "family_build": str(family_path),
        "family_build_sha256": digest(family_path),
        "family_capabilities": family_receipt["capabilities"],
        "family_objects": [{"role": item.get("role"), "path": item["path"], "sha256": item["sha256"]}
                           for item in family_receipt["objects"]],
        "family_sources": [{"path": item["path"], "sha256": item["sha256"],
                            "license": item.get("license")}
                           for item in family_receipt["sources"]],
        "family_licenses": [{"path": item["path"], "sha256": item["sha256"]}
                            for item in family_receipt["licenses"]],
        "family_patch_sources": family_receipt.get("patch_sources", {}),
        "dispatcher_source_sha256": source_sha256,
        "runner_sha256": digest(Path(__file__)),
        "binary_sha256": digest(binary),
        "fixture_sha256": digest(fixture),
        "compile_command": compile_command,
        "link_command": link_command,
        "software_only": True,
        "RT_GE_GPU": "0",
        "RT_GE_THREADS": "1",
        "flash1_inputs": staged_inputs,
        "results": results,
    }
    write(output / "receipt.json", json.dumps(receipt, indent=2) + "\n")

    if (results[0]["differences"] or not results[1]["differences"] or
            not results[2]["differences"] or not results[3]["differences"] or
            not all(item["source_unchanged"] and item["staged_sha256"] == item["sha256"]
                    for item in staged_inputs)):
        raise SystemExit(2)


if __name__ == "__main__":
    main()
