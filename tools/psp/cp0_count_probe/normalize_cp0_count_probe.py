#!/usr/bin/env python3
import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


BUILD = load("cp0_count_build", HERE / "generate_build_id.py")
MAGIC = b"PSPCNT01"
END_MAGIC = 0x31435443
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 41)
SPACING_ROW = struct.Struct("<" + "I" * 8)
SANDWICH_ROW = struct.Struct("<" + "I" * 14)
INTERVAL_ROW = struct.Struct("<" + "I" * 16)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = BUILD.RECORD_SIZE_BYTES
SPACING_NAMES = {0: "0_nops", 1: "1_nop", 4: "4_nops", 16: "16_nops"}
SANDWICH_NAMES = {0: "kernel_count32", 1: "kernel_count64", 2: "system_time_wide"}
INTERVAL_NAMES = {0: "busy_1000", 1: "busy_10000", 2: "delay_thread_1000", 3: "delay_thread_10000"}


class NormalizeError(ValueError):
    """The captured CP0 Count record violates the versioned binary schema."""


def hex32(value):
    return f"0x{value & 0xFFFFFFFF:08X}"


def u64(low, high):
    return ((high & 0xFFFFFFFF) << 32) | (low & 0xFFFFFFFF)


def ascii_digest(raw, label):
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise NormalizeError(f"{label} is not ascii") from error
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        raise NormalizeError(f"{label} is not a lowercase sha256 digest")
    return text


def unsigned_delta(after, before):
    return (after - before) & 0xFFFFFFFF


def count_in_modular_window(value, start, end):
    return unsigned_delta(value, start) <= unsigned_delta(end, start)


def add_frequency_anomalies(anomalies, label, cpu, bus):
    if cpu == 0 or (cpu & 0x80000000):
        anomalies.append(f"{label}: cpu frequency is not a positive signed reading")
    if bus == 0 or (bus & 0x80000000):
        anomalies.append(f"{label}: bus frequency is not a positive signed reading")


