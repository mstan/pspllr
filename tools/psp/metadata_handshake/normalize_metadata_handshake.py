#!/usr/bin/env python3
"""Strictly normalize the fixed metadata record written to host0."""

import argparse
import hashlib
import json
import pathlib
import struct
import sys
from typing import Dict, Optional


RECORD = struct.Struct("<8sIIiI64sII")
MAGIC = b"PSPMETA3"
END_MAGIC = 0x33444E45


class MetadataError(ValueError):
    """The host0 metadata record is malformed or violates expectations."""


def normalize(data: bytes, *, expect_model: Optional[int] = None,
              expect_devkit: Optional[str] = None,
              expect_source_sha256: Optional[str] = None
              ) -> Dict[str, object]:
    if len(data) != RECORD.size:
        raise MetadataError(
            f"record size mismatch: expected {RECORD.size}, received {len(data)}"
        )
    (magic, schema_version, payload_version, model, devkit_version,
     source_sha256_raw, record_size, end_magic) = RECORD.unpack(data)
    if magic != MAGIC:
        raise MetadataError("record magic mismatch")
    if schema_version != 1 or payload_version != 3:
        raise MetadataError("record schema or payload version mismatch")
    if record_size != RECORD.size or end_magic != END_MAGIC:
        raise MetadataError("record terminator mismatch")
    try:
        source_sha256 = source_sha256_raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise MetadataError("source bundle hash is not ASCII") from error
    if (len(source_sha256) != 64 or
            any(character not in "0123456789abcdef"
                for character in source_sha256)):
        raise MetadataError("source bundle hash is malformed")
    devkit = f"0x{devkit_version:08X}"

    if expect_model is not None and model != expect_model:
        raise MetadataError(
            f"model mismatch: expected {expect_model}, received {model}")
    if expect_devkit is not None and devkit != expect_devkit:
        raise MetadataError(
            f"devkit mismatch: expected {expect_devkit}, received {devkit}")
    if (expect_source_sha256 is not None and
            source_sha256 != expect_source_sha256):
        raise MetadataError("source bundle SHA-256 mismatch")

    return {
        "schema": "psprecomp.hardware-metadata-result.v1",
        "probe_id": "HW-SETUP-001",
        "payload": {
            "version": str(payload_version),
            "source_bundle_sha256": source_sha256,
        },
        "device": {
            "model_api": "kuKernelGetModel",
            "model": model,
            "devkit_version_raw": devkit,
        },
        "capture": {
            "source_schema": "psprecomp.hardware-metadata-binary.v1",
            "raw_sha256": hashlib.sha256(data).hexdigest(),
            "review_status": "captured_unreviewed",
        },
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=pathlib.Path)
    parser.add_argument("--expect-model", type=int)
    parser.add_argument("--expect-devkit")
    parser.add_argument("--expect-source-sha256")
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()

    try:
        result = normalize(
            args.capture.read_bytes(),
            expect_model=args.expect_model,
            expect_devkit=args.expect_devkit,
            expect_source_sha256=args.expect_source_sha256,
        )
    except (OSError, MetadataError) as error:
        print(f"metadata normalization failed: {error}", file=sys.stderr)
        return 2

    serialized = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(serialized)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as output:
                output.write(serialized)
        except OSError as error:
            print(f"metadata normalization failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
