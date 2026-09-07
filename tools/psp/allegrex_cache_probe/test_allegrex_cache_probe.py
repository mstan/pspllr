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


def line_values(base, state, offset_index, repeat):
    return tuple(NORMALIZE.make_data_value(
        base | (word_index << 16), state, offset_index, repeat)
        for word_index in range(16))


def make_cache18_row(state, observation_mode, operand_alias, offset_index,
                     byte_offset, repeat, ordinal):
    line_cached = 0x88030000 + byte_offset
    line_uncached = 0xA0000000 | (line_cached & 0x1FFFFFFF)
    previous_cached = line_cached - 4
    previous_uncached = 0xA0000000 | (previous_cached & 0x1FFFFFFF)
    next_cached = line_cached + 64
    next_uncached = 0xA0000000 | (next_cached & 0x1FFFFFFF)
    cache_operand_base = line_uncached if operand_alias == 1 else line_cached
    seed_line = line_values(0x90000000, state, offset_index, repeat)
    dirty_line = line_values(0xA0000000, state, offset_index, repeat)
    refill_line = line_values(0xB0000000, state, offset_index, repeat)
    seed_previous = NORMALIZE.make_data_value(0xC0000000, state, offset_index, repeat)
    seed_next = NORMALIZE.make_data_value(0xC1000000, state, offset_index, repeat)
    dirty_previous = NORMALIZE.make_data_value(0xD0000000, state, offset_index, repeat)
    dirty_next = NORMALIZE.make_data_value(0xD1000000, state, offset_index, repeat)
    refill_previous = NORMALIZE.make_data_value(0xE0000000, state, offset_index, repeat)
    refill_next = NORMALIZE.make_data_value(0xE1000000, state, offset_index, repeat)
    zero_line = (0,) * 16

    warm_line = seed_line if state == 0 else zero_line
    warm_previous = seed_previous if state == 0 else 0
    warm_next = seed_next if state == 0 else 0
    before_line = seed_line
    before_previous = seed_previous
    before_next = seed_next
    after_line = dirty_line if state == 1 else seed_line
    after_previous = seed_previous
    after_next = seed_next

    if observation_mode == 0:
        cached_after_cache_line = after_line
        cached_after_cache_previous = dirty_previous if state == 1 else seed_previous
        cached_after_cache_next = dirty_next if state == 1 else seed_next
        cached_after_refill_line = zero_line
        cached_after_refill_previous = 0
        cached_after_refill_next = 0
        sdk_cleanup_line = after_line
        sdk_cleanup_previous = seed_previous
        sdk_cleanup_next = seed_next
    else:
        cached_after_cache_line = zero_line
        cached_after_cache_previous = 0
        cached_after_cache_next = 0
        cached_after_refill_line = refill_line
        sdk_cleanup_line = refill_line
        if state == 1:
            cached_after_refill_previous = dirty_previous
            cached_after_refill_next = dirty_next
            sdk_cleanup_previous = dirty_previous
            sdk_cleanup_next = dirty_next
        elif state == 2:
            cached_after_refill_previous = refill_previous
            cached_after_refill_next = refill_next
            sdk_cleanup_previous = refill_previous
            sdk_cleanup_next = refill_next
        else:
            cached_after_refill_previous = seed_previous
            cached_after_refill_next = seed_next
            sdk_cleanup_previous = seed_previous
            sdk_cleanup_next = seed_next

    return NORMALIZE.CACHE18_LINE_TRIAL.pack(
        state, observation_mode, byte_offset, repeat, ordinal,
        line_cached, line_uncached, previous_cached, previous_uncached,
        next_cached, next_uncached, cache_operand_base,
        *seed_line, *dirty_line, *warm_line, *before_line, *after_line,
        *cached_after_cache_line, *refill_line, *cached_after_refill_line,
        seed_previous, seed_next, dirty_previous, dirty_next,
        warm_previous, warm_next, before_previous, before_next,
        after_previous, after_next, cached_after_cache_previous,
        cached_after_cache_next, refill_previous, refill_next,
        cached_after_refill_previous, cached_after_refill_next,
        *control(None), *sdk_cleanup_line, sdk_cleanup_previous,
        sdk_cleanup_next, (cache_operand_base + 63) & 0xFFFFFFFF,
        operand_alias)


