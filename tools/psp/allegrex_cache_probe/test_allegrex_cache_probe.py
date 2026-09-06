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
NORMALIZE = load("normalize", HERE / "normalize_allegrex_cache_probe.py")
INSPECT = load("inspect", HERE / "inspect_allegrex_cache_probe.py")


def digest(ch):
    return (ch * 64).encode("ascii")


def control(span=None, taglo=0x10101010, taghi=0x20202020):
    return (0xABCD0001, 0, 0xABCD0001,
            taglo if span is not None else 0,
            taghi if span is not None else 0,
            0, span or 0)


def make_manifest(path):
    manifest = {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "source_bundle_sha256": "a" * 64,
        "sequence_words_sha256": "b" * 64,
        "trace_profile_sha256": "c" * 64,
    }
    path.write_text(json.dumps(manifest), encoding="utf-8")


def make_way_row(family, span_index, span, offset_index, byte_offset,
                 operation_count, refill_target, repeat, ordinal):
    a_cached = 0x88000000 + span_index * 0x40000 + byte_offset
    b_cached = a_cached + span
    c_cached = b_cached + span
    x_cached = a_cached + 64
    a_uncached = 0xA0000000 | (a_cached & 0x1FFFFFFF)
    b_uncached = 0xA0000000 | (b_cached & 0x1FFFFFFF)
    c_uncached = 0xA0000000 | (c_cached & 0x1FFFFFFF)
    x_uncached = 0xA0000000 | (x_cached & 0x1FFFFFFF)
    seed_a = NORMALIZE.make_data_value(0x70000000, span_index, offset_index, repeat)
    seed_b = NORMALIZE.make_data_value(0x71000000, span_index, offset_index, repeat)
    seed_c = NORMALIZE.make_data_value(0x72000000, span_index, offset_index, repeat)
    seed_x = NORMALIZE.make_data_value(0x73000000, span_index, offset_index, repeat)
    dirty_a = NORMALIZE.make_data_value(0x80000000, operation_count, offset_index, repeat)
    dirty_b = NORMALIZE.make_data_value(0x81000000, operation_count, offset_index, repeat)
    dirty_c = NORMALIZE.make_data_value(0x82000000, operation_count, offset_index, repeat)
    dirty_x = NORMALIZE.make_data_value(0x83000000, operation_count, offset_index, repeat)
    refill = NORMALIZE.make_data_value(0x84000000, refill_target, offset_index, repeat)
    selected_dirty = {0: dirty_a, 1: dirty_b, 2: dirty_c, 3: dirty_x}[refill_target]
    after_second = (dirty_a, dirty_b, dirty_c, seed_x) if operation_count == 2 else (0, 0, 0, 0)
    return NORMALIZE.DCACHE_WAY_TRIAL.pack(
        family, byte_offset, span, operation_count, refill_target, repeat,
        ordinal, a_cached, b_cached, c_cached, x_cached, a_uncached,
        b_uncached, c_uncached, x_uncached, a_cached, seed_a, seed_b,
        seed_c, seed_x, dirty_a, dirty_b, dirty_c, dirty_x, seed_a,
        seed_b, seed_c, seed_x, dirty_a, dirty_b, dirty_c, seed_x,
        *after_second, refill, selected_dirty, *control(None))


def append_way_rows(parts):
    ordinal = 0
    for repeat in range(2):
        phase = (repeat + 1) % len(BUILD.DATA_OFFSETS)
        for span_index, span in enumerate(BUILD.SPAN_BYTES):
            for order in range(len(BUILD.DATA_OFFSETS)):
                offset_index = phase + order
                if offset_index >= len(BUILD.DATA_OFFSETS):
                    offset_index -= len(BUILD.DATA_OFFSETS)
                byte_offset = BUILD.DATA_OFFSETS[offset_index]
                for operation_count in (1, 2):
                    for refill_target in NORMALIZE.PAIR_REFILLS:
                        parts.append(make_way_row(2, span_index, span,
                            offset_index, byte_offset, operation_count,
                            refill_target, repeat, ordinal))
                        ordinal += 1
    for span_index, span in enumerate(BUILD.SPAN_BYTES):
        for offset_index, byte_offset in enumerate(BUILD.DATA_OFFSETS):
            for operation_count in (1, 2):
                for refill_target in NORMALIZE.TRIPLE_REFILLS:
                    parts.append(make_way_row(3, span_index, span,
                        offset_index, byte_offset, operation_count,
                        refill_target, 0, ordinal))
                    ordinal += 1
    assert ordinal == NORMALIZE.EXPECTED_DCACHE_WAY_TRIALS


