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
NORMALIZE = load("normalize", HERE / "normalize_cache_create_dirty.py")
INSPECT = load("inspect", HERE / "inspect_cache_create_dirty.py")

def digest(ch):
    return (ch * 64).encode("ascii")

def make_manifest(path):
    path.write_bytes((json.dumps({
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "source_bundle_sha256": "a" * 64,
        "sequence_words_sha256": "b" * 64,
        "trace_profile_sha256": "c" * 64,
    }) + "\n").encode("utf-8"))

def make_value(base, major, offset_index, repeat, word_index):
    return NORMALIZE.make_value(base, major, offset_index, repeat, word_index)

def expected_line(base, major, offset_index, repeat):
    return tuple(make_value(base | (word_index << 16), major, offset_index, repeat, word_index)
                 for word_index in range(16))

def row_pack(case_kind, touch, offset_index, byte_offset, repeat, ordinal,
             stack=0x88000100):
    anchor = 0x88230000 + byte_offset
    target = anchor + 64
    a = target + 0x2000
    b = target + 0x4000
    x = anchor + 128
    major = case_kind * len(BUILD.TOUCHES) + touch
    setup = 2 if case_kind == 2 else (1 if case_kind == 3 else 0)
    valid = (1 if case_kind in (0, 1) else
             (2 if case_kind == 3 and touch == 1 else
              4 if case_kind == 3 else
              6 if case_kind in (4, 5) else 0))
    dirty = 8 | (1 if case_kind == 1 else 0) | (valid if case_kind in (3, 5) else 0)
    seed_t = expected_line(0x10000000, case_kind, offset_index, repeat)
    dirty_t = expected_line(0x20000000, major, offset_index, repeat)
    eviction_probe_t = expected_line(0x28000000, major, offset_index, repeat)
    seed_a = expected_line(0x30000000, case_kind, offset_index, repeat)
    dirty_a = expected_line(0x40000000, major, offset_index, repeat)
    seed_b = expected_line(0x50000000, case_kind, offset_index, repeat)
    dirty_b = expected_line(0x60000000, major, offset_index, repeat)
    before_t = seed_t
    if case_kind == 2:
        before_a = dirty_a
        before_b = dirty_b
    elif case_kind == 3 and touch == 0:
        before_a = dirty_a
        before_b = seed_b
    elif case_kind == 3:
        before_a = seed_a
        before_b = dirty_b
    else:
        before_a = seed_a
        before_b = seed_b
    after18_t = seed_t
    after18_a = before_a
    after18_b = before_b
    cached18_t = seed_t
    after14_1_t = seed_t
    after14_1_a = before_a
    after14_1_b = before_b
    after14_2_t = seed_t
    after14_2_a = before_a
    after14_2_b = before_b
    sdk_t = seed_t
    sdk_a = before_a
    sdk_b = before_b
    seed_x = make_value(0x70000000, case_kind, offset_index, repeat, 0)
    dirty_x = make_value(0x71000000, major, offset_index, repeat, 0)
    touch_observation = 0
    if touch == 1:
        if case_kind == 0:
            touch_observation = seed_t[0]
        elif case_kind == 1:
            touch_observation = dirty_t[0]
        elif case_kind in (2, 3, 5):
            touch_observation = dirty_a[0]
        else:
            touch_observation = seed_a[0]
    values = [case_kind, touch, byte_offset, repeat, ordinal,
              anchor, 0xA0000000 | (anchor & 0x1FFFFFFF),
              target, 0xA0000000 | (target & 0x1FFFFFFF),
              a, 0xA0000000 | (a & 0x1FFFFFFF),
              b, 0xA0000000 | (b & 0x1FFFFFFF),
              x, 0xA0000000 | (x & 0x1FFFFFFF),
              anchor + 5, target + 4, target, setup, valid, dirty,
              touch_observation, cached18_t[0],
              1, 0, 1, stack, 0, 0, 0]
    for array in (seed_t, dirty_t, seed_a, dirty_a, seed_b, dirty_b,
                  before_t, before_a, before_b, after18_t, after18_a,
                  after18_b, cached18_t, eviction_probe_t, after14_1_t, after14_1_a,
                  after14_1_b, after14_2_t, after14_2_a, after14_2_b,
                  sdk_t, sdk_a, sdk_b):
        values.extend(array)
    values.extend([seed_x, dirty_x, seed_x, seed_x, seed_x, seed_x, dirty_x])
    assert len(values) == 405
    return NORMALIZE.ROW.pack(*values)

def make_record(stack=0x88000100):
    parts = [NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC, 1, int(BUILD.PAYLOAD_VERSION), digest("a"),
        digest("b"), digest("c"), 0x1234, len(BUILD.CASES),
        len(BUILD.TOUCHES), len(BUILD.OFFSETS), BUILD.REPEATS,
        BUILD.ROW_COUNT, BUILD.ROW_COUNT, 0)]
    ordinal = 0
    for repeat in range(BUILD.REPEATS):
        for case_kind in range(len(BUILD.CASES)):
            for touch in range(len(BUILD.TOUCHES)):
                for offset_index, byte_offset in enumerate(BUILD.OFFSETS):
                    parts.append(row_pack(case_kind, touch, offset_index,
                                          byte_offset, repeat, ordinal, stack))
                    ordinal += 1
    parts.append(NORMALIZE.TAIL.pack(NORMALIZE.EXPECTED_SIZE, NORMALIZE.END_MAGIC))
    data = b"".join(parts)
    assert len(data) == NORMALIZE.EXPECTED_SIZE == BUILD.RECORD_SIZE_BYTES
    return data