def cache18_runtime_ordinals():
    result = {}
    ordinal = 0
    for repeat in range(2):
        phase = 1 if repeat == 0 else 2
        for order in range(len(BUILD.DATA_OFFSETS)):
            offset_index = phase + order
            if offset_index >= len(BUILD.DATA_OFFSETS):
                offset_index -= len(BUILD.DATA_OFFSETS)
            for operand_alias in NORMALIZE.CACHE18_OPERAND_ALIASES:
                for state in NORMALIZE.CACHE18_STATES:
                    for observation_mode in NORMALIZE.CACHE18_OBSERVATION_MODES:
                        result[(repeat, offset_index, operand_alias,
                                state, observation_mode)] = ordinal
                        ordinal += 1
    assert ordinal == NORMALIZE.EXPECTED_CACHE18_LINE_TRIALS
    return result


def append_cache18_rows(parts):
    runtime_ordinals = cache18_runtime_ordinals()
    for repeat in range(2):
        for offset_index, byte_offset in enumerate(BUILD.DATA_OFFSETS):
            for operand_alias in NORMALIZE.CACHE18_OPERAND_ALIASES:
                for state in NORMALIZE.CACHE18_STATES:
                    for observation_mode in NORMALIZE.CACHE18_OBSERVATION_MODES:
                        ordinal = runtime_ordinals[(repeat, offset_index,
                                                    operand_alias, state,
                                                    observation_mode)]
                        parts.append(make_cache18_row(
                            state, observation_mode, operand_alias,
                            offset_index, byte_offset, repeat, ordinal))

def make_record():
    parts = [NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC, 1, int(BUILD.PAYLOAD_VERSION), digest("a"), digest("b"), digest("c"),
        0x1234, len(BUILD.SPAN_BYTES), len(BUILD.DATA_OFFSETS), 2,
        len(BUILD.HIT_SELECTORS), len(NORMALIZE.CACHE18_STATES),
        len(NORMALIZE.CACHE18_OBSERVATION_MODES),
        len(NORMALIZE.CACHE18_OPERAND_ALIASES),
        NORMALIZE.EXPECTED_ICACHE_TRIALS, NORMALIZE.EXPECTED_DCACHE_TRIALS,
        NORMALIZE.EXPECTED_DCACHE_WAY_TRIALS,
        NORMALIZE.EXPECTED_HIT_TRIALS,
        NORMALIZE.EXPECTED_CACHE18_LINE_TRIALS, 0)]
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
    append_cache18_rows(parts)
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
    assert len(result["cache_18_line_observations"]) == NORMALIZE.EXPECTED_CACHE18_LINE_TRIALS
    first_i = result["icache_reboot_0103"][0]
    first_way = result["dcache_reboot_14_way_observations"][0]
    assert first_i["stale_precondition"] is True
    assert first_i["cache_effect_candidate"] is True
    assert first_way["paired_dirty_stale_precondition"] is True
    assert first_way["off_index_control_unchanged_after_cache"] is True
    assert first_way["selected_refill_observed_dirty"] is True
    assert first_way["selected_refill_observed_original_backing"] is False
    assert first_way["selected_refill_observed_new_backing"] is False
    clean_direct = result["cache_18_line_observations"][0]
    clean_refill = result["cache_18_line_observations"][1]
    dirty_direct = result["cache_18_line_observations"][2]
    cold_refill = result["cache_18_line_observations"][5]
    uncached_alias = result["cache_18_line_observations"][6]
    assert clean_direct["state"] == "clean"
    assert clean_direct["offset"] == "0x0000"
    assert clean_direct["execution_ordinal"] == 24
    assert clean_direct["observation_mode"] == "direct-read"
    assert clean_direct["operand_alias"] == "cached-k0"
    assert clean_direct["clean_resident_precondition"] is True
    assert clean_direct["target_cached_matches_seed_observation"] is True
    assert clean_refill["target_cached_matches_refill_observation"] is True
    assert clean_refill["sdk_cleanup_target_matches_refill"] is True
    assert dirty_direct["state"] == "dirty"
    assert dirty_direct["dirty_stale_precondition"] is True
    assert dirty_direct["target_backing_matches_dirty_after_cache"] is True
    assert dirty_direct["previous_backing_preserved_after_cache"] is True
    assert dirty_direct["next_backing_preserved_after_cache"] is True
    assert dirty_direct["sdk_cleanup_target_matches_dirty"] is True
    assert cold_refill["state"] == "cold"
    assert cold_refill["cold_intended_precondition"] is True
    assert cold_refill["target_cached_matches_refill_observation"] is True
    assert cold_refill["sdk_cleanup_target_matches_refill"] is True
    assert uncached_alias["operand_alias"] == "uncached-k1"
    assert uncached_alias["addresses"]["cache_operand_base"].startswith("0xA")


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


