#!/usr/bin/env python3
import importlib.util
import json
import pathlib
import struct
import tempfile

HERE = pathlib.Path(__file__).resolve().parent


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


BUILD = load("build", HERE / "generate_build_id.py")
NORMALIZE = load("normalize", HERE / "normalize_cache_index_order.py")
INSPECT = load("inspect", HERE / "inspect_cache_index_order.py")


def digest(ch):
    return (ch * 64).encode("ascii")


def make_manifest(path):
    path.write_text(json.dumps({
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "source_bundle_sha256": "a" * 64,
        "sequence_words_sha256": "b" * 64,
        "trace_profile_sha256": "c" * 64,
    }), encoding="utf-8")


def control():
    return (1, 0, 1, 0x88000100, 0, 0, 0)


def make_value(base, major, offset_index, repeat):
    return NORMALIZE.make_value(base, major, offset_index, repeat)


def make_row(order, touch, operand_kind, offset_index, byte_offset, repeat, ordinal):
    a_cached = 0x88004000 + byte_offset
    b_cached = a_cached + 0x2000
    x_cached = a_cached + 64
    a_uncached = 0xA0000000 | (a_cached & 0x1FFFFFFF)
    b_uncached = 0xA0000000 | (b_cached & 0x1FFFFFFF)
    x_uncached = 0xA0000000 | (x_cached & 0x1FFFFFFF)
    index_operand = a_cached & 0x1FC0
    if operand_kind == 1:
        index_operand = a_cached
    elif operand_kind == 2:
        index_operand = b_cached
    seed_a = make_value(0x10000000, order, offset_index, repeat)
    seed_b = make_value(0x11000000, order, offset_index, repeat)
    seed_x = make_value(0x12000000, order, offset_index, repeat)
    major = order * len(BUILD.TOUCHES) + touch
    dirty_a = make_value(0x20000000, major, offset_index, repeat)
    dirty_b = make_value(0x21000000, major, offset_index, repeat)
    dirty_x = make_value(0x22000000, major, offset_index, repeat)
    mask = (1 if order in (0, 2, 3) else 0) | (2 if order in (1, 2, 3) else 0) | 4
    if touch == 0:
        touch_observation = 0
    elif touch == 1:
        touch_observation = dirty_a if mask & 1 else seed_a
    else:
        touch_observation = dirty_b if mask & 2 else seed_b
    before_a = seed_a
    before_b = seed_b
    before_x = seed_x
    after_first_a = dirty_a if mask & 1 else seed_a
    after_first_b = seed_b
    after_first_x = seed_x
    after_second_a = seed_a
    after_second_b = seed_b
    after_second_x = seed_x
    return NORMALIZE.ROW.pack(
        order, touch, operand_kind, byte_offset, repeat, ordinal,
        a_cached, a_uncached, b_cached, b_uncached, x_cached, x_uncached,
        index_operand, index_operand, seed_a, seed_b, seed_x, dirty_a,
        dirty_b, dirty_x, mask, touch_observation, before_a, before_b,
        before_x, after_first_a, after_first_b, after_first_x,
        after_second_a, after_second_b, after_second_x, *control())


def make_record():
    parts = [NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC, 1, int(BUILD.PAYLOAD_VERSION), digest("a"),
        digest("b"), digest("c"), 0x1234, len(BUILD.ORDERS),
        len(BUILD.TOUCHES), len(BUILD.OPERANDS), len(BUILD.OFFSETS),
        BUILD.REPEATS, BUILD.ROW_COUNT, 0)]
    ordinal = 0
    for repeat in range(BUILD.REPEATS):
        for order in range(len(BUILD.ORDERS)):
            for touch in range(len(BUILD.TOUCHES)):
                for operand_kind in range(len(BUILD.OPERANDS)):
                    for offset_index, byte_offset in enumerate(BUILD.OFFSETS):
                        parts.append(make_row(order, touch, operand_kind,
                                              offset_index, byte_offset,
                                              repeat, ordinal))
                        ordinal += 1
    assert ordinal == BUILD.ROW_COUNT
    parts.append(NORMALIZE.TAIL.pack(NORMALIZE.EXPECTED_SIZE, NORMALIZE.END_MAGIC))
    data = b"".join(parts)
    assert len(data) == NORMALIZE.EXPECTED_SIZE == BUILD.RECORD_SIZE_BYTES
    return data


def expect_failure(label, func):
    try:
        func()
    except ValueError:
        return
    raise AssertionError(f"{label} unexpectedly succeeded")


