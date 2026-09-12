#!/usr/bin/env python3
import importlib.util
import pathlib
import re
import struct

HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent
PROFILE_NAME = "PSP-1000-660ME-20260728.profile.json"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


BUILD = load("build", HERE / "generate_build_id.py")
NORMALIZE = load("normalize", HERE / "normalize_cp0_status_pending_timer_probe.py")
INSPECT = load("inspect", HERE / "inspect_cp0_status_pending_timer_probe.py")
HEADER = NORMALIZE.HEADER
ROW = NORMALIZE.ROW
TAIL = NORMALIZE.TAIL


def digest(ch):
    return (ch * 64).encode("ascii")


def header_words(**overrides):
    names = [
        "row_count", "completed_rows", "fatal_stage", "completed_phase", "entry_irq", "entry_status",
        "entry_cause", "entry_compare", "entry_count0", "entry_count1", "preflight_count_delta",
        "pre_mutation_count", "orig_delta_pre", "temp_compare", "poll_iterations", "poll_elapsed_count",
        "first_pending_count", "first_pending_cause", "last_poll_count", "last_poll_cause",
        "post_status_restore_status", "post_status_restore_cause", "post_status_restore_count",
        "post_compare_restore_status", "post_compare_restore_cause", "post_compare_restore_count",
        "post_compare_restore_compare", "post_compare_restore_delta", "final_irq", "final_status",
        "final_cause", "final_count", "final_compare", "temp_delta", "poll_after_deadline_delta",
        "poll_iteration_max", "preflight_count_sample_max", "orig_min_delta", "cause_ip_mask", "cause_ip7",
        "reboot_status_mask",
    ] + [f"reserved_{index}" for index in range(39)]
    values = {name: 0 for name in names}
    values.update({
        "row_count": BUILD.ROW_COUNT,
        "completed_rows": BUILD.ROW_COUNT,
        "completed_phase": 100,
        "entry_irq": 1,
        "entry_status": 0x00088600,
        "entry_cause": 0,
        "entry_compare": 0x22000000,
        "entry_count0": 0x01000000,
        "entry_count1": 0x01000001,
        "preflight_count_delta": 1,
        "pre_mutation_count": 0x01000100,
        "orig_delta_pre": 0x20FFFE00,
        "temp_compare": 0x01020100,
        "poll_iterations": 8,
        "poll_elapsed_count": BUILD.TEMP_DELTA,
        "first_pending_count": 0x01020100,
        "first_pending_cause": BUILD.CAUSE_IP7,
        "last_poll_count": 0x01020100,
        "last_poll_cause": BUILD.CAUSE_IP7,
        "post_status_restore_status": 0x00088600,
        "post_status_restore_cause": BUILD.CAUSE_IP7,
        "post_status_restore_count": 0x01020200,
        "post_compare_restore_status": 0x00088600,
        "post_compare_restore_cause": 0,
        "post_compare_restore_count": 0x01020300,
        "post_compare_restore_compare": 0x22000000,
        "post_compare_restore_delta": 0x20FFFd00,
        "final_irq": 1,
        "final_status": 0x00088600,
        "final_cause": 0,
        "final_count": 0x01020400,
        "final_compare": 0x22000000,
        "temp_delta": BUILD.TEMP_DELTA,
        "poll_after_deadline_delta": BUILD.POLL_AFTER_DEADLINE_DELTA,
        "poll_iteration_max": BUILD.POLL_ITERATION_MAX,
        "preflight_count_sample_max": BUILD.PREFLIGHT_COUNT_SAMPLE_MAX,
        "orig_min_delta": BUILD.ORIG_MIN_DELTA,
        "cause_ip_mask": BUILD.CAUSE_IP_MASK,
        "cause_ip7": BUILD.CAUSE_IP7,
        "reboot_status_mask": BUILD.REBOOT_STATUS_MASK,
    })
    values.update(overrides)
    return [values[name] & 0xFFFFFFFF for name in names]


def row(form_id, count_base=0x01020100):
    status = 0x00088600
    if form_id == 1:
        requested = status & BUILD.REBOOT_STATUS_MASK
    elif form_id == 2:
        requested = (status & 0xFFFF00FF) | 0x00000400
    elif form_id == 3:
        requested = status | 0x00008000
    else:
        requested = status
    return ROW.pack(
        form_id, 0, status, BUILD.CAUSE_IP7, count_base, 0,
        requested, requested, BUILD.CAUSE_IP7, count_base + 1,
        requested, BUILD.CAUSE_IP7, count_base + 8, 0, 0, 0,
    )


