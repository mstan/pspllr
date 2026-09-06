#!/usr/bin/env python3
"""Derive an explicit synthetic 01g SysMem boot-data input from pinned local data.

This is an algebraic pre-kernel handoff profile, not a hardware reset dump.
No reference implementation code is imported or executed.
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
REBOOT_SHA256 = "89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4"
TAG_SOURCE_SHA256 = "a297d995c3509dcf985f675a489a351ac9f8b177c6093f40e9bc22038ce5fbb8"
PROFILE = "synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key"
EVIDENCE = "algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state"


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def derive(reboot: bytes, public_table: bytes) -> tuple[bytes, dict]:
    if len(reboot) != 77320 or digest(reboot) != REBOOT_SHA256:
        raise ValueError("reboot differs from the pinned 01g/6.61 image")
    if digest(public_table) != TAG_SOURCE_SHA256:
        raise ValueError("public tag table source differs from the reviewed input")
    matches = re.findall(rb"keys660_k1\[\]\s*=\s*\{([^}]+)\}", public_table)
    if len(matches) != 1:
        raise ValueError("public keys660_k1 data declaration is not unique")
    key = bytes(int(value, 16) for value in re.findall(rb"0x([0-9a-fA-F]{2})", matches[0]))
    if len(key) != 16 or digest(key) != "44371603be4260a698d64cbc3e4e4cefd4d56b935fd1b54b4b06b01fc694b413":
        raise ValueError("public SysMem tag-key identity mismatch")
    xor_table = reboot[0x120A0:0x120B0]
    seed = bytes(left ^ right for left, right in zip(key, xor_table))
    window = bytearray(0x400)
    window[0x200:0x210] = seed
    data = bytes(window)
    return data, {
        "schema": "psprecomp.postipl-seed-input.v1",
        "profile_identity": PROFILE,
        "evidence": EVIDENCE,
        "hardware_observed": False,
        "upstream_writer": "unknown",
        "reboot_sha256": digest(reboot),
        "public_source_sha256": digest(public_table),
        "xor_table_file_offset": "0x120a0",
        "xor_table_sha256": digest(xor_table),
        "seed_sha256": digest(seed),
        "expected_callback_output_sha256": digest(key),
        "window_sha256": digest(data),
        "window_size": len(data),
        "physical_base": "0x1fc00000",
        "seed_offset": "0x200",
        "other_initial_bytes": "explicit zero-valued synthetic input",
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reboot", type=Path,
                        default=ROOT.parent / "dumps/firmware661/out/PSARDUMPER/reboot_01g.bin")
    parser.add_argument("--public-tag-source", type=Path,
                        default=ROOT.parent / "refs/pspdecrypt/PrxDecrypter.cpp")
    parser.add_argument("--output-dir", required=True, type=Path)
    args = parser.parse_args()
    try:
        inputs = [args.reboot.resolve(strict=True), args.public_tag_source.resolve(strict=True)]
        output = args.output_dir.resolve()
        destinations = [output / "boot-data.bin", output / "seed-evidence.json"]
        for destination in destinations:
            for source in inputs:
                if source == destination.resolve() or (destination.exists() and source.samefile(destination)):
                    raise ValueError("seed output aliases a source input")
        if destinations[0].exists() and destinations[1].exists() and destinations[0].samefile(destinations[1]):
            raise ValueError("seed outputs alias each other")
        # Bound reads of externally supplied source paths before allocation.
        if inputs[0].stat().st_size != 77320 or inputs[1].stat().st_size != 53998:
            raise ValueError("seed source size differs from the pinned inputs")
        data, evidence = derive(inputs[0].read_bytes(), inputs[1].read_bytes())
        evidence.update(reboot_path=inputs[0].as_posix(), public_source_path=inputs[1].as_posix())
        output.mkdir(parents=True, exist_ok=True)
        destinations[0].write_bytes(data)
        destinations[1].write_bytes((json.dumps(evidence, indent=2, sort_keys=True) + "\n").encode("utf-8"))
        print(json.dumps({"window": str(destinations[0]), "evidence": str(destinations[1]),
                          "profile_identity": PROFILE, "hardware_observed": False}))
        return 0
    except (OSError, ValueError) as error:
        print(json.dumps({"error": str(error)}), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