def cache18_base_offset():
    return (NORMALIZE.HEADER.size +
            NORMALIZE.EXPECTED_ICACHE_TRIALS * NORMALIZE.ICACHE_TRIAL.size +
            NORMALIZE.EXPECTED_DCACHE_TRIALS * NORMALIZE.DCACHE_TRIAL.size +
            NORMALIZE.EXPECTED_DCACHE_WAY_TRIALS * NORMALIZE.DCACHE_WAY_TRIAL.size +
            NORMALIZE.EXPECTED_HIT_TRIALS * NORMALIZE.HIT_TRIAL.size)


def test_normalizer_rejects_cache18_double_offset_operand(tmp):
    raw = tmp / "cache.bin"
    manifest = tmp / "manifest.json"
    data = bytearray(make_record())
    operand_base_offset = cache18_base_offset() + 11 * 4
    original_base = struct.unpack_from("<I", data, operand_base_offset)[0]
    struct.pack_into("<I", data, operand_base_offset,
                     (original_base + 63) & 0xFFFFFFFF)
    effective_offset = cache18_base_offset() + 181 * 4
    struct.pack_into("<I", data, effective_offset,
                     (original_base + 126) & 0xFFFFFFFF)
    raw.write_bytes(data)
    make_manifest(manifest)
    expect_failure("cache18 double-offset operand",
                   lambda: NORMALIZE.normalize(raw, manifest))


def test_sequence_contract_is_allegrex_specific():
    cache_words = [word for words in BUILD.SEQUENCE_WORDS.values()
                   for word in words if word >> 26 == 0x2F]
    assert set(cache_words) == {
        0xBD610000, 0xBD630000, 0xBCF40000, 0xBCB40000,
        0xBD78003F, 0xBC990000, 0xBC9A0000, 0xBC9B0000,
    }
    standard_mips_old_probe_words = {0xBCA00000, 0xBCB90000, 0xBCB50000}
    assert not (set(cache_words) & standard_mips_old_probe_words)


