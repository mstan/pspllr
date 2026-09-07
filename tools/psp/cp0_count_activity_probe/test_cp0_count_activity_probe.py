#!/usr/bin/env python3
import importlib.util
import pathlib
import struct

HERE = pathlib.Path(__file__).resolve().parent


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


BUILD = load("build", HERE / "generate_build_id.py")
NORMALIZE = load("normalize", HERE / "normalize_cp0_count_activity_probe.py")
INSPECT = load("inspect", HERE / "inspect_cp0_count_activity_probe.py")

STATUS_NOT_RUN = -2147483647
WORKER_UID = 0x04064A7E
PARENT_UID = 0x04064A7D
PARENT_PRIORITY = 0x18
WORKER_PRIORITY = PARENT_PRIORITY + 1


def digest(ch):
    return (ch * 64).encode("ascii")


def manifest():
    return {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "mode_count": BUILD.MODE_COUNT,
        "repeats": BUILD.REPEATS,
        "delay_microseconds": BUILD.DELAY_MICROSECONDS,
        "worker_max_iterations": BUILD.WORKER_MAX_ITERATIONS,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "source_bundle_sha256": "a" * 64,
        "sequence_words_sha256": "b" * 64,
        "trace_profile_sha256": "c" * 64,
    }


def header_words(completed_rows=BUILD.ROW_COUNT, fatal_stage=0):
    return [
        222, 111, 222, 111,
        BUILD.MODE_COUNT, BUILD.REPEATS, BUILD.ROW_COUNT,
        BUILD.DELAY_MICROSECONDS, completed_rows, fatal_stage,
        0x88001000, 0x88001010, 0x88002000, 0x88003000, 0x88004000,
        *([0] * 12),
    ]


def lifecycle_words(completed_rows=BUILD.ROW_COUNT, fatal_stage=0, **overrides):
    signed = [
        PARENT_UID, PARENT_PRIORITY, WORKER_PRIORITY,
        WORKER_UID, WORKER_UID, WORKER_PRIORITY,
        0, 0, STATUS_NOT_RUN, STATUS_NOT_RUN, 0, 0,
    ]
    unsigned = [
        1, 1000, completed_rows, fatal_stage,
        1, 0, BUILD.WORKER_MAX_ITERATIONS, 0, 0, 0,
    ]
    keys = [
        "parent_thread_uid", "parent_priority", "requested_worker_priority",
        "worker_thread_uid", "worker_observed_uid", "worker_observed_priority",
        "worker_start_status", "wait_thread_end_status", "terminate_thread_status",
        "fallback_wait_thread_end_status", "worker_exit_status", "delete_thread_status",
        "final_stop_flag", "final_worker_iterations", "completed_rows", "fatal_stage",
        "worker_cleanup_complete", "worker_thread_owned", "worker_max_iterations",
        "worker_exit_reason", "reserved0", "reserved1",
    ]
    values = signed + unsigned
    mapping = dict(zip(keys, values))
    mapping.update(overrides)
    signed_values = [mapping[key] for key in keys[:12]]
    unsigned_values = [mapping[key] for key in keys[12:]]
    return signed_values + unsigned_values


def row_words(mode, repeat, ordinal, worker_before, worker_after, worker_uid):
    raw_before = 0x10000000 + ordinal * 0x1000
    raw_after = raw_before + 0x20 + ordinal
    sys_before = 1000000 + ordinal * 20000
    sys_after = sys_before + BUILD.DELAY_MICROSECONDS
    return [
        mode, repeat, ordinal, BUILD.DELAY_MICROSECONDS,
        raw_before, sys_before & 0xFFFFFFFF, sys_before >> 32,
        worker_before, 0, raw_after, sys_after & 0xFFFFFFFF, sys_after >> 32,
        worker_after, (worker_after - worker_before) & 0xFFFFFFFF,
        222, 111, 222, 111, worker_uid,
    ]


def build_record(completed_rows=BUILD.ROW_COUNT, fatal_stage=0, lifecycle_overrides=None, row_mutator=None):
    lifecycle_overrides = lifecycle_overrides or {}
    parts = [NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC, 1, BUILD.PAYLOAD_VERSION_NUMBER,
        digest("a"), digest("b"), digest("c"), 0x04064A90,
        *header_words(completed_rows, fatal_stage))]
    parts.append(NORMALIZE.LIFECYCLE.pack(*lifecycle_words(completed_rows, fatal_stage, **lifecycle_overrides)))
    worker_iterations = 0
    for ordinal in range(BUILD.ROW_COUNT):
        if ordinal >= completed_rows:
            values = [0] * 19
            if row_mutator:
                row_mutator(ordinal, values)
        else:
            if ordinal < BUILD.REPEATS:
                values = row_words(BUILD.MODE_BASELINE_NO_WORKER, ordinal, ordinal, worker_iterations, worker_iterations, 0)
            else:
                repeat = ordinal - BUILD.REPEATS
                before = worker_iterations
                worker_iterations += 100 + repeat
                values = row_words(BUILD.MODE_WORKER_ACTIVE, repeat, ordinal, before, worker_iterations, WORKER_UID)
            if row_mutator:
                row_mutator(ordinal, values)
        parts.append(NORMALIZE.ROW.pack(*values))
    parts.append(NORMALIZE.TAIL.pack(BUILD.RECORD_SIZE_BYTES, NORMALIZE.END_MAGIC))
    data = b"".join(parts)
    assert len(data) == BUILD.RECORD_SIZE_BYTES
    return data


def expect_failure(label, data, text):
    try:
        NORMALIZE.parse_record(data, manifest())
    except NORMALIZE.NormalizeError as error:
        if text not in str(error):
            raise AssertionError(f"{label}: expected {text!r}, got {error!r}")
        return
    raise AssertionError(f"{label}: normalization unexpectedly succeeded")


