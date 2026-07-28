#!/usr/bin/env python3
"""Strictly normalize the fixed PSP DIV-edge result record."""

import argparse
import hashlib
import json
import pathlib
import re
import struct
import sys
from typing import Dict, List, Optional, Tuple


MAGIC = b"PSPDIV01"
END_MAGIC = 0x31444E45
CASE_SPECS: Tuple[Tuple[str, str, int, int], ...] = (
    ("hilo_seed_roundtrip", "roundtrip", 0x13579BDF, 0x2468ACE0),
    ("signed_zero_divide_by_zero", "signed", 0x00000000, 0x00000000),
    ("signed_one_divide_by_zero", "signed", 0x00000001, 0x00000000),
    ("signed_1234_divide_by_zero", "signed", 0x00001234, 0x00000000),
    ("signed_negative_16_divide_by_zero", "signed", 0xFFFFFFF0, 0x00000000),
    ("signed_min_divide_by_zero", "signed", 0x80000000, 0x00000000),
    ("unsigned_zero_divide_by_zero", "unsigned", 0x00000000, 0x00000000),
    ("unsigned_one_divide_by_zero", "unsigned", 0x00000001, 0x00000000),
    ("unsigned_ffff_divide_by_zero", "unsigned", 0x0000FFFF, 0x00000000),
    ("unsigned_10000_divide_by_zero", "unsigned", 0x00010000, 0x00000000),
    ("unsigned_high_bit_divide_by_zero", "unsigned", 0x80000000, 0x00000000),
    ("unsigned_max_divide_by_zero", "unsigned", 0xFFFFFFFF, 0x00000000),
    ("signed_min_divide_negative_one", "signed", 0x80000000, 0xFFFFFFFF),
    ("signed_one_divide_negative_one", "signed", 0x00000001, 0xFFFFFFFF),
    ("signed_normal_positive_positive", "signed", 0x00000064, 0x00000003),
    ("signed_normal_positive_negative", "signed", 0x00000064, 0xFFFFFFFD),
    ("signed_normal_negative_positive", "signed", 0xFFFFFF9C, 0x00000003),
    ("signed_normal_negative_negative", "signed", 0xFFFFFF9C, 0xFFFFFFFD),
    ("unsigned_normal", "unsigned", 0xF0000001, 0x00000011),
    ("unsigned_promoted_runtime", "unsigned", 0x80000000, 0xFFFFFFFF),
)
OPERATION_IDS = {"roundtrip": 0, "signed": 1, "unsigned": 2}
NORMAL_CONTROL_NAMES = {
    "signed_normal_positive_positive",
    "signed_normal_positive_negative",
    "signed_normal_negative_positive",
    "signed_normal_negative_negative",
    "unsigned_normal",
    "unsigned_promoted_runtime",
}
CASE_COUNT = len(CASE_SPECS)
REPEAT_COUNT = 32
HEADER = struct.Struct("<8sII64s64s64siIIIII")
TRIAL = struct.Struct("<IIIIIIIIII")
TAIL = struct.Struct("<II")
RECORD_SIZE = (
    HEADER.size + CASE_COUNT * REPEAT_COUNT * TRIAL.size + TAIL.size
)


class DivProbeError(ValueError):
    """The DIV-edge record is malformed or violates structural expectations."""


def decode_hash(raw: bytes, name: str) -> str:
    try:
        value = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise DivProbeError(f"{name} is not ASCII") from error
    if (len(value) != 64 or
            any(character not in "0123456789abcdef" for character in value)):
        raise DivProbeError(f"{name} is malformed")
    return value


def trial_seed(prefix: int, case_index: int, trial_index: int) -> int:
    return prefix | (case_index << 8) | trial_index


def execution_ordinal(case_index: int, trial_index: int) -> int:
    phase = trial_index % CASE_COUNT
    order_index = (case_index - phase) % CASE_COUNT
    return trial_index * CASE_COUNT + order_index


def signed32(value: int) -> int:
    return value if value < 0x80000000 else value - 0x100000000


def expected_control_output(case_name: str, operation: str,
                            numerator: int, denominator: int,
                            seed_hi: int, seed_lo: int
                            ) -> Optional[Tuple[int, int]]:
    if operation == "roundtrip":
        return seed_hi, seed_lo
    if case_name not in NORMAL_CONTROL_NAMES:
        return None
    if operation == "unsigned":
        quotient = numerator // denominator
        remainder = numerator % denominator
    else:
        signed_numerator = signed32(numerator)
        signed_denominator = signed32(denominator)
        quotient = abs(signed_numerator) // abs(signed_denominator)
        if (signed_numerator < 0) != (signed_denominator < 0):
            quotient = -quotient
        remainder = signed_numerator - quotient * signed_denominator
    return remainder & 0xFFFFFFFF, quotient & 0xFFFFFFFF


