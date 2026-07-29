#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib
import struct

CASE_COUNT = 8
REPEAT_COUNT = 16
SPACINGS = (0, 1, 2, 4, 8, 12, 16, 20)
HEADER = struct.Struct("<8sII64s64s64siIIII")
TRIAL = struct.Struct("<IIIIIIII")
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + CASE_COUNT * REPEAT_COUNT * TRIAL.size + TAIL.size


def ascii_digest(raw, label):
    try:
        value = raw.decode("ascii")
    except UnicodeDecodeError as exc:
        raise ValueError(f"{label} is not ASCII") from exc
    if len(value) != 64 or any(c not in "0123456789abcdef" for c in value):
        raise ValueError(f"{label} is not lowercase SHA-256")
    return value


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    data = args.raw.read_bytes()
    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    required_manifest = {
        "schema": "psprecomp.irq-control-payload-manifest.v1",
        "probe_id": "HW-IRQ-002",
        "payload_version": "1",
    }
    for key, expected in required_manifest.items():
        if manifest.get(key) != expected:
            raise SystemExit(f"manifest {key} mismatch")
    if len(data) != EXPECTED_SIZE:
        raise SystemExit(f"record size mismatch: {len(data)} != {EXPECTED_SIZE}")
    fields = HEADER.unpack_from(data, 0)
    magic, schema, payload = fields[:3]
    if magic != b"PSPIRQ01" or schema != 1 or payload != 1:
        raise SystemExit("record identity mismatch")
    source = ascii_digest(fields[3], "source hash")
    sequence = ascii_digest(fields[4], "sequence hash")
    profile = ascii_digest(fields[5], "profile hash")
    if (source != manifest["source_bundle_sha256"] or
            sequence != manifest["sequence_words_sha256"] or
            profile != manifest["trace_profile_sha256"]):
        raise SystemExit("embedded identity differs from manifest")
    module_uid, cases, repeats, completed, fatal = fields[6:]
    if cases != CASE_COUNT or repeats != REPEAT_COUNT or \
            completed != CASE_COUNT * REPEAT_COUNT or fatal != 0:
        raise SystemExit("capture completion gate failed")
    offset = HEADER.size
    normalized = []
    ordinals = set()
    for case_index in range(CASE_COUNT):
        observations = []
        for repeat_index in range(REPEAT_COUNT):
            values = TRIAL.unpack_from(data, offset)
            offset += TRIAL.size
            if values[:3] != (case_index, SPACINGS[case_index], repeat_index):
                raise SystemExit("trial coordinate mismatch")
            ordinal = values[3]
            if ordinal >= CASE_COUNT * REPEAT_COUNT or ordinal in ordinals:
                raise SystemExit("execution ordinals are not a permutation")
            ordinals.add(ordinal)
            observations.append({
                "execution_ordinal": ordinal,
                "entry_state": f"0x{values[4]:08X}",
                "after_disable": f"0x{values[5]:08X}",
                "after_restore": f"0x{values[6]:08X}",
                "settled_state": f"0x{values[7]:08X}",
            })
        normalized.append({
            "spacing": SPACINGS[case_index],
            "observations": observations,
        })
    if len(ordinals) != CASE_COUNT * REPEAT_COUNT:
        raise SystemExit("execution ordinals are incomplete")
    record_size, end_magic = TAIL.unpack_from(data, offset)
    if record_size != EXPECTED_SIZE or end_magic != 0x31444E45:
        raise SystemExit("record tail mismatch")
    output = {
        "schema": "psprecomp.hardware-irq-control-result.v1",
        "probe_id": "HW-IRQ-002",
        "review_status": "captured_unreviewed",
        "module_uid": f"0x{module_uid & 0xffffffff:08X}",
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "source_bundle_sha256": source,
        "sequence_words_sha256": sequence,
        "trace_profile_sha256": profile,
        "cases": normalized,
    }
    args.output.write_text(
        json.dumps(output, indent=2, sort_keys=True) + "\n",
        encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
