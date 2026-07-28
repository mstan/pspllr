#!/usr/bin/env python3
"""Combine exactly three normalized local LL/SC captures without voting."""

import argparse
import hashlib
import json
import pathlib
import sys
from typing import Dict, List


RUN_COUNT = 3
CASE_NAMES = (
    "baseline",
    "load_control",
    "same_store",
    "near_store_plus_4",
    "far_store_plus_4096",
)


class AggregateError(ValueError):
    """Normalized LL/SC runs do not have the required common shape."""


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def is_sha256(value: object) -> bool:
    return (
        isinstance(value, str) and len(value) == 64 and
        all(character in "0123456789abcdef" for character in value)
    )


def aggregate(paths: List[pathlib.Path]) -> Dict[str, object]:
    if len(paths) != RUN_COUNT:
        raise AggregateError(f"exactly {RUN_COUNT} runs are required")
    resolved_paths = [path.resolve() for path in paths]
    if len(set(resolved_paths)) != RUN_COUNT:
        raise AggregateError("normalized run paths must be distinct")
    runs = [json.loads(path.read_text(encoding="utf-8")) for path in paths]
    normalized_hashes = [sha256_file(path) for path in paths]
    if len(set(normalized_hashes)) != RUN_COUNT:
        raise AggregateError("normalized run records must be distinct")
    raw_hashes = [run["capture"]["raw_sha256"] for run in runs]
    if not all(is_sha256(value) for value in raw_hashes):
        raise AggregateError("raw-capture SHA-256 is malformed")
    if len(set(raw_hashes)) != RUN_COUNT:
        raise AggregateError("raw capture records must be distinct")
    try:
        invocations = [run["capture"]["invocation"] for run in runs]
    except KeyError as error:
        raise AggregateError("run lacks invocation evidence") from error
    run_ids = [invocation["run_id"] for invocation in invocations]
    if set(run_ids) != {1, 2, 3}:
        raise AggregateError("run IDs must be exactly 1, 2, and 3")
    module_uids = [invocation["module_uid"] for invocation in invocations]
    if any(
            run["capture"].get("module_uid") != invocation["module_uid"]
            for run, invocation in zip(runs, invocations)):
        raise AggregateError("raw and invocation module UIDs differ")
    if len(set(module_uids)) != RUN_COUNT:
        raise AggregateError("module UIDs must be distinct")
    invocation_pairs = [
        (
            invocation["launch_log_sha256"],
            invocation["cleanup_log_sha256"],
        )
        for invocation in invocations
    ]
    if not all(
            is_sha256(value)
            for pair in invocation_pairs for value in pair):
        raise AggregateError("invocation evidence SHA-256 is malformed")
    if len(set(invocation_pairs)) != RUN_COUNT:
        raise AggregateError("invocation evidence must be distinct")
    first = runs[0]
    if (first.get("schema") !=
            "psprecomp.hardware-llsc-local-result.v1"):
        raise AggregateError("run schema mismatch")
    if first.get("probe_id") != "HW-CPU-002-LLSC-001":
        raise AggregateError("run probe ID mismatch")

    identity = {
        "source_bundle_sha256": first["payload"]["source_bundle_sha256"],
        "sequence_words_sha256": first["payload"]["sequence_words_sha256"],
        "trace_profile_sha256": first["profile"]["trace_profile_sha256"],
    }
    cases: List[Dict[str, object]] = []
    for case_index, case_name in enumerate(CASE_NAMES):
        stable_results: List[object] = []
        anomaly_count = 0
        success_count = 0
        failure_count = 0
        nonbinary_count = 0
        for run in runs:
            if run.get("schema") != first["schema"]:
                raise AggregateError("run schema drift")
            if run.get("probe_id") != first["probe_id"]:
                raise AggregateError("run probe ID drift")
            run_identity = {
                "source_bundle_sha256":
                    run["payload"]["source_bundle_sha256"],
                "sequence_words_sha256":
                    run["payload"]["sequence_words_sha256"],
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
                raise AggregateError(f"run case-shape mismatch: {case_name}")
            trial_results = [
                trial.get("sc_result") for trial in case["trials"]
            ]
            trial_anomalies = sum(
                len(trial.get("anomalies", ()))
                for trial in case["trials"]
            )
            derived_stable = (
                trial_results[0]
                if len(set(trial_results)) == 1 else None
            )
            expected_summary = {
                "sc_success_count": sum(
                    value == 1 for value in trial_results
                ),
                "sc_failure_count": sum(
                    value == 0 for value in trial_results
                ),
                "sc_nonbinary_count": sum(
                    value not in (0, 1) for value in trial_results
                ),
                "anomaly_count": trial_anomalies,
                "stable_sc_result": derived_stable,
            }
            if any(case.get(key) != value
                   for key, value in expected_summary.items()):
                raise AggregateError(
                    f"run case summary mismatch: {case_name}"
                )
            stable_results.append(case.get("stable_sc_result"))
            anomaly_count += case.get("anomaly_count", 0)
            success_count += case.get("sc_success_count", 0)
            failure_count += case.get("sc_failure_count", 0)
            nonbinary_count += case.get("sc_nonbinary_count", 0)
        accepted_stable = (
            anomaly_count == 0 and nonbinary_count == 0 and
            stable_results[0] in (0, 1) and
            len(set(stable_results)) == 1
        )
        cases.append({
            "case": case_name,
            "observations": RUN_COUNT * 32,
            "sc_success_count": success_count,
            "sc_failure_count": failure_count,
            "sc_nonbinary_count": nonbinary_count,
            "anomaly_count": anomaly_count,
            "per_run_stable_results": stable_results,
            "stable_without_voting": accepted_stable,
            "observed_sc_result": (
                stable_results[0] if accepted_stable else None
            ),
        })

    control_gate_passed = (
        cases[0]["stable_without_voting"] and
        cases[0]["observed_sc_result"] == 1 and
        cases[1]["stable_without_voting"] and
        cases[1]["observed_sc_result"] == 1
    )
    all_cases_stable = all(
        case["stable_without_voting"] for case in cases
    )
    return {
        "schema": "psprecomp.hardware-llsc-local-aggregate.v1",
        "probe_id": first["probe_id"],
        "identity": identity,
        "capture": {
            "review_status": "captured_unreviewed",
            "run_count": RUN_COUNT,
            "normalized_runs": [
                {
                    "path": path.as_posix(),
                    "sha256": normalized_hash,
                    "raw_sha256": run["capture"]["raw_sha256"],
                    "invocation": run["capture"]["invocation"],
                }
                for path, run, normalized_hash
                in zip(paths, runs, normalized_hashes)
            ],
        },
        "cases": cases,
        "all_cases_stable_without_voting": all_cases_stable,
        "control_gate_passed": control_gate_passed,
        "semantic_claim_eligible": (
            control_gate_passed and all_cases_stable
        ),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("runs", nargs="+", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = aggregate(args.runs)
    except (AggregateError, OSError, KeyError, TypeError,
            json.JSONDecodeError) as error:
        print(f"LL/SC aggregation failed: {error}", file=sys.stderr)
        return 2

    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(encoded)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(encoded)
        except OSError as error:
            print(f"LL/SC aggregation failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
