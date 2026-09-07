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
NORMALIZE = load("normalize", HERE / "normalize_cp0_count_probe.py")
INSPECT = load("inspect", HERE / "inspect_cp0_count_probe.py")


def digest(ch):
    return (ch * 64).encode("ascii")


def manifest():
    return {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "spacing_rows": BUILD.SPACING_ROW_COUNT,
        "sandwich_rows": BUILD.SANDWICH_ROW_COUNT,
        "interval_rows": BUILD.INTERVAL_ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "source_bundle_sha256": "a" * 64,
        "sequence_words_sha256": "b" * 64,
        "trace_profile_sha256": "c" * 64,
    }


def build_record(mutator=None):
    header_words = [
        222, 111, 222, 111,
        BUILD.SPACING_ROW_COUNT, BUILD.SANDWICH_ROW_COUNT, BUILD.INTERVAL_ROW_COUNT,
        BUILD.SPACING_ROW_COUNT, BUILD.SANDWICH_ROW_COUNT, BUILD.INTERVAL_ROW_COUNT,
        0,
        0x88001000, 0x88001010, 0x88001030, 0x88001050, 0x88001090, 0x88001100,
        *BUILD.SPACINGS,
        *BUILD.BUSY_ITERATIONS,
        *BUILD.DELAY_MICROSECONDS,
        *([0] * 16),
    ]
    parts = [NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC, 1, BUILD.PAYLOAD_VERSION_NUMBER,
        digest("a"), digest("b"), digest("c"), 0x04064A90,
        *header_words)]
    ordinal = 0
    for repeat in range(BUILD.SPACING_REPEATS):
        for spacing in BUILD.SPACINGS:
            c0 = 0x1000 + ordinal * 0x20
            c1 = c0 + 3 + spacing
            c2 = c1 + 3 + spacing
            row = [spacing, repeat, ordinal, c0, c1, c2, (c1 - c0) & 0xFFFFFFFF, (c2 - c1) & 0xFFFFFFFF]
            if mutator:
                mutator("spacing", ordinal, row)
            parts.append(NORMALIZE.SPACING_ROW.pack(*row))
            ordinal += 1
    ordinal = 0
    for repeat in range(BUILD.SANDWICH_REPEATS):
        for kind in BUILD.SANDWICH_KINDS:
            before = 0x4000 + ordinal * 0x40
            after = before + 20
            sys_before = 100000 + ordinal * 10
            sys_after = sys_before + 2
            value = before + 4 if kind != 2 else sys_before + 1
            row = [kind, repeat, ordinal, before, value & 0xFFFFFFFF, value >> 32, after,
                   sys_before & 0xFFFFFFFF, sys_before >> 32, sys_after & 0xFFFFFFFF, sys_after >> 32,
                   222, 111, 0]
            if mutator:
                mutator("sandwich", ordinal, row)
            parts.append(NORMALIZE.SANDWICH_ROW.pack(*row))
            ordinal += 1
    ordinal = 0
    for repeat in range(BUILD.INTERVAL_REPEATS):
        for kind in BUILD.INTERVAL_KINDS:
            parameter = 1000 if kind in (0, 2) else 10000
            before = 0x9000 + ordinal * 0x100
            after = before + parameter
            sys_before = 200000 + ordinal * 100
            sys_after = sys_before + parameter
            row = [kind, repeat, ordinal, parameter, 222, 111, before,
                   sys_before & 0xFFFFFFFF, sys_before >> 32,
                   after, sys_after & 0xFFFFFFFF, sys_after >> 32,
                   222, 111, 0, 0]
            if mutator:
                mutator("interval", ordinal, row)
            parts.append(NORMALIZE.INTERVAL_ROW.pack(*row))
            ordinal += 1
    parts.append(NORMALIZE.TAIL.pack(BUILD.RECORD_SIZE_BYTES, NORMALIZE.END_MAGIC))
    return b"".join(parts)


def expect_failure(label, data, text):
    try:
        NORMALIZE.parse_record(data, manifest())
    except NORMALIZE.NormalizeError as error:
        if text not in str(error):
            raise AssertionError(f"{label}: expected {text!r}, got {error!r}")
        return
    raise AssertionError(f"{label}: normalization unexpectedly succeeded")