def make_record():
    parts = [NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC, 1, 1, digest("a"), digest("b"), digest("c"),
        0x1234, len(BUILD.SPAN_BYTES), len(BUILD.DATA_OFFSETS), 2,
        len(BUILD.HIT_SELECTORS), NORMALIZE.EXPECTED_ICACHE_TRIALS,
        NORMALIZE.EXPECTED_DCACHE_TRIALS,
        NORMALIZE.EXPECTED_DCACHE_WAY_TRIALS,
        NORMALIZE.EXPECTED_HIT_TRIALS, 0)]
    ordinal = 0
    for span_index, span in enumerate(BUILD.SPAN_BYTES):
        for offset_index, byte_offset in enumerate(BUILD.ICACHE_OFFSETS):
            for repeat in range(2):
                initial = NORMALIZE.make_icache_value(0x11000000, span_index,
                                                       offset_index, repeat)
                modified = NORMALIZE.make_icache_value(0x22000000, span_index,
                                                        offset_index, repeat)
                parts.append(NORMALIZE.ICACHE_TRIAL.pack(
                    byte_offset, span, repeat, ordinal, initial, modified,
                    initial, modified, initial, modified,
                    0x88000000 + byte_offset,
                    *control(span)))
                ordinal += 1
    ordinal = 0
    for span_index, span in enumerate(BUILD.SPAN_BYTES):
        for offset_index, byte_offset in enumerate(BUILD.DATA_OFFSETS):
            for repeat in range(2):
                backing = NORMALIZE.make_data_value(0x33000000, span_index,
                                                     offset_index, repeat)
                written = NORMALIZE.make_data_value(0x44000000, span_index,
                                                    offset_index, repeat)
                parts.append(NORMALIZE.DCACHE_TRIAL.pack(
                    byte_offset, span, repeat, ordinal, backing, written,
                    backing, written, written, *control(span)))
                ordinal += 1
    append_way_rows(parts)
    ordinal = 0
    for selector_index, selector in enumerate(BUILD.HIT_SELECTORS):
        for offset_index, byte_offset in enumerate(BUILD.DATA_OFFSETS):
            for repeat in range(2):
                backing = NORMALIZE.make_data_value(0x55000000, selector_index,
                                                     offset_index, repeat)
                written = NORMALIZE.make_data_value(0x66000000, selector_index,
                                                    offset_index, repeat)
                parts.append(NORMALIZE.HIT_TRIAL.pack(
                    selector, byte_offset, repeat, ordinal, backing, written,
                    backing, written, written, *control(None)))
                ordinal += 1
    parts.append(NORMALIZE.TAIL.pack(NORMALIZE.EXPECTED_SIZE,
                                     NORMALIZE.END_MAGIC))
    data = b"".join(parts)
    assert len(data) == NORMALIZE.EXPECTED_SIZE
    return data


def expect_failure(label, func):
    try:
        func()
    except ValueError:
        return
    raise AssertionError(f"{label} unexpectedly succeeded")


def test_normalizer_accepts_structural_fixture(tmp):
    raw = tmp / "cache.bin"
    manifest = tmp / "manifest.json"
    raw.write_bytes(make_record())
    make_manifest(manifest)
    result = NORMALIZE.normalize(raw, manifest)
    assert result["probe_id"] == "HW-CACHE-001"
    assert result["review_status"] == "captured_unreviewed"
    assert not result["anomalies"]
    assert len(result["icache_reboot_0103"]) == NORMALIZE.EXPECTED_ICACHE_TRIALS
    assert len(result["dcache_reboot_14_whole_loop"]) == NORMALIZE.EXPECTED_DCACHE_TRIALS
    assert len(result["dcache_reboot_14_way_observations"]) == NORMALIZE.EXPECTED_DCACHE_WAY_TRIALS
    assert len(result["hit_calibration"]) == NORMALIZE.EXPECTED_HIT_TRIALS
    first_i = result["icache_reboot_0103"][0]
    first_way = result["dcache_reboot_14_way_observations"][0]
    assert first_i["stale_precondition"] is True
    assert first_i["cache_effect_candidate"] is True
    assert first_way["paired_dirty_stale_precondition"] is True
    assert first_way["off_index_control_unchanged_after_cache"] is True
    assert first_way["selected_refill_observed_dirty"] is True
    assert first_way["selected_refill_observed_original_backing"] is False
    assert first_way["selected_refill_observed_new_backing"] is False


def set_first_way_selected_refill(data, value):
    way_base = (NORMALIZE.HEADER.size +
                NORMALIZE.EXPECTED_ICACHE_TRIALS * NORMALIZE.ICACHE_TRIAL.size +
                NORMALIZE.EXPECTED_DCACHE_TRIALS * NORMALIZE.DCACHE_TRIAL.size)
    selected_refill_offset = way_base + 37 * 4
    data[selected_refill_offset:selected_refill_offset + 4] = struct.pack("<I", value)


