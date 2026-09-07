#!/usr/bin/env python3
import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct

HERE = pathlib.Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location("cache_create_dirty_build", HERE / "generate_build_id.py")
BUILD = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(BUILD)

MAGIC = b"PSPCCD01"
END_MAGIC = 0x31444343
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 7)
ROW = struct.Struct("<" + "I" * 405)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + BUILD.ROW_COUNT * ROW.size + TAIL.size
CACHE_PHYS_MASK = 0x1FFFFFFF
CACHE_INDEX_MASK = 0x1FC0
CACHE_LINE_BYTES = 64
CACHE_INDEX_DELTA = 0x2000

ARRAYS = {
    "seed_t": 30,
    "dirty_t": 46,
    "seed_a": 62,
    "dirty_a": 78,
    "seed_b": 94,
    "dirty_b": 110,
    "before_t": 126,
    "before_a": 142,
    "before_b": 158,
    "after18_t": 174,
    "after18_a": 190,
    "after18_b": 206,
    "cached18_t": 222,
    "eviction_probe_t": 238,
    "after14_1_t": 254,
    "after14_1_a": 270,
    "after14_1_b": 286,
    "after14_2_t": 302,
    "after14_2_a": 318,
    "after14_2_b": 334,
    "sdk_cleanup_t": 350,
    "sdk_cleanup_a": 366,
    "sdk_cleanup_b": 382,
}
X_BASE = 398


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


def line(values, name):
    offset = ARRAYS[name]
    return values[offset:offset + 16]


def hex_line(values):
    return [hex32(value) for value in values]


def make_value(base, major, offset_index, repeat, word_index):
    return (base | (major << 12) | (offset_index << 8) |
            (repeat << 4) | word_index) & 0xFFFFFFFF


def expected_line(base, major, offset_index, repeat):
    return tuple(make_value(base | (word_index << 16), major,
                            offset_index, repeat, word_index)
                 for word_index in range(16))


def alias_pair(cached, uncached, label):
    if cached & 0xE0000000 != 0x80000000:
        raise ValueError(f"{label}: cached alias is not KSEG0")
    if uncached & 0xE0000000 != 0xA0000000:
        raise ValueError(f"{label}: uncached alias is not KSEG1")
    if (cached & CACHE_PHYS_MASK) != (uncached & CACHE_PHYS_MASK):
        raise ValueError(f"{label}: cached/uncached physical mismatch")


def same_index(a, b):
    return (a & CACHE_INDEX_MASK) == (b & CACHE_INDEX_MASK)


def control_dict(values):
    names = ("entry_interrupt", "disabled_interrupt", "restored_interrupt",
             "stack_probe_address", "reserved1", "reserved2", "reserved3")
    return {name: hex32(value) for name, value in zip(names, values)}


