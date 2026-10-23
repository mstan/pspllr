#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the pinned JPCSP software GE reference for GoW's CPU-write RTT pair.

Invoke with an absolute Python 3.12 executable and ``-X utf8``. Packet and texel
inputs mirror the hash-pinned GoW adapter; only the software GE implementation
and expected memory output are independent.

Host reproduction uses
``C:\\Users\\Matthew\\AppData\\Local\\Programs\\Python\\Python312\\python.exe -X utf8``.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Any


EXPECTED_REVISION = "cd20cf312b358b4260f26f6754f9c62926c70ba6"
EXPECTED_ARCHIVE_SHA256 = "e9ccee62d314db6e5e869b002f6a0493f200f28fcac955340b4cf19a98462297"
EXPECTED_JAR_SHA256 = "cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d"
EXPECTED_GPU_ADAPTER_SHA256 = "bf25f061029e29918ccbfbdffdef2431b0f2f066c6009a71e30f5ae1b64a9127"
DEFAULT_REFERENCE_ROOT = Path(r"F:\Projects\psprecomp\jpcsp-reference\20260907-02")
DEFAULT_TASK_ROOT = Path(r"G:\Temp\Codex\psprecomp\ge-rtt-20261023")
SPAN_BYTES = 512 * 512 * 4
DEFAULT_ADDRESSES = {
    "source_list": 0x08B70B00,
    "target_list": 0x08B70C00,
    "source_vertices": 0x08B70D00,
    "target_vertices": 0x08B70E00,
}
RAW_FILES = (
    "source-initial-before-first-list.bin",
    "destination-initial-before-first-list.bin",
    "source-after-first-list-before-cpu.bin",
    "source-texture-after-cpu-and-second-list.bin",
    "destination-after-second-list.bin",
)
COMPARE_FLAGS = {
    "source-after-first-list-before-cpu": "candidate_source_before_cpu",
    "source-texture-after-cpu-and-second-list": "candidate_source_texture",
    "destination-after-second-list": "candidate_destination",
}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def resolve_reference_root(path: Path) -> tuple[Path, Path, Path, dict[str, Any]]:
    root = path.resolve(strict=True)
    manifest_path = root / "build-manifest.json"
    source = root / "source"
    jar = source / "bin" / "jpcsp.jar"
    for required in (manifest_path, source, jar):
        if not required.exists():
            raise FileNotFoundError(f"Pinned JPCSP reference is missing {required}")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("revision") != EXPECTED_REVISION:
        raise ValueError("Pinned JPCSP source revision does not match this adapter")
    if manifest.get("source_archive_sha256") != EXPECTED_ARCHIVE_SHA256:
        raise ValueError("Pinned JPCSP source archive hash does not match this adapter")
    if manifest.get("jar_sha256", "").lower() != EXPECTED_JAR_SHA256:
        raise ValueError("JPCSP manifest JAR hash does not match this adapter")
    if sha256(jar) != EXPECTED_JAR_SHA256:
        raise ValueError("Pinned JPCSP runtime JAR hash mismatch")
    return root, source, jar, manifest


def require_python312() -> None:
    if sys.version_info[:2] != (3, 12) or sys.flags.utf8_mode != 1:
        raise RuntimeError("Use an absolute Python 3.12 interpreter with -X utf8")


def resolve_gpu_adapter_source() -> tuple[Path, str]:
    source = Path(__file__).resolve().parents[2] / "gow_native" / "gpu_contract.c"
    digest = sha256(source.resolve(strict=True))
    if digest != EXPECTED_GPU_ADAPTER_SHA256:
        raise ValueError(f"GoW RTT fixture input source changed from its pinned SHA-256: {source}")
    return source.resolve(), digest


def ensure_output(path: Path, task_root: Path) -> Path:
    private_root = task_root.resolve(strict=True)
    output = path.resolve()
    if private_root.drive.upper() != "G:" or output.drive.upper() != "G:":
        raise ValueError("Generated reference output and scratch must remain on G:")
    if os.path.commonpath((str(private_root), str(output))).casefold() != str(private_root).casefold():
        raise ValueError(f"Output must remain under the G: task root {private_root}")
    if output == private_root or output.exists():
        raise FileExistsError("Choose a fresh run-specific child output directory")
    output.mkdir(parents=True)
    return output


