#!/usr/bin/env python3
import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent


def load_build():
    spec = importlib.util.spec_from_file_location("psprecomp_cache1b_bfc_build", HERE / "generate_build_id.py")
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load build id module")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


BUILD = load_build()
MAGIC = b"PSPBFC01"
END_MAGIC = 0x31424643
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 15)
ROW = struct.Struct("<" + "I" * 324)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + BUILD.ROW_COUNT * ROW.size + TAIL.size
CACHE_PHYS_MASK = 0x1FFFFFFF
CACHE_INDEX_MASK = 0x00001FC0
CACHE_LINE_BYTES = 64
CACHE_WAY_DELTA = 0x2000
LINE_WORD_COUNT = 16
BFC_TARGET_LINE = 0xBFC00A00
BFC_TARGET_A0 = 0xBFC00A40
BFC_GUARD_LINE = 0xBFC00A40
EXPECTED_PRECONDITION_FLAGS = 0x7F
EXPECTED_RUNTIME_FLAGS = 0x3F
MAINRAM_START = 0x88000000
MAINRAM_END = 0x8A000000
TAG_VALID_BIT = 0x00100000
TAG_ADDR_MASK = 0x0007FFFF


class NormalizeError(ValueError):
    """The raw CACHE1B BFC probe record is malformed or unqualified."""


def hex32(value: int) -> str:
    return f"0x{value:08X}"


def ascii_digest(raw: bytes, name: str) -> str:
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise NormalizeError(f"{name} is not ASCII") from error
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        raise NormalizeError(f"{name} is not lowercase SHA-256 hex")
    return text


def same_physical(a: int, b: int) -> bool:
    return (a & CACHE_PHYS_MASK) == (b & CACHE_PHYS_MASK)


def line_equal(left, right) -> bool:
    return tuple(left) == tuple(right)


def line_hex(words):
    return [hex32(value) for value in words]


def line_base(address: int) -> int:
    return address & 0xFFFFFFC0


def tag_phys(tag: int) -> int:
    return ((tag & TAG_ADDR_MASK) << 13) & 0xFFFFFFFF


def tag_line(tag: int, cache_index: int) -> int:
    return tag_phys(tag) | (cache_index & 0x1FC0)


def tag_valid(tag: int) -> bool:
    return (tag & TAG_VALID_BIT) != 0


def tag_is_allowed_initial(tag: int) -> bool:
    if not tag_valid(tag):
        return True
    phys = tag_phys(tag)
    return MAINRAM_START <= phys < MAINRAM_END


SCALARS = (
    "repeat_index", "execution_ordinal", "line_bytes", "cache_index",
    "bfc_operand_a0", "bfc_line_uncached", "bfc_guard_uncached",
    "a_cached", "a_uncached", "b_cached", "b_uncached",
    "expected_way_delta", "entry_interrupt", "disabled_interrupt",
    "restored_interrupt", "taglo_before", "taghi_before", "initial_taglo",
    "initial_taghi", "initial_taglo_phys", "initial_taghi_phys",
    "pre_target_taglo", "pre_target_taghi", "after_target_taglo",
    "after_target_taghi", "after_cleanup_taglo", "after_cleanup_taghi",
    "first_status_before", "first_cause_before", "first_interrupt_before",
    "first_status_after", "first_cause_after", "first_interrupt_after",
    "precondition_flags", "runtime_guard_flags", "fatal_stage",
)
LINES = (
    "seed_bfc", "guard_bfc", "seed_a", "seed_b", "dirty_a", "dirty_b",
    "before_bfc", "before_guard_bfc", "before_a", "before_b",
    "after_bfc", "after_guard_bfc", "after_a", "after_b",
    "cached_final_a", "cached_final_b", "cleanup_a", "cleanup_b",
)


def unpack_row(values):
    row = dict(zip(SCALARS, values[:len(SCALARS)]))
    index = len(SCALARS)
    for name in LINES:
        row[name] = tuple(values[index:index + LINE_WORD_COUNT])
        index += LINE_WORD_COUNT
    if index != len(values):
        raise NormalizeError("row layout has trailing words")
    return row


def expected_pattern(prefix: int, ordinal: int, salt: int) -> tuple[int, ...]:
    return tuple((prefix ^ (ordinal << 8) ^ salt ^ index) & 0xFFFFFFFF for index in range(LINE_WORD_COUNT))


