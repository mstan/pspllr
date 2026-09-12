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
    spec = importlib.util.spec_from_file_location("psprecomp_cache4_index_build", HERE / "generate_build_id.py")
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load build id module")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


BUILD = load_build()
MAGIC = b"PSPC4E03"
END_MAGIC = 0x3345345A
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 18)
ROW = struct.Struct("<" + "I" * 47)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + BUILD.ROW_COUNT * ROW.size + TAIL.size
EXPECTED_GUARD = 0x000001F0
EXPECTED_RESTORE = 0x00000008
EXPECTED_OLD_SUM = 16
EXPECTED_NEW_SUM = 32
CACHE_PHYS_MASK = 0x1FFFFFFF
CACHE_INDEX_MASK = 0x00001FC0
CACHE_INDEX_WAY_MASK = 0x00003FC0
CACHE_WAY_DELTA = 0x2000
CACHE_LINE_BYTES = 64
MAX_CRITICAL_LEAF_BYTES = 4096


class NormalizeError(ValueError):
    """The raw CACHE4 index record is malformed or unqualified."""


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


def line_range_conflicts(start: int, end: int, low: int, high: int) -> bool:
    line = start & ~(CACHE_LINE_BYTES - 1)
    aligned_end = (end + CACHE_LINE_BYTES - 1) & ~(CACHE_LINE_BYTES - 1)
    while line < aligned_end:
        if (line & CACHE_INDEX_WAY_MASK) in (low, high):
            return True
        line += CACHE_LINE_BYTES
    return False