def normalize_mutated_first_way(tmp, selected_value):
    raw = tmp / "cache.bin"
    manifest = tmp / "manifest.json"
    data = bytearray(make_record())
    set_first_way_selected_refill(data, selected_value)
    raw.write_bytes(data)
    make_manifest(manifest)
    return NORMALIZE.normalize(raw, manifest)["dcache_reboot_14_way_observations"][0]


def test_normalizer_distinguishes_refill_outcomes(tmp):
    dirty = NORMALIZE.make_data_value(0x80000000, 1, 1, 0)
    original = NORMALIZE.make_data_value(0x70000000, 0, 1, 0)
    refill = NORMALIZE.make_data_value(0x84000000, 0, 1, 0)

    dirty_row = normalize_mutated_first_way(tmp, dirty)
    assert dirty_row["selected_refill_observed_dirty"] is True
    assert dirty_row["selected_refill_observed_original_backing"] is False
    assert dirty_row["selected_refill_observed_new_backing"] is False

    original_row = normalize_mutated_first_way(tmp, original)
    assert original_row["selected_refill_observed_dirty"] is False
    assert original_row["selected_refill_observed_original_backing"] is True
    assert original_row["selected_refill_observed_new_backing"] is False

    refill_row = normalize_mutated_first_way(tmp, refill)
    assert refill_row["selected_refill_observed_dirty"] is False
    assert refill_row["selected_refill_observed_original_backing"] is False
    assert refill_row["selected_refill_observed_new_backing"] is True


def test_normalizer_rejects_bad_magic(tmp):
    raw = tmp / "cache.bin"
    manifest = tmp / "manifest.json"
    data = bytearray(make_record())
    data[0:8] = b"BADMAGIC"
    raw.write_bytes(data)
    make_manifest(manifest)
    expect_failure("bad magic", lambda: NORMALIZE.normalize(raw, manifest))


def test_normalizer_rejects_seed_drift(tmp):
    raw = tmp / "cache.bin"
    manifest = tmp / "manifest.json"
    data = bytearray(make_record())
    first_expected_initial_offset = NORMALIZE.HEADER.size + 8 * 4
    data[first_expected_initial_offset:first_expected_initial_offset + 4] = struct.pack("<I", 0)
    raw.write_bytes(data)
    make_manifest(manifest)
    expect_failure("seed drift", lambda: NORMALIZE.normalize(raw, manifest))


def test_sequence_contract_is_allegrex_specific():
    cache_words = [word for words in BUILD.SEQUENCE_WORDS.values()
                   for word in words if word >> 26 == 0x2F]
    assert set(cache_words) == {
        0xBD610000, 0xBD630000, 0xBCF40000, 0xBCB40000,
        0xBC990000, 0xBC9A0000, 0xBC9B0000,
    }
    standard_mips_old_probe_words = {0xBCA00000, 0xBCB90000, 0xBCB50000}
    assert not (set(cache_words) & standard_mips_old_probe_words)


def test_inspector_rejects_old_literal_failures():
    icache = list(BUILD.SEQUENCE_WORDS["allegrex_reboot_icache_0103_trial"])
    wrong_base = icache.copy()
    wrong_base[2] = 0xAC22002C
    expect_failure("wrong store base", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_reboot_icache_0103_trial", tuple(wrong_base)))
    wrong_sltu = icache.copy()
    wrong_sltu[21] = 0x016A602B
    expect_failure("wrong sltu bound", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_reboot_icache_0103_trial", tuple(wrong_sltu)))
    missing_tag_zero = icache.copy()
    missing_tag_zero[10] = 0
    expect_failure("missing TagLo zero", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_reboot_icache_0103_trial", tuple(missing_tag_zero)))
    dway = list(BUILD.SEQUENCE_WORDS["allegrex_dcache_14_way_trial"])
    wrong_cache_base = dway.copy()
    wrong_cache_base[38] = 0xBCD40000
    expect_failure("wrong D14 cache base", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_dcache_14_way_trial", tuple(wrong_cache_base)))


def test_record_size_contract():
    assert NORMALIZE.EXPECTED_SIZE == 47872
    assert NORMALIZE.ICACHE_TRIAL.size == 72
    assert NORMALIZE.DCACHE_TRIAL.size == 64
    assert NORMALIZE.DCACHE_WAY_TRIAL.size == 180
    assert NORMALIZE.HIT_TRIAL.size == 64


def main():
    with tempfile.TemporaryDirectory() as tmp_name:
        tmp = pathlib.Path(tmp_name)
        test_normalizer_accepts_structural_fixture(tmp)
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_distinguishes_refill_outcomes(pathlib.Path(tmp_name))
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_rejects_bad_magic(pathlib.Path(tmp_name))
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_rejects_seed_drift(pathlib.Path(tmp_name))
    test_sequence_contract_is_allegrex_specific()
    test_inspector_rejects_old_literal_failures()
    test_record_size_contract()
    print("allegrex cache probe tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
