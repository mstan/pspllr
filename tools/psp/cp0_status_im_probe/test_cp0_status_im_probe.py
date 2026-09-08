#!/usr/bin/env python3
import importlib.util
import json
import pathlib
import re
import struct
import tempfile

HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent

def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

BUILD = load("build", HERE / "generate_build_id.py")
NORMALIZE = load("normalize", HERE / "normalize_cp0_status_im_probe.py")
INSPECT = load("inspect", HERE / "inspect_cp0_status_im_probe.py")
HEADER = NORMALIZE.HEADER
ROW = NORMALIZE.ROW
TAIL = NORMALIZE.TAIL
PROFILE_NAME = "PSP-1000-660ME-20260728.profile.json"

def digest(ch): return (ch * 64).encode("ascii")

def row_values(ordinal, entry=0x00088601, cause=0x10000000, irq=1):
    delay = 0 if ordinal < 2 else 4
    repeat = ordinal & 1
    non_im = entry & 0xFFFF00FF
    prepared = non_im
    init = non_im | 0x00000400
    enabled = init | 0x00008000
    return [
        delay, repeat, ordinal, entry, cause, irq,
        entry, cause, 0, prepared, prepared, cause,
        prepared, cause, 0, init, init, cause,
        init, cause, 0, enabled, enabled, cause,
        entry, cause, 0, 0,
    ]

def make_record(mutator=None):
    entry = 0x00088601
    cause = 0x10000000
    irq = 1
    header = HEADER.pack(
        b"PSPC0IM1", 1, BUILD.PAYLOAD_VERSION_NUMBER, digest("a"), digest("b"), digest("c"),
        0x04065000, BUILD.ROW_COUNT, BUILD.ROW_COUNT, 0, irq, entry, cause, irq, entry, cause,
    )
    rows = []
    for i in range(BUILD.ROW_COUNT):
        values = row_values(i, entry, cause, irq)
        if mutator:
            mutator(i, values)
        rows.append(ROW.pack(*values))
    return header + b"".join(rows) + TAIL.pack(BUILD.RECORD_SIZE_BYTES, 0x30494D53)

def expect_failure(label, data, text):
    try:
        NORMALIZE.parse(data)
    except NORMALIZE.StatusImError as error:
        if text not in str(error):
            raise AssertionError(f"{label}: expected {text!r}, got {error!s}") from error
        return
    raise AssertionError(f"{label}: normalization unexpectedly succeeded")

def test_valid_fixture():
    parsed = NORMALIZE.parse(make_record())
    assert parsed["entry_status"] == "0x00088601"
    assert parsed["final_status"] == "0x00088601"
    assert parsed["row_count"] == 4
    assert [row["observation_delay_nops"] for row in parsed["rows"]] == [0, 0, 4, 4]
    for row in parsed["rows"]:
        assert row["prepare_observed_status"] == "0x00080001"
        assert row["init_observed_status"] == "0x00080401"
        assert row["enable_observed_status"] == "0x00088401"
        assert row["observed"]["prepare_im_zero"]
        assert row["observed"]["init_im_0400"]
        assert row["observed"]["enable_im_8400"]

def test_observed_im_outcomes_are_not_structural_rejections():
    parsed = NORMALIZE.parse(make_record(lambda i, v: v.__setitem__(10, v[10] | 0x100) if i == 0 else None))
    assert not parsed["rows"][0]["observed"]["prepare_im_zero"]
    parsed = NORMALIZE.parse(make_record(lambda i, v: v.__setitem__(16, v[16] | 0x100) if i == 0 else None))
    assert not parsed["rows"][0]["observed"]["init_im_0400"]
    parsed = NORMALIZE.parse(make_record(lambda i, v: v.__setitem__(22, v[22] & ~0x8000) if i == 0 else None))
    assert not parsed["rows"][0]["observed"]["enable_im_8400"]

def test_rejections_are_specific():
    expect_failure("identity", b"BAD" + make_record()[3:], "record identity")
    expect_failure("non-im-request", make_record(lambda i, v: v.__setitem__(15, v[15] | 2) if i == 0 else None), "init request mismatch")
    expect_failure("restore", make_record(lambda i, v: v.__setitem__(24, 0) if i == 0 else None), "restore")
    expect_failure("irq", make_record(lambda i, v: v.__setitem__(8, 1) if i == 0 else None), "disabled")

def test_c_producer_contract_literals():
    source = (HERE / "main.c").read_text(encoding="utf-8")
    magic_match = re.search(r"static const unsigned char magic\[8\] = \{([^}]+)\};", source)
    assert magic_match is not None
    magic = bytes(ord(match.group(1)) for match in re.finditer(r"'(.?)'", magic_match.group(1)))
    assert magic == b"PSPC0IM1"
    assert "host0:/psprecomp_cp0_status_im_v1.bin" in source
    assert re.search(r"RECORD_END_MAGIC = 0x30494D53u", source)
    assert "record.record_size = sizeof(record);" in source
    assert "record.end_magic = RECORD_END_MAGIC;" in source

