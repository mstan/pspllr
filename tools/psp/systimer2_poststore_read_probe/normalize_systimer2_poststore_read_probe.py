#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, pathlib, struct, sys
HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("systimer2_poststore_build", HERE / "generate_build_id.py")
BUILD = importlib.util.module_from_spec(spec); spec.loader.exec_module(BUILD)
RECORD = struct.Struct("<8sII64s64s64si30I")
MAGIC = b"PSPS2PR1"; END_MAGIC = 0x31525453; FNV_OFFSET = 320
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
def parse_record(data, manifest=None):
    if len(data) != BUILD.RECORD_SIZE_BYTES: raise NormalizeError(f"raw size mismatch: expected {BUILD.RECORD_SIZE_BYTES}, got {len(data)}")
    fields = RECORD.unpack(data); magic, schema, payload = fields[:3]; source, sequence, profile = fields[3:6]; uid = fields[6]; words = fields[7:]
    (read_address, completed_phase, fatal_stage, entry_status, entry_cause, entry_latch, snapshot_data, snapshot_numerator, snapshot_denominator, poststore_data, restore_data, restore_numerator, restore_denominator, final_data, final_status, final_cause, final_latch, *tail) = words
    reserved = tail[:10]; recorded_checksum, record_size, end_magic = tail[10:]
    if magic != MAGIC or schema != 1 or payload != BUILD.PAYLOAD_VERSION_NUMBER: raise NormalizeError("header identity mismatch")
    if uid < 0: raise NormalizeError("module UID invalid")
    if read_address != BUILD.READ_ADDRESS: raise NormalizeError("systimer2 post-store read address mismatch")
    if (completed_phase, fatal_stage) != (1, 0): raise NormalizeError("capture did not complete cleanly")
    if any(reserved): raise NormalizeError("reserved fields are nonzero")
    if record_size != BUILD.RECORD_SIZE_BYTES or end_magic != END_MAGIC: raise NormalizeError("tail identity mismatch")
    if checksum(data) != recorded_checksum: raise NormalizeError("structural checksum mismatch")
    source_digest, sequence_digest, profile_digest = (ascii_digest(source, "source digest"), ascii_digest(sequence, "sequence digest"), ascii_digest(profile, "trace profile digest"))
    if manifest is not None:
        expected = {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION, "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES, "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest, "trace_profile_sha256": profile_digest}
        for key, value in expected.items():
            if manifest.get(key) != value: raise NormalizeError(f"manifest {key} mismatch")
    values = {"snapshot": {"data": snapshot_data, "numerator": snapshot_numerator, "denominator": snapshot_denominator}, "poststore_data": poststore_data, "restore_readback": {"data": restore_data, "numerator": restore_numerator, "denominator": restore_denominator}, "final_data": final_data}
    return {"schema": "psprecomp.systimer2-poststore-read.normalized.v1", "probe_id": BUILD.PROBE_ID, "raw_sha256": hashlib.sha256(data).hexdigest(), "raw_size": len(data), "module_uid": f"0x{uid & 0xffffffff:08X}", "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest, "trace_profile_sha256": profile_digest, "read_address": f"0x{read_address:08X}", "entry": {"status": f"0x{entry_status:08X}", "cause": f"0x{entry_cause:08X}", "interrupt_latch": entry_latch}, "final": {"status": f"0x{final_status:08X}", "cause": f"0x{final_cause:08X}", "interrupt_latch": final_latch}, "raw_registers": {key: ({subkey: f"0x{subvalue:08X}" for subkey, subvalue in value.items()} if isinstance(value, dict) else f"0x{value:08X}") for key, value in values.items()}, "status_or_cause_changed": (entry_status, entry_cause) != (final_status, final_cause), "interrupt_latch_changed": entry_latch != final_latch}
def main():
    parser = argparse.ArgumentParser(); parser.add_argument("raw", type=pathlib.Path); parser.add_argument("--manifest", type=pathlib.Path); parser.add_argument("--output", type=pathlib.Path); args = parser.parse_args()
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None; text = json.dumps(parse_record(args.raw.read_bytes(), manifest), indent=2, sort_keys=True) + "\n"
        if args.output: args.output.write_bytes(text.encode("utf-8"))
        else: print(text, end="")
    except (OSError, json.JSONDecodeError, NormalizeError) as error: print(f"systimer2 post-store normalization failed: {error}", file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())