def test_inspector_accepts_all_declared_sequences():
    for name, words in BUILD.SEQUENCE_WORDS.items():
        INSPECT.validate_decoded_sequence_contract(name, words)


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
    cache18 = list(BUILD.SEQUENCE_WORDS["allegrex_cache_18_line_trial"])
    wrong_cache18_offset = cache18.copy()
    wrong_cache18_offset[69] = 0xBD780000
    expect_failure("wrong CACHE18 offset", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_cache_18_line_trial", tuple(wrong_cache18_offset)))
    wrong_cache18_target_store_base = cache18.copy()
    wrong_cache18_target_store_base[29] = 0xAD190000
    expect_failure("wrong CACHE18 target store base", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_cache_18_line_trial", tuple(wrong_cache18_target_store_base)))
    wrong_cache18_uncached_read_base = cache18.copy()
    wrong_cache18_uncached_read_base[74] = 0x8D190000
    expect_failure("wrong CACHE18 uncached observation load base", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_cache_18_line_trial", tuple(wrong_cache18_uncached_read_base)))
    wrong_cache18_loop_bound = cache18.copy()
    wrong_cache18_loop_bound[31] = 0x2CC7003C
    expect_failure("wrong CACHE18 line loop bound", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_cache_18_line_trial", tuple(wrong_cache18_loop_bound)))
    wrong_cache18_pointer_advance = cache18.copy()
    wrong_cache18_pointer_advance[30] = 0x24C60008
    expect_failure("wrong CACHE18 pointer advance", lambda: INSPECT.validate_decoded_sequence_contract(
        "allegrex_cache_18_line_trial", tuple(wrong_cache18_pointer_advance)))


def test_record_size_contract():
    assert NORMALIZE.EXPECTED_SIZE == 100592
    assert NORMALIZE.ICACHE_TRIAL.size == 72
    assert NORMALIZE.DCACHE_TRIAL.size == 64
    assert NORMALIZE.DCACHE_WAY_TRIAL.size == 180
    assert NORMALIZE.HIT_TRIAL.size == 64
    assert NORMALIZE.CACHE18_LINE_TRIAL.size == 732


def test_v3_load_footprint_limits():
    data = bytearray(84)
    data[:6] = b"\x7fELF\x01\x01"
    struct.pack_into("<I", data, 28, 52)
    struct.pack_into("<HH", data, 42, 32, 1)
    struct.pack_into("<8I", data, 52, 1, 0, 0, 0, 0, 116988, 6, 4096)
    assert INSPECT.validate_load_footprint(data) == 116988
    struct.pack_into("<I", data, 72, 379120)
    expect_failure("original v2 kernel footprint", lambda: INSPECT.validate_load_footprint(data))
    struct.pack_into("<I", data, 72, 116988)
    struct.pack_into("<I", data, 60, 0xffff0000)
    expect_failure("wrapped load span", lambda: INSPECT.validate_load_footprint(data))
    expect_failure("truncated load header", lambda: INSPECT.validate_load_footprint(data[:70]))


def test_v3_import_versions():
    INSPECT.init_modules()
    class Section:
        def __init__(self, data): self.data = data
    class Image:
        def __init__(self):
            self.names = {}; self.memory = {}; table = bytearray()
            for index, (library, nids) in enumerate(INSPECT.EXPECTED_IMPORTS.items()):
                name = 0x1000 + index * 0x100
                nid = name + 0x40; stub = name + 0x80
                self.names[name] = library
                self.memory[nid] = struct.pack(f"<{len(nids)}I", *nids)
                self.memory[stub] = bytes(len(nids) * 8)
                table += struct.pack("<IHHBBHII", name,
                    0x11 if library == "SysMemForKernel" else 0,
                    INSPECT.EXPECTED_IMPORT_FLAGS[library], 5, 0, len(nids), nid, stub)
            self.sections = {".lib.stub": Section(table)}
        def read_c_string(self, address): return self.names[address]
        def read_virtual(self, address, size):
            data = self.memory[address]; assert len(data) == size; return data
    image = Image()
    assert len(INSPECT.inspect_imports(image)) == 4
    for index, library in enumerate(INSPECT.EXPECTED_IMPORTS):
        mutated = Image()
        struct.pack_into("<H", mutated.sections[".lib.stub"].data, index * 20 + 4,
                         0 if library == "SysMemForKernel" else 0x11)
        expect_failure("wrong library-specific import version", lambda: INSPECT.inspect_imports(mutated))
    duplicated = Image()
    duplicated.sections[".lib.stub"].data += duplicated.sections[".lib.stub"].data[:20]
    expect_failure("duplicate import", lambda: INSPECT.inspect_imports(duplicated))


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
    with tempfile.TemporaryDirectory() as tmp_name:
        test_normalizer_rejects_cache18_double_offset_operand(pathlib.Path(tmp_name))
    test_sequence_contract_is_allegrex_specific()
    test_inspector_accepts_all_declared_sequences()
    test_inspector_rejects_old_literal_failures()
    test_record_size_contract()
    test_v3_load_footprint_limits()
    test_v3_import_versions()
    print("allegrex cache probe tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
