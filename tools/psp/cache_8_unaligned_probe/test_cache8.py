#!/usr/bin/env python3
import importlib.util
import hashlib
import json
import os
import pathlib
import re
import struct

HERE = pathlib.Path(__file__).resolve().parent

def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

BUILD = load("build", HERE / "generate_build_id.py")
NORMALIZE = load("normalize", HERE / "normalize_cache8.py")
INSPECT = load("inspect_cache8", HERE / "inspect_cache8.py")

HEADER = NORMALIZE.HEADER
ROW = NORMALIZE.ROW
TAIL = NORMALIZE.TAIL
OLD = 16
NEW = 32
MNEW = 48
PROFILE_NAME = "PSP-1000-660ME-20260728.profile.json"


def digest(ch):
    return (ch * 64).encode("ascii")


def pattern(prefix, ordinal, salt):
    return [(prefix ^ (ordinal << 8) ^ salt ^ i) & 0xFFFFFFFF for i in range(16)]


def row_values(ordinal):
    operand_offset = BUILD.OPERAND_OFFSETS[ordinal // 16]
    local = ordinal % 16
    target = (local // 8) & 1
    fill = (local // 4) & 1
    touch = (local // 2) & 1
    repeat = local & 1
    base = 0x88100000
    a = base + 0x1800
    b = base + 0x3800
    m = base + 0x5800
    c = base + 0x1880
    d = base + 0x1980
    target_line = m if target else a
    ea = target_line + operand_offset
    fixed = [
        operand_offset, target, fill, touch, repeat, ordinal,
        a, a | 0x20000000, b, b | 0x20000000, c, c | 0x20000000,
        m, m | 0x20000000, d, d | 0x20000000,
        a + 64, b + 64, c + 64, m + 64, ea, ea, 64, OLD, NEW,
        1, 0, 1, 0x11111111, 0x22222222, 0x006F | (0x10 if touch else 0), 0x001F, 0,
    ]
    d_seed = pattern(0xD5EED000, ordinal, 0xD0)
    d_dirty = pattern(0xD1770000, ordinal, 0xD1)
    scalars = [OLD, OLD, OLD, OLD, OLD, OLD, OLD if touch else 0, OLD, OLD, NEW if target == 0 else OLD, MNEW]
    return fixed + d_seed + d_dirty + d_seed + d_dirty + d_seed + scalars


def make_record(mutator=None):
    header = HEADER.pack(
        b"PSPC8U01", 1, BUILD.PAYLOAD_VERSION_NUMBER, digest("a"), digest("b"), digest("c"),
        0x04064000, 2, 2, 2, 2, BUILD.ROW_COUNT, BUILD.ROW_COUNT, 0,
        0x88100000, 0x88108000, 0x88100000, 0xA8100000, 0x88001000, 0x8800140C, 0, 0,
    )
    rows = []
    for i in range(BUILD.ROW_COUNT):
        values = row_values(i)
        if mutator:
            mutator(i, values)
        rows.append(ROW.pack(*values))
    return header + b"".join(rows) + TAIL.pack(BUILD.RECORD_SIZE_BYTES, 0x3843575A)


def test_c_producer_record_contract_literals():
    source = (HERE / "main.c").read_text(encoding="utf-8")
    magic_match = re.search(r"const unsigned char magic\[8\] = \{([^}]+)\};", source)
    if magic_match is None:
        raise AssertionError("C producer magic initializer missing")
    magic = bytes(ord(match.group(1)) for match in re.finditer(r"'(.?)'", magic_match.group(1)))
    assert magic == b"PSPC8U01"
    assert re.search(r"out->schema_version\s*=\s*1u;", source)
    assert "out->payload_version = PSPRECOMP_CACHE8_PAYLOAD_VERSION_NUMBER;" in source
    assert re.search(r"#define\s+RECORD_END_MAGIC\s+0x3843575Au", source)
    assert "record.record_size = sizeof(record);" in source
    assert "record.end_magic = RECORD_END_MAGIC;" in source
    assert "host0:/psprecomp_cache8_unaligned_v1.bin" in source


def test_source_digest_logical_names_use_unaligned_namespace():
    profile = pathlib.Path("docs/hardware-results") / PROFILE_NAME
    assert BUILD.logical_source_name(HERE / "main.c", profile) == "tools/psp/cache_8_unaligned_probe/main.c"
    assert BUILD.logical_source_name(HERE / "cache8_sequences.S", profile) == "tools/psp/cache_8_unaligned_probe/cache8_sequences.S"
    assert BUILD.logical_source_name(HERE.parent / "llsc_local" / "inspect_llsc_probe.py", profile) == "tools/psp/llsc_local/inspect_llsc_probe.py"
    assert BUILD.logical_source_name(HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py", profile) == "tools/psp/metadata_handshake/inspect_metadata_handshake.py"
    assert BUILD.logical_source_name(profile, profile) == f"docs/hardware-results/{PROFILE_NAME}"


def expect_failure(name, data, text):
    try:
        NORMALIZE.parse(data)
    except NORMALIZE.NormalizeError as error:
        if text not in str(error):
            raise AssertionError(f"{name}: expected {text!r}, got {error!s}") from error
        return
    raise AssertionError(f"{name}: normalization unexpectedly succeeded")


def test_valid_fixture():
    parsed = NORMALIZE.parse(make_record())
    assert parsed["row_count"] == BUILD.ROW_COUNT
    assert parsed["operand_offsets"] == ["0x00000000", "0x00000028", "0x0000003C"]
    assert parsed["summary"]["offset_00|hit_a|ab|none"]["a_new"] == 2
    assert parsed["summary"]["offset_28|miss_m|ba|touch_a"]["m_new"] == 2
    assert parsed["summary"]["offset_3c|hit_a|ab|touch_a"]["a_new"] == 2


def test_reject_coordinate_and_operand_mutations():
    expect_failure("coord", make_record(lambda i, v: v.__setitem__(0, 9) if i == 0 else None), "coordinate")
    expect_failure("operand", make_record(lambda i, v: v.__setitem__(20, v[20] + 4) if i == 0 else None), "operand-base")
    expect_failure("ea", make_record(lambda i, v: v.__setitem__(21, v[21] + 64) if i == 8 else None), "operand-base")


def test_reject_preconditions_and_control_mutations():
    expect_failure("stale", make_record(lambda i, v: v.__setitem__(117, NEW) if i == 0 else None), "stale_a_result")
    expect_failure("d-backed", make_record(lambda i, v: v.__setitem__(65, 0) if i == 0 else None), "D backing before")


def test_post_operation_deviations_are_anomalies_not_rejections():
    def mutate_i_sum(i, v):
        if i == 0:
            v[120] = 0
    parsed = NORMALIZE.parse(make_record(mutate_i_sum))
    assert parsed["anomalies"]

    def mutate_d_post(i, v):
        if i == 0:
            v[97] ^= 1
    parsed = NORMALIZE.parse(make_record(mutate_d_post))
    assert parsed["anomalies"]


def test_reject_self_consistent_d_pattern_mutation():
    def mutate(i, v):
        if i == 0:
            for idx in range(16):
                v[33 + idx] = 0x12340000 + idx
                v[65 + idx] = 0x12340000 + idx
                v[97 + idx] = 0x12340000 + idx
    expect_failure("self-pattern", make_record(mutate), "D seed pattern")


def test_leaf_tuple_unit_mutations():
    assert INSPECT.CRITICAL_LEAF_KEY == "critical_leaf_exact"
    words = list(BUILD.SEQUENCE_WORDS[INSPECT.CRITICAL_LEAF_KEY])
    INSPECT.validate_leaf_words(tuple(words))
    mutations = {
        "branch target": (words.index(0x1560FFFA), 0x1560FFF9),
        "tripcount": (words.index(0x240B0010), 0x240B000F),
        "k1 pointer": (words.index(0x8D0D0034), 0x8D0D0030),
        "m overwrite source": (words.index(0x358C0003), 0x358C0002),
        "irq restore": (words.index(0x70020026), 0x70000026),
        "cache selector": (words.index(INSPECT.CACHE8_WORD), 0xBC890000),
    }
    for label, (index, replacement) in mutations.items():
        mutated = words[:]
        mutated[index] = replacement
        try:
            INSPECT.validate_leaf_words(tuple(mutated))
        except INSPECT.InspectionError:
            continue
        raise AssertionError(f"{label}: exact leaf tuple mutation unexpectedly accepted")


def profile_path():
    candidates = [
        (HERE / "../../../docs/hardware-results" / PROFILE_NAME).resolve(),
        (HERE / "../../../../psprecomp/docs/hardware-results" / PROFILE_NAME).resolve(),
        (pathlib.Path.cwd() / "docs/hardware-results" / PROFILE_NAME).resolve(),
        (pathlib.Path.cwd() / "psprecomp/docs/hardware-results" / PROFILE_NAME).resolve(),
    ]
    for base in (HERE, pathlib.Path.cwd().resolve()):
        for parent in (base, *base.parents):
            candidates.append(parent / "docs/hardware-results" / PROFILE_NAME)
            candidates.append(parent / "psprecomp/docs/hardware-results" / PROFILE_NAME)
    for candidate in candidates:
        if candidate.exists():
            return candidate
    return None


def source_paths(profile):
    return [
        HERE / "main.c", HERE / "cache8_sequences.S", HERE / "exports.exp",
        HERE / "Makefile", HERE / "generate_build_id.py", HERE / "inspect_cache8.py",
        HERE / "normalize_cache8.py", HERE / "test_cache8.py", HERE / "README.md",
        HERE.parent / "llsc_local" / "inspect_llsc_probe.py",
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
            pathlib.Path("main.c"), pathlib.Path("cache8_sequences.S"), pathlib.Path("exports.exp"),
            pathlib.Path("Makefile"), pathlib.Path("generate_build_id.py"), pathlib.Path("inspect_cache8.py"),
            pathlib.Path("normalize_cache8.py"), pathlib.Path("test_cache8.py"), pathlib.Path("README.md"),
            pathlib.Path("../llsc_local/inspect_llsc_probe.py"),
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
        "elf": HERE / "psprecomp_cache8_unaligned.elf",
        "prx": HERE / "psprecomp_cache8_unaligned.prx",
        "manifest": HERE / "psprecomp_cache8_unaligned.manifest.json",
    }


def built_artifacts_available():
    return all(path.exists() for path in artifact_paths().values())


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
    leaf_bytes = b"".join(word.to_bytes(4, "little") for word in BUILD.SEQUENCE_WORDS[INSPECT.CRITICAL_LEAF_KEY])
    start = bytes(data).find(leaf_bytes)
    if start < 0:
        raise AssertionError(f"critical leaf not found in {path}")
    offset = start + word_index * 4
    data[offset:offset + 4] = new_word.to_bytes(4, "little")
    out = HERE / f"_mutated_{suffix}_{path.name}"
    out.write_bytes(data)
    return out


def mutate_leaf_word_pair(paths, word_index, new_word, suffix):
    mutated_elf = mutate_leaf_word(paths["elf"], word_index, new_word, f"{suffix}_elf")
    mutated_prx = mutate_leaf_word(paths["prx"], word_index, new_word, f"{suffix}_prx")
    mutated_manifest = manifest_with_prx_hash(paths["manifest"], mutated_prx, suffix)
    return mutated_elf, mutated_prx, mutated_manifest


def expect_inspect_failure(label, profile, sources, **kwargs):
    paths = artifact_paths()
    try:
        INSPECT.inspect(kwargs.get("elf", paths["elf"]), kwargs.get("prx", paths["prx"]), kwargs.get("manifest", paths["manifest"]), profile, sources)
    except Exception as error:
        return str(error)
    raise AssertionError(f"{label}: static inspection unexpectedly succeeded")


def manifest_with_prx_hash(original_manifest, prx_path, suffix):
    manifest = json.loads(original_manifest.read_text(encoding="utf-8"))
    manifest["prx_sha256"] = hashlib.sha256(prx_path.read_bytes()).hexdigest()
    out = HERE / f"_mutated_manifest_{suffix}.json"
    out.write_bytes((json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    return out


def test_static_inspector_artifact_mutations_if_built():
    if not built_artifacts_available():
        return
    profile = profile_path()
    if profile is None:
        raise AssertionError("built CACHE8 artifacts are present but trace profile is unavailable")
    sources = source_paths(profile)
    paths = artifact_paths()
    INSPECT.inspect(paths["elf"], paths["prx"], paths["manifest"], profile, sources)

    words = list(BUILD.SEQUENCE_WORDS[INSPECT.CRITICAL_LEAF_KEY])
    mutation_cases = [
        ("branch", words.index(0x1560FFFA), 0x1560FFF9),
        ("tripcount", words.index(0x240B0010), 0x240B000F),
        ("k1_pointer", words.index(0x8D0D0034), 0x8D0D0030),
        ("m_overwrite", words.index(0x358C0003), 0x358C0002),
        ("irq_restore", words.index(0x70020026), 0x70000026),
    ]
    for suffix, index, replacement in mutation_cases:
        mutated_elf, mutated_prx, mutated_manifest = mutate_leaf_word_pair(paths, index, replacement, suffix)
        assert "critical leaf" in expect_inspect_failure(
            suffix, profile, sources, elf=mutated_elf, prx=mutated_prx, manifest=mutated_manifest)

    mutated_elf = mutate_file_word(paths["elf"], INSPECT.CACHE8_WORD, 0xBC890000, "selector")
    assert "section .text differs" in expect_inspect_failure("elf-only bridge", profile, sources, elf=mutated_elf)
    mutated_elf, mutated_prx, mutated_manifest = mutate_leaf_word_pair(
        paths, words.index(INSPECT.CACHE8_WORD), 0xBC890000, "selector")
    assert "critical leaf" in expect_inspect_failure(
        "selector", profile, sources, elf=mutated_elf, prx=mutated_prx, manifest=mutated_manifest)
    mutated_elf = mutate_file_word(paths["elf"], INSPECT.LOAD_OPERAND_BASE_WORD, 0x8D050050, "operand")
    assert "section .text differs" in expect_inspect_failure("operand bridge", profile, sources, elf=mutated_elf)
    mutated_elf, mutated_prx, mutated_manifest = mutate_leaf_word_pair(
        paths, words.index(INSPECT.LOAD_OPERAND_BASE_WORD), 0x8D050050, "operand")
    assert "critical leaf" in expect_inspect_failure(
        "operand", profile, sources, elf=mutated_elf, prx=mutated_prx, manifest=mutated_manifest)
    mutated_prx = mutate_leaf_word(paths["prx"], words.index(0x70020026), 0x70000026, "prx_irq_restore")
    assert "manifest prx_sha256 mismatch" in expect_inspect_failure("stale prx hash", profile, sources, prx=mutated_prx)
    bridge_manifest = manifest_with_prx_hash(paths["manifest"], mutated_prx, "bridge")
    assert "section .text differs" in expect_inspect_failure("prx bridge", profile, sources, prx=mutated_prx, manifest=bridge_manifest)

    bad_manifest = HERE / "_mutated_manifest.json"
    text = paths["manifest"].read_text(encoding="utf-8").replace('"row_count": 48', '"row_count": 47')
    bad_manifest.write_bytes(text.encode("utf-8"))
    assert "row_count" in expect_inspect_failure("manifest", profile, sources, manifest=bad_manifest)

    bad_manifest = HERE / "_mutated_manifest_source.json"
    manifest = json.loads(paths["manifest"].read_text(encoding="utf-8"))
    manifest["source_bundle_sha256"] = "0" * 64
    bad_manifest.write_bytes((json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    assert "source_bundle" in expect_inspect_failure("manifest source", profile, sources, manifest=bad_manifest)


def test_dimensions():
    assert BUILD.ROW_COUNT == 48
    assert BUILD.ROW_SIZE_BYTES == ROW.size == 496
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE
    assert len(BUILD.SEQUENCE_WORDS["critical_leaf_exact"]) == 259


if __name__ == "__main__":
    test_c_producer_record_contract_literals()
    test_source_digest_logical_names_use_unaligned_namespace()
    test_valid_fixture()
    test_reject_coordinate_and_operand_mutations()
    test_reject_preconditions_and_control_mutations()
    test_post_operation_deviations_are_anomalies_not_rejections()
    test_reject_self_consistent_d_pattern_mutation()
    test_leaf_tuple_unit_mutations()
    test_source_digest_is_logical_path_order_invariant()
    test_dimensions()
    test_static_inspector_artifact_mutations_if_built()
    print("cache8 host fixtures passed")
