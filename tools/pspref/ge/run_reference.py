#!/usr/bin/env python3
"""Run bounded synthetic GE packets through the pinned JPCSP software renderer."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path


EXPECTED_REVISION = "cd20cf312b358b4260f26f6754f9c62926c70ba6"
EXPECTED_SOURCE_ARCHIVE_SHA256 = "e9ccee62d314db6e5e869b002f6a0493f200f28fcac955340b4cf19a98462297"
EXPECTED_JAR_SHA256 = "cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d"
DEFAULT_REFERENCE_ROOT = Path(r"F:\Projects\psprecomp\jpcsp-reference\20260907-02")
PRIVATE_OUTPUT_ROOT = Path(r"G:\Temp\Codex\psprecomp\ge-contract-20261022")
CASES = ("sprite", "clear-sprite", "transfer", "transfer-stride16", "textured-sprite")


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def resolve_reference_root(path: Path) -> tuple[Path, Path, Path, dict[str, object]]:
    root = path.resolve(strict=True)
    manifest_path = root / "build-manifest.json"
    source = root / "source"
    jar = source / "bin" / "jpcsp.jar"
    for required in (manifest_path, source, jar):
        if not required.exists():
            raise FileNotFoundError(f"Pinned JPCSP reference is missing {required}")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("revision") != EXPECTED_REVISION:
        raise ValueError("Pinned JPCSP source revision does not match the fixture")
    if manifest.get("source_archive_sha256") != EXPECTED_SOURCE_ARCHIVE_SHA256:
        raise ValueError("Pinned JPCSP source archive hash does not match the fixture")
    if manifest.get("jar_sha256", "").lower() != EXPECTED_JAR_SHA256:
        raise ValueError("JPCSP build manifest JAR hash does not match the fixture")
    actual_jar_hash = sha256(jar)
    if actual_jar_hash != EXPECTED_JAR_SHA256:
        raise ValueError(f"Pinned JPCSP JAR hash mismatch: {actual_jar_hash}")
    return root, source, jar, manifest


def ensure_private_output(path: Path, task_root: Path) -> Path:
    private_root = task_root.resolve()
    if private_root.drive.upper() != "G:":
        raise ValueError("Generated reference output and scratch must remain on G:")
    output = path.resolve()
    if os.path.commonpath((str(private_root), str(output))).casefold() != str(private_root).casefold():
        raise ValueError(f"Output must remain under {private_root}")
    if output == private_root:
        raise ValueError("Choose a run-specific child directory beneath the private G: output root")
    if output.exists():
        raise FileExistsError(f"Refusing to overwrite an existing private run: {output}")
    output.mkdir(parents=True)
    return output


def redirected_environment(root: Path) -> dict[str, str]:
    env = os.environ.copy()
    for name in ("tmp", "appdata", "localappdata", "home", "prefs", "cache", "config", "data"):
        (root / name).mkdir(parents=True, exist_ok=True)
    env["TEMP"] = str(root / "tmp")
    env["TMP"] = str(root / "tmp")
    env["TMPDIR"] = str(root / "tmp")
    env["APPDATA"] = str(root / "appdata")
    env["LOCALAPPDATA"] = str(root / "localappdata")
    env["USERPROFILE"] = str(root / "home")
    env["HOME"] = str(root / "home")
    env["XDG_CACHE_HOME"] = str(root / "cache")
    env["XDG_CONFIG_HOME"] = str(root / "config")
    env["XDG_DATA_HOME"] = str(root / "data")
    if any(Path(env[name]).drive.upper() == "C:" for name in
           ("TEMP", "TMP", "TMPDIR", "APPDATA", "LOCALAPPDATA", "USERPROFILE", "HOME",
            "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME")):
        raise ValueError("Reference temporary, preference, and cache paths must stay off C:")
    return env


def run(command: list[str], cwd: Path, env: dict[str, str], timeout: int) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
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


def write_process_logs(directory: Path, prefix: str, completed: subprocess.CompletedProcess[str]) -> None:
    (directory / f"{prefix}.stdout.txt").write_text(completed.stdout, encoding="utf-8")
    (directory / f"{prefix}.stderr.txt").write_text(completed.stderr, encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference-root", type=Path, default=DEFAULT_REFERENCE_ROOT)
    parser.add_argument("--task-root", type=Path, default=PRIVATE_OUTPUT_ROOT,
                        help="Private G: root for generated reference receipts and logs")
    parser.add_argument("--output", required=True, type=Path, help="Fresh run directory under the private G: task root")
    parser.add_argument("--case", choices=("all", *CASES), default="all")
    parser.add_argument("--timeout-seconds", type=int, default=120)
    args = parser.parse_args()

    if args.timeout_seconds < 10 or args.timeout_seconds > 600:
        parser.error("--timeout-seconds must be in 10..600")

    reference_root, source_root, jar, manifest = resolve_reference_root(args.reference_root)
    output = ensure_private_output(args.output, args.task_root)
    build = output / "build"
    classes = build / "classes"
    classes.mkdir(parents=True)
    env = redirected_environment(build)

    java_exe = Path(str(manifest["java"])).resolve(strict=True)
    javac_exe = java_exe.with_name("javac.exe")
    if not javac_exe.exists():
        raise FileNotFoundError(f"JDK compiler not found next to pinned java.exe: {javac_exe}")

    classpath = os.pathsep.join(
        (
            str(jar),
            str(source_root / "lib" / "*"),
            str(source_root / "lib" / "lwjgl-3.2.3" / "*"),
        )
    )
    fixture = Path(__file__).with_name("GeContractFixture.java").resolve(strict=True)
    compile_command = [
        str(javac_exe),
        "-encoding",
        "UTF-8",
        "-classpath",
        classpath,
        "-d",
        str(classes),
        str(fixture),
    ]
    compile_result = run(compile_command, build, env, args.timeout_seconds)
    write_process_logs(build, "compile", compile_result)
    if compile_result.returncode != 0:
        receipt = {
            "schema": "recorded-ge-reference-receipt-v1",
            "status": "compile-failed",
            "reference_revision": EXPECTED_REVISION,
            "reference_runtime_jar_sha256": EXPECTED_JAR_SHA256,
            "compile_returncode": compile_result.returncode,
            "compile_command": compile_command,
        }
        (output / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(receipt, indent=2))
        return 1

    log4j_config = output / "log4j.properties"
    log4j_config.write_text("log4j.rootLogger=OFF\n", encoding="ascii")
    jul_config = output / "logging.properties"
    jul_config.write_text(".level=SEVERE\njava.util.logging.ConsoleHandler.level=SEVERE\n", encoding="ascii")

    selected_cases = CASES if args.case == "all" else (args.case,)
    case_receipts: list[dict[str, object]] = []
    overall_ok = True
    for case in selected_cases:
        case_dir = output / case
        case_dir.mkdir()
        case_env = redirected_environment(case_dir)
        (case_dir / "Settings.properties").write_text("emu.profiler=false\n", encoding="ascii")
        java_command = [
            str(java_exe),
            "-Djava.awt.headless=true",
            f"-Djava.io.tmpdir={case_dir / 'tmp'}",
            f"-Duser.home={case_dir / 'home'}",
            f"-Djava.util.prefs.userRoot={case_dir / 'prefs'}",
            f"-Dlog4j.configuration=file:{log4j_config}",
            f"-Djava.util.logging.config.file={jul_config}",
            "-classpath",
            str(classes) + os.pathsep + classpath,
            "GeContractFixture",
            case,
        ]
        result = run(java_command, case_dir, case_env, args.timeout_seconds)
        write_process_logs(case_dir, "reference", result)
        parsed: dict[str, object] | None = None
        parse_error: str | None = None
        try:
            parsed = json.loads(result.stdout.strip())
        except json.JSONDecodeError as error:
            parse_error = str(error)
        passed = result.returncode == 0 and isinstance(parsed, dict) and parsed.get("passed") is True
        overall_ok = overall_ok and passed
        case_receipts.append(
            {
                "case": case,
                "returncode": result.returncode,
                "passed": passed,
                "stdout_json": parsed,
                "parse_error": parse_error,
                "java_command": java_command,
                "stdout_path": str(case_dir / "reference.stdout.txt"),
                "stderr_path": str(case_dir / "reference.stderr.txt"),
            }
        )

    receipt = {
        "schema": "recorded-ge-reference-receipt-v1",
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "fixture_source_sha256": sha256(fixture),
        "runner_source_sha256": sha256(Path(__file__)),
        "status": "passed" if overall_ok else "failed",
        "reference_revision": EXPECTED_REVISION,
        "reference_archive_sha256": EXPECTED_SOURCE_ARCHIVE_SHA256,
        "reference_runtime_jar_sha256": EXPECTED_JAR_SHA256,
        "reference_root": str(reference_root),
        "jar_path": str(jar),
        "output_root": str(output),
        "compile_returncode": compile_result.returncode,
        "compile_command": compile_command,
        "cases": case_receipts,
        "limitations": [
            "No firmware, kernel boot, ISO, game asset, or GPU context is loaded.",
            "JPCSP's module bootstrap constructs its hidden AWT GL canvas class, but the fixture sets java.awt.headless=true, installs RESoftware directly, and never starts VideoEngine or VideoEngineThread.",
            "The fixture observes original list status and command execution but suppresses HLE finish/sync callback bodies because their callback registry requires a PSP kernel boot.",
            "The captured outputs are a slow JPCSP software reference, not a standalone PSP hardware proof or renderer-candidate qualification.",
        ],
    }
    (output / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"status": receipt["status"], "cases": [
        {"case": case["case"], "passed": case["passed"]} for case in case_receipts],
        "receipt": str(output / "receipt.json")}))
    return 0 if overall_ok else 1


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(f"ge reference runner: {error}", file=sys.stderr)
        raise SystemExit(2)
