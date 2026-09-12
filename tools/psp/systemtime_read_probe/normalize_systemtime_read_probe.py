#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, os, pathlib, struct, sys
HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent
spec = importlib.util.spec_from_file_location("systemtime_build", HERE / "generate_build_id.py")
BUILD = importlib.util.module_from_spec(spec); spec.loader.exec_module(BUILD)

V1_RECORD = struct.Struct("<8sII64s64s64si30I")
V1_MAGIC = b"PSPSTR01"
V1_END_MAGIC = 0x31525453
V1_FNV_OFFSET = 320
V2_MAGIC = b"PSPSTR02"
V2_END_MAGIC = 0x32525453
V2_PREFIX = struct.Struct("<8sII64s64s64si33I")
V2_ROW = struct.Struct("<28I")
V2_ROW_OFFSET = 344
V2_ROW_SIZE = 112
RESULT_UNATTEMPTED = 0x80000001
RATE_TOLERANCE_FLOOR_US = 100
RATE_TOLERANCE_DIVISOR = 20
RATE_TOLERANCE_PERCENT = 5
KIND_NAMES = {0:"busy_1000",1:"busy_10000",2:"delay_thread_1000",3:"delay_thread_10000"}
class NormalizeError(ValueError): pass

def ascii_digest(value, label):
    try: text = value.decode("ascii")
    except UnicodeDecodeError as error: raise NormalizeError(f"{label} is not ASCII") from error
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text): raise NormalizeError(f"{label} is not lowercase SHA-256")
    return text

def checksum(data, expected_size=None, checksum_offset=None):
    if expected_size is not None and len(data) != expected_size: raise NormalizeError("record size mismatch")
    if checksum_offset is None: checksum_offset = BUILD.STRUCTURAL_CHECKSUM_OFFSET
    value = 2166136261
    for index, byte in enumerate(data):
        if checksum_offset <= index < checksum_offset + 4: byte = 0
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value

def udelta32(later, earlier): return (later - earlier) & 0xffffffff
def u64(low, high): return ((high & 0xffffffff) << 32) | (low & 0xffffffff)
def udelta64(later, earlier): return (later - earlier) & 0xffffffffffffffff
def s32(value): return value - 0x100000000 if value & 0x80000000 else value

def manifest_expect(manifest, expected):
    if manifest is None: return
    if not isinstance(manifest, dict): raise NormalizeError("manifest must be a JSON object")
    for key, value in expected.items():
        if manifest.get(key) != value: raise NormalizeError(f"manifest {key} mismatch")

def paths_alias(left, right):
    left = pathlib.Path(left); right = pathlib.Path(right)
    try:
        if left.exists() and right.exists() and os.path.samefile(left, right): return True
    except OSError:
        same_file_unknown = True
    return left.resolve(strict=False) == right.resolve(strict=False)

def reject_output_alias(raw_path, manifest_path, output_path):
    if output_path is None: return
    for label, source in (("raw", raw_path), ("manifest", manifest_path)):
        if source is not None and paths_alias(output_path, source):
            raise NormalizeError(f"output aliases {label} input")

def failure_envelope(data, error):
    return {"schema": "psprecomp.systemtime-read.normalization-failure.v1", "normalization_status": "rejected",
            "raw_sha256": hashlib.sha256(data).hexdigest(), "raw_size": len(data), "raw_hex": data.hex(),
            "error": str(error)}

