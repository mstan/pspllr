#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Pair the frozen strict-LLE coroutine fixture with the actual donor fiber switch.

All derived source, build products, input copies, and reports stay under the
private G: task directory. The pinned donor checkout and baseline executable
are read-only link inputs.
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
from typing import Any


PRIVATE_ROOT = Path(r"G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022")
PIN = "ef886b037bf936921835f563e03008dea87dfa3e"
PINNED_RT_MAIN_SHA256 = "f0b658e6d5db4e9b2187127a05255991dfa72db4a8a8ada4a90aae43ceae502e"
PINNED_IMAGE_SHA256 = "32edfaf9a10cd3e8a03eb2bc7b47db6f9f267afe9b2528653d3855aed0741eeb"
PINNED_ELF_SHA256 = "7498bed2471b920040108077a0141c7dd3126c0d1c98c3b529e3d274ea89d9a2"
PINNED_LLE_EXECUTION_SHA256 = "2759078d4c9d86309d8a681601141e7f1c09cd4a3bb57c59510471eda8fe48f2"
DEFAULT_PROFILE_RECEIPT = PRIVATE_ROOT / "profile-correct-01/receipt.json"
ROOT_LLE_REPRO_RECEIPT = PRIVATE_ROOT / "coroutine-lle-root-review-02/receipt.json"
PREPARED_SOURCE_HASHES = {
    "runtime/rt_hle.c": "dc5df5b54f9a153d08d28f1df938c7c73f142cd305068af2122c86ca5e1edd0e",
    "runtime/rt_thread.c": "625c07ffc4ea1a19fa2cd2cefcff1e7927691aa171901879288c5f797f286603",
}
REFERENCE_DIR = PRIVATE_ROOT / "coroutine-lle-04"
OUTPUT_PREFIX = "coroutine-native-"
LLE_SCENARIO_FORWARD = "roundtrip-a-to-b"
LLE_SCENARIO_REVERSE = "roundtrip-b-to-a"
COROUTINE_FRAME_WORDS = 24
NATIVE_FRAME_BYTES = 0x60


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def write_json(path: Path, value: Any) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8", newline="\n")


def is_under(path: Path, root: Path) -> bool:
    try:
        path.resolve().relative_to(root.resolve())
        return True
    except ValueError:
        return False


def import_build_tools():
    sys.dont_write_bytecode = True
    helper_dir = Path(__file__).resolve().parent
    if str(helper_dir) not in sys.path:
        sys.path.insert(0, str(helper_dir))
    import sysmem_contract as build_tools
    return build_tools


def verify_profile_build(source: Path, adaptation_receipt: Path, profile_receipt: Path,
                         git: str) -> tuple[dict[str, Any], dict[str, Any]]:
    if not is_under(profile_receipt, PRIVATE_ROOT) or profile_receipt.name != "receipt.json":
        raise ValueError("Selected profile receipt must remain under the private task root")
    build_tools = import_build_tools()
    prepared_identity = build_tools.require_prepared_donor(source, git, adaptation_receipt)
    profile = json.loads(profile_receipt.read_bytes())
    if (profile.get("schema") != "psprecomp.gow.profile-build.v1" or profile.get("pin") != PIN or
            profile.get("prepared_identity") != prepared_identity or profile.get("game_id") != "UCUS98653" or
            profile.get("owned_elf_sha256") != PINNED_ELF_SHA256 or
            profile.get("owned_image_sha256") != PINNED_IMAGE_SHA256 or
            profile.get("changed_generated_files") != ["code_059.c", "module_info.c"]):
        raise ValueError("Selected corrected game-profile receipt does not match the prepared donor/image")
    expected_objects = {"code_059.c", "module_info.c"}
    if set(profile.get("objects", {})) != expected_objects:
        raise ValueError("Selected profile receipt must bind only code_059 and module_info objects")
    for source_name, expected_hash in profile["objects"].items():
        object_path = profile_receipt.parent / (Path(source_name).stem + ".obj")
        if not is_under(object_path, PRIVATE_ROOT) or not object_path.is_file() or digest(object_path) != expected_hash:
            raise ValueError(f"Selected game-profile object is missing or changed: {source_name}")
    return prepared_identity, {
        "path": str(profile_receipt.resolve()),
        "sha256": digest(profile_receipt),
        "game_id": profile["game_id"],
        "executable_sha256": profile["executable_sha256"],
        "object_hashes": profile["objects"],
    }


def run_process(command: list[str], *, cwd: Path, env: dict[str, str],
                output: Path, label: str, timeout: int = 120,
                check: bool = True) -> subprocess.CompletedProcess[str]:
    completed = subprocess.run(command, cwd=str(cwd), env=env, capture_output=True,
                               text=True, encoding="utf-8", errors="replace",
                               timeout=timeout, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                               check=False)
    (output / f"{label}.stdout.log").write_text(completed.stdout, encoding="utf-8")
    (output / f"{label}.stderr.log").write_text(completed.stderr, encoding="utf-8")
    if check and completed.returncode:
        raise RuntimeError(f"{label} exited {completed.returncode}: {completed.stderr[-1500:]}")
    return completed


def checked_git(git: str, source: Path, *arguments: str) -> bytes:
    completed = subprocess.run([git, "-C", str(source), *arguments], capture_output=True, check=True)
    return completed.stdout


def verify_donor(source: Path, adaptation_receipt_path: Path, git: str) -> dict[str, Any]:
    head = checked_git(git, source, "rev-parse", "HEAD").decode().strip()
    if head != PIN:
        raise ValueError(f"Expected pinned donor {PIN}, found {head}")
    receipt = json.loads(adaptation_receipt_path.read_bytes())
    if receipt.get("schema") != "psprecomp.exact-game-adaptation.v1" or receipt.get("pin") != PIN:
        raise ValueError("Adaptation receipt does not describe the pinned donor")
    if Path(receipt.get("source", "")).resolve() != source.resolve():
        raise ValueError("Adaptation receipt is bound to a different donor tree")
    changed = checked_git(git, source, "diff", "--name-only", PIN, "--").decode().splitlines()
    if set(changed) != set(PREPARED_SOURCE_HASHES):
        raise ValueError(f"Prepared donor has unexpected modified files: {changed}")
    receipt_changes = {item.get("path"): item for item in receipt.get("changes", []) if item.get("path")}
    if set(receipt_changes) != set(PREPARED_SOURCE_HASHES):
        raise ValueError("Adaptation receipt must bind only the prepared rt_hle.c and rt_thread.c")
    for relative, expected in PREPARED_SOURCE_HASHES.items():
        pinned = hashlib.sha256(checked_git(git, source, "show", f"{PIN}:{relative}")).hexdigest()
        actual = digest(source / relative)
        item = receipt_changes[relative]
        if item.get("derived_sha256") != expected or item.get("original_sha256") != pinned:
            raise ValueError(f"Adaptation receipt does not bind {relative}")
        if actual != expected:
            raise ValueError(f"Prepared donor source identity changed: {relative}")
    for relative in ("runtime/rt_main.c", "runtime/rt_core.c", "runtime/rt_coro.c"):
        pinned = hashlib.sha256(checked_git(git, source, "show", f"{PIN}:{relative}")).hexdigest()
        actual = digest(source / relative)
        if actual != pinned:
            raise ValueError(f"Pinned donor source changed: {relative}")
        if relative == "runtime/rt_main.c" and actual != PINNED_RT_MAIN_SHA256:
            raise ValueError("rt_main.c must remain byte-identical to the pinned donor")
    return {
        "head": head,
        "adaptation_receipt": str(adaptation_receipt_path.resolve()),
        "adaptation_receipt_sha256": digest(adaptation_receipt_path),
        "rt_hle_sha256": digest(source / "runtime/rt_hle.c"),
        "rt_thread_sha256": digest(source / "runtime/rt_thread.c"),
        "rt_main_sha256": digest(source / "runtime/rt_main.c"),
        "rt_core_sha256": digest(source / "runtime/rt_core.c"),
        "rt_coro_sha256": digest(source / "runtime/rt_coro.c"),
    }


