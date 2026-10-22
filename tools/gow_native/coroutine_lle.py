#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the exact GoW coroutine-switch MIPS routine through the strict interpreter.

Example (all generated output stays under the private G: root):
  python tools/gow_native/coroutine_lle.py --image G:\\Temp\\Codex\\psprecomp\\gow-exact-candidate-20261022\\upstream\\build\\gen\\UCUS98653_full\\image.bin --image-sha256 32edfaf9a10cd3e8a03eb2bc7b47db6f9f267afe9b2528653d3855aed0741eeb --routine-start 0x08A157B8 --routine-end 0x08A158A0 --max-instructions 58 --output G:\\Temp\\Codex\\psprecomp\\gow-exact-candidate-20261022\\coroutine-lle-01
"""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
from typing import Any


PRIVATE_ROOT = Path(r"G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022")
PINNED_DONOR_REVISION = "ef886b037bf936921835f563e03008dea87dfa3e"
PINNED_ELF_SHA256 = "7498bed2471b920040108077a0141c7dd3126c0d1c98c3b529e3d274ea89d9a2"
PINNED_IMAGE_SHA256 = "32edfaf9a10cd3e8a03eb2bc7b47db6f9f267afe9b2528653d3855aed0741eeb"
PINNED_IMAGE_BYTES = 3_590_780
IMAGE_BASE = 0x08804000
ROUTINE_START = 0x08A157B8
ROUTINE_END = 0x08A158A0
MAX_INSTRUCTIONS = 64
EXPECTED_INSTRUCTIONS = 58
LEGAL_SWITCH_CALLERS = {
    "f_088DA2EC->0x088DA35C",
    "f_088DD3D8->0x088DD740",
    "f_088DF128->0x088DF1F8",
    "f_088E45A0->0x088E45F0",
    "f_088E3B5C->0x088E3C8C",
}
CALLSITE_EVIDENCE = [
    {"caller": "f_088DA2EC", "return_pc": "0x088DA35C", "source": "code_029.c", "delay_slot": "nop"},
    {"caller": "f_088DD3D8", "return_pc": "0x088DD740", "source": "code_029.c", "delay_slot": "nop"},
    {"caller": "f_088DF128", "return_pc": "0x088DF1F8", "source": "code_029.c", "delay_slot": "nop"},
    {"caller": "f_088E45A0", "return_pc": "0x088E45F0", "source": "code_030.c", "delay_slot": "nop"},
    {"caller": "f_088E3B5C", "return_pc": "0x088E3C8C", "source": "code_030.c", "delay_slot": "nop"},
]


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def parse_address(value: str) -> int:
    try:
        result = int(value, 0)
    except ValueError as error:
        raise argparse.ArgumentTypeError(f"invalid address: {value}") from error
    if not 0 <= result <= 0xFFFFFFFF:
        raise argparse.ArgumentTypeError("address must fit in 32 bits")
    return result


def resolve_g_path(value: str, label: str) -> Path:
    path = Path(value).expanduser().resolve()
    if path.drive.upper() != "G:":
        raise ValueError(f"{label} must resolve to G: storage, got {path}")
    return path


def under_private_root(path: Path) -> bool:
    try:
        path.relative_to(PRIVATE_ROOT.resolve())
        return True
    except ValueError:
        return False


def write_json(path: Path, value: Any) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8", newline="\n")


def compiler_from_cache(repository: Path) -> Path:
    cache = repository / "build-native-services" / "CMakeCache.txt"
    if not cache.is_file():
        raise ValueError(f"existing maintained interpreter build cache is missing: {cache}")
    match = re.search(r"^CMAKE_CXX_COMPILER:FILEPATH=(.+)$",
                      cache.read_text(encoding="utf-8", errors="replace"),
                      re.MULTILINE)
    if not match:
        raise ValueError("CMake cache does not identify the strict interpreter compiler")
    compiler = Path(match.group(1).strip()).resolve()
    if not compiler.is_file():
        raise ValueError(f"maintained interpreter compiler is missing: {compiler}")
    return compiler


def make_environment(output: Path, compiler: Path) -> dict[str, str]:
    environment = os.environ.copy()
    scratch = output / "tmp"
    appdata = output / "appdata"
    localappdata = output / "localappdata"
    environment.update({
        "TEMP": str(scratch),
        "TMP": str(scratch),
        "APPDATA": str(appdata),
        "LOCALAPPDATA": str(localappdata),
        "XDG_CACHE_HOME": str(localappdata / "cache"),
        "XDG_CONFIG_HOME": str(appdata),
        "XDG_DATA_HOME": str(localappdata / "data"),
        "PYTHONDONTWRITEBYTECODE": "1",
        "PYTHONPYCACHEPREFIX": str(localappdata / "pycache"),
        "PATH": str(compiler.parent) + os.pathsep + environment.get("PATH", ""),
    })
    return environment


def compile_harness(repository: Path, output: Path, compiler: Path,
                    environment: dict[str, str]) -> tuple[Path, list[str], float]:
    source = Path(__file__).resolve().with_suffix(".cpp")
    build_root = repository / "build-native-services"
    interpreter_archive = build_root / "runtime" / "src" / "cpu" / "libpsp-cpu-executor.a"
    isa_archive = build_root / "recompiler" / "isa" / "libpsprecomp_allegrex_isa.a"
    generated_headers = build_root / "recompiler" / "isa" / "generated"
    for file_path, label in ((source, "harness source"),
                             (interpreter_archive, "strict interpreter archive"),
                             (isa_archive, "Allegrex ISA archive"),
                             (generated_headers / "allegrex_isa.generated.h",
                              "generated ISA header")):
        if not file_path.is_file():
            raise ValueError(f"{label} is missing: {file_path}")
    executable = output / "coroutine_lle.exe"
    command = [
        str(compiler), "-std=c++17", "-O2", "-DNDEBUG", "-Wall", "-Wextra",
        "-Wpedantic", "-Werror", "-I" + str(repository / "runtime" / "src" / "cpu"),
        "-I" + str(generated_headers), str(source), str(interpreter_archive),
        str(isa_archive), "-o", str(executable),
    ]
    started = time.monotonic()
    completed = subprocess.run(
        command, cwd=str(repository), env=environment, capture_output=True,
        text=True, encoding="utf-8", errors="replace", timeout=120,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0), check=False)
    elapsed = time.monotonic() - started
    (output / "build.stdout.log").write_text(completed.stdout, encoding="utf-8")
    (output / "build.stderr.log").write_text(completed.stderr, encoding="utf-8")
    if completed.returncode != 0:
        raise RuntimeError(f"standalone interpreter harness build failed: {completed.returncode}")
    return executable, command, elapsed


def validate_execution(result: Any, max_instructions: int) -> None:
    if not isinstance(result, dict):
        raise ValueError("interpreter harness did not return a JSON object")
    if result.get("status") != "pass" or result.get("hle_substitution_count") != 0:
        raise ValueError("interpreter harness did not prove a zero-HLE LLE run")
    if result.get("engine") != "psprecomp::cpu::Interpreter::step":
        raise ValueError("execution did not use the maintained strict interpreter API")
    if result.get("routine") != {
            "start": f"0x{ROUTINE_START:08X}",
            "end": f"0x{ROUTINE_END:08X}",
            "bytes": ROUTINE_END - ROUTINE_START}:
        raise ValueError("execution range does not match pinned routine metadata")
    if result.get("max_steps") != max_instructions:
        raise ValueError("interpreter step cap mismatch")
    scenarios = result.get("scenarios")
    if not isinstance(scenarios, list) or len(scenarios) != 3:
        raise ValueError("expected two distinct context fixtures and one reciprocal run")
    names = {scenario.get("name") for scenario in scenarios if isinstance(scenario, dict)}
    if names != {"caller-a-to-target-b", "roundtrip-a-to-b", "roundtrip-b-to-a"}:
        raise ValueError("expected independent switch and reciprocal roundtrip results")
    for scenario in scenarios:
        caller_pair = f"{scenario.get('caller_function')}->{scenario.get('caller_ra')}"
        target_pair = f"{scenario.get('target_function')}->{scenario.get('target_ra')}"
        if caller_pair not in LEGAL_SWITCH_CALLERS or target_pair not in LEGAL_SWITCH_CALLERS:
            raise ValueError(f"fixture contains a non-source-backed switch caller in {scenario.get('name')}")
        if scenario.get("steps") != EXPECTED_INSTRUCTIONS:
            raise ValueError(f"unexpected instruction count in {scenario.get('name')}")
        boundary = scenario.get("return_boundary", {})
        if boundary.get("pc") != scenario.get("target_ra") or boundary.get("in_delay_slot") is not False:
            raise ValueError(f"return-to-PC boundary mismatch in {scenario.get('name')}")
        if len(scenario.get("pc_trace", [])) > max_instructions:
            raise ValueError("execution exceeded its caller-supplied instruction cap")
        if scenario.get("checks", {}).values() and not all(scenario["checks"].values()):
            raise ValueError(f"contract check failed in {scenario.get('name')}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", required=True, help="pinned generated UCUS98653 image.bin on G:")
    parser.add_argument("--image-sha256", required=True, help="expected SHA-256 of the exact input image")
    parser.add_argument("--routine-start", type=parse_address, default=ROUTINE_START,
                        help="guest start address; this driver is pinned to 0x08A157B8")
    parser.add_argument("--routine-end", type=parse_address, default=ROUTINE_END,
                        help="exclusive guest end address; pinned to 0x08A158A0")
    parser.add_argument("--max-instructions", type=int, default=EXPECTED_INSTRUCTIONS,
                        help="strict maximum of 64 retired guest instructions")
    parser.add_argument("--output", required=True,
                        help="fresh coroutine-lle-* directory under the private G: task root")
    args = parser.parse_args()

    output: Path | None = None
    receipt: dict[str, Any] = {
        "schema": "psprecomp.gow-coroutine-lle-receipt.v1",
        "status": "rejected_before_execution",
        "donor_revision": PINNED_DONOR_REVISION,
        "original_elf_sha256": PINNED_ELF_SHA256,
        "routine_start": f"0x{ROUTINE_START:08X}",
        "routine_end_exclusive": f"0x{ROUTINE_END:08X}",
        "expected_instruction_count": EXPECTED_INSTRUCTIONS,
        "hle_substitution_count": 0,
        "synthetic_firmware_boot": False,
        "muted": True,
        "window": False,
        "renderer": "none",
    }
    try:
        repository = Path(__file__).resolve().parents[2]
        image = resolve_g_path(args.image, "image.bin")
        output = resolve_g_path(args.output, "output")
        if not under_private_root(output) or not output.name.startswith("coroutine-lle-"):
            raise ValueError(f"output must be a new coroutine-lle-* directory under {PRIVATE_ROOT}")
        if args.routine_start != ROUTINE_START or args.routine_end != ROUTINE_END:
            raise ValueError("requested instruction range must exactly match the pinned routine range")
        if args.max_instructions < EXPECTED_INSTRUCTIONS or args.max_instructions > MAX_INSTRUCTIONS:
            raise ValueError("instruction cap must be between 58 and 64")
        if args.image_sha256.lower() != PINNED_IMAGE_SHA256:
            raise ValueError("expected image hash does not match the pinned owned image")
        if not image.is_file() or image.stat().st_size != PINNED_IMAGE_BYTES:
            raise ValueError("image.bin is missing or does not have the pinned size")
        actual_image_sha256 = sha256_file(image)
        if actual_image_sha256 != PINNED_IMAGE_SHA256:
            raise ValueError(f"image.bin SHA-256 mismatch: {actual_image_sha256}")
        if image.stat().st_size < (ROUTINE_END - IMAGE_BASE):
            raise ValueError("pinned routine range exceeds the image bounds")
        with image.open("rb") as image_file:
            image_file.seek(ROUTINE_START - IMAGE_BASE)
            routine_bytes = image_file.read(ROUTINE_END - ROUTINE_START)
        if len(routine_bytes) != ROUTINE_END - ROUTINE_START:
            raise ValueError("pinned routine bytes could not be read from image")
        routine_sha256 = hashlib.sha256(routine_bytes).hexdigest()

        output.mkdir(parents=True, exist_ok=False)
        for child in ("tmp", "appdata", "localappdata"):
            (output / child).mkdir()
        compiler = compiler_from_cache(repository)
        environment = make_environment(output, compiler)
        binary, compile_command, compile_seconds = compile_harness(
            repository, output, compiler, environment)
        command = [
            str(binary), "--image", str(image),
            "--routine-start", hex(ROUTINE_START),
            "--routine-end", hex(ROUTINE_END),
            "--max-steps", str(args.max_instructions),
        ]
        started_utc = datetime.now(timezone.utc).isoformat()
        started = time.monotonic()
        completed = subprocess.run(
            command, cwd=str(output), env=environment, capture_output=True,
            text=True, encoding="utf-8", errors="replace", timeout=30,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0), check=False)
        elapsed_seconds = time.monotonic() - started
        (output / "stdout.log").write_text(completed.stdout, encoding="utf-8")
        (output / "stderr.log").write_text(completed.stderr, encoding="utf-8")
        if completed.returncode != 0:
            raise RuntimeError(f"strict interpreter returned {completed.returncode}: {completed.stderr.strip()}")
        execution = json.loads(completed.stdout)
        validate_execution(execution, args.max_instructions)
        write_json(output / "execution.json", execution)
        receipt.update({
            "status": "completed",
            "image": str(image),
            "image_size": image.stat().st_size,
            "image_sha256": actual_image_sha256,
            "requested_image_sha256": args.image_sha256.lower(),
            "routine_file_offset": ROUTINE_START - IMAGE_BASE,
            "routine_byte_count": ROUTINE_END - ROUTINE_START,
            "routine_sha256": routine_sha256,
            "max_instructions": args.max_instructions,
            "callsite_evidence": CALLSITE_EVIDENCE,
            "fixture_contexts": "synthetic GPR/FPR and 0x60-byte frames seeded at real generated switch call continuations; not gameplay RAM captures",
            "caller_bodies_executed_between_handoffs": False,
            "cpu_state_entry_profile": "PspProcess (CU1 enabled)",
            "compiler": str(compiler),
            "interpreter_archive": str(repository / "build-native-services" / "runtime" / "src" / "cpu" / "libpsp-cpu-executor.a"),
            "isa_archive": str(repository / "build-native-services" / "recompiler" / "isa" / "libpsprecomp_allegrex_isa.a"),
            "interpreter_archive_sha256": sha256_file(repository / "build-native-services/runtime/src/cpu/libpsp-cpu-executor.a"),
            "isa_archive_sha256": sha256_file(repository / "build-native-services/recompiler/isa/libpsprecomp_allegrex_isa.a"),
            "isa_header_sha256": sha256_file(repository / "build-native-services/recompiler/isa/generated/allegrex_isa.generated.h"),
            "compiler_sha256": sha256_file(compiler),
            "harness": str(binary),
            "harness_sha256": sha256_file(binary),
            "harness_source_sha256": sha256_file(Path(__file__).resolve().with_suffix(".cpp")),
            "compile_command": compile_command,
            "execute_command": command,
            "compile_elapsed_seconds": round(compile_seconds, 3),
            "execution_elapsed_seconds": round(elapsed_seconds, 3),
            "execution_json": str(output / "execution.json"),
            "execution_json_sha256": sha256_file(output / "execution.json"),
            "stdout_sha256": sha256_file(output / "stdout.log"),
            "stderr_sha256": sha256_file(output / "stderr.log"),
            "started_utc": started_utc,
            "completed_utc": datetime.now(timezone.utc).isoformat(),
        })
        write_json(output / "receipt.json", receipt)
        print(json.dumps({'status': receipt['status'], 'execution_json_sha256': receipt['execution_json_sha256'],
                          'receipt': str(output / 'receipt.json')}))
        return 0
    except (OSError, ValueError, RuntimeError, json.JSONDecodeError,
            subprocess.TimeoutExpired) as error:
        receipt["status"] = "failed"
        receipt["error"] = str(error)
        if output is not None and output.exists():
            try:
                write_json(output / "receipt.json", receipt)
            except OSError as receipt_error:
                print('Could not preserve failure receipt: ' + str(receipt_error), file=sys.stderr)
        print(json.dumps(receipt, indent=2, sort_keys=True), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