def validate_patterns(row: dict, ordinal: int) -> None:
    expected = {
        "seed_bfc": expected_pattern(0xBFC10000, ordinal, 0xA0),
        "guard_bfc": expected_pattern(0xBFC20000, ordinal, 0xA4),
        "seed_a": expected_pattern(0x11110000, ordinal, 0xA0),
        "seed_b": expected_pattern(0x22220000, ordinal, 0xB0),
        "dirty_a": expected_pattern(0x33330000, ordinal, 0xA0),
        "dirty_b": expected_pattern(0x44440000, ordinal, 0xB0),
    }
    for name, values in expected.items():
        if row[name] != values:
            raise NormalizeError(f"row {ordinal} {name} pattern mismatch")


def parse_record(data: bytes, manifest: dict | None = None) -> dict:
    if len(data) != EXPECTED_SIZE:
        raise NormalizeError(f"record size mismatch: expected {EXPECTED_SIZE}, got {len(data)}")
    header = HEADER.unpack_from(data, 0)
    (magic, schema_version, payload_version, source_digest_raw, sequence_digest_raw,
     trace_digest_raw, module_uid, repeat_count, row_count, completed_rows,
     fatal_stage, data_storage_cached, data_storage_end_cached, data_cached,
     data_uncached, bfc_target_line, bfc_target_a0, critical_leaf_start,
     critical_leaf_end, reserved0, reserved1, reserved2) = header
    if magic != MAGIC:
        raise NormalizeError(f"bad magic {magic!r}")
    if schema_version != 1 or payload_version != BUILD.PAYLOAD_VERSION_NUMBER:
        raise NormalizeError("schema or payload version mismatch")
    if (repeat_count, row_count) != (BUILD.REPEATS, BUILD.ROW_COUNT):
        raise NormalizeError("dimension mismatch")
    if completed_rows != BUILD.ROW_COUNT or fatal_stage != 0:
        raise NormalizeError(f"capture did not complete cleanly: completed={completed_rows} fatal={fatal_stage}")
    if reserved0 or reserved1 or reserved2:
        raise NormalizeError("reserved header words changed")
    if bfc_target_line != BFC_TARGET_LINE or bfc_target_a0 != BFC_TARGET_A0:
        raise NormalizeError("BFC target identity changed")
    if not same_physical(data_cached, data_uncached):
        raise NormalizeError("data buffer K0/K1 aliases disagree")
    if (data_storage_cached & 0xE0000000) != 0x80000000 or (data_cached & 0xE0000000) != 0x80000000:
        raise NormalizeError("data cached addresses are not K0")
    if (data_uncached & 0xE0000000) != 0xA0000000:
        raise NormalizeError("data uncached address is not K1")
    if data_storage_end_cached - data_storage_cached != 65536:
        raise NormalizeError("data storage extent mismatch")
    if data_cached & 0x7FFF:
        raise NormalizeError("data window is not 32 KiB aligned")
    if not (data_storage_cached <= data_cached and data_cached + 0x2A00 + CACHE_LINE_BYTES <= data_storage_end_cached):
        raise NormalizeError("chosen data window is outside owned storage")
    if critical_leaf_end <= critical_leaf_start or critical_leaf_end - critical_leaf_start > 4096:
        raise NormalizeError("critical leaf range is invalid")

    source_digest = ascii_digest(source_digest_raw, "source bundle digest")
    sequence_digest = ascii_digest(sequence_digest_raw, "sequence words digest")
    trace_digest = ascii_digest(trace_digest_raw, "trace profile digest")
    if manifest is not None:
        for key, expected in (
            ("schema", BUILD.SCHEMA),
            ("probe_id", BUILD.PROBE_ID),
            ("payload_version", BUILD.PAYLOAD_VERSION),
            ("row_count", BUILD.ROW_COUNT),
            ("record_size_bytes", EXPECTED_SIZE),
            ("row_size_bytes", ROW.size),
            ("source_bundle_sha256", source_digest),
            ("sequence_words_sha256", sequence_digest),
            ("trace_profile_sha256", trace_digest),
        ):
            if manifest.get(key) != expected:
                raise NormalizeError(f"manifest {key} mismatch")

    rows = []
    anomalies = []
    offset = HEADER.size
    for ordinal in range(BUILD.ROW_COUNT):
        row = unpack_row(ROW.unpack_from(data, offset))
        offset += ROW.size
        if row["repeat_index"] != ordinal or row["execution_ordinal"] != ordinal:
            raise NormalizeError(f"row {ordinal} coordinate mismatch")
        if row["fatal_stage"] != 0:
            raise NormalizeError(f"row {ordinal} fatal stage {row['fatal_stage']}")
        if row["line_bytes"] != CACHE_LINE_BYTES or row["expected_way_delta"] != CACHE_WAY_DELTA:
            raise NormalizeError(f"row {ordinal} cache geometry constants changed")
        if row["cache_index"] != (BFC_TARGET_LINE & CACHE_INDEX_MASK):
            raise NormalizeError(f"row {ordinal} target cache index changed")
        if row["bfc_operand_a0"] != BFC_TARGET_A0 or row["bfc_line_uncached"] != BFC_TARGET_LINE:
            raise NormalizeError(f"row {ordinal} BFC operand changed")
        if row["bfc_guard_uncached"] != BFC_GUARD_LINE:
            raise NormalizeError(f"row {ordinal} BFC guard line changed")
        expected_a = data_cached + 0x0A00
        expected_b = data_cached + 0x2A00
        if (row["a_cached"], row["b_cached"]) != (expected_a, expected_b):
            raise NormalizeError(f"row {ordinal} MainRAM target addresses drifted")
        if not same_physical(row["a_cached"], row["a_uncached"]) or not same_physical(row["b_cached"], row["b_uncached"]):
            raise NormalizeError(f"row {ordinal} MainRAM cached/uncached aliases disagree")
        if (row["a_uncached"] & 0xE0000000) != 0xA0000000 or (row["b_uncached"] & 0xE0000000) != 0xA0000000:
            raise NormalizeError(f"row {ordinal} MainRAM uncached aliases are not K1")
        if ((row["a_cached"] ^ row["b_cached"]) & CACHE_INDEX_MASK) != 0:
            raise NormalizeError(f"row {ordinal} A/B do not share target set")
        if (row["a_cached"] & CACHE_INDEX_MASK) != (BFC_TARGET_LINE & CACHE_INDEX_MASK):
            raise NormalizeError(f"row {ordinal} A/B are not in BFC target set")
        validate_patterns(row, ordinal)
        if row["precondition_flags"] != EXPECTED_PRECONDITION_FLAGS:
            raise NormalizeError(f"row {ordinal} precondition flags mismatch")
        if row["runtime_guard_flags"] != EXPECTED_RUNTIME_FLAGS:
            raise NormalizeError(f"row {ordinal} runtime guard flags mismatch")
        if row["entry_interrupt"] not in (0, 1) or row["disabled_interrupt"] != 0:
            raise NormalizeError(f"row {ordinal} interrupt latch was not suspended")
        if row["restored_interrupt"] != row["entry_interrupt"]:
            raise NormalizeError(f"row {ordinal} interrupt latch did not restore")
        if (row["first_status_before"], row["first_cause_before"], row["first_interrupt_before"]) != (
                row["first_status_after"], row["first_cause_after"], row["first_interrupt_after"]):
            raise NormalizeError(f"row {ordinal} Status/Cause/interrupt changed across CACHE1B")
        if row["first_interrupt_before"] != 0 or row["first_interrupt_after"] != 0:
            raise NormalizeError(f"row {ordinal} target CACHE1B did not run suspended")
        if row["initial_taglo_phys"] != tag_phys(row["initial_taglo"]) or row["initial_taghi_phys"] != tag_phys(row["initial_taghi"]):
            raise NormalizeError(f"row {ordinal} initial tag physical decode mismatch")
        if not tag_is_allowed_initial(row["initial_taglo"]) or not tag_is_allowed_initial(row["initial_taghi"]):
            raise NormalizeError(f"row {ordinal} initial tag scan allowed foreign valid tag")

        a_line = line_base(row["a_cached"])
        b_line = line_base(row["b_cached"])
        pre_phys = {tag_line(row["pre_target_taglo"], row["cache_index"]),
                    tag_line(row["pre_target_taghi"], row["cache_index"])}
        if pre_phys != {a_line, b_line}:
            raise NormalizeError(f"row {ordinal} pre-target tags are not owned A/B")
        after_phys = {tag_line(row["after_target_taglo"], row["cache_index"]),
                      tag_line(row["after_target_taghi"], row["cache_index"])}
        if after_phys != {a_line, b_line}:
            anomalies.append({"row": ordinal, "kind": "target_set_tags_changed_after_bfc_cache1b"})
        cleanup_phys = {tag_line(row["after_cleanup_taglo"], row["cache_index"]),
                        tag_line(row["after_cleanup_taghi"], row["cache_index"])}

        for name in ("before_bfc", "after_bfc"):
            if not line_equal(row[name], row["seed_bfc"]):
                anomalies.append({"row": ordinal, "kind": f"{name}_changed"})
        for name in ("before_guard_bfc", "after_guard_bfc"):
            if not line_equal(row[name], row["guard_bfc"]):
                anomalies.append({"row": ordinal, "kind": f"{name}_changed"})
        if not line_equal(row["before_a"], row["seed_a"]) or not line_equal(row["before_b"], row["seed_b"]):
            anomalies.append({"row": ordinal, "kind": "owned_backing_precondition_changed"})
        if not line_equal(row["after_a"], row["seed_a"]) or not line_equal(row["after_b"], row["seed_b"]):
            anomalies.append({"row": ordinal, "kind": "owned_backing_changed_by_bfc_cache1b"})
        if not line_equal(row["cached_final_a"], row["dirty_a"]) or not line_equal(row["cached_final_b"], row["dirty_b"]):
            anomalies.append({"row": ordinal, "kind": "owned_cached_lines_not_retained_dirty"})
        if not line_equal(row["cleanup_a"], row["dirty_a"]) or not line_equal(row["cleanup_b"], row["dirty_b"]):
            anomalies.append({"row": ordinal, "kind": "owned_cleanup_missing_writeback"})

        classification = "bfc_physical_miss_no_fill_no_peer_alias"
        if anomalies:
            classification = "unexpected"
        rows.append({
            "ordinal": ordinal,
            "bfc_operand_a0": hex32(row["bfc_operand_a0"]),
            "bfc_effective_line": hex32(row["bfc_line_uncached"]),
            "a_cached": hex32(row["a_cached"]),
            "b_cached": hex32(row["b_cached"]),
            "initial_tags": {
                "taglo": hex32(row["initial_taglo"]),
                "taghi": hex32(row["initial_taghi"]),
                "taglo_phys": hex32(row["initial_taglo_phys"]),
                "taghi_phys": hex32(row["initial_taghi_phys"]),
            },
            "pre_target_tags": {
                "taglo": hex32(row["pre_target_taglo"]),
                "taghi": hex32(row["pre_target_taghi"]),
            },
            "after_target_tags": {
                "taglo": hex32(row["after_target_taglo"]),
                "taghi": hex32(row["after_target_taghi"]),
            },
            "after_cleanup_tag_phys": [hex32(value) for value in sorted(cleanup_phys)],
            "before_bfc": line_hex(row["before_bfc"]),
            "after_bfc": line_hex(row["after_bfc"]),
            "cached_final_a": line_hex(row["cached_final_a"]),
            "cached_final_b": line_hex(row["cached_final_b"]),
            "cleanup_a": line_hex(row["cleanup_a"]),
            "cleanup_b": line_hex(row["cleanup_b"]),
            "classification": classification,
            "entry_interrupt": hex32(row["entry_interrupt"]),
            "restored_interrupt": hex32(row["restored_interrupt"]),
            "status_cause_window": {
                "status": hex32(row["first_status_before"]),
                "cause": hex32(row["first_cause_before"]),
                "interrupt": hex32(row["first_interrupt_before"]),
            },
            "taglo_before": hex32(row["taglo_before"]),
            "taghi_before": hex32(row["taghi_before"]),
        })

    record_size, end_magic = TAIL.unpack_from(data, offset)
    if record_size != EXPECTED_SIZE or end_magic != END_MAGIC:
        raise NormalizeError("record tail mismatch")
    return {
        "probe_id": BUILD.PROBE_ID,
        "schema_version": schema_version,
        "payload_version": payload_version,
        "module_uid": hex32(module_uid & 0xFFFFFFFF),
        "dimensions": {"repeats": BUILD.REPEATS, "row_count": BUILD.ROW_COUNT},
        "data_buffer": {
            "storage_cached": hex32(data_storage_cached),
            "storage_end_cached": hex32(data_storage_end_cached),
            "cached": hex32(data_cached),
            "uncached": hex32(data_uncached),
        },
        "bfc_target": {"line": hex32(bfc_target_line), "a0": hex32(bfc_target_a0)},
        "critical_leaf": {"start": hex32(critical_leaf_start), "end": hex32(critical_leaf_end)},
        "digests": {
            "raw_sha256": hashlib.sha256(data).hexdigest(),
            "source_bundle_sha256": source_digest,
            "sequence_words_sha256": sequence_digest,
            "trace_profile_sha256": trace_digest,
        },
        "anomalies": anomalies,
        "rows": rows,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    manifest = json.loads(args.manifest.read_text()) if args.manifest else None
    parsed = parse_record(args.raw.read_bytes(), manifest)
    text = json.dumps(parsed, indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.write_text(text, encoding="utf-8", newline="\n")
    else:
        print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
