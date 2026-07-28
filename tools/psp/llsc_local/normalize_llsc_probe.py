#!/usr/bin/env python3
"""Strictly normalize the fixed local user-mode LL/SC result record."""

import argparse
import hashlib
import json
import pathlib
import re
import struct
import sys
from typing import Dict, List, Optional


MAGIC = b"PSPLLS01"
END_MAGIC = 0x31444E45
CASE_NAMES = (
    "baseline",
    "load_control",
    "same_store",
    "near_store_plus_4",
    "far_store_plus_4096",
)
CASE_COUNT = len(CASE_NAMES)
REPEAT_COUNT = 32
HEADER = struct.Struct("<8sII64s64s64siIII")
TRIAL = struct.Struct("<IIII")
TAIL = struct.Struct("<II")
RECORD_SIZE = (
    HEADER.size + CASE_COUNT * REPEAT_COUNT * TRIAL.size + TAIL.size
)


class LLSCError(ValueError):
    """The host0 LL/SC record is malformed or violates expectations."""


def decode_hash(raw: bytes, name: str) -> str:
    try:
        value = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise LLSCError(f"{name} is not ASCII") from error
    if (len(value) != 64 or
            any(character not in "0123456789abcdef" for character in value)):
        raise LLSCError(f"{name} is malformed")
    return value


def trial_seed(prefix: int, case_index: int, trial_index: int) -> int:
    return prefix | (case_index << 12) | trial_index


