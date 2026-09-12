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
    spec = importlib.util.spec_from_file_location("psprecomp_cache1b_build", HERE / "generate_build_id.py")
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load build id module")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


BUILD = load_build()
MAGIC = b"PSPC1B04"
END_MAGIC = 0x3442575A
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 15)
ROW = struct.Struct("<" + "I" * 354)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + BUILD.ROW_COUNT * ROW.size + TAIL.size
CACHE_PHYS_MASK = 0x1FFFFFFF
CACHE_INDEX_MASK = 0x00001FC0
CACHE_WAY_DELTA = 0x2000
CACHE_LINE_BYTES = 64
LINE_WORD_COUNT = 16
EXPECTED_RUNTIME_FLAGS = 0x1F
EXPECTED_PRECONDITION_BASE = 0x38
STATE_DIRTY_HIT = 0
STATE_CLEAN_HIT = 1
STATE_MISS = 2
STATE_NAMES = {0: "dirty_hit", 1: "clean_hit", 2: "miss"}


class NormalizeError(ValueError):
    """The raw CACHE 0x1B probe record is malformed or unqualified."""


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


def line_equal(a, b) -> bool:
    return list(a) == list(b)


def line_hex(words):
    return [hex32(v) for v in words]


SCALARS = (
    "target_state", "target_offset", "repeat_index", "execution_ordinal",
    "a_cached", "a_uncached", "b_cached", "b_uncached",
    "c_cached", "c_uncached", "operand", "expected_same_index_delta",
    "expected_off_index_delta", "line_bytes", "entry_interrupt",
    "setup_interrupt", "exit_interrupt", "taglo_before", "taghi_before",
    "precondition_flags", "runtime_guard_flags", "fatal_stage",
)
LINES = (
    "seed_a", "seed_b", "seed_c", "dirty_a", "dirty_b", "dirty_c",
    "poison_a", "before_a", "before_b", "before_c", "after_first_a",
    "after_first_b", "after_first_c", "cached_after_poison_a",
    "after_cached_read_a", "after_second_a", "after_second_b",
    "after_second_c", "cached_final_b", "cached_final_c",
)
OBSERVATIONS = (
    "first_status_before", "first_cause_before", "first_interrupt_before",
    "first_status_after", "first_cause_after", "first_interrupt_after",
    "second_status_before", "second_cause_before", "second_interrupt_before",
    "second_status_after", "second_cause_after", "second_interrupt_after",
)


def unpack_row(values):
    row = dict(zip(SCALARS, values[:len(SCALARS)]))
    index = len(SCALARS)
    for name in LINES:
        row[name] = tuple(values[index:index + LINE_WORD_COUNT])
        index += LINE_WORD_COUNT
    for name in OBSERVATIONS:
        row[name] = values[index]
        index += 1
    if index != len(values):
        raise NormalizeError("row layout has trailing words")
    return row



def expected_pattern(prefix: int, ordinal: int, salt: int) -> tuple[int, ...]:
    return tuple((prefix ^ (ordinal << 8) ^ salt ^ index) & 0xFFFFFFFF for index in range(LINE_WORD_COUNT))


def validate_source_patterns(row: dict, ordinal: int) -> None:
    expected = {
        "seed_a": expected_pattern(0x11110000, ordinal, 0xA0),
        "seed_b": expected_pattern(0x22220000, ordinal, 0xB0),
        "seed_c": expected_pattern(0x33330000, ordinal, 0xC0),
        "dirty_a": expected_pattern(0x44440000, ordinal, 0xA0),
        "dirty_b": expected_pattern(0x55550000, ordinal, 0xB0),
        "dirty_c": expected_pattern(0x66660000, ordinal, 0xC0),
        "poison_a": expected_pattern(0x77770000, ordinal, 0xA0),
    }
    for name, values in expected.items():
        if tuple(row[name]) != values:
            raise NormalizeError(f"row {ordinal} {name} pattern mismatch")
