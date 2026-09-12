#!/usr/bin/env python3
"""Lossless normalizer for the CP0 Status pending timer probe."""
import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent

def load_build():
    spec = importlib.util.spec_from_file_location("psprecomp_cp0_status_pending_timer_build", HERE / "generate_build_id.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

BUILD = load_build()
HEADER = struct.Struct("<8sIII64s64s64si" + "I" * 80)
ROW = struct.Struct("<" + "I" * 16)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + BUILD.ROW_COUNT * ROW.size + TAIL.size
END_MAGIC = 0x30505443

FATAL_NAMES = {
    0: "none",
    1: "module_uid_invalid",
    2: "row_count_mismatch",
    3: "tail_mismatch",
    4: "final_irq_restore_mismatch",
    5: "post_status_restore_mismatch",
    6: "final_status_restore_mismatch",
    7: "final_compare_restore_mismatch",
    10: "entry_ip_pending",
    11: "entry_irq_invalid",
    12: "count_sample_delta_too_large",
    13: "reboot_mask_not_noop",
    14: "original_compare_not_future_half_ring",
    15: "original_compare_too_close",
    18: "other_ip_pending_during_poll",
    20: "poll_timeout",
    21: "poll_iteration_cap",
    23: "row_reboot_not_noop",
    30: "compare_restore_ip7_still_set",
    31: "original_compare_late_after_restore",
}
ROW_NAMES = {1: "reboot_noop_mtc0_a0_status", 2: "interruptman_init_im_0400", 3: "interruptman_enable_im_8000"}

def hex32(value):
    return f"0x{value & 0xFFFFFFFF:08X}"

def ascii_digest(raw, name, structural_errors):
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError:
        structural_errors.append(f"{name} is not ASCII SHA-256")
        return raw.hex()
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        structural_errors.append(f"{name} is not lowercase SHA-256")
        return raw.hex()
    return text

def observed_bits(cause):
    return {
        "ip_any": bool(cause & BUILD.CAUSE_IP_MASK),
        "ip7": bool(cause & BUILD.CAUSE_IP7),
        "ip_other": bool(cause & (BUILD.CAUSE_IP_MASK & ~BUILD.CAUSE_IP7)),
    }

def parse(data, manifest=None):
    if len(data) != EXPECTED_SIZE or EXPECTED_SIZE != BUILD.RECORD_SIZE_BYTES:
        raise ValueError(f"record size {len(data)} does not match expected {BUILD.RECORD_SIZE_BYTES}")
    structural_errors = []
    fields = HEADER.unpack_from(data, 0)
    (magic, schema_version, payload_version, constants_version, source_raw, sequence_raw, profile_raw, module_uid, *header_words) = fields
    if magic != b"PSPC0PT1":
        structural_errors.append("record magic mismatch")
    if schema_version != 1:
        structural_errors.append("schema_version mismatch")
    if payload_version != BUILD.PAYLOAD_VERSION_NUMBER:
        structural_errors.append("payload_version mismatch")
    if constants_version != 1:
        structural_errors.append("constants_version mismatch")
    source_sha = ascii_digest(source_raw, "source_bundle_sha256", structural_errors)
    sequence_sha = ascii_digest(sequence_raw, "sequence_words_sha256", structural_errors)
    profile_sha = ascii_digest(profile_raw, "trace_profile_sha256", structural_errors)
    header_names = [
        "row_count", "completed_rows", "fatal_stage", "completed_phase", "entry_irq", "entry_status",
        "entry_cause", "entry_compare", "entry_count0", "entry_count1", "preflight_count_delta",
        "pre_mutation_count", "orig_delta_pre", "temp_compare", "poll_iterations", "poll_elapsed_count",
        "first_pending_count", "first_pending_cause", "last_poll_count", "last_poll_cause",
        "post_status_restore_status", "post_status_restore_cause", "post_status_restore_count",
        "post_compare_restore_status", "post_compare_restore_cause", "post_compare_restore_count",
        "post_compare_restore_compare", "post_compare_restore_delta", "final_irq", "final_status",
        "final_cause", "final_count", "final_compare", "temp_delta", "poll_after_deadline_delta",
        "poll_iteration_max", "preflight_count_sample_max", "orig_min_delta", "cause_ip_mask", "cause_ip7",
        "reboot_status_mask",
    ] + [f"reserved_{index}" for index in range(39)]
    record = dict(zip(header_names, header_words))
    if record["row_count"] != BUILD.ROW_COUNT:
        structural_errors.append("row count mismatch")
    constants = {
        "temp_delta": BUILD.TEMP_DELTA,
        "poll_after_deadline_delta": BUILD.POLL_AFTER_DEADLINE_DELTA,
        "poll_iteration_max": BUILD.POLL_ITERATION_MAX,
        "preflight_count_sample_max": BUILD.PREFLIGHT_COUNT_SAMPLE_MAX,
        "orig_min_delta": BUILD.ORIG_MIN_DELTA,
        "cause_ip_mask": BUILD.CAUSE_IP_MASK,
        "cause_ip7": BUILD.CAUSE_IP7,
        "reboot_status_mask": BUILD.REBOOT_STATUS_MASK,
    }
    for key, expected in constants.items():
        if record[key] != expected:
            structural_errors.append(f"constant {key} mismatch")
    if manifest is not None:
        expected_manifest = {
            "schema": BUILD.SCHEMA,
            "probe_id": BUILD.PROBE_ID,
            "payload_version": BUILD.PAYLOAD_VERSION,
            "row_count": BUILD.ROW_COUNT,
            "row_size_bytes": BUILD.ROW_SIZE_BYTES,
            "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
            "source_bundle_sha256": source_sha,
            "sequence_words_sha256": sequence_sha,
            "trace_profile_sha256": profile_sha,
        }
        for key, value in expected_manifest.items():
            if manifest.get(key) != value:
                structural_errors.append(f"manifest {key} mismatch")
    row_names = [
        "form_id", "reserved0", "input_status", "input_cause", "input_count", "input_irq",
        "requested_status", "observed_status_0nop", "observed_cause_0nop", "observed_count_0nop",
        "observed_status_later", "observed_cause_later", "observed_count_later", "observed_irq_after",
        "fatal_stage", "reserved1",
    ]
    offset = HEADER.size
    rows = []
    for index in range(BUILD.ROW_COUNT):
        values = ROW.unpack_from(data, offset)
        offset += ROW.size
        row = dict(zip(row_names, values))
        out = {key: (hex32(value) if key not in ("form_id", "input_irq", "observed_irq_after") else value) for key, value in row.items()}
        out["name"] = ROW_NAMES.get(row["form_id"], "unknown")
        out["cause_0nop_bits"] = observed_bits(row["observed_cause_0nop"])
        out["cause_later_bits"] = observed_bits(row["observed_cause_later"])
        rows.append(out)
    record_size, end_magic = TAIL.unpack_from(data, offset)
    if record_size != BUILD.RECORD_SIZE_BYTES:
        structural_errors.append("record_size tail mismatch")
    if end_magic != END_MAGIC:
        structural_errors.append("end_magic tail mismatch")
    out_record = {key: (value if key in ("row_count", "completed_rows", "fatal_stage", "completed_phase", "entry_irq", "final_irq") else hex32(value)) for key, value in record.items()}
    out_record["fatal_name"] = FATAL_NAMES.get(record["fatal_stage"], "unknown")
    out_record["validation_flags"] = hex32(record["reserved_0"])
    out_record["validation_flag_names"] = [
        name for bit, name in [
            (0x00000001, "module_uid_invalid"),
            (0x00000002, "row_count_mismatch"),
            (0x00000004, "tail_mismatch"),
            (0x00000008, "final_irq_restore_mismatch"),
            (0x00000010, "post_status_restore_mismatch"),
            (0x00000020, "final_status_restore_mismatch"),
            (0x00000040, "final_compare_restore_mismatch"),
        ] if record["reserved_0"] & bit
    ]
    out_record["entry_cause_bits"] = observed_bits(record["entry_cause"])
    out_record["first_pending_cause_bits"] = observed_bits(record["first_pending_cause"])
    out_record["post_compare_restore_cause_bits"] = observed_bits(record["post_compare_restore_cause"])
    first_elapsed = record["first_pending_count"] - record["pre_mutation_count"] & 0xFFFFFFFF
    out_record["first_pending_elapsed"] = hex32(first_elapsed)
    out_record["future_compare_event_observed"] = bool((record["first_pending_cause"] & BUILD.CAUSE_IP7) and first_elapsed >= BUILD.TEMP_DELTA and first_elapsed <= (BUILD.TEMP_DELTA + BUILD.POLL_AFTER_DEADLINE_DELTA) and record["poll_iterations"] < BUILD.POLL_ITERATION_MAX)
    return {
        "schema": "psprecomp.cp0-status-pending-timer-probe.normalized.v1",
        "probe_id": BUILD.PROBE_ID,
        "status": "lossless_structural_decode_with_errors" if structural_errors else "lossless_structural_decode_observations_uninterpreted",
        "structural_errors": structural_errors,
        "module_uid": hex32(module_uid),
        "record_size_bytes": record_size,
        "raw_record_sha256": hashlib.sha256(data).hexdigest(),
        "raw_record_hex": data.hex(),
        "source_bundle_sha256": source_sha,
        "sequence_words_sha256": sequence_sha,
        "trace_profile_sha256": profile_sha,
        "record": out_record,
        "rows": rows,
        "limits": [
            "no Count writes; only temporary Compare and exact original Compare restore are in scope",
            "Cause outcomes are retained as observations and do not manufacture expected IP7 behavior",
            "reboot Status row is only a live no-op data write; no EXL/ERL/BEV/vector-mode clearing is claimed",
            "only the first Status read after each MTC0 is an exact 0-NOP adjacency; later row samples are not 4-NOP hazard measurements",
            "no IRQ delivery, Compare==Count, Count crossing Compare, external IP7 sharing, user, or ME claim",
        ],
    }

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("record", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None
        result = parse(args.record.read_bytes(), manifest)
        text = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.output:
            args.output.write_text(text, encoding="utf-8")
        else:
            print(text, end="")
    except (OSError, ValueError) as error:
        print(f"cp0-status-pending-timer normalize failed: {error}", file=sys.stderr)
        return 2
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
