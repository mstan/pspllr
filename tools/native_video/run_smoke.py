#!/usr/bin/env python3
"""Build the optional FFmpeg-backed H.264 backend and preserve a receipt."""

from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
from pathlib import Path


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


def read_reference(path: Path) -> dict[str, str]:
    result: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            result[key] = value
    return result


def owned_source_hash(root: Path) -> str:
    digest = hashlib.sha256()
    for path in sorted(
        list((root / "runtime/src/native_video").glob("*.cpp"))
        + list((root / "runtime/src/native_video").glob("*.hpp"))
        + list((root / "runtime/src/native_video").glob("CMakeLists.txt"))
        + list((root / "tools/native_video").glob("*.cpp"))
        + list((root / "tools/native_video").glob("*.py"))
    ):
        digest.update(path.relative_to(root).as_posix().encode("utf-8"))
        digest.update(b"\0")
        digest.update(path.read_bytes())
    return digest.hexdigest()


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def wsl_sha256(wsl: str, cwd: Path, path: str) -> str:
    result = subprocess.run(
        [wsl, "--cd", wsl_path(cwd), "--exec", "sha256sum", path],
        check=False, text=True, capture_output=True)
    if result.returncode != 0:
        raise RuntimeError(f"sha256sum failed for {path}: {result.stderr.strip()}")
    digest = result.stdout.strip().split()
    if not digest:
        raise RuntimeError(f"sha256sum returned no digest for {path}")
    return digest[0]


def ffmpeg_library_path(prefix: str, library: str) -> str:
    if prefix.startswith("/"):
        return prefix.rstrip("/") + "/lib/" + library
    return wsl_path(Path(prefix) / "lib" / library)