def parse_anomalies(data):
    return NORMALIZE.parse_record(data, manifest())["anomalies"]


def patch_header_word(data, word_index, value):
    result = bytearray(data)
    first_header_word = 8 + 4 + 4 + 64 + 64 + 64 + 4
    struct.pack_into("<I", result, first_header_word + word_index * 4, value)
    return bytes(result)


def test_valid_record():
    parsed = NORMALIZE.parse_record(build_record(), manifest())
    assert parsed["probe_id"] == BUILD.PROBE_ID
    assert parsed["raw_size"] == BUILD.RECORD_SIZE_BYTES
    assert parsed["completed_rows"] == BUILD.ROW_COUNT
    assert len(parsed["rows"]) == BUILD.ROW_COUNT
    assert parsed["rows"][0]["mode_name"] == "baseline_no_worker"
    assert parsed["rows"][BUILD.REPEATS]["mode_name"] == "worker_active"
    assert parsed["rows"][BUILD.REPEATS]["worker_iteration_delta"] > 0
    assert parsed["lifecycle"]["worker_cleanup_complete"] == 1
    assert parsed["anomalies"] == []


def test_normalizer_rejections():
    expect_failure("bad-size", build_record()[:-4], "record size mismatch")
    expect_failure("bad-magic", b"BADMAGIC" + build_record()[8:], "header identity")
    expect_failure("bad-reserved-header", patch_header_word(build_record(), 15, 1), "reserved header")
    expect_failure("bad-completed", patch_header_word(build_record(), 8, BUILD.ROW_COUNT + 1), "completed row")
    expect_failure("bad-row-coordinate", build_record(row_mutator=lambda ordinal, values: values.__setitem__(0, 99) if ordinal == 0 else None), "row coordinate")
    expect_failure("bad-worker-delta", build_record(row_mutator=lambda ordinal, values: values.__setitem__(13, 99) if ordinal == BUILD.REPEATS else None), "worker delta")
    expect_failure("bad-uncompleted", build_record(completed_rows=4, fatal_stage=2, row_mutator=lambda ordinal, values: values.__setitem__(0, 1) if ordinal == 5 else None), "uncompleted row")
    bad_manifest = manifest()
    bad_manifest["worker_max_iterations"] = BUILD.WORKER_MAX_ITERATIONS - 1
    try:
        NORMALIZE.parse_record(build_record(), bad_manifest)
    except NORMALIZE.NormalizeError as error:
        assert "manifest worker_max_iterations mismatch" in str(error)
    else:
        raise AssertionError("manifest mutation unexpectedly succeeded")


def assert_anomaly(label, data, text):
    anomalies = parse_anomalies(data)
    if not any(text in anomaly for anomaly in anomalies):
        raise AssertionError(f"{label}: expected anomaly containing {text!r}, got {anomalies!r}")


def test_lifecycle_anomalies():
    assert_anomaly("create-failure-partial", build_record(
        completed_rows=BUILD.REPEATS,
        fatal_stage=2,
        lifecycle_overrides={
            "worker_thread_uid": -1,
            "worker_observed_uid": 0,
            "worker_observed_priority": 0,
            "worker_start_status": STATUS_NOT_RUN,
            "wait_thread_end_status": STATUS_NOT_RUN,
            "delete_thread_status": STATUS_NOT_RUN,
            "final_stop_flag": 0,
            "final_worker_iterations": 0,
        }), "probe completed only")
    assert_anomaly("wait-failure", build_record(lifecycle_overrides={"wait_thread_end_status": -1}), "worker did not end through normal wait")
    assert_anomaly("terminate-failure", build_record(lifecycle_overrides={"wait_thread_end_status": -1, "terminate_thread_status": -1, "worker_cleanup_complete": 0, "worker_thread_owned": 1}, fatal_stage=8), "owned worker cleanup")
    assert_anomaly("delete-failure", build_record(lifecycle_overrides={"delete_thread_status": -1, "worker_cleanup_complete": 0, "worker_thread_owned": 1}, fatal_stage=8), "worker delete did not succeed")
    assert_anomaly("start-failure", build_record(completed_rows=BUILD.REPEATS, fatal_stage=3, lifecycle_overrides={"worker_start_status": -1, "worker_cleanup_complete": 1, "worker_thread_owned": 0}), "probe completed only")
    assert_anomaly("max-budget-exit", build_record(lifecycle_overrides={"worker_exit_reason": 1}), "max-iteration budget")
    assert_anomaly("negative-frequency", build_record(row_mutator=lambda ordinal, values: values.__setitem__(14, 0xFFFFFFFF) if ordinal == 0 else None), "cpu frequency is not a positive signed reading")


def test_static_contract_helpers():
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE == 1024
    assert NORMALIZE.HEADER.size == BUILD.HEADER_SIZE_BYTES == 320
    assert NORMALIZE.LIFECYCLE.size == BUILD.LIFECYCLE_SIZE_BYTES == 88
    assert NORMALIZE.ROW.size == BUILD.ROW_SIZE_BYTES == 76
    assert BUILD.WORKER_STATE_SIZE_BYTES == 24
    assert BUILD.ROW_COUNT == 8
    assert BUILD.SEQUENCE_WORDS["read_count32"] == (0x40024800, 0x03E00008, 0x00000000)
    assert BUILD.SEQUENCE_WORDS["worker_loop_required"]
    assert INSPECT.EXPECTED_MFC0_COUNT == 1


def main():
    test_valid_record()
    test_normalizer_rejections()
    test_lifecycle_anomalies()
    test_static_contract_helpers()
    print("cp0-count-activity host fixtures passed")


if __name__ == "__main__":
    main()
