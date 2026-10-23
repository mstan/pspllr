#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the optional partial-preserve GE RTT case through pinned software GE.

This case shares environment, pinned-source, raw-span, and candidate-comparison
helpers with run_rtt_reference.py. It is deliberately separate so the legacy
reference runner and its default receipt remain unchanged.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

sys.dont_write_bytecode = True

import run_rtt_reference as legacy


CASE = "cpu-write-rtt-partial-preserve"
SCHEMA = "jpcsp-ge-rtt-partial-preserve-reference-receipt-v1"
EXPECTED_GPU_ADAPTER_SHA256 = "f90075a9da6caa418b93d952884234c5a7bb80abde52b56a5e2338b1f0717e8a"
EXPECTED_FIXTURE_SHA256 = "e70fdc7ebcadf211fd69e651ebfd525d5ca1dc8ab154970980b0bc407246e258"
DEFAULT_TASK_ROOT = Path(r"G:\Temp\Codex\psprecomp\ge-rtt-partial-20261023")
DERIVED_FROM = {
    "public_gpu_contract_c_sha256": "bf25f061029e29918ccbfbdffdef2431b0f2f066c6009a71e30f5ae1b64a9127",
    "public_reference_fixture_java_sha256": "ad7891a575c38c00bfbe080f1093eda6f4b4548b8b9a3b6610b464a1c89a1c9c",
    "public_reference_runner_py_sha256": "d5dcddd44e5d4cde8808b46ec2fe6859c668832af60350303bcddaac878fc221",
    "public_gpu_contract_builder_py_sha256": "3bfaad11d7384b74ad20438e0b57d8a3f6c092d0fa8453abe710994d9c5fa19c",
}
CASE_DEFINITION = {
    "cpu_patch": {"x": 0, "y": 0, "width": 4, "height": 4},
    "source_first_draw": {"x": 2, "y": 2, "width": 6, "height": 6,
                           "observed_word": "0xA50000FF"},
    "destination_draw": {"x": 2, "y": 2, "width": 6, "height": 6},
    "expected_destination_regions": {
        "cpu_patch_pixels": 9, "retained_first_draw_pixels": 21,
        "source_background_pixels": 6, "untouched_destination_pixels": 28,
    },
}


def sha256(path: Path) -> str:
    return legacy.sha256(path)


def resolve_adapter_source(path: Path) -> tuple[Path, str]:
    source = path.resolve(strict=True)
    digest = sha256(source)
    if digest != EXPECTED_GPU_ADAPTER_SHA256:
        raise ValueError(f"Partial-preserve adapter differs from its pinned source hash: {source}")
    return source, digest


def cpu_texel(x: int, y: int) -> int:
    return (0xFF000000 | ((x * 23 + y * 7) << 16) |
            ((y * 29 + 3) << 8) | (x * 31 + 5)) & 0xFFFFFFFF


def expected_destination_word(x: int, y: int) -> tuple[int, str]:
    if not (2 <= x < 8 and 2 <= y < 8):
        return 0x5A5A5A5A, "untouched_destination"
    source_x, source_y = x - 1, y - 1
    if source_x < 4 and source_y < 4:
        return (0x5A000000 | (cpu_texel(source_x, source_y) & 0x00FFFFFF), "cpu_patch")
    if 2 <= source_x < 8 and 2 <= source_y < 8:
        return 0x5A0000FF, "retained_first_draw"
    return 0x5AA5A5A5, "source_background"


def destination_pattern(data: bytes) -> dict[str, object]:
    if len(data) != legacy.SPAN_BYTES:
        return {"exact": False, "size_bytes": len(data), "first_difference_offset": 0}
    counts = {"cpu_patch": 0, "retained_first_draw": 0,
              "source_background": 0, "untouched_destination": 0}
    for y in range(8):
        for x in range(8):
            actual = struct.unpack_from("<I", data, (y * 512 + x) * 4)[0]
            expected, region = expected_destination_word(x, y)
            counts[region] += 1
            if actual != expected:
                return {"exact": False, "first_difference_xy": [x, y],
                        "first_difference_offset": (y * 512 + x) * 4,
                        "expected_word": f"0x{expected:08X}",
                        "actual_word": f"0x{actual:08X}", "region_counts": counts}
    expected_counts = {
        "cpu_patch": CASE_DEFINITION["expected_destination_regions"]["cpu_patch_pixels"],
        "retained_first_draw": CASE_DEFINITION["expected_destination_regions"]["retained_first_draw_pixels"],
        "source_background": CASE_DEFINITION["expected_destination_regions"]["source_background_pixels"],
        "untouched_destination": CASE_DEFINITION["expected_destination_regions"]["untouched_destination_pixels"],
    }
    if counts != expected_counts:
        return {"exact": False, "reason": "destination region counts changed",
                "region_counts": counts}
    return {"exact": True, "region_counts": counts}


