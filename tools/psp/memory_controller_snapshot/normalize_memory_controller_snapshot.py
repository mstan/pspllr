#!/usr/bin/env python3
import argparse
import json
import pathlib
import struct
import sys

import generate_build_id as BUILD

MAGIC0 = 0x4D505350
MAGIC1 = 0x31303043
END_MAGIC = 0x3150434D
HEADER_FORMAT = "<IIII64s64s64s64s64siIIIIIII"
HEADER_SIZE = struct.calcsize(HEADER_FORMAT)
SNAPSHOT_SIZE = 4 + BUILD.ADDRESS_COUNT * 8


class NormalizeError(ValueError):
    """The memory-controller snapshot record does not match the frozen schema."""


def cstring(raw):
    text = raw.decode("ascii")
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        raise NormalizeError(f"invalid sha256 string {text!r}")
    return text


def parse_record(data):
    if len(data) != BUILD.RECORD_SIZE_BYTES:
        raise NormalizeError(f"record size mismatch: expected {BUILD.RECORD_SIZE_BYTES}, got {len(data)}")
    fields = struct.unpack_from(HEADER_FORMAT, data, 0)
    (magic0, magic1, schema_version, payload_version,
     source_sha, profile_sha, research_sha, memoryop_sha, address_sha,
     module_uid, address_count, snapshot_count, record_size,
     completed_snapshots, fatal_stage, reserved0, reserved1) = fields
    if (magic0, magic1) != (MAGIC0, MAGIC1):
        raise NormalizeError("magic mismatch")
    if schema_version != 1 or payload_version != BUILD.PAYLOAD_VERSION:
        raise NormalizeError("schema or payload version mismatch")
    if address_count != BUILD.ADDRESS_COUNT or snapshot_count != BUILD.SNAPSHOT_COUNT:
        raise NormalizeError("count mismatch")
    if record_size != BUILD.RECORD_SIZE_BYTES:
        raise NormalizeError("embedded record size mismatch")
    if completed_snapshots != BUILD.SNAPSHOT_COUNT:
        raise NormalizeError("record did not complete both snapshots")
    if fatal_stage != 0:
        raise NormalizeError(f"probe reported fatal stage {fatal_stage}")
    if reserved0 or reserved1:
        raise NormalizeError("reserved fields are nonzero")
    hashes = {
        "source_bundle_sha256": cstring(source_sha),
        "trace_profile_sha256": cstring(profile_sha),
        "research_doc_sha256": cstring(research_sha),
        "uofw_memoryop_sha256": cstring(memoryop_sha),
        "address_sha256": cstring(address_sha),
    }
    if hashes["address_sha256"] != BUILD.address_digest():
        raise NormalizeError("address digest mismatch")
    offset = HEADER_SIZE
    snapshots = []
    for snapshot_index in range(BUILD.SNAPSHOT_COUNT):
        recorded_index = struct.unpack_from("<I", data, offset)[0]
        if recorded_index != snapshot_index:
            raise NormalizeError(f"snapshot index mismatch at {snapshot_index}")
        offset += 4
        entries = []
        for expected_address in BUILD.MMIO_ADDRESSES:
            address, value = struct.unpack_from("<II", data, offset)
            offset += 8
            if address != expected_address:
                raise NormalizeError(f"address mismatch: expected 0x{expected_address:08X}, got 0x{address:08X}")
            entries.append({"address": f"0x{address:08X}", "value": f"0x{value:08X}"})
        snapshots.append({"snapshot_index": snapshot_index, "entries": entries})
    tail_size, end_magic = struct.unpack_from("<II", data, offset)
    if tail_size != BUILD.RECORD_SIZE_BYTES or end_magic != END_MAGIC:
        raise NormalizeError("tail mismatch")
    offset += 8
    if offset != len(data):
        raise NormalizeError("parser did not consume full record")
    return {
        "schema": "psprecomp.memory-controller-snapshot.normalized.v2",
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "module_uid": f"0x{module_uid & 0xFFFFFFFF:08X}",
        "hashes": hashes,
        "snapshots": snapshots,
        "evidence_boundary": "read-only twelve-address snapshot; values are hardware observations, not reset claims",
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = parse_record(args.raw.read_bytes())
    except (OSError, UnicodeDecodeError, struct.error, NormalizeError) as error:
        print(f"memory-controller snapshot normalize failed: {error}", file=sys.stderr)
        return 2
    text = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.write_bytes(text.encode("utf-8"))
    else:
        print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
