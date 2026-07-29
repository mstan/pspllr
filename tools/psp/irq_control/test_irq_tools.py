#!/usr/bin/env python3
"""Host-only rejection tests for the IRQ-control record normalizer."""

import hashlib
import json
import pathlib
import struct
import subprocess
import sys
import tempfile

import normalize_irq_probe as normalizer


HERE = pathlib.Path(__file__).resolve().parent
DIGESTS = {
    "source_bundle_sha256": "1" * 64,
    "sequence_words_sha256": "2" * 64,
    "trace_profile_sha256": "3" * 64,
}


def manifest():
    return {
        "schema": "psprecomp.irq-control-payload-manifest.v1",
        "probe_id": "HW-IRQ-002",
        "payload_version": "1",
        "prx_sha256": "4" * 64,
        **DIGESTS,
    }


def valid_record():
    header = normalizer.HEADER.pack(
        b"PSPIRQ01", 1, 1,
        DIGESTS["source_bundle_sha256"].encode("ascii"),
        DIGESTS["sequence_words_sha256"].encode("ascii"),
        DIGESTS["trace_profile_sha256"].encode("ascii"),
        0x1234, normalizer.CASE_COUNT, normalizer.REPEAT_COUNT,
        normalizer.CASE_COUNT * normalizer.REPEAT_COUNT, 0,
    )
    trials = bytearray()
    for case_index, spacing in enumerate(normalizer.SPACINGS):
        for repeat_index in range(normalizer.REPEAT_COUNT):
            ordinal = repeat_index * normalizer.CASE_COUNT
            ordinal += (
                case_index - repeat_index
            ) % normalizer.CASE_COUNT
            trials += normalizer.TRIAL.pack(
                case_index, spacing, repeat_index, ordinal, 1, 0, 1, 1
            )
    tail = normalizer.TAIL.pack(
        normalizer.EXPECTED_SIZE, 0x31444E45
    )
    return bytes(header + trials + tail)


def run_case(directory, label, record, metadata, should_pass):
    raw = directory / f"{label}.bin"
    manifest_path = directory / f"{label}.manifest.json"
    output = directory / f"{label}.json"
    raw.write_bytes(record)
    manifest_path.write_text(
        json.dumps(metadata) + "\n", encoding="utf-8"
    )
    process = subprocess.run(
        [
            sys.executable, str(HERE / "normalize_irq_probe.py"),
            str(raw), "--manifest", str(manifest_path),
            "--output", str(output),
        ],
        check=False, capture_output=True, text=True,
    )
    if (process.returncode == 0) != should_pass:
        raise AssertionError(
            f"{label}: rc={process.returncode}, stderr={process.stderr!r}"
        )
    if should_pass:
        result = json.loads(output.read_text(encoding="utf-8"))
        if result["raw_sha256"] != hashlib.sha256(record).hexdigest():
            raise AssertionError("normalized raw hash mismatch")
    elif output.exists():
        raise AssertionError(f"{label}: rejection left an output file")


def main():
    record = valid_record()
    if len(record) != normalizer.EXPECTED_SIZE:
        raise AssertionError("synthetic record size mismatch")
    with tempfile.TemporaryDirectory() as temporary:
        directory = pathlib.Path(temporary)
        run_case(directory, "valid", record, manifest(), True)
        run_case(directory, "truncated", record[:-1], manifest(), False)

        wrong_manifest = manifest()
        wrong_manifest["probe_id"] = "wrong"
        run_case(
            directory, "manifest_identity", record, wrong_manifest, False
        )

        coordinate = bytearray(record)
        struct.pack_into("<I", coordinate, normalizer.HEADER.size, 9)
        run_case(
            directory, "coordinate", bytes(coordinate), manifest(), False
        )

        duplicate = bytearray(record)
        first_ordinal = normalizer.HEADER.size + 12
        second_ordinal = first_ordinal + normalizer.TRIAL.size
        struct.pack_into(
            "<I", duplicate, second_ordinal,
            struct.unpack_from("<I", duplicate, first_ordinal)[0],
        )
        run_case(
            directory, "duplicate_ordinal", bytes(duplicate),
            manifest(), False,
        )

        bad_tail = bytearray(record)
        struct.pack_into("<I", bad_tail, len(bad_tail) - 4, 0)
        run_case(
            directory, "tail", bytes(bad_tail), manifest(), False
        )
    print("IRQ-control host rejection tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