def redirected_environment(root: Path) -> dict[str, str]:
    env = os.environ.copy()
    path_names = ("tmp", "appdata", "localappdata", "userprofile", "home", "prefs",
                  "cache", "config", "data", "logs")
    for name in path_names:
        (root / name).mkdir(parents=True, exist_ok=True)
    path_values = {
        "TEMP": root / "tmp",
        "TMP": root / "tmp",
        "TMPDIR": root / "tmp",
        "APPDATA": root / "appdata",
        "LOCALAPPDATA": root / "localappdata",
        "USERPROFILE": root / "userprofile",
        "HOME": root / "home",
        "XDG_CACHE_HOME": root / "cache",
        "XDG_CONFIG_HOME": root / "config",
        "XDG_DATA_HOME": root / "data",
        "XDG_STATE_HOME": root / "logs",
    }
    env.update({name: str(value) for name, value in path_values.items()})
    if any(Path(value).drive.upper() != "G:" for value in path_values.values()):
        raise ValueError("Reference temporary, preferences, cache, and data paths must stay on G:")
    return env


def run(command: list[str], cwd: Path, env: dict[str, str], timeout: int) -> tuple[subprocess.CompletedProcess[str], float]:
    start = time.perf_counter()
    result = subprocess.run(
        command,
        cwd=str(cwd),
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
        check=False,
    )
    return result, time.perf_counter() - start


def save_logs(directory: Path, prefix: str, result: subprocess.CompletedProcess[str]) -> None:
    (directory / f"{prefix}.stdout.txt").write_text(result.stdout, encoding="utf-8")
    (directory / f"{prefix}.stderr.txt").write_text(result.stderr, encoding="utf-8")


def decode_words(path: Path, stride_words: int, width: int, height: int) -> list[dict[str, object]]:
    raw = path.read_bytes()
    pixels: list[dict[str, object]] = []
    for y in range(height):
        for x in range(width):
            offset = (y * stride_words + x) * 4
            word = struct.unpack_from("<I", raw, offset)[0]
            pixels.append({"x": x, "y": y, "word": f"0x{word:08X}"})
    return pixels


def sha_file_list(output: Path) -> list[dict[str, object]]:
    files: list[dict[str, object]] = []
    for name in RAW_FILES:
        path = output / name
        raw = path.read_bytes()
        if len(raw) != SPAN_BYTES:
            raise ValueError(f"{name} has {len(raw)} bytes; expected a full 1 MiB target")
        files.append({"name": name, "size_bytes": len(raw), "sha256": sha256(path), "path": str(path)})
    return files


