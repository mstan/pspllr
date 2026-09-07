#!/usr/bin/env python3
import argparse
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent

def load_build():
    spec = importlib.util.spec_from_file_location("psprecomp_cache8_build", HERE / "generate_build_id.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

BUILD = load_build()
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 15)
ROW = struct.Struct("<" + "I" * 124)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + BUILD.ROW_COUNT * ROW.size + TAIL.size
CACHE_LINE_BYTES = 64
CACHE_INDEX_MASK = 0x1FC0
CACHE_PHYS_MASK = 0x1FFFFFFF
A_OFFSET = 0x1800
B_OFFSET = A_OFFSET + 0x2000
M_OFFSET = A_OFFSET + 0x4000
C_OFFSET = A_OFFSET + 0x80
D_OFFSET = A_OFFSET + 0x180
EXPECTED_OLD_SUM = 16
EXPECTED_NEW_SUM = 32
EXPECTED_M_NEW_SUM = 48
REQUIRED_GUARD_FLAGS = 0x3F
REQUIRED_PRE_FLAGS_COMMON = 0x006F
REQUIRED_RUNTIME_FLAGS = 0x001F
END_MAGIC = 0x3843575A

class NormalizeError(Exception):
    """Raised when a CACHE8 capture violates the source-bound record contract."""


def hex32(value):
    return f"0x{value & 0xFFFFFFFF:08X}"


def ascii_digest(raw, name):
    text = raw.decode("ascii")
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        raise NormalizeError(f"{name} is not a lowercase SHA-256 hex digest")
    return text


def cache_low_index(value):
    return value & CACHE_INDEX_MASK


def same_physical(a, b):
    return (a & CACHE_PHYS_MASK) == (b & CACHE_PHYS_MASK)


def pattern(prefix, ordinal, salt):
    return [(prefix ^ (ordinal << 8) ^ salt ^ i) & 0xFFFFFFFF for i in range(16)]


def words_are(values, expected):
    return list(values) == list(expected)


def u32_add(value, amount):
    result = value + amount
    if result > 0xFFFFFFFF:
        return None
    return result


def is_k0(value):
    return (value & 0xE0000000) == 0x80000000


def is_k1(value):
    return (value & 0xE0000000) == 0xA0000000


def line_range_conflicts(start, end, low_index):
    cursor = start & ~(CACHE_LINE_BYTES - 1)
    while cursor < end:
        if cache_low_index(cursor) == low_index:
            return True
        cursor += CACHE_LINE_BYTES
    return False


def expected_leaf_size_bytes():
    exact = getattr(BUILD, "SEQUENCE_WORDS", {}).get("critical_leaf_exact")
    if not exact:
        raise NormalizeError("build metadata lacks critical_leaf_exact")
    return len(exact) * 4


def add_anomaly(anomalies, ordinal, kind, detail):
    anomalies.append({"row": ordinal, "kind": kind, "detail": detail})


