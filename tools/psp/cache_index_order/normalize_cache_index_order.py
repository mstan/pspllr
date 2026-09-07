#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib
import struct

import generate_build_id as BUILD

MAGIC = b"PSPCIO01"
END_MAGIC = 0x314F4943
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 7)
ROW = struct.Struct("<" + "I" * 38)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + BUILD.ROW_COUNT * ROW.size + TAIL.size
CACHE_PHYS_MASK = 0x1FFFFFFF
CACHE_INDEX_MASK = 0x1FC0
CACHE_INDEX_DELTA = 0x2000
CACHE_LINE_BYTES = 64


def ascii_digest(raw, label):
    try:
        value = raw.decode("ascii")
    except UnicodeDecodeError as exc:
        raise ValueError(f"{label} is not ASCII") from exc
    if len(value) != 64 or any(c not in "0123456789abcdef" for c in value):
        raise ValueError(f"{label} is not lowercase SHA-256")
    return value


def hex32(value):
    return f"0x{value & 0xffffffff:08X}"


def make_value(base, major, offset_index, repeat):
    return base | (major << 12) | (offset_index << 4) | repeat


def alias_pair(cached, uncached, label):
    if cached & 0xE0000000 != 0x80000000:
        raise ValueError(f"{label}: cached alias is not KSEG0")
    if uncached & 0xE0000000 != 0xA0000000:
        raise ValueError(f"{label}: uncached alias is not KSEG1")
    if (cached & CACHE_PHYS_MASK) != (uncached & CACHE_PHYS_MASK):
        raise ValueError(f"{label}: cached/uncached physical mismatch")


def control_dict(values):
    keys = ("entry_interrupt", "disabled_interrupt", "restored_interrupt",
            "stack_probe_address", "reserved1", "reserved2", "span")
    return {key: hex32(value) for key, value in zip(keys, values)}


def check_control(values, anomalies, label):
    entry, disabled, restored, _stack_probe_address, reserved1, reserved2, span = values
    if disabled != 0:
        anomalies.append(f"{label}: interrupt disable observation is nonzero")
    if restored != entry:
        anomalies.append(f"{label}: interrupt latch restore mismatch")
    if (reserved1, reserved2, span) != (0, 0, 0):
        anomalies.append(f"{label}: reserved control fields are nonzero")


def classify(row):
    dirty = row[17:20]
    before = row[22:25]
    after_first = row[25:28]
    after_second = row[28:31]
    initial_mask = row[20]
    result = {}
    for index, name in enumerate(("A", "B", "X")):
        bit = 1 << index
        result[f"{name}_dirty_initial"] = bool(initial_mask & bit)
        result[f"{name}_before_matches_dirty"] = before[index] == dirty[index]
        result[f"{name}_after_first_matches_dirty"] = after_first[index] == dirty[index]
        result[f"{name}_after_second_matches_dirty"] = after_second[index] == dirty[index]
    return result


