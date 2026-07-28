#!/usr/bin/env python3
"""Strictly normalize the bounded cross-thread PSP LL/SC record."""

import argparse
import hashlib
import json
import pathlib
import re
import struct
import sys
from typing import Dict, List, Optional


MAGIC = b"PSPXLS01"
END_MAGIC = 0x31444E45
STATUS_NOT_RUN = -2147483647
CASE_NAMES = (
    "direct_baseline",
    "syscall_only",
    "handoff_control",
    "worker_load_same_word",
    "worker_same_store",
    "worker_near_store_plus_4",
    "worker_far_store_plus_4096",
)
CASE_COUNT = len(CASE_NAMES)
REPEAT_COUNT = 32
HEADER = struct.Struct("<8sII64s64s64siIII")
LIFECYCLE = struct.Struct("<19iII")
TRIAL = struct.Struct("<IIIIiiiIiiI")
TAIL = struct.Struct("<II")
RECORD_SIZE = (
    HEADER.size + LIFECYCLE.size +
    CASE_COUNT * REPEAT_COUNT * TRIAL.size + TAIL.size
)


class LLSCCrossError(ValueError):
    """The cross-thread capture is malformed."""


def decode_hash(raw: bytes, name: str) -> str:
    try:
        value = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise LLSCCrossError(f"{name} is not ASCII") from error
    if (len(value) != 64 or
            any(character not in "0123456789abcdef" for character in value)):
        raise LLSCCrossError(f"{name} is malformed")
    return value


def trial_seed(prefix: int, case_index: int, trial_index: int) -> int:
    return prefix | (case_index << 12) | trial_index


def expected_worker_generation(case_index: int, trial_index: int) -> int:
    """Return the 1-based worker request number in rotated execution order."""
    phase = trial_index % CASE_COUNT
    generation = trial_index * (CASE_COUNT - 2)
    for order_index in range(CASE_COUNT):
        ordered_case = (phase + order_index) % CASE_COUNT
        if ordered_case >= 2:
            generation += 1
        if ordered_case == case_index:
            return generation
    raise AssertionError("case is absent from rotated order")