def parse_record(data: bytes, manifest: dict | None = None) -> dict:
    if len(data) != EXPECTED_SIZE:
        raise NormalizeError(f"record size mismatch: expected {EXPECTED_SIZE}, got {len(data)}")
    header = HEADER.unpack_from(data, 0)
    (magic, schema_version, payload_version, source_digest_raw, sequence_digest_raw,
     trace_digest_raw, module_uid, target_state_count, target_offset_count,
     repeat_count, row_count, completed_rows, fatal_stage, data_storage_cached,
     data_storage_end_cached, data_cached, data_uncached, critical_leaf_start,
     critical_leaf_end, reserved0, reserved1, reserved2) = header
    if magic != MAGIC:
        raise NormalizeError(f"bad magic {magic!r}")
    if schema_version != 1 or payload_version != BUILD.PAYLOAD_VERSION_NUMBER:
        raise NormalizeError("schema or payload version mismatch")
    observed_counts = (target_state_count, target_offset_count, repeat_count, row_count)
    expected_counts = (len(BUILD.TARGET_STATES), len(BUILD.TARGET_OFFSETS), BUILD.REPEATS, BUILD.ROW_COUNT)
    if observed_counts != expected_counts:
        raise NormalizeError(f"dimension mismatch {observed_counts}")
    if completed_rows != BUILD.ROW_COUNT or fatal_stage != 0:
        raise NormalizeError(f"capture did not complete cleanly: completed={completed_rows} fatal={fatal_stage}")
    if reserved0 or reserved1 or reserved2:
        raise NormalizeError("reserved header words changed")
    if not same_physical(data_cached, data_uncached):
        raise NormalizeError("data buffer K0/K1 aliases disagree")
    if (data_storage_cached & 0xE0000000) != 0x80000000 or (data_cached & 0xE0000000) != 0x80000000:
        raise NormalizeError("data buffer cached addresses are not K0")
    if (data_uncached & 0xE0000000) != 0xA0000000:
        raise NormalizeError("data buffer uncached address is not K1")
    if data_storage_end_cached - data_storage_cached != 32768:
        raise NormalizeError("data storage extent mismatch")
    if data_cached & 0x1FFF:
        raise NormalizeError("data window is not 8 KiB aligned")
    if not (data_storage_cached <= data_cached and data_cached + 0x1000 + CACHE_WAY_DELTA + CACHE_LINE_BYTES <= data_storage_end_cached):
        raise NormalizeError("chosen aligned data window is outside owned storage")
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
    ordinal = 0
    for repeat in range(BUILD.REPEATS):
        for target_offset in BUILD.TARGET_OFFSETS:
            for target_state in BUILD.TARGET_STATES:
                row = unpack_row(ROW.unpack_from(data, offset))
                offset += ROW.size
                expected_coord = {
                    "target_state": target_state,
                    "target_offset": target_offset,
                    "repeat_index": repeat,
                    "execution_ordinal": ordinal,
                }
                for key, expected in expected_coord.items():
                    if row[key] != expected:
                        raise NormalizeError(f"row {ordinal} coordinate {key} expected {expected}, got {row[key]}")
                if row["fatal_stage"] != 0:
                    raise NormalizeError(f"row {ordinal} fatal stage {row['fatal_stage']}")
                a = row["a_cached"]
                b = row["b_cached"]
                c = row["c_cached"]
                au = row["a_uncached"]
                bu = row["b_uncached"]
                cu = row["c_uncached"]
                expected_a = data_cached + 0x1000
                expected_b = expected_a + CACHE_WAY_DELTA
                expected_c = expected_a + 0x80
                if (a, b, c) != (expected_a, expected_b, expected_c):
                    raise NormalizeError(f"row {ordinal} target/control addresses drifted")
                if not (same_physical(a, au) and same_physical(b, bu) and same_physical(c, cu)):
                    raise NormalizeError(f"row {ordinal} cached/uncached aliases disagree")
                if (au & 0xE0000000) != 0xA0000000 or (bu & 0xE0000000) != 0xA0000000 or (cu & 0xE0000000) != 0xA0000000:
                    raise NormalizeError(f"row {ordinal} uncached aliases are not K1")
                if row["operand"] != a + target_offset:
                    raise NormalizeError(f"row {ordinal} operand is not target plus offset")
                if row["expected_same_index_delta"] != CACHE_WAY_DELTA or row["expected_off_index_delta"] != 0x80:
                    raise NormalizeError(f"row {ordinal} relation constants changed")
                if row["line_bytes"] != CACHE_LINE_BYTES:
                    raise NormalizeError(f"row {ordinal} line size changed")
                if ((a ^ b) & CACHE_INDEX_MASK) != 0 or ((a ^ c) & CACHE_INDEX_MASK) == 0:
                    raise NormalizeError(f"row {ordinal} same/off-index controls are wrong")
                if row["runtime_guard_flags"] != EXPECTED_RUNTIME_FLAGS:
                    raise NormalizeError(f"row {ordinal} runtime guard flags mismatch")
                expected_pre = EXPECTED_PRECONDITION_BASE | (1 << target_state)
                if row["precondition_flags"] != expected_pre:
                    raise NormalizeError(f"row {ordinal} precondition flags mismatch")
                validate_source_patterns(row, ordinal)
                latch_fields = ("entry_interrupt", "setup_interrupt", "exit_interrupt",
                                "first_interrupt_before", "first_interrupt_after",
                                "second_interrupt_before", "second_interrupt_after")
                for key in latch_fields:
                    if row[key] != 1:
                        raise NormalizeError(f"row {ordinal} enabled interrupt latch sample {key} was {hex32(row[key])}")
                triplets = (
                    (row["first_status_before"], row["first_cause_before"], row["first_interrupt_before"]),
                    (row["first_status_after"], row["first_cause_after"], row["first_interrupt_after"]),
                    (row["second_status_before"], row["second_cause_before"], row["second_interrupt_before"]),
                    (row["second_status_after"], row["second_cause_after"], row["second_interrupt_after"]),
                )
                if any(sample != triplets[0] for sample in triplets[1:]):
                    raise NormalizeError(f"row {ordinal} Status/Cause/interrupt changed across CACHE windows")

                if target_state == STATE_DIRTY_HIT:
                    expected_before_a = row["seed_a"]
                elif target_state == STATE_CLEAN_HIT:
                    expected_before_a = row["seed_a"]
                else:
                    expected_before_a = row["seed_a"]
                if not line_equal(row["before_a"], expected_before_a):
                    anomalies.append({"row": ordinal, "kind": "target_backing_precondition", "state": STATE_NAMES[target_state]})
                if not line_equal(row["before_b"], row["seed_b"]):
                    anomalies.append({"row": ordinal, "kind": "same_index_dirty_backing_precondition"})
                if not line_equal(row["before_c"], row["seed_c"]):
                    anomalies.append({"row": ordinal, "kind": "off_index_dirty_backing_precondition"})
                if not line_equal(row["after_first_b"], row["before_b"]):
                    anomalies.append({"row": ordinal, "kind": "same_index_control_changed_after_first"})
                if not line_equal(row["after_first_c"], row["before_c"]):
                    anomalies.append({"row": ordinal, "kind": "off_index_control_changed_after_first"})
                if not line_equal(row["after_second_b"], row["after_first_b"]):
                    anomalies.append({"row": ordinal, "kind": "same_index_control_changed_after_second"})
                if not line_equal(row["after_second_c"], row["after_first_c"]):
                    anomalies.append({"row": ordinal, "kind": "off_index_control_changed_after_second"})
                if not line_equal(row["cached_final_b"], row["dirty_b"]):
                    anomalies.append({"row": ordinal, "kind": "same_index_cached_control_not_retained_dirty"})
                if not line_equal(row["cached_final_c"], row["dirty_c"]):
                    anomalies.append({"row": ordinal, "kind": "off_index_cached_control_not_retained_dirty"})

                if target_state == STATE_DIRTY_HIT:
                    expected_after_first_a = row["dirty_a"]
                    first_kind = "dirty_hit_writeback_missing"
                else:
                    expected_after_first_a = row["seed_a"]
                    first_kind = f"{STATE_NAMES[target_state]}_first_backing_changed"
                if not line_equal(row["after_first_a"], expected_after_first_a):
                    anomalies.append({"row": ordinal, "kind": first_kind, "state": STATE_NAMES[target_state]})
                if not line_equal(row["cached_after_poison_a"], row["poison_a"]):
                    anomalies.append({
                        "row": ordinal,
                        "kind": "target_cached_read_after_poison_not_invalidated_or_not_refilled",
                        "state": STATE_NAMES[target_state],
                    })
                if not line_equal(row["after_cached_read_a"], row["poison_a"]):
                    anomalies.append({
                        "row": ordinal,
                        "kind": "target_backing_after_cached_read_changed",
                        "state": STATE_NAMES[target_state],
                    })
                if not line_equal(row["after_second_a"], row["poison_a"]):
                    anomalies.append({
                        "row": ordinal,
                        "kind": "target_second_writeback_invalidate_changed_poison_backing",
                        "state": STATE_NAMES[target_state],
                    })

                classification = "unexpected"
                if (line_equal(row["after_first_a"], expected_after_first_a) and
                        line_equal(row["cached_after_poison_a"], row["poison_a"]) and
                        line_equal(row["after_cached_read_a"], row["poison_a"]) and
                        line_equal(row["after_second_a"], row["poison_a"])):
                    classification = "writeback_invalidate" if target_state == STATE_DIRTY_HIT else "invalidate_or_no_fill"

                rows.append({
                    "ordinal": ordinal,
                    "target_state": STATE_NAMES[target_state],
                    "target_offset": hex32(target_offset),
                    "operand": hex32(row["operand"]),
                    "a_cached": hex32(a),
                    "b_cached": hex32(b),
                    "c_cached": hex32(c),
                    "before_a": line_hex(row["before_a"]),
                    "after_first_a": line_hex(row["after_first_a"]),
                    "cached_after_poison_a": line_hex(row["cached_after_poison_a"]),
                    "after_cached_read_a": line_hex(row["after_cached_read_a"]),
                    "after_second_a": line_hex(row["after_second_a"]),
                    "classification": classification,
                    "before_b": line_hex(row["before_b"]),
                    "after_first_b": line_hex(row["after_first_b"]),
                    "after_second_b": line_hex(row["after_second_b"]),
                    "before_c": line_hex(row["before_c"]),
                    "after_first_c": line_hex(row["after_first_c"]),
                    "after_second_c": line_hex(row["after_second_c"]),
                    "cached_final_b": line_hex(row["cached_final_b"]),
                    "cached_final_c": line_hex(row["cached_final_c"]),
                    "entry_interrupt": hex32(row["entry_interrupt"]),
                    "setup_interrupt": hex32(row["setup_interrupt"]),
                    "exit_interrupt": hex32(row["exit_interrupt"]),
                    "cache_window_state": {
                        key: hex32(row[key]) for key in OBSERVATIONS
                    },
                    "taglo_before": hex32(row["taglo_before"]),
                    "taghi_before": hex32(row["taghi_before"]),
                })
                ordinal += 1

    record_size, end_magic = TAIL.unpack_from(data, offset)
    if record_size != EXPECTED_SIZE or end_magic != END_MAGIC:
        raise NormalizeError("record tail mismatch")
    return {
        "probe_id": BUILD.PROBE_ID,
        "schema_version": schema_version,
        "payload_version": payload_version,
        "module_uid": hex32(module_uid & 0xFFFFFFFF),
        "dimensions": {
            "target_states": [STATE_NAMES[s] for s in BUILD.TARGET_STATES],
            "target_offsets": [hex32(o) for o in BUILD.TARGET_OFFSETS],
            "repeats": BUILD.REPEATS,
            "row_count": BUILD.ROW_COUNT,
        },
        "data_buffer": {
            "storage_cached": hex32(data_storage_cached),
            "storage_end_cached": hex32(data_storage_end_cached),
            "cached": hex32(data_cached),
            "uncached": hex32(data_uncached),
        },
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