def run_case(binary: Path, root: Path, input_path: Path, report: Path,
             wsl: str, ppm_dir: Path | None = None) -> int:
    args = [wsl_path(binary), "--input", wsl_path(input_path), "--report", wsl_path(report)]
    if ppm_dir is not None:
        args.extend(["--ppm-dir", wsl_path(ppm_dir)])
    command = [wsl, "--cd", wsl_path(root), "--exec", *args]
    return subprocess.run(command, check=False).returncode


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--ffmpeg-prefix", default="/tmp/native-avc-20261020/prefix-min",
                        help="WSL path to the audited LGPL-only FFmpeg prefix")
    parser.add_argument("--input", type=Path, required=True)
    parser.add_argument("--research-receipt", type=Path, required=True)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--ppm-dir", type=Path)
    parser.add_argument("--root-source", type=Path,
                        default=Path(__file__).resolve().parents[2])
    parser.add_argument("--wsl-exe", default="wsl.exe")
    args = parser.parse_args()

    root = args.root_source.resolve()
    input_path = args.input.resolve()
    reference_path = args.research_receipt.resolve()
    build = args.build_dir.resolve()
    if build.exists() and any(build.iterdir()):
        raise RuntimeError(f"build directory must be new and empty: {build}")
    build.mkdir(parents=True, exist_ok=True)
    bridge = build / "bridge"
    report_path = build / "decoder-report.json"
    bad_header = build / "bad-header.pesbin"
    bad_size = build / "bad-size.pesbin"
    bad_payload = build / "bad-payload.pesbin"
    bad_header.write_bytes(b"\x01\x02\x03\x04")
    bad_size.write_bytes((0).to_bytes(8, "little") + (0).to_bytes(4, "little"))
    bad_payload.write_bytes((0).to_bytes(8, "little") + (4).to_bytes(4, "little") +
                            b"\x00\x00\x00\x00")
    bad_header_report = build / "bad-header-report.json"
    bad_size_report = build / "bad-size-report.json"
    bad_payload_report = build / "bad-payload-report.json"

    source = wsl_path(root / "runtime/src/native_video")
    build_wsl = wsl_path(bridge)
    run_wsl(args.wsl_exe, root, "cmake", "-G", "Ninja", "-S", source, "-B", build_wsl,
            f"-DNATIVE_VIDEO_FFMPEG_PREFIX={args.ffmpeg_prefix}",
            "-DNATIVE_VIDEO_BUILD_SMOKE=ON", "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON")
    run_wsl(args.wsl_exe, root, "cmake", "--build", build_wsl,
            "--target", "psprecomp_native_video_smoke",
            "psprecomp_native_video_license_test", "-j2")
    binary = bridge / "psprecomp_native_video_smoke"
    license_test = bridge / "psprecomp_native_video_license_test"
    run_wsl(args.wsl_exe, root, wsl_path(license_test))
    normal_exit = run_case(binary, root, input_path, report_path, args.wsl_exe,
                            args.ppm_dir.resolve() if args.ppm_dir else None)
    bad_header_exit = run_case(binary, root, bad_header, bad_header_report, args.wsl_exe)
    bad_size_exit = run_case(binary, root, bad_size, bad_size_report, args.wsl_exe)
    bad_payload_exit = run_case(binary, root, bad_payload, bad_payload_report, args.wsl_exe)
    if (normal_exit != 0 or bad_header_exit == 0 or bad_size_exit == 0 or
            bad_payload_exit == 0):
        raise RuntimeError("decoder smoke or malformed-input case returned an unexpected status")

    decoder_report = json.loads(report_path.read_text(encoding="utf-8"))
    bad_header_report_json = json.loads(bad_header_report.read_text(encoding="utf-8"))
    bad_size_report_json = json.loads(bad_size_report.read_text(encoding="utf-8"))
    bad_payload_report_json = json.loads(bad_payload_report.read_text(encoding="utf-8"))
    reference = read_reference(reference_path)
    reference_hash = "0x" + reference.get("frame_hash_fnv_mix", "").removeprefix("0x")
    reference_width = reference.get("frame_width")
    reference_height = reference.get("frame_height")
    reference_first_hash = "0x" + reference.get("first_frame_hash", "").removeprefix("0x")
    reference_middle_hash = "0x" + reference.get("middle_frame_hash", "").removeprefix("0x")
    reference_late_hash = "0x" + reference.get("late_frame_hash", "").removeprefix("0x")
    comparison = {
        "reference_receipt": str(reference_path),
        "frame_count_match": str(decoder_report.get("frames")) == reference.get("frames"),
        "frame_hash_fnv_mix_match": decoder_report.get("frame_hash_fnv_mix") ==
        reference_hash,
        "first_frame_hash_match": decoder_report.get("first_frame_hash") ==
        reference_first_hash,
        "middle_frame_hash_match": decoder_report.get("middle_frame_hash") ==
        reference_middle_hash,
        "late_frame_hash_match": decoder_report.get("late_frame_hash") ==
        reference_late_hash,
        "nonzero_frames_match": str(decoder_report.get("nonzero_frames")) ==
        reference.get("nonzero_frames"),
        "distinct_frame_hashes_match": str(decoder_report.get("distinct_frame_hashes")) ==
        reference.get("distinct_frame_hashes"),
        "dimensions_match": str(decoder_report.get("width")) == reference_width and
        str(decoder_report.get("height")) == reference_height,
        "decoded_first_pts_match": str(decoder_report.get("decoded_first_frame_pts_90k")) ==
        reference.get("decoded_first_frame_pts_90k"),
        "decoded_last_pts_match": str(decoder_report.get("decoded_last_frame_pts_90k")) ==
        reference.get("decoded_last_frame_pts_90k"),
        "reference_frames": reference.get("frames"),
        "reference_nonzero_frames": reference.get("nonzero_frames"),
        "reference_distinct_frame_hashes": reference.get("distinct_frame_hashes"),
        "reference_width": reference_width,
        "reference_height": reference_height,
        "reference_decoded_first_pts_90k": reference.get("decoded_first_frame_pts_90k"),
        "reference_decoded_last_pts_90k": reference.get("decoded_last_frame_pts_90k"),
        "reference_frame_hash_fnv_mix": reference_hash,
        "reference_first_frame_hash": reference_first_hash,
        "reference_middle_frame_hash": reference_middle_hash,
        "reference_late_frame_hash": reference_late_hash,
        "actual_frames": decoder_report.get("frames"),
        "actual_nonzero_frames": decoder_report.get("nonzero_frames"),
        "actual_distinct_frame_hashes": decoder_report.get("distinct_frame_hashes"),
        "actual_width": decoder_report.get("width"),
        "actual_height": decoder_report.get("height"),
        "actual_decoded_first_pts_90k": decoder_report.get("decoded_first_frame_pts_90k"),
        "actual_decoded_last_pts_90k": decoder_report.get("decoded_last_frame_pts_90k"),
        "actual_first_frame_hash": decoder_report.get("first_frame_hash"),
        "actual_middle_frame_hash": decoder_report.get("middle_frame_hash"),
        "actual_late_frame_hash": decoder_report.get("late_frame_hash"),
        "actual_frame_hash_fnv_mix": decoder_report.get("frame_hash_fnv_mix"),
    }
    required_matches = (
        "frame_count_match",
        "frame_hash_fnv_mix_match",
        "first_frame_hash_match",
        "middle_frame_hash_match",
        "late_frame_hash_match",
        "nonzero_frames_match",
        "distinct_frame_hashes_match",
        "dimensions_match",
        "decoded_first_pts_match",
        "decoded_last_pts_match",
    )
    if not all(comparison[key] for key in required_matches):
        raise RuntimeError(f"decoder differs from research receipt: {comparison}")
    if decoder_report.get("status") != "success" or not decoder_report.get("lgpl_only"):
        raise RuntimeError("successful decoder report did not prove the audited LGPL-only configuration")
    if (bad_header_report_json.get("status") != "error" or
            bad_size_report_json.get("status") != "error" or
            bad_payload_report_json.get("status") != "error"):
        raise RuntimeError("malformed input did not produce explicit structured errors")

    artifact_hashes = {
        "input_pesbin_sha256": sha256_file(input_path),
        "research_receipt_sha256": sha256_file(reference_path),
        "built_smoke_binary_sha256": sha256_file(binary),
        "compile_commands_sha256": sha256_file(bridge / "compile_commands.json"),
        "ffmpeg_avcodec_sha256": wsl_sha256(
            args.wsl_exe, root, ffmpeg_library_path(args.ffmpeg_prefix, "libavcodec.a")),
        "ffmpeg_avutil_sha256": wsl_sha256(
            args.wsl_exe, root, ffmpeg_library_path(args.ffmpeg_prefix, "libavutil.a")),
    }

    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps({
        "schema": "psprecomp.native-video.h264-repro.v1",
        "backend": "FFmpeg avcodec H.264 parser and decoder",
        "ffmpeg_prefix": args.ffmpeg_prefix,
        "owned_source_sha256": owned_source_hash(root),
        "artifact_sha256": artifact_hashes,
        "cmake_generator": "Ninja",
        "decoder": decoder_report,
        "reference_comparison": comparison,
        "malformed_inputs": {
            "truncated_header": bad_header_report_json,
            "zero_payload_size": bad_size_report_json,
            "invalid_payload": bad_payload_report_json,
        },
        "scope": ["streaming H.264 elementary decode", "owned YUV420P frame copies",
                  "parser and decoder flush", "no PSP timing/audio/movie integration"],
    }, indent=2) + "\n", encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