def normalize(data: bytes, *,
              expect_source_sha256: Optional[str] = None,
              expect_sequence_sha256: Optional[str] = None,
              expect_profile_sha256: Optional[str] = None,
              run_id: Optional[int] = None,
              launch_log: Optional[bytes] = None,
              cleanup_log: Optional[bytes] = None
              ) -> Dict[str, object]:
    if len(data) != RECORD_SIZE:
        raise DivProbeError(
            f"record size mismatch: expected {RECORD_SIZE}, got {len(data)}"
        )
    (magic, schema_version, payload_version, source_raw, sequence_raw,
     profile_raw, raw_module_uid, case_count, repeat_count,
     undefined_mask, completed_trial_count,
     fatal_stage) = HEADER.unpack_from(data)
    if magic != MAGIC:
        raise DivProbeError("record magic mismatch")
    if (schema_version, payload_version) != (1, 1):
        raise DivProbeError("record schema or payload version mismatch")
    if (case_count, repeat_count) != (CASE_COUNT, REPEAT_COUNT):
        raise DivProbeError("record case or repeat count mismatch")
    if undefined_mask != 0:
        raise DivProbeError("record has unexpected undefined fields")
    if completed_trial_count != CASE_COUNT * REPEAT_COUNT:
        raise DivProbeError("record does not prove every finite trial completed")
    if fatal_stage != 0:
        raise DivProbeError("record reports a fatal payload stage")
    if raw_module_uid <= 0:
        raise DivProbeError("record module UID is invalid")

    source_sha256 = decode_hash(source_raw, "source bundle hash")
    sequence_sha256 = decode_hash(sequence_raw, "sequence words hash")
    profile_sha256 = decode_hash(profile_raw, "trace profile hash")
    for label, actual, expected in (
            ("source bundle", source_sha256, expect_source_sha256),
            ("sequence words", sequence_sha256, expect_sequence_sha256),
            ("trace profile", profile_sha256, expect_profile_sha256)):
        if expected is not None and actual != expected:
            raise DivProbeError(f"{label} SHA-256 mismatch")

    invocation_values = (run_id, launch_log, cleanup_log)
    launched_uid = None
    if any(value is not None for value in invocation_values):
        if any(value is None for value in invocation_values):
            raise DivProbeError("invocation evidence must be supplied as a set")
        if run_id not in (1, 2, 3):
            raise DivProbeError("run ID must be 1, 2, or 3")
        launch_match = re.fullmatch(
            rb"Load/Start host0:/psprecomp_div_edge\.prx "
            rb"UID: (0x[0-9A-F]{8}) Name: psprecomp_div_edge\r?\n?",
            launch_log,
        )
        if launch_match is None:
            raise DivProbeError("launch log does not match the exact payload")
        launched_uid = launch_match.group(1).decode("ascii")
        if int(launched_uid, 16) != raw_module_uid:
            raise DivProbeError(
                "raw record module UID does not match the launch log"
            )
        cleanup_match = re.fullmatch(
            rb"Module Stop/Unload 0x00000000/" +
            re.escape(launch_match.group(1)) +
            rb" Status 0x00000000\r?\n?",
            cleanup_log,
        )
        if cleanup_match is None:
            raise DivProbeError(
                "cleanup log does not prove zero-status stop/unload "
                "for the launched UID"
            )

    tail_offset = RECORD_SIZE - TAIL.size
    record_size, end_magic = TAIL.unpack_from(data, tail_offset)
    if record_size != RECORD_SIZE or end_magic != END_MAGIC:
        raise DivProbeError("record terminator mismatch")

    cases: List[Dict[str, object]] = []
    offset = HEADER.size
    total_anomalies = 0
    for case_index, (case_name, operation, expected_numerator,
                     expected_denominator) in enumerate(CASE_SPECS):
        trials: List[Dict[str, object]] = []
        outputs: List[Tuple[int, int]] = []
        case_anomalies = 0
        for trial_index in range(REPEAT_COUNT):
            (raw_case_id, raw_trial_index, raw_execution_ordinal,
             raw_operation, numerator, denominator, seed_hi, seed_lo,
             output_hi, output_lo) = TRIAL.unpack_from(data, offset)
            offset += TRIAL.size
            anomalies: List[str] = []
            if raw_case_id != case_index:
                anomalies.append("case_id")
            if raw_trial_index != trial_index:
                anomalies.append("trial_index")
            if raw_execution_ordinal != execution_ordinal(
                    case_index, trial_index):
                anomalies.append("execution_ordinal")
            if raw_operation != OPERATION_IDS[operation]:
                anomalies.append("operation")
            if numerator != expected_numerator:
                anomalies.append("numerator")
            if denominator != expected_denominator:
                anomalies.append("denominator")
            if seed_hi != trial_seed(0xA1000000, case_index, trial_index):
                anomalies.append("seed_hi")
            if seed_lo != trial_seed(0xB2000000, case_index, trial_index):
                anomalies.append("seed_lo")
            expected_output = expected_control_output(
                case_name, operation, expected_numerator,
                expected_denominator,
                trial_seed(0xA1000000, case_index, trial_index),
                trial_seed(0xB2000000, case_index, trial_index),
            )
            if expected_output is not None:
                if output_hi != expected_output[0]:
                    anomalies.append("control_output_hi")
                if output_lo != expected_output[1]:
                    anomalies.append("control_output_lo")
            case_anomalies += len(anomalies)
            outputs.append((output_hi, output_lo))
            trials.append({
                "index": trial_index,
                "case_id": raw_case_id,
                "execution_ordinal": raw_execution_ordinal,
                "operation_id": raw_operation,
                "numerator": f"0x{numerator:08X}",
                "denominator": f"0x{denominator:08X}",
                "seed_hi": f"0x{seed_hi:08X}",
                "seed_lo": f"0x{seed_lo:08X}",
                "output_hi": f"0x{output_hi:08X}",
                "output_lo": f"0x{output_lo:08X}",
                "anomalies": anomalies,
            })
        total_anomalies += case_anomalies
        unique_outputs = sorted(set(outputs))
        stable_output = (
            {
                "hi": f"0x{unique_outputs[0][0]:08X}",
                "lo": f"0x{unique_outputs[0][1]:08X}",
            }
            if len(unique_outputs) == 1 else None
        )
        cases.append({
            "case": case_name,
            "operation": operation,
            "repeat_count": REPEAT_COUNT,
            "anomaly_count": case_anomalies,
            "distinct_output_count": len(unique_outputs),
            "stable_output": stable_output,
            "trials": trials,
        })
    if offset != tail_offset:
        raise DivProbeError("internal record-layout mismatch")

    capture: Dict[str, object] = {
        "source_schema": "psprecomp.hardware-div-edge-binary.v1",
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "module_uid": f"0x{raw_module_uid:08X}",
        "review_status": "captured_unreviewed",
        "undefined_mask": "0x00000000",
        "completed_trial_count": completed_trial_count,
        "fatal_stage": fatal_stage,
        "structural_anomaly_count": total_anomalies,
        "control_gate_passed": all(
            case["anomaly_count"] == 0
            for case in cases
            if (case["case"] == "hilo_seed_roundtrip" or
                case["case"] in NORMAL_CONTROL_NAMES)
        ),
        "capture_gate_passed": total_anomalies == 0,
    }
    if run_id is not None:
        capture["invocation"] = {
            "run_id": run_id,
            "module_uid": launched_uid,
            "launch_log_sha256": hashlib.sha256(launch_log).hexdigest(),
            "cleanup_log_sha256": hashlib.sha256(cleanup_log).hexdigest(),
        }

    return {
        "schema": "psprecomp.hardware-div-edge-result.v1",
        "probe_id": "HW-CPU-001",
        "payload": {
            "version": str(payload_version),
            "source_bundle_sha256": source_sha256,
            "sequence_words_sha256": sequence_sha256,
        },
        "profile": {
            "trace_profile_sha256": profile_sha256,
            "scope": (
                "exact user-mode DIV/DIVU leaves with preseeded HI/LO on "
                "the reviewed PSP trace profile"
            ),
        },
        "capture": capture,
        "cases": cases,
        "interpretation_policy": {
            "outputs_are_raw_observations": True,
            "disputed_results_are_not_capture_anomalies": True,
            "semantic_acceptance_requires_external_review": True,
        },
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=pathlib.Path)
    parser.add_argument("--expect-source-sha256")
    parser.add_argument("--expect-sequence-sha256")
    parser.add_argument("--expect-profile-sha256")
    parser.add_argument("--run-id", type=int)
    parser.add_argument("--launch-log", type=pathlib.Path)
    parser.add_argument("--cleanup-log", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = normalize(
            args.capture.read_bytes(),
            expect_source_sha256=args.expect_source_sha256,
            expect_sequence_sha256=args.expect_sequence_sha256,
            expect_profile_sha256=args.expect_profile_sha256,
            run_id=args.run_id,
            launch_log=(
                args.launch_log.read_bytes()
                if args.launch_log is not None else None
            ),
            cleanup_log=(
                args.cleanup_log.read_bytes()
                if args.cleanup_log is not None else None
            ),
        )
    except (OSError, DivProbeError) as error:
        print(f"DIV-edge normalization failed: {error}", file=sys.stderr)
        return 2

    serialized = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(serialized)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as output:
                output.write(serialized)
        except OSError as error:
            print(f"DIV-edge normalization failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