def verify_lle_reference(reference_dir: Path) -> tuple[dict[str, Any], dict[str, Any], Path]:
    execution_path = reference_dir / "execution.json"
    receipt_path = reference_dir / "receipt.json"
    execution = json.loads(execution_path.read_bytes())
    receipt = json.loads(receipt_path.read_bytes())
    if digest(execution_path) != PINNED_LLE_EXECUTION_SHA256:
        raise ValueError("Frozen LLE execution hash changed")
    if receipt.get("schema") != "psprecomp.gow-coroutine-lle-receipt.v1" or receipt.get("status") != "completed":
        raise ValueError("Frozen LLE receipt is incomplete or has an unexpected schema")
    if receipt.get("execution_json_sha256") != PINNED_LLE_EXECUTION_SHA256:
        raise ValueError("LLE receipt does not bind its exact execution record")
    if receipt.get("original_elf_sha256") != PINNED_ELF_SHA256 or receipt.get("image_sha256") != PINNED_IMAGE_SHA256:
        raise ValueError("LLE receipt is not bound to the pinned owned game inputs")
    if execution.get("status") != "pass" or execution.get("hle_substitution_count") != 0:
        raise ValueError("LLE execution did not complete a zero-substitution pass")
    if execution.get("routine") != {"start": "0x08A157B8", "end": "0x08A158A0", "bytes": 232}:
        raise ValueError("LLE execution range differs from the pinned coroutine routine")
    if execution.get("max_steps") != 58:
        raise ValueError("LLE routine did not use the witnessed 58-instruction cap")
    scenarios = execution.get("scenarios")
    if not isinstance(scenarios, list):
        raise ValueError("LLE scenarios are missing")
    by_name = {item.get("name"): item for item in scenarios}
    if set(by_name) != {"caller-a-to-target-b", LLE_SCENARIO_FORWARD, LLE_SCENARIO_REVERSE}:
        raise ValueError("LLE fixture lacks its exact forward/reverse roundtrip pair")
    for name in (LLE_SCENARIO_FORWARD, LLE_SCENARIO_REVERSE):
        item = by_name[name]
        if item.get("steps") != 58 or item.get("checks", {}).values() and not all(item["checks"].values()):
            raise ValueError(f"LLE roundtrip scenario did not pass its 58-step contract: {name}")
        if len(item.get("frame_memory", {}).get("caller_after", [])) != COROUTINE_FRAME_WORDS or \
           len(item.get("frame_memory", {}).get("target_before", [])) != COROUTINE_FRAME_WORDS:
            raise ValueError(f"LLE frame record is incomplete: {name}")
        globals_record = item.get("globals", {})
        if parse_hex(globals_record.get("swap_slot_before"), name + ".swap_slot_before") != \
           parse_hex(item.get("target_frame"), name + ".target_frame") or \
           parse_hex(globals_record.get("swap_slot_after"), name + ".swap_slot_after") != \
           parse_hex(item.get("caller_frame"), name + ".caller_frame"):
            raise ValueError(f"LLE swap-slot roles differ from its recorded frames: {name}")
        if globals_record.get("current_object_slot_before") != globals_record.get("current_object_slot_after"):
            raise ValueError(f"LLE current object slot changed during the coroutine handoff: {name}")
    return execution, receipt, Path(receipt["image"]).resolve()


def disassemble_switch_image(image: Path, reference_receipt: dict[str, Any]) -> dict[str, Any]:
    start, end = 0x08A157B8, 0x08A158A0
    image_base = 0x08804000
    file_offset = start - image_base
    if (reference_receipt.get("routine_start") != f"0x{start:08X}" or
            reference_receipt.get("routine_end_exclusive") != f"0x{end:08X}" or
            reference_receipt.get("routine_file_offset") != file_offset or
            reference_receipt.get("routine_byte_count") != end - start):
        raise ValueError("Frozen LLE receipt does not bind the expected switch image range")
    with image.open("rb") as stream:
        stream.seek(file_offset)
        code = stream.read(end - start)
    routine_sha = hashlib.sha256(code).hexdigest()
    if len(code) != 58 * 4 or routine_sha != reference_receipt.get("routine_sha256"):
        raise ValueError("Switch instruction bytes differ from the frozen LLE receipt")

    register_names = (
        "zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
        "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra",
    )

    def reg(index: int) -> str:
        return "$" + register_names[index]

    instructions = []
    for index in range(58):
        word = int.from_bytes(code[index * 4:index * 4 + 4], "little")
        address = start + index * 4
        opcode = word >> 26
        rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
        immediate = word & 0xFFFF
        signed_immediate = immediate - 0x10000 if immediate & 0x8000 else immediate
        gpr_write = None
        if opcode == 0:
            function = word & 0x3F
            if word == 0:
                mnemonic, operands = "nop", ""
            elif function == 0x25:
                mnemonic, operands, gpr_write = "or", f"{reg(rd)}, {reg(rs)}, {reg(rt)}", rd
            elif function == 0x08:
                mnemonic, operands = "jr", reg(rs)
            else:
                raise ValueError(f"Unexpected switch SPECIAL word at 0x{address:08X}: 0x{word:08X}")
        elif opcode == 0x09:
            mnemonic, operands, gpr_write = "addiu", f"{reg(rt)}, {reg(rs)}, {signed_immediate}", rt
        elif opcode == 0x0F:
            mnemonic, operands, gpr_write = "lui", f"{reg(rt)}, 0x{immediate:04X}", rt
        elif opcode == 0x23:
            mnemonic, operands, gpr_write = "lw", f"{reg(rt)}, {signed_immediate}({reg(rs)})", rt
        elif opcode == 0x2B:
            mnemonic, operands = "sw", f"{reg(rt)}, {signed_immediate}({reg(rs)})"
        elif opcode == 0x31:
            mnemonic, operands = "lwc1", f"$f{rt}, {signed_immediate}({reg(rs)})"
        elif opcode == 0x39:
            mnemonic, operands = "swc1", f"$f{rt}, {signed_immediate}({reg(rs)})"
        else:
            raise ValueError(f"Unexpected switch opcode at 0x{address:08X}: 0x{word:08X}")
        instructions.append({
            "address": f"0x{address:08X}",
            "word": f"0x{word:08X}",
            "instruction": f"{mnemonic} {operands}".rstrip(),
            "gpr_write": gpr_write,
        })
    if [item["gpr_write"] for item in instructions if item["gpr_write"] == 8] != [8]:
        raise ValueError("Switch image does not contain exactly one explicit $t0 assignment")
    if instructions[25]["instruction"] != "or $t0, $sp, $zero":
        raise ValueError("Switch image no longer copies the caller frame into $t0 at 0x08A1581C")
    return {"image_sha256": digest(image), "routine_sha256": routine_sha,
            "start": f"0x{start:08X}", "end_exclusive": f"0x{end:08X}",
            "instruction_count": len(instructions), "instructions": instructions}


