#!/usr/bin/env python3
"""Discover explicit prebuilt PSP PRX/oracle pairs without invoking builds."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def discover(root: Path) -> dict[str, object]:
    root = root.resolve(strict=True)
    if not root.is_dir():
        raise ValueError(f"corpus root is not a directory: {root}")

    pairs: list[dict[str, object]] = []
    candidates = sorted(
        root.rglob("*.prx"), key=lambda path: path.relative_to(root).as_posix()
    )
    for prx in candidates:
        if prx.is_symlink() or not prx.is_file():
            continue
        expected = prx.with_suffix(".expected")
        if expected.is_symlink() or not expected.is_file():
            continue
        pairs.append(
            {
                "expected": expected.relative_to(root).as_posix(),
                "expected_bytes": expected.stat().st_size,
                "expected_sha256": _sha256(expected),
                "prx": prx.relative_to(root).as_posix(),
                "prx_bytes": prx.stat().st_size,
                "prx_sha256": _sha256(prx),
            }
        )
    return {"pairs": pairs, "schema": "psprecomp.baremetal-corpus.v1"}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="root of a prebuilt corpus")
    parser.add_argument("--output", type=Path, help="write metadata to this file")
    args = parser.parse_args()
    try:
        manifest = discover(args.root)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    encoded = json.dumps(manifest, indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.write_text(encoded, encoding="utf-8", newline="\n")
    else:
        print(encoded, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
