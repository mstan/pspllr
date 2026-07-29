#!/usr/bin/env python3
"""Review and aggregate independent HW-IRQ-002 normalized captures."""

import argparse
import json
import pathlib
import re


SCHEMA = "psprecomp.hardware-irq-control-result.v1"
AGGREGATE_SCHEMA = "psprecomp.hardware-irq-control-review.v1"
PROBE_ID = "HW-IRQ-002"
SPACINGS = (0, 1, 2, 4, 8, 12, 16, 20)
REPEAT_COUNT = 16
HEX32 = re.compile(r"^0x[0-9A-F]{8}$")
SHA256 = re.compile(r"^[0-9a-f]{64}$")
OBSERVATION_FIELDS = (
    "entry_state",
    "after_disable",
    "after_restore",
    "settled_state",
)
IDENTITY_FIELDS = (
    "source_bundle_sha256",
    "sequence_words_sha256",
    "trace_profile_sha256",
)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def load_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def validate_identity(result, manifest):
    require(result.get("schema") == SCHEMA, "normalized schema mismatch")
    require(result.get("probe_id") == PROBE_ID, "normalized probe mismatch")
    require(
        result.get("review_status") == "captured_unreviewed",
        "normalized record is not captured_unreviewed",
    )
    for field in IDENTITY_FIELDS:
        require(
            result.get(field) == manifest.get(field),
            f"normalized {field} differs from manifest",
        )
    require(
        SHA256.fullmatch(result.get("raw_sha256", "")) is not None,
        "invalid raw SHA-256",
    )
    require(
        HEX32.fullmatch(result.get("module_uid", "")) is not None,
        "invalid module UID",
    )


def summarize_capture(result):
    cases = result.get("cases")
    require(isinstance(cases, list), "cases are missing")
    require(
        tuple(case.get("spacing") for case in cases) == SPACINGS,
        "spacing matrix mismatch",
    )
    ordinals = set()
    summaries = []
    for spacing, case in zip(SPACINGS, cases):
        observations = case.get("observations")
        require(
            isinstance(observations, list) and
            len(observations) == REPEAT_COUNT,
            f"spacing {spacing} repeat count mismatch",
        )
        tuples = set()
        for observation in observations:
            ordinal = observation.get("execution_ordinal")
            require(
                isinstance(ordinal, int) and 0 <= ordinal < 128,
                "invalid execution ordinal",
            )
            require(ordinal not in ordinals, "duplicate execution ordinal")
            ordinals.add(ordinal)
            values = tuple(observation.get(field) for field in OBSERVATION_FIELDS)
            require(
                all(HEX32.fullmatch(value or "") for value in values),
                "invalid observation value",
            )
            tuples.add(values)
        require(
            len(tuples) == 1,
            f"spacing {spacing} is not stable within the capture",
        )
        summaries.append(next(iter(tuples)))
    require(ordinals == set(range(128)), "execution ordinals are incomplete")
    return tuple(summaries)


def aggregate(paths, manifest, inspection, review_date):
    require(len(paths) >= 3, "at least three independent captures are required")
    require(
        manifest.get("schema") ==
        "psprecomp.irq-control-payload-manifest.v1" and
        manifest.get("probe_id") == PROBE_ID and
        manifest.get("payload_version") == "1",
        "payload manifest identity mismatch",
    )
    require(
        inspection.get("schema") ==
        "psprecomp.irq-control-payload-inspection.v1" and
        inspection.get("probe_id") == PROBE_ID and
        inspection.get("review_status") == "static_inspection_passed",
        "static inspection identity or status mismatch",
    )
    artifacts = inspection.get("artifacts", {})
    for field in (*IDENTITY_FIELDS, "prx_sha256"):
        require(
            artifacts.get(field) == manifest.get(field),
            f"static inspection {field} differs from manifest",
        )

    captures = []
    seen_uids = set()
    seen_raw_hashes = set()
    reference = None
    for path in paths:
        result = load_json(path)
        validate_identity(result, manifest)
        uid = result["module_uid"]
        raw_hash = result["raw_sha256"]
        require(uid not in seen_uids, "module UID was reused across captures")
        require(
            raw_hash not in seen_raw_hashes,
            "raw capture was reused across independent runs",
        )
        seen_uids.add(uid)
        seen_raw_hashes.add(raw_hash)
        summary = summarize_capture(result)
        if reference is None:
            reference = summary
        else:
            require(
                summary == reference,
                "observations differ across independent captures",
            )
        captures.append({
            "module_uid": uid,
            "raw_sha256": raw_hash,
            "observation_count": 128,
        })

    captures.sort(key=lambda capture: int(capture["module_uid"], 16))
    observations = []
    for spacing, values in zip(SPACINGS, reference):
        observations.append({
            "spacing_nops": spacing,
            "entry_state": values[0],
            "after_mtic_zero": values[1],
            "after_restore": values[2],
            "settled_state": values[3],
            "observations_per_run": REPEAT_COUNT,
            "run_count": len(captures),
        })

    zero_spacing = observations[0]
    return {
        "schema": AGGREGATE_SCHEMA,
        "probe_id": PROBE_ID,
        "review_status": "reviewed_resolved",
        "review_date": review_date,
        "scope": {
            "core": "main",
            "privilege": "kernel",
            "selector": "rd=0",
            "mtic_inputs": ["0x00000000", "0x00000001"],
            "spacings_nops": list(SPACINGS),
            "excluded": [
                "CPU reset value",
                "user-mode privilege behavior",
                "Media Engine behavior",
                "MTIC inputs outside 0/1",
                "pending-interrupt acknowledgement or delivery ordering",
            ],
        },
        "build": {
            "prx_sha256": manifest["prx_sha256"],
            **{field: manifest[field] for field in IDENTITY_FIELDS},
            "inspector_sha256":
                inspection["artifacts"]["inspector_sha256"],
            "static_inspection_status":
                inspection["review_status"],
        },
        "captures": captures,
        "observations": observations,
        "derived_facts": {
            "cross_run_stable": True,
            "immediate_instruction_visibility":
                zero_spacing["after_mtic_zero"] !=
                zero_spacing["entry_state"],
            "restore_matches_entry": all(
                item["after_restore"] == item["entry_state"] and
                item["settled_state"] == item["entry_state"]
                for item in observations
            ),
        },
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("captures", nargs="+", type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--inspection", required=True, type=pathlib.Path)
    parser.add_argument("--review-date", required=True)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = aggregate(
            args.captures,
            load_json(args.manifest),
            load_json(args.inspection),
            args.review_date,
        )
    except (KeyError, TypeError, ValueError, json.JSONDecodeError) as exc:
        raise SystemExit(str(exc)) from exc
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8", newline="\n") as output:
        output.write(json.dumps(result, indent=2, sort_keys=True) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