def build_different_sp_reference(reference_dir: Path, reference_receipt: dict[str, Any],
                                 output: Path, environment: dict[str, str]) -> tuple[dict[str, Any], dict[str, Any]]:
    original_source = Path(__file__).resolve().with_name("coroutine_lle.cpp")
    original_source_hash = digest(original_source)
    root_repro_receipt_path = ROOT_LLE_REPRO_RECEIPT
    root_repro_receipt = json.loads(root_repro_receipt_path.read_bytes())
    if (root_repro_receipt.get("schema") != "psprecomp.gow-coroutine-lle-receipt.v1" or
            root_repro_receipt.get("status") != "completed" or
            root_repro_receipt.get("harness_source_sha256") != original_source_hash or
            root_repro_receipt.get("execution_json_sha256") != PINNED_LLE_EXECUTION_SHA256 or
            root_repro_receipt.get("image_sha256") != PINNED_IMAGE_SHA256):
        raise ValueError("Current LLE source is not bound to the root's exact frozen-reference reproduction")
    frozen_execution = json.loads((reference_dir / "execution.json").read_bytes())

    # Re-run the current strict interpreter from the root's receipt before
    # deriving the additional caller-SP input. This proves the source copy
    # being adapted still reproduces the frozen execution JSON exactly.
    preflight_executable = output / "coroutine_lle_current_repro.exe"
    preflight_compile = list(root_repro_receipt.get("compile_command", []))
    source_indices = [index for index, value in enumerate(preflight_compile)
                      if Path(value).resolve() == original_source.resolve()]
    if len(source_indices) != 1 or "-o" not in preflight_compile:
        raise ValueError("Root LLE reproduction compile command does not bind the current source once")
    preflight_compile[preflight_compile.index("-o") + 1] = str(preflight_executable)
    preflight_compile_result = run_process(preflight_compile, cwd=original_source.parent.parent,
                                           env=environment, output=output,
                                           label="compile-lle-current-repro", timeout=120)
    preflight_execute = list(root_repro_receipt.get("execute_command", []))
    if not preflight_executable.is_file() or not preflight_execute:
        raise FileNotFoundError("Current-source strict LLE preflight executable or command is missing")
    preflight_execute[0] = str(preflight_executable)
    preflight_result = run_process(preflight_execute, cwd=output, env=environment,
                                   output=output, label="run-lle-current-repro", timeout=120)
    preflight_execution = json.loads(preflight_result.stdout)
    if preflight_execution != frozen_execution:
        raise ValueError("Current-source LLE preflight did not reproduce the frozen execution JSON exactly")
    preflight_execution_path = output / "execution-current-reproduction.json"
    write_json(preflight_execution_path, preflight_execution)

    original = original_source.read_text(encoding="utf-8")
    anchor = (
        "    roundtrip->state.write_gpr(31U, caller_b3);\n"
        "    const auto roundtrip_back = execute_switch(*roundtrip, max_steps);\n"
    )
    replacement = (
        "    roundtrip->memory.map(roundtrip->frame_b - kFrameBytes, "
        "std::vector<std::uint8_t>(kFrameBytes, 0U), false, true);\n"
        "    roundtrip->state.write_gpr(29U, roundtrip->frame_b);\n"
        "    roundtrip->state.write_gpr(31U, caller_b3);\n"
        "    const auto roundtrip_back = execute_switch(*roundtrip, max_steps);\n"
    )
    if original.count(anchor) != 1:
        raise ValueError("Frozen LLE second-handoff input anchor changed or is ambiguous")
    derived_source = output / "coroutine_lle_different_sp.cpp"
    derived_source.write_text(original.replace(anchor, replacement, 1), encoding="utf-8", newline="\n")
    executable = output / "coroutine_lle_different_sp.exe"

    compile_command = list(root_repro_receipt.get("compile_command", []))
    source_indices = [index for index, value in enumerate(compile_command)
                      if Path(value).resolve() == original_source.resolve()]
    if len(source_indices) != 1 or "-o" not in compile_command:
        raise ValueError("Frozen LLE compile command does not bind one source and one output")
    compile_command[source_indices[0]] = str(derived_source)
    output_index = compile_command.index("-o") + 1
    if output_index >= len(compile_command):
        raise ValueError("Frozen LLE compile command has no output path")
    compile_command[output_index] = str(executable)
    compile_result = run_process(compile_command, cwd=original_source.parent.parent,
                                 env=environment, output=output,
                                 label="compile-lle-different-sp", timeout=120)
    if not executable.is_file():
        raise FileNotFoundError("Derived different-SP LLE executable was not produced")

    execute_command = list(reference_receipt.get("execute_command", []))
    if not execute_command:
        raise ValueError("Frozen LLE receipt does not include its exact execution arguments")
    execute_command[0] = str(executable)
    execute_result = run_process(execute_command, cwd=output, env=environment,
                                 output=output, label="run-lle-different-sp", timeout=120)
    execution = json.loads(execute_result.stdout)
    if execution.get("status") != "pass" or execution.get("hle_substitution_count") != 0:
        raise ValueError("Strict LLE different-SP input did not complete without substitutions")
    scenarios = {item.get("name"): item for item in execution.get("scenarios", [])}
    if set(scenarios) != {"caller-a-to-target-b", LLE_SCENARIO_FORWARD, LLE_SCENARIO_REVERSE}:
        raise ValueError("Derived LLE run did not preserve the original scenario set")
    forward, reverse = scenarios[LLE_SCENARIO_FORWARD], scenarios[LLE_SCENARIO_REVERSE]
    if forward.get("steps") != 58 or reverse.get("steps") != 58:
        raise ValueError("Derived different-SP LLE handoffs did not each retire all 58 instructions")
    forward_target = parse_hex(forward["target_frame"], "different_sp.forward.target_frame")
    reverse_caller = parse_hex(reverse["caller_frame"], "different_sp.reverse.caller_frame")
    if forward_target - reverse_caller != NATIVE_FRAME_BYTES:
        raise ValueError("Derived LLE input did not move the child yield exactly one legal frame deeper")

    execution_path = output / "execution-different-sp.json"
    write_json(execution_path, execution)
    variant_receipt = {
        "schema": "psprecomp.gow-coroutine-lle-different-sp-receipt.v1",
        "original_lle_receipt": str((reference_dir / "receipt.json").resolve()),
        "original_lle_receipt_sha256": digest(reference_dir / "receipt.json"),
        "original_source": str(original_source),
        "original_source_sha256": original_source_hash,
        "root_reproduction_receipt": str(root_repro_receipt_path.resolve()),
        "root_reproduction_receipt_sha256": digest(root_repro_receipt_path),
        "current_preflight_execution_json": str(preflight_execution_path.resolve()),
        "current_preflight_execution_file_sha256": digest(preflight_execution_path),
        "exact_frozen_execution_sha256": PINNED_LLE_EXECUTION_SHA256,
        "preflight_compile_command": preflight_compile,
        "preflight_compile_exit_code": preflight_compile_result.returncode,
        "preflight_execute_command": preflight_execute,
        "preflight_executable_sha256": digest(preflight_executable),
        "derived_source": str(derived_source.resolve()),
        "derived_source_sha256": digest(derived_source),
        "derived_executable": str(executable.resolve()),
        "derived_executable_sha256": digest(executable),
        "compile_command": compile_command,
        "compile_exit_code": compile_result.returncode,
        "execute_command": execute_command,
        "execution_json": str(execution_path.resolve()),
        "execution_json_sha256": digest(execution_path),
        "yield_frame_delta": -NATIVE_FRAME_BYTES,
        "caller_bodies_executed_between_handoffs": False,
        "hle_substitution_count": execution["hle_substitution_count"],
    }
    variant_receipt_path = output / "receipt-different-sp.json"
    write_json(variant_receipt_path, variant_receipt)
    variant_receipt["receipt_path"] = str(variant_receipt_path.resolve())
    variant_receipt["receipt_sha256"] = digest(variant_receipt_path)
    return execution, variant_receipt


