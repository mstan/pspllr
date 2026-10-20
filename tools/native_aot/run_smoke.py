#!/usr/bin/env python3
"""Rebuild the pinned donor, generate AOT C++, build the bridge, and attest it."""

from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path

DONOR_REVISION = "6304660d9986719ed97b3b631d8e159e0716f6f2"
DONOR_ROOT_REVISION = "f6e7d415c7f447b934cc3865a31eb725f353d659"
DONOR_LICENSE_SHA256 = "fae5df829cf209894cb5bc7b284f759266cc959a9fc06734b5186c72bbc8d70d"


def wsl_path(path: Path) -> str:
    resolved = path.resolve()
    text = str(resolved).replace("\\", "/")
    if len(text) >= 2 and text[1] == ":":
        return "/mnt/" + text[0].lower() + text[2:]
    return text


def run_wsl(wsl: str, cwd: Path, *args: str) -> None:
    command = [wsl, "--cd", wsl_path(cwd), "--exec", *args]
    result = subprocess.run(command, check=False, text=True)
    if result.returncode != 0:
        raise RuntimeError(f"command failed ({result.returncode}): {' '.join(command)}")


def run_wsl_capture(wsl: str, cwd: Path, *args: str) -> str:
    command = [wsl, "--cd", wsl_path(cwd), "--exec", *args]
    result = subprocess.run(command, check=False, text=True, capture_output=True)
    if result.returncode != 0:
        detail = result.stderr.strip() or result.stdout.strip()
        raise RuntimeError(
            f"command failed ({result.returncode}): {' '.join(command)}\n{detail}"
        )
    return result.stdout


def git(donor: Path, *args: str) -> str:
    return subprocess.check_output(["git", "-C", str(donor), *args], text=True).strip()