def expect_failure(label, func):
    try:
        func()
    except (ValueError, INSPECT.InspectionError):
        return
    raise AssertionError(f"{label} unexpectedly succeeded")

def row_offset(index=0):
    return NORMALIZE.HEADER.size + index * NORMALIZE.ROW.size

def mutate_u32(data, offset, value):
    struct.pack_into("<I", data, offset, value)

def test_normalizer_accepts_structural_fixture(tmp):
    raw = tmp / "raw.bin"
    manifest = tmp / "manifest.json"
    raw.write_bytes(make_record())
    make_manifest(manifest)
    result = NORMALIZE.normalize(raw, manifest)
    assert result["probe_id"] == BUILD.PROBE_ID
    assert len(result["rows"]) == 48
    assert not result["anomalies"]
    first = result["rows"][0]
    assert first["addresses"]["target_cached"] == "0x88230040"
    assert first["addresses"]["cache18_base"] == "0x88230005"
    assert first["addresses"]["cache18_effective_address"] == "0x88230044"
    assert first["stack_same_index_tab"] is False
    assert first["before_backing_precondition"] is True

def test_normalizer_flags_stack_collision(tmp):
    raw = tmp / "raw.bin"
    manifest = tmp / "manifest.json"
    raw.write_bytes(make_record(stack=0x88230040))
    make_manifest(manifest)
    result = NORMALIZE.normalize(raw, manifest)
    assert result["rows"][0]["stack_same_index_tab"] is True
    assert any("stack probe address shares T/A/B" in item for item in result["anomalies"])

def test_normalizer_rejects_mutations(tmp):
    manifest = tmp / "manifest.json"
    make_manifest(manifest)
    cases = []
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 15 * 4, 0x88230040)
    cases.append(("CACHE18 base not anchor+5", data))
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 16 * 4, 0x88230040)
    cases.append(("CACHE18 effective not target+4", data))
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 9 * 4, 0x88232080)
    cases.append(("A not target+0x2000", data))
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 13 * 4, 0x88230040)
    cases.append(("X shares target index", data))
    for label, case in cases:
        raw = tmp / f"{label}.bin"
        raw.write_bytes(case)
        expect_failure(label, lambda raw=raw: NORMALIZE.normalize(raw, manifest))

def test_normalizer_flags_observation_mutations(tmp):
    manifest = tmp / "manifest.json"
    make_manifest(manifest)
    cases = []
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + 22 * 4, 0xDEADBEEF)
    cases.append(("cached target first-word", data, "cached target first-word observation mismatch"))
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + (NORMALIZE.X_BASE + 3) * 4, 0xDEADBEEF)
    cases.append(("X after18", data, "off-index X changed before CACHE14 cleanup"))
    data = bytearray(make_record())
    mutate_u32(data, row_offset() + (NORMALIZE.X_BASE + 6) * 4, 0xDEADBEEF)
    cases.append(("X SDK cleanup", data, "SDK cleanup did not write back dirty off-index X"))
    for label, case, expected in cases:
        raw = tmp / f"{label}.bin"
        raw.write_bytes(case)
        result = NORMALIZE.normalize(raw, manifest)
        if not any(expected in item for item in result["anomalies"]):
            raise AssertionError(f"{label} did not flag expected anomaly")

def test_record_size_contract():
    assert BUILD.ROW_COUNT == 48
    assert NORMALIZE.HEADER.size == 240
    assert NORMALIZE.ROW.size == 1620
    assert NORMALIZE.EXPECTED_SIZE == 78008
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE

def test_inspector_sequence_contract_is_pinned():
    words = BUILD.SEQUENCE_WORDS["psprecomp_cache_create_dirty_trial"]
    assert words
    INSPECT.validate_decoded_sequence_contract("psprecomp_cache_create_dirty_trial", words)
    assert sum(1 for word in words if word == 0xBD78003F) == 1
    assert sum(1 for word in words if word == 0xBCB40000) == 4

def test_inspector_sequence_contract_rejects_mutations():
    base = list(BUILD.SEQUENCE_WORDS["psprecomp_cache_create_dirty_trial"])
    if not base:
        raise AssertionError("sequence contract must be populated")
    cache18_index = base.index(0xBD78003F)
    cache14_index = base.index(0xBCB40000)
    second_cleanup_reload_index = 317
    x_dirty_store_index = 55
    mutations = {
        "empty sequence": [],
        "wrong stack probe address": [*base[:6], 0x27A20004, *base[7:]],
        "wrong CACHE18 offset": [*base[:cache18_index], 0xBD780000, *base[cache18_index+1:]],
        "wrong CACHE14 base": [*base[:cache14_index], 0xBD740000, *base[cache14_index+1:]],
        "missing X dirty store": [*base[:x_dirty_store_index], 0, *base[x_dirty_store_index+1:]],
        "missing second cleanup reload": [*base[:second_cleanup_reload_index], 0, *base[second_cleanup_reload_index+1:]],
        "missing return": [*base[:-2], 0, 0],
    }
    for label, words in mutations.items():
        expect_failure(label, lambda words=tuple(words): INSPECT.validate_decoded_sequence_contract(
            "psprecomp_cache_create_dirty_trial", words))

def main():
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_accepts_structural_fixture(pathlib.Path(tmp_name))
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_flags_stack_collision(pathlib.Path(tmp_name))
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_rejects_mutations(pathlib.Path(tmp_name))
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_flags_observation_mutations(pathlib.Path(tmp_name))
    test_record_size_contract()
    test_inspector_sequence_contract_is_pinned()
    test_inspector_sequence_contract_rejects_mutations()
    print("cache create dirty tests passed")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())