def validate_partial_spans(output: Path) -> dict[str, object]:
    source_initial = (output / "source-initial-before-first-list.bin").read_bytes()
    destination_initial = (output / "destination-initial-before-first-list.bin").read_bytes()
    source_before = (output / "source-after-first-list-before-cpu.bin").read_bytes()
    source_after = (output / "source-texture-after-cpu-and-second-list.bin").read_bytes()
    destination = (output / "destination-after-second-list.bin").read_bytes()
    spans = {"source_initial": source_initial, "destination_initial": destination_initial,
             "source_before_cpu": source_before, "source_after_cpu": source_after,
             "destination_after_lists": destination}
    if any(len(data) != legacy.SPAN_BYTES for data in spans.values()):
        return {"exact": False, "reason": "raw span has incorrect size",
                "sizes": {name: len(data) for name, data in spans.items()}}
    if source_initial != bytes([0xA5]) * legacy.SPAN_BYTES:
        return {"exact": False, "reason": "initial source full-span sentinel differs"}
    if destination_initial != bytes([0x5A]) * legacy.SPAN_BYTES:
        return {"exact": False, "reason": "initial destination full-span sentinel differs"}

    source_before_draw_pixels = 0
    cpu_patch_pixels = 0
    retained_first_draw_pixels = 0
    for y in range(512):
        for x in range(512):
            offset = (y * 512 + x) * 4
            before = struct.unpack_from("<I", source_before, offset)[0]
            after = struct.unpack_from("<I", source_after, offset)[0]
            in_first_draw = 2 <= x < 8 and 2 <= y < 8
            in_cpu_patch = x < 4 and y < 4
            expected_before = 0xA50000FF if in_first_draw else 0xA5A5A5A5
            expected_after = (cpu_texel(x, y) if in_cpu_patch else
                              0xA50000FF if in_first_draw else 0xA5A5A5A5)
            if before != expected_before:
                return {"exact": False, "reason": "source before CPU write differs",
                        "xy": [x, y], "actual_word": f"0x{before:08X}",
                        "expected_word": f"0x{expected_before:08X}"}
            if after != expected_after:
                return {"exact": False, "reason": "source after CPU/second list differs",
                        "xy": [x, y], "actual_word": f"0x{after:08X}",
                        "expected_word": f"0x{expected_after:08X}"}
            source_before_draw_pixels += int(in_first_draw)
            cpu_patch_pixels += int(in_cpu_patch)
            retained_first_draw_pixels += int(in_first_draw and not in_cpu_patch)

    destination_result = destination_pattern(destination)
    if not destination_result.get("exact"):
        return {"exact": False, "reason": "destination draw/readback pattern differs",
                "destination_pattern": destination_result}
    return {"exact": True, "destination_full_span_exact": True,
            "source_before_first_draw_pixels": source_before_draw_pixels,
            "source_after_cpu_patch_pixels": cpu_patch_pixels,
            "source_after_cpu_retained_draw_pixels": retained_first_draw_pixels,
            "destination_pattern": destination_result}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference-root", type=Path, default=legacy.DEFAULT_REFERENCE_ROOT)
    parser.add_argument("--task-root", type=Path, default=DEFAULT_TASK_ROOT)
    parser.add_argument("--output", required=True, type=Path,
                        help="Fresh output directory under the private G: task root")
    parser.add_argument("--source-list", type=lambda value: int(value, 0),
                        default=legacy.DEFAULT_ADDRESSES["source_list"])
    parser.add_argument("--target-list", type=lambda value: int(value, 0),
                        default=legacy.DEFAULT_ADDRESSES["target_list"])
    parser.add_argument("--source-vertices", type=lambda value: int(value, 0),
                        default=legacy.DEFAULT_ADDRESSES["source_vertices"])
    parser.add_argument("--target-vertices", type=lambda value: int(value, 0),
                        default=legacy.DEFAULT_ADDRESSES["target_vertices"])
    parser.add_argument("--candidate-source-before-cpu", type=Path)
    parser.add_argument("--candidate-source-texture", type=Path)
    parser.add_argument("--candidate-destination", type=Path)
    parser.add_argument("--timeout-seconds", type=int, default=30)
    args = parser.parse_args()
    if not 5 <= args.timeout_seconds <= 30:
        parser.error("--timeout-seconds must be in 5..30 seconds")
    legacy.require_python312()
    candidate_values = (args.candidate_source_before_cpu, args.candidate_source_texture,
                        args.candidate_destination)

    reference_root, source_root, jar, manifest = legacy.resolve_reference_root(args.reference_root)
    adapter_path, adapter_hash = resolve_adapter_source(
        Path(__file__).resolve().parents[2] / "gow_native" / "gpu_contract_partial.c")
    fixture = Path(__file__).with_name("GeRttPartialPreserveFixture.java").resolve(strict=True)
    fixture_hash = sha256(fixture)
    if fixture_hash != EXPECTED_FIXTURE_SHA256:
        raise ValueError(f"Partial-preserve Java fixture differs from its pinned source hash: {fixture}")
    output = legacy.ensure_output(args.output, args.task_root)
    build = output / "build"
    classes = build / "classes"
    classes.mkdir(parents=True)
    env = legacy.redirected_environment(build)
    java_exe = Path(str(manifest["java"])).resolve(strict=True)
    javac_exe = java_exe.with_name("javac.exe")
    if not javac_exe.exists():
        raise FileNotFoundError(f"Pinned JDK compiler not found next to java.exe: {javac_exe}")
    classpath = os.pathsep.join((str(jar), str(source_root / "lib" / "*"),
                                 str(source_root / "lib" / "lwjgl-3.2.3" / "*")))
    compile_command = [str(javac_exe), "-encoding", "UTF-8", "-classpath", classpath,
                       "-d", str(classes), str(fixture)]
    compile_result, compile_seconds = legacy.run(compile_command, build, env, args.timeout_seconds)
    legacy.save_logs(build, "compile", compile_result)

    receipt: dict[str, Any] = {
        "schema": SCHEMA, "case": CASE, "derived_from": DERIVED_FROM,
        "partial_case_definition": CASE_DEFINITION,
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "status": "compile-failed" if compile_result.returncode else "not-run",
        "python": {"executable": sys.executable, "version": sys.version},
        "reference_revision": legacy.EXPECTED_REVISION,
        "reference_source_archive_sha256": legacy.EXPECTED_ARCHIVE_SHA256,
        "reference_runtime_jar_sha256": legacy.EXPECTED_JAR_SHA256,
        "reference_root": str(reference_root), "jar_path": str(jar),
        "source_files": {
            "adapter_sha256": fixture_hash,
            "runner_sha256": sha256(Path(__file__).resolve()),
            "legacy_runner_sha256": sha256(Path(legacy.__file__).resolve()),
            "VideoEngine.java": sha256(source_root / "src/jpcsp/graphics/VideoEngine.java"),
            "RESoftware.java": sha256(source_root / "src/jpcsp/graphics/RE/software/RESoftware.java"),
            "PspGeList.java": sha256(source_root / "src/jpcsp/HLE/kernel/types/PspGeList.java"),
            "GeContext.java": sha256(source_root / "src/jpcsp/graphics/GeContext.java"),
            "Memory.java": sha256(source_root / "src/jpcsp/Memory.java"),
        },
        "fixture_input_source": {
            "path": str(adapter_path), "sha256": adapter_hash,
            "relationship": "packet words, vertices, sentinels and CPU texel formula mirror this adapter; software output is independently interpreted",
        },
        "output_root": str(output), "compile_returncode": compile_result.returncode,
        "compile_elapsed_seconds": round(compile_seconds, 3), "compile_command": compile_command,
        "timeout_seconds_per_process": args.timeout_seconds,
        "input_addresses": {key: f"0x{value:08X}" for key, value in {
            "source_list": args.source_list, "target_list": args.target_list,
            "source_vertices": args.source_vertices, "target_vertices": args.target_vertices}.items()},
        "partial_case_definition": CASE_DEFINITION,
        "limitations": [
            "The independent output is from the pinned maintained software GE interpreter only.",
            "Software reference writes emulated VRAM directly and cannot establish PSP GPU cache coherence.",
            "CPU texels are ordinary ordered writes between the two completed display-list executions.",
            "Finish/sync callback bodies are suppressed; only callback attempts and list completion are observed.",
            "No firmware, game image/assets, GPU context/device, hardware, or GPU execution is used.",
        ],
    }
    if compile_result.returncode:
        (output / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
        print(json.dumps({"status": receipt["status"], "receipt": str(output / "receipt.json")}, indent=2))
        return 1

    log4j = output / "log4j.properties"
    log4j.write_text("log4j.rootLogger=OFF\n", encoding="ascii")
    jul = output / "logging.properties"
    jul.write_text(".level=SEVERE\njava.util.logging.ConsoleHandler.level=SEVERE\n", encoding="ascii")
    run_root = output / "run"
    run_env = legacy.redirected_environment(run_root)
    (run_root / "Settings.properties").write_text("emu.profiler=false\n", encoding="ascii")
    java_command = [
        str(java_exe), "-Djava.awt.headless=true", f"-Djava.io.tmpdir={run_root / 'tmp'}",
        f"-Duser.home={run_root / 'home'}", f"-Djava.util.prefs.userRoot={run_root / 'prefs'}",
        f"-Dlog4j.configuration=file:{log4j}", f"-Djava.util.logging.config.file={jul}",
        "-classpath", str(classes) + os.pathsep + classpath, "GeRttPartialPreserveFixture",
        f"0x{args.source_list:08X}", f"0x{args.target_list:08X}",
        f"0x{args.source_vertices:08X}", f"0x{args.target_vertices:08X}", str(output),
    ]
    execution, java_seconds = legacy.run(java_command, run_root, run_env, args.timeout_seconds)
    legacy.save_logs(run_root, "reference", execution)
    parsed: dict[str, Any] | None = None
    parse_error: str | None = None
    try:
        value = json.loads(execution.stdout.strip())
        if isinstance(value, dict):
            parsed = value
        else:
            parse_error = "Reference stdout JSON is not an object"
    except json.JSONDecodeError as error:
        parse_error = str(error)

    files_valid = False
    raw_files: list[dict[str, object]] = []
    if execution.returncode == 0 and parsed is not None:
        raw_files = legacy.sha_file_list(output)
        files_valid = True
        parsed["destination_pixels_8x8"] = legacy.decode_words(
            output / "destination-after-second-list.bin", 512, 8, 8)
        parsed["cpu_texture_pixels_8x8"] = legacy.decode_words(
            output / "source-texture-after-cpu-and-second-list.bin", 512, 8, 8)
    pattern = validate_partial_spans(output) if files_valid else None
    negative: dict[str, object] | None = None
    if pattern is not None and pattern.get("exact") is True:
        destination = (output / "destination-after-second-list.bin").read_bytes()
        mutation_offset = (3 * 512 + 5) * 4
        mutant = bytearray(destination)
        mutant[mutation_offset] ^= 0x01
        mutant_path = output / "destination-after-second-list-mutant.bin"
        mutant_path.write_bytes(mutant)
        observed = destination_pattern(bytes(mutant))
        negative = {
            "pixel_xy": [5, 3], "offset": mutation_offset,
            "original_word": f"0x{struct.unpack_from('<I', destination, mutation_offset)[0]:08X}",
            "mutant_word": f"0x{struct.unpack_from('<I', mutant, mutation_offset)[0]:08X}",
            "rejected": observed.get("exact") is False,
            "first_difference": observed, "mutant_path": str(mutant_path),
            "mutant_sha256": sha256(mutant_path),
        }
    comparison = None
    if files_valid and any(candidate_values):
        comparison = legacy.compare_candidate_spans(output, {
            "candidate_source_before_cpu": args.candidate_source_before_cpu,
            "candidate_source_texture": args.candidate_source_texture,
            "candidate_destination": args.candidate_destination,
        })
    comparison_ok = comparison is None or comparison.get("exact_compared_spans") is True
    passed = (execution.returncode == 0 and parsed is not None and parsed.get("passed") is True
              and files_valid and pattern is not None and pattern.get("exact") is True
              and negative is not None and negative.get("rejected") is True and comparison_ok)
    receipt.update({
        "status": "passed" if passed else "byte-mismatch" if comparison is not None and not comparison_ok else "failed",
        "java_returncode": execution.returncode, "java_elapsed_seconds": round(java_seconds, 3),
        "java_command": java_command, "stdout_json": parsed, "parse_error": parse_error,
        "raw_spans": raw_files, "candidate_comparison": comparison,
        "independent_full_span_pattern_validation": pattern, "negative_mutation": negative,
        "stdout_path": str(run_root / "reference.stdout.txt"),
        "stderr_path": str(run_root / "reference.stderr.txt"),
    })
    (output / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({
        "status": receipt["status"], "case": CASE, "candidate_comparison": comparison,
        "raw_spans": [{"name": item["name"], "sha256": item["sha256"]} for item in raw_files],
        "independent_full_span_pattern_validation": pattern,
        "negative_mutation_rejected": (negative or {}).get("rejected"),
        "receipt": str(output / "receipt.json"),
    }, indent=2))
    return 0 if passed else 1


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(f"JPCSP partial-preserve RTT reference runner: {error}", file=sys.stderr)
        raise SystemExit(2)