def derive_main(original: str) -> str:
    anchor = "int main(int argc, char **argv) {\n"
    if original.count(anchor) != 1:
        raise ValueError("rt_main.c entry anchor changed or is ambiguous")
    replacement = (
        "int rt_coroutine_native_run(const char *image_path, const char *output_path, const char *injection, const char *scenario);\n\n"
        "int main(int argc, char **argv) {\n"
        "    if (argc == 6 && !strcmp(argv[1], \"--coroutine-native\")) {\n"
        "        rt_mem_init();\n"
        "        return rt_coroutine_native_run(argv[2], argv[3], argv[4], argv[5]);\n"
        "    }\n"
    )
    return original.replace(anchor, replacement, 1)


def derive_core(original: str) -> str:
    anchor = "RtFunc rt_lookup(uint32_t addr) {\n    size_t lo = 0, hi = rt_funcs_count;\n    addr &= RT_ADDR_MASK;\n"
    replacement = (
        "extern RtFunc rt_coroutine_native_lookup(uint32_t addr);\n\n"
        "RtFunc rt_lookup(uint32_t addr) {\n"
        "    size_t lo = 0, hi = rt_funcs_count;\n"
        "    addr &= RT_ADDR_MASK;\n"
        "    RtFunc native_test_entry = rt_coroutine_native_lookup(addr);\n"
        "    if (native_test_entry) return native_test_entry;\n"
    )
    if original.count(anchor) != 1:
        raise ValueError("rt_core.c lookup anchor changed or is ambiguous")
    return original.replace(anchor, replacement, 1)


def derive_coro(original: str) -> str:
    anchor = "    save_frame(c, frame);\n"
    replacement = anchor + "    c->r[8] = frame;  /* match the original switch's caller-frame $t0 */\n"
    if original.count(anchor) != 1:
        raise ValueError("rt_coro.c save_frame anchor changed or is ambiguous")
    derived = original.replace(anchor, replacement, 1)
    if (derived.count("c->r[8] = frame;") != 1 or
            derived.count("load_frame(c, frame);") != original.count("load_frame(c, frame);")):
        raise ValueError("rt_coro.c caller-frame $t0 derivation is not the unique one-line insertion")
    return derived


def make_environment(output: Path) -> dict[str, str]:
    environment = os.environ.copy()
    locations = {
        "TEMP": output / "tmp",
        "TMP": output / "tmp",
        "TMPDIR": output / "tmp",
        "APPDATA": output / "appdata",
        "LOCALAPPDATA": output / "localappdata",
        "USERPROFILE": output / "home",
        "HOME": output / "home",
        "XDG_CACHE_HOME": output / "localappdata" / "cache",
        "XDG_CONFIG_HOME": output / "appdata",
        "XDG_DATA_HOME": output / "localappdata" / "data",
        "PYTHONPYCACHEPREFIX": output / "localappdata" / "pycache",
    }
    for key, path in locations.items():
        path.mkdir(parents=True, exist_ok=True)
        environment[key] = str(path)
    environment["PYTHONDONTWRITEBYTECODE"] = "1"
    for key in ("CL", "_CL_", "LINK", "_LINK_"):
        environment.pop(key, None)
    return environment