def generated_hash(directory: Path) -> tuple[str, list[str]]:
    digest = hashlib.sha256()
    files: list[str] = []
    for path in sorted(directory.glob("generated_*.cpp")) + [directory / "generated_units.hpp"]:
        relative = path.name
        files.append(relative)
        digest.update(relative.encode("utf-8"))
        digest.update(b"\0")
        digest.update(path.read_bytes())
    return digest.hexdigest(), files


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--donor-source", type=Path, required=True)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--root-source", type=Path,
                        default=Path(__file__).resolve().parents[2])
    parser.add_argument("--output", type=Path)
    parser.add_argument("--wsl-exe", default="wsl.exe")
    args = parser.parse_args()

    donor = args.donor_source.resolve()
    root = args.root_source.resolve()
    build = args.build_dir.resolve()
    if build.exists() and any(build.iterdir()):
        raise RuntimeError(f"build directory must be new and empty: {build}")
    build.mkdir(parents=True, exist_ok=True)
    donor_build = build / "donor"
    generated = build / "generated"
    bridge_build = build / "bridge"
    guest = build / "guest.prx"
    smoke_report = build / "smoke-report.json"
    negative_report = build / "negative-report.json"

    revision = git(donor, "rev-parse", "HEAD")
    if revision != DONOR_REVISION:
        raise RuntimeError(f"donor revision mismatch: {revision}")
    donor_status = git(donor, "status", "--porcelain", "--untracked-files=all")
    if donor_status:
        raise RuntimeError("pinned donor checkout is dirty; refusing to build modified source")
    if git(donor, "cat-file", "-t", DONOR_ROOT_REVISION) != "commit":
        raise RuntimeError("donor root revision is absent")
    ancestor = subprocess.run(
        ["git", "-C", str(donor), "merge-base", "--is-ancestor",
         DONOR_ROOT_REVISION, DONOR_REVISION], check=False)
    if ancestor.returncode != 0:
        raise RuntimeError("donor root revision is not an ancestor of the pinned donor")
    license_hash = hashlib.sha256((donor / "LICENSE").read_bytes()).hexdigest()
    if license_hash != DONOR_LICENSE_SHA256:
        raise RuntimeError(f"donor LICENSE hash mismatch: {license_hash}")

    subprocess.run([sys.executable, str(root / "tools/native_aot/generate_smoke.py"), str(guest)], check=True)
    donor_wsl = wsl_path(donor)
    donor_build_wsl = wsl_path(donor_build)
    root_wsl = wsl_path(root)
    generated_wsl = wsl_path(generated)
    run_wsl(args.wsl_exe, donor, "cmake", "-G", "Ninja", "-S", ".", "-B", donor_build_wsl,
            "-DPSPRECOMP_PROFILE=", "-DPSPRECOMP_BUILD_TESTS=OFF",
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON")
    run_wsl(args.wsl_exe, donor, "cmake", "--build", donor_build_wsl,
            "--target", "psp_recomp", "-j2")
    run_wsl(args.wsl_exe, root, str(donor_build_wsl + "/psp_recomp"),
            wsl_path(guest), "--auto", generated_wsl, "0x08804000", "0x20000",
            "--namespace", "native_aot")

    bridge_wsl = wsl_path(bridge_build)
    run_wsl(args.wsl_exe, root, "cmake", "-G", "Ninja", "-S", wsl_path(root / "runtime/src/native_aot"),
            "-B", bridge_wsl, f"-DPSPRECOMP_ROOT={root_wsl}",
            f"-DPSPRECOMP_DONOR_SOURCE={donor_wsl}",
            f"-DPSPRECOMP_GENERATED_DIR={generated_wsl}",
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON")
    run_wsl(args.wsl_exe, root, "cmake", "--build", bridge_wsl,
            "--target", "psprecomp_native_aot_smoke", "-j2")
    run_wsl(args.wsl_exe, root,
            str(bridge_wsl + "/psprecomp_native_aot_smoke"),
            wsl_path(smoke_report), wsl_path(guest))
    run_wsl(args.wsl_exe, root,
            str(bridge_wsl + "/psprecomp_native_aot_smoke"), "--negative",
            wsl_path(negative_report))

    smoke = json.loads(smoke_report.read_text(encoding="utf-8"))
    negative = json.loads(negative_report.read_text(encoding="utf-8"))
    generated_digest, generated_files = generated_hash(generated)
    compile_commands_path = bridge_build / "compile_commands.json"
    compile_commands = json.loads(compile_commands_path.read_text(encoding="utf-8"))
    dependency_text = run_wsl_capture(
        args.wsl_exe, root, "ninja", "-C", bridge_wsl, "-t", "deps"
    )
    dependency_manifest = build / "ninja-deps.txt"
    dependency_manifest.write_text(dependency_text, encoding="utf-8")

    def report_path(value: str) -> str:
        normalized = value.replace("\\", "/")
        prefixes = ((root_wsl, "root"), (donor_wsl, "donor"),
                    (wsl_path(build), "build"))
        for prefix, label in prefixes:
            if normalized == prefix:
                return label
            if normalized.startswith(prefix + "/"):
                return label + "/" + normalized[len(prefix) + 1:]
        return normalized

    compiled_translation_units = sorted({
        report_path(str(entry["file"])) for entry in compile_commands
        if "file" in entry
    })
    dependency_files = sorted({
        report_path(line.strip())
        for line in dependency_text.splitlines()
        if line.startswith((" ", "\t")) and
        (line.strip().startswith(root_wsl + "/") or
         line.strip().startswith(donor_wsl + "/"))
    })
    report = {
        "schema": "psprecomp.native-aot.repro.v1",
        "donor": {"revision": revision, "root_revision": DONOR_ROOT_REVISION,
                   "license_sha256": license_hash},
        "generated_cpp_sha256": generated_digest,
        "generated_files": generated_files,
        "backend": "donor-generated-aot-through-shared-native-services",
        "execution_scope": ["donor psp_recomp generated translation units",
                             "experimental first-party generated-ABI compatibility bridge",
                             "adapter GuestMemory view over one cpu::Memory image",
                             "shared runtime::NativeServices SysMem ABI",
                             "not a donor Runtime replacement"],
        "excluded": ["donor Runtime implementation", "firmware boot", "devices", "graphics"],
        "source_closure": {
            "compiled_translation_units": compiled_translation_units,
            "dependency_files": dependency_files,
            "dependency_file_count": len(dependency_files),
            "ninja_dependency_manifest": "ninja-deps.txt",
            "ninja_dependency_manifest_sha256": hashlib.sha256(
                dependency_text.encode("utf-8")).hexdigest(),
            "generated": generated_files,
        },
        "reproducibility": {
            "donor_worktree_clean": not donor_status,
            "cmake_generator": "Ninja",
            "compile_commands_sha256": hashlib.sha256(
                compile_commands_path.read_bytes()).hexdigest(),
        },
        "smoke": smoke,
        "negative": negative,
    }
    output = args.output.resolve() if args.output else build / "native_aot_repro_report.json"
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    if not (smoke.get("result") == "0x12345678" and smoke.get("heap_restored") and
            smoke.get("callee_saved_unchanged") and
            negative.get("unknown_nid_stopped") and negative.get("invalid_memory_rejected")):
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
