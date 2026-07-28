#!/usr/bin/env python3
"""Combine exactly three normalized DIV-edge captures without voting."""

import argparse
import hashlib
import json
import pathlib
import re
import sys
from typing import Dict, List, Optional, Tuple


RUN_COUNT = 3
REPEAT_COUNT = 32
CASE_SCHEMA: Tuple[Tuple[str, str, int, int], ...] = (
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
CONTROL_NAMES = {
    "hilo_seed_roundtrip",
    "signed_normal_positive_positive",
    "signed_normal_positive_negative",
    "signed_normal_negative_positive",
    "signed_normal_negative_negative",
    "unsigned_normal",
    "unsigned_promoted_runtime",
}
EXPECTED_COMPLETED_TRIALS = len(CASE_SCHEMA) * REPEAT_COUNT
HEX32 = re.compile(r"0x[0-9A-F]{8}")


class AggregateError(ValueError):
    """Normalized DIV runs do not satisfy the three-run contract."""


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def is_sha256(value: object) -> bool:
    return (
        isinstance(value, str) and len(value) == 64 and
        all(character in "0123456789abcdef" for character in value)
    )


def exact_json_value(actual: object, expected: object) -> bool:
    """Compare JSON values without allowing bool/int equivalence."""
    return type(actual) is type(expected) and actual == expected


def hex32(value: int) -> str:
    return f"0x{value & 0xFFFFFFFF:08X}"


def signed32(value: int) -> int:
    return value if value < 0x80000000 else value - 0x100000000


def trial_seed(prefix: int, case_index: int, trial_index: int) -> int:
    return prefix | (case_index << 8) | trial_index


def execution_ordinal(case_index: int, trial_index: int) -> int:
    phase = trial_index % len(CASE_SCHEMA)
    order_index = (case_index - phase) % len(CASE_SCHEMA)
    return trial_index * len(CASE_SCHEMA) + order_index


def expected_control(
        name: str, operation: str, numerator: int, denominator: int,
        seed_hi: int, seed_lo: int) -> Optional[Tuple[str, str]]:
    if name == "hilo_seed_roundtrip":
        return hex32(seed_hi), hex32(seed_lo)
    if name not in CONTROL_NAMES:
        return None
    if operation == "unsigned":
        quotient = numerator // denominator
        remainder = numerator % denominator
    else:
        lhs = signed32(numerator)
        rhs = signed32(denominator)
        quotient = abs(lhs) // abs(rhs)
        if (lhs < 0) != (rhs < 0):
            quotient = -quotient
        remainder = lhs - quotient * rhs
    return hex32(remainder), hex32(quotient)


def validate_run(run: Dict[str, object]) -> None:
    if run.get("schema") != "psprecomp.hardware-div-edge-result.v1":
        raise AggregateError("run schema mismatch")
    if run.get("probe_id") != "HW-CPU-001":
        raise AggregateError("run probe ID mismatch")
    payload = run.get("payload")
    if (not isinstance(payload, dict) or
            payload.get("version") != "1" or
            not is_sha256(payload.get("source_bundle_sha256")) or
            not is_sha256(payload.get("sequence_words_sha256"))):
        raise AggregateError("run payload identity is malformed")
    profile = run.get("profile")
    expected_scope = (
        "exact user-mode DIV/DIVU leaves with preseeded HI/LO on "
        "the reviewed PSP trace profile"
    )
    if (not isinstance(profile, dict) or
            not is_sha256(profile.get("trace_profile_sha256")) or
            profile.get("scope") != expected_scope):
        raise AggregateError("run profile identity is malformed")
    capture = run.get("capture")
    if not isinstance(capture, dict):
        raise AggregateError("run capture is malformed")
    required_capture = {
        "source_schema": "psprecomp.hardware-div-edge-binary.v1",
        "review_status": "captured_unreviewed",
        "undefined_mask": "0x00000000",
        "completed_trial_count": EXPECTED_COMPLETED_TRIALS,
        "fatal_stage": 0,
        "structural_anomaly_count": 0,
        "control_gate_passed": True,
        "capture_gate_passed": True,
    }
    if any(not exact_json_value(capture.get(key), value)
           for key, value in required_capture.items()):
        raise AggregateError("run capture gate is not satisfied")
    interpretation = run.get("interpretation_policy")
    required_interpretation = {
        "outputs_are_raw_observations": True,
        "disputed_results_are_not_capture_anomalies": True,
        "semantic_acceptance_requires_external_review": True,
    }
    if (not isinstance(interpretation, dict) or
            set(interpretation) != set(required_interpretation) or
            any(not exact_json_value(interpretation.get(key), value)
                for key, value in required_interpretation.items())):
        raise AggregateError("run interpretation policy is malformed")
    cases = run.get("cases")
    if not isinstance(cases, list) or len(cases) != len(CASE_SCHEMA):
        raise AggregateError("run case-count mismatch")
    for case_index, schema in enumerate(CASE_SCHEMA):
        name, operation, numerator, denominator = schema
        case = cases[case_index]
        trials = case.get("trials")
        if (
                case.get("case") != name or
                case.get("operation") != operation or
                not exact_json_value(
                    case.get("repeat_count"), REPEAT_COUNT) or
                not exact_json_value(case.get("anomaly_count"), 0) or
                not isinstance(trials, list) or
                len(trials) != REPEAT_COUNT):
            raise AggregateError(f"run case-shape mismatch: {name}")
        outputs = []
        for trial_index, trial in enumerate(trials):
            seed_hi = trial_seed(0xA1000000, case_index, trial_index)
            seed_lo = trial_seed(0xB2000000, case_index, trial_index)
            required_trial = {
                "index": trial_index,
                "case_id": case_index,
                "execution_ordinal":
                    execution_ordinal(case_index, trial_index),
                "operation_id": OPERATION_IDS[operation],
                "numerator": hex32(numerator),
                "denominator": hex32(denominator),
                "seed_hi": hex32(seed_hi),
                "seed_lo": hex32(seed_lo),
                "anomalies": [],
            }
            if any(not exact_json_value(trial.get(key), value)
                   for key, value in required_trial.items()):
                raise AggregateError(
                    f"run trial-shape mismatch: {name}/{trial_index}"
                )
            output = (trial.get("output_hi"), trial.get("output_lo"))
            if not all(
                    isinstance(value, str) and HEX32.fullmatch(value)
                    for value in output):
                raise AggregateError(
                    f"malformed output: {name}/{trial_index}"
                )
            expected = expected_control(
                name, operation, numerator, denominator, seed_hi, seed_lo
            )
            if expected is not None and output != expected:
                raise AggregateError(
                    f"control output mismatch: {name}/{trial_index}"
                )
            outputs.append(output)
        distinct = set(outputs)
        stable = (
            {"hi": outputs[0][0], "lo": outputs[0][1]}
            if len(distinct) == 1 else None
        )
        if (
                not exact_json_value(
                    case.get("distinct_output_count"), len(distinct)) or
                not exact_json_value(case.get("stable_output"), stable)):
            raise AggregateError(f"run case summary mismatch: {name}")


def aggregate(paths: List[pathlib.Path]) -> Dict[str, object]:
    if len(paths) != RUN_COUNT:
        raise AggregateError(f"exactly {RUN_COUNT} runs are required")
    resolved_paths = [path.resolve() for path in paths]
    if len(set(resolved_paths)) != RUN_COUNT:
        raise AggregateError("normalized run paths must be distinct")
    runs = [json.loads(path.read_text(encoding="utf-8")) for path in paths]
    for run in runs:
        validate_run(run)

    normalized_hashes = [sha256_file(path) for path in paths]
    if len(set(normalized_hashes)) != RUN_COUNT:
        raise AggregateError("normalized run records must be distinct")
    raw_hashes = [run["capture"]["raw_sha256"] for run in runs]
    if not all(is_sha256(value) for value in raw_hashes):
        raise AggregateError("raw-capture SHA-256 is malformed")
    if len(set(raw_hashes)) != RUN_COUNT:
        raise AggregateError("raw capture records must be distinct")
    invocations = [run["capture"].get("invocation") for run in runs]
    if not all(isinstance(item, dict) for item in invocations):
        raise AggregateError("run lacks invocation evidence")
    run_ids = [item.get("run_id") for item in invocations]
    if (any(type(value) is not int for value in run_ids) or
            set(run_ids) != {1, 2, 3}):
        raise AggregateError("run IDs must be exactly 1, 2, and 3")
    module_uids = [item.get("module_uid") for item in invocations]
    if (any(
            not isinstance(value, str) or HEX32.fullmatch(value) is None
            or not (1 <= int(value, 16) <= 0x7FFFFFFF)
            for value in module_uids) or any(
            run["capture"].get("module_uid") != invocation.get("module_uid")
            for run, invocation in zip(runs, invocations))):
        raise AggregateError("raw and invocation module UIDs differ")
    if len(set(module_uids)) != RUN_COUNT:
        raise AggregateError("module UIDs must be distinct")
    for field in ("launch_log_sha256", "cleanup_log_sha256"):
        hashes = [item.get(field) for item in invocations]
        if not all(is_sha256(value) for value in hashes):
            raise AggregateError(f"{field} is malformed")
        if len(set(hashes)) != RUN_COUNT:
            raise AggregateError(f"{field} values must be distinct")

    first = runs[0]
    identity = {
        "source_bundle_sha256": first["payload"]["source_bundle_sha256"],
        "sequence_words_sha256": first["payload"]["sequence_words_sha256"],
        "trace_profile_sha256": first["profile"]["trace_profile_sha256"],
    }
    if not all(is_sha256(value) for value in identity.values()):
        raise AggregateError("run identity hash is malformed")
    for run in runs[1:]:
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

    cases: List[Dict[str, object]] = []
    for case_index, (name, _, _, _) in enumerate(CASE_SCHEMA):
        observed_by_seed: List[Dict[str, object]] = []
        stable_outputs = []
        case_agrees = True
        for trial_index in range(REPEAT_COUNT):
            trials = [
                run["cases"][case_index]["trials"][trial_index]
                for run in runs
            ]
            per_run = [
                {
                    "run_id": run_id,
                    "hi": trial["output_hi"],
                    "lo": trial["output_lo"],
                }
                for run_id, trial in zip(run_ids, trials)
            ]
            outputs = {(item["hi"], item["lo"]) for item in per_run}
            agrees = len(outputs) == 1
            case_agrees &= agrees
            observed = next(iter(outputs)) if agrees else None
            if observed is not None:
                stable_outputs.append(observed)
            observed_by_seed.append({
                "seed_hi": trials[0]["seed_hi"],
                "seed_lo": trials[0]["seed_lo"],
                "per_run": per_run,
                "cross_run_agreement": agrees,
                "observed_output": (
                    {"hi": observed[0], "lo": observed[1]}
                    if observed is not None else None
                ),
            })
        distinct_stable = set(stable_outputs)
        cases.append({
            "case": name,
            "cross_run_agreement_by_seed": case_agrees,
            "distinct_output_count_by_seed": (
                len(distinct_stable) if case_agrees else None
            ),
            "seed_independent_output": (
                {"hi": stable_outputs[0][0], "lo": stable_outputs[0][1]}
                if case_agrees and len(distinct_stable) == 1 else None
            ),
            "observed_by_seed": observed_by_seed,
        })

    agreement_gate = all(
        case["cross_run_agreement_by_seed"] for case in cases
    )
    return {
        "schema": "psprecomp.hardware-div-edge-aggregate.v1",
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
                for path, normalized_hash, run
                in zip(paths, normalized_hashes, runs)
            ],
        },
        "cases": cases,
        "control_gate_passed": True,
        "cross_run_agreement_gate_passed": agreement_gate,
        "semantic_observation_eligible": agreement_gate,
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
        print(f"DIV-edge aggregation failed: {error}", file=sys.stderr)
        return 2
    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(encoded)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(encoded)
        except OSError as error:
            print(f"DIV-edge aggregation failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
