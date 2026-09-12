#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, pathlib, struct, sys
HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("systimer0_poststore_build", HERE / "generate_build_id.py")
BUILD = importlib.util.module_from_spec(spec); spec.loader.exec_module(BUILD)
RECORD = struct.Struct("<8sII64s64s64si28I")
MAGIC = b"PSPS0PR1"; END_MAGIC = 0x31525453; FNV_OFFSET = 312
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
def hex32(value): return f"0x{value:08X}"
def parse_record(data, manifest=None):
    if len(data) != BUILD.RECORD_SIZE_BYTES: raise NormalizeError(f"raw size mismatch: expected {BUILD.RECORD_SIZE_BYTES}, got {len(data)}")
    fields = RECORD.unpack(data); magic, schema, payload = fields[:3]; source, sequence, profile = fields[3:6]; uid = fields[6]; words = fields[7:]
    (base, completed, fatal, entry_status, entry_cause, entry_latch, original0, original8, originalc, stored0, stored8, storedc, post_store0, restore_attempt0, restore_readback0, restore_attempt8, restore_readback8, restore_attemptc, restore_readbackc, post_restore0, post_restore8, post_restorec, final_status, final_cause, final_latch, recorded_checksum, record_size, end_magic) = words
    if magic != MAGIC or schema != 1 or payload != BUILD.PAYLOAD_VERSION_NUMBER: raise NormalizeError("header identity mismatch")
    if uid < 0: raise NormalizeError("module UID invalid")
    if base != BUILD.BASE_ADDRESS: raise NormalizeError("SYSTIMER0 base address mismatch")
    if (completed, fatal) != (1, 0): raise NormalizeError("capture did not complete cleanly")
    if (stored0, stored8, storedc) != (0x80000000, 0xffffffff, 0xffffffff): raise NormalizeError("firmware store constants mismatch")
    if (restore_attempt0, restore_attempt8, restore_attemptc) != (original0, original8, originalc): raise NormalizeError("restoration attempt does not match original values")
    if record_size != BUILD.RECORD_SIZE_BYTES or end_magic != END_MAGIC: raise NormalizeError("tail identity mismatch")
    if checksum(data) != recorded_checksum: raise NormalizeError("structural checksum mismatch")
    source_digest, sequence_digest, profile_digest = (ascii_digest(source, "source digest"), ascii_digest(sequence, "sequence digest"), ascii_digest(profile, "trace profile digest"))
    if manifest is not None:
        expected = {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION, "base_address": BUILD.BASE_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES, "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest, "trace_profile_sha256": profile_digest}
        for key, value in expected.items():
            if manifest.get(key) != value: raise NormalizeError(f"manifest {key} mismatch")
    return {"schema": "psprecomp.systimer0-poststore-read.normalized.v1", "probe_id": BUILD.PROBE_ID, "raw_sha256": hashlib.sha256(data).hexdigest(), "raw_size": len(data), "module_uid": hex32(uid), "source_bundle_sha256": source_digest, "sequence_words_sha256": sequence_digest, "trace_profile_sha256": profile_digest, "base_address": hex32(base), "entry": {"status": hex32(entry_status), "cause": hex32(entry_cause), "interrupt_latch": hex32(entry_latch)}, "original": {"at_0": hex32(original0), "at_8": hex32(original8), "at_c": hex32(originalc)}, "firmware_stores": {"at_0": hex32(stored0), "at_8": hex32(stored8), "at_c": hex32(storedc)}, "post_store_read_at_0": hex32(post_store0), "restoration": {"attempted": {"at_0": hex32(restore_attempt0), "at_8": hex32(restore_attempt8), "at_c": hex32(restore_attemptc)}, "readbacks": {"at_0": hex32(restore_readback0), "at_8": hex32(restore_readback8), "at_c": hex32(restore_readbackc)}, "post_values": {"at_0": hex32(post_restore0), "at_8": hex32(post_restore8), "at_c": hex32(post_restorec)}, "post_values_match_original": (post_restore0, post_restore8, post_restorec) == (original0, original8, originalc)}, "final": {"status": hex32(final_status), "cause": hex32(final_cause), "interrupt_latch": hex32(final_latch)}, "status_or_cause_changed": (entry_status, entry_cause) != (final_status, final_cause), "interrupt_latch_changed": entry_latch != final_latch}
def main():
    parser = argparse.ArgumentParser(); parser.add_argument("raw", type=pathlib.Path); parser.add_argument("--manifest", type=pathlib.Path); parser.add_argument("--output", type=pathlib.Path); args = parser.parse_args()
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None; text = json.dumps(parse_record(args.raw.read_bytes(), manifest), indent=2, sort_keys=True) + "\n"
        if args.output: args.output.write_text(text, encoding="utf-8")
        else: print(text, end="")
    except (OSError, json.JSONDecodeError, NormalizeError) as error: print(f"SYSTIMER0 post-store normalization failed: {error}", file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())
