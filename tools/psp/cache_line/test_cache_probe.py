#!/usr/bin/env python3
"""Host-only rejection tests for the cache-line normalizer and aggregator."""

import copy
import hashlib
import json
import pathlib
import struct
import sys
import tempfile

import aggregate_cache_runs as aggregator
import normalize_cache_probe as normalizer


HERE = pathlib.Path(__file__).resolve().parent
DIGESTS = {
    "source_bundle_sha256": "1" * 64,
    "sequence_words_sha256": "2" * 64,
    "trace_profile_sha256": "3" * 64,
}


def build_record(module_uid=0x1234, fatal_stage=0, cell_value_fn=None):
    header = normalizer.HEADER.pack(
        normalizer.MAGIC, 1, 1,
        DIGESTS["source_bundle_sha256"].encode("ascii"),
        DIGESTS["sequence_words_sha256"].encode("ascii"),
        DIGESTS["trace_profile_sha256"].encode("ascii"),
        module_uid, normalizer.CASE_COUNT, normalizer.REPEAT_COUNT, 0,
        fatal_stage,
    )
    body = bytearray()
    for case_index in range(normalizer.CASE_COUNT):
        label = normalizer.case_label(case_index)
        for repeat_index in range(normalizer.REPEAT_COUNT):
            backing_seed = 0x11000000 | (case_index << 8) | repeat_index
            written_value = 0x22000000 | (case_index << 8) | repeat_index
            if cell_value_fn is not None:
                cached_after, uncached_after = cell_value_fn(
                    case_index, repeat_index
                )
            else:
                # A constant, case-dependent (not repeat-dependent) pair so
                # every repeat within a case agrees -- the fixture models a
                # perfectly stable capture, independent of the per-repeat
                # backing_seed/written_value trial seeds.
                cached_after = 0xAAAA0000 | case_index
                uncached_after = 0xBBBB0000 | case_index
            body += normalizer.TRIAL.pack(
                case_index, label["cache_sel"], label["op_sel"],
                label["state"], label["boundary_offset"], repeat_index,
                backing_seed, written_value, cached_after, uncached_after,
            )
    tail = normalizer.TAIL.pack(
        normalizer.HEADER.size + len(body) + normalizer.TAIL.size,
        normalizer.END_MAGIC,
    )
    return bytes(header) + bytes(body) + tail


def assert_raises(exception_type, callable_, message):
    try:
        callable_()
    except exception_type:
        return
    raise AssertionError(message)


def test_valid_record_round_trip():
    record = build_record()
    assert len(record) == normalizer.RECORD_SIZE, "synthetic record size drift"
    result = normalizer.normalize(
        record,
        expect_source_sha256=DIGESTS["source_bundle_sha256"],
        expect_sequence_sha256=DIGESTS["sequence_words_sha256"],
        expect_profile_sha256=DIGESTS["trace_profile_sha256"],
    )
    assert result["schema"] == "psprecomp.hardware-cache-line-result.v1"
    assert result["probe_id"] == "HW-CACHE-001"
    assert len(result["cases"]) == normalizer.CASE_COUNT
    for case in result["cases"]:
        assert case["anomaly_count"] == 0, case
        assert case["stable_within_run"] is True, case
    assert result["raw_sha256"] == hashlib.sha256(record).hexdigest()


def test_truncated_record_rejected():
    record = build_record()
    assert_raises(
        normalizer.CacheError,
        lambda: normalizer.normalize(record[:-1]),
        "truncated record was accepted",
    )


def test_bad_magic_rejected():
    record = bytearray(build_record())
    record[0:8] = b"WRONGMAG"
    assert_raises(
        normalizer.CacheError,
        lambda: normalizer.normalize(bytes(record)),
        "bad magic was accepted",
    )


