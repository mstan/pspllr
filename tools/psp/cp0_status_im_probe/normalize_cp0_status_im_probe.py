#!/usr/bin/env python3
"""Fail-closed normalizer for the CP0 Status IM-mask probe."""
import argparse
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent

def load_build():
    spec = importlib.util.spec_from_file_location("psprecomp_cp0_status_im_build", HERE / "generate_build_id.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

BUILD = load_build()
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 9)
ROW = struct.Struct("<" + "I" * 28)
TAIL = struct.Struct("<II")
EXPECTED_SIZE = HEADER.size + BUILD.ROW_COUNT * ROW.size + TAIL.size
END_MAGIC = 0x30494D53
IM_MASK = 0x0000FF00
NON_IM_MASK = 0xFFFF00FF

class StatusImError(ValueError):
    """A CP0 Status IM capture record failed normalization checks."""

def hex32(value):
    return f"0x{value & 0xFFFFFFFF:08X}"

def ascii_digest(raw, name):
    text = raw.decode("ascii")
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        raise StatusImError(f"{name} is not lowercase SHA-256")
    return text

def expected_row(ordinal):
    return 0 if ordinal < 2 else 4, ordinal & 1

def parse(data, manifest=None):
    if len(data) != EXPECTED_SIZE:
        raise StatusImError(f"record size {len(data)} does not match expected {EXPECTED_SIZE}")
    if HEADER.size != BUILD.HEADER_SIZE_BYTES or ROW.size != BUILD.ROW_SIZE_BYTES:
        raise StatusImError("parser/build layout mismatch")
    fields = HEADER.unpack_from(data, 0)
    (magic, schema_version, payload_version, source_raw, sequence_raw, profile_raw, module_uid, row_count,
     completed_rows, fatal_stage, entry_irq, entry_status, entry_cause, final_irq, final_status, final_cause) = fields
    if magic != b"PSPC0IM1" or schema_version != 1 or payload_version != BUILD.PAYLOAD_VERSION_NUMBER:
        raise StatusImError("record identity mismatch")
    if row_count != BUILD.ROW_COUNT or completed_rows != BUILD.ROW_COUNT or fatal_stage != 0:
        raise StatusImError("record completion/fatal mismatch")
    source_sha = ascii_digest(source_raw, "source_bundle_sha256")
    sequence_sha = ascii_digest(sequence_raw, "sequence_words_sha256")
    profile_sha = ascii_digest(profile_raw, "trace_profile_sha256")
    if manifest is not None:
        expected = {
            "schema": BUILD.SCHEMA,
            "probe_id": BUILD.PROBE_ID,
            "payload_version": BUILD.PAYLOAD_VERSION,
            "row_count": BUILD.ROW_COUNT,
            "row_size_bytes": BUILD.ROW_SIZE_BYTES,
            "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
            "source_bundle_sha256": source_sha,
            "sequence_words_sha256": sequence_sha,
            "trace_profile_sha256": profile_sha,
        }
        for key, value in expected.items():
            if manifest.get(key) != value:
                raise StatusImError(f"manifest {key} mismatch")
    rows = []
    names = [
        "observation_delay_nops", "repeat_index", "ordinal", "entry_status_snapshot", "entry_cause_snapshot",
        "entry_irq_snapshot", "status_before_prepare", "cause_before_prepare", "irq_before_prepare",
        "prepare_requested", "prepare_observed_status", "prepare_observed_cause", "status_before_init",
        "cause_before_init", "irq_before_init", "init_requested", "init_observed_status", "init_observed_cause",
        "status_before_enable", "cause_before_enable", "irq_before_enable", "enable_requested",
        "enable_observed_status", "enable_observed_cause", "restored_status", "restored_cause",
        "irq_after_status_restore", "fatal_stage",
    ]
    offset = HEADER.size
    for ordinal in range(BUILD.ROW_COUNT):
        values = ROW.unpack_from(data, offset)
        offset += ROW.size
        row = dict(zip(names, values))
        expected_delay, expected_repeat = expected_row(ordinal)
        if (row["observation_delay_nops"], row["repeat_index"], row["ordinal"]) != (expected_delay, expected_repeat, ordinal):
            raise StatusImError(f"row {ordinal} coordinate mismatch")
        if row["entry_status_snapshot"] != entry_status or row["entry_cause_snapshot"] != entry_cause or row["entry_irq_snapshot"] != entry_irq:
            raise StatusImError(f"row {ordinal} entry snapshot mismatch")
        for key in ("irq_before_prepare", "irq_before_init", "irq_before_enable", "irq_after_status_restore"):
            if row[key] != 0:
                raise StatusImError(f"row {ordinal} {key} was not disabled")
        if row["fatal_stage"] != 0:
            raise StatusImError(f"row {ordinal} fatal stage set")
        expected_prepare = row["status_before_prepare"] & NON_IM_MASK
        if row["prepare_requested"] != expected_prepare:
            raise StatusImError(f"row {ordinal} prepare request mismatch")
        expected_init = (row["status_before_init"] & NON_IM_MASK) | 0x00000400
        if row["init_requested"] != expected_init:
            raise StatusImError(f"row {ordinal} init request mismatch")
        expected_enable = row["status_before_enable"] | 0x00008000
        if row["enable_requested"] != expected_enable:
            raise StatusImError(f"row {ordinal} enable request mismatch")
        for key in ("prepare_requested", "init_requested", "enable_requested"):
            if (row[key] & NON_IM_MASK) != (entry_status & NON_IM_MASK):
                raise StatusImError(f"row {ordinal} {key} changed non-IM bits")
        if row["restored_status"] != entry_status:
            raise StatusImError(f"row {ordinal} restore did not read back entry Status")
        out = dict(row)
        for key, value in list(out.items()):
            if key not in ("observation_delay_nops", "repeat_index", "ordinal", "entry_irq_snapshot", "irq_before_prepare", "irq_before_init", "irq_before_enable", "irq_after_status_restore"):
                out[key] = hex32(value)
        out["observed"] = {
            "prepare_im_zero": (row["prepare_observed_status"] & IM_MASK) == 0,
            "init_im_0400": (row["init_observed_status"] & IM_MASK) == 0x00000400,
            "enable_im_8400": (row["enable_observed_status"] & IM_MASK) == 0x00008400,
            "prepare_non_im_matches_entry": (row["prepare_observed_status"] & NON_IM_MASK) == (entry_status & NON_IM_MASK),
            "init_non_im_matches_entry": (row["init_observed_status"] & NON_IM_MASK) == (entry_status & NON_IM_MASK),
            "enable_non_im_matches_entry": (row["enable_observed_status"] & NON_IM_MASK) == (entry_status & NON_IM_MASK),
        }
        rows.append(out)
    record_size, end_magic = TAIL.unpack_from(data, offset)
    if record_size != EXPECTED_SIZE or end_magic != END_MAGIC:
        raise StatusImError("record tail mismatch")
    if final_status != entry_status or final_irq != entry_irq:
        raise StatusImError("final Status/IRQ restore mismatch")
    return {
        "schema": "psprecomp.cp0-status-im-probe.normalized.v1",
        "probe_id": BUILD.PROBE_ID,
        "status": "captured_structurally_valid_observations_uninterpreted",
        "module_uid": hex32(module_uid),
        "row_count": row_count,
        "record_size_bytes": record_size,
        "source_bundle_sha256": source_sha,
        "sequence_words_sha256": sequence_sha,
        "trace_profile_sha256": profile_sha,
        "entry_irq": entry_irq,
        "entry_status": hex32(entry_status),
        "entry_cause": hex32(entry_cause),
        "final_irq": final_irq,
        "final_status": hex32(final_status),
        "final_cause": hex32(final_cause),
        "rows": rows,
        "limits": [
            "measures only IM-byte Status writes derived from entry Status",
            "immediate and delayed readback values are raw observations, not parser-imposed expected outcomes",
            "does not prove interrupt delivery or generalized CP0 readback hazard timing",
            "does not write Count, Compare, INTC MMIO, cache, LL/SC, SYSCALL, BREAK, or ERET",
        ],
    }

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("record", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None
        result = parse(args.record.read_bytes(), manifest)
        text = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.output:
            args.output.write_text(text, encoding="utf-8")
        else:
            print(text, end="")
    except (OSError, ValueError, StatusImError) as error:
        print(f"cp0-status-im normalize failed: {error}", file=sys.stderr)
        return 2
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
