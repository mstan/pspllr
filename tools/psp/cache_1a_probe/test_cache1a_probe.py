#!/usr/bin/env python3
import importlib.util
import pathlib
import struct
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


BUILD = load("build", HERE / "generate_build_id.py")
NORMALIZE = load("normalize", HERE / "normalize_cache1a_probe.py")
INSPECT = load("cache1a_inspector", HERE / "inspect_cache1a_probe.py")

SCALAR_COUNT = len(NORMALIZE.SCALARS)
LINE_WORD_COUNT = NORMALIZE.LINE_WORD_COUNT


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


def pattern(prefix, ordinal, salt):
    return tuple((prefix ^ (ordinal << 8) ^ salt ^ index) & 0xFFFFFFFF for index in range(LINE_WORD_COUNT))


def row_values(state, target_offset, repeat, ordinal):
    a = 0x88201000
    b = a + 0x2000
    c = a + 0x80
    au = 0xA0000000 | (a & 0x1FFFFFFF)
    bu = 0xA0000000 | (b & 0x1FFFFFFF)
    cu = 0xA0000000 | (c & 0x1FFFFFFF)
    seed_a = pattern(0x11110000, ordinal, 0xA0)
    seed_b = pattern(0x22220000, ordinal, 0xB0)
    seed_c = pattern(0x33330000, ordinal, 0xC0)
    dirty_a = pattern(0x44440000, ordinal, 0xA0)
    dirty_b = pattern(0x55550000, ordinal, 0xB0)
    dirty_c = pattern(0x66660000, ordinal, 0xC0)
    poison_a = pattern(0x77770000, ordinal, 0xA0)
    scalars = (
        state, target_offset, repeat, ordinal, a, au, b, bu, c, cu,
        a + target_offset, 0x2000, 0x80, 64, 1, 0, 1, 0, 0,
        0x38 | (1 << state), 0x1F, 0,
    )
    if state == 0:
        after_first_a = dirty_a
        cached_after_poison = dirty_a
        after_second_a = poison_a
    elif state == 1:
        after_first_a = seed_a
        cached_after_poison = seed_a
        after_second_a = poison_a
    else:
        after_first_a = seed_a
        cached_after_poison = poison_a
        after_second_a = poison_a
    lines = (
        seed_a, seed_b, seed_c, dirty_a, dirty_b, dirty_c, poison_a,
        seed_a, seed_b, seed_c, after_first_a, seed_b, seed_c,
        cached_after_poison, poison_a, after_second_a, seed_b, seed_c,
    )
    flat = list(scalars)
    for line in lines:
        flat.extend(line)
    assert len(flat) == 310
    return tuple(flat)


def make_record(mutator=None):
    parts = [NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC, 1, BUILD.PAYLOAD_VERSION_NUMBER, digest("a"),
        digest("b"), digest("c"), 0x04064A80, len(BUILD.TARGET_STATES),
        len(BUILD.TARGET_OFFSETS), BUILD.REPEATS, BUILD.ROW_COUNT,
        BUILD.ROW_COUNT, 0, 0x88200000, 0x88208000, 0x88200000,
        0xA8200000, 0x88100100, 0x88100400, 0, 0, 0)]
    rows = []
    ordinal = 0
    for repeat in range(BUILD.REPEATS):
        for target_offset in BUILD.TARGET_OFFSETS:
            for state in BUILD.TARGET_STATES:
                row = list(row_values(state, target_offset, repeat, ordinal))
                if mutator is not None:
                    mutator(ordinal, row)
                rows.append(row)
                ordinal += 1
    parts.extend(NORMALIZE.ROW.pack(*row) for row in rows)
    parts.append(NORMALIZE.TAIL.pack(BUILD.RECORD_SIZE_BYTES, NORMALIZE.END_MAGIC))
    return b"".join(parts)


def expect_failure(label, data, text, manifest_override=None):
    try:
        NORMALIZE.parse_record(data, manifest() if manifest_override is None else manifest_override)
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
    assert parsed["anomalies"] == []
    assert parsed["rows"][1]["target_state"] == "clean_hit"
    assert parsed["rows"][2]["target_state"] == "miss"


