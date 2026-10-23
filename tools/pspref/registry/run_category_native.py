#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare original Registry category calls with the selected native Kernel."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import sys


EXECUTION = "original-registry-prx-on-pinned-jpcsp-runtime-thread+exact-hle-import-dependencies"
REGISTRY_PRX_SHA256 = "ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff"
WINDOW_SIZE = 328
OPEN_REGISTRY = "0x92e41280"
CLOSE_REGISTRY = "0xfa8a5739"
OPEN_CATEGORY = "0x1d8a762e"
CLOSE_CATEGORY = "0x0cae832b"
SUPPORTED_NIDS = {OPEN_REGISTRY, CLOSE_REGISTRY, OPEN_CATEGORY, CLOSE_CATEGORY}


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
        raise ValueError("typed category handle word is outside its guard window")
    return int.from_bytes(data[offset:offset + 4], "little")


def canonical_reference_window(
    encoded: str,
    window_address: int,
    slot_bindings: dict[int, int],
    handle_bindings: dict[int, int],
) -> bytes:
    result = bytearray.fromhex(encoded)
    end = window_address + len(result)
    for slot, reference_handle in slot_bindings.items():
        if slot < window_address or slot + 4 > end:
            continue
        offset = slot - window_address
        if word(result, offset) == reference_handle and reference_handle in handle_bindings:
            result[offset:offset + 4] = handle_bindings[reference_handle].to_bytes(4, "little")
    return bytes(result)