def normalize(data: bytes, *,
              expect_source_sha256: Optional[str] = None,
              expect_sequence_sha256: Optional[str] = None,
              expect_profile_sha256: Optional[str] = None,
              run_id: Optional[int] = None,
              launch_log: Optional[bytes] = None,
              cleanup_log: Optional[bytes] = None
              ) -> Dict[str, object]:
    if len(data) != RECORD_SIZE:
        raise LLSCError(
            f"record size mismatch: expected {RECORD_SIZE}, got {len(data)}"
        )
    (magic, schema_version, payload_version, source_raw, sequence_raw,
     profile_raw, raw_module_uid, case_count, repeat_count,
     undefined_mask) = HEADER.unpack_from(data)
    if magic != MAGIC:
        raise LLSCError("record magic mismatch")
    if (schema_version, payload_version) != (1, 1):
        raise LLSCError("record schema or payload version mismatch")
    if (case_count, repeat_count) != (CASE_COUNT, REPEAT_COUNT):
        raise LLSCError("record case or repeat count mismatch")
    if undefined_mask != 0:
        raise LLSCError("record has unexpected undefined fields")
    if raw_module_uid <= 0:
        raise LLSCError("record module UID is invalid")

    source_sha256 = decode_hash(source_raw, "source bundle hash")
    sequence_sha256 = decode_hash(sequence_raw, "sequence words hash")
    profile_sha256 = decode_hash(profile_raw, "trace profile hash")
    for label, actual, expected in (
            ("source bundle", source_sha256, expect_source_sha256),
            ("sequence words", sequence_sha256, expect_sequence_sha256),
            ("trace profile", profile_sha256, expect_profile_sha256)):
        if expected is not None and actual != expected:
            raise LLSCError(f"{label} SHA-256 mismatch")
    invocation_values = (run_id, launch_log, cleanup_log)
    if any(value is not None for value in invocation_values):
        if any(value is None for value in invocation_values):
            raise LLSCError("invocation evidence must be supplied as a set")
        if run_id not in (1, 2, 3):
            raise LLSCError("run ID must be 1, 2, or 3")
        launch_match = re.fullmatch(
            rb"Load/Start host0:/psprecomp_llsc_local\.prx "
            rb"UID: (0x[0-9A-F]{8}) Name: psprecomp_llsc_local\r?\n?",
            launch_log,
        )
        if launch_match is None:
            raise LLSCError("launch log does not match the exact payload")
        launched_uid = launch_match.group(1).decode("ascii")
        if int(launched_uid, 16) != raw_module_uid:
            raise LLSCError(
                "raw record module UID does not match the launch log"
            )
        cleanup_match = re.fullmatch(
            rb"Module Stop/Unload 0x00000000/" +
            re.escape(launch_match.group(1)) +
            rb" Status 0x00000000\r?\n?",
            cleanup_log,
        )
        if cleanup_match is None:
            raise LLSCError(
                "cleanup log does not prove zero-status stop/unload "
                "for the launched UID"
            )

    tail_offset = RECORD_SIZE - TAIL.size
    record_size, end_magic = TAIL.unpack_from(data, tail_offset)
    if record_size != RECORD_SIZE or end_magic != END_MAGIC:
        raise LLSCError("record terminator mismatch")

    cases: List[Dict[str, object]] = []
    offset = HEADER.size
    for case_index, case_name in enumerate(CASE_NAMES):
        trials: List[Dict[str, object]] = []
        sc_results: List[int] = []
        anomaly_count = 0
        for trial_index in range(REPEAT_COUNT):
            ll_value, sc_result, target_after, side_after = TRIAL.unpack_from(
                data, offset
            )
            offset += TRIAL.size
            initial = trial_seed(0x11000000, case_index, trial_index)
            sc_value = trial_seed(0x22000000, case_index, trial_index)
            side_value = trial_seed(0x33000000, case_index, trial_index)
            anomalies: List[str] = []
            if ll_value != initial:
                anomalies.append("ll_value")
            if sc_result not in (0, 1):
                anomalies.append("sc_result_nonbinary")
            if sc_result == 1:
                expected_target = sc_value
            elif case_name == "same_store":
                expected_target = side_value
            else:
                expected_target = initial
            if sc_result in (0, 1) and target_after != expected_target:
                anomalies.append("target_after")
            if side_after != side_value:
                anomalies.append("side_after")
            anomaly_count += len(anomalies)
            sc_results.append(sc_result)
            trials.append({
                "index": trial_index,
                "ll_value": f"0x{ll_value:08X}",
                "sc_result": sc_result,
                "target_after": f"0x{target_after:08X}",
                "side_after": f"0x{side_after:08X}",
                "anomalies": anomalies,
            })
        cases.append({
            "case": case_name,
            "repeat_count": REPEAT_COUNT,
            "sc_success_count": sum(value == 1 for value in sc_results),
            "sc_failure_count": sum(value == 0 for value in sc_results),
            "sc_nonbinary_count": sum(
                value not in (0, 1) for value in sc_results
            ),
            "stable_sc_result": (
                sc_results[0] if len(set(sc_results)) == 1 else None
            ),
            "anomaly_count": anomaly_count,
            "trials": trials,
        })
    if offset != tail_offset:
        raise LLSCError("internal record-layout mismatch")

    capture: Dict[str, object] = {
        "source_schema": "psprecomp.hardware-llsc-local-binary.v1",
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "module_uid": f"0x{raw_module_uid:08X}",
        "review_status": "captured_unreviewed",
        "undefined_mask": "0x00000000",
    }
    if run_id is not None:
        capture["invocation"] = {
            "run_id": run_id,
            "module_uid": launched_uid,
            "launch_log_sha256": hashlib.sha256(launch_log).hexdigest(),
            "cleanup_log_sha256": hashlib.sha256(cleanup_log).hexdigest(),
        }

    return {
        "schema": "psprecomp.hardware-llsc-local-result.v1",
        "probe_id": "HW-CPU-002-LLSC-001",
        "payload": {
            "version": str(payload_version),
            "source_bundle_sha256": source_sha256,
            "sequence_words_sha256": sequence_sha256,
        },
        "profile": {
            "trace_profile_sha256": profile_sha256,
            "scope": (
                "aligned module-owned user RAM in one PSPLink user-module "
                "context"
            ),
        },
        "capture": capture,
        "cases": cases,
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
        launch_log = (
            args.launch_log.read_bytes()
            if args.launch_log is not None else None
        )
        cleanup_log = (
            args.cleanup_log.read_bytes()
            if args.cleanup_log is not None else None
        )
        result = normalize(
            args.capture.read_bytes(),
            expect_source_sha256=args.expect_source_sha256,
            expect_sequence_sha256=args.expect_sequence_sha256,
            expect_profile_sha256=args.expect_profile_sha256,
            run_id=args.run_id,
            launch_log=launch_log,
            cleanup_log=cleanup_log,
        )
    except (OSError, LLSCError) as error:
        print(f"LL/SC normalization failed: {error}", file=sys.stderr)
        return 2

    serialized = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(serialized)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as output:
                output.write(serialized)
        except OSError as error:
            print(f"LL/SC normalization failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