def test_normalizer_accepts_structural_fixture(tmp):
    raw = tmp / "raw.bin"
    manifest = tmp / "manifest.json"
    raw.write_bytes(make_record())
    make_manifest(manifest)
    result = NORMALIZE.normalize(raw, manifest)
    assert result["probe_id"] == BUILD.PROBE_ID
    assert result["raw_sha256"]
    assert result["dimensions"]["rows"] == 216
    assert not result["anomalies"]
    assert len(result["rows"]) == 216
    first = result["rows"][0]
    assert first["order"] == "A-only"
    assert first["extra_touch"] == "none"
    assert first["operand"] == "bare-low-index"
    assert first["stale_backing_precondition"] is True
    assert first["classification"]["A_dirty_initial"] is True
    assert first["classification"]["B_dirty_initial"] is False
    assert first["classification"]["X_dirty_initial"] is True
    assert first["addresses"]["stack_probe_address"] == "0x88000100"
    assert first["stack_same_index_ab"] is False
    assert first["stack_same_index_x"] is False
    absent_touch = result["rows"][9]
    assert absent_touch["order"] == "A-only"
    assert absent_touch["extra_touch"] == "A"
    assert absent_touch["touch_observation"] == absent_touch["dirty"]["A"]
    b_only_touch_a = next(row for row in result["rows"] if row["order"] == "B-only" and row["extra_touch"] == "A")
    assert b_only_touch_a["touch_observation"] == b_only_touch_a["seeds"]["A"]


def mutate_u32(data, offset, value):
    struct.pack_into("<I", data, offset, value)


def row_offset(index=0):
    return NORMALIZE.HEADER.size + index * NORMALIZE.ROW.size


def test_normalizer_flags_stack_index_collision(tmp):
    raw = tmp / "raw.bin"
    manifest = tmp / "manifest.json"
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 34 * 4, 0x88004000)
    raw.write_bytes(data)
    make_manifest(manifest)
    result = NORMALIZE.normalize(raw, manifest)
    first = result["rows"][0]
    assert first["stack_same_index_ab"] is True
    assert first["stack_same_index_x"] is False
    assert any("stack probe address shares A/B cache index" in item for item in result["anomalies"])


def test_normalizer_rejects_mutations(tmp):
    manifest = tmp / "manifest.json"
    make_manifest(manifest)
    cases = []
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 8 * 4, 0x88005000)
    cases.append(("B not A+0x2000", data))
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 10 * 4, 0x88004000)
    cases.append(("X same index", data))
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 12 * 4, 0x12345678)
    cases.append(("operand drift", data))
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 20 * 4, 0)
    cases.append(("mask drift", data))
    for label, case in cases:
        raw = tmp / f"{label}.bin"
        raw.write_bytes(case)
        expect_failure(label, lambda raw=raw: NORMALIZE.normalize(raw, manifest))




def test_inspector_sequence_contract_rejects_semantic_mutations():
    base = list(BUILD.SEQUENCE_WORDS["psprecomp_cache_index_order_trial"])
    mutations = {
        "empty sequence": [],
        "stack address addiu removed": [*base[:6], 0xAD000088, *base[7:]],
        "stack store wrong base": [*base[:7], 0xAC420088, *base[8:]],
        "cache selector changed": [*base[:63], 0xBCA00000, *base[64:]],
        "cache base changed": [*base[:71], 0xBD740000, *base[72:]],
        "uncached observation load base changed": [*base[:65], 0x8D820000, *base[66:]],
        "target dirty store base changed": [*base[:30], 0xAD660000, *base[31:]],
        "order branch target changed": [*base[:22], 0x1120000A, *base[23:]],
    }
    for label, words in mutations.items():
        try:
            INSPECT.validate_decoded_sequence_contract("psprecomp_cache_index_order_trial", words)
        except INSPECT.InspectionError:
            continue
        raise AssertionError(f"{label} unexpectedly passed sequence contract")


def test_record_size_contract():
    assert BUILD.ROW_COUNT == 216
    assert NORMALIZE.HEADER.size == 240
    assert NORMALIZE.ROW.size == 152
    assert NORMALIZE.EXPECTED_SIZE == 33080
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE


def test_inspector_sequence_contract_is_pinned():
    words = BUILD.SEQUENCE_WORDS["psprecomp_cache_index_order_trial"]
    assert words
    INSPECT.validate_decoded_sequence_contract("psprecomp_cache_index_order_trial", words)
    assert sum(1 for word in words if word == 0xBCB40000) == 2


def main():
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_accepts_structural_fixture(pathlib.Path(tmp_name))
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_flags_stack_index_collision(pathlib.Path(tmp_name))
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_rejects_mutations(pathlib.Path(tmp_name))
    test_record_size_contract()
    test_inspector_sequence_contract_is_pinned()
    test_inspector_sequence_contract_rejects_semantic_mutations()
    print("cache index order tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
