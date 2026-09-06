#!/usr/bin/env python3
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile

import normalize_cp0_status_probe as normalizer

HERE = pathlib.Path(__file__).resolve().parent
DIGESTS = {"source_bundle_sha256": "1" * 64, "sequence_words_sha256": "2" * 64, "trace_profile_sha256": "3" * 64}


def manifest():
    return {"schema": "psprecomp.cp0-status-payload-manifest.v1", "probe_id": "HW-CP0-001", "payload_version": "1", "reboot_status_mask": "0xffbffff9", "prx_sha256": "4" * 64, **DIGESTS}


def valid_record():
    entry = 0xFFFFFFFF
    header = normalizer.HEADER.pack(normalizer.MAGIC, 1, 1, *(value.encode("ascii") for value in DIGESTS.values()), 0x1234, normalizer.REBOOT_STATUS_MASK, 1, 0)
    observation = normalizer.OBSERVATION.pack(entry, entry & normalizer.REBOOT_STATUS_MASK, entry & normalizer.REBOOT_STATUS_MASK, entry)
    return header + observation + normalizer.TAIL.pack(normalizer.RECORD_SIZE, normalizer.END_MAGIC)


def run_case(directory, label, record, metadata, passes):
    raw, manifest_path, output = directory / f"{label}.bin", directory / f"{label}.json", directory / f"{label}.out.json"
    raw.write_bytes(record); manifest_path.write_text(json.dumps(metadata), encoding="utf-8")
    process = subprocess.run([sys.executable, str(HERE / "normalize_cp0_status_probe.py"), str(raw), "--manifest", str(manifest_path), "--output", str(output)], capture_output=True, text=True)
    if (process.returncode == 0) != passes: raise AssertionError(f"{label}: {process.stderr}")
    if passes:
        if json.loads(output.read_text(encoding="utf-8"))["raw_sha256"] != hashlib.sha256(record).hexdigest(): raise AssertionError("raw hash drift")
    elif output.exists(): raise AssertionError(f"{label}: rejection created output")


def main():
    record = valid_record()
    assert len(record) == normalizer.RECORD_SIZE
    with tempfile.TemporaryDirectory() as temporary:
        directory = pathlib.Path(temporary)
        run_case(directory, "valid", record, manifest(), True)
        run_case(directory, "truncated", record[:-1], manifest(), False)
        wrong_mask = bytearray(record); wrong_mask[normalizer.HEADER.size + 4:normalizer.HEADER.size + 8] = (0).to_bytes(4, "little")
        run_case(directory, "bad_requested", bytes(wrong_mask), manifest(), False)
        wrong_manifest = manifest(); wrong_manifest["reboot_status_mask"] = "0xffffffff"
        run_case(directory, "bad_manifest", record, wrong_manifest, False)
        restore_mismatch = bytearray(record)
        restore_offset = normalizer.HEADER.size + 12
        restore_mismatch[restore_offset:restore_offset + 4] = (0).to_bytes(4, "little")
        run_case(directory, "restore_mismatch", bytes(restore_mismatch), manifest(), True)
        rejected = json.loads((directory / "restore_mismatch.out.json").read_text(encoding="utf-8"))
        if not rejected["acceptance_blocked"] or rejected["observation"]["restore_matches_entry"]:
            raise AssertionError("restore mismatch was not recorded and blocked")
    print("CP0 Status host rejection tests passed")
    return 0


if __name__ == "__main__": raise SystemExit(main())