def build_private(source: Path, output: Path, environment: dict[str, str], git: str,
                  prepared_identity: dict[str, Any], profile_receipt: Path) -> dict[str, Any]:
    build_tools = import_build_tools()
    build = source / "build/cmake_full"
    release = build / "gow_rt.dir/Release"
    tlogs = release / "gow_rt.tlog"
    main_source = source / "runtime/rt_main.c"
    core_source = source / "runtime/rt_core.c"
    coro_source = source / "runtime/rt_coro.c"
    driver_source = Path(__file__).resolve().with_suffix(".c")
    main_derived = output / "rt_main_coroutine_native.c"
    core_derived = output / "rt_core_coroutine_native.c"
    coro_derived = output / "rt_coro_source_frame.c"
    driver_derived = output / "coroutine_native.c"
    shutil.copyfile(driver_source, driver_derived)
    main_derived.write_text(derive_main(main_source.read_text(encoding="utf-8")),
                            encoding="utf-8", newline="\n")
    core_derived.write_text(derive_core(core_source.read_text(encoding="utf-8")),
                            encoding="utf-8", newline="\n")
    coro_derived.write_text(derive_coro(coro_source.read_text(encoding="utf-8")),
                            encoding="utf-8", newline="\n")

    initialized, cl, linker = build_tools.vs_environment(output, environment.copy())
    compile_tlog = tlogs / "CL.command.1.tlog"
    compile_specs = [
        (main_source, main_derived, "rt-main-coroutine-native", output / "rt_main_coroutine_native.obj"),
        (core_source, core_derived, "rt-core-coroutine-native", output / "rt_core_coroutine_native.obj"),
        (main_source, driver_derived, "coroutine-native-driver", output / "coroutine_native.obj"),
        (coro_source, coro_derived, "rt-coro-source-frame", output / "rt_coro_source_frame.obj"),
    ]
    compile_records = []
    compile_commands = []
    for original, derived, stem, object_path in compile_specs:
        command, flags = build_tools.compile_command_from_tlog(
            compile_tlog, original, derived, output, stem=stem)
        command[0] = str(cl)
        result = run_process(command, cwd=build, env=initialized,
                             output=output, label=stem)
        if not object_path.is_file():
            raise FileNotFoundError(f"MSVC did not produce {object_path}")
        compile_commands.append(command)
        compile_records.append({"source": str(derived), "source_sha256": digest(derived),
                                "object": str(object_path), "object_sha256": digest(object_path),
                                "compiler_flags": flags, "exit_code": result.returncode})

    link_tlog = tlogs / "link.command.1.tlog"
    lines = build_tools.read_tlog(link_tlog)
    if len(lines) < 4:
        raise ValueError("Frozen Release link log is incomplete")
    original_inputs = build_tools.direct_link_inputs(link_tlog, build)
    baseline_identity = {str(path.resolve()): digest(path) for path in original_inputs}
    baseline_exe = build / "Release/gow_rt_UCUS98653_full.exe"
    baseline_exe_hash = digest(baseline_exe)
    profile_object_paths = {Path(name).stem + ".obj": profile_receipt.parent / (Path(name).stem + ".obj")
                            for name in json.loads(profile_receipt.read_bytes())["objects"]}
    profile_object_identity = {str(path.resolve()): digest(path) for path in profile_object_paths.values()}

    def link_variant(label: str, executable_name: str, *, replace_main: bool,
                     replace_core: bool, coro_object: Path | None, include_driver: bool) -> dict[str, Any]:
        link_flags = lines[1]
        for option, extension in (("OUT", "exe"), ("PDB", "pdb"), ("IMPLIB", "lib")):
            link_flags, count = re.subn(
                rf'(?i)/{option}:"[^"]+"',
                lambda _, option=option, extension=extension: f'/{option}:"{output / (executable_name + "." + extension)}"',
                link_flags, count=1)
            if count != 1:
                raise ValueError(f"Frozen Release link flags lack /{option}")
        objects = list(lines[2:])
        replacements_by_suffix: dict[str, Path] = {}
        if replace_main:
            replacements_by_suffix["gow_rt.dir\\release\\rt_main.obj"] = compile_specs[0][3]
        if replace_core:
            replacements_by_suffix["gow_rt.dir\\release\\rt_core.obj"] = compile_specs[1][3]
        if coro_object is not None:
            replacements_by_suffix["gow_rt.dir\\release\\rt_coro.obj"] = coro_object
        for suffix, replacement in replacements_by_suffix.items():
            matches = [index for index, line in enumerate(objects)
                       if line.replace("/", "\\").lower().endswith(suffix)]
            if len(matches) != 1:
                raise ValueError(f"Expected one frozen link input ending in {suffix}; found {len(matches)}")
            objects[matches[0]] = str(replacement.resolve())
        if include_driver:
            objects.append(str(compile_specs[2][3].resolve()))

        link_response = output / f"link-{label}.rsp"
        link_response.write_text("\n".join([link_flags, *objects]) + "\n",
                                 encoding="utf-8", newline="\n")
        linked_inputs = [{"path": str(path.resolve()), "sha256": digest(path),
                          "role": "pinned-donor-link-input"} for path in original_inputs]
        selected_profile = build_tools.select_profile(
            link_response, linked_inputs, profile_receipt, prepared_identity)
        if not selected_profile or selected_profile["sha256"] != digest(profile_receipt):
            raise ValueError("Selected corrected game profile was not bound into the link response")
        for name, path in profile_object_paths.items():
            linked = [item for item in linked_inputs if Path(item["path"]).name.lower() == name.lower()]
            if len(linked) != 1 or linked[0]["path"] != str(path.resolve()) or linked[0]["sha256"] != digest(path):
                raise ValueError(f"Selected profile object is not the actual unique link input: {name}")

        derived_replacements = {"rt_main.obj": compile_specs[0][3] if replace_main else None,
                                "rt_core.obj": compile_specs[1][3] if replace_core else None,
                                "rt_coro.obj": coro_object}
        for item in linked_inputs:
            name = Path(item["path"]).name.lower()
            if name in {key.lower() for key in profile_object_paths}:
                item["role"] = "selected-game-profile"
            elif name in derived_replacements and derived_replacements[name] is not None:
                path = derived_replacements[name]
                item.update(path=str(path.resolve()), sha256=digest(path), role="private-derived-" + Path(name).stem)
        if include_driver:
            driver_object = compile_specs[2][3]
            linked_inputs.append({"path": str(driver_object.resolve()), "sha256": digest(driver_object),
                                  "role": "private-coroutine-driver"})

        link_command = [str(linker), "/MACHINE:X64", "@" + str(link_response)]
        run_process(link_command, cwd=build, env=initialized, output=output,
                    label=f"link-{label}")
        executable = output / f"{executable_name}.exe"
        if not executable.is_file():
            raise FileNotFoundError(f"MSVC did not create {executable}")
        return {"executable": str(executable.resolve()), "executable_sha256": digest(executable),
                "link_command": link_command, "link_response": str(link_response.resolve()),
                "link_response_sha256": digest(link_response), "linked_inputs": linked_inputs,
                "selected_game_profile": selected_profile}

    original_harness = link_variant("harness-original", "gow-coroutine-native-original",
                                   replace_main=True, replace_core=True, coro_object=None, include_driver=True)
    corrected_harness = link_variant("harness-corrected", "gow-coroutine-native-corrected",
                                     replace_main=True, replace_core=True,
                                     coro_object=compile_specs[3][3], include_driver=True)
    whole_game = link_variant("whole-game-corrected", "gow_rt_UCUS98653_full_coroutine_patch",
                              replace_main=False, replace_core=False,
                              coro_object=compile_specs[3][3], include_driver=False)

    if baseline_exe_hash != digest(baseline_exe):
        raise ValueError("Baseline executable changed during the private links")
    if baseline_identity != {str(path.resolve()): digest(path) for path in original_inputs}:
        raise ValueError("Frozen Release direct link inputs changed during private build")
    if profile_object_identity != {str(path.resolve()): digest(path) for path in profile_object_paths.values()}:
        raise ValueError("Selected profile objects changed during private links")

    return {
        "build_directory": str(build.resolve()),
        "compile_tlog": str(compile_tlog.resolve()),
        "link_tlog": str(link_tlog.resolve()),
        "baseline_executable": {"path": str(baseline_exe.resolve()), "sha256": baseline_exe_hash},
        "baseline_direct_inputs": baseline_identity,
        "baseline_unchanged": True,
        "selected_profile_receipt": {"path": str(profile_receipt.resolve()),
                                      "sha256": digest(profile_receipt)},
        "selected_profile_objects": profile_object_identity,
        "derived_sources": {record["source"]: record["source_sha256"] for record in compile_records},
        "compiled_objects": compile_records,
        "compile_commands": compile_commands,
        "variants": {"original_harness": original_harness,
                     "corrected_harness": corrected_harness,
                     "corrected_whole_game": whole_game},
        "toolchain": {"cl": str(cl), "link": str(linker)},
        "environment": {key: initialized[key] for key in
                        ("TEMP", "TMP", "TMPDIR", "APPDATA", "LOCALAPPDATA", "USERPROFILE", "HOME")},
    }