def test_malformed_rejections():
    expect_failure("coordinate", make_record(lambda i, r: r.__setitem__(0, 99) if i == 0 else None), "coordinate target_state")
    expect_failure("operand", make_record(lambda i, r: r.__setitem__(10, r[10] + 4) if i == 0 else None), "operand")
    expect_failure("alias", make_record(lambda i, r: r.__setitem__(5, 0x88201000) if i == 0 else None), "uncached aliases")
    expect_failure("flags", make_record(lambda i, r: r.__setitem__(20, 0x0F) if i == 0 else None), "runtime guard")
    expect_failure("interrupt", make_record(lambda i, r: r.__setitem__(16, 2) if i == 0 else None), "interrupt latch")
    expect_failure("tail", make_record()[:-4] + b"BAD!", "record tail")
    bad_manifest = manifest()
    bad_manifest["row_count"] = 1
    expect_failure("manifest", make_record(), "manifest row_count mismatch", bad_manifest)


def test_control_anomalies_are_explicit():
    def mutate_c(_i, r):
        start = SCALAR_COUNT + NORMALIZE.LINES.index("after_first_c") * LINE_WORD_COUNT
        r[start] ^= 1
    parsed = NORMALIZE.parse_record(make_record(mutate_c), manifest())
    assert any(item["kind"] == "off_index_control_changed_after_first" for item in parsed["anomalies"])


def test_static_contract_helpers():
    if not BUILD.SEQUENCE_WORDS["critical_leaf_required"]:
        raise AssertionError("critical sequence tuple is empty")
    assert INSPECT.CACHE1A_WORD == 0xBD9A0000
    assert INSPECT.CACHE14_WORD == 0xBD940000
    assert 0xBD9A0000 in INSPECT.REQUIRED_SEQUENCE_WORDS
    assert 0xBD840000 not in INSPECT.ALLOWED_CACHE_WORDS
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE
    assert BUILD.ROW_COUNT == 18


def test_self_consistent_pattern_corruption():
    # Corrupt both a source pattern and every matching observation: comparison
    # against the record itself must not turn corruption into evidence.
    for line_name in NORMALIZE.LINES[:7]:
        def mutate(ordinal, row):
            if ordinal != 0:
                return
            offset = SCALAR_COUNT + NORMALIZE.LINES.index(line_name) * LINE_WORD_COUNT
            old = row[offset]
            for index in range(SCALAR_COUNT, len(row)):
                if row[index] == old:
                    row[index] ^= 0x80
        expect_failure(line_name, make_record(mutate), line_name + " pattern mismatch")


def test_linked_leaf_mutations():
    elf_path = HERE / "psprecomp_cache1a.elf"
    INSPECT.validate_leaf(elf_path)
    address, words = INSPECT.function_words(elf_path, "psprecomp_cache1a_trial")
    data = elf_path.read_bytes()
    leaf_bytes = struct.pack("<" + "I" * len(words), *words)
    file_offset = data.find(leaf_bytes)
    assert file_offset >= 0 and data.find(leaf_bytes, file_offset + 1) == -1
    mutations = {
        "trip_count": (words.index(0x240B0010), 0x240B0011),
        "cached_pointer": (words.index(0x8D0A0010), 0x8D0A0014),
        "poison_source": (words.index(0x250901D8), 0x250901D4),
        "branch_target": (words.index(0x1560FFFA), 0x1560FFFB),
        "irq_restore": (words.index(0x70020026), 0x70000026),
    }
    with tempfile.TemporaryDirectory(prefix="psprecomp-cache1a-rejections-") as directory:
        for label, (index, replacement) in mutations.items():
            mutated = bytearray(data)
            struct.pack_into("<I", mutated, file_offset + index * 4, replacement)
            path = pathlib.Path(directory) / (label + ".elf")
            path.write_bytes(mutated)
            try:
                INSPECT.validate_leaf(path)
            except INSPECT.InspectionError as error:
                assert "exact word sequence mismatch" in str(error), (label, error)
            else:
                raise AssertionError(f"linked ELF {label} mutation admitted at {address + index * 4:#x}")


def main():
    test_valid_record()
    test_malformed_rejections()
    test_control_anomalies_are_explicit()
    test_static_contract_helpers()
    test_self_consistent_pattern_corruption()
    test_linked_leaf_mutations()
    print("cache1a host fixtures passed")


if __name__ == "__main__":
    main()