def normalize(raw_path, manifest_path):
    data = raw_path.read_bytes()
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    for key, expected in {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
    }.items():
        if manifest.get(key) != expected:
            raise ValueError(f"manifest {key} mismatch")
    if len(data) != EXPECTED_SIZE:
        raise ValueError(f"record size mismatch: {len(data)} != {EXPECTED_SIZE}")
    fields = HEADER.unpack_from(data, 0)
    magic, schema, payload = fields[:3]
    if (magic, schema, payload) != (MAGIC, 1, int(BUILD.PAYLOAD_VERSION)):
        raise ValueError("record identity mismatch")
    source = ascii_digest(fields[3], "source hash")
    sequence = ascii_digest(fields[4], "sequence hash")
    profile = ascii_digest(fields[5], "profile hash")
    if source != manifest["source_bundle_sha256"]:
        raise ValueError("embedded source hash differs from manifest")
    if sequence != manifest["sequence_words_sha256"]:
        raise ValueError("embedded sequence hash differs from manifest")
    if profile != manifest["trace_profile_sha256"]:
        raise ValueError("embedded profile hash differs from manifest")
    module_uid = fields[6]
    dims = fields[7:12]
    completed, fatal_stage = fields[12:14]
    if dims != (len(BUILD.ORDERS), len(BUILD.TOUCHES), len(BUILD.OPERANDS),
                len(BUILD.OFFSETS), BUILD.REPEATS):
        raise ValueError("record dimensions mismatch")
    if (completed, fatal_stage) != (BUILD.ROW_COUNT, 0):
        raise ValueError("capture completion gate failed")

    offset = HEADER.size
    rows = []
    ordinals = set()
    anomalies = []
    expected_ordinal = 0
    for repeat in range(BUILD.REPEATS):
        for order, order_name in enumerate(BUILD.ORDERS):
            for touch, touch_name in enumerate(BUILD.TOUCHES):
                for operand_kind, operand_name in enumerate(BUILD.OPERANDS):
                    for offset_index, byte_offset in enumerate(BUILD.OFFSETS):
                        values = ROW.unpack_from(data, offset)
                        offset += ROW.size
                        label = (f"row order={order_name} touch={touch_name} "
                                 f"operand={operand_name} offset={byte_offset:#x} repeat={repeat}")
                        if values[:6] != (order, touch, operand_kind, byte_offset, repeat, expected_ordinal):
                            raise ValueError(f"{label}: coordinate mismatch")
                        if expected_ordinal in ordinals:
                            raise ValueError("duplicate execution ordinal")
                        ordinals.add(expected_ordinal)
                        (a_cached, a_uncached, b_cached, b_uncached, x_cached,
                         x_uncached, index_operand, cache_effective) = values[6:14]
                        alias_pair(a_cached, a_uncached, f"{label} A")
                        alias_pair(b_cached, b_uncached, f"{label} B")
                        alias_pair(x_cached, x_uncached, f"{label} X")
                        if (b_cached - a_cached) & 0xFFFFFFFF != CACHE_INDEX_DELTA:
                            raise ValueError(f"{label}: B is not A+0x2000")
                        if (x_cached - a_cached) & 0xFFFFFFFF != CACHE_LINE_BYTES:
                            raise ValueError(f"{label}: X is not A+64")
                        if (a_cached & CACHE_INDEX_MASK) != (b_cached & CACHE_INDEX_MASK):
                            raise ValueError(f"{label}: A/B index bits differ")
                        if (x_cached & CACHE_INDEX_MASK) == (a_cached & CACHE_INDEX_MASK):
                            raise ValueError(f"{label}: X is not an off-index control")
                        expected_operand = (a_cached & CACHE_INDEX_MASK)
                        if operand_kind == 1:
                            expected_operand = a_cached
                        elif operand_kind == 2:
                            expected_operand = b_cached
                        if index_operand != expected_operand or cache_effective != expected_operand:
                            raise ValueError(f"{label}: cache operand mismatch")
                        seed_a, seed_b, seed_x = values[14:17]
                        dirty_a, dirty_b, dirty_x = values[17:20]
                        major = order * len(BUILD.TOUCHES) + touch
                        if seed_a != make_value(0x10000000, order, offset_index, repeat):
                            raise ValueError(f"{label}: seed A mismatch")
                        if seed_b != make_value(0x11000000, order, offset_index, repeat):
                            raise ValueError(f"{label}: seed B mismatch")
                        if seed_x != make_value(0x12000000, order, offset_index, repeat):
                            raise ValueError(f"{label}: seed X mismatch")
                        if dirty_a != make_value(0x20000000, major, offset_index, repeat):
                            raise ValueError(f"{label}: dirty A mismatch")
                        if dirty_b != make_value(0x21000000, major, offset_index, repeat):
                            raise ValueError(f"{label}: dirty B mismatch")
                        if dirty_x != make_value(0x22000000, major, offset_index, repeat):
                            raise ValueError(f"{label}: dirty X mismatch")
                        expected_mask = (1 if order in (0, 2, 3) else 0) | (2 if order in (1, 2, 3) else 0) | 4
                        if values[20] != expected_mask:
                            raise ValueError(f"{label}: initial dirty mask mismatch")
                        touch_observation = values[21]
                        if touch == 0 and touch_observation != 0:
                            anomalies.append(f"{label}: no-touch observation is nonzero")
                        if touch == 1:
                            expected_touch = dirty_a if expected_mask & 1 else seed_a
                            if touch_observation != expected_touch:
                                anomalies.append(f"{label}: A-touch observation mismatch")
                        if touch == 2:
                            expected_touch = dirty_b if expected_mask & 2 else seed_b
                            if touch_observation != expected_touch:
                                anomalies.append(f"{label}: B-touch observation mismatch")
                        stale_precondition = (values[22], values[23], values[24]) == (seed_a, seed_b, seed_x)
                        if not stale_precondition:
                            anomalies.append(f"{label}: uncached backing before CACHE14 is not all seeds")
                        check_control(values[31:], anomalies, label)
                        stack_probe_address = values[34]
                        stack_same_index_ab = ((stack_probe_address & CACHE_INDEX_MASK) ==
                                               (a_cached & CACHE_INDEX_MASK))
                        stack_same_index_x = ((stack_probe_address & CACHE_INDEX_MASK) ==
                                              (x_cached & CACHE_INDEX_MASK))
                        if stack_same_index_ab:
                            anomalies.append(f"{label}: stack probe address shares A/B cache index")
                        if stack_same_index_x:
                            anomalies.append(f"{label}: stack probe address shares X cache index")
                        rows.append({
                            "order": order_name,
                            "extra_touch": touch_name,
                            "operand": operand_name,
                            "offset": f"0x{byte_offset:04X}",
                            "repeat_index": repeat,
                            "execution_ordinal": expected_ordinal,
                            "addresses": {
                                "A_cached": hex32(a_cached),
                                "A_uncached": hex32(a_uncached),
                                "B_cached": hex32(b_cached),
                                "B_uncached": hex32(b_uncached),
                                "X_cached": hex32(x_cached),
                                "X_uncached": hex32(x_uncached),
                                "cache_operand": hex32(index_operand),
                                "stack_probe_address": hex32(stack_probe_address),
                            },
                            "seeds": {"A": hex32(seed_a), "B": hex32(seed_b), "X": hex32(seed_x)},
                            "dirty": {"A": hex32(dirty_a), "B": hex32(dirty_b), "X": hex32(dirty_x)},
                            "initial_dirty_mask": hex32(values[20]),
                            "touch_observation": hex32(touch_observation),
                            "before_uncached": {"A": hex32(values[22]), "B": hex32(values[23]), "X": hex32(values[24])},
                            "after_first_uncached": {"A": hex32(values[25]), "B": hex32(values[26]), "X": hex32(values[27])},
                            "after_second_uncached": {"A": hex32(values[28]), "B": hex32(values[29]), "X": hex32(values[30])},
                            "stale_backing_precondition": stale_precondition,
                            "stack_same_index_ab": stack_same_index_ab,
                            "stack_same_index_x": stack_same_index_x,
                            "classification": classify(values),
                            "control": control_dict(values[31:]),
                        })
                        expected_ordinal += 1
    if offset != HEADER.size + BUILD.ROW_COUNT * ROW.size:
        raise ValueError("row parser offset mismatch")
    record_size, end_magic = TAIL.unpack_from(data, offset)
    if (record_size, end_magic) != (EXPECTED_SIZE, END_MAGIC):
        raise ValueError("tail mismatch")
    return {
        "schema": "psprecomp.hardware-cache-index-order-result.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "captured_unreviewed",
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "source_bundle_sha256": source,
        "sequence_words_sha256": sequence,
        "trace_profile_sha256": profile,
        "module_uid": hex32(module_uid),
        "dimensions": {
            "orders": list(BUILD.ORDERS),
            "touches": list(BUILD.TOUCHES),
            "operands": list(BUILD.OPERANDS),
            "offsets": [f"0x{x:04X}" for x in BUILD.OFFSETS],
            "repeats": BUILD.REPEATS,
            "rows": BUILD.ROW_COUNT,
        },
        "anomalies": anomalies,
        "rows": rows,
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    result = normalize(args.raw, args.manifest)
    args.output.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