def parse_hex(value: Any, label: str) -> int:
    if not isinstance(value, str) or not value.startswith("0x"):
        raise ValueError(f"{label} is not a hexadecimal witness")
    return int(value, 16)


def compare_native(reference: dict[str, Any], native: dict[str, Any]) -> list[dict[str, Any]]:
    differences: list[dict[str, Any]] = []

    def check(case: str, field: str, expected: Any, actual: Any) -> None:
        if expected != actual:
            differences.append({"case": case, "field": field, "expected": expected, "actual": actual})

    if native.get("status") != "pass":
        check("report", "status", "pass", native.get("status"))
        return differences
    events = native.get("events", [])
    by_phase = {event.get("phase"): event for event in events if isinstance(event, dict)}
    expected_order = ["parent_before", "child_entry", "child_yield", "parent_after"]
    check("report", "event_order", expected_order, native.get("event_order"))
    check("report", "event_count", 4, len(events))
    check("report", "actual_rt_co_switch_calls", 2, native.get("actual_rt_co_switch_calls"))
    check("report", "co_main_child_entries", 1, native.get("co_main_child_entries"))
    if native.get("parent_uid", 0) <= 0:
        check("report", "parent_uid", "positive actual Kernel UID", native.get("parent_uid"))

    scenarios = {item.get("name"): item for item in reference.get("scenarios", [])}
    forward = scenarios[LLE_SCENARIO_FORWARD]
    reverse = scenarios[LLE_SCENARIO_REVERSE]
    phase_expectations = (
        ("parent_before", forward["registers_before"], "parent_frame", forward),
        ("child_entry", forward["registers_after"], "child_frame", forward),
        ("child_yield", reverse["registers_before"], "child_frame", reverse),
        ("parent_after", reverse["registers_after"], "parent_frame", reverse),
    )
    for phase, expected_state, stack_role, scenario in phase_expectations:
        event = by_phase.get(phase)
        if event is None:
            check(phase, "present", True, False)
            continue
        actual_gpr = [parse_hex(value, phase + ".gpr") for value in event.get("gpr", [])]
        actual_fpr = [parse_hex(value, phase + ".fpr") for value in event.get("fpr", [])]
        expected_gpr = [parse_hex(value, phase + ".expected.gpr") for value in expected_state.get("gpr", [])]
        expected_fpr = [parse_hex(value, phase + ".expected.fpr") for value in expected_state.get("fpr", [])]
        check(phase, "gpr_count", 32, len(actual_gpr))
        check(phase, "fpr_count", 32, len(actual_fpr))
        if len(actual_gpr) == 32 and len(expected_gpr) == 32:
            active_frame = parse_hex(event[stack_role], phase + ".frame")
            if actual_gpr[29] != active_frame + NATIVE_FRAME_BYTES:
                check(phase, "r29_is_owned_frame_end", active_frame + NATIVE_FRAME_BYTES, actual_gpr[29])
            is_forward = phase in ("parent_before", "child_entry")
            native_caller_key, native_target_key = (("parent_frame", "child_frame") if is_forward
                                                    else ("child_frame", "parent_frame"))
            native_caller_frame = parse_hex(event[native_caller_key], phase + ".native_caller_frame")
            native_target_frame = parse_hex(event[native_target_key], phase + ".native_target_frame")
            reference_caller_frame = parse_hex(scenario["caller_frame"], phase + ".reference_caller_frame")
            reference_target_frame = parse_hex(scenario["target_frame"], phase + ".reference_target_frame")
            frame_pointer_map = {
                reference_caller_frame: native_caller_frame,
                reference_target_frame: native_target_frame,
                reference_caller_frame + NATIVE_FRAME_BYTES: native_caller_frame + NATIVE_FRAME_BYTES,
                reference_target_frame + NATIVE_FRAME_BYTES: native_target_frame + NATIVE_FRAME_BYTES,
            }
            expected_gpr = [frame_pointer_map.get(value, value) for value in expected_gpr]
            check(phase, "gpr", expected_gpr, actual_gpr)
        if len(actual_fpr) == 32 and len(expected_fpr) == 32:
            check(phase, "fpr", expected_fpr, actual_fpr)
        check(phase, "scheduler_thread_matches", True, event.get("scheduler_thread_matches"))
        check(phase, "uid", native.get("parent_uid"), event.get("uid"))
    event_parent = by_phase.get("parent_before", {})
    event_child_entry = by_phase.get("child_entry", {})
    event_child_yield = by_phase.get("child_yield", {})
    event_parent_after = by_phase.get("parent_after", {})

    check("parent_before", "parent_fiber_active", True, event_parent.get("parent_fiber_active"))
    check("child_entry", "parent_fiber_active", False, event_child_entry.get("parent_fiber_active"))
    check("child_yield", "parent_fiber_active", False, event_child_yield.get("parent_fiber_active"))
    check("parent_after", "parent_fiber_active", True, event_parent_after.get("parent_fiber_active"))
    check("parent_before", "swap_slot_targets_child_frame", parse_hex(event_parent.get("child_frame", "0x0"), "child_frame"),
          parse_hex(event_parent.get("swap_slot", "0x0"), "swap_slot"))
    check("child_entry", "swap_slot_targets_parent_frame", parse_hex(event_child_entry.get("parent_frame", "0x0"), "parent_frame"),
          parse_hex(event_child_entry.get("swap_slot", "0x0"), "swap_slot"))
    check("child_yield", "swap_slot_targets_parent_frame", parse_hex(event_child_yield.get("parent_frame", "0x0"), "parent_frame"),
          parse_hex(event_child_yield.get("swap_slot", "0x0"), "swap_slot"))
    check("parent_after", "swap_slot_targets_child_frame", parse_hex(event_parent_after.get("child_frame", "0x0"), "child_frame"),
          parse_hex(event_parent_after.get("swap_slot", "0x0"), "swap_slot"))
    object_values = [parse_hex(event.get("object_slot", "0x0"), "object_slot") for event in
                     (event_parent, event_child_entry, event_child_yield, event_parent_after)]
    check("report", "current_object_stable", True, len(set(object_values)) == 1 and object_values[0] != 0)

    check("forward", "parent_frame_after", forward["frame_memory"]["caller_after"],
          event_child_entry.get("parent_frame_words"))
    check("forward", "parent_frame_before", forward["frame_memory"]["caller_before"],
          event_parent.get("parent_frame_words"))
    check("forward", "target_frame_unchanged_at_entry", forward["frame_memory"]["target_before"],
          event_child_entry.get("child_frame_words"))
    check("forward", "target_frame_before", forward["frame_memory"]["target_before"],
          event_parent.get("child_frame_words"))
    check("reverse", "caller_frame_before", reverse["frame_memory"]["caller_before"],
          event_child_yield.get("child_frame_words"))
    check("reverse", "target_frame_before", reverse["frame_memory"]["target_before"],
          event_child_yield.get("parent_frame_words"))
    check("reverse", "caller_frame_after", reverse["frame_memory"]["caller_after"],
          event_parent_after.get("child_frame_words"))
    check("reverse", "target_frame_unchanged", reverse["frame_memory"]["target_after"],
          event_parent_after.get("parent_frame_words"))
    check("reverse", "parent_target_frame_matches_forward_save",
          forward["frame_memory"]["caller_after"], reverse["frame_memory"]["target_before"])
    return differences


