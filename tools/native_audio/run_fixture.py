#!/usr/bin/env python3
"""Run the private qualified PMF ATRAC3+ fixture and compute its receipt.

The executable and LGPL decoder are explicit external inputs.  This script
does not copy them, synthesize PCM, or replace a decoder failure with silence.
It refuses to overwrite an existing WAV, log, or receipt so every run has a
distinct evidence directory or filename.
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

CORE_ROOT = Path(__file__).resolve().parents[2]


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def require_absent(path: Path) -> None:
    if path.exists():
        raise RuntimeError(f"refusing to overwrite existing evidence: {path}")


def require_private_output(path: Path) -> None:
    try:
        path.relative_to(CORE_ROOT)
    except ValueError:
        return
    raise RuntimeError(
        f"refusing source-tree evidence output; choose a private path outside {CORE_ROOT}: {path}"
    )


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True, type=Path)
    parser.add_argument("--pmf", required=True, type=Path)
    parser.add_argument("--wav", required=True, type=Path)
    parser.add_argument("--receipt", required=True, type=Path)
    parser.add_argument("--log", type=Path)
    parser.add_argument("--at3-root", required=True, type=Path)
    parser.add_argument("--at3-library", required=True, type=Path)
    args = parser.parse_args()

    binary = args.binary.resolve()
    pmf = args.pmf.resolve()
    wav = args.wav.resolve()
    receipt = args.receipt.resolve()
    log = (args.log or receipt.with_suffix(".runner.log")).resolve()
    at3_root = args.at3_root.resolve()
    at3_library = args.at3_library.resolve()
    for path in (binary, pmf, at3_library):
        if not path.is_file():
            raise RuntimeError(f"missing required input: {path}")
    for path in (wav, receipt, log):
        require_private_output(path)
        require_absent(path)
    if len({wav, receipt, log}) != 3:
        raise RuntimeError("WAV, receipt and log must have distinct paths")

    wav.parent.mkdir(parents=True, exist_ok=True)
    command = [str(binary), str(pmf), str(wav)]
    completed = subprocess.run(command, capture_output=True, text=True, check=False)
    log.parent.mkdir(parents=True, exist_ok=True)
    log.write_text(
        "argv=" + json.dumps(command, ensure_ascii=False) + "\n"
        + "exit=" + str(completed.returncode) + "\n"
        + "stdout:\n" + completed.stdout
        + "stderr:\n" + completed.stderr,
        encoding="utf-8",
        newline="\n",
    )
    if completed.returncode != 0:
        raise RuntimeError(
            f"fixture runner failed with exit {completed.returncode}; see {log}"
        )
    if not wav.is_file():
        raise RuntimeError("fixture runner succeeded without writing the WAV")
    lines = [line for line in completed.stdout.splitlines() if line.strip()]
    if len(lines) != 1:
        raise RuntimeError("fixture runner did not emit exactly one JSON summary line")
    try:
        summary = json.loads(lines[0])
    except json.JSONDecodeError as error:
        raise RuntimeError("fixture runner summary is not JSON") from error

    required = {
        "private_pes_packets": 2410,
        "stream_zero_pes": 482,
        "concatenated_bytes": 971584,
        "access_units": 1292,
        "codec_params": "0x285c",
        "coded_bytes": 744,
        "channels": 2,
        "sample_rate_hz": 44100,
        "samples_per_frame": 2048,
        "pcm_samples_per_channel": 2646016,
        "distinct_frame_hashes": 1292,
    }
    for key, expected in required.items():
        if summary.get(key) != expected:
            raise RuntimeError(
                f"fixture proof mismatch for {key}: {summary.get(key)!r} != {expected!r}"
            )
    if summary.get("nonzero_samples", 0) == 0:
        raise RuntimeError("fixture proof contains no nonzero PCM")

    source_dir = at3_root / "at3_standalone"
    source_files = {
        "decoder_header": source_dir / "at3_decoders.h",
        "decoder_source": source_dir / "atrac3plus.cpp",
        "license": source_dir / "COPYING.LGPLv2.1",
        "source_commit": source_dir / "SOURCE_COMMIT",
    }
    for name, path in source_files.items():
        if not path.is_file():
            raise RuntimeError(f"missing source-closure file {name}: {path}")

    receipt_data = {
        "schema_version": 1,
        "scope": "private actual PMF ATRAC3+ wrapper boundary; no production qualification",
        "command": command,
        "input": {
            "path": str(pmf),
            "sha256": sha256(pmf),
            "size_bytes": pmf.stat().st_size,
        },
        "source_closure": {
            "at3_root": str(at3_root),
            "at3_library": str(at3_library),
            "at3_library_sha256": sha256(at3_library),
            "files": {name: {"path": str(path), "sha256": sha256(path)}
                      for name, path in source_files.items()},
            "source_commit": source_files["source_commit"].read_text(
                encoding="utf-8"
            ).strip(),
        },
        "decode": summary,
        "artifacts": {
            "binary": {"path": str(binary), "sha256": sha256(binary)},
            "wav": {
                "path": str(wav),
                "size_bytes": wav.stat().st_size,
                "sha256": sha256(wav),
            },
            "runner_log": {"path": str(log), "sha256": sha256(log)},
        },
        "limitations": [
            "The wrapper accepts only the measured codec_params=0x285c stereo 44100 Hz class.",
            "The PES frontend owns the eight-byte access-unit header and supplies exactly 744 coded bytes.",
            "No timestamps are invented or consumed by this wrapper; a movie frontend owns PTS handling.",
            "The external LGPL decoder remains private and is not copied into this repository.",
        ],
    }
    receipt.parent.mkdir(parents=True, exist_ok=True)
    receipt.write_text(
        json.dumps(receipt_data, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    print(json.dumps(receipt_data["decode"], sort_keys=True))
    print(f"receipt={receipt}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except RuntimeError as error:
        print(f"run_fixture.py: {error}", file=sys.stderr)
        raise SystemExit(2)