def compare_candidate_spans(output: Path, candidates: dict[str, Path]) -> dict[str, object]:
    comparisons: list[dict[str, object]] = []
    all_exact = True
    for stem, arg_name in COMPARE_FLAGS.items():
        candidate_input = candidates.get(arg_name)
        if candidate_input is None:
            continue
        expected_path = output / f"{stem}.bin"
        candidate_path = candidate_input.resolve(strict=True)
        if candidate_path.drive.upper() != "G:":
            raise ValueError("Candidate comparison inputs must remain on G:")
        expected = expected_path.read_bytes()
        actual = candidate_path.read_bytes()
        first_difference = next((i for i, (left, right) in enumerate(zip(expected, actual))
                                 if left != right), None)
        exact = len(expected) == SPAN_BYTES and len(actual) == SPAN_BYTES and first_difference is None
        if len(expected) != len(actual) and first_difference is None:
            first_difference = min(len(expected), len(actual))
        all_exact = all_exact and exact
        comparisons.append({
            "span": stem,
            "exact_bytes": exact,
            "expected_size": len(expected),
            "candidate_size": len(actual),
            "expected_sha256": hashlib.sha256(expected).hexdigest(),
            "candidate_sha256": hashlib.sha256(actual).hexdigest(),
            "candidate_path": str(candidate_path),
            "first_difference_offset": first_difference,
            "expected_byte_at_difference": (expected[first_difference] if first_difference is not None and
                                             first_difference < len(expected) else None),
            "candidate_byte_at_difference": (actual[first_difference] if first_difference is not None and
                                              first_difference < len(actual) else None),
        })
    if not comparisons:
        raise ValueError("At least one candidate raw span is required for byte comparison")
    return {
        "schema": "ge-rtt-raw-span-byte-comparison-v1",
        "scope": "complete-three-span" if len(comparisons) == len(COMPARE_FLAGS) else "partial",
        "compared_span_count": len(comparisons),
        "exact_compared_spans": all_exact,
        "compared_spans": comparisons,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference-root", type=Path, default=DEFAULT_REFERENCE_ROOT)
    parser.add_argument("--task-root", type=Path, default=DEFAULT_TASK_ROOT)
    parser.add_argument("--output", required=True, type=Path,
                        help="Fresh output directory under the private G: task root")
    parser.add_argument("--source-list", type=lambda value: int(value, 0),
                        default=DEFAULT_ADDRESSES["source_list"])
    parser.add_argument("--target-list", type=lambda value: int(value, 0),
                        default=DEFAULT_ADDRESSES["target_list"])
    parser.add_argument("--source-vertices", type=lambda value: int(value, 0),
                        default=DEFAULT_ADDRESSES["source_vertices"])
    parser.add_argument("--target-vertices", type=lambda value: int(value, 0),
                        default=DEFAULT_ADDRESSES["target_vertices"])
    parser.add_argument("--candidate-source-before-cpu", type=Path)
    parser.add_argument("--candidate-source-texture", type=Path)
    parser.add_argument("--candidate-destination", type=Path)
    parser.add_argument("--timeout-seconds", type=int, default=30)
    args = parser.parse_args()
    if args.timeout_seconds < 5 or args.timeout_seconds > 30:
        parser.error("--timeout-seconds must be in 5..30 seconds")
    candidate_values = (args.candidate_source_before_cpu, args.candidate_source_texture,
                        args.candidate_destination)
    require_python312()

    reference_root, source_root, jar, manifest = resolve_reference_root(args.reference_root)
    gpu_adapter_source, gpu_adapter_hash = resolve_gpu_adapter_source()
    output = ensure_output(args.output, args.task_root)
    build = output / "build"
    classes = build / "classes"
    classes.mkdir(parents=True)
    env = redirected_environment(build)
    java_exe = Path(str(manifest["java"])).resolve(strict=True)
    javac_exe = java_exe.with_name("javac.exe")
    if not javac_exe.exists():
        raise FileNotFoundError(f"Pinned JDK compiler not found next to java.exe: {javac_exe}")

    classpath = os.pathsep.join((str(jar), str(source_root / "lib" / "*"),
                                 str(source_root / "lib" / "lwjgl-3.2.3" / "*")))
    fixture = Path(__file__).with_name("GeRttContractFixture.java").resolve(strict=True)
    compile_command = [str(javac_exe), "-encoding", "UTF-8", "-classpath", classpath,
                       "-d", str(classes), str(fixture)]
    compile_result, compile_seconds = run(compile_command, build, env, args.timeout_seconds)
    save_logs(build, "compile", compile_result)

    receipt: dict[str, object] = {
        "schema": "jpcsp-ge-rtt-reference-receipt-v1",
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "status": "compile-failed" if compile_result.returncode else "not-run",
        "python": {"executable": sys.executable, "version": sys.version},
        "reference_revision": EXPECTED_REVISION,
        "reference_source_archive_sha256": EXPECTED_ARCHIVE_SHA256,
        "reference_runtime_jar_sha256": EXPECTED_JAR_SHA256,
        "reference_root": str(reference_root),
        "jar_path": str(jar),
        "source_files": {
            "adapter_sha256": sha256(fixture),
            "runner_sha256": sha256(Path(__file__).resolve()),
            "VideoEngine.java": sha256(source_root / "src" / "jpcsp" / "graphics" / "VideoEngine.java"),
            "RESoftware.java": sha256(source_root / "src" / "jpcsp" / "graphics" / "RE" / "software" / "RESoftware.java"),
            "PspGeList.java": sha256(source_root / "src" / "jpcsp" / "HLE" / "kernel" / "types" / "PspGeList.java"),
            "GeContext.java": sha256(source_root / "src" / "jpcsp" / "graphics" / "GeContext.java"),
            "Memory.java": sha256(source_root / "src" / "jpcsp" / "Memory.java"),
        },
        "fixture_input_source": {
            "path": str(gpu_adapter_source),
            "sha256": gpu_adapter_hash,
            "relationship": "packet words, vertices, sentinels, and CPU texel formula mirror this adapter; software output is independently interpreted by JPCSP",
        },
        "output_root": str(output),
        "compile_returncode": compile_result.returncode,
        "compile_elapsed_seconds": round(compile_seconds, 3),
        "compile_command": compile_command,
        "timeout_seconds_per_process": args.timeout_seconds,
        "input_addresses": {key: f"0x{value:08X}" for key, value in {
            "source_list": args.source_list,
            "target_list": args.target_list,
            "source_vertices": args.source_vertices,
            "target_vertices": args.target_vertices,
        }.items()},
        "address_derivation": (
            "For the selected UCUS98653 profile, generated module_info.c sets "
            "RT_IMAGE_BASE=0x08804000 and RT_IMAGE_SIZE=0x0036CA7C. The fixture passes "
            "their sum (0x08B70A7C) to rt_hle_init; rt_hle_init calls k_mem_init, which "
            "rounds the low address up to 0x100 (0x08B70B00). The fixture then makes its "
            "first four low allocations for two 48-word lists, an 8-word vertex block, "
            "and a 12-word vertex block. k_alloc rounds each size/alignment to 0x100, "
            "yielding these defaults: 0x08B70B00, 0x08B70C00, 0x08B70D00, 0x08B70E00. "
            "These are source-derived addresses supplied to the software reference; no "
            "GPU execution or runtime address observation is claimed. CLI overrides are recorded above."
        ),
        "limitations": [
            "The independent output is from JPCSP's maintained software GE interpreter only.",
            "JPCSP directly mutates its emulated VRAM; the reference cannot execute rt_ge_cpu_wrote or establish PSP GPU cache coherence.",
            "The CPU write is ordinary ordered JPCSP Memory.write32 calls between two completed list executions.",
            "Finish/sync callback bodies are suppressed because this fixture does not boot the PSP kernel; only callback attempts and list status are observed.",
            "No firmware, kernel boot, GoW image/assets, GPU context, device, hardware, or VideoEngine.start is used.",
        ],
    }
    if compile_result.returncode != 0:
        (output / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
        print(json.dumps({"status": receipt["status"], "receipt": str(output / "receipt.json")}, indent=2))
        return 1

    log4j_config = output / "log4j.properties"
    log4j_config.write_text("log4j.rootLogger=OFF\n", encoding="ascii")
    jul_config = output / "logging.properties"
    jul_config.write_text(".level=SEVERE\njava.util.logging.ConsoleHandler.level=SEVERE\n", encoding="ascii")
    case_env = redirected_environment(output / "run")
    (output / "run").mkdir(exist_ok=True)
    (output / "run" / "Settings.properties").write_text("emu.profiler=false\n", encoding="ascii")
    java_command = [
        str(java_exe), "-Djava.awt.headless=true",
        f"-Djava.io.tmpdir={output / 'run' / 'tmp'}",
        f"-Duser.home={output / 'run' / 'home'}",
        f"-Djava.util.prefs.userRoot={output / 'run' / 'prefs'}",
        f"-Dlog4j.configuration=file:{log4j_config}",
        f"-Djava.util.logging.config.file={jul_config}",
        "-classpath", str(classes) + os.pathsep + classpath,
        "GeRttContractFixture",
        f"0x{args.source_list:08X}", f"0x{args.target_list:08X}",
        f"0x{args.source_vertices:08X}", f"0x{args.target_vertices:08X}", str(output),
    ]
    execution, java_seconds = run(java_command, output / "run", case_env, args.timeout_seconds)
    save_logs(output / "run", "reference", execution)
    parsed: dict[str, object] | None = None
    parse_error: str | None = None
    try:
        parsed = json.loads(execution.stdout.strip())
    except json.JSONDecodeError as error:
        parse_error = str(error)

    raw_files: list[dict[str, object]] = []
    files_valid = False
    if execution.returncode == 0 and isinstance(parsed, dict):
        raw_files = sha_file_list(output)
        files_valid = True
        parsed["destination_pixels_8x8"] = decode_words(
            output / "destination-after-second-list.bin", 512, 8, 8)
        parsed["cpu_texture_pixels_8x8"] = decode_words(
            output / "source-texture-after-cpu-and-second-list.bin", 512, 8, 8)

    comparison: dict[str, object] | None = None
    if files_valid and any(candidate_values):
        comparison = compare_candidate_spans(output, {
            "candidate_source_before_cpu": args.candidate_source_before_cpu,
            "candidate_source_texture": args.candidate_source_texture,
            "candidate_destination": args.candidate_destination,
        })
    comparison_ok = comparison is None or comparison.get("exact_compared_spans") is True
    passed = execution.returncode == 0 and isinstance(parsed, dict) and parsed.get("passed") is True and files_valid and comparison_ok
    receipt.update({
        "status": ("passed" if passed else
                   "byte-mismatch" if comparison is not None and not comparison_ok else "failed"),
        "java_returncode": execution.returncode,
        "java_elapsed_seconds": round(java_seconds, 3),
        "java_command": java_command,
        "stdout_json": parsed,
        "parse_error": parse_error,
        "raw_spans": raw_files,
        "candidate_comparison": comparison,
        "stdout_path": str(output / "run" / "reference.stdout.txt"),
        "stderr_path": str(output / "run" / "reference.stderr.txt"),
    })
    (output / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    changed_pixels = ([item for item in parsed.get("destination_pixels_8x8", [])
                       if item.get("word") != "0x5A5A5A5A"] if isinstance(parsed, dict) else [])
    print(json.dumps({"status": receipt["status"], "candidate_comparison": comparison,
        "raw_spans": [
        {"name": record["name"], "sha256": record["sha256"]} for record in raw_files],
        "changed_destination_pixel_count": len(changed_pixels),
        "changed_destination_pixel_examples": changed_pixels[:4],
        "receipt": str(output / "receipt.json")}, indent=2))
    return 0 if passed else 1


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(f"JPCSP RTT reference runner: {error}", file=sys.stderr)
        raise SystemExit(2)