def normalize(data: bytes, *,
              expect_source_sha256: Optional[str] = None,
              expect_sequence_sha256: Optional[str] = None,
              expect_profile_sha256: Optional[str] = None,
              run_id: Optional[int] = None,
              launch_log: Optional[bytes] = None,
              cleanup_log: Optional[bytes] = None
              ) -> Dict[str, object]:
    if len(data) != RECORD_SIZE:
        raise LLSCCrossError(
            f"record size mismatch: expected {RECORD_SIZE}, got {len(data)}"
        )
    unpacked = HEADER.unpack_from(data)
    (magic, schema_version, payload_version, source_raw, sequence_raw,
     profile_raw, module_uid, case_count, repeat_count,
     undefined_mask) = unpacked
    if magic != MAGIC or (schema_version, payload_version) != (1, 1):
        raise LLSCCrossError("record identity or version mismatch")
    if (case_count, repeat_count) != (CASE_COUNT, REPEAT_COUNT):
        raise LLSCCrossError("record shape mismatch")
    if undefined_mask != 0 or module_uid <= 0:
        raise LLSCCrossError("record header status is invalid")
    source_hash = decode_hash(source_raw, "source bundle hash")
    sequence_hash = decode_hash(sequence_raw, "sequence contract hash")
    profile_hash = decode_hash(profile_raw, "trace profile hash")
    for label, actual, expected in (
            ("source", source_hash, expect_source_sha256),
            ("sequence", sequence_hash, expect_sequence_sha256),
            ("profile", profile_hash, expect_profile_sha256)):
        if expected is not None and actual != expected:
            raise LLSCCrossError(f"{label} SHA-256 mismatch")

    evidence = (run_id, launch_log, cleanup_log)
    if any(item is not None for item in evidence):
        if any(item is None for item in evidence):
            raise LLSCCrossError("invocation evidence must be supplied as a set")
        if run_id not in (1, 2, 3):
            raise LLSCCrossError("run ID must be 1, 2, or 3")
        match = re.fullmatch(
            rb"Load/Start host0:/psprecomp_llsc_xthread\.prx "
            rb"UID: (0x[0-9A-F]{8}) Name: psprecomp_llsc_xthread\r?\n?",
            launch_log,
        )
        if match is None or int(match.group(1), 16) != module_uid:
            raise LLSCCrossError("launch log does not bind the raw module UID")
        cleanup_expected = (
            rb"Module Stop/Unload 0x00000000/" +
            re.escape(match.group(1)) +
            rb" Status 0x00000000\r?\n?"
        )
        if re.fullmatch(cleanup_expected, cleanup_log) is None:
            raise LLSCCrossError("cleanup log is not exact zero-status cleanup")

    lifecycle_values = LIFECYCLE.unpack_from(data, HEADER.size)
    lifecycle_names = (
        "parent_thread_uid", "worker_observed_uid", "parent_priority",
        "worker_priority", "request_sema_uid", "done_sema_uid",
        "worker_thread_uid", "worker_start_status",
        "worker_ready_signal_status", "parent_ready_wait_status",
        "stop_request_signal_status", "stop_done_wait_status",
        "wait_thread_end_status", "terminate_thread_status",
        "fallback_wait_thread_end_status", "worker_exit_status",
        "delete_thread_status", "delete_request_sema_status",
        "delete_done_sema_status", "completed_trials", "fatal_stage",
    )
    lifecycle = dict(zip(lifecycle_names, lifecycle_values))
    uid_gate = (
        all(lifecycle[name] > 0 for name in (
            "parent_thread_uid", "worker_observed_uid", "request_sema_uid",
            "done_sema_uid", "worker_thread_uid"
        )) and
        lifecycle["parent_thread_uid"] != lifecycle["worker_observed_uid"] and
        lifecycle["worker_thread_uid"] == lifecycle["worker_observed_uid"] and
        lifecycle["request_sema_uid"] != lifecycle["done_sema_uid"] and
        0x09 <= lifecycle["parent_priority"] <= 0x77 and
        0x08 <= lifecycle["worker_priority"] <= 0x76 and
        lifecycle["worker_priority"] == lifecycle["parent_priority"] - 1
    )
    cleanup_gate = all(lifecycle[name] == 0 for name in (
        "worker_start_status", "worker_ready_signal_status",
        "parent_ready_wait_status", "stop_request_signal_status",
        "stop_done_wait_status", "wait_thread_end_status",
        "worker_exit_status", "delete_thread_status",
        "delete_request_sema_status", "delete_done_sema_status",
    )) and lifecycle["terminate_thread_status"] == STATUS_NOT_RUN and \
        lifecycle["fallback_wait_thread_end_status"] == STATUS_NOT_RUN
    lifecycle_gate = (
        uid_gate and cleanup_gate and lifecycle["fatal_stage"] == 0 and
        lifecycle["completed_trials"] == CASE_COUNT * REPEAT_COUNT
    )

    tail_offset = RECORD_SIZE - TAIL.size
    if TAIL.unpack_from(data, tail_offset) != (RECORD_SIZE, END_MAGIC):
        raise LLSCCrossError("record terminator mismatch")
    offset = HEADER.size + LIFECYCLE.size
    cases: List[Dict[str, object]] = []
    for case_index, case_name in enumerate(CASE_NAMES):
        trials: List[Dict[str, object]] = []
        results: List[int] = []
        anomaly_count = 0
        for trial_index in range(REPEAT_COUNT):
            values = TRIAL.unpack_from(data, offset)
            offset += TRIAL.size
            (ll_value, sc_result, target_after, side_after,
             operation_status, request_status, worker_wait_status,
             worker_generation, done_status, worker_signal_status,
             worker_observation) = values
            initial = trial_seed(0x11000000, case_index, trial_index)
            sc_value = trial_seed(0x22000000, case_index, trial_index)
            side_value = trial_seed(0x33000000, case_index, trial_index)
            worker_value = trial_seed(0x44000000, case_index, trial_index)
            anomalies: List[str] = []
            if ll_value != initial:
                anomalies.append("ll_value")
            if sc_result not in (0, 1):
                anomalies.append("sc_result_nonbinary")
            failed_target = (
                worker_value
                if case_name == "worker_same_store" else initial
            )
            expected_target = sc_value if sc_result == 1 else failed_target
            if sc_result in (0, 1) and target_after != expected_target:
                anomalies.append("target_after")
            expected_side = (
                worker_value if case_name in (
                    "worker_near_store_plus_4",
                    "worker_far_store_plus_4096",
                ) else side_value
            )
            if side_after != expected_side:
                anomalies.append("side_after")
            if case_name == "syscall_only":
                if operation_status != lifecycle["parent_thread_uid"]:
                    anomalies.append("syscall_thread_uid")
            elif operation_status != 0:
                anomalies.append("operation_status")
            if case_name.startswith("worker_") or case_name == "handoff_control":
                if request_status != 0:
                    anomalies.append("request_signal_status")
                if worker_wait_status != 0:
                    anomalies.append("worker_wait_status")
                expected_generation = expected_worker_generation(
                    case_index, trial_index
                )
                if worker_generation != expected_generation:
                    anomalies.append("worker_generation")
                if done_status != 0:
                    anomalies.append("done_wait_status")
                if worker_signal_status != 0:
                    anomalies.append("worker_signal_status")
                expected_observation = 0
                if case_name == "worker_load_same_word":
                    expected_observation = initial
                elif case_name in (
                    "worker_same_store", "worker_near_store_plus_4",
                    "worker_far_store_plus_4096",
                ):
                    expected_observation = worker_value
                if worker_observation != expected_observation:
                    anomalies.append("worker_observation")
            elif (request_status != 0 or worker_wait_status != 0 or
                  worker_generation != 0 or done_status != 0 or
                  worker_signal_status != 0):
                anomalies.append("unexpected_handoff_status")
            anomaly_count += len(anomalies)
            results.append(sc_result)
            trials.append({
                "index": trial_index,
                "ll_value": f"0x{ll_value:08X}",
                "sc_result": sc_result,
                "target_after": f"0x{target_after:08X}",
                "side_after": f"0x{side_after:08X}",
                "operation_status": operation_status,
                "request_signal_status": request_status,
                "worker_wait_status": worker_wait_status,
                "worker_generation": worker_generation,
                "done_wait_status": done_status,
                "worker_signal_status": worker_signal_status,
                "worker_observation": f"0x{worker_observation:08X}",
                "anomalies": anomalies,
            })
        cases.append({
            "case": case_name,
            "repeat_count": REPEAT_COUNT,
            "sc_success_count": sum(value == 1 for value in results),
            "sc_failure_count": sum(value == 0 for value in results),
            "sc_nonbinary_count": sum(value not in (0, 1)
                                      for value in results),
            "stable_sc_result": (
                results[0] if len(set(results)) == 1 else None
            ),
            "anomaly_count": anomaly_count,
            "trials": trials,
        })
    if offset != tail_offset:
        raise LLSCCrossError("internal layout mismatch")
    capture: Dict[str, object] = {
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "module_uid": f"0x{module_uid:08X}",
        "review_status": "captured_unreviewed",
    }
    if run_id is not None:
        uid = f"0x{module_uid:08X}"
        capture["invocation"] = {
            "run_id": run_id,
            "module_uid": uid,
            "launch_log_sha256": hashlib.sha256(launch_log).hexdigest(),
            "cleanup_log_sha256": hashlib.sha256(cleanup_log).hexdigest(),
        }
    return {
        "schema": "psprecomp.hardware-llsc-cross-thread-result.v1",
        "probe_id": "HW-CPU-002-LLSC-002",
        "payload": {
            "version": str(payload_version),
            "source_bundle_sha256": source_hash,
            "sequence_contract_sha256": sequence_hash,
        },
        "profile": {
            "trace_profile_sha256": profile_hash,
            "scope": "one parent and one worker PSP user thread over module RAM",
        },
        "capture": capture,
        "lifecycle": {
            **lifecycle,
            "uid_gate_passed": uid_gate,
            "cleanup_gate_passed": cleanup_gate,
            "lifecycle_gate_passed": lifecycle_gate,
        },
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
        result = normalize(
            args.capture.read_bytes(),
            expect_source_sha256=args.expect_source_sha256,
            expect_sequence_sha256=args.expect_sequence_sha256,
            expect_profile_sha256=args.expect_profile_sha256,
            run_id=args.run_id,
            launch_log=(args.launch_log.read_bytes()
                        if args.launch_log is not None else None),
            cleanup_log=(args.cleanup_log.read_bytes()
                         if args.cleanup_log is not None else None),
        )
        encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.output is None:
            sys.stdout.write(encoded)
        else:
            with args.output.open("x", encoding="utf-8", newline="\n") as out:
                out.write(encoded)
    except (OSError, LLSCCrossError) as error:
        print(f"cross-thread LL/SC normalization failed: {error}",
              file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