def parse_record(data: bytes, manifest: dict | None = None) -> dict:
    if len(data) != EXPECTED_SIZE:
        raise NormalizeError(f"record size mismatch: expected {EXPECTED_SIZE}, got {len(data)}")
    header = HEADER.unpack_from(data, 0)
    (magic, schema_version, payload_version, source_digest_raw,
     sequence_digest_raw, trace_digest_raw, module_uid,
     selector_mode_count, operand_count, fill_order_count, touch_count,
     target_offset_count, repeat_count, row_count, completed_rows,
     fatal_stage, code_buffer_storage_cached, code_buffer_storage_end_cached,
      code_buffer_cached, code_buffer_uncached, critical_leaf_start,
      critical_leaf_end, selection_strategy, selected_offset_a,
      selected_offset_b) = header
    if magic != MAGIC:
        raise NormalizeError(f"bad magic {magic!r}")
    if schema_version != 3 or payload_version != BUILD.PAYLOAD_VERSION_NUMBER:
        raise NormalizeError("schema or payload version mismatch")
    expected_counts = (len(BUILD.SELECTOR_MODES), len(BUILD.OPERANDS),
                        len(BUILD.FILL_ORDERS), len(BUILD.TOUCHES),
                        BUILD.TARGET_OFFSET_COUNT, BUILD.REPEATS, BUILD.ROW_COUNT)
    observed_counts = (selector_mode_count, operand_count, fill_order_count,
                       touch_count, target_offset_count, repeat_count, row_count)
    if observed_counts != expected_counts:
        raise NormalizeError(f"dimension mismatch {observed_counts}")
    if completed_rows != BUILD.ROW_COUNT or fatal_stage != 0:
        raise NormalizeError(f"capture did not complete cleanly: completed={completed_rows} fatal={fatal_stage}")
    if not same_physical(code_buffer_cached, code_buffer_uncached):
        raise NormalizeError("code buffer K0/K1 aliases disagree")
    if ((code_buffer_storage_cached & 0xE0000000) != 0x80000000 or
            (code_buffer_storage_end_cached & 0xE0000000) != 0x80000000):
        raise NormalizeError("code buffer storage bounds are not K0")
    if code_buffer_storage_end_cached - code_buffer_storage_cached != 32768:
        raise NormalizeError("code buffer storage extent mismatch")
    if (code_buffer_cached & 0xE0000000) != 0x80000000 or (code_buffer_uncached & 0xE0000000) != 0xA0000000:
        raise NormalizeError("code buffer aliases do not name K0/K1")
    if (code_buffer_cached & 0x1FFF) != 0:
        raise NormalizeError("code buffer is not 8 KiB aligned")
    if not (code_buffer_storage_cached <= code_buffer_cached and
            code_buffer_cached + 0x3880 <= code_buffer_storage_end_cached):
        raise NormalizeError("chosen aligned code window is outside owned storage")
    if critical_leaf_end <= critical_leaf_start:
        raise NormalizeError("critical leaf range is empty")
    if critical_leaf_end - critical_leaf_start > MAX_CRITICAL_LEAF_BYTES:
        raise NormalizeError("critical leaf range is too large")
    if selection_strategy != BUILD.SELECTION_STRATEGY_RUNTIME_NONALIAS_V1:
        raise NormalizeError("unknown target selection strategy")
    selected_offsets = (selected_offset_a, selected_offset_b)
    if len(set(selected_offsets)) != BUILD.TARGET_OFFSET_COUNT:
        raise NormalizeError("selected target offsets are not distinct")
    for selected_offset in selected_offsets:
        if selected_offset % CACHE_LINE_BYTES:
            raise NormalizeError("selected target offset is not cache-line aligned")
        if selected_offset >= 32768:
            raise NormalizeError("selected target offset is outside code buffer")

    offset = HEADER.size
    rows = []
    ordinal = 0
    anomalies = []
    names = (
        "selector_mode", "operand_kind", "fill_order", "touch_kind",
        "target_offset", "repeat_index", "execution_ordinal", "a_cached",
        "a_uncached", "b_cached", "b_uncached", "c_cached",
        "c_uncached", "a_return_cached", "b_return_cached",
        "c_return_cached", "operand_low_index", "operand_high_index",
        "executed_operand", "old_instruction", "new_instruction",
        "expected_old_sum", "expected_new_sum", "warm_c_result",
        "warm_first_result", "warm_second_result", "stale_c_result",
        "stale_a_result", "stale_b_result", "touch_result",
        "after_c_result", "after_a_result", "after_b_result",
        "entry_interrupt", "disabled_interrupt", "restored_interrupt",
        "taglo_before", "taghi_before", "precondition_flags",
        "runtime_guard_flags", "fatal_stage", "status_before", "cause_before",
        "latch_before", "status_after", "cause_after", "latch_after")
    for repeat in range(BUILD.REPEATS):
        for target_offset in selected_offsets:
            for selector_mode in BUILD.SELECTOR_MODES:
                for operand_kind in BUILD.OPERANDS:
                    for fill_order in BUILD.FILL_ORDERS:
                        for touch_kind in BUILD.TOUCHES:
                            values = ROW.unpack_from(data, offset)
                            offset += ROW.size
                            row = dict(zip(names, values))
                            expected_coord = {
                                "selector_mode": selector_mode,
                                "operand_kind": operand_kind,
                                "fill_order": fill_order,
                                "touch_kind": touch_kind,
                                "target_offset": target_offset,
                                "repeat_index": repeat,
                                "execution_ordinal": ordinal,
                            }
                            for key, expected in expected_coord.items():
                                if row[key] != expected:
                                    raise NormalizeError(f"row {ordinal} coordinate {key} expected {expected}, got {row[key]}")
                            if row["fatal_stage"] != 0:
                                raise NormalizeError(f"row {ordinal} fatal stage {row['fatal_stage']}")
                            if row["old_instruction"] != 0x24420001 or row["new_instruction"] != 0x24420002:
                                raise NormalizeError(f"row {ordinal} instruction seeds changed")
                            if row["expected_old_sum"] != EXPECTED_OLD_SUM or row["expected_new_sum"] != EXPECTED_NEW_SUM:
                                raise NormalizeError(f"row {ordinal} expected sums changed")
                            a = row["a_cached"]
                            b = row["b_cached"]
                            au = row["a_uncached"]
                            bu = row["b_uncached"]
                            c = row["c_cached"]
                            cu = row["c_uncached"]
                            ar = row["a_return_cached"]
                            br = row["b_return_cached"]
                            cr = row["c_return_cached"]
                            expected_a = code_buffer_cached + target_offset
                            expected_b = expected_a + CACHE_WAY_DELTA
                            expected_c = expected_a + 2 * CACHE_LINE_BYTES
                            if a != expected_a or b != expected_b or c != expected_c:
                                raise NormalizeError(f"row {ordinal} target addresses drifted from chosen aligned window")
                            if au != (0xA0000000 | (expected_a & CACHE_PHYS_MASK)) or bu != (0xA0000000 | (expected_b & CACHE_PHYS_MASK)) or cu != (0xA0000000 | (expected_c & CACHE_PHYS_MASK)):
                                raise NormalizeError(f"row {ordinal} target uncached aliases drifted from chosen aligned window")
                            if not (code_buffer_storage_cached <= a and
                                    a + 2 * CACHE_LINE_BYTES <= code_buffer_storage_end_cached and
                                    code_buffer_storage_cached <= b and
                                    b + 2 * CACHE_LINE_BYTES <= code_buffer_storage_end_cached and
                                    code_buffer_storage_cached <= c and
                                    c + 2 * CACHE_LINE_BYTES <= code_buffer_storage_end_cached):
                                raise NormalizeError(f"row {ordinal} target functions exceed owned storage")
                            if ((a & 0xE0000000) != 0x80000000 or
                                    (b & 0xE0000000) != 0x80000000 or
                                    (c & 0xE0000000) != 0x80000000 or
                                    (au & 0xE0000000) != 0xA0000000 or
                                    (bu & 0xE0000000) != 0xA0000000 or
                                    (cu & 0xE0000000) != 0xA0000000):
                                raise NormalizeError(f"row {ordinal} target aliases are not K0/K1")
                            if not same_physical(a, au) or not same_physical(b, bu) or not same_physical(c, cu):
                                raise NormalizeError(f"row {ordinal} target physical aliases disagree")
                            if (b & CACHE_PHYS_MASK) != (a & CACHE_PHYS_MASK) + CACHE_WAY_DELTA:
                                raise NormalizeError(f"row {ordinal} A/B are not separated by 0x2000")
                            if (c & CACHE_PHYS_MASK) != (a & CACHE_PHYS_MASK) + 2 * CACHE_LINE_BYTES:
                                raise NormalizeError(f"row {ordinal} C is not A+128")
                            if (a & 0x1FFF) != target_offset or (b & 0x1FFF) != target_offset:
                                raise NormalizeError(f"row {ordinal} target offset drifted")
                            if ar != a + CACHE_LINE_BYTES or br != b + CACHE_LINE_BYTES or cr != c + CACHE_LINE_BYTES:
                                raise NormalizeError(f"row {ordinal} return lines are not one line after targets")
                            low = a & CACHE_INDEX_MASK
                            high = low + CACHE_WAY_DELTA
                            if row["operand_low_index"] != low or row["operand_high_index"] != high:
                                raise NormalizeError(f"row {ordinal} operand indexes drifted")
                            if row["executed_operand"] != (high if operand_kind == 1 else low):
                                raise NormalizeError(f"row {ordinal} executed operand mismatch")
                            if line_range_conflicts(critical_leaf_start, critical_leaf_end, low, high):
                                raise NormalizeError(f"row {ordinal} critical leaf aliases target index")
                            for return_address in (ar, br, cr):
                                return_index = return_address & CACHE_INDEX_WAY_MASK
                                if line_range_conflicts(critical_leaf_start, critical_leaf_end,
                                                        return_index, return_index):
                                    raise NormalizeError(f"row {ordinal} critical leaf aliases return line")
                            if (c & CACHE_INDEX_WAY_MASK) in (low, high) or (cr & CACHE_INDEX_WAY_MASK) in (low, high) or (cr & CACHE_INDEX_WAY_MASK) == (c & CACHE_INDEX_WAY_MASK):
                                raise NormalizeError(f"row {ordinal} C control aliases target index")
                            if (ar & CACHE_INDEX_WAY_MASK) in (low, high) or (br & CACHE_INDEX_WAY_MASK) in (low, high) or (cr & CACHE_INDEX_WAY_MASK) in (low, high):
                                raise NormalizeError(f"row {ordinal} return line aliases target index")
                            if (row["runtime_guard_flags"] & EXPECTED_GUARD) != EXPECTED_GUARD:
                                raise NormalizeError(f"row {ordinal} runtime guard incomplete")
                            selector_bits = row["runtime_guard_flags"] & 0x3
                            expected_selector_bits = 1 if selector_mode == 0 else 2
                            if selector_bits != expected_selector_bits:
                                raise NormalizeError(f"row {ordinal} selector execution flags mismatch")
                            if (row["runtime_guard_flags"] & EXPECTED_RESTORE) == 0:
                                raise NormalizeError(f"row {ordinal} did not record restore completion")
                            if (row["entry_interrupt"], row["disabled_interrupt"], row["restored_interrupt"]) != (1, 1, 1):
                                raise NormalizeError(f"row {ordinal} interrupt latch was not preserved at 1/1/1")
                            snapshots = ((row["status_before"], row["cause_before"], row["latch_before"]),
                                         (row["status_after"], row["cause_after"], row["latch_after"]))
                            if any(snapshot[2] != 1 for snapshot in snapshots):
                                raise NormalizeError(f"row {ordinal} enabled latch was not retained around CACHE4")
                            if snapshots[1] != snapshots[0]:
                                raise NormalizeError(f"row {ordinal} Status/Cause/latch changed across CACHE4 window")
                            if fill_order == 0:
                                warm_a = row["warm_first_result"]
                                warm_b = row["warm_second_result"]
                            else:
                                warm_b = row["warm_first_result"]
                                warm_a = row["warm_second_result"]
                            if warm_a != EXPECTED_OLD_SUM or warm_b != EXPECTED_OLD_SUM or row["warm_c_result"] != EXPECTED_OLD_SUM:
                                raise NormalizeError(f"row {ordinal} warm fill did not execute old A/B/C code")
                            if row["stale_a_result"] != EXPECTED_OLD_SUM or row["stale_b_result"] != EXPECTED_OLD_SUM or row["stale_c_result"] != EXPECTED_OLD_SUM:
                                raise NormalizeError(f"row {ordinal} stale precondition failed")
                            if touch_kind == 0 and row["touch_result"] != 0:
                                raise NormalizeError(f"row {ordinal} no-touch result is nonzero")
                            if touch_kind == 1 and row["touch_result"] != EXPECTED_OLD_SUM:
                                raise NormalizeError(f"row {ordinal} touch-A did not observe stale old code")
                            if row["after_c_result"] != EXPECTED_OLD_SUM:
                                raise NormalizeError(f"row {ordinal} off-index C did not stay stale")
                            if not (0 <= row["after_a_result"] <= EXPECTED_NEW_SUM and
                                    0 <= row["after_b_result"] <= EXPECTED_NEW_SUM):
                                raise NormalizeError(f"row {ordinal} post-cache result is outside accumulator range")
                            summarized = {key: hex32(value) if key.endswith("cached") or key.endswith("uncached") or key.endswith("index") or key.endswith("operand") or key.startswith("tag") else value for key, value in row.items()}
                            summarized["selector_name"] = "single4" if selector_mode == 0 else "double4"
                            summarized["operand_name"] = "bare_low_index" if operand_kind == 0 else "bare_index_plus_0x2000"
                            summarized["fill_order_name"] = "A_then_B" if fill_order == 0 else "B_then_A"
                            summarized["touch_name"] = "none" if touch_kind == 0 else "A"
                            summarized["a_observed_new"] = row["after_a_result"] == EXPECTED_NEW_SUM
                            summarized["b_observed_new"] = row["after_b_result"] == EXPECTED_NEW_SUM
                            summarized["a_stale"] = row["after_a_result"] == EXPECTED_OLD_SUM
                            summarized["b_stale"] = row["after_b_result"] == EXPECTED_OLD_SUM
                            summarized["partial_or_zero"] = row["after_a_result"] < EXPECTED_OLD_SUM or row["after_b_result"] < EXPECTED_OLD_SUM
                            rows.append(summarized)
                            ordinal += 1
    record_size, end_magic = TAIL.unpack_from(data, offset)
    if record_size != EXPECTED_SIZE or end_magic != END_MAGIC:
        raise NormalizeError("tail identity mismatch")
    source_digest = ascii_digest(source_digest_raw, "source digest")
    sequence_digest = ascii_digest(sequence_digest_raw, "sequence digest")
    trace_digest = ascii_digest(trace_digest_raw, "trace profile digest")
    if manifest is not None:
        expected = {
            "schema": BUILD.SCHEMA,
            "probe_id": BUILD.PROBE_ID,
            "payload_version": BUILD.PAYLOAD_VERSION,
            "row_count": BUILD.ROW_COUNT,
            "record_size_bytes": EXPECTED_SIZE,
            "source_bundle_sha256": source_digest,
            "sequence_words_sha256": sequence_digest,
            "trace_profile_sha256": trace_digest,
        }
        for key, value in expected.items():
            if manifest.get(key) != value:
                raise NormalizeError(f"manifest {key} mismatch")
    by_mode = {}
    for row in rows:
        key = (row["selector_name"], row["operand_name"], row["fill_order_name"], row["touch_name"], hex32(row["target_offset"]))
        entry = by_mode.setdefault("|".join(key), {"rows": 0, "a_observed_new": 0, "b_observed_new": 0, "a_stale": 0, "b_stale": 0, "partial_or_zero": 0})
        entry["rows"] += 1
        for field in ("a_observed_new", "b_observed_new", "a_stale", "b_stale", "partial_or_zero"):
            entry[field] += 1 if row[field] else 0
    return {
        "schema": "psprecomp.cache4-enabled-latch.normalized.v3",
        "probe_id": BUILD.PROBE_ID,
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "raw_size": len(data),
        "source_bundle_sha256": source_digest,
        "sequence_words_sha256": sequence_digest,
        "trace_profile_sha256": trace_digest,
        "module_uid": hex32(module_uid & 0xFFFFFFFF),
        "code_buffer_storage_cached": hex32(code_buffer_storage_cached),
        "code_buffer_storage_end_cached": hex32(code_buffer_storage_end_cached),
        "code_buffer_cached": hex32(code_buffer_cached),
        "code_buffer_uncached": hex32(code_buffer_uncached),
        "critical_leaf_start": hex32(critical_leaf_start),
        "critical_leaf_end": hex32(critical_leaf_end),
        "dimensions": {
            "selector_modes": ["single4", "double4"],
            "operands": ["bare_low_index", "bare_index_plus_0x2000"],
            "fill_orders": ["A_then_B", "B_then_A"],
            "touches": ["none", "A"],
            "selection_strategy": hex32(selection_strategy),
            "target_offsets": [hex32(value) for value in selected_offsets],
            "repeats": BUILD.REPEATS,
            "row_count": BUILD.ROW_COUNT,
        },
        "summary": by_mode,
        "rows": rows,
        "anomalies": anomalies,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None
        result = parse_record(args.raw.read_bytes(), manifest)
        text = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.output:
            args.output.write_bytes(text.encode("utf-8"))
        else:
            print(text, end="")
    except (OSError, json.JSONDecodeError, NormalizeError, RuntimeError) as error:
        print(f"cache4-index normalization failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