def test_critical_leaf_readback_spacing():
    words = list(BUILD.sequence_words())
    cases = [
        (0x40886000, 0xAD6C0028, 0xAD680024),
        (0x40876000, 0xAD6C0040, 0xAD67003C),
        (0x408E6000, 0xAD6C0058, 0xAD6E0054),
    ]
    for mtc0_word, observed_store, requested_store in cases:
        positions = [index for index, word in enumerate(words) if word == mtc0_word]
        assert len(positions) == BUILD.ROW_COUNT
        for ordinal, position in enumerate(positions):
            delay = 0 if ordinal < 2 else 4
            assert words[position + 1:position + 1 + delay] == [0] * delay
            assert words[position + 1 + delay] == 0x400C6000
            assert words[position + 2 + delay] == observed_store
            assert words[position + 3 + delay] == requested_store

def test_exact_enable_form_and_restore_order():
    words = list(BUILD.sequence_words())
    enable_mfc0 = [index for index, word in enumerate(words) if word == 0x400F6000]
    assert len(enable_mfc0) == BUILD.ROW_COUNT
    for position in enable_mfc0:
        assert words[position:position + 3] == [0x400F6000, 0x01F07025, 0x408E6000]
    status_restores = [index for index, word in enumerate(words) if word == 0x40926000]
    assert len(status_restores) == BUILD.ROW_COUNT
    for position in status_restores:
        assert words[position + 1:position + 5] == [0, 0, 0, 0]
        assert words[position + 5] == 0x400C6000
    mtic_entry = [index for index, word in enumerate(words) if word == 0x70110026]
    assert len(mtic_entry) == 1
    assert mtic_entry[0] > max(status_restores)
    assert words.index(0xAC8C00F0) < mtic_entry[0]
    assert words.index(0xAC8D00F4) < mtic_entry[0]

def test_logical_source_namespace():
    profile = pathlib.Path("docs/hardware-results") / PROFILE_NAME
    assert BUILD.logical_source_name(HERE / "main.c", profile) == "tools/psp/cp0_status_im_probe/main.c"
    assert BUILD.logical_source_name(HERE / "status_im_sequence.S", profile) == "tools/psp/cp0_status_im_probe/status_im_sequence.S"
    assert BUILD.logical_source_name(HERE.parent / "llsc_local" / "inspect_llsc_probe.py", profile) == "tools/psp/llsc_local/inspect_llsc_probe.py"
    assert BUILD.logical_source_name(profile, profile) == f"docs/hardware-results/{PROFILE_NAME}"

def profile_path():
    for base in (HERE, pathlib.Path.cwd().resolve(), *HERE.parents):
        for candidate in [base / "docs/hardware-results" / PROFILE_NAME, base / "psprecomp/docs/hardware-results" / PROFILE_NAME]:
            if candidate.exists(): return candidate
    return None

def source_paths(profile):
    return [HERE / name for name in ["main.c", "status_im_sequence.S", "exports.exp", "Makefile", "generate_build_id.py", "inspect_cp0_status_im_probe.py", "normalize_cp0_status_im_probe.py", "test_cp0_status_im_probe.py", "README.md"]] + [HERE.parent / "llsc_local" / "inspect_llsc_probe.py", profile]

def artifact_paths():
    return {"elf": HERE / "psprecomp_cp0_status_im.elf", "prx": HERE / "psprecomp_cp0_status_im.prx", "manifest": HERE / "psprecomp_cp0_status_im.manifest.json"}

def test_static_inspector_if_built():
    paths = artifact_paths()
    if not all(path.exists() for path in paths.values()): return
    profile = profile_path()
    if profile is None: raise AssertionError("built artifacts require profile")
    sources = source_paths(profile)
    result = INSPECT.inspect(paths["elf"], paths["prx"], paths["manifest"], profile, sources)
    assert result["critical_leaf"]["word_count"] == len(BUILD.sequence_words())
    assert result["instruction_policy"]["forbidden"]

def test_dimensions():
    assert BUILD.ROW_COUNT == 4
    assert BUILD.ROW_SIZE_BYTES == ROW.size == 112
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE == 704

def test_source_hygiene():
    for path in source_paths(profile_path() or pathlib.Path(PROFILE_NAME))[:-2]:
        data = path.read_bytes()
        assert not data.startswith(b"\xef\xbb\xbf"), f"BOM in {path.name}"
        assert b"\r" not in data, f"CRLF in {path.name}"
        assert data.endswith(b"\n"), f"missing final LF in {path.name}"

if __name__ == "__main__":
    test_valid_fixture()
    test_observed_im_outcomes_are_not_structural_rejections()
    test_rejections_are_specific()
    test_c_producer_contract_literals()
    test_critical_leaf_readback_spacing()
    test_exact_enable_form_and_restore_order()
    test_logical_source_namespace()
    test_dimensions()
    test_source_hygiene()
    test_static_inspector_if_built()
    print("CP0 Status IM host tests passed")
