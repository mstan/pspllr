#!/usr/bin/env python3
import importlib.util
import hashlib
import json
import os
import pathlib
import re
import sys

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
NORMALIZE = load("normalize", HERE / "normalize_cache1b_bfc_probe.py")
INSPECT = load("inspect_bfc", HERE / "inspect_cache1b_bfc_probe.py")

LINE_WORD_COUNT = NORMALIZE.LINE_WORD_COUNT
SCALAR_COUNT = len(NORMALIZE.SCALARS)
PROFILE_NAME = "PSP-1000-660ME-20260728.profile.json"


def c_define_int(name):
    text = (HERE / "main.c").read_text(encoding="utf-8")
    match = re.search(rf"#define\s+{name}\s+([^\n]+)", text)
    if not match:
        raise AssertionError(f"missing C define {name}")
    token = match.group(1).strip().removesuffix("u").removesuffix("U")
    return int(token, 0)


def c_layout_contract():
    text = (HERE / "main.c").read_text(encoding="utf-8")
    magic_match = re.search(r"const unsigned char magic\[8\]\s*=\s*\{([^}]+)\}", text)
    if not magic_match:
        raise AssertionError("missing C magic initializer")
    magic = "".join(re.findall(r"'([^'])'", magic_match.group(1))).encode("ascii")
    row_match = re.search(r"typedef struct Cache1bBfcRow \{(.*?)\}\s*Cache1bBfcRow;", text, re.S)
    record_match = re.search(r"typedef struct Cache1bBfcRecord \{(.*?)\}\s*Cache1bBfcRecord;", text, re.S)
    if not row_match or not record_match:
        raise AssertionError("missing C row or record struct")
    row_body = row_match.group(1)
    scalar_fields = re.findall(r"uint32_t\s+\w+\s*;", row_body)
    array_fields = re.findall(r"uint32_t\s+\w+\[LINE_WORD_COUNT\]\s*;", row_body)
    row_size = 4 * (len(scalar_fields) + len(array_fields) * c_define_int("LINE_WORD_COUNT"))
    record_prefix = record_match.group(1).split("Cache1bBfcRow rows")[0]
    header_size = 8
    header_size += 4 * len(re.findall(r"(?:uint32_t|int32_t)\s+\w+\s*;", record_prefix))
    header_size += 64 * len(re.findall(r"unsigned char\s+\w+\[64\]\s*;", record_prefix))
    row_count = c_define_int("REPEAT_COUNT")
    return {
        "magic": magic,
        "end_magic": c_define_int("RECORD_END_MAGIC"),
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


def make_tag(phys, valid=True):
    value = (phys >> 13) & NORMALIZE.TAG_ADDR_MASK
    if valid:
        value |= NORMALIZE.TAG_VALID_BIT
    return value


def row_values(ordinal):
    data_cached = 0x88200000
    a = data_cached + 0x0A00
    b = data_cached + 0x2A00
    au = 0xA0000000 | (a & 0x1FFFFFFF)
    bu = 0xA0000000 | (b & 0x1FFFFFFF)
    tag_a = make_tag(a)
    tag_b = make_tag(b)
    scalars = [
        ordinal, ordinal, 64, 0x0A00, 0xBFC00A40, 0xBFC00A00, 0xBFC00A40,
        a, au, b, bu, 0x2000, 1, 0, 1, 0, 0,
        0, 0, 0, 0, tag_a, tag_b, tag_a, tag_b, 0, 0,
        0x00088601, 0x90000020, 0, 0x00088601, 0x90000020, 0,
        NORMALIZE.EXPECTED_PRECONDITION_FLAGS, NORMALIZE.EXPECTED_RUNTIME_FLAGS, 0,
    ]
    seed_bfc = pattern(0xBFC10000, ordinal, 0xA0)
    guard_bfc = pattern(0xBFC20000, ordinal, 0xA4)
    seed_a = pattern(0x11110000, ordinal, 0xA0)
    seed_b = pattern(0x22220000, ordinal, 0xB0)
    dirty_a = pattern(0x33330000, ordinal, 0xA0)
    dirty_b = pattern(0x44440000, ordinal, 0xB0)
    lines = [
        seed_bfc, guard_bfc, seed_a, seed_b, dirty_a, dirty_b,
        seed_bfc, guard_bfc, seed_a, seed_b, seed_bfc, guard_bfc,
        seed_a, seed_b, dirty_a, dirty_b, dirty_a, dirty_b,
    ]
    for line in lines:
        scalars.extend(line)
    assert len(scalars) == 324
    return scalars


def make_record(mutator=None):
    parts = [NORMALIZE.HEADER.pack(
        C_LAYOUT["magic"], 1, BUILD.PAYLOAD_VERSION_NUMBER, digest("a"), digest("b"), digest("c"),
        0x04064A80, BUILD.REPEATS, BUILD.ROW_COUNT, BUILD.ROW_COUNT, 0,
        0x88200000, 0x88210000, 0x88200000, 0xA8200000,
        0xBFC00A00, 0xBFC00A40, 0x88100100, 0x88100400, 0, 0, 0)]
    for ordinal in range(BUILD.ROW_COUNT):
        row = row_values(ordinal)
        if mutator is not None:
            mutator(ordinal, row)
        parts.append(NORMALIZE.ROW.pack(*row))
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
    assert parsed["anomalies"] == []
    assert parsed["rows"][0]["classification"] == "bfc_physical_miss_no_fill_no_peer_alias"


def test_malformed_rejections():
    expect_failure("bfc-target", make_record(lambda i, r: r.__setitem__(4, 0xBFC00A44) if i == 0 else None), "BFC operand")
    expect_failure("alias", make_record(lambda i, r: r.__setitem__(8, 0x88200A00) if i == 0 else None), "uncached aliases")
    expect_failure("flags", make_record(lambda i, r: r.__setitem__(34, 0x20) if i == 0 else None), "runtime guard")
    def foreign_initial(i, r):
        if i == 0:
            r[17] = make_tag(0xBFC00A00)
            r[19] = NORMALIZE.tag_phys(r[17])
    expect_failure("foreign-initial", make_record(foreign_initial), "foreign valid tag")
    expect_failure("pre-target", make_record(lambda i, r: r.__setitem__(21, make_tag(0x08810A00)) if i == 0 else None), "pre-target tags")
    expect_failure("interrupt", make_record(lambda i, r: r.__setitem__(13, 1) if i == 0 else None), "interrupt latch")
    expect_failure("tail", make_record()[:-4] + b"BAD!", "record tail")
    bad_manifest = manifest()
    bad_manifest["row_count"] = 1
    expect_failure("manifest", make_record(), "manifest row_count mismatch", bad_manifest)


def test_anomalies_are_explicit():
    def mutate_bfc(_i, row):
        start = SCALAR_COUNT + NORMALIZE.LINES.index("after_bfc") * LINE_WORD_COUNT
        row[start] ^= 1
    parsed = NORMALIZE.parse_record(make_record(mutate_bfc), manifest())
    assert any(item["kind"] == "after_bfc_changed" for item in parsed["anomalies"])

    def mutate_cached(_i, row):
        start = SCALAR_COUNT + NORMALIZE.LINES.index("cached_final_a") * LINE_WORD_COUNT
        row[start] ^= 1
    parsed = NORMALIZE.parse_record(make_record(mutate_cached), manifest())
    assert any(item["kind"] == "owned_cached_lines_not_retained_dirty" for item in parsed["anomalies"])


def test_static_contract_helpers():
    assert NORMALIZE.MAGIC == C_LAYOUT["magic"] == b"PSPBFC01"
    assert NORMALIZE.END_MAGIC == C_LAYOUT["end_magic"] == 0x31424643
    assert NORMALIZE.HEADER.size == C_LAYOUT["header_size"] == 272
    assert BUILD.ROW_SIZE_BYTES == NORMALIZE.ROW.size == C_LAYOUT["row_size"] == 1296
    assert BUILD.ROW_COUNT == C_LAYOUT["row_count"] == 2
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE == C_LAYOUT["record_size"] == 2872
    observation = (
        (0x400C6000,) + (0,) * 20 + (0xAD0C006C,) +
        (0x400D6800,) + (0,) * 20 + (0xAD0D0070,) +
        (0x70020024,) + (0,) * 20 + (0xAD020074,)
    )
    good_words = (
        0x70020024, 0x70000026, 0x4008E000, 0x4009E800,
        0xBD900000, 0xBD900000, 0xBD900000, 0x4080E000, 0x4080E800,
        INSPECT.LOAD_BFC_OPERAND_WORD,
        *observation,
        INSPECT.CACHE1B_TARGET_WORD, 0xBD900000, INSPECT.CACHE1B_CLEANUP_WORD,
        INSPECT.CACHE1B_CLEANUP_WORD, INSPECT.CACHE1B_CLEANUP_WORD,
        0x408EE000, 0x408FE800, 0x70020026, 0x03200008, 0x00000000,
    )
    try:
        INSPECT.validate_leaf_words(good_words)
    except INSPECT.InspectionError as error:
        raise AssertionError(f"minimal leaf helper tuple was rejected: {error}") from error
    bad_words = list(good_words)
    bad_words[10] = 0xBC9AFFC0
    try:
        INSPECT.validate_leaf_words(tuple(bad_words))
    except INSPECT.InspectionError:
        pass
    else:
        raise AssertionError("mutated target selector was accepted")


def profile_path():
    candidates = []
    for parent in (HERE, *HERE.parents):
        candidates.append(parent / "docs/hardware-results" / PROFILE_NAME)
        candidates.append(parent / "psprecomp/docs/hardware-results" / PROFILE_NAME)
    for candidate in candidates:
        if candidate.exists():
            return candidate
    return None


def source_paths(profile):
    return [
        HERE / "main.c", HERE / "cache1b_bfc_sequences.S", HERE / "exports.exp",
        HERE / "Makefile", HERE / "generate_build_id.py", HERE / "inspect_cache1b_bfc_probe.py",
        HERE / "normalize_cache1b_bfc_probe.py", HERE / "test_cache1b_bfc_probe.py", HERE / "README.md",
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
            pathlib.Path("main.c"), pathlib.Path("cache1b_bfc_sequences.S"), pathlib.Path("exports.exp"),
            pathlib.Path("Makefile"), pathlib.Path("generate_build_id.py"), pathlib.Path("inspect_cache1b_bfc_probe.py"),
            pathlib.Path("normalize_cache1b_bfc_probe.py"), pathlib.Path("test_cache1b_bfc_probe.py"), pathlib.Path("README.md"),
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
        "elf": HERE / "psprecomp_cache1b_bfc.elf",
        "prx": HERE / "psprecomp_cache1b_bfc.prx",
        "manifest": HERE / "psprecomp_cache1b_bfc.manifest.json",
    }


def built_artifacts_available():
    return all(path.exists() for path in artifact_paths().values())


def expect_inspect_failure(label, profile, sources, **kwargs):
    paths = artifact_paths()
    try:
        INSPECT.inspect(kwargs.get("elf", paths["elf"]), kwargs.get("prx", paths["prx"]),
                        kwargs.get("manifest", paths["manifest"]), profile, sources)
    except Exception as error:
        return str(error)
    raise AssertionError(f"{label}: static inspection unexpectedly succeeded")


def test_static_inspector_if_built():
    if not built_artifacts_available():
        return
    profile = profile_path()
    if profile is None:
        raise AssertionError("built artifacts are present but trace profile is unavailable")
    sources = source_paths(profile)
    paths = artifact_paths()
    inspected = INSPECT.inspect(paths["elf"], paths["prx"], paths["manifest"], profile, sources)
    assert inspected["critical_leaf"]["target_word"] == "0xBC9BFFC0"
    manifest_data = json.loads(paths["manifest"].read_text(encoding="utf-8"))
    manifest_data["row_count"] = 99
    mutated = HERE / "_mutated_manifest_row_count.json"
    mutated.write_text(json.dumps(manifest_data, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    assert "row_count" in expect_inspect_failure("manifest-row-count", profile, sources, manifest=mutated)


def main():
    test_valid_record()
    test_malformed_rejections()
    test_anomalies_are_explicit()
    test_static_contract_helpers()
    test_source_digest_is_logical_path_order_invariant()
    test_static_inspector_if_built()
    print("cache1b BFC host fixtures passed")


if __name__ == "__main__":
    main()
