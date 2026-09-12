#!/usr/bin/env python3
import importlib.util
import hashlib
import json
import os
import pathlib
import re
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
NORMALIZE = load("normalize", HERE / "normalize_cache1b_probe.py")
INSPECT = load("cache1b_inspector", HERE / "inspect_cache1b_probe.py")

SCALAR_COUNT = len(NORMALIZE.SCALARS)
LINE_WORD_COUNT = NORMALIZE.LINE_WORD_COUNT
PROFILE_NAME = "PSP-1000-660ME-20260728.profile.json"


def c_layout_contract():
    text = (HERE / "main.c").read_text(encoding="utf-8")

    def c_define_int(name):
        match = re.search(rf"#define\s+{name}\s+([^\n]+)", text)
        if not match:
            raise AssertionError(f"missing C define {name}")
        token = match.group(1).strip().removesuffix("u").removesuffix("U")
        return int(token, 0)

    magic_match = re.search(r"const unsigned char magic\[8\]\s*=\s*\{([^}]+)\}", text)
    if not magic_match:
        raise AssertionError("missing C magic initializer")
    magic = "".join(re.findall(r"'([^'])'", magic_match.group(1))).encode("ascii")
    offsets_match = re.search(r"static const uint32_t offsets\[TARGET_OFFSET_COUNT\]\s*=\s*\{([^}]+)\}", text)
    if not offsets_match:
        raise AssertionError("missing C offset initializer")
    offsets = tuple(int(item.strip().removesuffix("u").removesuffix("U"), 0)
                    for item in offsets_match.group(1).split(",") if item.strip())
    row_match = re.search(r"typedef struct Cache1bRow \{(.*?)\}\s*Cache1bRow;", text, re.S)
    record_match = re.search(r"typedef struct Cache1bRecord \{(.*?)\}\s*Cache1bRecord;", text, re.S)
    if not row_match or not record_match:
        raise AssertionError("missing C row or record struct")
    row_body = row_match.group(1)
    scalar_fields = re.findall(r"uint32_t\s+\w+\s*;", row_body)
    array_fields = re.findall(r"uint32_t\s+\w+\[LINE_WORD_COUNT\]\s*;", row_body)
    row_size = 4 * (len(scalar_fields) + len(array_fields) * c_define_int("LINE_WORD_COUNT"))
    record_prefix = record_match.group(1).split("Cache1bRow rows")[0]
    header_size = 8
    header_size += 4 * len(re.findall(r"(?:uint32_t|int32_t)\s+\w+\s*;", record_prefix))
    header_size += 64 * len(re.findall(r"unsigned char\s+\w+\[64\]\s*;", record_prefix))
    row_count = c_define_int("TARGET_STATE_COUNT") * c_define_int("TARGET_OFFSET_COUNT") * c_define_int("REPEAT_COUNT")
    return {
        "magic": magic,
        "end_magic": c_define_int("RECORD_END_MAGIC"),
        "target_states": tuple(range(c_define_int("TARGET_STATE_COUNT"))),
        "target_offsets": offsets,
        "repeats": c_define_int("REPEAT_COUNT"),
        "row_count": row_count,
        "header_size": header_size,
        "row_size": row_size,
        "record_size": header_size + row_count * row_size + 8,
    }


C_LAYOUT = c_layout_contract()


def digest(ch):
    return (ch * 64).encode("ascii")


def manifest():
    return {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "row_size_bytes": NORMALIZE.ROW.size,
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
        a + target_offset, 0x2000, 0x80, 64, 1, 1, 1, 0, 0,
        0x38 | (1 << state), 0x1F, 0,
    )
    if state == 0:
        after_first_a = dirty_a
    else:
        after_first_a = seed_a
    cached_after_poison = poison_a
    after_second_a = poison_a
    lines = (
        seed_a, seed_b, seed_c, dirty_a, dirty_b, dirty_c, poison_a,
        seed_a, seed_b, seed_c, after_first_a, seed_b, seed_c,
        cached_after_poison, poison_a, after_second_a, seed_b, seed_c,
        dirty_b, dirty_c,
    )
    flat = list(scalars)
    for line in lines:
        flat.extend(line)
    flat.extend((0x00008600, 0, 1) * 4)
    assert len(flat) == 354
    return tuple(flat)