def compare(reference: dict, native: dict, expect_injected: bool = False) -> list[dict]:
    differences: list[dict] = []

    def check(case: str, field: str, expected, observed) -> None:
        if expected != observed:
            differences.append({"case": case, "field": field,
                                "expected": expected, "observed": observed})

    check("report", "reference.status", "complete", reference.get("status"))
    check("report", "reference.mode", "scheduled", reference.get("mode"))
    check("report", "reference.execution", EXECUTION, reference.get("execution"))
    check("report", "native.schema", "psprecomp.registry.category-native.v1", native.get("schema"))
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

    planned = reference.get("registry_operations", [])
    calls = [item for item in planned if item.get("executed", True)]
    skipped = [item for item in planned if not item.get("executed", True)]
    native_calls = native.get("operations", [])
    check("report", "executed_operations_nonempty", True, bool(calls))
    check("report", "native_operation_count", len(calls), len(native_calls))
    check("report", "skipped_cleanup_count", 2 if reference.get("case") == "category-lifetime" else 0,
          len(skipped))
    for item in skipped:
        check(item.get("case", "skipped"), "skip.complete", True, item.get("complete"))

    bindings: dict[int, int] = {}
    live_counts: dict[int, int] = {}
    output_slots: dict[int, int] = {}
    for index, (left, right) in enumerate(zip(calls, native_calls)):
        case = left.get("case", f"operation-{index}")
        check(case, "case", case, right.get("case"))
        reference_nid = str(left.get("nid", "")).lower()
        native_nid = str(right.get("nid", "")).lower()
        check(case, "library", "sceReg", left.get("library"))
        check(case, "native.library", "sceReg", right.get("library"))
        check(case, "nid", reference_nid, native_nid)
        if reference_nid not in SUPPORTED_NIDS:
            differences.append({"case": case, "field": "unsupported_reference_nid",
                                "expected": sorted(SUPPORTED_NIDS), "observed": reference_nid})
        check(case, "reference.complete", True, left.get("complete"))

        reference_args = [u32(item) for item in left.get("args", [])]
        native_args = [u32(item) for item in right.get("args", [])]
        check(case, "argument_count", 4, len(reference_args))
        check(case, "native.argument_count", len(reference_args), len(native_args))
        expected_args = list(reference_args)
        if reference_nid == CLOSE_CATEGORY and reference_args:
            reference_handle = reference_args[0]
            if reference_handle in bindings:
                expected_args[0] = bindings[reference_handle]
        check(case, "arguments", [hex32(item) for item in expected_args],
              [hex32(item) for item in native_args])

        reference_guards = left.get("guards", {})
        native_guards = right.get("guards", {})
        window_address = u32(reference_guards.get("window_address", "0"))
        check(case, "window_address", hex32(window_address), native_guards.get("window_address"))
        check(case, "window_length", WINDOW_SIZE, reference_guards.get("window_length"))
        check(case, "native.window_length", WINDOW_SIZE, native_guards.get("window_length"))
        check(case, "reference.window_bytes", WINDOW_SIZE,
              len(bytes.fromhex(reference_guards.get("before_hex", ""))))
        check(case, "reference.after_bytes", WINDOW_SIZE,
              len(bytes.fromhex(reference_guards.get("after_hex", ""))))

        expected_before = canonical_reference_window(
            reference_guards.get("before_hex", ""), window_address, output_slots, bindings)
        check(case, "guards.before_hex", expected_before.hex(), native_guards.get("before_hex"))

        expected_result = u32(left.get("result", "0"))
        dispatch_result = u32(right.get("dispatch_result", "0"))
        actual_result = u32(right.get("result", "0"))
        check(case, "dispatch_result", hex32(expected_result), hex32(dispatch_result))
        check(case, "result", hex32(expected_result), hex32(actual_result))

        relation_valid = bool(right.get("handle_relation_valid"))
        if reference_nid == CLOSE_CATEGORY and reference_args:
            token = reference_args[0]
            if token in bindings:
                relation_valid &= bool(live_counts.get(token, 0) > 0 or expected_result != 0)
            else:
                active_values = {bindings[key] for key, count in live_counts.items() if count > 0}
                relation_valid &= bindings.get(token, token) not in active_values
        elif reference_nid == OPEN_CATEGORY and expected_result == 0 and dispatch_result == 0:
            slot_address = reference_args[3]
            slot_offset = slot_address - window_address
            ref_after = bytes.fromhex(reference_guards["after_hex"])
            native_after = bytes.fromhex(native_guards.get("after_hex", ""))
            if slot_address & 3 or slot_offset < 0 or slot_offset + 4 > WINDOW_SIZE:
                relation_valid = False
                differences.append({"case": case, "field": "typed_output_range",
                                    "expected": "aligned four-byte output inside guard",
                                    "observed": hex32(slot_address)})
            else:
                reference_handle = word(ref_after, slot_offset)
                native_handle = word(native_after, slot_offset) if slot_offset + 4 <= len(native_after) else None
                check(case, "reference.success_output_changed", True,
                      reference_handle != word(bytes.fromhex(reference_guards["before_hex"]), slot_offset))
                check(case, "native.success_output_changed", True,
                      native_handle is not None and native_handle != word(expected_before, slot_offset))
                prior = bindings.get(reference_handle)
                if native_handle is None:
                    relation_valid = False
                elif prior is not None:
                    if live_counts.get(reference_handle, 0) == 0:
                        relation_valid = False
                        differences.append({"case": case, "field": "handle_generation_reopen",
                                            "expected": "no unqualified post-retirement handle reuse",
                                            "observed": hex32(reference_handle)})
                    relation_valid &= prior == native_handle
                else:
                    active_handles = {bindings[token] for token, count in live_counts.items() if count > 0}
                    relation_valid &= native_handle not in active_handles
                    bindings[reference_handle] = native_handle
                    live_counts[reference_handle] = 0
                if relation_valid:
                    live_counts[reference_handle] = live_counts.get(reference_handle, 0) + 1
                    output_slots[slot_address] = reference_handle

        check(case, "handle_relation_valid", True, bool(right.get("handle_relation_valid")))
        check(case, "native.handle_relation_consistent", True, relation_valid)

        # Register the current successful output above, then normalize only known
        # typed category-output words. All remaining bytes are compared exactly.
        expected_after = canonical_reference_window(
            reference_guards.get("after_hex", ""), window_address, output_slots, bindings)
        check(case, "guards.after_hex", expected_after.hex(), native_guards.get("after_hex"))

        for side, call in (("reference", left), ("native", right)):
            check(case, side + ".callee_saved_preserved", True,
                  call.get("witness", {}).get("callee_saved_preserved"))
        witness = left.get("witness", {})
        check(case, "reference.instruction_witness", True, witness.get("instruction_count", 0) > 0)
        check(case, "reference.same_cpu_object", True, witness.get("same_cpu_object"))
        check(case, "reference.stack_preserved", witness.get("entry_sp"), witness.get("return_sp"))
        check(case, "reference.gp_preserved", witness.get("entry_gp"), witness.get("return_gp"))
        check(case, "reference.continuation", witness.get("continuation_pc"), witness.get("actual_resume_pc"))
        entry_bank = witness.get("execution_banks_entry", {}).get("compiled_cpu", {})
        return_bank = witness.get("execution_banks_return", {}).get("compiled_cpu", {})
        check(case, "reference.k1_witness_present", True, "k1" in entry_bank and "k1" in return_bank)
        check(case, "reference.k1_preserved", entry_bank.get("k1"), return_bank.get("k1"))
        native_witness = right.get("witness", {})
        check(case, "native.k1_preserved", True, native_witness.get("k1_preserved"))
        check(case, "native.continuation", "0x0badf00c", native_witness.get("continuation"))
        if reference_nid == CLOSE_CATEGORY and expected_result == 0 and dispatch_result == 0:
            token = reference_args[0]
            if token not in bindings or live_counts.get(token, 0) <= 0:
                differences.append({"case": case, "field": "close_without_live_reference_binding",
                                    "expected": "successful close of observed category handle",
                                    "observed": hex32(token)})
            else:
                live_counts[token] -= 1

    check("report", "native.handle_relations_valid", True, native.get("handle_relations_valid"))
    return differences