def parse_record(data, manifest=None):
    if len(data) != EXPECTED_SIZE:
        raise NormalizeError(f"record size mismatch: expected {EXPECTED_SIZE}, got {len(data)}")
    offset = 0
    header = HEADER.unpack_from(data, offset)
    offset += HEADER.size
    magic, schema_version, payload_version = header[:3]
    if magic != MAGIC or schema_version != 1 or payload_version != BUILD.PAYLOAD_VERSION_NUMBER:
        raise NormalizeError("header identity mismatch")
    source_digest = ascii_digest(header[3], "source digest")
    sequence_digest = ascii_digest(header[4], "sequence digest")
    trace_digest = ascii_digest(header[5], "trace profile digest")
    module_uid = header[6]
    words = header[7:]
    (cpu_freq_start, bus_freq_start, cpu_freq_end, bus_freq_end,
     spacing_row_count, sandwich_row_count, interval_row_count,
     completed_spacing, completed_sandwich, completed_interval, fatal_stage,
     read_count32_address, spacing0_address, spacing1_address,
     spacing4_address, spacing16_address, busy_loop_address,
     spacing0, spacing1, spacing4, spacing16,
     busy1000, busy10000, delay1000, delay10000, *reserved) = words
    if len(reserved) != 16 or any(value != 0 for value in reserved):
        raise NormalizeError("reserved header words changed")
    if (spacing_row_count, sandwich_row_count, interval_row_count) != (BUILD.SPACING_ROW_COUNT, BUILD.SANDWICH_ROW_COUNT, BUILD.INTERVAL_ROW_COUNT):
        raise NormalizeError("row counts mismatch")
    if (completed_spacing, completed_sandwich, completed_interval) != (BUILD.SPACING_ROW_COUNT, BUILD.SANDWICH_ROW_COUNT, BUILD.INTERVAL_ROW_COUNT):
        raise NormalizeError("completed row counts mismatch")
    if fatal_stage != 0:
        raise NormalizeError(f"fatal stage {fatal_stage}")
    if (spacing0, spacing1, spacing4, spacing16) != BUILD.SPACINGS:
        raise NormalizeError("spacing values mismatch")
    if (busy1000, busy10000) != BUILD.BUSY_ITERATIONS:
        raise NormalizeError("busy iteration values mismatch")
    if (delay1000, delay10000) != BUILD.DELAY_MICROSECONDS:
        raise NormalizeError("delay values mismatch")

    anomalies = []
    add_frequency_anomalies(anomalies, "record start", cpu_freq_start, bus_freq_start)
    add_frequency_anomalies(anomalies, "record end", cpu_freq_end, bus_freq_end)
    if cpu_freq_start != cpu_freq_end:
        anomalies.append("record: cpu frequency changed between start and end")
    if bus_freq_start != bus_freq_end:
        anomalies.append("record: bus frequency changed between start and end")

    spacing_rows = []
    ordinal = 0
    for repeat in range(BUILD.SPACING_REPEATS):
        for spacing in BUILD.SPACINGS:
            row = SPACING_ROW.unpack_from(data, offset)
            offset += SPACING_ROW.size
            if row[0] != spacing or row[1] != repeat or row[2] != ordinal:
                raise NormalizeError(f"spacing coordinate mismatch at {ordinal}")
            delta01 = unsigned_delta(row[4], row[3])
            delta12 = unsigned_delta(row[5], row[4])
            if row[6] != delta01 or row[7] != delta12:
                raise NormalizeError(f"spacing delta mismatch at {ordinal}")
            spacing_rows.append({
                "spacing_nops": spacing,
                "spacing_name": SPACING_NAMES[spacing],
                "repeat_index": repeat,
                "execution_ordinal": ordinal,
                "count0": hex32(row[3]),
                "count1": hex32(row[4]),
                "count2": hex32(row[5]),
                "delta01": delta01,
                "delta12": delta12,
            })
            ordinal += 1

    sandwich_rows = []
    ordinal = 0
    for repeat in range(BUILD.SANDWICH_REPEATS):
        for kind in BUILD.SANDWICH_KINDS:
            row = SANDWICH_ROW.unpack_from(data, offset)
            offset += SANDWICH_ROW.size
            if row[0] != kind or row[1] != repeat or row[2] != ordinal:
                raise NormalizeError(f"sandwich coordinate mismatch at {ordinal}")
            if row[13] != 0:
                raise NormalizeError(f"sandwich status mismatch at {ordinal}")
            before_time = u64(row[7], row[8])
            after_time = u64(row[9], row[10])
            value64 = u64(row[4], row[5])
            if after_time < before_time:
                anomalies.append(f"sandwich {ordinal}: SystemTimeWide outer bracket decreased")
            add_frequency_anomalies(anomalies, f"sandwich {ordinal}", row[11], row[12])
            if kind == 0:
                if row[5] != 0:
                    anomalies.append(f"sandwich {ordinal}: Count32 wrapper returned nonzero high word")
                if not count_in_modular_window(row[4], row[3], row[6]):
                    anomalies.append(f"sandwich {ordinal}: Count32 value is outside raw Count bracket")
            elif kind == 1:
                if not count_in_modular_window(row[4], row[3], row[6]):
                    anomalies.append(f"sandwich {ordinal}: Count64 low word is outside raw Count bracket")
            else:
                if value64 < before_time or value64 > after_time:
                    anomalies.append(f"sandwich {ordinal}: SystemTimeWide value is outside outer SystemTime bracket")
            sandwich_rows.append({
                "kind": kind,
                "kind_name": SANDWICH_NAMES[kind],
                "repeat_index": repeat,
                "execution_ordinal": ordinal,
                "raw_before": hex32(row[3]),
                "value_low": hex32(row[4]),
                "value_high": hex32(row[5]),
                "value_u64": value64,
                "raw_after": hex32(row[6]),
                "raw_delta": unsigned_delta(row[6], row[3]),
                "system_time_before": before_time,
                "system_time_after": after_time,
                "system_time_delta": after_time - before_time,
                "cpu_freq_mhz": row[11],
                "bus_freq_mhz": row[12],
            })
            ordinal += 1

    interval_rows = []
    ordinal = 0
    for repeat in range(BUILD.INTERVAL_REPEATS):
        for kind in BUILD.INTERVAL_KINDS:
            row = INTERVAL_ROW.unpack_from(data, offset)
            offset += INTERVAL_ROW.size
            expected_parameter = 1000 if kind in (0, 2) else 10000
            if row[0] != kind or row[1] != repeat or row[2] != ordinal or row[3] != expected_parameter:
                raise NormalizeError(f"interval coordinate mismatch at {ordinal}")
            if row[14] != 0 or row[15] != 0:
                raise NormalizeError(f"interval status/reserved mismatch at {ordinal}")
            before_time = u64(row[7], row[8])
            after_time = u64(row[10], row[11])
            if after_time < before_time:
                anomalies.append(f"interval {ordinal}: SystemTimeWide bracket decreased")
            add_frequency_anomalies(anomalies, f"interval {ordinal} before", row[4], row[5])
            add_frequency_anomalies(anomalies, f"interval {ordinal} after", row[12], row[13])
            if row[4] != row[12]:
                anomalies.append(f"interval {ordinal}: cpu frequency changed")
            if row[5] != row[13]:
                anomalies.append(f"interval {ordinal}: bus frequency changed")
            interval_rows.append({
                "kind": kind,
                "kind_name": INTERVAL_NAMES[kind],
                "repeat_index": repeat,
                "execution_ordinal": ordinal,
                "parameter": row[3],
                "cpu_freq_before_mhz": row[4],
                "bus_freq_before_mhz": row[5],
                "raw_before": hex32(row[6]),
                "system_time_before": before_time,
                "raw_after": hex32(row[9]),
                "system_time_after": after_time,
                "raw_delta": unsigned_delta(row[9], row[6]),
                "system_time_delta": after_time - before_time,
                "cpu_freq_after_mhz": row[12],
                "bus_freq_after_mhz": row[13],
            })
            ordinal += 1

    record_size, end_magic = TAIL.unpack_from(data, offset)
    offset += TAIL.size
    if offset != len(data) or record_size != EXPECTED_SIZE or end_magic != END_MAGIC:
        raise NormalizeError("tail identity mismatch")
    if manifest is not None:
        expected = {
            "schema": BUILD.SCHEMA,
            "probe_id": BUILD.PROBE_ID,
            "payload_version": BUILD.PAYLOAD_VERSION,
            "spacing_rows": BUILD.SPACING_ROW_COUNT,
            "sandwich_rows": BUILD.SANDWICH_ROW_COUNT,
            "interval_rows": BUILD.INTERVAL_ROW_COUNT,
            "record_size_bytes": EXPECTED_SIZE,
            "source_bundle_sha256": source_digest,
            "sequence_words_sha256": sequence_digest,
            "trace_profile_sha256": trace_digest,
        }
        for key, value in expected.items():
            if manifest.get(key) != value:
                raise NormalizeError(f"manifest {key} mismatch")
    return {
        "schema": "psprecomp.cp0-count.normalized.v1",
        "probe_id": BUILD.PROBE_ID,
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "raw_size": len(data),
        "source_bundle_sha256": source_digest,
        "sequence_words_sha256": sequence_digest,
        "trace_profile_sha256": trace_digest,
        "module_uid": hex32(module_uid & 0xFFFFFFFF),
        "frequencies": {
            "cpu_start_mhz": cpu_freq_start,
            "bus_start_mhz": bus_freq_start,
            "cpu_end_mhz": cpu_freq_end,
            "bus_end_mhz": bus_freq_end,
        },
        "entrypoints": {
            "read_count32": hex32(read_count32_address),
            "spacing0": hex32(spacing0_address),
            "spacing1": hex32(spacing1_address),
            "spacing4": hex32(spacing4_address),
            "spacing16": hex32(spacing16_address),
            "busy_loop": hex32(busy_loop_address),
        },
        "dimensions": {
            "spacings": list(BUILD.SPACINGS),
            "spacing_repeats": BUILD.SPACING_REPEATS,
            "sandwich_kinds": [SANDWICH_NAMES[k] for k in BUILD.SANDWICH_KINDS],
            "sandwich_repeats": BUILD.SANDWICH_REPEATS,
            "interval_kinds": [INTERVAL_NAMES[k] for k in BUILD.INTERVAL_KINDS],
            "interval_repeats": BUILD.INTERVAL_REPEATS,
        },
        "spacing_rows": spacing_rows,
        "sandwich_rows": sandwich_rows,
        "interval_rows": interval_rows,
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
        print(f"cp0-count normalization failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