def parse_v1_record(data, manifest=None):
    if len(data) != BUILD.V1_RECORD_SIZE_BYTES: raise NormalizeError(f"raw size mismatch: expected {BUILD.V1_RECORD_SIZE_BYTES}, got {len(data)}")
    fields = V1_RECORD.unpack(data)
    magic, schema, payload = fields[:3]
    source, sequence, profile = fields[3:6]; uid = fields[6]; words = fields[7:]
    (read_address, completed_phase, fatal_stage, entry_status, entry_cause, entry_latch,
     count0, systemtime0, count1, count2, systemtime1, count3, count4, systemtime2, count5,
     count6, systemtime3, final_status, final_cause, final_latch, nop_short, nop_long,
     reserved0, reserved1, reserved2, reserved3, reserved4, recorded_checksum, record_size, end_magic) = words
    if magic != V1_MAGIC or schema != 1 or payload != BUILD.V1_PAYLOAD_VERSION_NUMBER: raise NormalizeError("header identity mismatch")
    if uid < 0: raise NormalizeError("module UID invalid")
    if read_address != BUILD.READ_ADDRESS: raise NormalizeError("SystemTime read address mismatch")
    if (completed_phase, fatal_stage) != (1, 0): raise NormalizeError("capture did not complete cleanly")
    if (nop_short, nop_long) != (BUILD.V1_NOP_DELAY_SHORT, BUILD.V1_NOP_DELAY_LONG): raise NormalizeError("NOP delay constants mismatch")
    if any((reserved0, reserved1, reserved2, reserved3, reserved4)): raise NormalizeError("reserved fields are nonzero")
    if record_size != BUILD.V1_RECORD_SIZE_BYTES or end_magic != V1_END_MAGIC: raise NormalizeError("tail identity mismatch")
    if checksum(data, BUILD.V1_RECORD_SIZE_BYTES, V1_FNV_OFFSET) != recorded_checksum: raise NormalizeError("structural checksum mismatch")
    source_digest, sequence_digest, profile_digest = (ascii_digest(source, "source digest"), ascii_digest(sequence, "sequence digest"), ascii_digest(profile, "trace profile digest"))
    manifest_expect(manifest, {"schema": BUILD.V1_SCHEMA, "probe_id": BUILD.V1_PROBE_ID, "payload_version": BUILD.V1_PAYLOAD_VERSION,
                               "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.V1_RECORD_SIZE_BYTES,
                               "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest,
                               "trace_profile_sha256": profile_digest})
    samples = [("immediate", count0, systemtime0, count1), ("after_64_nops", count2, systemtime1, count3),
               ("after_4096_nops", count4, systemtime2, count5), ("final", count6, systemtime3, None)]
    system_values = [systemtime0, systemtime1, systemtime2, systemtime3]
    return {"schema": "psprecomp.systemtime-read.normalized.v1", "probe_id": BUILD.V1_PROBE_ID, "payload_version": 1,
            "raw_sha256": hashlib.sha256(data).hexdigest(), "raw_size": len(data), "raw_hex": data.hex(),
            "module_uid": f"0x{uid & 0xffffffff:08X}",
            "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest, "trace_profile_sha256": profile_digest,
            "read_address": f"0x{read_address:08X}", "entry": {"status": f"0x{entry_status:08X}", "cause": f"0x{entry_cause:08X}", "interrupt_latch": entry_latch},
            "final": {"status": f"0x{final_status:08X}", "cause": f"0x{final_cause:08X}", "interrupt_latch": final_latch},
            "samples": [{"name": name, "count_before": f"0x{before:08X}", "systemtime": f"0x{time:08X}",
                         "count_after": None if after is None else f"0x{after:08X}",
                         "count_bracket_delta": None if after is None else udelta32(after, before)} for name,before,time,after in samples],
            "systemtime_deltas": [udelta32(system_values[i], system_values[i-1]) for i in range(1, 4)],
            "systemtime_non_decreasing_raw": all(system_values[i] >= system_values[i-1] for i in range(1, 4)),
            "status_or_cause_changed": (entry_status, entry_cause) != (final_status, final_cause),
            "interrupt_latch_changed": entry_latch != final_latch,
            "rate_evidence": {"usable": False, "reasons": ["v1 capture has only one long direct interval and cannot claim rate"]}}

def sample_dict(values):
    count_before, systemtime, count_after, status, cause, latch = values
    return {"count_before": f"0x{count_before:08X}", "systemtime": f"0x{systemtime:08X}",
            "count_after": f"0x{count_after:08X}", "count_bracket_delta": udelta32(count_after, count_before),
            "status": f"0x{status:08X}", "cause": f"0x{cause:08X}", "interrupt_latch": latch}

