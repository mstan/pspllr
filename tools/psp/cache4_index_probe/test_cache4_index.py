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
NORMALIZE = load("normalize", HERE / "normalize_cache4_index.py")
INSPECT = load("inspect", HERE / "inspect_cache4_index.py")


def digest(ch):
    return (ch * 64).encode("ascii")


def manifest():
    return {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "source_bundle_sha256": "a" * 64,
        "sequence_words_sha256": "b" * 64,
        "trace_profile_sha256": "c" * 64,
    }


def row_values(selector_mode, operand_kind, fill_order, touch_kind,
               target_offset, repeat, ordinal):
    a_cached = 0x88200000 + target_offset
    b_cached = a_cached + 0x2000
    c_cached = a_cached + 128
    a_uncached = 0xA0000000 | (a_cached & 0x1FFFFFFF)
    b_uncached = 0xA0000000 | (b_cached & 0x1FFFFFFF)
    c_uncached = 0xA0000000 | (c_cached & 0x1FFFFFFF)
    low = a_cached & 0x1FC0
    high = low + 0x2000
    executed = high if operand_kind == 1 else low
    warm_first = 16
    warm_second = 16
    warm_c = 16
    stale_c = 16
    stale_a = 16
    stale_b = 16
    touch = 16 if touch_kind else 0
    after_c = 16
    # Synthetic observations are arbitrary valid outcomes. They deliberately do
    # not encode a CACHE4 semantic expectation.
    after_a = 32 if (selector_mode == 1 and fill_order == 0) else 16
    after_b = 32 if (selector_mode == 1 and fill_order == 1) else 16
    selector_flags = 1 if selector_mode == 0 else 2
    return (
        selector_mode, operand_kind, fill_order, touch_kind, target_offset,
        repeat, ordinal, a_cached, a_uncached, b_cached, b_uncached,
        c_cached, c_uncached, a_cached + 64, b_cached + 64, c_cached + 64,
        low, high, executed, 0x24420001, 0x24420002, 16, 32, warm_c,
        warm_first, warm_second, stale_c, stale_a, stale_b, touch, after_c,
        after_a, after_b, 1, 0, 1, 0, 0, 0x6F | (0x10 if touch_kind else 0),
        0x1F0 | 0x8 | selector_flags, 0)


def make_record(mutator=None):
    parts = [NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC, 1, BUILD.PAYLOAD_VERSION_NUMBER, digest("a"),
        digest("b"), digest("c"), 0x04064A71, len(BUILD.SELECTOR_MODES),
        len(BUILD.OPERANDS), len(BUILD.FILL_ORDERS), len(BUILD.TOUCHES),
        len(BUILD.TARGET_OFFSETS), BUILD.REPEATS, BUILD.ROW_COUNT,
        BUILD.ROW_COUNT, 0, 0x881FE100, 0x88206100, 0x88200000,
        0xA8200000, 0x88100100, 0x88100400)]
    rows = []
    ordinal = 0
    for repeat in range(BUILD.REPEATS):
        for target_offset in BUILD.TARGET_OFFSETS:
            for selector_mode in BUILD.SELECTOR_MODES:
                for operand_kind in BUILD.OPERANDS:
                    for fill_order in BUILD.FILL_ORDERS:
                        for touch_kind in BUILD.TOUCHES:
                            row = list(row_values(selector_mode, operand_kind,
                                                  fill_order, touch_kind,
                                                  target_offset, repeat, ordinal))
                            if mutator is not None:
                                mutator(ordinal, row)
                            rows.append(row)
                            ordinal += 1
    parts.extend(NORMALIZE.ROW.pack(*row) for row in rows)
    parts.append(NORMALIZE.TAIL.pack(BUILD.RECORD_SIZE_BYTES, NORMALIZE.END_MAGIC))
    return b"".join(parts)


def patch_header_word(data, index, value):
    result = bytearray(data)
    first_word_offset = 8 + 4 + 4 + 64 + 64 + 64 + 4
    struct.pack_into("<I", result, first_word_offset + index * 4, value)
    return bytes(result)


def expect_normalize_failure(label, data, text):
    try:
        NORMALIZE.parse_record(data, manifest())
    except NORMALIZE.NormalizeError as error:
        if text not in str(error):
            raise AssertionError(f"{label}: expected {text!r}, got {error!r}")
        return
    raise AssertionError(f"{label}: normalization unexpectedly succeeded")


def test_valid_record():
    parsed = NORMALIZE.parse_record(make_record(), manifest())
    assert parsed["probe_id"] == BUILD.PROBE_ID
    assert parsed["dimensions"]["row_count"] == BUILD.ROW_COUNT
    assert len(parsed["rows"]) == BUILD.ROW_COUNT
    assert parsed["rows"][0]["stale_a_result"] == 16
    assert parsed["rows"][0]["after_c_result"] == 16
    assert parsed["summary"]


def test_normalizer_rejections():
    expect_normalize_failure("coordinate", make_record(lambda i, r: r.__setitem__(0, 99) if i == 0 else None), "coordinate selector_mode")
    expect_normalize_failure("stale", make_record(lambda i, r: r.__setitem__(27, 32) if i == 0 else None), "stale precondition")
    expect_normalize_failure("c-control", make_record(lambda i, r: r.__setitem__(30, 32) if i == 0 else None), "off-index C")
    expect_normalize_failure("alias", make_record(lambda i, r: r.__setitem__(8, 0x88201400) if i == 0 else None), "uncached aliases")
    expect_normalize_failure("guard", make_record(lambda i, r: r.__setitem__(39, 0x0C) if i == 0 else None), "runtime guard")
    expect_normalize_failure("selector-flags", make_record(lambda i, r: r.__setitem__(39, 0x1FA) if i == 0 else None), "selector execution flags")
    expect_normalize_failure("range", make_record(lambda i, r: r.__setitem__(31, 33) if i == 0 else None), "post-cache result")

    def shifted_targets(i, r):
        if i == 0:
            for field in (7, 9, 11, 13, 14, 15):
                r[field] += 0x4000
            for field in (8, 10, 12):
                r[field] += 0x4000
    expect_normalize_failure("shifted-targets", make_record(shifted_targets), "chosen aligned window")

    leaf_collision = patch_header_word(make_record(), 13, 0x88201400)
    leaf_collision = patch_header_word(leaf_collision, 14, 0x88201480)
    expect_normalize_failure("leaf-collision", leaf_collision, "critical leaf aliases target index")
    bad = manifest()
    bad["row_count"] = 1
    try:
        NORMALIZE.parse_record(make_record(), bad)
    except NORMALIZE.NormalizeError as error:
        assert "manifest row_count mismatch" in str(error)
    else:
        raise AssertionError("manifest mutation unexpectedly succeeded")


def test_static_contract_helpers():
    if not BUILD.SEQUENCE_WORDS["critical_leaf_required"]:
        raise AssertionError("critical sequence tuple is empty")
    assert 0xBD840000 in INSPECT.REQUIRED_SEQUENCE_WORDS
    assert 0xBD810000 not in INSPECT.ALLOWED_CACHE_WORDS
    assert 0xBD830000 not in INSPECT.ALLOWED_CACHE_WORDS
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE
    assert BUILD.ROW_COUNT == 64


def main():
    test_valid_record()
    test_normalizer_rejections()
    test_static_contract_helpers()
    print("cache4-index host fixtures passed")


if __name__ == "__main__":
    main()
