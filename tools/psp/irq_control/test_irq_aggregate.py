#!/usr/bin/env python3
"""Host-only rejection tests for the post-capture IRQ aggregate review."""

import json
import pathlib
import tempfile

import aggregate_irq_runs as aggregator


DIGESTS = {
    "source_bundle_sha256": "1" * 64,
    "sequence_words_sha256": "2" * 64,
    "trace_profile_sha256": "3" * 64,
}
SPACINGS = (0, 1, 2, 4, 8, 12, 16, 20)


def normalized_run(index):
    result = {
        "schema": aggregator.SCHEMA,
        "probe_id": "HW-IRQ-002",
        "review_status": "captured_unreviewed",
        "module_uid": f"0x{0x1234 + index:08X}",
        "raw_sha256": f"{index + 5:x}" * 64,
        **DIGESTS,
        "cases": [],
    }
    for case_index, spacing in enumerate(SPACINGS):
        result["cases"].append({
            "spacing": spacing,
            "observations": [{
                "execution_ordinal":
                    repeat * len(SPACINGS) +
                    ((case_index - repeat) % len(SPACINGS)),
                "entry_state": "0x00000001",
                "after_disable": "0x00000000",
                "after_restore": "0x00000001",
                "settled_state": "0x00000001",
            } for repeat in range(16)],
        })
    return result


def main():
    manifest = {
        "schema": "psprecomp.irq-control-payload-manifest.v1",
        "probe_id": "HW-IRQ-002",
        "payload_version": "1",
        "prx_sha256": "4" * 64,
        **DIGESTS,
    }
    inspection = {
        "schema": "psprecomp.irq-control-payload-inspection.v1",
        "probe_id": "HW-IRQ-002",
        "review_status": "static_inspection_passed",
        "artifacts": {
            **DIGESTS,
            "prx_sha256": manifest["prx_sha256"],
            "inspector_sha256": "a" * 64,
        },
    }
    with tempfile.TemporaryDirectory() as temporary:
        directory = pathlib.Path(temporary)
        paths = []
        for index in range(3):
            path = directory / f"normalized-{index}.json"
            path.write_text(
                json.dumps(normalized_run(index)), encoding="utf-8"
            )
            paths.append(path)

        reviewed = aggregator.aggregate(
            paths, manifest, inspection, "2026-07-29"
        )
        if (reviewed["review_status"] != "reviewed_resolved" or
                not reviewed["derived_facts"]["cross_run_stable"] or
                reviewed["observations"][0]["after_mtic_zero"] !=
                "0x00000000"):
            raise AssertionError("aggregate review lost the stable result")

        reused = json.loads(paths[2].read_text(encoding="utf-8"))
        reused["raw_sha256"] = normalized_run(1)["raw_sha256"]
        paths[2].write_text(json.dumps(reused), encoding="utf-8")
        try:
            aggregator.aggregate(paths, manifest, inspection, "2026-07-29")
        except ValueError as exc:
            if "reused" not in str(exc):
                raise
        else:
            raise AssertionError("aggregate accepted a reused raw capture")

        paths[2].write_text(
            json.dumps(normalized_run(2)), encoding="utf-8"
        )
        unstable = json.loads(paths[2].read_text(encoding="utf-8"))
        unstable["cases"][0]["observations"][0]["after_disable"] = \
            "0x00000001"
        paths[2].write_text(json.dumps(unstable), encoding="utf-8")
        try:
            aggregator.aggregate(paths, manifest, inspection, "2026-07-29")
        except ValueError as exc:
            if "stable" not in str(exc):
                raise
        else:
            raise AssertionError("aggregate accepted an unstable run")
    print("IRQ-control aggregate rejection tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