def make_record(mutator=None):
    parts = [NORMALIZE.HEADER.pack(
        C_LAYOUT["magic"], 1, BUILD.PAYLOAD_VERSION_NUMBER, digest("a"),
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
    parts.append(NORMALIZE.TAIL.pack(C_LAYOUT["record_size"], C_LAYOUT["end_magic"]))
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
    assert parsed["rows"][0]["classification"] == "writeback_invalidate"
    assert parsed["rows"][1]["classification"] == "invalidate_or_no_fill"


def test_malformed_rejections():
    expect_failure("coordinate", make_record(lambda i, r: r.__setitem__(0, 99) if i == 0 else None), "coordinate target_state")
    expect_failure("operand", make_record(lambda i, r: r.__setitem__(10, r[10] + 4) if i == 0 else None), "operand")
    expect_failure("alias", make_record(lambda i, r: r.__setitem__(5, 0x88201000) if i == 0 else None), "uncached aliases")
    expect_failure("flags", make_record(lambda i, r: r.__setitem__(20, 0x0F) if i == 0 else None), "runtime guard")
    for index, field in enumerate(("entry_interrupt", "setup_interrupt", "exit_interrupt"), start=14):
        expect_failure(field, make_record(lambda i, r, p=index: r.__setitem__(p, 2) if i == 0 else None),
                       "enabled interrupt latch")
    observation_start = SCALAR_COUNT + len(NORMALIZE.LINES) * LINE_WORD_COUNT
    for index, field in enumerate(NORMALIZE.OBSERVATIONS):
        expect_failure(field, make_record(lambda i, r, p=observation_start + index: r.__setitem__(p, r[p] ^ 1) if i == 0 else None),
                       "Status/Cause/interrupt changed" if index not in (2, 5, 8, 11) else "enabled interrupt latch")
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

    def mutate_final_b(_i, r):
        start = SCALAR_COUNT + NORMALIZE.LINES.index("cached_final_b") * LINE_WORD_COUNT
        r[start] ^= 1
    parsed = NORMALIZE.parse_record(make_record(mutate_final_b), manifest())
    assert any(item["kind"] == "same_index_cached_control_not_retained_dirty" for item in parsed["anomalies"])


def test_static_contract_helpers():
    assert BUILD.SEQUENCE_WORDS[INSPECT.CRITICAL_LEAF_KEY]
    assert INSPECT.CACHE1B_WORD == 0xBC9BFFC0
    assert INSPECT.CACHE14_WORD == 0xBD940000
    assert 0xBC9BFFC0 in INSPECT.REQUIRED_SEQUENCE_WORDS
    assert 0xBD840000 not in INSPECT.ALLOWED_CACHE_WORDS
    assert NORMALIZE.MAGIC == C_LAYOUT["magic"] == b"PSPC1B04"
    assert NORMALIZE.END_MAGIC == C_LAYOUT["end_magic"] == 0x3442575A
    assert NORMALIZE.HEADER.size == C_LAYOUT["header_size"] == 272
    assert BUILD.ROW_SIZE_BYTES == NORMALIZE.ROW.size == C_LAYOUT["row_size"] == 1416
    assert BUILD.ROW_COUNT == C_LAYOUT["row_count"] == 6
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE == C_LAYOUT["record_size"] == 8776
    assert BUILD.TARGET_STATES == C_LAYOUT["target_states"] == (0, 1, 2)
    assert BUILD.TARGET_OFFSETS == C_LAYOUT["target_offsets"] == (0x2C,)
    assert BUILD.REPEATS == C_LAYOUT["repeats"] == 2



def test_main_c_layout_contract():
    assert NORMALIZE.MAGIC == C_LAYOUT["magic"] == b"PSPC1B04"
    assert NORMALIZE.END_MAGIC == C_LAYOUT["end_magic"] == 0x3442575A
    assert NORMALIZE.HEADER.size == C_LAYOUT["header_size"] == 272
    assert BUILD.ROW_SIZE_BYTES == NORMALIZE.ROW.size == C_LAYOUT["row_size"] == 1416
    assert BUILD.ROW_COUNT == C_LAYOUT["row_count"] == 6
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE == C_LAYOUT["record_size"] == 8776
    assert BUILD.TARGET_STATES == C_LAYOUT["target_states"] == (0, 1, 2)
    assert BUILD.TARGET_OFFSETS == C_LAYOUT["target_offsets"] == (0x2C,)
    assert BUILD.REPEATS == C_LAYOUT["repeats"] == 2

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


def profile_path():
    candidates = []
    base = HERE
    for parent in (base, *base.parents):
        candidates.append(parent / "docs/hardware-results" / PROFILE_NAME)
        candidates.append(parent / "psprecomp/docs/hardware-results" / PROFILE_NAME)
    for candidate in candidates:
        if candidate.exists():
            return candidate
    return None


def source_paths(profile):
    return [
        HERE / "main.c", HERE / "cache1b_sequences.S", HERE / "exports.exp",
        HERE / "Makefile", HERE / "generate_build_id.py", HERE / "inspect_cache1b_probe.py",
        HERE / "normalize_cache1b_probe.py", HERE / "test_cache1b_probe.py", HERE / "README.md",
        HERE.parent / "llsc_local" / "inspect_llsc_probe.py",
        HERE.parent / "llsc_local" / "generate_build_id.py",
        HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py",
        profile,
    ]


def test_source_digest_is_logical_path_order_invariant():
    profile = profile_path()
    if profile is None:
        return
    absolute_sources = source_paths(profile)
    expected = BUILD.source_digest(absolute_sources, profile)
    old_cwd = pathlib.Path.cwd()
    try:
        os.chdir(HERE)
        relative_profile = pathlib.Path("../../../docs/hardware-results") / PROFILE_NAME
        if not relative_profile.exists():
            relative_profile = profile
        relative_sources = [
            pathlib.Path("main.c"), pathlib.Path("cache1b_sequences.S"), pathlib.Path("exports.exp"),
            pathlib.Path("Makefile"), pathlib.Path("generate_build_id.py"), pathlib.Path("inspect_cache1b_probe.py"),
            pathlib.Path("normalize_cache1b_probe.py"), pathlib.Path("test_cache1b_probe.py"), pathlib.Path("README.md"),
            pathlib.Path("../llsc_local/inspect_llsc_probe.py"),
            pathlib.Path("../llsc_local/generate_build_id.py"),
            pathlib.Path("../metadata_handshake/inspect_metadata_handshake.py"),
            relative_profile,
        ]
        assert BUILD.source_digest(relative_sources, relative_profile) == expected
        assert BUILD.source_digest(list(reversed(relative_sources)), relative_profile) == expected
        try:
            BUILD.source_digest([pathlib.Path("main.c"), HERE / "main.c"], relative_profile)
        except ValueError as error:
            assert "duplicate logical source path" in str(error)
        else:
            raise AssertionError("duplicate logical source path unexpectedly accepted")
    finally:
        os.chdir(old_cwd)


def artifact_paths():
    return {
        "elf": HERE / "psprecomp_cache1be.elf",
        "prx": HERE / "psprecomp_cache1be.prx",
        "manifest": HERE / "psprecomp_cache1be.manifest.json",
    }


def built_artifacts_available():
    return all(path.exists() for path in artifact_paths().values())


def leaf_bytes():
    return b"".join(word.to_bytes(4, "little") for word in BUILD.SEQUENCE_WORDS[INSPECT.CRITICAL_LEAF_KEY])


def mutate_file_word(path, old_word, new_word, suffix):
    data = bytearray(path.read_bytes())
    old = old_word.to_bytes(4, "little")
    index = data.find(old)
    if index < 0:
        raise AssertionError(f"{old_word:08x} not found in {path}")
    data[index:index + 4] = new_word.to_bytes(4, "little")
    out = HERE / f"_mutated_{suffix}_{path.name}"
    out.write_bytes(data)
    return out


def mutate_leaf_word(path, word_index, new_word, suffix):
    data = bytearray(path.read_bytes())
    raw_leaf = leaf_bytes()
    start = bytes(data).find(raw_leaf)
    if start < 0:
        raise AssertionError(f"critical leaf not found in {path}")
    if bytes(data).find(raw_leaf, start + 1) >= 0:
        raise AssertionError(f"critical leaf is duplicated in {path}")
    offset = start + word_index * 4
    data[offset:offset + 4] = new_word.to_bytes(4, "little")
    out = HERE / f"_mutated_{suffix}_{path.name}"
    out.write_bytes(data)
    return out


def manifest_with_prx_hash(original_manifest, prx_path, suffix):
    content = json.loads(original_manifest.read_text(encoding="utf-8"))
    content["prx_sha256"] = hashlib.sha256(prx_path.read_bytes()).hexdigest()
    out = HERE / f"_mutated_manifest_{suffix}.json"
    out.write_bytes((json.dumps(content, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    return out


def mutate_leaf_word_pair(paths, word_index, new_word, suffix):
    mutated_elf = mutate_leaf_word(paths["elf"], word_index, new_word, f"{suffix}_elf")
    mutated_prx = mutate_leaf_word(paths["prx"], word_index, new_word, f"{suffix}_prx")
    mutated_manifest = manifest_with_prx_hash(paths["manifest"], mutated_prx, suffix)
    return mutated_elf, mutated_prx, mutated_manifest


def expect_inspect_failure(label, profile, sources, **kwargs):
    paths = artifact_paths()
    try:
        INSPECT.inspect(kwargs.get("elf", paths["elf"]), kwargs.get("prx", paths["prx"]),
                        kwargs.get("manifest", paths["manifest"]), profile, sources)
    except Exception as error:
        return str(error)
    raise AssertionError(f"{label}: static inspection unexpectedly succeeded")


def test_leaf_tuple_unit_mutations():
    words = list(BUILD.SEQUENCE_WORDS[INSPECT.CRITICAL_LEAF_KEY])
    if not words:
        raise AssertionError("critical leaf exact tuple is empty")
    INSPECT.validate_leaf_words(tuple(words))
    cases = [
        (words.index(0x1560FFFA), 0x1560FFF9),
        (words.index(0x240B0010), 0x240B000F),
        (words.index(0x8D0A0014), 0x8D0A0010),
        (words.index(0x250901D8), 0x250901D4),
        (words.index(0x70020024, 3), 0x70020026),
        (words.index(INSPECT.CACHE1B_WORD), 0xBC9AFFC0),
        (words.index(INSPECT.LOAD_OPERAND_WORD), 0x8D050028),
    ]
    for index, replacement in cases:
        mutated = words[:]
        mutated[index] = replacement
        try:
            INSPECT.validate_leaf_words(tuple(mutated))
        except INSPECT.InspectionError as error:
            assert "critical leaf exact word sequence mismatch" in str(error)
        else:
            raise AssertionError(f"tuple mutation at index {index} was accepted")


def test_static_inspector_artifact_mutations_if_built():
    if not built_artifacts_available():
        return
    profile = profile_path()
    if profile is None:
        raise AssertionError("built CACHE1B artifacts are present but trace profile is unavailable")
    sources = source_paths(profile)
    paths = artifact_paths()
    INSPECT.inspect(paths["elf"], paths["prx"], paths["manifest"], profile, sources)
    words = list(BUILD.SEQUENCE_WORDS[INSPECT.CRITICAL_LEAF_KEY])
    mutation_cases = [
        ("branch", words.index(0x1560FFFA), 0x1560FFF9),
        ("tripcount", words.index(0x240B0010), 0x240B000F),
        ("k1_pointer", words.index(0x8D0A0014), 0x8D0A0010),
        ("poison_source", words.index(0x250901D8), 0x250901D4),
        ("enabled_latch_observation", words.index(0x70020024, 3), 0x70020026),
        ("selector", words.index(INSPECT.CACHE1B_WORD), 0xBC9AFFC0),
        ("operand", words.index(INSPECT.LOAD_OPERAND_WORD), 0x8D050028),
    ]
    for suffix, index, replacement in mutation_cases:
        mutated_elf, mutated_prx, mutated_manifest = mutate_leaf_word_pair(paths, index, replacement, suffix)
        assert "critical leaf" in expect_inspect_failure(
            suffix, profile, sources, elf=mutated_elf, prx=mutated_prx, manifest=mutated_manifest)

    mutated_elf = mutate_file_word(paths["elf"], INSPECT.CACHE1B_WORD, 0xBC9AFFC0, "selector_bridge")
    assert "section .text differs" in expect_inspect_failure("elf-only bridge", profile, sources, elf=mutated_elf)
    mutated_prx = mutate_leaf_word(paths["prx"], words.index(0x70020024, 3), 0x70020026, "prx_enabled_latch")
    assert "manifest prx_sha256 mismatch" in expect_inspect_failure("stale prx hash", profile, sources, prx=mutated_prx)
    bridge_manifest = manifest_with_prx_hash(paths["manifest"], mutated_prx, "bridge")
    assert "section .text differs" in expect_inspect_failure("prx bridge", profile, sources, prx=mutated_prx, manifest=bridge_manifest)

    bad_manifest = HERE / "_mutated_manifest_row_count.json"
    content = json.loads(paths["manifest"].read_text(encoding="utf-8"))
    content["row_count"] = 17
    bad_manifest.write_bytes((json.dumps(content, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    assert "row_count" in expect_inspect_failure("manifest row_count", profile, sources, manifest=bad_manifest)

    bad_manifest = HERE / "_mutated_manifest_source.json"
    content = json.loads(paths["manifest"].read_text(encoding="utf-8"))
    content["source_bundle_sha256"] = "0" * 64
    bad_manifest.write_bytes((json.dumps(content, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    assert "source_bundle" in expect_inspect_failure("manifest source", profile, sources, manifest=bad_manifest)

def main():
    test_valid_record()
    test_malformed_rejections()
    test_control_anomalies_are_explicit()
    test_static_contract_helpers()
    test_main_c_layout_contract()
    test_self_consistent_pattern_corruption()
    test_leaf_tuple_unit_mutations()
    test_source_digest_is_logical_path_order_invariant()
    test_static_inspector_artifact_mutations_if_built()
    print("cache1b host fixtures passed")


if __name__ == "__main__":
    main()
