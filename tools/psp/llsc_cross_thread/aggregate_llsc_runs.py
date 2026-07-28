#!/usr/bin/env python3
"""Aggregate exactly three cross-thread LL/SC captures without voting."""

import argparse
import hashlib
import json
import pathlib
import sys
from typing import Dict, List


RUN_COUNT = 3
CASE_NAMES = (
    "direct_baseline",
    "syscall_only",
    "handoff_control",
    "worker_load_same_word",
    "worker_same_store",
    "worker_near_store_plus_4",
    "worker_far_store_plus_4096",
)
CONTROL_NAMES = CASE_NAMES[:4]


class AggregateError(ValueError):
    """Normalized cross-thread runs cannot support an aggregate."""


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def is_sha256(value: object) -> bool:
    return (
        isinstance(value, str) and len(value) == 64 and
        all(character in "0123456789abcdef" for character in value)
    )


def aggregate(paths: List[pathlib.Path]) -> Dict[str, object]:
    if len(paths) != RUN_COUNT:
        raise AggregateError("exactly three runs are required")
    if len({path.resolve() for path in paths}) != RUN_COUNT:
        raise AggregateError("normalized paths must be distinct")
    runs = [json.loads(path.read_text(encoding="utf-8")) for path in paths]
    normalized_hashes = [sha256_file(path) for path in paths]
    if len(set(normalized_hashes)) != RUN_COUNT:
        raise AggregateError("normalized records must be distinct")
    if any(
            run.get("schema") !=
            "psprecomp.hardware-llsc-cross-thread-result.v1" or
            run.get("probe_id") != "HW-CPU-002-LLSC-002"
            for run in runs):
        raise AggregateError("run identity mismatch")
    raw_hashes = [run["capture"]["raw_sha256"] for run in runs]
    if (not all(is_sha256(value) for value in raw_hashes) or
            len(set(raw_hashes)) != RUN_COUNT):
        raise AggregateError("raw captures must have distinct SHA-256 values")
    invocations = [run["capture"].get("invocation") for run in runs]
    if any(not isinstance(item, dict) for item in invocations):
        raise AggregateError("run lacks invocation evidence")
    if {item.get("run_id") for item in invocations} != {1, 2, 3}:
        raise AggregateError("run IDs must be exactly 1, 2, and 3")
    uids = [item.get("module_uid") for item in invocations]
    if len(set(uids)) != RUN_COUNT or any(
            run["capture"]["module_uid"] != item["module_uid"]
            for run, item in zip(runs, invocations)):
        raise AggregateError("module UIDs are reused or unbound")
    evidence_pairs = [
        (item.get("launch_log_sha256"), item.get("cleanup_log_sha256"))
        for item in invocations
    ]
    if (not all(is_sha256(value) for pair in evidence_pairs for value in pair)
            or len(set(evidence_pairs)) != RUN_COUNT):
        raise AggregateError("invocation evidence is malformed or reused")
    if not all(
            run.get("lifecycle", {}).get("lifecycle_gate_passed") is True
            for run in runs):
        raise AggregateError("every run must pass exact lifecycle cleanup")
    worker_uids = [
        run["lifecycle"]["worker_thread_uid"] for run in runs
    ]
    request_sema_uids = [
        run["lifecycle"]["request_sema_uid"] for run in runs
    ]
    done_sema_uids = [
        run["lifecycle"]["done_sema_uid"] for run in runs
    ]
    if any(len(set(values)) != RUN_COUNT for values in (
            worker_uids, request_sema_uids, done_sema_uids)):
        raise AggregateError(
            "worker and request/done semaphore UIDs must be distinct "
            "across runs"
        )

    first = runs[0]
    identity = {
        "source_bundle_sha256": first["payload"]["source_bundle_sha256"],
        "sequence_contract_sha256":
            first["payload"]["sequence_contract_sha256"],
        "trace_profile_sha256": first["profile"]["trace_profile_sha256"],
    }
    cases: List[Dict[str, object]] = []
    for case_index, case_name in enumerate(CASE_NAMES):
        stable_results: List[object] = []
        anomaly_count = success_count = failure_count = nonbinary_count = 0
        for run in runs:
            run_identity = {
                "source_bundle_sha256":
                    run["payload"]["source_bundle_sha256"],
                "sequence_contract_sha256":
                    run["payload"]["sequence_contract_sha256"],
                "trace_profile_sha256":
                    run["profile"]["trace_profile_sha256"],
            }
            if run_identity != identity:
                raise AggregateError("run identity drift")
            run_cases = run.get("cases")
            if not isinstance(run_cases, list) or len(run_cases) != len(
                    CASE_NAMES):
                raise AggregateError("run case-count mismatch")
            case = run_cases[case_index]
            if (case.get("case") != case_name or
                    case.get("repeat_count") != 32 or
                    len(case.get("trials", ())) != 32):
                raise AggregateError(f"case shape mismatch: {case_name}")
            trial_results = [item.get("sc_result")
                             for item in case["trials"]]
            trial_anomalies = sum(
                len(item.get("anomalies", ())) for item in case["trials"]
            )
            stable = (trial_results[0]
                      if len(set(trial_results)) == 1 else None)
            summary = {
                "sc_success_count": sum(value == 1
                                        for value in trial_results),
                "sc_failure_count": sum(value == 0
                                        for value in trial_results),
                "sc_nonbinary_count": sum(value not in (0, 1)
                                          for value in trial_results),
                "stable_sc_result": stable,
                "anomaly_count": trial_anomalies,
            }
            if any(case.get(key) != value
                   for key, value in summary.items()):
                raise AggregateError(f"case summary drift: {case_name}")
            stable_results.append(stable)
            success_count += summary["sc_success_count"]
            failure_count += summary["sc_failure_count"]
            nonbinary_count += summary["sc_nonbinary_count"]
            anomaly_count += summary["anomaly_count"]
        stable = (
            anomaly_count == 0 and nonbinary_count == 0 and
            stable_results[0] in (0, 1) and
            len(set(stable_results)) == 1
        )
        cases.append({
            "case": case_name,
            "observations": 96,
            "sc_success_count": success_count,
            "sc_failure_count": failure_count,
            "sc_nonbinary_count": nonbinary_count,
            "anomaly_count": anomaly_count,
            "per_run_stable_results": stable_results,
            "stable_without_voting": stable,
            "observed_sc_result": stable_results[0] if stable else None,
        })
    control_gate = all(
        case["case"] in CONTROL_NAMES and
        case["stable_without_voting"] and
        case["observed_sc_result"] == 1
        for case in cases[:len(CONTROL_NAMES)]
    )
    stores_stable = all(case["stable_without_voting"]
                        for case in cases[len(CONTROL_NAMES):])
    return {
        "schema": "psprecomp.hardware-llsc-cross-thread-aggregate.v1",
        "probe_id": "HW-CPU-002-LLSC-002",
        "identity": identity,
        "capture": {
            "review_status": "captured_unreviewed",
            "run_count": RUN_COUNT,
            "normalized_runs": [
                {
                    "path": path.as_posix(),
                    "sha256": normalized_hash,
                    "raw_sha256": run["capture"]["raw_sha256"],
                    "invocation": invocation,
                    "worker_thread_uid":
                        run["lifecycle"]["worker_thread_uid"],
                    "request_sema_uid":
                        run["lifecycle"]["request_sema_uid"],
                    "done_sema_uid":
                        run["lifecycle"]["done_sema_uid"],
                }
                for path, normalized_hash, run, invocation
                in zip(paths, normalized_hashes, runs, invocations)
            ],
        },
        "cases": cases,
        "lifecycle_gate_passed": True,
        "control_gate_passed": control_gate,
        "worker_store_claim_eligible": control_gate and stores_stable,
        "semantic_claim_eligible": control_gate and stores_stable,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("runs", nargs="+", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = aggregate(args.runs)
        encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.output is None:
            sys.stdout.write(encoded)
        else:
            with args.output.open("x", encoding="utf-8", newline="\n") as out:
                out.write(encoded)
    except (OSError, KeyError, TypeError, json.JSONDecodeError,
            AggregateError) as error:
        print(f"cross-thread LL/SC aggregation failed: {error}",
              file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
