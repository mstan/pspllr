#!/usr/bin/env python3
"""Byte-exact diff of a fresh real-PSP vfpu recapture against the shipped
`refs/pspautotests` `.expected` transcripts, to disposition `HW-VFPU-004`.

This tool draws no conclusion by itself. It reports one of three verdicts
per file:

* `identical`      -- the fresh hardware capture matches the shipped
                       `.expected` byte for byte. This is provenance
                       evidence *for* that one file on *this* motherboard,
                       not a blanket statement about the other seven.
* `divergent`       -- the fresh capture differs. Per `HARDWARE_ORACLE.md`'s
                       discussion of `HW-VFPU-004`, undefined-bit VFPU
                       results are known to vary by motherboard revision, so
                       a divergence is motherboard-dependence evidence, not
                       automatically a "the shipped file was wrong" finding.
* `failed_to_run`   -- no fresh capture text exists for that test (matches
                       `not_working_on_real_psp.txt`'s bare `vfpu` category
                       listing, or a `gentest.py` run that never produced
                       `__testoutput.txt`). This is the same reading
                       `not_working_on_real_psp.txt` already carries and
                       must not be silently overwritten by a partial or
                       synthetic capture.

Fail-closed: any missing shipped file, or a fresh-capture directory that does
not exist, is a hard error, not a silently skipped/blank verdict.
"""

import argparse
import hashlib
import json
import pathlib
import sys
from typing import Dict, List, Optional


VFPU_TESTS = (
    "colors", "convert", "gum", "matrix", "prefixes", "vavg", "vector",
    "vregs",
)
DEFAULT_SHIPPED_DIR = (
    pathlib.Path(__file__).resolve().parents[4]
    / "refs" / "pspautotests" / "tests" / "cpu" / "vfpu"
)


class RecaptureError(ValueError):
    """The shipped corpus or a fresh capture directory is not usable."""


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def first_difference(shipped: bytes, fresh: bytes) -> Optional[Dict[str, object]]:
    if shipped == fresh:
        return None
    shipped_lines = shipped.splitlines(keepends=True)
    fresh_lines = fresh.splitlines(keepends=True)
    for index, (left, right) in enumerate(zip(shipped_lines, fresh_lines)):
        if left != right:
            return {
                "line_number": index + 1,
                "shipped_line": left.decode("utf-8", "replace").rstrip("\r\n"),
                "fresh_line": right.decode("utf-8", "replace").rstrip("\r\n"),
            }
    return {
        "line_number": min(len(shipped_lines), len(fresh_lines)) + 1,
        "shipped_line": (
            shipped_lines[len(fresh_lines)].decode("utf-8", "replace").rstrip(
                "\r\n")
            if len(fresh_lines) < len(shipped_lines) else None
        ),
        "fresh_line": (
            fresh_lines[len(shipped_lines)].decode("utf-8", "replace").rstrip(
                "\r\n")
            if len(shipped_lines) < len(fresh_lines) else None
        ),
        "note": "one transcript ended before the other",
    }


def compare_one(name: str, shipped_dir: pathlib.Path,
                capture_dir: pathlib.Path) -> Dict[str, object]:
    shipped_path = shipped_dir / f"{name}.expected"
    if not shipped_path.is_file():
        raise RecaptureError(
            f"shipped corpus is missing {shipped_path}; this tool never "
            "treats a missing shipped file as a verdict"
        )
    shipped = shipped_path.read_bytes()
    capture_path = capture_dir / f"{name}.recaptured.txt"

    if not capture_path.is_file() or capture_path.stat().st_size == 0:
        return {
            "test": name,
            "verdict": "failed_to_run",
            "shipped_path": shipped_path.as_posix(),
            "shipped_sha256": sha256_bytes(shipped),
            "capture_path": capture_path.as_posix(),
            "reason": (
                "no non-empty fresh capture text was found; treat this the "
                "same as not_working_on_real_psp.txt's bare 'vfpu' listing"
            ),
        }

    fresh = capture_path.read_bytes()
    diff = first_difference(shipped, fresh)
    if diff is None:
        return {
            "test": name,
            "verdict": "identical",
            "shipped_path": shipped_path.as_posix(),
            "shipped_sha256": sha256_bytes(shipped),
            "capture_path": capture_path.as_posix(),
            "fresh_sha256": sha256_bytes(fresh),
        }
    return {
        "test": name,
        "verdict": "divergent",
        "shipped_path": shipped_path.as_posix(),
        "shipped_sha256": sha256_bytes(shipped),
        "capture_path": capture_path.as_posix(),
        "fresh_sha256": sha256_bytes(fresh),
        "first_difference": diff,
    }


def compare_all(shipped_dir: pathlib.Path,
                capture_dir: pathlib.Path) -> Dict[str, object]:
    if not shipped_dir.is_dir():
        raise RecaptureError(f"shipped corpus directory missing: {shipped_dir}")
    if not capture_dir.is_dir():
        raise RecaptureError(f"capture directory missing: {capture_dir}")
    results: List[Dict[str, object]] = [
        compare_one(name, shipped_dir, capture_dir) for name in VFPU_TESTS
    ]
    counts = {"identical": 0, "divergent": 0, "failed_to_run": 0}
    for result in results:
        counts[result["verdict"]] += 1
    return {
        "schema": "psprecomp.vfpu-recapture-comparison.v1",
        "probe_id": "HW-VFPU-004",
        "review_status": "captured_unreviewed",
        "shipped_dir": shipped_dir.as_posix(),
        "capture_dir": capture_dir.as_posix(),
        "tests": results,
        "counts": counts,
        "note": (
            "identical is provenance evidence for that one file on this "
            "motherboard only; divergent is motherboard-dependence "
            "evidence, not proof the shipped file was ever wrong; "
            "failed_to_run reproduces the not_working_on_real_psp.txt "
            "reading and must not be silently treated as a pass"
        ),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("capture_dir", type=pathlib.Path,
                         help="directory containing <test>.recaptured.txt "
                              "for each of the eight vfpu tests")
    parser.add_argument("--shipped-dir", type=pathlib.Path,
                         default=DEFAULT_SHIPPED_DIR)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = compare_all(args.shipped_dir, args.capture_dir)
    except RecaptureError as error:
        print(f"vfpu recapture comparison failed: {error}", file=sys.stderr)
        return 2

    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(encoded)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(encoded)
        except OSError as error:
            print(f"vfpu recapture comparison failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