def parse(data):
    if len(data) != EXPECTED_SIZE:
        raise NormalizeError(f"size {len(data)} does not match expected {EXPECTED_SIZE}")
    if HEADER.size != BUILD.HEADER_SIZE_BYTES or ROW.size != BUILD.ROW_SIZE_BYTES:
        raise NormalizeError("parser constants disagree with build constants")
    header = HEADER.unpack_from(data, 0)
    (magic, schema_version, payload_version, source_raw, sequence_raw, profile_raw, module_uid,
     target_count, fill_count, touch_count, repeat_count, row_count, completed_rows, fatal_stage,
     storage_cached, storage_end_cached, code_cached, code_uncached, leaf_start, leaf_end,
     reserved0, reserved1) = header
    if magic != b"PSPC8U01":
        raise NormalizeError("magic mismatch")
    if schema_version != 1 or payload_version != BUILD.PAYLOAD_VERSION_NUMBER:
        raise NormalizeError("schema or payload version mismatch")
    if (target_count, fill_count, touch_count, repeat_count, row_count) != (2, 2, 2, 2, BUILD.ROW_COUNT):
        raise NormalizeError("dimension mismatch")
    if completed_rows != BUILD.ROW_COUNT or fatal_stage != 0:
        raise NormalizeError("capture did not complete all rows")
    if reserved0 != 0 or reserved1 != 0:
        raise NormalizeError("reserved header word is nonzero")
    if not same_physical(code_cached, code_uncached):
        raise NormalizeError("K0/K1 code aliases disagree")
    if not is_k0(code_cached) or not is_k1(code_uncached):
        raise NormalizeError("code aliases do not use K0/K1")
    if not is_k0(storage_cached) or not is_k0(storage_end_cached):
        raise NormalizeError("storage pointers are not K0")
    if storage_end_cached <= storage_cached:
        raise NormalizeError("storage span is empty or wrapped")
    if storage_end_cached - storage_cached != 32768:
        raise NormalizeError("storage extent mismatch")
    if code_cached & 0x1FFF:
        raise NormalizeError("code window is not 8 KiB aligned")
    code_window_end = u32_add(code_cached, M_OFFSET + 0x80)
    if code_window_end is None or not (storage_cached <= code_cached and code_window_end <= storage_end_cached):
        raise NormalizeError("code window bounds mismatch")
    if not is_k0(leaf_start) or not is_k0(leaf_end) or leaf_start & 3 or leaf_end & 3:
        raise NormalizeError("critical leaf range is not aligned K0")
    if leaf_end <= leaf_start:
        raise NormalizeError("critical leaf span is empty or wrapped")
    if leaf_end - leaf_start != expected_leaf_size_bytes():
        raise NormalizeError("critical leaf exact size mismatch")
    offset = HEADER.size
    rows = []
    summaries = {}
    anomalies = []
    for expected_ordinal in range(BUILD.ROW_COUNT):
        values = ROW.unpack_from(data, offset)
        offset += ROW.size
        names = [
            "operand_offset", "target_mode", "fill_order", "touch_kind", "repeat_index", "execution_ordinal",
            "a_cached", "a_uncached", "b_cached", "b_uncached", "c_cached", "c_uncached",
            "m_cached", "m_uncached", "d_cached", "d_uncached", "a_return_cached",
            "b_return_cached", "c_return_cached", "m_return_cached", "operand_base",
            "executed_ea", "line_bytes", "expected_old_sum", "expected_new_sum",
            "entry_interrupt", "disabled_interrupt", "restored_interrupt", "taglo_before",
            "taghi_before", "precondition_flags", "runtime_guard_flags", "fatal_stage",
        ]
        row = dict(zip(names, values[:33]))
        cursor = 33
        for line_name in ("d_seed", "d_dirty", "before_d", "cached_after_d", "after_d"):
            row[line_name] = list(values[cursor:cursor + 16])
            cursor += 16
        scalar_names = ["warm_c_result", "warm_first_result", "warm_second_result", "stale_c_result",
                        "stale_a_result", "stale_b_result", "touch_result", "after_c_result",
                        "after_b_result", "after_a_result", "after_m_result"]
        for name, value in zip(scalar_names, values[cursor:]):
            row[name] = value
        if row["execution_ordinal"] != expected_ordinal:
            raise NormalizeError(f"row {expected_ordinal} ordinal mismatch")
        expected_offset = BUILD.OPERAND_OFFSETS[expected_ordinal // 16]
        local = expected_ordinal % 16
        expected_target = (local // 8) & 1
        expected_fill = (local // 4) & 1
        expected_touch = (local // 2) & 1
        expected_repeat = local & 1
        if (row["operand_offset"], row["target_mode"], row["fill_order"], row["touch_kind"], row["repeat_index"]) != (expected_offset, expected_target, expected_fill, expected_touch, expected_repeat):
            raise NormalizeError(f"row {expected_ordinal} coordinate mismatch")
        a, au, b, bu, c, cu, m, mu, d, du = [row[k] for k in ("a_cached", "a_uncached", "b_cached", "b_uncached", "c_cached", "c_uncached", "m_cached", "m_uncached", "d_cached", "d_uncached")]
        if not all(same_physical(x, y) for x, y in ((a, au), (b, bu), (c, cu), (m, mu), (d, du))):
            raise NormalizeError(f"row {expected_ordinal} alias mismatch")
        if not all(is_k0(x) for x in (a, b, c, m, d)):
            raise NormalizeError(f"row {expected_ordinal} cached pointer class mismatch")
        if not all(is_k1(x) for x in (au, bu, cu, mu, du)):
            raise NormalizeError(f"row {expected_ordinal} uncached pointer class mismatch")
        if (a, b, m, c, d) != (code_cached + A_OFFSET, code_cached + B_OFFSET, code_cached + M_OFFSET, code_cached + C_OFFSET, code_cached + D_OFFSET):
            raise NormalizeError(f"row {expected_ordinal} fixed layout offset mismatch")
        if (row["a_return_cached"], row["b_return_cached"], row["c_return_cached"], row["m_return_cached"]) != (a + 64, b + 64, c + 64, m + 64):
            raise NormalizeError(f"row {expected_ordinal} return pointer offset mismatch")
        if not all(is_k0(row[key]) for key in ("a_return_cached", "b_return_cached", "c_return_cached", "m_return_cached")):
            raise NormalizeError(f"row {expected_ordinal} return pointer class mismatch")
        if not (cache_low_index(a) == cache_low_index(b) == cache_low_index(m)):
            raise NormalizeError(f"row {expected_ordinal} same-index set mismatch")
        if cache_low_index(c) == cache_low_index(a) or cache_low_index(d) == cache_low_index(a) or cache_low_index(d) == cache_low_index(c):
            raise NormalizeError(f"row {expected_ordinal} control index mismatch")
        if line_range_conflicts(leaf_start, leaf_end, cache_low_index(a)) or line_range_conflicts(leaf_start, leaf_end, cache_low_index(c)) or line_range_conflicts(leaf_start, leaf_end, cache_low_index(d)):
            raise NormalizeError(f"row {expected_ordinal} critical leaf aliases protected index")
        return_indices = {cache_low_index(row[key]) for key in ("a_return_cached", "b_return_cached", "c_return_cached", "m_return_cached")}
        protected_indices = {cache_low_index(a), cache_low_index(c), cache_low_index(d)}
        if return_indices & protected_indices:
            raise NormalizeError(f"row {expected_ordinal} return line aliases protected index")
        if row["target_mode"] == 0:
            expected_ea = a
        else:
            expected_ea = m
        expected_operand = (expected_ea + expected_offset) & 0xFFFFFFFF
        if row["executed_ea"] != expected_operand or row["operand_base"] != expected_operand:
            raise NormalizeError(f"row {expected_ordinal} CACHE8 operand-base/EA mismatch")
        if (row["executed_ea"] & ~63) != (expected_ea & ~63):
            raise NormalizeError(f"row {expected_ordinal} CACHE8 operand escaped target line")
        if row["line_bytes"] != 64 or row["expected_old_sum"] != EXPECTED_OLD_SUM or row["expected_new_sum"] != EXPECTED_NEW_SUM:
            raise NormalizeError(f"row {expected_ordinal} constants mismatch")
        if row["entry_interrupt"] == 0 or row["disabled_interrupt"] != 0 or row["restored_interrupt"] != row["entry_interrupt"]:
            raise NormalizeError(f"row {expected_ordinal} interrupt restore mismatch")
        if row["runtime_guard_flags"] != REQUIRED_RUNTIME_FLAGS or row["fatal_stage"] != 0:
            raise NormalizeError(f"row {expected_ordinal} runtime guard mismatch")
        expected_pre = REQUIRED_PRE_FLAGS_COMMON | (0x10 if row["touch_kind"] else 0)
        if row["precondition_flags"] != expected_pre:
            raise NormalizeError(f"row {expected_ordinal} precondition flags mismatch")
        if not words_are(row["d_seed"], pattern(0xD5EED000, expected_ordinal, 0xD0)):
            raise NormalizeError(f"row {expected_ordinal} D seed pattern mismatch")
        if not words_are(row["d_dirty"], pattern(0xD1770000, expected_ordinal, 0xD1)):
            raise NormalizeError(f"row {expected_ordinal} D dirty pattern mismatch")
        if not words_are(row["before_d"], row["d_seed"]):
            raise NormalizeError(f"row {expected_ordinal} D backing before was not clean seed")
        if not words_are(row["cached_after_d"], row["d_dirty"]):
            add_anomaly(anomalies, expected_ordinal, "post_d_cached_changed", "D cached line after CACHE8 did not preserve the dirty pattern")
        if not words_are(row["after_d"], row["d_seed"]):
            add_anomaly(anomalies, expected_ordinal, "post_d_backing_changed", "D backing after CACHE8 differed from the clean seed")
        for field in ("warm_c_result", "warm_first_result", "warm_second_result", "stale_c_result", "stale_a_result", "stale_b_result"):
            if row[field] != EXPECTED_OLD_SUM:
                raise NormalizeError(f"row {expected_ordinal} {field} did not observe old code")
        if row["touch_kind"] and row["touch_result"] != EXPECTED_OLD_SUM:
            raise NormalizeError(f"row {expected_ordinal} touch did not observe stale A")
        if not row["touch_kind"] and row["touch_result"] != 0:
            raise NormalizeError(f"row {expected_ordinal} no-touch row recorded touch result")
        for field in ("after_c_result", "after_b_result", "after_a_result"):
            if row[field] not in (EXPECTED_OLD_SUM, EXPECTED_NEW_SUM):
                add_anomaly(anomalies, expected_ordinal, "post_i_mixed_or_unexpected", f"{field}={row[field]} outside old/new sums")
        if row["after_m_result"] not in (EXPECTED_OLD_SUM, EXPECTED_M_NEW_SUM):
            add_anomaly(anomalies, expected_ordinal, "post_m_mixed_or_unexpected", f"after_m_result={row['after_m_result']} outside old/M-new sums")
        summary_key = (f"offset_{row['operand_offset']:02x}", "hit_a" if row["target_mode"] == 0 else "miss_m", "ba" if row["fill_order"] else "ab", "touch_a" if row["touch_kind"] else "none")
        entry = summaries.setdefault("|".join(summary_key), {"rows": 0, "a_new": 0, "b_new": 0, "c_new": 0, "m_new": 0})
        entry["rows"] += 1
        if row["after_a_result"] == EXPECTED_NEW_SUM: entry["a_new"] += 1
        if row["after_b_result"] == EXPECTED_NEW_SUM: entry["b_new"] += 1
        if row["after_c_result"] == EXPECTED_NEW_SUM: entry["c_new"] += 1
        if row["after_m_result"] == EXPECTED_M_NEW_SUM: entry["m_new"] += 1
        out_row = dict(row)
        for key in list(out_row):
            if key.endswith("cached") or key.endswith("uncached") or key in ("operand_base", "executed_ea"):
                out_row[key] = hex32(out_row[key])
        rows.append(out_row)
    record_size, end_magic = TAIL.unpack_from(data, offset)
    if record_size != EXPECTED_SIZE or end_magic != END_MAGIC:
        raise NormalizeError("tail mismatch")
    return {
        "schema": "psprecomp.cache8-icache-unaligned.normalized.v1",
        "probe_id": "psprecomp-cache8-icache-unaligned-v1",
        "module_uid": module_uid,
        "record_size_bytes": EXPECTED_SIZE,
        "row_count": BUILD.ROW_COUNT,
        "operand_offsets": [hex32(value) for value in BUILD.OPERAND_OFFSETS],
        "source_bundle_sha256": ascii_digest(source_raw, "source digest"),
        "sequence_words_sha256": ascii_digest(sequence_raw, "sequence digest"),
        "trace_profile_sha256": ascii_digest(profile_raw, "profile digest"),
        "code_buffer_cached": hex32(code_cached),
        "code_buffer_uncached": hex32(code_uncached),
        "critical_leaf_start": hex32(leaf_start),
        "critical_leaf_end": hex32(leaf_end),
        "summary": summaries,
        "rows": rows,
        "anomalies": anomalies,
    }


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args(argv)
    try:
        result = parse(args.input.read_bytes())
        text = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.output:
            args.output.write_bytes(text.encode("utf-8"))
        else:
            print(text, end="")
    except (OSError, UnicodeDecodeError, struct.error, NormalizeError) as error:
        print(f"cache8 normalization failed: {error}", file=sys.stderr)
        return 2
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