def parse_v2_record(data, manifest=None):
    if len(data) != BUILD.RECORD_SIZE_BYTES: raise NormalizeError(f"raw size mismatch: expected {BUILD.RECORD_SIZE_BYTES}, got {len(data)}")
    prefix = V2_PREFIX.unpack_from(data, 0)
    magic, schema, payload = prefix[:3]
    source, sequence, profile = prefix[3:6]
    uid = prefix[6]
    p = prefix[7:]
    (read_address, cpu_start, bus_start, cpu_end, bus_end, kind_count, repeat_count, row_count, completed_rows,
     fatal_stage, sample_addr, busy_addr, busy0, busy1, delay0, delay1, host0_open, host0_write, host0_close,
     entry_status, entry_cause, entry_latch, final_status, final_cause, final_latch,
     r0,r1,r2,r3,r4,r5,r6,r7) = p
    record_size, end_magic, recorded_checksum = struct.unpack_from("<3I", data, BUILD.RECORD_SIZE_BYTES - 12)
    if magic != V2_MAGIC or schema != 2 or payload != BUILD.PAYLOAD_VERSION_NUMBER: raise NormalizeError("header identity mismatch")
    if read_address != BUILD.READ_ADDRESS: raise NormalizeError("SystemTime read address mismatch")
    if (kind_count, repeat_count, row_count) != (BUILD.INTERVAL_KIND_COUNT, BUILD.INTERVAL_REPEAT_COUNT, BUILD.INTERVAL_ROW_COUNT): raise NormalizeError("interval constants mismatch")
    if (busy0, busy1) != BUILD.BUSY_ITERATIONS or (delay0, delay1) != BUILD.DELAY_MICROSECONDS: raise NormalizeError("interval parameter mismatch")
    if any((r0,r1,r2,r3,r4,r5,r6,r7)): raise NormalizeError("reserved fields are nonzero")
    if record_size != BUILD.RECORD_SIZE_BYTES or end_magic != V2_END_MAGIC: raise NormalizeError("tail identity mismatch")
    if checksum(data, BUILD.RECORD_SIZE_BYTES, BUILD.STRUCTURAL_CHECKSUM_OFFSET) != recorded_checksum: raise NormalizeError("structural checksum mismatch")
    source_digest, sequence_digest, profile_digest = (ascii_digest(source, "source digest"), ascii_digest(sequence, "sequence digest"), ascii_digest(profile, "trace profile digest"))
    manifest_expect(manifest, {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION,
                               "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
                               "interval_kind_count": BUILD.INTERVAL_KIND_COUNT, "interval_repeat_count": BUILD.INTERVAL_REPEAT_COUNT,
                               "interval_row_count": BUILD.INTERVAL_ROW_COUNT, "busy_iterations": list(BUILD.BUSY_ITERATIONS),
                               "delay_microseconds": list(BUILD.DELAY_MICROSECONDS), "output_path": BUILD.OUTPUT_PATH,
                               "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest,
                               "trace_profile_sha256": profile_digest})
    rows = []
    reasons = []
    delay_match_rows = 0
    delay_kinds_seen = set()
    all_freqs = [cpu_start,bus_start,cpu_end,bus_end]
    for index in range(BUILD.INTERVAL_ROW_COUNT):
        values = V2_ROW.unpack_from(data, V2_ROW_OFFSET + index * V2_ROW_SIZE)
        kind, repeat, ordinal, parameter, cpu_before, bus_before, api_before_low, api_before_high = values[:8]
        direct_before = values[8:14]
        operation_status = s32(values[14])
        direct_after = values[15:21]
        api_after_low, api_after_high, cpu_after, bus_after = values[21:25]
        reserved = values[25:28]
        if any(reserved): raise NormalizeError(f"row {index}: reserved fields are nonzero")
        api_before = u64(api_before_low, api_before_high)
        api_after = u64(api_after_low, api_after_high)
        api_delta = udelta64(api_after, api_before)
        direct_delta = udelta32(direct_after[1], direct_before[1])
        count_before_delta = udelta32(direct_before[2], direct_before[0])
        count_after_delta = udelta32(direct_after[2], direct_after[0])
        tolerance = max(RATE_TOLERANCE_FLOOR_US, api_delta // RATE_TOLERANCE_DIVISOR)
        direct_api_difference = abs(int(direct_delta) - int(api_delta)) if api_delta <= 0x7fffffff else None
        row = {"kind": kind, "kind_name": KIND_NAMES.get(kind, f"unknown_{kind}"), "repeat_index": repeat,
               "execution_ordinal": ordinal, "parameter": parameter, "cpu_freq_before_mhz": s32(cpu_before),
               "bus_freq_before_mhz": s32(bus_before), "cpu_freq_after_mhz": s32(cpu_after), "bus_freq_after_mhz": s32(bus_after),
               "api_system_before": api_before, "api_system_after": api_after, "api_system_delta_us": api_delta,
               "direct_before": sample_dict(direct_before), "direct_after": sample_dict(direct_after),
               "direct_systemtime_delta": direct_delta, "direct_api_delta_difference": direct_api_difference,
               "direct_api_tolerance_us": tolerance, "operation_status": operation_status,
               "direct_count_bracket_deltas": [count_before_delta, count_after_delta]}
        rows.append(row)
        all_freqs.extend([cpu_before,bus_before,cpu_after,bus_after])
        if ordinal != index: reasons.append(f"row {index}: ordinal mismatch")
        expected_repeat = index // BUILD.INTERVAL_KIND_COUNT
        expected_kind = index % BUILD.INTERVAL_KIND_COUNT
        if repeat != expected_repeat: reasons.append(f"row {index}: repeat index mismatch")
        if kind != expected_kind: reasons.append(f"row {index}: interval order mismatch")
        if kind not in KIND_NAMES: reasons.append(f"row {index}: unknown kind")
        expected_parameter = 1000 if kind in (0,2) else 10000
        if parameter != expected_parameter: reasons.append(f"row {index}: parameter mismatch")
        if operation_status != 0: reasons.append(f"row {index}: operation status {operation_status}")
        if api_delta == 0 or api_delta > 0x7fffffff: reasons.append(f"row {index}: unusable API SystemTimeWide delta")
        if direct_delta == 0: reasons.append(f"row {index}: zero direct SystemTime delta")
        if kind in (2,3) and api_delta < parameter: reasons.append(f"row {index}: delay interval shorter than requested delay")
        if kind in (2,3) and direct_api_difference is not None and direct_api_difference <= tolerance:
            delay_match_rows += 1; delay_kinds_seen.add(kind)
        elif kind in (2,3):
            reasons.append(f"row {index}: delay direct/API delta mismatch")
    if uid < 0: reasons.append("module UID invalid")
    if s32(host0_open) < 0: reasons.append("host0 open failed")
    if fatal_stage != 0: reasons.append(f"fatal stage {fatal_stage}")
    if completed_rows != BUILD.INTERVAL_ROW_COUNT: reasons.append(f"completed rows {completed_rows} != {BUILD.INTERVAL_ROW_COUNT}")
    signed_freqs = [s32(value) for value in all_freqs]
    if any(value <= 0 for value in signed_freqs): reasons.append("non-positive frequency reading")
    if len(set(signed_freqs[0::2])) > 1 or len(set(signed_freqs[1::2])) > 1: reasons.append("frequency readings changed")
    expected_delay_rows = BUILD.INTERVAL_REPEAT_COUNT * 2
    if delay_match_rows < expected_delay_rows or delay_kinds_seen != {2,3}: reasons.append("insufficient multi-interval delay evidence")
    if manifest is None: reasons.append("manifest required for rate evidence")
    usable = len(reasons) == 0
    delay_tolerances = [row["direct_api_tolerance_us"] for row in rows if row["kind"] in (2,3)]
    tolerance_policy = {"relative_percent": RATE_TOLERANCE_PERCENT, "relative_divisor": RATE_TOLERANCE_DIVISOR,
                        "floor_us": RATE_TOLERANCE_FLOOR_US,
                        "maximum_allowed_difference_us": max(delay_tolerances, default=None),
                        "resolution_limit": "accepted direct/API differences are at most max(100 us, 5% of each API interval); exact clock rate and 1 MHz precision are not established"}
    return {"schema": "psprecomp.systemtime-read.normalized.v2", "probe_id": BUILD.PROBE_ID, "payload_version": 2,
            "raw_sha256": hashlib.sha256(data).hexdigest(), "raw_size": len(data), "raw_hex": data.hex(),
            "module_uid": f"0x{uid & 0xffffffff:08X}",
            "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest, "trace_profile_sha256": profile_digest,
            "read_address": f"0x{read_address:08X}", "sample_function_address": f"0x{sample_addr:08X}", "busy_loop_address": f"0x{busy_addr:08X}",
            "frequency_start_end_mhz": {"cpu_start": s32(cpu_start), "bus_start": s32(bus_start), "cpu_end": s32(cpu_end), "bus_end": s32(bus_end)},
            "host0_results_recorded_before_write": {"open": s32(host0_open), "write": s32(host0_write), "close": s32(host0_close)},
            "output_persistence": {"qualified": False, "reason": "raw record snapshot precedes sceIoWrite/sceIoClose results and module_start return"},
            "entry": {"status": f"0x{entry_status:08X}", "cause": f"0x{entry_cause:08X}", "interrupt_latch": entry_latch},
            "final": {"status": f"0x{final_status:08X}", "cause": f"0x{final_cause:08X}", "interrupt_latch": final_latch},
            "interval_constants": {"kind_count": kind_count, "repeat_count": repeat_count, "row_count": row_count,
                                   "busy_iterations": [busy0,busy1], "delay_microseconds": [delay0,delay1]},
            "completed_rows": completed_rows, "fatal_stage": fatal_stage, "rows": rows,
            "rate_evidence": {"usable": usable, "claim": "direct 0xbc600000 deltas match SystemTimeWide microseconds across all repeated delay intervals within max(100 us, 5%)" if usable else None,
                              "reasons": [] if usable else reasons,
                              "tolerance_policy": tolerance_policy,
                              "observation_limits": ["no reset epoch claim", "no exact syscall or sampling latency claim", "no alarm, acknowledgement, or interrupt-delivery claim", "no exact clock rate or 1 MHz precision claim", "not fitted from a single interval"]}}

def parse_record(data, manifest=None):
    if len(data) >= 8 and data[:8] == V1_MAGIC: return parse_v1_record(data, manifest)
    if len(data) >= 8 and data[:8] == V2_MAGIC: return parse_v2_record(data, manifest)
    raise NormalizeError("unknown SystemTime read magic")

def main():
    parser = argparse.ArgumentParser(); parser.add_argument("raw", type=pathlib.Path); parser.add_argument("--manifest", type=pathlib.Path); parser.add_argument("--output", type=pathlib.Path); args = parser.parse_args()
    data = None
    try:
        reject_output_alias(args.raw, args.manifest, args.output)
        data = args.raw.read_bytes()
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None
        text = json.dumps(parse_record(data, manifest), indent=2, sort_keys=True) + "\n"
        if args.output: args.output.write_bytes(text.encode("utf-8"))
        else: print(text, end="")
    except (OSError, json.JSONDecodeError, NormalizeError) as error:
        envelope = None if data is None else (json.dumps(failure_envelope(data, error), indent=2, sort_keys=True) + "\n")
        if data is not None and args.output:
            try: args.output.write_bytes(envelope.encode("utf-8"))
            except OSError: pass
        elif envelope is not None:
            print(envelope, end="")
        print(f"systemtime-read normalization failed: {error}", file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())
