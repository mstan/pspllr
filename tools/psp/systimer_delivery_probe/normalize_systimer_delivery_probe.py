#!/usr/bin/env python3
import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("build", HERE / "generate_build_id.py")
BUILD = importlib.util.module_from_spec(spec); spec.loader.exec_module(BUILD)
RECORD = struct.Struct("<8sII64s64s64s" + "I" * 46)
MAGIC = b"PSPSTD01"; END_MAGIC = 0x31525453; FNV_OFFSET = 380
RESULT_UNATTEMPTED = 0x80000000
CLEANUP_ALL = 7
COMPARE_VALUE = 65535
WAIT_ITERATIONS = 2000000
EXPECTED_TIMER_INDEX = 1
PHASE_RECORD_READY = 7
WAIT_CALLBACK_OBSERVED = 1
class NormalizeError(ValueError): pass

def checksum(data):
    if len(data) != BUILD.RECORD_SIZE_BYTES: raise NormalizeError("record size mismatch")
    value = 2166136261
    for index, byte in enumerate(data):
        if FNV_OFFSET <= index < FNV_OFFSET + 4: byte = 0
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value

def digest(value, label):
    try: text = value.decode("ascii")
    except UnicodeDecodeError as error: raise NormalizeError(f"{label} is not ASCII") from error
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        raise NormalizeError(f"{label} is not lowercase SHA-256")
    return text

def s32(value):
    return value - 0x100000000 if value & 0x80000000 else value

def hex32(value):
    return f"0x{value & 0xffffffff:08X}"

def result(value):
    signed = s32(value)
    return {"raw": hex32(value), "value": signed, "attempted": value != RESULT_UNATTEMPTED}

