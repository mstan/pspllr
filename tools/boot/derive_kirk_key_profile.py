#!/usr/bin/env python3
"""Extract an explicit bounded KIRK compatibility key profile from pinned data.

Only public data declarations are parsed; no reference implementation executes.
Hardware key-slot numbers and reference table indices are deliberately distinct.
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
SOURCE_SHA256 = "e7950fa875a07e982fb97f3ef587a1a767d5ec847908760efa24d269815d4977"
CMD7_SHA256 = "8bd59d241238f1ea4e3ac7d410672a839fd62dbe4bb424df55c8678289f4188a"
CMD1_SHA256 = "cc8df6fadcd994f857a96c76e1e88d520f5ee5964a5d61b09946d21f6add0421"
PROFILE = "public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1"


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def derive(source: bytes) -> tuple[bytes, dict]:
    if len(source) != 34657 or digest(source) != SOURCE_SHA256:
        raise ValueError("KIRK data source differs from the pinned reference")
    text = re.sub(rb"/\*.*?\*/|//[^\n]*", b"", source, flags=re.S)
    tables = re.findall(rb"keyvault\[0x80\]\[0x10\]\s*=\s*\{(.*?)\};", text, re.S)
    kirk1 = re.findall(rb"kirk1_key\[[^]]*\]\s*=\s*\{([^}]+)\}", text)
    if len(tables) != 1 or len(kirk1) != 1:
        raise ValueError("KIRK data declarations are not unique")
    parse = lambda body: bytes(int(value, 16) for value in re.findall(rb"0x([0-9a-fA-F]{2})\b", body))
    vault, command1 = parse(tables[0]), parse(kirk1[0])
    if len(vault) != 128 * 16 or len(command1) != 16:
        raise ValueError("KIRK data declaration extent mismatch")
    # kirk_4_7_get_key(key_type) indexes keyvault[key_type] directly.
    # uOFW's hardware key-slot is keyseed+4; that offset is absent here.
    command7 = vault[0x43 * 16:0x44 * 16]
    if digest(command7) != CMD7_SHA256 or digest(command1) != CMD1_SHA256:
        raise ValueError("KIRK extracted key identity mismatch")
    data = command7 + command1
    return data, {
        "schema": "psprecomp.kirk-static-key-profile.v1",
        "profile_identity": PROFILE,
        "evidence": "public compatibility data; hardware slot assignments from uOFW; not a hardware key capture",
        "hardware_observed": False,
        "source_sha256": digest(source),
        "size": len(data),
        "sha256": digest(data),
        "command7": {"keyseed": 0x43, "hardware_keyslot": 0x47,
                     "reference_table_row": 0x43, "file_offset": 0,
                     "key_sha256": digest(command7)},
        "command1": {"hardware_keyslot": 2, "file_offset": 16,
                     "key_sha256": digest(command1)},
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path,
                        default=ROOT.parent / "refs/pspdecrypt/libkirk/kirk_engine.c")
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    try:
        source = args.source.resolve(strict=True)
        output = args.output_dir.resolve()
        destinations = [output / "kirk-static-keys.bin", output / "key-evidence.json"]
        for destination in destinations:
            if source == destination.resolve() or (destination.exists() and source.samefile(destination)):
                raise ValueError("KIRK key output aliases its source")
        if all(path.exists() for path in destinations) and destinations[0].samefile(destinations[1]):
            raise ValueError("KIRK key outputs alias each other")
        if source.stat().st_size != 34657:
            raise ValueError("KIRK data source size differs from the pinned reference")
        data, evidence = derive(source.read_bytes())
        evidence["source_path"] = source.as_posix()
        output.mkdir(parents=True, exist_ok=True)
        destinations[0].write_bytes(data)
        destinations[1].write_bytes((json.dumps(evidence, sort_keys=True, indent=2) + "\n").encode("utf-8"))
        print(json.dumps({"keys": str(destinations[0]), "evidence": str(destinations[1]),
                          "profile_identity": PROFILE}))
        return 0
    except (OSError, ValueError) as error:
        print(json.dumps({"error": str(error)}), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
