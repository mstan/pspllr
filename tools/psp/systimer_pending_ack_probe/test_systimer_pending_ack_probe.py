#!/usr/bin/env python3
import hashlib
import json
import normalize_systimer_pending_ack_probe as norm
import generate_build_id as build
import os
import pathlib
import subprocess
import sys
import tempfile

PENDING = 0x00010000
RESULT_UNATTEMPTED = 0x80000000
ADDR = 0x08804000


def set_snap(vals, off, pending=0, latch=1):
    vals[off] = 10
    vals[off + 1] = 0x00088601
    vals[off + 2] = 0x90000000
    vals[off + 3] = latch
    vals[off + 4] = pending
    vals[off + 5] = 0xFFFFFFFF
    vals[off + 6] = 15


def base_vals():
    vals = [0] * 150
    vals[0] = 0x04083F55
    vals[1] = ADDR
    vals[2] = 1
    vals[3] = 1
    vals[4] = 1
    vals[5] = 65535
    vals[6] = 1000000
    vals[7] = 1000000
    vals[8] = 2000000
    vals[9] = 0
    vals[10] = 1
    vals[11] = 0
    vals[12] = 1
    vals[13] = 1
    vals[14] = 1
    vals[15] = 1
    vals[16] = 1
    vals[17] = 1
    vals[22] = RESULT_UNATTEMPTED

    set_snap(vals, 26, 0, 1)   # entry
    set_snap(vals, 33, 0, 1)   # pre_start
    set_snap(vals, 40, 0, 0)   # after_suspend
    set_snap(vals, 47, PENDING, 0)  # pending
    set_snap(vals, 54, PENDING, 0)  # before_base
    vals[61] = 100
    vals[62] = 0x1234
    vals[63] = 105
    set_snap(vals, 64, 0, 0)   # after_base
    set_snap(vals, 71, 0, 0)   # before_data
    vals[78] = 110
    vals[79] = 0
    vals[80] = 111
    set_snap(vals, 81, 0, 0)   # after_data
    set_snap(vals, 88, PENDING, 0)  # before_restore
    set_snap(vals, 95, 0, 1)   # after_restore
    set_snap(vals, 102, 0, 1)  # callback
    set_snap(vals, 109, 0, 1)  # post_restore

    vals[116] = 10
    vals[117] = 20
    vals[118] = 12
    vals[119] = 1
    vals[120] = PENDING
    vals[121] = 1
    vals[122] = 1
    vals[125] = 0
    vals[126] = 0
    vals[127] = 0
    vals[128] = 7
    vals[129] = 7
    vals[130] = 11
    vals[131] = 0
    vals[132] = 0
    vals[133] = 1
    vals[134] = 7
    vals[147] = 0
    vals[148] = build.RECORD_SIZE_BYTES
    vals[149] = norm.END_MAGIC
    return vals


def pack(vals):
    data = norm.RECORD.pack(
        norm.MAGIC,
        2,
        build.PAYLOAD_VERSION_NUMBER,
        b"0" * 64,
        b"1" * 64,
        b"2" * 64,
        *vals,
    )
    vals = list(vals)
    vals[147] = norm.checksum(data)
    return norm.RECORD.pack(
        norm.MAGIC,
        2,
        build.PAYLOAD_VERSION_NUMBER,
        b"0" * 64,
        b"1" * 64,
        b"2" * 64,
        *vals,
    )


def valid_manifest():
    return {
        "schema": build.SCHEMA,
        "probe_id": build.PROBE_ID,
        "payload_version": build.PAYLOAD_VERSION,
        "record_size_bytes": build.RECORD_SIZE_BYTES,
        "output_path": build.OUTPUT_PATH,
        "source_bundle_sha256": "0" * 64,
        "import_map_sha256": "1" * 64,
        "trace_profile_sha256": "2" * 64,
    }


def parsed(vals, manifest=None):
    if manifest is None:
        manifest = valid_manifest()
    return norm.parse_record(pack(vals), manifest)


def run_cli(raw_path, *args):
    return subprocess.run(
        [sys.executable, str(pathlib.Path(norm.__file__).resolve()), str(raw_path), *args],
        capture_output=True,
        text=True,
        check=False,
    )


def test_base_read_ack_can_qualify_raw_pending_without_callback():
    vals = base_vals()
    vals[124] = 1
    out = parsed(vals)
    assert out["raw_pending_observed"] is True
    assert out["raw_pending_snapshot_observed"] is True
    assert out["pre_handler_pending_claim_qualified"] is True
    assert out["base_read_cleared_pending"] is True
    assert out["data_read_attempted"] == 0
    assert out["delivery_observed"] is False


