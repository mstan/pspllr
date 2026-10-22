#!/usr/bin/env python3
"""Build the bounded native MPEG frontend object closure.

This is intentionally an object builder, not a game linker.  It is run by the
native Windows Python and invokes the pinned WSL compiler for exactly the five
frontend translation units.  The receipt is suitable for a launcher to review
and substitute after it independently verifies the frozen candidate objects.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path
from typing import Iterable


SCHEMA = "native-mpeg-launcher-build.v1"
DRIVE_PATH = re.compile(r"^(?P<drive>[A-Za-z]):[\\/](?P<rest>.*)$")


def wsl_path(path: Path | str) -> str:
    value = str(path)
    match = DRIVE_PATH.match(value)
    if match:
        rest = match.group("rest").replace("\\", "/")
        return f"/mnt/{match.group('drive').lower()}/{rest}"
    return value.replace("\\", "/")


def shell_command(argv: Iterable[str]) -> str:
    return shlex.join([str(value) for value in argv])


def run_wsl(argv: list[str]) -> subprocess.CompletedProcess[str]:
    scratch = Path(os.environ.get("PSPRECOMP_WSL_SCRATCH", "G:/Temp/Codex/psprecomp/native-mpeg")).resolve()
    if scratch.drive.upper() not in {"F:", "G:"}:
        raise SystemExit("PSPRECOMP_WSL_SCRATCH must resolve to F: or G:")
    for directory in ("tmp", "home", "cache"):
        (scratch / directory).mkdir(parents=True, exist_ok=True)
    command = [r"C:\Windows\System32\wsl.exe", "--exec", "/usr/bin/env",
               "TMPDIR=" + wsl_path(scratch / "tmp"), "HOME=" + wsl_path(scratch / "home"),
               "XDG_CACHE_HOME=" + wsl_path(scratch / "cache"), "CCACHE_DISABLE=1", *argv]
    try:
        return subprocess.run(command, check=True, text=True, capture_output=True)
    except subprocess.CalledProcessError as error:
        if error.stdout:
            print(error.stdout, end="")
        if error.stderr:
            print(error.stderr, end="", file=sys.stderr)
        raise


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest().upper()


def sha256_wsl(path: str) -> str:
    result = run_wsl(["sha256sum", path])
    return result.stdout.split()[0].upper()


def relative_or_absolute(path: Path, root: Path) -> str:
    try:
        return path.resolve().relative_to(root.resolve()).as_posix()
    except ValueError:
        return path.resolve().as_posix()


def is_inside(path: Path, root: Path) -> bool:
    try:
        path.relative_to(root)
    except ValueError:
        return False
    return True


def require_file(path: Path, label: str) -> None:
    if not path.is_file():
        raise SystemExit(f"missing {label}: {path}")


def parse_args() -> argparse.Namespace:
    script = Path(__file__).resolve()
    worktree = script.parents[2]
    workspace = worktree.parent
    default_overlay = (
        workspace / "research" / "donor-gow-20261020" / "native-donor-candidate"
        / "overlay" / "PSPRecomp"
    )
    default_output = workspace / "research" / "native-mpeg-20261020" / "public-frontend-build"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--worktree", type=Path, default=worktree)
    parser.add_argument("--overlay-root", type=Path, default=default_overlay)
    parser.add_argument("--ffmpeg-prefix", required=True)
    parser.add_argument("--output-dir", type=Path, default=default_output)
    parser.add_argument("--receipt", type=Path)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    worktree = args.worktree.resolve()
    output_dir = args.output_dir.resolve()
    receipt_path = (args.receipt or output_dir / "native-mpeg-launcher-build.v1.json").resolve()
    overlay = args.overlay_root.resolve()
    if output_dir.drive.upper() not in {"F:", "G:"} or not args.ffmpeg_prefix.startswith(("/mnt/f/", "/mnt/g/")):
        raise SystemExit("Frontend outputs and codec prefix must use F:/G: storage")

    # Build artifacts and receipts must remain in the research/output area;
    # never let this helper write into the source worktree.
    if is_inside(output_dir, worktree):
        raise SystemExit(f"output directory is inside the source worktree: {output_dir}")
    if is_inside(receipt_path, worktree):
        raise SystemExit(f"receipt is inside the source worktree: {receipt_path}")
    if output_dir.exists():
        raise SystemExit(f"output directory already exists; refusing overwrite: {output_dir}")
    if receipt_path.exists():
        raise SystemExit(f"receipt already exists; refusing overwrite: {receipt_path}")

    source_specs = {
        "mpeg": worktree / "tools" / "native_mpeg" / "mpeg.cpp",
        "native_mpeg": worktree / "tools" / "native_mpeg" / "native_mpeg.cpp",
        "native_mpeg_header": worktree / "tools" / "native_mpeg" / "native_mpeg.hpp",
        "audio_pes": worktree / "tools" / "native_mpeg" / "audio_pes.cpp",
        "audio_pes_header": worktree / "tools" / "native_mpeg" / "audio_pes.hpp",
        "h264_decoder": worktree / "runtime" / "src" / "native_video" / "h264_decoder.cpp",
        "h264_decoder_header": worktree / "runtime" / "src" / "native_video" / "h264_decoder.hpp",
        "native_audio": worktree / "runtime" / "src" / "native_audio" / "native_audio.cpp",
        "native_audio_header": worktree / "runtime" / "src" / "native_audio" / "native_audio.hpp",
    }
    for name, path in source_specs.items():
        require_file(path, name)
    source_hashes_before = {
        name: sha256_file(path) for name, path in source_specs.items()
    }

    include_dirs = [
        f"{args.ffmpeg_prefix}/include",
        wsl_path(worktree / "tools" / "native_mpeg"),
        wsl_path(worktree / "runtime" / "src" / "native_video"),
        wsl_path(worktree / "runtime" / "src" / "native_audio"),
        wsl_path(overlay / "include"),
        wsl_path(overlay / "profiles" / "web" / "host"),
        wsl_path(overlay / "profiles" / "web" / "third_party" / "at3_standalone"),
    ]
    for directory in include_dirs:
        result = run_wsl(["test", "-d", directory])
        if result.returncode != 0:
            raise SystemExit(f"missing WSL include directory: {directory}")

    ffmpeg_libraries = {
        "ffmpeg_avcodec": f"{args.ffmpeg_prefix}/lib/libavcodec.a",
        "ffmpeg_avutil": f"{args.ffmpeg_prefix}/lib/libavutil.a",
    }
    for name, path in ffmpeg_libraries.items():
        run_wsl(["test", "-f", path])

    output_dir.mkdir(parents=True, exist_ok=False)
    object_dir = output_dir / "objects"
    object_dir.mkdir(parents=True, exist_ok=True)
    (output_dir / "tests").mkdir()

    compiler = "/usr/bin/g++"
    flags = ["-O3", "-DNDEBUG", "-std=c++20", "-Wall", "-Wextra", "-Wpedantic"]
    include_flags = [item for directory in include_dirs for item in ("-I", directory)]
    units = {
        "mpeg": source_specs["mpeg"],
        "native_mpeg": source_specs["native_mpeg"],
        "h264_decoder": source_specs["h264_decoder"],
        "audio_pes": source_specs["audio_pes"],
        "native_audio": source_specs["native_audio"],
    }
    objects: dict[str, dict[str, str]] = {}
    commands: list[str] = []
    for name, source in units.items():
        object_path = object_dir / f"{name}.o"
        command = [
            compiler,
            *flags,
            *include_flags,
            "-c",
            wsl_path(source),
            "-o",
            wsl_path(object_path),
        ]
        commands.append(shell_command(command))
        result = run_wsl(command)
        if result.stdout:
            print(result.stdout, end="")
        if result.stderr:
            print(result.stderr, end="", file=sys.stderr)
        require_file(object_path, f"built object {name}")
        objects[name] = {
            "path": relative_or_absolute(object_path, worktree.parent),
            "sha256": sha256_file(object_path),
        }

    source_hashes_after = {
        name: sha256_file(path) for name, path in source_specs.items()
    }
    if source_hashes_before != source_hashes_after:
        raise SystemExit("source/header hash changed during build; refusing receipt")

    libraries = {
        name: {"path": path, "sha256": sha256_wsl(path)}
        for name, path in ffmpeg_libraries.items()
    }
    source_receipt = {
        name: {
            "path": relative_or_absolute(path, worktree.parent),
            "sha256": source_hashes_before[name],
        }
        for name, path in source_specs.items()
    }
    support_kernel = overlay / "profiles" / "web" / "host" / "kernel.hpp"
    support_headers = {}
    if support_kernel.is_file():
        support_headers["web_profile_kernel"] = {
            "path": relative_or_absolute(support_kernel, worktree.parent),
            "sha256": sha256_file(support_kernel),
        }

    validation_native = output_dir / "tests" / "native_mpeg_test"
    validation_audio = output_dir / "tests" / "audio_pes_test"
    validation_native_command = [
        compiler,
        "-std=c++20",
        "-O2",
        "-DNDEBUG",
        "-Wall",
        "-Wextra",
        "-Wpedantic",
        f"-I{wsl_path(worktree / 'tools' / 'native_mpeg')}",
        f"-I{wsl_path(worktree / 'runtime' / 'src' / 'native_video')}",
        f"-I{args.ffmpeg_prefix}/include",
        wsl_path(worktree / "tools" / "native_mpeg" / "test_native_mpeg.cpp"),
        wsl_path(object_dir / "native_mpeg.o"),
        wsl_path(object_dir / "h264_decoder.o"),
        f"-L{args.ffmpeg_prefix}/lib",
        "-lavcodec",
        "-lavutil",
        "-lm",
        "-latomic",
        "-pthread",
        "-o",
        wsl_path(validation_native),
    ]
    validation_audio_command = [
        compiler,
        "-std=c++20",
        "-O2",
        "-DNDEBUG",
        "-Wall",
        "-Wextra",
        "-Wpedantic",
        f"-I{wsl_path(worktree / 'tools' / 'native_mpeg')}",
        wsl_path(worktree / "tools" / "native_mpeg" / "test_audio_pes.cpp"),
        wsl_path(object_dir / "audio_pes.o"),
        "-o",
        wsl_path(validation_audio),
    ]

    receipt = {
        "schema": SCHEMA,
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "worktree": str(worktree),
        "scope": "object build only; no game linker or product qualification",
        "sources": source_receipt,
        "support_headers": support_headers,
        "objects": objects,
        "libraries": libraries,
        "compiler": compiler,
        "compile_flags": flags,
        "include_dirs": include_dirs,
        "ffmpeg_configuration": {
            "prefix": args.ffmpeg_prefix,
            "required_lgpl_flags": ["--disable-gpl", "--disable-nonfree", "--disable-version3"],
        },
        "compile_commands": commands,
        "validation_commands": [
            shell_command(validation_native_command),
            shell_command([wsl_path(validation_native)]),
            shell_command(validation_audio_command),
            shell_command([wsl_path(validation_audio), "--synthetic-only"]),
        ],
        "invocation": shell_command([sys.executable, *sys.argv]),
    }
    receipt_path.parent.mkdir(parents=True, exist_ok=True)
    receipt_path.write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    print(receipt_path)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
