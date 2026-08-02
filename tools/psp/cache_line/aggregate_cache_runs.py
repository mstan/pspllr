#!/usr/bin/env python3
"""Combine exactly three normalized cache-line captures without voting."""

import argparse
import hashlib
import json
import pathlib
import sys
from typing import Dict, List


RUN_COUNT = 3
CASE_COUNT = 36
REPEAT_COUNT = 8
SCHEMA = "psprecomp.hardware-cache-line-result.v1"
PROBE_ID = "HW-CACHE-001"
IDENTITY_FIELDS = (
    "source_bundle_sha256", "sequence_words_sha256", "trace_profile_sha256",
)


class AggregateError(ValueError):
    """Normalized cache-line runs do not have the required common shape."""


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

    first = runs[0]
    if first.get("schema") != SCHEMA:
        raise AggregateError("run schema mismatch")
    if first.get("probe_id") != PROBE_ID:
        raise AggregateError("run probe ID mismatch")

    identity = {field: first.get(field) for field in IDENTITY_FIELDS}
    if not all(is_sha256(value) for value in identity.values()):
        raise AggregateError("run identity hashes are malformed")

    raw_hashes = []
    module_uids = []
    for run in runs:
        if run.get("schema") != SCHEMA:
            raise AggregateError("run schema drift")
        if run.get("probe_id") != PROBE_ID:
            raise AggregateError("run probe ID drift")
        run_identity = {field: run.get(field) for field in IDENTITY_FIELDS}
        if run_identity != identity:
            raise AggregateError("run identity drift")
        raw_hash = run.get("raw_sha256")
        module_uid = run.get("module_uid")
        if not is_sha256(raw_hash):
            raise AggregateError("raw-capture SHA-256 is malformed")
        raw_hashes.append(raw_hash)
        module_uids.append(module_uid)
        run_cases = run.get("cases")
        if not isinstance(run_cases, list) or len(run_cases) != CASE_COUNT:
            raise AggregateError("run case-count mismatch")
    if len(set(raw_hashes)) != RUN_COUNT:
        raise AggregateError("raw capture records must be distinct")
    if len(set(module_uids)) != RUN_COUNT:
        raise AggregateError("module UIDs must be distinct")

    cases: List[Dict[str, object]] = []
    any_disagreement = False
    for case_index in range(CASE_COUNT):
        reference = runs[0]["cases"][case_index]
        op_name = reference.get("op_name")
        state = reference.get("state")
        boundary = reference.get("boundary")
        observed_pairs = set()
        anomaly_count = 0
        for run in runs:
            case = run["cases"][case_index]
            if (case.get("case_index") != case_index or
                    case.get("op_name") != op_name or
                    case.get("state") != state or
                    case.get("boundary") != boundary or
                    case.get("repeat_count") != REPEAT_COUNT or
                    len(case.get("trials", ())) != REPEAT_COUNT):
                raise AggregateError(
                    f"run case-shape mismatch: case {case_index}"
                )
            anomaly_count += case.get("anomaly_count", 0)
            for trial in case["trials"]:
                observed_pairs.add((
                    trial.get("cached_read_after"),
                    trial.get("uncached_read_after"),
                ))
        stable = anomaly_count == 0 and len(observed_pairs) == 1
        if not stable:
            any_disagreement = True
        cases.append({
            "case_index": case_index,
            "op_name": op_name,
            "state": state,
            "boundary": boundary,
            "observations": RUN_COUNT * REPEAT_COUNT,
            "anomaly_count": anomaly_count,
            "stable_across_runs_without_voting": stable,
            "observed_pair": (
                {
                    "cached_read_after": next(iter(observed_pairs))[0],
                    "uncached_read_after": next(iter(observed_pairs))[1],
                }
                if stable else None
            ),
            "distinct_pairs_observed": len(observed_pairs),
        })

    return {
        "schema": "psprecomp.hardware-cache-line-aggregate.v1",
        "probe_id": PROBE_ID,
        "identity": identity,
        "capture": {
            "review_status": "captured_unreviewed",
            "run_count": RUN_COUNT,
            "normalized_runs": [
                {
                    "path": path.as_posix(),
                    "sha256": normalized_hash,
                    "raw_sha256": run["raw_sha256"],
                    "module_uid": run["module_uid"],
                }
                for path, run, normalized_hash
                in zip(paths, runs, normalized_hashes)
            ],
        },
        "cases": cases,
        "all_cases_stable_without_voting": not any_disagreement,
        "note": (
            "This aggregate never asserts a correct or expected cached/"
            "uncached value for any cell; HW-CACHE-001 asks what that value "
            "is. Stability here means all three runs' eight repeats agreed "
            "byte for byte, nothing more."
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
        print(f"cache-line aggregation failed: {error}", file=sys.stderr)
        return 2

    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(encoded)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(encoded)
        except OSError as error:
            print(f"cache-line aggregation failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