def frame_pointer_normalization(reference: dict[str, Any], native: dict[str, Any]) -> list[dict[str, Any]]:
    scenarios = {item.get("name"): item for item in reference.get("scenarios", [])}
    events = {item.get("phase"): item for item in native.get("events", []) if isinstance(item, dict)}
    mapping: list[dict[str, Any]] = []
    for phase, scenario_name, is_forward in (
        ("parent_before", LLE_SCENARIO_FORWARD, True),
        ("child_entry", LLE_SCENARIO_FORWARD, True),
        ("child_yield", LLE_SCENARIO_REVERSE, False),
        ("parent_after", LLE_SCENARIO_REVERSE, False),
    ):
        scenario, event = scenarios[scenario_name], events[phase]
        native_caller_key, native_target_key = (("parent_frame", "child_frame") if is_forward
                                                else ("child_frame", "parent_frame"))
        mapping.append({
            "phase": phase,
            "reference_caller_frame": scenario["caller_frame"],
            "native_caller_frame": event[native_caller_key],
            "reference_target_frame": scenario["target_frame"],
            "native_target_frame": event[native_target_key],
            "register_pointer_values_normalized": ["frame_base", "frame_end"],
        })
    return mapping


def require_original_r8_mismatch(differences: list[dict[str, Any]], native: dict[str, Any]) -> None:
    expected_phases = {"child_entry", "child_yield", "parent_after"}
    if len(differences) != len(expected_phases):
        raise ValueError(f"Pinned original helper had an unexpected mismatch count: {differences}")
    events = {event["phase"]: event for event in native.get("events", [])}
    seen: set[str] = set()
    for difference in differences:
        phase = difference.get("case")
        if phase not in expected_phases or difference.get("field") != "gpr":
            raise ValueError(f"Pinned original helper mismatch is not the expected $t0 difference: {difference}")
        expected, actual = difference.get("expected"), difference.get("actual")
        if not isinstance(expected, list) or not isinstance(actual, list) or len(expected) != 32 or len(actual) != 32:
            raise ValueError(f"Pinned original helper has malformed GPR evidence: {difference}")
        mismatching_indices = [index for index in range(32) if expected[index] != actual[index]]
        frame_key = "child_frame" if phase == "parent_after" else "parent_frame"
        expected_r8 = parse_hex(events[phase][frame_key], phase + ".expected_r8_frame")
        if mismatching_indices != [8] or expected[8] != expected_r8 or actual[8] != 0x11200808:
            raise ValueError(f"Pinned original helper $t0 mismatch differs from the observed frame pointer: {difference}")
        seen.add(phase)
    if seen != expected_phases:
        raise ValueError(f"Pinned original helper did not expose all three expected $t0 observations: {seen}")