def test_data_read_ack_is_separate_from_base_ack():
    vals = base_vals()
    set_snap(vals, 64, PENDING, 0)
    set_snap(vals, 71, PENDING, 0)
    set_snap(vals, 81, 0, 0)
    vals[122] = 1
    vals[123] = 1
    out = parsed(vals)
    assert out["raw_pending_observed"] is True
    assert out["raw_pending_snapshot_observed"] is True
    assert out["base_read_cleared_pending"] is False
    assert out["raw_data_read_cleared_pending"] is True
    assert out["data_read_cleared_pending"] is True


def test_delivery_requires_single_callback_with_record_common():
    vals = base_vals()
    vals[18] = 1
    vals[22] = 1
    vals[24] = ADDR
    out = parsed(vals)
    assert out["delivery_observed"] is True
    vals[18] = 2
    assert parsed(vals)["delivery_observed"] is False
    vals[18] = 1
    vals[24] = ADDR + 4
    assert parsed(vals)["delivery_observed"] is False


def test_raw_pending_claim_rejects_lifecycle_mutations():
    cases = []
    vals = base_vals(); vals[2] = 2; cases.append(vals)
    vals = base_vals(); vals[3] = 5; cases.append(vals)
    vals = base_vals(); vals[4] = 0; cases.append(vals)
    vals = base_vals(); vals[9] = 1; cases.append(vals)
    vals = base_vals(); vals[11] = 1; cases.append(vals)
    vals = base_vals(); vals[119] = 0; cases.append(vals)
    vals = base_vals(); set_snap(vals, 47, 0, 0); cases.append(vals)
    vals = base_vals(); vals[16] = 0; cases.append(vals)
    vals = base_vals(); vals[129] = 3; cases.append(vals)
    vals = base_vals(); vals[13] = 0; cases.append(vals)
    vals = base_vals(); vals[14] = 0; cases.append(vals)
    vals = base_vals(); vals[17] = 0; cases.append(vals)
    vals = base_vals(); vals[19] = 1; cases.append(vals)
    vals = base_vals(); vals[20] = 1; cases.append(vals)
    vals = base_vals(); vals[21] = 1; cases.append(vals)
    vals = base_vals(); vals[135] = 1; vals[137] = 1; cases.append(vals)
    vals = base_vals(); vals[136] = 1; vals[137] = 1; cases.append(vals)
    vals = base_vals(); vals[131] = 1; vals[132] = 0xffffffff; cases.append(vals)
    vals = base_vals(); vals[10] = 2; cases.append(vals)
    vals = base_vals(); set_snap(vals, 33, 0, 0); cases.append(vals)
    vals = base_vals(); set_snap(vals, 40, 0, 1); cases.append(vals)
    vals = base_vals(); set_snap(vals, 95, 0, 0); cases.append(vals)
    vals = base_vals(); set_snap(vals, 88, PENDING, 1); cases.append(vals)
    vals = base_vals(); vals[120] = 0; cases.append(vals)
    vals = base_vals(); vals[119] = 2; cases.append(vals)
    vals = base_vals(); set_snap(vals, 54, 0, 0); cases.append(vals)
    vals = base_vals(); vals[125] = 1; cases.append(vals)
    vals = base_vals(); vals[126] = 1; cases.append(vals)
    vals = base_vals(); vals[127] = 1; cases.append(vals)
    vals = base_vals(); vals[133] = 0; cases.append(vals)
    vals = base_vals(); vals[134] = RESULT_UNATTEMPTED; cases.append(vals)
    vals = base_vals(); vals[139] = 1; cases.append(vals)
    # Root review: raw stale pending must reject even if refusal flags lie.
    vals = base_vals(); set_snap(vals, 33, PENDING, 1); cases.append(vals)
    vals = base_vals(); vals[118] = 1000001; cases.append(vals)
    for vals in cases:
        assert parsed(vals)["raw_pending_observed"] is False


def test_checksum_or_manifest_mismatch_preserves_raw_but_blocks_claim():
    vals = base_vals()
    data = bytearray(pack(vals))
    data[240] ^= 0x20
    out = norm.parse_record(bytes(data))
    assert "structural checksum mismatch" in out["structural_errors"]
    assert out["raw_pending_observed"] is False
    assert out["raw_hex"] == bytes(data).hex()


def test_manifest_identity_mismatch_blocks_claim():
    vals = base_vals()
    manifest = {
        "schema": build.SCHEMA,
        "probe_id": "wrong",
        "payload_version": build.PAYLOAD_VERSION,
        "record_size_bytes": build.RECORD_SIZE_BYTES,
        "output_path": build.OUTPUT_PATH,
        "source_bundle_sha256": "0" * 64,
        "import_map_sha256": "1" * 64,
        "trace_profile_sha256": "2" * 64,
    }
    out = norm.parse_record(pack(vals), manifest)
    assert "manifest probe_id mismatch" in out["structural_errors"]
    assert out["raw_pending_observed"] is False