def classify(values):
    result = {}
    for name in ("t", "a", "b"):
        seed = line(values, f"seed_{name}")
        dirty = line(values, f"dirty_{name}")
        result[f"{name.upper()}_after18_matches_seed"] = line(values, f"after18_{name}") == seed
        result[f"{name.upper()}_after18_matches_dirty"] = line(values, f"after18_{name}") == dirty
        result[f"{name.upper()}_cached18_matches_seed"] = line(values, f"cached18_{name}") == seed if name == "t" else None
        result[f"{name.upper()}_after14_1_matches_dirty"] = line(values, f"after14_1_{name}") == dirty
        result[f"{name.upper()}_after14_2_matches_dirty"] = line(values, f"after14_2_{name}") == dirty
        result[f"{name.upper()}_sdk_matches_dirty"] = line(values, f"sdk_cleanup_{name}") == dirty
    result["cached_t_after18_first_word_matches_line"] = values[22] == line(values, "cached18_t")[0]
    result["X_after18_matches_seed"] = values[X_BASE + 3] == values[X_BASE]
    result["X_after18_matches_dirty"] = values[X_BASE + 3] == values[X_BASE + 1]
    result["X_after14_1_matches_seed"] = values[X_BASE + 4] == values[X_BASE]
    result["X_after14_2_matches_seed"] = values[X_BASE + 5] == values[X_BASE]
    result["X_sdk_matches_dirty"] = values[X_BASE + 6] == values[X_BASE + 1]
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
    magic, schema_version, payload_version = fields[:3]
    if (magic, schema_version, payload_version) != (MAGIC, 1, int(BUILD.PAYLOAD_VERSION)):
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
    if dims != (len(BUILD.CASES), len(BUILD.TOUCHES), len(BUILD.OFFSETS), BUILD.REPEATS, BUILD.ROW_COUNT):
        raise ValueError("record dimensions mismatch")
    if (completed, fatal_stage) != (BUILD.ROW_COUNT, 0):
        raise ValueError("capture completion gate failed")

    rows = []
    anomalies = []
    ordinals = set()
    offset = HEADER.size
    expected_ordinal = 0
    for repeat in range(BUILD.REPEATS):
        for case_kind, case_name in enumerate(BUILD.CASES):
            for touch, touch_name in enumerate(BUILD.TOUCHES):
                for offset_index, byte_offset in enumerate(BUILD.OFFSETS):
                    values = ROW.unpack_from(data, offset)
                    offset += ROW.size
                    label = f"row case={case_name} touch={touch_name} offset={byte_offset:#x} repeat={repeat}"
                    if values[:5] != (case_kind, touch, byte_offset, repeat, expected_ordinal):
                        raise ValueError(f"{label}: coordinate mismatch")
                    if expected_ordinal in ordinals:
                        raise ValueError("duplicate execution ordinal")
                    ordinals.add(expected_ordinal)
                    (anchor_cached, anchor_uncached, target_cached, target_uncached,
                     a_cached, a_uncached, b_cached, b_uncached, x_cached, x_uncached,
                     cache18_base, cache18_effective, cache14_index) = values[5:18]
                    for cached, uncached, name in ((anchor_cached, anchor_uncached, "anchor"),
                                                   (target_cached, target_uncached, "target"),
                                                   (a_cached, a_uncached, "A"),
                                                   (b_cached, b_uncached, "B"),
                                                   (x_cached, x_uncached, "X")):
                        alias_pair(cached, uncached, f"{label} {name}")
                    if target_cached != anchor_cached + CACHE_LINE_BYTES:
                        raise ValueError(f"{label}: target is not anchor+64")
                    if cache18_base != anchor_cached + 5:
                        raise ValueError(f"{label}: CACHE18 base is not anchor+5")
                    if cache18_effective != target_cached + 4:
                        raise ValueError(f"{label}: CACHE18 effective is not target+4")
                    if cache18_effective != ((cache18_base + 63) & 0xFFFFFFFF):
                        raise ValueError(f"{label}: CACHE18 base+imm mismatch")
                    if a_cached != target_cached + CACHE_INDEX_DELTA:
                        raise ValueError(f"{label}: A is not target+0x2000")
                    if b_cached != target_cached + 2 * CACHE_INDEX_DELTA:
                        raise ValueError(f"{label}: B is not target+0x4000")
                    if x_cached != anchor_cached + 2 * CACHE_LINE_BYTES:
                        raise ValueError(f"{label}: X is not anchor+128")
                    if not (same_index(target_cached, a_cached) and same_index(target_cached, b_cached)):
                        raise ValueError(f"{label}: T/A/B are not same-index")
                    if same_index(target_cached, x_cached):
                        raise ValueError(f"{label}: X is not off-index")
                    if cache14_index != target_cached:
                        raise ValueError(f"{label}: CACHE14 index address is not target")
                    setup_count, valid_mask, dirty_mask = values[18:21]
                    expected_setup = 2 if case_kind == 2 else (1 if case_kind == 3 else 0)
                    if setup_count != expected_setup:
                        raise ValueError(f"{label}: setup CACHE14 count mismatch")
                    expected_valid = (1 if case_kind in (0, 1) else
                                      (2 if case_kind == 3 and touch == 1 else
                                       4 if case_kind == 3 else
                                       6 if case_kind in (4, 5) else 0))
                    expected_dirty = 8 | (1 if case_kind == 1 else 0) | (expected_valid if case_kind in (3, 5) else 0)
                    if (valid_mask, dirty_mask) != (expected_valid, expected_dirty):
                        raise ValueError(f"{label}: initial mask mismatch")
                    major = case_kind * len(BUILD.TOUCHES) + touch
                    expected = {
                        "seed_t": expected_line(0x10000000, case_kind, offset_index, repeat),
                        "dirty_t": expected_line(0x20000000, major, offset_index, repeat),
                        "eviction_probe_t": expected_line(0x28000000, major, offset_index, repeat),
                        "seed_a": expected_line(0x30000000, case_kind, offset_index, repeat),
                        "dirty_a": expected_line(0x40000000, major, offset_index, repeat),
                        "seed_b": expected_line(0x50000000, case_kind, offset_index, repeat),
                        "dirty_b": expected_line(0x60000000, major, offset_index, repeat),
                    }
                    for name, expected_values in expected.items():
                        if line(values, name) != expected_values:
                            raise ValueError(f"{label}: {name} mismatch")
                    expected_x = make_value(0x70000000, case_kind, offset_index, repeat, 0)
                    expected_dirty_x = make_value(0x71000000, major, offset_index, repeat, 0)
                    if (values[X_BASE], values[X_BASE + 1]) != (expected_x, expected_dirty_x):
                        raise ValueError(f"{label}: X seed/dirty mismatch")
                    touch_observation = values[21]
                    if touch == 0 and touch_observation != 0:
                        anomalies.append(f"{label}: no-touch observation is nonzero")
                    if touch == 1:
                        if case_kind in (0, 1):
                            expected_touch = line(values, "dirty_t")[0] if case_kind == 1 else line(values, "seed_t")[0]
                        elif case_kind in (2, 3, 5):
                            expected_touch = line(values, "dirty_a")[0]
                        else:
                            expected_touch = line(values, "seed_a")[0]
                        if touch_observation != expected_touch:
                            anomalies.append(f"{label}: touch observation mismatch")
                    if case_kind == 2:
                        expected_before_a = line(values, "dirty_a")
                        expected_before_b = line(values, "dirty_b")
                    elif case_kind == 3 and touch == 0:
                        expected_before_a = line(values, "dirty_a")
                        expected_before_b = line(values, "seed_b")
                    elif case_kind == 3:
                        expected_before_a = line(values, "seed_a")
                        expected_before_b = line(values, "dirty_b")
                    else:
                        expected_before_a = line(values, "seed_a")
                        expected_before_b = line(values, "seed_b")
                    before_precondition = (line(values, "before_t") == line(values, "seed_t") and
                                           line(values, "before_a") == expected_before_a and
                                           line(values, "before_b") == expected_before_b and
                                           values[X_BASE + 2] == values[X_BASE])
                    if not before_precondition:
                        anomalies.append(f"{label}: immediate before backing precondition unexpected")
                    if values[22] != line(values, "cached18_t")[0]:
                        anomalies.append(f"{label}: cached target first-word observation mismatch")
                    if values[X_BASE + 3] != values[X_BASE]:
                        anomalies.append(f"{label}: off-index X changed before CACHE14 cleanup")
                    if values[X_BASE + 4] != values[X_BASE]:
                        anomalies.append(f"{label}: off-index X changed after first CACHE14 cleanup")
                    if values[X_BASE + 5] != values[X_BASE]:
                        anomalies.append(f"{label}: off-index X changed after second CACHE14 cleanup")
                    if values[X_BASE + 6] != values[X_BASE + 1]:
                        anomalies.append(f"{label}: SDK cleanup did not write back dirty off-index X")
                    control = values[23:30]
                    entry, disabled, restored, stack_probe, reserved1, reserved2, reserved3 = control
                    if disabled != 0:
                        anomalies.append(f"{label}: interrupt disable observation is nonzero")
                    if restored != entry:
                        anomalies.append(f"{label}: interrupt latch restore mismatch")
                    if (reserved1, reserved2, reserved3) != (0, 0, 0):
                        anomalies.append(f"{label}: reserved control fields are nonzero")
                    stack_same_index_tab = same_index(stack_probe, target_cached)
                    stack_same_index_x = same_index(stack_probe, x_cached)
                    if stack_same_index_tab:
                        anomalies.append(f"{label}: stack probe address shares T/A/B cache index")
                    if stack_same_index_x:
                        anomalies.append(f"{label}: stack probe address shares X cache index")
                    rows.append({
                        "case": case_name,
                        "last_touch": touch_name,
                        "offset": f"0x{byte_offset:04X}",
                        "repeat_index": repeat,
                        "execution_ordinal": expected_ordinal,
                        "addresses": {
                            "anchor_cached": hex32(anchor_cached),
                            "anchor_uncached": hex32(anchor_uncached),
                            "target_cached": hex32(target_cached),
                            "target_uncached": hex32(target_uncached),
                            "A_cached": hex32(a_cached),
                            "A_uncached": hex32(a_uncached),
                            "B_cached": hex32(b_cached),
                            "B_uncached": hex32(b_uncached),
                            "X_cached": hex32(x_cached),
                            "X_uncached": hex32(x_uncached),
                            "cache18_base": hex32(cache18_base),
                            "cache18_immediate": 63,
                            "cache18_effective_address": hex32(cache18_effective),
                            "cache14_index_address": hex32(cache14_index),
                            "stack_probe_address": hex32(stack_probe),
                        },
                        "setup_cache14_count": setup_count,
                        "initial_valid_mask": hex32(valid_mask),
                        "initial_dirty_mask": hex32(dirty_mask),
                        "touch_observation": hex32(touch_observation),
                        "cached_t_after18_first_word": hex32(values[22]),
                        "lines": {name: hex_line(line(values, name)) for name in ARRAYS},
                        "x_values": {
                            "seed": hex32(values[X_BASE]),
                            "dirty": hex32(values[X_BASE + 1]),
                            "before": hex32(values[X_BASE + 2]),
                            "after18": hex32(values[X_BASE + 3]),
                            "after14_1": hex32(values[X_BASE + 4]),
                            "after14_2": hex32(values[X_BASE + 5]),
                            "sdk_cleanup": hex32(values[X_BASE + 6]),
                        },
                        "stack_same_index_tab": stack_same_index_tab,
                        "stack_same_index_x": stack_same_index_x,
                        "before_backing_precondition": before_precondition,
                        "classification": classify(values),
                        "control": control_dict(control),
                    })
                    expected_ordinal += 1
    record_size, end_magic = TAIL.unpack_from(data, offset)
    if (record_size, end_magic) != (EXPECTED_SIZE, END_MAGIC):
        raise ValueError("tail mismatch")
    return {
        "schema": "psprecomp.hardware-cache-create-dirty-result.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "captured_unreviewed",
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "source_bundle_sha256": source,
        "sequence_words_sha256": sequence,
        "trace_profile_sha256": profile,
        "module_uid": hex32(module_uid),
        "dimensions": {
            "cases": list(BUILD.CASES),
            "touches": list(BUILD.TOUCHES),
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
    args.output.write_bytes((json.dumps(result, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())