def execute_case(build: dict[str, Any], image: Path, output: Path, environment: dict[str, str],
                 variant: str, injection: str, scenario: str = "frozen") -> tuple[dict[str, Any], dict[str, Any]]:
    executable = build["variants"][variant]["executable"]
    report = output / f"native-{variant}-{scenario}-{injection}.json"
    label = f"run-{variant}-{scenario}-{injection}"
    command = [executable, "--coroutine-native", str(image), str(report), injection, scenario]
    completed = run_process(command, cwd=output, env=environment, output=output,
                            label=label, timeout=20, check=False)
    if completed.returncode != 0:
        raise RuntimeError(f"native {variant}/{injection} run exited {completed.returncode}")
    native = json.loads(report.read_bytes())
    return native, {"command": command, "exit_code": completed.returncode,
                    "variant": variant, "executable_sha256": digest(Path(executable)),
                    "report": str(report.resolve()), "report_sha256": digest(report),
                    "stdout_sha256": digest(output / f"{label}.stdout.log"),
                    "stderr_sha256": digest(output / f"{label}.stderr.log")}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=PRIVATE_ROOT / "upstream")
    parser.add_argument("--adaptation-receipt", type=Path, default=PRIVATE_ROOT / "adaptation-01/receipt.json")
    parser.add_argument("--reference-dir", type=Path, default=REFERENCE_DIR)
    parser.add_argument("--profile-build", type=Path, default=DEFAULT_PROFILE_RECEIPT,
                        help="corrected UCUS98653 profile receipt; its two generated objects replace baseline link inputs")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    source, adaptation, reference_dir, output = (path.resolve() for path in
                                                  (args.source, args.adaptation_receipt,
                                                   args.reference_dir, args.output))
    profile_receipt = args.profile_build.resolve()
    if output.drive.upper() != "G:" or not is_under(output, PRIVATE_ROOT) or not output.name.startswith(OUTPUT_PREFIX):
        parser.error(f"--output must be a new {OUTPUT_PREFIX}* directory under {PRIVATE_ROOT}")
    if not is_under(source, PRIVATE_ROOT) or source.name.lower() != "upstream":
        parser.error("--source must be the private upstream candidate under the task root")
    if not is_under(reference_dir, PRIVATE_ROOT) or reference_dir.name != "coroutine-lle-04":
        parser.error("--reference-dir must name the frozen private coroutine-lle-04 run")
    if not is_under(profile_receipt, PRIVATE_ROOT):
        parser.error("--profile-build must name a private profile receipt under the task root")
    if output.exists():
        parser.error(f"--output already exists: {output}")

    try:
        git = shutil.which("git")
        if not git:
            raise FileNotFoundError("git is required to verify the pinned donor source")
        donor_identity = verify_donor(source, adaptation, git)
        prepared_identity, profile_identity = verify_profile_build(
            source, adaptation, profile_receipt, git)
        reference, reference_receipt, image = verify_lle_reference(reference_dir)
        if not image.is_file() or digest(image) != PINNED_IMAGE_SHA256:
            raise ValueError("Pinned game image is missing or changed")
        switch_disassembly = disassemble_switch_image(image, reference_receipt)
        output.mkdir(parents=True, exist_ok=False)
        environment = make_environment(output)
        different_sp_reference, different_sp_reference_receipt = build_different_sp_reference(
            reference_dir, reference_receipt, output, environment)
        build = build_private(source, output, environment, git, prepared_identity, profile_receipt)

        original, original_run = execute_case(build, image, output, environment, "original_harness", "none")
        original_differences = compare_native(reference, original)
        require_original_r8_mismatch(original_differences, original)
        positive, positive_run = execute_case(build, image, output, environment, "corrected_harness", "none")
        positive_differences = compare_native(reference, positive)
        different_sp_original, different_sp_original_run = execute_case(
            build, image, output, environment, "original_harness", "none", "different-sp")
        different_sp_original_differences = compare_native(different_sp_reference, different_sp_original)
        require_original_r8_mismatch(different_sp_original_differences, different_sp_original)
        different_sp_positive, different_sp_positive_run = execute_case(
            build, image, output, environment, "corrected_harness", "none", "different-sp")
        different_sp_differences = compare_native(different_sp_reference, different_sp_positive)
        wrong_register, wrong_register_run = execute_case(
            build, image, output, environment, "corrected_harness", "wrong-register")
        wrong_register_differences = compare_native(reference, wrong_register)
        if not any(item.get("case") == "child_entry" and item.get("field") == "gpr" for item in wrong_register_differences):
            raise ValueError("Injected restored-register mismatch was not rejected by the comparison")

        wrong_frame, wrong_frame_run = execute_case(
            build, image, output, environment, "corrected_harness", "wrong-frame")
        wrong_frame_differences = compare_native(reference, wrong_frame)
        if not any(item.get("case") == "reverse" and item.get("field") == "target_frame_unchanged"
                   for item in wrong_frame_differences):
            raise ValueError("Injected frame-write mismatch was not rejected by the comparison")

        for run, comparison_reference, comparison_image in (
            (original_run, reference, reference_dir / "execution.json"),
            (positive_run, reference, reference_dir / "execution.json"),
            (different_sp_original_run, different_sp_reference,
             Path(different_sp_reference_receipt["execution_json"])),
            (different_sp_positive_run, different_sp_reference,
             Path(different_sp_reference_receipt["execution_json"])),
            (wrong_register_run, reference, reference_dir / "execution.json"),
            (wrong_frame_run, reference, reference_dir / "execution.json"),
        ):
            native = json.loads(Path(run["report"]).read_bytes())
            comparison = {
                "schema": "psprecomp.gow-coroutine.native-comparison.v1",
                "matched": not compare_native(comparison_reference, native),
                "reference_sha256": digest(comparison_image),
                "native_sha256": run["report_sha256"],
                "frame_pointer_normalization": frame_pointer_normalization(comparison_reference, native),
                "differences": compare_native(comparison_reference, native),
            }
            comparison_path = output / (Path(run["report"]).stem + "-comparison.json")
            write_json(comparison_path, comparison)
            run["comparison"] = str(comparison_path.resolve())
            run["comparison_sha256"] = digest(comparison_path)

        receipt = {
            "schema": "psprecomp.gow-coroutine.native-contract.v1",
            "status": "completed" if not positive_differences and not different_sp_differences else "nonconforming",
            "pin": PIN,
            "donor_identity": donor_identity,
            "selected_profile_identity": profile_identity,
            "reference_execution": str((reference_dir / "execution.json").resolve()),
            "reference_sha256": digest(reference_dir / "execution.json"),
            "reference_receipt": str((reference_dir / "receipt.json").resolve()),
            "reference_receipt_sha256": digest(reference_dir / "receipt.json"),
            "different_sp_reference_receipt": different_sp_reference_receipt,
            "reference_routine_sha256": reference_receipt.get("routine_sha256"),
            "owned_image": str(image),
            "owned_image_sha256": digest(image),
            "owned_image_size": image.stat().st_size,
            "switch_instruction_witness": switch_disassembly,
            "native_r8_correction": {
                "derived_source": "rt_coro.c inserts `c->r[8] = frame;` immediately after save_frame(c, frame)",
                "original_image_assignment": "0x08A1581C: or $t0, $sp, $zero",
                "load_frame_unchanged": True,
            },
            "build": build,
            "dispatch_contract": {
                "switch": "actual donor rt_co_switch; original helper and one-line private rt_coro.c corrected variant are linked separately",
                "scheduler": "actual k_thread_create/k_thread_start/k_run_scheduler",
                "thread_identity": "real KThread UID and allocator-owned PSP stack; child uses rt_co_switch host fiber",
                "coroutine_entry": "rt_core.c private lookup redirects the LLE target continuation only to the synthetic child driver",
                "caller_bodies_executed_between_handoffs": False,
                "native_mips_steps": 0,
                "reference_mips_steps_per_handoff": 58,
                "frame_pointer_normalization": "exact frame-base and frame-end GPR pointer values map by caller/target role; every other GPR/FPR remains exact",
                "frame_pointer_mappings": frame_pointer_normalization(reference, positive),
                "object_slot_normalization": "native slot contains a live k_alloc-owned game-object address; reference uses a distinct synthetic object token",
            },
            "original_helper": {"run": original_run,
                                "expected_source_backed_mismatch": "GPR8 remains seeded instead of matching the swapped frame pointer",
                                "conforms": not original_differences,
                                "differences": original_differences},
            "positive": {"run": positive_run, "matched": not positive_differences,
                         "differences": positive_differences},
            "different_sp_original_helper": {
                "run": different_sp_original_run,
                "expected_source_backed_mismatch": "GPR8 remains seeded instead of matching the one-frame-deeper caller frame",
                "conforms": not different_sp_original_differences,
                "differences": different_sp_original_differences,
            },
            "different_sp_positive": {"run": different_sp_positive_run,
                                       "matched": not different_sp_differences,
                                       "differences": different_sp_differences},
            "negative_register": {"run": wrong_register_run, "rejected": True,
                                  "differences": wrong_register_differences},
            "negative_frame": {"run": wrong_frame_run, "rejected": True,
                               "differences": wrong_frame_differences},
            "scope": "the frozen forward/reverse pair plus a generated strict-LLE input with the child yield frame one 0x60-byte frame below its initial frame; no game rendering or caller bodies; corrected private helper is also linked into a separate whole-game executable",
        }
        write_json(output / "receipt.json", receipt)
        print(json.dumps({"status": receipt["status"],
                          "original_helper_conforms": not original_differences,
                          "corrected_helper_matches": not positive_differences,
                          "different_sp_helper_matches": not different_sp_differences,
                          "whole_game_executable_sha256": build["variants"]["corrected_whole_game"]["executable_sha256"],
                          "positive_match": not positive_differences, "wrong_register_rejected": True,
                          "wrong_frame_rejected": True}, sort_keys=True))
        return 0 if not positive_differences and not different_sp_differences else 1
    except (OSError, ValueError, RuntimeError, json.JSONDecodeError,
            subprocess.TimeoutExpired) as error:
        if output.exists():
            write_json(output / "receipt.json", {"schema": "psprecomp.gow-coroutine.native-contract.v1",
                                                  "status": "failed", "pin": PIN,
                                                  "error": str(error)})
        print(json.dumps({"status": "failed", "error": str(error)}), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