def test_incomplete_capture_rejected():
    record = build_record(fatal_stage=3)
    assert_raises(
        normalizer.CacheError,
        lambda: normalizer.normalize(record),
        "nonzero fatal_stage was accepted as a completed capture",
    )


def test_identity_mismatch_rejected():
    record = build_record()
    assert_raises(
        normalizer.CacheError,
        lambda: normalizer.normalize(
            record, expect_source_sha256="f" * 64
        ),
        "wrong expected source hash was accepted",
    )


def test_bad_tail_rejected():
    record = bytearray(build_record())
    struct.pack_into("<I", record, len(record) - 4, 0)
    assert_raises(
        normalizer.CacheError,
        lambda: normalizer.normalize(bytes(record)),
        "corrupted end magic was accepted",
    )


def test_coordinate_anomaly_is_recorded_not_rejected():
    record = bytearray(build_record())
    # Flip the state field of the first trial without touching anything else;
    # this must surface as a recorded anomaly, not a hard rejection, matching
    # the reviewed LL/SC probe's fail-closed-on-shape /
    # anomaly-on-content-drift split.
    first_trial_offset = normalizer.HEADER.size
    struct.pack_into(
        "<I", record, first_trial_offset + 3 * 4, 1  # state field
    )
    result = normalizer.normalize(bytes(record))
    assert result["cases"][0]["anomaly_count"] > 0
    assert result["cases"][0]["trials"][0]["anomalies"] == ["state"]


def normalized_run(seed_offset, cell_value_fn=None):
    record = build_record(
        module_uid=0x1000 + seed_offset, cell_value_fn=cell_value_fn
    )
    return normalizer.normalize(record)


def test_aggregate_requires_exactly_three_distinct_runs():
    with tempfile.TemporaryDirectory() as temporary:
        directory = pathlib.Path(temporary)
        paths = []
        for index in range(3):
            path = directory / f"run-{index}.json"
            path.write_text(
                json.dumps(normalized_run(index)), encoding="utf-8"
            )
            paths.append(path)

        result = aggregator.aggregate(paths)
        assert result["all_cases_stable_without_voting"] is True
        for case in result["cases"]:
            assert case["stable_across_runs_without_voting"] is True

        assert_raises(
            aggregator.AggregateError,
            lambda: aggregator.aggregate(paths[:2]),
            "aggregate accepted fewer than three runs",
        )

        duplicate_content = json.loads(paths[0].read_text(encoding="utf-8"))
        paths[2].write_text(
            json.dumps(duplicate_content), encoding="utf-8"
        )
        assert_raises(
            aggregator.AggregateError,
            lambda: aggregator.aggregate(paths),
            "aggregate accepted a duplicated normalized record",
        )


def test_aggregate_reports_disagreement_without_voting():
    def diverging(case_index, repeat_index):
        cached_after = 0xAAAA0000 | case_index
        uncached_after = 0xBBBB0000 | case_index
        if case_index == 0:
            return cached_after, uncached_after ^ 0xFF
        return cached_after, uncached_after

    with tempfile.TemporaryDirectory() as temporary:
        directory = pathlib.Path(temporary)
        paths = []
        runs = [
            normalized_run(0),
            normalized_run(1),
            normalized_run(2, cell_value_fn=diverging),
        ]
        for index, run in enumerate(runs):
            path = directory / f"run-{index}.json"
            path.write_text(json.dumps(run), encoding="utf-8")
            paths.append(path)
        result = aggregator.aggregate(paths)
        assert result["all_cases_stable_without_voting"] is False
        assert result["cases"][0]["stable_across_runs_without_voting"] is False
        assert result["cases"][0]["observed_pair"] is None
        for case in result["cases"][1:]:
            assert case["stable_across_runs_without_voting"] is True


def main():
    tests = [
        value for name, value in sorted(globals().items())
        if name.startswith("test_") and callable(value)
    ]
    for test in tests:
        test()
        print(f"ok: {test.__name__}")
    print("cache-line host rejection tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
