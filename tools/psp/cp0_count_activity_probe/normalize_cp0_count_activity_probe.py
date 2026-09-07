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


BUILD = load("cp0_count_activity_build", HERE / "generate_build_id.py")
MAGIC = b"PSPCTA01"
END_MAGIC = 0x31414354
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 27)
LIFECYCLE = struct.Struct("<" + "i" * 12 + "I" * 10)
ROW = struct.Struct("<" + "I" * 19)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = BUILD.RECORD_SIZE_BYTES
MODE_NAMES = {0: "baseline_no_worker", 1: "worker_active"}


class NormalizeError(ValueError):
    """The captured CP0 Count activity record violates the versioned binary schema."""


def hex32(value):
    return f"0x{value & 0xFFFFFFFF:08X}"


def u64(low, high):
    return ((high & 0xFFFFFFFF) << 32) | (low & 0xFFFFFFFF)


def unsigned_delta(after, before):
    return (after - before) & 0xFFFFFFFF


def ascii_digest(raw, label):
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise NormalizeError(f"{label} is not ascii") from error
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        raise NormalizeError(f"{label} is not a lowercase sha256 digest")
    return text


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
    if (magic, schema_version, payload_version) != (MAGIC, 1, BUILD.PAYLOAD_VERSION_NUMBER):
        raise NormalizeError("header identity mismatch")
    source_digest = ascii_digest(header[3], "source digest")
    sequence_digest = ascii_digest(header[4], "sequence digest")
    trace_digest = ascii_digest(header[5], "trace profile digest")
    module_uid = header[6]
    words = header[7:]
    (cpu_start, bus_start, cpu_end, bus_end, mode_count, repeat_count,
     row_count, delay_us, completed_rows, fatal_stage, read_count32_address,
     worker_spin_address, worker_state_address, row_array_address,
     lifecycle_address, *reserved) = words
    if len(reserved) != 12 or any(value != 0 for value in reserved):
        raise NormalizeError("reserved header words changed")
    if (mode_count, repeat_count, row_count, delay_us) != (BUILD.MODE_COUNT, BUILD.REPEATS, BUILD.ROW_COUNT, BUILD.DELAY_MICROSECONDS):
        raise NormalizeError("dimension header mismatch")
    if completed_rows > BUILD.ROW_COUNT:
        raise NormalizeError("completed row count exceeds record rows")
    anomalies = []
    add_frequency_anomalies(anomalies, "record start", cpu_start, bus_start)
    add_frequency_anomalies(anomalies, "record end", cpu_end, bus_end)
    if cpu_start != cpu_end:
        anomalies.append("record: cpu frequency changed between start and end")
    if bus_start != bus_end:
        anomalies.append("record: bus frequency changed between start and end")

    lifecycle_values = LIFECYCLE.unpack_from(data, offset)
    offset += LIFECYCLE.size
    lifecycle_keys = [
        "parent_thread_uid", "parent_priority", "requested_worker_priority",
        "worker_thread_uid", "worker_observed_uid", "worker_observed_priority",
        "worker_start_status", "wait_thread_end_status",
        "terminate_thread_status", "fallback_wait_thread_end_status",
        "worker_exit_status", "delete_thread_status", "final_stop_flag",
        "final_worker_iterations", "completed_rows", "fatal_stage",
        "worker_cleanup_complete", "worker_thread_owned", "worker_max_iterations",
        "worker_exit_reason", "reserved0", "reserved1",
    ]
    lifecycle = dict(zip(lifecycle_keys, lifecycle_values))
    if lifecycle["reserved0"] != 0 or lifecycle["reserved1"] != 0:
        raise NormalizeError("reserved lifecycle words changed")
    if lifecycle["completed_rows"] != completed_rows:
        raise NormalizeError("lifecycle completed rows mismatch")
    if lifecycle["fatal_stage"] != fatal_stage:
        raise NormalizeError("lifecycle fatal stage mismatch")
    if completed_rows < BUILD.ROW_COUNT:
        anomalies.append(f"probe completed only {completed_rows} of {BUILD.ROW_COUNT} rows")
    if completed_rows == BUILD.ROW_COUNT and fatal_stage != 0:
        anomalies.append(f"fatal stage set after full row completion: {fatal_stage}")
    if completed_rows >= BUILD.REPEATS:
        if lifecycle["requested_worker_priority"] != lifecycle["parent_priority"] + 1:
            anomalies.append("worker priority request is not parent+1")
        if lifecycle["worker_observed_uid"] != lifecycle["worker_thread_uid"]:
            anomalies.append("worker observed uid does not match created uid")
        if lifecycle["worker_observed_priority"] != lifecycle["requested_worker_priority"]:
            anomalies.append("worker observed priority does not match requested lower priority")
        if lifecycle["worker_start_status"] != 0:
            anomalies.append("worker start did not succeed")
        if lifecycle["wait_thread_end_status"] != 0:
            anomalies.append("worker did not end through normal wait")
        if lifecycle["delete_thread_status"] != 0:
            anomalies.append("worker delete did not succeed")
        if lifecycle["worker_cleanup_complete"] != 1 or lifecycle["worker_thread_owned"] != 0:
            anomalies.append("owned worker cleanup did not complete; module unload must be refused")
        if lifecycle["worker_max_iterations"] != BUILD.WORKER_MAX_ITERATIONS:
            anomalies.append("worker max-iteration budget changed")
        if lifecycle["worker_exit_reason"] != 0:
            anomalies.append("worker exited through max-iteration budget rather than stop flag")
        if lifecycle["final_stop_flag"] != 1:
            anomalies.append("worker stop flag was not left set")
        if lifecycle["final_worker_iterations"] == 0:
            anomalies.append("worker recorded zero total iterations")

    rows = []
    for ordinal in range(BUILD.ROW_COUNT):
        values = ROW.unpack_from(data, offset)
        offset += ROW.size
        if ordinal >= completed_rows:
            if any(value != 0 for value in values):
                raise NormalizeError(f"uncompleted row {ordinal} is not zero-filled")
            continue
        (mode, repeat, row_ordinal, row_delay, raw_before, sys_before_low,
         sys_before_high, worker_before, delay_status, raw_after,
         sys_after_low, sys_after_high, worker_after, worker_delta,
         cpu_before, bus_before, cpu_after, bus_after, worker_uid) = values
        expected_mode = BUILD.MODE_BASELINE_NO_WORKER if ordinal < BUILD.REPEATS else BUILD.MODE_WORKER_ACTIVE
        expected_repeat = ordinal if ordinal < BUILD.REPEATS else ordinal - BUILD.REPEATS
        if (mode, repeat, row_ordinal, row_delay) != (expected_mode, expected_repeat, ordinal, BUILD.DELAY_MICROSECONDS):
            raise NormalizeError(f"row coordinate mismatch at {ordinal}")
        if worker_delta != unsigned_delta(worker_after, worker_before):
            raise NormalizeError(f"worker delta mismatch at {ordinal}")
        sys_before = u64(sys_before_low, sys_before_high)
        sys_after = u64(sys_after_low, sys_after_high)
        if sys_after < sys_before:
            anomalies.append(f"row {ordinal}: SystemTimeWide bracket decreased")
        add_frequency_anomalies(anomalies, f"row {ordinal} before", cpu_before, bus_before)
        add_frequency_anomalies(anomalies, f"row {ordinal} after", cpu_after, bus_after)
        if cpu_before != cpu_after:
            anomalies.append(f"row {ordinal}: cpu frequency changed")
        if bus_before != bus_after:
            anomalies.append(f"row {ordinal}: bus frequency changed")
        if delay_status != 0:
            anomalies.append(f"row {ordinal}: DelayThread returned 0x{delay_status:08X}")
        if mode == BUILD.MODE_BASELINE_NO_WORKER:
            if worker_uid != 0:
                anomalies.append(f"row {ordinal}: baseline row has worker uid")
            if worker_delta != 0:
                anomalies.append(f"row {ordinal}: worker iterations changed during baseline")
        else:
            if worker_uid != (lifecycle["worker_thread_uid"] & 0xFFFFFFFF):
                anomalies.append(f"row {ordinal}: active row worker uid mismatch")
            if worker_delta == 0:
                anomalies.append(f"row {ordinal}: worker did not advance during active delay")
        rows.append({
            "mode": mode,
            "mode_name": MODE_NAMES.get(mode, "unknown"),
            "repeat_index": repeat,
            "execution_ordinal": row_ordinal,
            "delay_microseconds": row_delay,
            "raw_before": hex32(raw_before),
            "raw_after": hex32(raw_after),
            "raw_delta": unsigned_delta(raw_after, raw_before),
            "system_time_before": sys_before,
            "system_time_after": sys_after,
            "system_time_delta": sys_after - sys_before,
            "worker_iterations_before": worker_before,
            "worker_iterations_after": worker_after,
            "worker_iteration_delta": worker_delta,
            "cpu_freq_before_mhz": cpu_before,
            "bus_freq_before_mhz": bus_before,
            "cpu_freq_after_mhz": cpu_after,
            "bus_freq_after_mhz": bus_after,
            "delay_status": hex32(delay_status),
            "worker_thread_uid": hex32(worker_uid),
        })
    record_size, end_magic = TAIL.unpack_from(data, offset)
    offset += TAIL.size
    if offset != len(data) or record_size != EXPECTED_SIZE or end_magic != END_MAGIC:
        raise NormalizeError("tail identity mismatch")
    if manifest is not None:
        expected = {
            "schema": BUILD.SCHEMA,
            "probe_id": BUILD.PROBE_ID,
            "payload_version": BUILD.PAYLOAD_VERSION,
            "mode_count": BUILD.MODE_COUNT,
            "repeats": BUILD.REPEATS,
            "delay_microseconds": BUILD.DELAY_MICROSECONDS,
            "row_count": BUILD.ROW_COUNT,
            "record_size_bytes": EXPECTED_SIZE,
            "worker_max_iterations": BUILD.WORKER_MAX_ITERATIONS,
            "source_bundle_sha256": source_digest,
            "sequence_words_sha256": sequence_digest,
            "trace_profile_sha256": trace_digest,
        }
        for key, value in expected.items():
            if manifest.get(key) != value:
                raise NormalizeError(f"manifest {key} mismatch")
    return {
        "schema": "psprecomp.cp0-count-activity.normalized.v1",
        "probe_id": BUILD.PROBE_ID,
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "raw_size": len(data),
        "source_bundle_sha256": source_digest,
        "sequence_words_sha256": sequence_digest,
        "trace_profile_sha256": trace_digest,
        "module_uid": hex32(module_uid & 0xFFFFFFFF),
        "frequencies": {"cpu_start_mhz": cpu_start, "bus_start_mhz": bus_start, "cpu_end_mhz": cpu_end, "bus_end_mhz": bus_end},
        "entrypoints": {"read_count32": hex32(read_count32_address), "worker_spin": hex32(worker_spin_address), "worker_state": hex32(worker_state_address), "rows": hex32(row_array_address), "lifecycle": hex32(lifecycle_address)},
        "dimensions": {"modes": ["baseline_no_worker", "worker_active"], "repeats": BUILD.REPEATS, "delay_microseconds": BUILD.DELAY_MICROSECONDS, "row_count": BUILD.ROW_COUNT},
        "completed_rows": completed_rows,
        "fatal_stage": fatal_stage,
        "lifecycle": {key: (hex32(value) if key.endswith("uid") or key.endswith("status") or key.endswith("stage") or key.startswith("reserved") else value) for key, value in lifecycle.items()},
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
        print(f"cp0-count-activity normalization failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