def test_missing_or_wrong_type_manifest_keeps_raw_observation_unqualified():
    data = pack(base_vals())
    missing = norm.parse_record(data)
    assert missing["raw_pending_snapshot_observed"] is True
    assert missing["pre_handler_pending_claim_qualified"] is False
    assert missing["raw_pending_observed"] is False
    assert missing["raw_base_read_cleared_pending"] is True
    assert missing["base_read_cleared_pending"] is False
    assert missing["structural_errors"] == []
    assert "manifest required and must be a JSON object" in missing["qualification"]["reasons"]

    wrong_type = norm.parse_record(data, [])
    assert wrong_type["raw_pending_snapshot_observed"] is True
    assert wrong_type["pre_handler_pending_claim_qualified"] is False
    assert wrong_type["delivery_observed"] is False
    assert "manifest must be a JSON object" in wrong_type["structural_errors"]


def test_callback_timer_id_and_common_ownership_are_required():
    vals = base_vals()
    vals[18] = 1
    vals[22] = 1
    vals[24] = ADDR
    assert parsed(vals)["delivery_observed"] is True
    vals[22] = 5
    out = parsed(vals)
    assert out["raw_callback_observed"] is True
    assert out["delivery_observed"] is False
    vals[22] = 1
    vals[24] = 0
    assert parsed(vals)["delivery_observed"] is False


def test_cli_failure_envelopes_preserve_corrupt_and_partial_raw_bytes():
    data = pack(base_vals())
    with tempfile.TemporaryDirectory() as directory:
        root = pathlib.Path(directory)
        corrupt = bytearray(data)
        corrupt[240] ^= 0x20
        raw_path = root / "corrupt.bin"
        output_path = root / "corrupt.json"
        raw_path.write_bytes(corrupt)
        result = run_cli(raw_path, "--output", str(output_path))
        assert result.returncode == 2
        envelope = json.loads(output_path.read_text(encoding="utf-8"))
        assert envelope["normalization_status"] == "rejected"
        assert envelope["raw_size"] == len(corrupt)
        assert envelope["raw_hex"] == bytes(corrupt).hex()
        assert envelope["raw_sha256"] == hashlib.sha256(corrupt).hexdigest()

        partial = root / "partial.bin"
        partial_output = root / "partial.json"
        partial_data = data[:100]
        partial.write_bytes(partial_data)
        result = run_cli(partial, "--output", str(partial_output))
        assert result.returncode == 2
        envelope = json.loads(partial_output.read_text(encoding="utf-8"))
        assert envelope["raw_size"] == len(partial_data)
        assert envelope["raw_hex"] == partial_data.hex()


def test_cli_rejects_output_aliases_before_writing_inputs():
    data = pack(base_vals())
    with tempfile.TemporaryDirectory() as directory:
        root = pathlib.Path(directory)
        raw_path = root / "raw.bin"
        manifest_path = root / "manifest.json"
        raw_path.write_bytes(data)
        manifest_path.write_text(json.dumps(valid_manifest()), encoding="utf-8")

        accepted_output = root / "normalized.json"
        result = run_cli(raw_path, "--manifest", str(manifest_path), "--output", str(accepted_output))
        assert result.returncode == 0
        normalized = json.loads(accepted_output.read_text(encoding="utf-8"))
        assert normalized["raw_hex"] == data.hex()
        assert normalized["pre_handler_pending_claim_qualified"] is True

        before = raw_path.read_bytes()
        result = run_cli(raw_path, "--manifest", str(manifest_path), "--output", str(raw_path))
        assert result.returncode == 2
        assert "output aliases raw input" in result.stderr
        assert raw_path.read_bytes() == before

        raw_link = root / "raw-hardlink.bin"
        os.link(raw_path, raw_link)
        result = run_cli(raw_path, "--manifest", str(manifest_path), "--output", str(raw_link))
        assert result.returncode == 2
        assert "output aliases raw input" in result.stderr
        assert raw_path.read_bytes() == before

        manifest_before = manifest_path.read_bytes()
        manifest_link = root / "manifest-hardlink.json"
        os.link(manifest_path, manifest_link)
        result = run_cli(raw_path, "--manifest", str(manifest_path), "--output", str(manifest_link))
        assert result.returncode == 2
        assert "output aliases manifest input" in result.stderr
        assert manifest_path.read_bytes() == manifest_before


def run_all():
    tests = [name for name in globals() if name.startswith("test_")]
    for name in sorted(tests):
        globals()[name]()
    print(f"{len(tests)} pending-ack parser tests passed")


if __name__ == "__main__":
    run_all()