def make_record(**overrides):
    words = header_words(**overrides)
    header = HEADER.pack(
        b"PSPC0PT1", 1, BUILD.PAYLOAD_VERSION_NUMBER, 1,
        digest("a"), digest("b"), digest("c"), 0x1234, *words,
    )
    rows = b"".join(row(index + 1, 0x01020100 + 0x100 * index) for index in range(BUILD.ROW_COUNT))
    return header + rows + TAIL.pack(BUILD.RECORD_SIZE_BYTES, 0x30505443)


def expect_length_failure(label, data, text):
    try:
        NORMALIZE.parse(data)
    except ValueError as error:
        if text not in str(error):
            raise AssertionError(f"{label}: expected {text!r}, got {error!s}") from error
        return
    raise AssertionError(f"{label}: normalization unexpectedly succeeded")


def test_valid_fixture_is_lossless_and_timer_observation_bounded():
    data = make_record()
    parsed = NORMALIZE.parse(data)
    assert parsed["raw_record_sha256"]
    assert parsed["raw_record_hex"] == data.hex()
    assert parsed["record_size_bytes"] == BUILD.RECORD_SIZE_BYTES
    assert parsed["record"]["validation_flags"] == "0x00000000"
    assert parsed["record"]["future_compare_event_observed"] is True
    assert parsed["record"]["first_pending_elapsed"] == f"0x{BUILD.TEMP_DELTA:08X}"
    assert [r["name"] for r in parsed["rows"]] == [
        "reboot_noop_mtc0_a0_status",
        "interruptman_init_im_0400",
        "interruptman_enable_im_8000",
    ]


def test_normalizer_does_not_manufacture_future_timer_event():
    data = make_record(first_pending_count=0x010200FF, poll_elapsed_count=BUILD.TEMP_DELTA - 1)
    parsed = NORMALIZE.parse(data)
    assert parsed["record"]["first_pending_cause_bits"]["ip7"] is True
    assert parsed["record"]["future_compare_event_observed"] is False


def test_validation_flags_do_not_require_fatal_overwrite_for_decode():
    data = make_record(fatal_stage=20, reserved_0=0x00000068)
    parsed = NORMALIZE.parse(data)
    assert parsed["record"]["fatal_stage"] == 20
    assert parsed["record"]["fatal_name"] == "poll_timeout"
    assert parsed["record"]["validation_flags"] == "0x00000068"
    assert "final_irq_restore_mismatch" in parsed["record"]["validation_flag_names"]
    assert "final_compare_restore_mismatch" in parsed["record"]["validation_flag_names"]


def test_exact_size_structural_errors_preserve_raw_decode():
    identity = b"BAD" + make_record()[3:]
    parsed = NORMALIZE.parse(identity)
    assert parsed["raw_record_hex"] == identity.hex()
    assert "record magic mismatch" in parsed["structural_errors"]
    tail = make_record()[:-4] + struct.pack("<I", 0)
    parsed = NORMALIZE.parse(tail)
    assert parsed["raw_record_hex"] == tail.hex()
    assert "end_magic tail mismatch" in parsed["structural_errors"]
    bad_constant = make_record(temp_delta=0)
    parsed = NORMALIZE.parse(bad_constant)
    assert parsed["raw_record_hex"] == bad_constant.hex()
    assert "constant temp_delta mismatch" in parsed["structural_errors"]
    expect_length_failure("short", make_record()[:-1], "record size")


def test_c_contract_no_tail_repair_and_no_fatal_overwrite():
    source = (HERE / "main.c").read_text(encoding="utf-8")
    assert "host0:/psprecomp_cp0_status_pending_timer_v1.bin" in source
    assert "record.reserved[0] = validation_flags;" in source
    assert "if (record.fatal_stage == 0u && validation_fatal != 0u)" in source
    write_body = source.split("static int write_record_file(void)", 1)[1].split("int module_start", 1)[0]
    assert "record.record_size = sizeof(record);" not in write_body
    assert "record.end_magic =" not in write_body


def test_source_claims_and_constants():
    asm = (HERE / "status_pending_timer_sequence.S").read_text(encoding="utf-8")
    readme = (HERE / "README.md").read_text(encoding="utf-8")
    normalizer = (HERE / "normalize_cp0_status_pending_timer_probe.py").read_text(encoding="utf-8")
    assert "observed_status_4nop" not in (HERE / "main.c").read_text(encoding="utf-8")
    assert "ROW_OBSERVED_STATUS_4" not in asm
    assert "later row samples are not 4-NOP" in normalizer
    assert "It never writes Count" in readme
    assert BUILD.REBOOT_STATUS_MASK == 0xFFBFFFF9
    assert (0x00088600 & BUILD.REBOOT_STATUS_MASK) == 0x00088600
    assert BUILD.POLL_ITERATION_MAX == 0x00010000
    assert BUILD.PREFLIGHT_COUNT_SAMPLE_MAX == 0x00010000


