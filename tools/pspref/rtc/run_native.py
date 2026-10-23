#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare the bounded original RTC callback batch with selected native handlers."""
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

sys.dont_write_bytecode = True

REGISTER_NID = 0xFB3B18CD
UNREGISTER_NID = 0x6A676D2D
WORKER_ATTR = 0x00104000
EXPECTED_CASES = [
    "original.sceRtcRegisterCallback.forged_7fffffff",
    "original.sceRtcRegisterCallback.noncallback_worker",
    "original.sceRtcRegisterCallback.callback_first",
    "original.sceRtcUnregisterCallback.callback_first",
    "original.sceRtcUnregisterCallback.duplicate_first",
    "original.sceRtcUnregisterCallback.forged_7fffffff",
    "original.sceRtcRegisterCallback.callback_second_after_clear",
    "original.sceRtcUnregisterCallback.callback_second",
]
FAULTS = {
    "wrong-register-result": {
        "macro": "PSP_RTC_INJECT_WRONG_RESULT",
        "case": EXPECTED_CASES[2],
        "field": "result",
    },
    "missing-register-notify": {
        "macro": "PSP_RTC_INJECT_MISSING_NOTIFY",
        "case": EXPECTED_CASES[2],
        "field": "state_after.first.notify_count",
    },
    "clear-pending-on-unregister": {
        "macro": "PSP_RTC_INJECT_CLEAR_PENDING",
        "case": EXPECTED_CASES[3],
        "field": "state_after.first.pending_from_observed_count",
    },
}


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def write(path: Path, content: str | bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(content, bytes):
        path.write_bytes(content)
    else:
        path.write_text(content, encoding="utf-8", newline="\n")


def write_json(path: Path, value: object) -> None:
    write(path, json.dumps(value, indent=2, sort_keys=True) + "\n")


def u32(value: object) -> int:
    if isinstance(value, int):
        result = value
    elif isinstance(value, str):
        result = int(value, 0)
    else:
        raise ValueError(f"Expected a 32-bit integer or hexadecimal string, got {value!r}")
    if not 0 <= result <= 0xFFFFFFFF:
        raise ValueError(f"Value outside uint32 range: {value!r}")
    return result


def maybe_u32(value: object) -> int | None:
    try:
        return u32(value)
    except (TypeError, ValueError):
        return None


def h32(value: int) -> str:
    return f"0x{value:08x}"


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load module: {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def prepare_environment(output: Path) -> None:
    for key, relative in {
        "TEMP": "tmp", "TMP": "tmp", "TMPDIR": "tmp",
        "APPDATA": "appdata", "LOCALAPPDATA": "localappdata",
        "USERPROFILE": "home", "HOME": "home",
        "PYTHONPYCACHEPREFIX": "pycache", "XDG_CACHE_HOME": "cache",
    }.items():
        path = output / relative
        path.mkdir(parents=True, exist_ok=True)
        os.environ[key] = str(path)
    scratch = output / "wsl-scratch"
    scratch.mkdir(parents=True, exist_ok=True)
    os.environ["PSPRECOMP_WSL_SCRATCH"] = str(scratch)


def validate_reference(reference: dict, receipt: dict, reference_path: Path,
                       receipt_path: Path, reference_runner, fixture_path: Path) -> tuple[list[dict], dict]:
    errors: list[dict] = []

    def require(condition: bool, field: str) -> None:
        if not condition:
            errors.append({"field": field})

    require(receipt.get("schema") == "psprecomp.rtc.callback-reference-receipt.v1",
            "original RTC receipt schema")
    require(receipt.get("status") == "complete" and receipt.get("cli_accepted") is True,
            "original RTC command completed and was accepted")
    require(receipt.get("mode") == "positive" and receipt.get("java_return_code") == 0,
            "positive original RTC reference run")
    require(receipt.get("reference_sha256") == digest(reference_path), "original report identity")
    require(receipt.get("tracked_runner_sha256") == digest(Path(reference_runner.__file__)),
            "tracked original runner identity")
    require(receipt.get("tracked_fixture_sha256") == digest(fixture_path),
            "tracked original fixture identity")
    require(receipt.get("rtc_prx_sha256") == reference_runner.RTC_PRX_SHA256,
            "pinned original RTC PRX identity")
    require(receipt.get("base_jar_sha256") == reference_runner.JAR_SHA256,
            "pinned reference archive identity")
    require(receipt.get("source_revision") == reference_runner.REFERENCE_REVISION,
            "pinned original source revision")
    require(receipt.get("tested_rtc_hle_source_sha256") == reference_runner.RTC_HLE_SOURCE_SHA256,
            "tested RTC HLE rejection source identity")
    require(reference.get("schema") == "psprecomp.rtc.callback-reference.v1",
            "original RTC report schema")
    require(reference.get("status") == "complete" and reference.get("error") in (None, ""),
            "original RTC report completion")
    require(reference.get("mode") == "scheduled" and
            reference.get("caller_profile") == "vsh-created-worker",
            "scheduled VSH-created worker execution")
    require(isinstance(reference.get("tested_rtc_hle_policy"), str) and
            "Register/Unregister HLE NIDs are forbidden" in reference["tested_rtc_hle_policy"],
            "original RTC exports were required to execute guest PRX code")
    positive, evidence = reference_runner.output_summary(reference, None)
    require(positive, "original RTC semantic and trace gate")
    if not positive:
        errors.append({"field": "original RTC positive-gate evidence", "evidence": evidence})

    events = reference.get("rtc_calls", [])
    entries = [item for item in events if item.get("case") == "rtc_export_entry" and
               item.get("export") in EXPECTED_CASES]
    resumes = [item for item in events if item.get("case") == "rtc_export_resume" and
               item.get("export") in EXPECTED_CASES]
    require([item.get("export") for item in entries] == EXPECTED_CASES,
            "eight original RTC entry events in observed order")
    require([item.get("export") for item in resumes] == EXPECTED_CASES,
            "eight original RTC resume events in observed order")
    require(len(entries) == len(resumes) == 8, "eight complete original RTC calls")
    for index, (entry, resume) in enumerate(zip(entries, resumes)):
        require(entry.get("export") == resume.get("export"), f"paired original call {index}")
        require(len(entry.get("args", [])) == 4 and all(isinstance(value, str) for value in entry.get("args", [])),
                f"four original ABI arguments: {entry.get('export')}")
        require(resume.get("same_cpu_object") is True and resume.get("same_thread_uid") is True,
                f"original call used same CPU/thread: {entry.get('export')}")

    summary = next((item for item in events if item.get("case") == "rtc_operation_summary"), None)
    callback_events = [item for item in events if item.get("case") == "rtc_callback_objects_created_on_worker"]
    require(summary is not None, "original RTC operation summary")
    require(len(callback_events) == 1, "one original ThreadMan callback input event")
    if summary is not None and len(callback_events) == 1:
        callback_event = callback_events[0]
        first_uid = u32(summary.get("callback_uid_first"))
        second_uid = u32(summary.get("callback_uid_second"))
        worker_uid = u32(summary.get("worker_uid"))
        first = callback_event.get("callback_first", {})
        second = callback_event.get("callback_second", {})
        require(first_uid != second_uid and worker_uid not in (first_uid, second_uid),
                "original callback/worker identities are distinct")
        for label, record, uid in (("first", first, first_uid), ("second", second, second_uid)):
            require(record.get("exists") is True and u32(record.get("uid")) == uid,
                    f"original {label} callback identity")
            require(u32(record.get("owner_thread_uid")) == worker_uid,
                    f"original {label} callback has worker owner")
            require(record.get("callback_function") == callback_event.get("callback_function_stub"),
                    f"original {label} callback function input")
            require(record.get("callback_argument") == "0x00000000",
                    f"original {label} callback common argument")
            require(record.get("notify_count") == 0 and record.get("notify_arg") == "0x00000000",
                    f"original {label} callback starts without notifications")
        thread = reference.get("scheduled_thread", {})
        require(thread.get("requested_attr") == "0x00104000",
                "original ThreadMan child request attribute")
        require(callback_event.get("worker_uid") == summary.get("worker_uid"),
                "callback input creation used observed worker")
    return errors, {"entries": entries, "resumes": resumes, "summary": summary,
                    "callback_event": callback_events[0] if callback_events else None}


def validate_family(receipt: dict) -> tuple[list[dict], dict]:
    errors: list[dict] = []

    def require(condition: bool, field: str) -> None:
        if not condition:
            errors.append({"field": field})

    require(receipt.get("schema") == "native-kernel-family-build.v1", "selected family receipt schema")
    capabilities = set(receipt.get("capabilities", []))
    required = {
        "registry-handle-candidate-v1",
        "registry-worker-caller-candidate-v1",
        "registry-category-candidate-v1",
        "registry-key-candidate-v1",
        "rtc-registration-candidate-v1",
    }
    require(required.issubset(capabilities), "selected Registry + RTC family capabilities")
    source_entries = receipt.get("sources", [])
    object_entries = receipt.get("objects", [])
    license_entries = receipt.get("licenses", [])
    for item in source_entries + object_entries + license_entries:
        path = Path(item.get("path", ""))
        require(path.is_file(), f"selected family file exists: {path}")
        if path.is_file():
            require(digest(path) == item.get("sha256"), f"selected family file hash: {path.name}")
    linked_object_paths = {Path(item.get("path", "")).resolve() for item in object_entries}
    require(bool(linked_object_paths), "selected family host object closure exists")
    for item in object_entries:
        path = Path(item.get("path", ""))
        require(item.get("role", "").startswith("host:"), f"host object role: {path.name}")

    rtc_source_matches = []
    for item in source_entries:
        path = Path(item.get("path", ""))
        if not path.is_file() or path.suffix != ".cpp":
            continue
        text = path.read_text(encoding="utf-8")
        if "PSP_RTC_INJECT_WRONG_RESULT" in text and "PSP_RTC_INJECT_MISSING_NOTIFY" in text and \
                "PSP_RTC_INJECT_CLEAR_PENDING" in text:
            rtc_source_matches.append(item)
    require(len(rtc_source_matches) == 1, "one source-pinned RTC handler source with all negative-only branches")
    handler_source = Path(rtc_source_matches[0]["path"]) if len(rtc_source_matches) == 1 else None
    if len(rtc_source_matches) == 1:
        source_record = rtc_source_matches[0]
        require(source_record.get("license") == "GPL-3.0-or-later",
                "RTC handler source attribution")
        require(source_record.get("notice") == "RTC_REGISTRATION_NOTICE.md",
                "RTC handler donor notice attribution")
    handler_object = None
    if handler_source is not None:
        matching_objects = [item for item in object_entries
                            if Path(item.get("path", "")).stem == handler_source.stem + ".cpp" or
                            item.get("role", "").endswith(":" + handler_source.name + ".o")]
        if len(matching_objects) != 1:
            # Build receipts conventionally name objects `devices.cpp.o`; accept the
            # source basename only after verifying that it is unique in the closure.
            matching_objects = [item for item in object_entries
                                if Path(item.get("path", "")).name == handler_source.name + ".o"]
        require(len(matching_objects) == 1, "one selected object corresponds to RTC handler source")
        if len(matching_objects) == 1:
            handler_object = matching_objects[0]
        require(handler_object is not None and handler_object.get("role") == "host:devices.cpp.o",
                "RTC handler object is the selected devices.cpp host object")
    require(any(Path(item.get("path", "")).name == "GPL-3.0.txt" for item in license_entries),
            "selected family retains GPL license text")
    require(any("RTC" in Path(item.get("path", "")).name.upper() and
                "NOTICE" in Path(item.get("path", "")).name.upper() for item in license_entries),
            "selected family retains RTC source notice")
    header_path = Path(receipt.get("header", ""))
    require(header_path.is_file(), "selected generated Kernel header")
    require(any(Path(item.get("path", "")).resolve() == header_path.resolve()
                for item in source_entries), "selected generated Kernel header is source-record pinned")
    candidate = Path(receipt.get("candidate", ""))
    require(candidate.is_dir(), "selected candidate tree")
    artifact_inputs = receipt.get("frozen_inputs", {}).get("artifacts", [])
    archive_records = []
    for item in artifact_inputs:
        if item.get("role") not in ("archive:core", "archive:at3"):
            continue
        path = candidate / item.get("path", "")
        require(path.is_file() and digest(path) == item.get("sha256"),
                f"selected immutable archive: {item.get('role')}")
        archive_records.append({**item, "resolved_path": str(path.resolve())})
    require(bool(archive_records), "selected immutable runtime archives")
    return errors, {"handler_source": handler_source, "handler_object": handler_object,
                    "archives": archive_records, "capabilities": sorted(capabilities)}


def case_nid(export: str) -> int:
    if export.startswith("original.sceRtcRegisterCallback."):
        return REGISTER_NID
    if export.startswith("original.sceRtcUnregisterCallback."):
        return UNREGISTER_NID
    raise ValueError(f"Unsupported original RTC export label: {export}")


def fixture_input(reference_info: dict, path: Path) -> dict:
    summary = reference_info["summary"]
    callback_event = reference_info["callback_event"]
    worker_uid = u32(summary["worker_uid"])
    first_uid = u32(summary["callback_uid_first"])
    second_uid = u32(summary["callback_uid_second"])
    if len({worker_uid, first_uid, second_uid}) != 3:
        raise ValueError("Original callback/worker UID identities are not unique")
    first = callback_event["callback_first"]
    second = callback_event["callback_second"]
    first_common = u32(first["callback_argument"])
    second_common = u32(second["callback_argument"])
    if first_common != second_common:
        raise ValueError("Original same-owner callback inputs have different common arguments")
    lines = ["callback " + callback_event["callback_function_stub"] + " " + h32(first_common)]
    for entry, resume in zip(reference_info["entries"], reference_info["resumes"]):
        export = entry["export"]
        original_args = [u32(item) for item in entry["args"]]
        if len(original_args) != 4:
            raise ValueError(f"Original call does not have four ABI arguments: {export}")
        token = h32(original_args[0])
        if original_args[0] == worker_uid:
            token = "worker"
        elif original_args[0] == first_uid:
            token = "first"
        elif original_args[0] == second_uid:
            token = "second"
        args = [token, *(h32(item) for item in original_args[1:])]
        lines.append("call " + " ".join([export, h32(case_nid(export)), *args]))
    write(path, "\n".join(lines) + "\n")
    return {"worker_uid": h32(worker_uid), "first_uid": h32(first_uid),
            "second_uid": h32(second_uid), "call_count": len(reference_info["entries"]),
            "fixture_sha256": digest(path)}


def reference_slot(state: dict, reference_runner) -> int:
    window = state.get("observed_ram_window", {})
    raw = bytes.fromhex(window.get("bytes_hex", ""))
    offset = reference_runner.RTC_REGISTRATION_SLOT_OFFSET
    if len(raw) != reference_runner.RTC_OBSERVED_WINDOW_LENGTH or offset + 4 > len(raw):
        raise ValueError("Original RTC registration slot is outside the exact sampled window")
    return int.from_bytes(raw[offset:offset + 4], "little")


def compare(reference: dict, reference_info: dict, native: dict, reference_runner) -> list[dict]:
    differences: list[dict] = []

    def check(case: str, field: str, expected, observed) -> None:
        if expected != observed:
            differences.append({"case": case, "field": field,
                                "expected": expected, "observed": observed})

    check("report", "native.schema", "psprecomp.rtc.registration-native.v1", native.get("schema"))
    check("report", "native.status", "complete", native.get("status"))
    check("report", "native.dispatch", "Runtime.invoke_import", native.get("dispatch"))
    check("report", "native.caller_profile", "vsh-created-worker", native.get("caller_profile"))
    check("report", "native.unqualified_delivery", False,
          native.get("summary", {}).get("callback_delivery_tested"))
    check("report", "native.eight_cases_reached", True,
          native.get("summary", {}).get("all_eight_cases_reached"))

    caller = native.get("caller", {})
    native_worker = caller.get("uid")
    check("caller", "requested_attr", h32(WORKER_ATTR), caller.get("requested_attr"))
    check("caller", "actual_attr", h32(WORKER_ATTR), caller.get("attributes"))
    check("caller", "VSH_parent_level", 4, caller.get("parent_user_level"))
    check("caller", "distinct_scheduled_child", True,
          isinstance(native_worker, int) and native_worker > 0 and native_worker != caller.get("parent_uid"))
    check("caller", "stack_owned", True, caller.get("sp_in_owned_stack"))
    check("caller", "worker_user_level", 8, caller.get("user_level"))

    original_summary = reference_info["summary"]
    original_worker = u32(original_summary["worker_uid"])
    native_inputs = {item.get("role"): item for item in native.get("callback_inputs", [])}
    input_bindings: dict[int, int] = {}
    for role, ref_key in (("first", "callback_uid_first"), ("second", "callback_uid_second")):
        item = native_inputs.get(role, {})
        parsed_native_uid = maybe_u32(item.get("uid"))
        native_uid = parsed_native_uid if parsed_native_uid is not None else 0
        reference_uid = u32(original_summary[ref_key])
        input_bindings[reference_uid] = native_uid
        original_input = reference_info["callback_event"]["callback_" + role]
        check("callback_input." + role, "uid_is_positive", True, native_uid > 0)
        check("callback_input." + role, "dispatch", "Runtime.invoke_import", item.get("creation_dispatch"))
        check("callback_input." + role, "owner_thread", native_worker,
              maybe_u32(item.get("owner_thread_uid")))
        check("callback_input." + role, "entry", original_input.get("callback_function"), item.get("entry"))
        check("callback_input." + role, "common_argument", original_input.get("callback_argument"), item.get("common_arg"))
        check("callback_input." + role, "initial_pending", False, item.get("pending"))
        check("callback_input." + role, "initial_count", 0, item.get("notify_count"))
        check("callback_input." + role, "creator_gp_matches_worker", caller.get("gp"), item.get("creator_gp"))
        witness = item.get("creation_abi", {})
        check("callback_input." + role, "same_thread_uid", True, witness.get("same_thread_uid"))
        check("callback_input." + role, "callee_saved_preserved", True, witness.get("callee_saved_preserved"))
    check("callback_input", "two_roles", ["first", "second"], list(native_inputs))
    native_first = maybe_u32(native_inputs.get("first", {}).get("uid"))
    native_second = maybe_u32(native_inputs.get("second", {}).get("uid"))
    check("callback_input", "native_ids_distinct", True,
          native_first is not None and native_second is not None and
          native_first > 0 and native_second > 0 and native_first != native_second and
          native_first != native_worker and native_second != native_worker)
    worker_binding = {original_worker: native_worker} if isinstance(native_worker, int) else {}
    bindings = input_bindings | worker_binding

    entries = reference_info["entries"]
    resumes = reference_info["resumes"]
    native_calls = native.get("operations", [])
    check("report", "native_operation_count", 8, len(native_calls))
    check("report", "reference_operation_count", 8, len(entries))

    def compare_callback(case: str, role: str, original_record: dict, native_record: dict) -> None:
        check(case, role + ".exists", original_record.get("exists"), native_record.get("exists"))
        if original_record.get("exists") is not True:
            return
        original_uid = u32(original_record.get("uid"))
        check(case, role + ".uid", h32(bindings.get(original_uid, -1)), native_record.get("uid"))
        ref_owner = u32(original_record.get("owner_thread_uid"))
        check(case, role + ".owner_thread_uid", h32(bindings.get(ref_owner, -1)),
              native_record.get("owner_thread_uid"))
        check(case, role + ".entry", original_record.get("callback_function"), native_record.get("entry"))
        check(case, role + ".common_arg", original_record.get("callback_argument"), native_record.get("common_arg"))
        count = original_record.get("notify_count")
        check(case, role + ".notify_count", count, native_record.get("notify_count"))
        check(case, role + ".notify_arg", original_record.get("notify_arg"), native_record.get("notify_arg"))
        check(case, role + ".pending_from_observed_count", bool(count and count > 0), native_record.get("pending"))

    for index, (entry, resume, observed) in enumerate(zip(entries, resumes, native_calls)):
        export = entry.get("export", f"case-{index}")
        check(export, "case_order", EXPECTED_CASES[index], observed.get("case"))
        check(export, "library", "sceRtc", observed.get("library"))
        expected_nid = case_nid(export)
        check(export, "nid", h32(expected_nid), observed.get("nid"))
        reference_args = [u32(value) for value in entry.get("args", [])]
        expected_args = list(reference_args)
        if expected_args:
            expected_args[0] = bindings.get(expected_args[0], expected_args[0])
        try:
            actual_args = [u32(value) for value in observed.get("args", [])]
        except (TypeError, ValueError):
            actual_args = []
        check(export, "four_argument_abi", 4, len(actual_args))
        check(export, "arguments_with_identity_mapping", [h32(value) for value in expected_args],
              [h32(value) for value in actual_args])
        expected_result = u32(resume.get("result"))
        check(export, "result", h32(expected_result), observed.get("result"))
        check(export, "dispatch_result", observed.get("result"), observed.get("dispatch_result"))
        check(export, "native_same_thread_uid", True, observed.get("witness", {}).get("same_thread_uid"))
        check(export, "native_callee_saved", True, observed.get("witness", {}).get("callee_saved_preserved"))
        witness = observed.get("witness", {})
        for field in ("ra", "gp", "sp", "k1"):
            check(export, field + "_preserved", witness.get(field + "_before"), witness.get(field + "_after"))
        check(export, "native_continuation", "0x0badf00c", witness.get("pc_after"))
        check(export, "reference_same_cpu", True, resume.get("same_cpu_object"))
        check(export, "reference_same_thread", True, resume.get("same_thread_uid"))

        for side in ("state_before", "state_after"):
            original_state = resume.get(side, {})
            native_state = observed.get(side, {})
            try:
                slot = reference_slot(original_state, reference_runner)
                if slot in bindings:
                    slot = bindings[slot]
                check(export, side + ".registration_slot", h32(slot), native_state.get("registration_uid"))
            except (TypeError, ValueError, KeyError) as failure:
                differences.append({"case": export, "field": side + ".registration_slot_source",
                                    "expected": "valid sampled original registration slot",
                                    "observed": str(failure)})
            compare_callback(export, side + ".first", original_state.get("callback_first", {}),
                             native_state.get("first", {}))
            compare_callback(export, side + ".second", original_state.get("callback_second", {}),
                             native_state.get("second", {}))

    return differences


def compile_and_link(builder, family: dict, family_info: dict, driver_source: Path,
                     output: Path, macro: str | None = None) -> tuple[Path, list[str], list[str], dict]:
    host = Path(family["header"]).parent
    candidate = Path(family["candidate"])
    overlay = candidate / "overlay" / "PSPRecomp"
    cflags = shlex.split(builder.run_wsl(["/usr/bin/pkg-config", "--cflags", "sdl2"], capture=True).stdout)
    libraries = shlex.split(builder.run_wsl(["/usr/bin/pkg-config", "--libs", "sdl2"], capture=True).stdout)

    driver_copy = output / driver_source.name
    shutil.copyfile(driver_source, driver_copy)
    driver_object = output / (driver_source.stem + ".o")
    compile_driver = ["/usr/bin/c++", "-O2", "-std=c++20", "-Wall", "-Wextra",
                      "-I" + builder.wsl_path(host),
                      "-I" + builder.wsl_path(overlay / "include"), *cflags,
                      "-c", builder.wsl_path(driver_copy), "-o", builder.wsl_path(driver_object)]
    builder.run_wsl(compile_driver)

    object_paths = [Path(item["path"]) for item in family["objects"]]
    substituted_object = None
    mutation_compile = None
    if macro is not None:
        source = family_info["handler_source"]
        original_object = family_info["handler_object"]
        if source is None or original_object is None:
            raise ValueError("Selected RTC handler source/object is unavailable for a linked negative variant")
        source_copy = output / (source.stem + "-" + macro.lower() + source.suffix)
        shutil.copyfile(source, source_copy)
        if digest(source_copy) != digest(source):
            raise ValueError("RTC mutation source snapshot differs from selected pinned source")
        substituted_object = output / (source.stem + "-" + macro.lower() + ".o")
        mutation_compile = ["/usr/bin/c++", "-O2", "-std=c++20", "-Wall", "-Wextra",
                            "-D" + macro + "=1", "-I" + builder.wsl_path(host),
                            "-I" + builder.wsl_path(overlay / "include"), *cflags,
                            "-c", builder.wsl_path(source_copy), "-o", builder.wsl_path(substituted_object)]
        builder.run_wsl(mutation_compile)
        if digest(source_copy) != digest(source):
            raise ValueError("RTC handler source changed while compiling a negative variant")
        object_paths = [path for path in object_paths if path.resolve() != Path(original_object["path"]).resolve()]
        if len(object_paths) + 1 != len(family["objects"]):
            raise ValueError("RTC negative variant did not replace exactly one selected object")
        object_paths.append(substituted_object)

    archives = [Path(item["resolved_path"]) for item in family_info["archives"]]
    binary = output / ("rtc-native-" + (macro.lower() if macro else "normal"))
    link = ["/usr/bin/c++", "-pthread", "-o", builder.wsl_path(binary),
            builder.wsl_path(driver_object), *[builder.wsl_path(path) for path in object_paths + archives],
            "-lEGL", "-lGLESv2", *libraries]
    builder.run_wsl(link)
    return binary, compile_driver, link, {
        "driver_source_snapshot": str(driver_copy),
        "driver_source_sha256": digest(driver_copy),
        "driver_object": str(driver_object),
        "driver_object_sha256": digest(driver_object),
        "handler_source_snapshot": str(output / (family_info["handler_source"].stem + "-" + macro.lower() + family_info["handler_source"].suffix)) if macro else None,
        "handler_source_sha256": digest(family_info["handler_source"]) if macro else None,
        "handler_mutant_object": str(substituted_object) if substituted_object else None,
        "handler_mutant_object_sha256": digest(substituted_object) if substituted_object else None,
        "handler_original_object_replaced": family_info["handler_object"].get("role") if macro else None,
        "handler_macro": macro,
        "handler_compile_command": mutation_compile,
        "binary": str(binary),
        "binary_sha256": digest(binary),
        "compile_command": compile_driver,
        "link_command": link,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--family-build", type=Path, required=True)
    parser.add_argument("--reference", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    output = args.output.resolve()
    if output.drive.upper() != "G:":
        parser.error("Use a fresh G:/ output directory for this bounded fixture")
    if output.exists():
        parser.error("Output directory must be fresh; preserving existing evidence")
    output.mkdir(parents=True, exist_ok=False)
    prepare_environment(output)

    reference_path = args.reference.resolve()
    reference_receipt_path = reference_path.with_name("receipt.json")
    family_path = args.family_build.resolve()
    if reference_path.drive.upper() != "G:" or family_path.drive.upper() != "G:":
        raise ValueError("Original report and selected family receipt must remain on G:")
    if not reference_path.is_file() or not reference_receipt_path.is_file():
        raise ValueError("Original RTC report and receipt are required")
    if not family_path.is_file():
        raise ValueError("Selected native family receipt is missing")

    rtc_dir = Path(__file__).resolve().parent
    reference_runner_path = rtc_dir / "run_callback_reference.py"
    original_fixture_path = rtc_dir / "RegistryContractReference.java"
    reference_runner = load_module("rtc_callback_reference_identity", reference_runner_path)
    reference = json.loads(reference_path.read_bytes())
    reference_receipt = json.loads(reference_receipt_path.read_bytes())
    reference_errors, reference_info = validate_reference(reference, reference_receipt,
                                                           reference_path, reference_receipt_path,
                                                           reference_runner, original_fixture_path)
    if reference_errors:
        write_json(output / "input-rejection.json", {"errors": reference_errors})
        raise ValueError("Original RTC input failed identity/semantic checks; see input-rejection.json")

    family_receipt = json.loads(family_path.read_bytes())
    family_errors, family_info = validate_family(family_receipt)
    if family_errors:
        write_json(output / "family-rejection.json", {"errors": family_errors})
        raise ValueError("Selected native family failed identity/capability checks; see family-rejection.json")

    fixture = output / "rtc-fixture.txt"
    fixture_info = fixture_input(reference_info, fixture)
    repo = Path(__file__).resolve().parents[3]
    builder_path = repo / "tools/native_player/build_player.py"
    builder = load_module("rtc_native_player_builder", builder_path)
    driver_source = rtc_dir / "rtc_native_fixture.cpp"
    driver_source_snapshot = output / driver_source.name
    shutil.copyfile(driver_source, driver_source_snapshot)
    driver_hash = digest(driver_source_snapshot)
    if driver_hash != digest(driver_source):
        raise ValueError("Native RTC fixture source snapshot changed")

    variants = [("normal", None)] + [(name, data["macro"]) for name, data in FAULTS.items()]
    comparisons = []
    builds = []
    environment = {
        "SDL_AUDIODRIVER": "dummy",
        "SDL_VIDEODRIVER": "dummy",
        "RT_GE_GPU": "0",
        "RT_GE_THREADS": "1",
    }
    for name, macro in variants:
        variant_root = output / "variants" / name
        variant_root.mkdir(parents=True)
        binary, compile_command, link_command, build_record = compile_and_link(
            builder, family_receipt, family_info, driver_source_snapshot, variant_root, macro)
        builds.append({"variant": name, **build_record})
        native_path = variant_root / "native.json"
        command = [builder.wsl_path(binary), builder.wsl_path(fixture), builder.wsl_path(native_path)]
        process = builder.run_wsl(command, env=environment, capture=True, check=False)
        write(variant_root / "stdout.txt", process.stdout)
        write(variant_root / "stderr.txt", process.stderr)
        if process.returncode != 0:
            partial = None
            if native_path.is_file():
                try:
                    partial = json.loads(native_path.read_bytes())
                except (UnicodeDecodeError, json.JSONDecodeError):
                    partial = None
            write_json(variant_root / "command-result.json", {
                "exit_code": process.returncode, "command": command,
                "stdout": process.stdout, "stderr": process.stderr,
                "partial_status": partial.get("status") if partial else None,
                "partial_operations": len(partial.get("operations", [])) if partial else None,
            })
            raise RuntimeError(f"Native RTC {name} executable did not complete; see preserved output")
        native = json.loads(native_path.read_bytes())
        differences = compare(reference, reference_info, native, reference_runner)
        if name == "normal":
            caught = False
            expected_match = True
            targeted = []
        else:
            spec = FAULTS[name]
            targeted = [item for item in differences
                        if item.get("case") == spec["case"] and item.get("field") == spec["field"]]
            caught = bool(targeted)
            expected_match = False
        comparison = {
            "variant": name,
            "expected_match": expected_match,
            "matched": not differences,
            "negative_caught_by_observation": caught,
            "targeted_differences": targeted,
            "difference_count": len(differences),
            "differences": differences,
            "reference_sha256": digest(reference_path),
            "native_sha256": digest(native_path),
        }
        write_json(variant_root / "comparison.json", comparison)
        comparisons.append(comparison)
        print(json.dumps({"variant": name, "matched": not differences,
                          "negative_caught": caught, "difference_count": len(differences)}, sort_keys=True),
              flush=True)

    expected_negative_names = [name for name in FAULTS]
    normal_comparison = next((item for item in comparisons if item["variant"] == "normal"), None)
    negative_comparisons = {item["variant"]: item for item in comparisons
                            if item["variant"] in expected_negative_names}
    contract_matched = bool(normal_comparison and normal_comparison["matched"] and
                            normal_comparison["difference_count"] == 0)
    negative_probes_passed = len(negative_comparisons) == len(expected_negative_names) and all(
        not negative_comparisons[name]["matched"] and
        negative_comparisons[name]["negative_caught_by_observation"] and
        bool(negative_comparisons[name]["targeted_differences"])
        for name in expected_negative_names)
    cli_accepted = contract_matched and negative_probes_passed
    receipt = {
        "schema": "psprecomp.rtc.registration-native-run.v1",
        "status": "complete" if cli_accepted else "rejected",
        "cli_accepted": cli_accepted,
        "contract_matched": contract_matched,
        "negative_probes_passed": negative_probes_passed,
        "claim_scope": "eight original RTC Register/Unregister observations compared with the selected native handler through Runtime.invoke_import on a Kernel-scheduled child; callback objects are same-Kernel native ThreadMan inputs, with no original ThreadMan creation/deletion or callback-delivery qualification",
        "caller_profile": "vsh-created-worker",
        "reference": str(reference_path),
        "reference_sha256": digest(reference_path),
        "reference_receipt_sha256": digest(reference_receipt_path),
        "reference_runner_sha256": digest(reference_runner_path),
        "reference_fixture_sha256": digest(original_fixture_path),
        "reference_revision": reference_runner.REFERENCE_REVISION,
        "pinned_archive_sha256": reference_runner.JAR_SHA256,
        "rtc_prx_sha256": reference_runner.RTC_PRX_SHA256,
        "family_build": str(family_path),
        "family_build_sha256": digest(family_path),
        "family_capabilities": family_receipt["capabilities"],
        "family_sources": [{"path": item["path"], "sha256": item["sha256"],
                            "license": item.get("license")} for item in family_receipt["sources"]],
        "family_objects": [{"role": item.get("role"), "path": item["path"],
                            "sha256": item["sha256"]} for item in family_receipt["objects"]],
        "family_licenses": [{"path": item["path"], "sha256": item["sha256"]}
                            for item in family_receipt["licenses"]],
        "family_patch_sources": family_receipt.get("patch_sources", {}),
        "native_fixture_source": str(driver_source),
        "native_fixture_sha256": driver_hash,
        "fixture_input_sha256": digest(fixture),
        "fixture_identity_mapping": fixture_info,
        "selected_rtc_handler_source": str(family_info["handler_source"]),
        "selected_rtc_handler_source_sha256": digest(family_info["handler_source"]),
        "selected_rtc_handler_object": family_info["handler_object"],
        "software_only": True,
        "RT_GE_GPU": "0",
        "RT_GE_THREADS": "1",
        "environment": {key: os.environ.get(key) for key in
                         ("TEMP", "TMP", "TMPDIR", "APPDATA", "LOCALAPPDATA", "USERPROFILE", "HOME",
                          "PYTHONPYCACHEPREFIX", "XDG_CACHE_HOME", "PSPRECOMP_WSL_SCRATCH")},
        "builds": builds,
        "comparisons": comparisons,
        "runner_sha256": digest(Path(__file__)),
    }
    write_json(output / "receipt.json", receipt)
    if not cli_accepted:
        raise SystemExit(2)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as failure:
        print(json.dumps({"status": "error", "error": f"{type(failure).__name__}: {failure}"}, indent=2),
              file=sys.stderr)
        raise