def parse_record(data, manifest=None):
    if len(data) != BUILD.RECORD_SIZE_BYTES:
        raise NormalizeError(f"raw size mismatch: expected {BUILD.RECORD_SIZE_BYTES}, got {len(data)}")
    structural_errors = []
    fields = RECORD.unpack(data); magic, schema, payload = fields[:3]; source, import_map, profile = fields[3:6]
    words = fields[6:]
    (uid, record_address, allocation, timer_id, timer_index, compare_value, wait_iterations, set_handler, start,
     callback_count, first_timer_id, first_timer_count, first_common, first_unknown,
     first_status, first_cause, first_latch, last_timer_id, last_timer_count,
     last_common, last_unknown, last_status, last_cause, last_latch, cleanup_clear,
     cleanup_stop, cleanup_free, cleanup_attempted, cleanup_succeeded, phase,
     first_failure_stage, first_failure_result, wait_outcome, output_open_attempted,
     output_open_result, *tail) = words
    reserved, recorded_checksum, record_size, end_magic = tail[:8], tail[8], tail[9], tail[10]
    if magic != MAGIC: structural_errors.append("record magic mismatch")
    if schema != 1: structural_errors.append("schema_version mismatch")
    if payload != BUILD.PAYLOAD_VERSION_NUMBER: structural_errors.append("payload_version mismatch")
    if record_size != BUILD.RECORD_SIZE_BYTES: structural_errors.append("record_size tail mismatch")
    if end_magic != END_MAGIC: structural_errors.append("end_magic tail mismatch")
    if checksum(data) != recorded_checksum: structural_errors.append("structural checksum mismatch")
    if any(reserved): structural_errors.append("reserved fields are nonzero")
    try:
        source_digest = digest(source, "source digest")
        import_digest = digest(import_map, "import-map digest")
        profile_digest = digest(profile, "trace-profile digest")
    except NormalizeError as error:
        structural_errors.append(str(error))
        source_digest, import_digest, profile_digest = source.hex(), import_map.hex(), profile.hex()
    if manifest is not None:
        expected = {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION,
                    "record_size_bytes": BUILD.RECORD_SIZE_BYTES, "source_bundle_sha256": source_digest,
                    "import_map_sha256": import_digest, "trace_profile_sha256": profile_digest}
        for key, value in expected.items():
            if manifest.get(key) != value: structural_errors.append(f"manifest {key} mismatch")
    cleanup_results = {
        "clear_handler": result(cleanup_clear),
        "stop": result(cleanup_stop),
        "free": result(cleanup_free),
    }
    cleanup_complete = (
        cleanup_attempted == CLEANUP_ALL and cleanup_succeeded == CLEANUP_ALL and
        cleanup_clear == 0 and cleanup_stop == 0 and cleanup_free == 0
    )
    delivery_observed = (
        not structural_errors and s32(uid) >= 0 and s32(allocation) >= 0 and
        timer_id == allocation and timer_index == EXPECTED_TIMER_INDEX and
        (timer_id & 3) == timer_index and
        compare_value == COMPARE_VALUE and wait_iterations == WAIT_ITERATIONS and
        set_handler == 0 and start == 0 and callback_count == 1 and
        first_timer_id == timer_id and last_timer_id == timer_id and
        first_common == record_address and last_common == record_address and
        first_timer_count == last_timer_count and first_unknown == last_unknown and
        first_status == last_status and first_cause == last_cause and first_latch == last_latch and
        wait_outcome == WAIT_CALLBACK_OBSERVED and phase == PHASE_RECORD_READY and
        first_failure_stage == 0 and first_failure_result == 0 and cleanup_complete and
        output_open_attempted == 1 and s32(output_open_result) >= 0
    )
    return {"schema": "psprecomp.systimer-delivery.normalized.v1", "probe_id": BUILD.PROBE_ID,
            "status": "lossless_structural_decode_with_errors" if structural_errors else "lossless_structural_decode_observations_uninterpreted",
            "structural_errors": structural_errors,
            "raw_sha256": hashlib.sha256(data).hexdigest(), "raw_size": len(data), "raw_hex": data.hex(),
            "module_uid": hex32(uid), "record_address": hex32(record_address),
            "source_bundle_sha256": source_digest,
            "import_map_sha256": import_digest, "trace_profile_sha256": profile_digest,
            "allocation_result": result(allocation), "timer_id": result(timer_id),
            "timer_index": timer_index, "compare_value": compare_value,
            "wait_iterations": wait_iterations, "set_handler_result": result(set_handler),
            "start_result": result(start),
            "callback": {
                "count": callback_count,
                "first": {"timer_id": result(first_timer_id), "timer_count": first_timer_count,
                          "common": hex32(first_common), "unknown": first_unknown,
                          "status": hex32(first_status), "cause": hex32(first_cause),
                          "interrupt_latch": first_latch},
                "last": {"timer_id": result(last_timer_id), "timer_count": last_timer_count,
                         "common": hex32(last_common), "unknown": last_unknown,
                         "status": hex32(last_status), "cause": hex32(last_cause),
                         "interrupt_latch": last_latch}},
            "cleanup": {**cleanup_results, "attempted_mask": cleanup_attempted,
                        "succeeded_mask": cleanup_succeeded},
            "cleanup_complete": cleanup_complete, "delivery_observed": delivery_observed,
            "completed_phase": phase, "first_failure_stage": first_failure_stage,
            "first_failure_result": result(first_failure_result), "wait_outcome": wait_outcome,
            "output": {"open_attempted": output_open_attempted,
                       "open_result": result(output_open_result)},
            "limits": [
                "callback Status, Cause, and interrupt-latch values are read-only context captured inside the firmware callback",
                "callback Cause may already reflect firmware acknowledgement or handler-side state by the time the probe reads it",
                "delivery_observed is false for structural errors, setup failures, callback timer/common mismatches, cleanup failures, repeated callbacks, non-SYSTIMER1 allocations, and incomplete host0 open evidence",
            ]}

def main():
    parser = argparse.ArgumentParser(); parser.add_argument("raw", type=pathlib.Path); parser.add_argument("--manifest", type=pathlib.Path); parser.add_argument("--output", type=pathlib.Path); args = parser.parse_args()
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None
        text = json.dumps(parse_record(args.raw.read_bytes(), manifest), indent=2, sort_keys=True) + "\n"
        if args.output: args.output.write_text(text, encoding="utf-8", newline="\n")
        else: print(text, end="")
    except (OSError, json.JSONDecodeError, NormalizeError) as error:
        print(f"SYSTIMER delivery normalization failed: {error}", file=sys.stderr); return 2
    return 0

if __name__ == "__main__": raise SystemExit(main())
