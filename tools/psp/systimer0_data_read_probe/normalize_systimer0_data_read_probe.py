#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, pathlib, struct, sys
HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("systimer0_data_build", HERE / "generate_build_id.py")
BUILD = importlib.util.module_from_spec(spec); spec.loader.exec_module(BUILD)
RECORD = struct.Struct("<8sII64s64s64si30I")
MAGIC = b"PSPS0DR1"; END_MAGIC = 0x31525453; FNV_OFFSET = 320
class NormalizeError(ValueError): pass
def ascii_digest(value, label):
    try: text = value.decode("ascii")
    except UnicodeDecodeError as error: raise NormalizeError(f"{label} is not ASCII") from error
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text): raise NormalizeError(f"{label} is not lowercase SHA-256")
    return text
def checksum(data):
    if len(data) != BUILD.RECORD_SIZE_BYTES: raise NormalizeError("record size mismatch")
    value = 2166136261
    for index, byte in enumerate(data):
        if FNV_OFFSET <= index < FNV_OFFSET + 4: byte = 0
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value
def udelta(later, earlier): return (later - earlier) & 0xffffffff
def parse_record(data, manifest=None):
    if len(data) != BUILD.RECORD_SIZE_BYTES: raise NormalizeError(f"raw size mismatch: expected {BUILD.RECORD_SIZE_BYTES}, got {len(data)}")
    fields = RECORD.unpack(data); magic, schema, payload = fields[:3]; source, sequence, profile = fields[3:6]; uid = fields[6]; words = fields[7:]
    (read_address, completed_phase, fatal_stage, entry_status, entry_cause, entry_latch, count0, data0, count1, count2, data1, count3, count4, data2, count5, count6, data3, final_status, final_cause, final_latch, nop_short, nop_long, reserved0, reserved1, reserved2, reserved3, reserved4, recorded_checksum, record_size, end_magic) = words
    if magic != MAGIC or schema != 1 or payload != BUILD.PAYLOAD_VERSION_NUMBER: raise NormalizeError("header identity mismatch")
    if uid < 0: raise NormalizeError("module UID invalid")
    if read_address != BUILD.READ_ADDRESS: raise NormalizeError("SYSTIMER0 data read address mismatch")
    if (completed_phase, fatal_stage) != (1, 0): raise NormalizeError("capture did not complete cleanly")
    if (nop_short, nop_long) != (BUILD.NOP_DELAY_SHORT, BUILD.NOP_DELAY_LONG): raise NormalizeError("NOP delay constants mismatch")
    if any((reserved0, reserved1, reserved2, reserved3, reserved4)): raise NormalizeError("reserved fields are nonzero")
    if record_size != BUILD.RECORD_SIZE_BYTES or end_magic != END_MAGIC: raise NormalizeError("tail identity mismatch")
    if checksum(data) != recorded_checksum: raise NormalizeError("structural checksum mismatch")
    source_digest, sequence_digest, profile_digest = (ascii_digest(source, "source digest"), ascii_digest(sequence, "sequence digest"), ascii_digest(profile, "trace profile digest"))
    if manifest is not None:
        expected = {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION, "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES, "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest, "trace_profile_sha256": profile_digest}
        for key, value in expected.items():
            if manifest.get(key) != value: raise NormalizeError(f"manifest {key} mismatch")
    samples = [("immediate", count0, data0, count1), ("after_64_nops", count2, data1, count3), ("after_4096_nops", count4, data2, count5), ("final", count6, data3, None)]
    values = [data0, data1, data2, data3]
    return {"schema": "psprecomp.systimer0-data-read.normalized.v1", "probe_id": BUILD.PROBE_ID, "raw_sha256": hashlib.sha256(data).hexdigest(), "raw_size": len(data), "module_uid": f"0x{uid & 0xffffffff:08X}", "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest, "trace_profile_sha256": profile_digest, "read_address": f"0x{read_address:08X}", "entry": {"status": f"0x{entry_status:08X}", "cause": f"0x{entry_cause:08X}", "interrupt_latch": entry_latch}, "final": {"status": f"0x{final_status:08X}", "cause": f"0x{final_cause:08X}", "interrupt_latch": final_latch}, "samples": [{"name": name, "count_before": f"0x{before:08X}", "systimer0_data": f"0x{value:08X}", "count_after": None if after is None else f"0x{after:08X}", "count_bracket_delta": None if after is None else udelta(after, before)} for name, before, value, after in samples], "systimer0_data_deltas": [udelta(values[i], values[i-1]) for i in range(1, 4)], "systimer0_data_non_decreasing_raw": all(values[i] >= values[i-1] for i in range(1, 4)), "status_or_cause_changed": (entry_status, entry_cause) != (final_status, final_cause), "interrupt_latch_changed": entry_latch != final_latch}
def main():
    parser = argparse.ArgumentParser(); parser.add_argument("raw", type=pathlib.Path); parser.add_argument("--manifest", type=pathlib.Path); parser.add_argument("--output", type=pathlib.Path); args = parser.parse_args()
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None; text = json.dumps(parse_record(args.raw.read_bytes(), manifest), indent=2, sort_keys=True) + "\n"
        if args.output: args.output.write_bytes(text.encode("utf-8"))
        else: print(text, end="")
    except (OSError, json.JSONDecodeError, NormalizeError) as error: print(f"SYSTIMER0 data-read normalization failed: {error}", file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())
