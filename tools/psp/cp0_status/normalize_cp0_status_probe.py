#!/usr/bin/env python3
"""Fail-closed normalizer for the one-shot reboot Status-mask probe."""

import argparse
import hashlib
import json
import pathlib
import struct
import sys

MAGIC = b"PSPC0S01"
END_MAGIC = 0x31444E45
REBOOT_STATUS_MASK = 0xFFBFFFF9
HEADER = struct.Struct("<8sII64s64s64siIII")
OBSERVATION = struct.Struct("<IIII")
TAIL = struct.Struct("<II")
RECORD_SIZE = HEADER.size + OBSERVATION.size + TAIL.size


class StatusError(ValueError):
    """The fixed CP0 Status record violates its structural contract."""


def digest(raw, label):
    try:
        value = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise StatusError(f"{label} is not ASCII") from error
    if len(value) != 64 or any(char not in "0123456789abcdef" for char in value):
        raise StatusError(f"{label} is not lowercase SHA-256")
    return value


def normalize(data, manifest):
    if len(data) != RECORD_SIZE:
        raise StatusError("record size mismatch")
    fields = HEADER.unpack_from(data)
    magic, schema, payload = fields[:3]
    source_raw, sequence_raw, profile_raw = fields[3:6]
    uid, mask, completed, fatal = fields[6:]
    if (magic, schema, payload) != (MAGIC, 1, 1):
        raise StatusError("record identity mismatch")
    if uid <= 0 or mask != REBOOT_STATUS_MASK or completed != 1 or fatal != 0:
        raise StatusError("record completion or mask gate failed")

    source = digest(source_raw, "source hash")
    sequence = digest(sequence_raw, "sequence hash")
    profile = digest(profile_raw, "profile hash")
    expected_hashes = (
        ("source_bundle_sha256", source),
        ("sequence_words_sha256", sequence),
        ("trace_profile_sha256", profile),
    )
    for key, actual in expected_hashes:
        if manifest.get(key) != actual:
            raise StatusError(f"embedded {key} differs from manifest")

    entry, requested, observed_mask, observed_restore = OBSERVATION.unpack_from(
        data, HEADER.size
    )
    if requested != (entry & REBOOT_STATUS_MASK):
        raise StatusError("requested Status is not entry & reboot mask")
    size, end_magic = TAIL.unpack_from(data, HEADER.size + OBSERVATION.size)
    if size != RECORD_SIZE or end_magic != END_MAGIC:
        raise StatusError("record tail mismatch")

    restore_matches_entry = observed_restore == entry
    return {
        "schema": "psprecomp.hardware-cp0-status-result.v1",
        "probe_id": "HW-CP0-001",
        "review_status": (
            "captured_unreviewed" if restore_matches_entry
            else "capture_rejected_restore_mismatch"
        ),
        "acceptance_blocked": not restore_matches_entry,
        "module_uid": f"0x{uid:08X}",
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "source_bundle_sha256": source,
        "sequence_words_sha256": sequence,
        "trace_profile_sha256": profile,
        "reboot_status_mask": f"0x{mask:08X}",
        "observation": {
            "entry_status": f"0x{entry:08X}",
            "requested_status": f"0x{requested:08X}",
            "observed_after_mask": f"0x{observed_mask:08X}",
            "observed_after_restore": f"0x{observed_restore:08X}",
            "restore_matches_entry": restore_matches_entry,
        },
        "scope": {
            "measured": "one kernel-mode MTC0 Status read-modify-write using entry & 0xffbffff9, then exact restore",
            "excluded": [
                "per-bit sweep",
                "arbitrary Status writes",
                "user-mode privilege",
                "ERET",
                "exception ordering",
                "LLbit ordering",
            ],
        },
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
        required = {
            "schema": "psprecomp.cp0-status-payload-manifest.v1",
            "probe_id": "HW-CP0-001",
            "payload_version": "1",
            "reboot_status_mask": "0xffbffff9",
        }
        if any(manifest.get(key) != value for key, value in required.items()):
            raise StatusError("manifest identity mismatch")
        result = normalize(args.raw.read_bytes(), manifest)
        serialized = json.dumps(result, indent=2, sort_keys=True) + "\n"
        args.output.open("x", encoding="utf-8", newline="\n").write(serialized)
    except (OSError, ValueError, StatusError) as error:
        print(f"cp0-status normalization failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