def patch_header_word(data, word_index, value):
    result = bytearray(data)
    first_header_word = 8 + 4 + 4 + 64 + 64 + 64 + 4
    struct.pack_into("<I", result, first_header_word + word_index * 4, value)
    return bytes(result)


def test_valid_record():
    parsed = NORMALIZE.parse_record(build_record(), manifest())
    assert parsed["probe_id"] == BUILD.PROBE_ID
    assert parsed["raw_size"] == BUILD.RECORD_SIZE_BYTES
    assert len(parsed["spacing_rows"]) == BUILD.SPACING_ROW_COUNT
    assert len(parsed["sandwich_rows"]) == BUILD.SANDWICH_ROW_COUNT
    assert len(parsed["interval_rows"]) == BUILD.INTERVAL_ROW_COUNT
    assert parsed["spacing_rows"][0]["delta01"] > 0
    assert parsed["sandwich_rows"][1]["kind_name"] == "kernel_count64"
    assert parsed["interval_rows"][2]["kind_name"] == "delay_thread_1000"
    assert parsed["anomalies"] == []


def test_normalizer_rejections():
    expect_failure("bad-size", build_record()[:-4], "record size mismatch")
    expect_failure("bad-magic", b"BADMAGIC" + build_record()[8:], "header identity")
    expect_failure("bad-reserved", patch_header_word(build_record(), 40, 1), "reserved header")
    expect_failure("bad-completed", patch_header_word(build_record(), 7, BUILD.SPACING_ROW_COUNT - 1), "completed row")
    expect_failure("bad-spacing-coordinate", build_record(lambda kind, i, r: r.__setitem__(0, 99) if kind == "spacing" and i == 0 else None), "spacing coordinate")
    expect_failure("bad-spacing-delta", build_record(lambda kind, i, r: r.__setitem__(6, 99) if kind == "spacing" and i == 0 else None), "spacing delta")
    expect_failure("bad-sandwich-coordinate", build_record(lambda kind, i, r: r.__setitem__(0, 9) if kind == "sandwich" and i == 0 else None), "sandwich coordinate")
    expect_failure("bad-sandwich-status", build_record(lambda kind, i, r: r.__setitem__(13, 1) if kind == "sandwich" and i == 0 else None), "sandwich status")
    expect_failure("bad-interval-parameter", build_record(lambda kind, i, r: r.__setitem__(3, 42) if kind == "interval" and i == 0 else None), "interval coordinate")
    expect_failure("bad-interval-status", build_record(lambda kind, i, r: r.__setitem__(14, 1) if kind == "interval" and i == 0 else None), "interval status")
    bad_manifest = manifest()
    bad_manifest["interval_rows"] = 1
    try:
        NORMALIZE.parse_record(build_record(), bad_manifest)
    except NORMALIZE.NormalizeError as error:
        assert "manifest interval_rows mismatch" in str(error)
    else:
        raise AssertionError("manifest mutation unexpectedly succeeded")


def test_static_contract_helpers():
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE
    assert NORMALIZE.HEADER.size == BUILD.HEADER_SIZE_BYTES
    assert NORMALIZE.SPACING_ROW.size == BUILD.SPACING_ROW_SIZE_BYTES
    assert NORMALIZE.SANDWICH_ROW.size == BUILD.SANDWICH_ROW_SIZE_BYTES
    assert NORMALIZE.INTERVAL_ROW.size == BUILD.INTERVAL_ROW_SIZE_BYTES
    assert BUILD.SPACING_ROW_COUNT == 32
    assert BUILD.SANDWICH_ROW_COUNT == 12
    assert BUILD.INTERVAL_ROW_COUNT == 16
    assert BUILD.SEQUENCE_WORDS["read_count32"]
    assert INSPECT.EXPECTED_MFC0_COUNT == 15
    assert 0x40804800 not in INSPECT.COUNT_MFC0_WORDS


def main():
    test_valid_record()
    test_normalizer_rejections()
    test_static_contract_helpers()
    print("cp0-count host fixtures passed")


if __name__ == "__main__":
    main()