def validate_reference(reference: dict, receipt: dict, reference_path: Path, jar_sha256: str) -> list[dict]:
    errors: list[dict] = []

    def require(condition: bool, message: str) -> None:
        if not condition:
            errors.append({"field": message})

    require(receipt.get("reference_sha256") == digest(reference_path), "reference JSON hash in receipt")
    require(receipt.get("base_jar_sha256") == jar_sha256, "pinned runtime archive hash")
    require(receipt.get("registry_prx_sha256") == REGISTRY_PRX_SHA256, "owned Registry executable hash")
    require(receipt.get("exit_code") == 0, "reference command exit status")
    require(reference.get("schema") == "psprecomp.registry.subsystem-reference.v1", "reference schema")
    require(reference.get("status") == "complete", "reference completion status")
    require(reference.get("mode") == "scheduled", "scheduled reference execution")
    require(reference.get("execution") == EXECUTION, "original Registry execution identity")
    require(reference.get("case") in ("open-category", "category-lifetime"), "category reference case")
    require(reference.get("caller_profile") == "vsh-created-worker", "worker caller profile")
    require(bool(reference.get("registry_operations")), "nonempty Registry API evidence")

    caller = reference.get("scheduled_thread", {})
    require(caller.get("requested_attr") == "0x00104000", "original worker requested attr")
    executed = [item for item in reference.get("registry_operations", []) if item.get("executed", True)]
    skipped = [item for item in reference.get("registry_operations", []) if not item.get("executed", True)]
    require(bool(executed), "at least one executed API call")
    if reference.get("case") == "category-lifetime":
        require(len(executed) == 13 and len(skipped) == 2, "bounded 13-call category lifetime fixture")

    for item in skipped:
        require(item.get("complete") is True, "skipped operation completion marker")
    for call in executed:
        case = call.get("case", "unknown")
        require(bool(re.fullmatch(r"[A-Za-z0-9_.-]+", case)), f"authored API case name: {case}")
        require(call.get("library") == "sceReg", f"sceReg library: {case}")
        require(str(call.get("nid", "")).lower() in SUPPORTED_NIDS, f"supported NID: {case}")
        require(call.get("complete") is True, f"completed original API trace: {case}")
        require(len(call.get("args", [])) == 4, f"four captured API arguments: {case}")
        guards = call.get("guards", {})
        require(guards.get("window_length") == WINDOW_SIZE, f"guard window size: {case}")
        before = bytes.fromhex(guards.get("before_hex", ""))
        after = bytes.fromhex(guards.get("after_hex", ""))
        require(len(before) == WINDOW_SIZE and len(after) == WINDOW_SIZE, f"guard window contents: {case}")
        witness = call.get("witness", {})
        require(witness.get("instruction_count", 0) > 0, f"original instructions executed: {case}")
        require(witness.get("same_cpu_object") is True, f"same original CPU object: {case}")
        require(witness.get("callee_saved_preserved") is True, f"original callee-saved witness: {case}")
        require(witness.get("entry_sp") == witness.get("return_sp"), f"original stack boundary: {case}")
        require(witness.get("entry_gp") == witness.get("return_gp"), f"original GP boundary: {case}")
        require(witness.get("continuation_pc") == witness.get("actual_resume_pc"),
                f"actual original continuation: {case}")
        if str(call.get("nid", "")).lower() in (OPEN_REGISTRY, OPEN_CATEGORY):
            args = [u32(value) for value in call["args"]]
            out_index = 2 if str(call["nid"]).lower() == OPEN_REGISTRY else 3
            address = args[out_index]
            window = u32(guards["window_address"])
            offset = address - window
            require(address % 4 == 0 and 0 <= offset <= WINDOW_SIZE - 4,
                    f"aligned typed output within guarded window: {case}")
            if 0 <= offset <= WINDOW_SIZE - 4:
                changed = {index for index, pair in enumerate(zip(before, after)) if pair[0] != pair[1]}
                require(changed.issubset(set(range(offset, offset + 4))),
                        f"only declared output word changes: {case}")
                if str(call["nid"]).lower() == OPEN_CATEGORY and u32(call["result"]) == 0:
                    require(word(before, offset) != word(after, offset),
                            f"successful category open writes its typed output: {case}")
    return errors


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

    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sysmem"))
    from run_reference import JAR_SHA256  # Import after cache/temp redirection.

    reference = json.loads(reference_path.read_bytes())
    reference_receipt_path = reference_path.with_name("receipt.json")
    reference_receipt = json.loads(reference_receipt_path.read_bytes())
    reference_errors = validate_reference(reference, reference_receipt, reference_path, JAR_SHA256)
    if reference_errors:
        write(output / "input-rejection.json", json.dumps({"errors": reference_errors}, indent=2) + "\n")
        raise ValueError("Reference input failed identity/structure checks; see input-rejection.json")

    family_receipt = json.loads(family_path.read_bytes())
    required_capabilities = {"registry-category-candidate-v1", "registry-worker-caller-candidate-v1"}
    if family_receipt.get("schema") != "native-kernel-family-build.v1":
        raise ValueError("Unexpected native Kernel family receipt schema")
    if not required_capabilities.issubset(set(family_receipt.get("capabilities", []))):
        raise ValueError("Selected native family lacks the category + worker-caller capabilities")
    for item in family_receipt.get("sources", []) + family_receipt.get("objects", []) + family_receipt.get("licenses", []):
        if digest(Path(item["path"])) != item["sha256"]:
            raise ValueError("Selected native family identity changed: " + item["path"])
    for source_path, expected_hash in family_receipt.get("patch_sources", {}).items():
        if digest(Path(source_path)) != expected_hash:
            raise ValueError("Selected native family patch input changed: " + source_path)

    repo = Path(__file__).resolve().parents[3]
    builder_path = repo / "tools/native_player/build_player.py"
    spec = importlib.util.spec_from_file_location("registry_category_native_builder", builder_path)
    if spec is None or spec.loader is None:
        raise RuntimeError("Could not load the native player WSL build helper")
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)

    source = Path(__file__).with_name("native_category_dispatcher.cpp")
    source_snapshot = output / source.name
    write(source_snapshot, source.read_bytes())
    source_sha256 = digest(source_snapshot)

    flash1_source = reference_path.parent / "work" / "flash1"
    if not flash1_source.is_dir():
        raise ValueError("Reference private flash1 inputs are missing")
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
        if not call.get("executed", True):
            continue
        nid = str(call["nid"]).lower()
        guards = call["guards"]
        args_words = [u32(value) for value in call["args"]]
        window_address = u32(guards["window_address"])
        output_token = "-"
        if nid == OPEN_CATEGORY and u32(call["result"]) == 0:
            offset = args_words[3] - window_address
            output_token = hex32(word(bytes.fromhex(guards["after_hex"]), offset))
        rows.append(f"window {hex32(window_address)} {guards['before_hex']}")
        rows.append(" ".join(["call", call["case"], nid, "4",
                              *(hex32(value) for value in args_words),
                              hex32(u32(call["result"])), output_token]))
    fixture = output / "fixture.txt"
    write(fixture, "\n".join(rows) + "\n")

    host = Path(family_receipt["header"]).parent
    candidate = Path(family_receipt["candidate"])
    overlay = candidate / "overlay" / "PSPRecomp"
    cflags = shlex.split(builder.run_wsl(
        ["/usr/bin/pkg-config", "--cflags", "sdl2"], capture=True).stdout)
    libraries = shlex.split(builder.run_wsl(
        ["/usr/bin/pkg-config", "--libs", "sdl2"], capture=True).stdout)
    compile_command = ["/usr/bin/c++", "-O2", "-std=c++20", "-Wall", "-Wextra",
                       "-I" + builder.wsl_path(host),
                       "-I" + builder.wsl_path(overlay / "include"), *cflags,
                       "-c", builder.wsl_path(source_snapshot),
                       "-o", builder.wsl_path(output / "native_category_dispatcher.o")]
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
    binary = output / "native-category-dispatcher"
    link_command = ["/usr/bin/c++", "-pthread", "-o", builder.wsl_path(binary),
                    builder.wsl_path(output / "native_category_dispatcher.o"),
                    *[builder.wsl_path(Path(path)) for path in objects + archives],
                    "-lEGL", "-lGLESv2", *libraries]
    builder.run_wsl(link_command)

    results = []
    for name, extra in (("native", []),
                        ("wrong-close-result", ["--inject-close-result"]),
                        ("wrong-output-guard", ["--inject-output-guard"])):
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
            write(output / (name + "-command-result.json"), json.dumps({
                "exit_code": result.returncode, "command": execute,
                "stdout": result.stdout, "stderr": result.stderr,
            }, indent=2) + "\n")
            raise RuntimeError("Native category fixture did not complete; see preserved command output")
        native = json.loads(json_path.read_bytes())
        differences = compare(reference, native, expect_injected=(name != "native"))
        if name == "wrong-close-result":
            changed_results = [item for item in differences if item.get("field") == "result"]
            if not native.get("injected") or len(changed_results) != 1:
                differences.append({"case": "injection", "field": "wrong_close_result_negative",
                                    "expected": "one injected close result rejected",
                                    "observed": {"injected": native.get("injected"),
                                                 "result_differences": len(changed_results)}})
        elif name == "wrong-output-guard":
            offset = None
            operations = native.get("operations", [])
            injected_ops = [item for item in operations
                            if item.get("injected_guard_offset", 0xFFFFFFFF) != 0xFFFFFFFF]
            if len(injected_ops) != 1:
                differences.append({"case": "injection", "field": "wrong_output_guard_negative",
                                    "expected": "one non-handle guard byte injection",
                                    "observed": len(injected_ops)})
            else:
                offset = injected_ops[0]["injected_guard_offset"]
                guard_differences = [item for item in differences
                                     if item.get("field") == "guards.after_hex"]
                if not native.get("injected") or not 0 <= offset < WINDOW_SIZE or not guard_differences:
                    differences.append({"case": "injection", "field": "wrong_output_guard_not_caught",
                                        "expected": "injected guard byte differs from reference",
                                        "observed": {"injected": native.get("injected"),
                                                     "offset": offset,
                                                     "guard_differences": len(guard_differences)}})
        comparison = {
            "schema": "psprecomp.registry.category-native-comparison.v1",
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
        "schema": "psprecomp.registry.category-native-run.v1",
        "claim_scope": "actual donor Registry category dispatch through Runtime.invoke_import in one native Kernel domain; no full firmware/game boot, no callback or UID-queue lifetime claim",
        "caller_profile": "vsh-created-worker",
        "reference": str(reference_path),
        "reference_sha256": digest(reference_path),
        "reference_receipt_sha256": digest(reference_receipt_path),
        "pinned_runtime_archive_sha256": JAR_SHA256,
        "registry_prx_sha256": REGISTRY_PRX_SHA256,
        "family_build": str(family_path),
        "family_build_sha256": digest(family_path),
        "family_capabilities": family_receipt["capabilities"],
        "family_objects": [{"path": item["path"], "sha256": item["sha256"]}
                           for item in family_receipt["objects"]],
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

    if (results[0]["differences"] or not results[1]["differences"]
            or not results[2]["differences"]
            or not all(item["source_unchanged"] for item in staged_inputs)
            or any(item["staged_sha256"] != item["sha256"] for item in staged_inputs)):
        raise SystemExit(2)


if __name__ == "__main__":
    main()