def test_critical_leaf_if_pinned():
    words = list(BUILD.sequence_words())
    if not words:
        return
    for word in (0x40846000, 0x40876000, 0x408E6000):
        positions = [index for index, value in enumerate(words) if value == word]
        assert len(positions) == 1
        assert words[positions[0] + 1] == 0x400C6000
    assert words.count(0x40975800) == 1  # mtc0 s7,Compare temp
    assert words.count(0x40935800) == 1  # mtc0 s3,Compare restore
    assert words.count(0x40916000) == 1  # mtc0 s1,Status restore
    assert words.count(0x40915800) == 0  # no Count-like typo for restore
    status_restore = words.index(0x40916000)
    compare_restore = words.index(0x40935800)
    assert status_restore < compare_restore
    assert words[status_restore + 1:status_restore + 5] == [0, 0, 0, 0]
    assert words[compare_restore + 1:compare_restore + 5] == [0, 0, 0, 0]


def profile_path():
    for base in (HERE, pathlib.Path.cwd().resolve(), *HERE.parents):
        for candidate in [base / "docs/hardware-results" / PROFILE_NAME, base / "psprecomp/docs/hardware-results" / PROFILE_NAME]:
            if candidate.exists():
                return candidate
    return None


def source_paths(profile):
    names = [
        "main.c", "status_pending_timer_sequence.S", "exports.exp", "Makefile",
        "generate_build_id.py", "inspect_cp0_status_pending_timer_probe.py",
        "normalize_cp0_status_pending_timer_probe.py", "test_cp0_status_pending_timer_probe.py", "README.md",
    ]
    return [HERE / name for name in names] + [HERE.parent / "llsc_local" / "inspect_llsc_probe.py", profile]


def artifact_paths():
    return {
        "elf": HERE / "psprecomp_cp0_status_pending_timer.elf",
        "prx": HERE / "psprecomp_cp0_status_pending_timer.prx",
        "manifest": HERE / "psprecomp_cp0_status_pending_timer.manifest.json",
    }


def test_static_inspector_if_built_and_pinned():
    if not BUILD.sequence_words():
        return
    paths = artifact_paths()
    if not all(path.exists() for path in paths.values()):
        return
    profile = profile_path()
    if profile is None:
        raise AssertionError("built artifacts require profile")
    result = INSPECT.inspect(paths["elf"], paths["prx"], paths["manifest"], profile, source_paths(profile))
    assert result["critical_leaf"]["word_count"] == len(BUILD.sequence_words())
    assert result["instruction_policy"]["mtc0_count"] == 0
    assert result["instruction_policy"]["mtc0_compare"] == 2
    assert result["status_observation_spacing"]["reboot_noop"]["first_read_index"] == result["status_observation_spacing"]["reboot_noop"]["mtc0_index"] + 1


def test_dimensions():
    assert BUILD.ROW_COUNT == 3
    assert BUILD.ROW_SIZE_BYTES == ROW.size == 64
    assert BUILD.RECORD_SIZE_BYTES == NORMALIZE.EXPECTED_SIZE == 736
    assert NORMALIZE.HEADER.size == 536


def test_source_hygiene():
    profile = profile_path() or pathlib.Path(PROFILE_NAME)
    for path in source_paths(profile)[:-1]:
        data = path.read_bytes()
        assert not data.startswith(b"\xef\xbb\xbf"), f"BOM in {path.name}"
        assert b"\r" not in data, f"CRLF in {path.name}"
        assert data.endswith(b"\n"), f"missing final LF in {path.name}"
    makefile = (HERE / "Makefile").read_bytes()
    assert b"\\t" not in makefile
    assert b"\t" in makefile


if __name__ == "__main__":
    test_valid_fixture_is_lossless_and_timer_observation_bounded()
    test_normalizer_does_not_manufacture_future_timer_event()
    test_validation_flags_do_not_require_fatal_overwrite_for_decode()
    test_exact_size_structural_errors_preserve_raw_decode()
    test_c_contract_no_tail_repair_and_no_fatal_overwrite()
    test_source_claims_and_constants()
    test_critical_leaf_if_pinned()
    test_static_inspector_if_built_and_pinned()
    test_dimensions()
    test_source_hygiene()
    print("CP0 Status pending-timer host tests passed")
