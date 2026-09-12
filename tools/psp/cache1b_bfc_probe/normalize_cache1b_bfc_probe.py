#!/usr/bin/env python3
"""Lossless normalizer for a raw CACHE1B BFC probe record.

Structural failures never produce a repaired record: they produce a failure
envelope that preserves the raw bytes verbatim.  Every hypothesis (a)-(h) is
evaluated separately and reported by name, and the top-level classification is
claimed only when all of them hold for every row.
"""

import argparse
import hashlib
import importlib.util
import json
import os
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location(
    "psprecomp_c1b_build_id_normalize", HERE / "generate_build_id.py"
)
BUILD = importlib.util.module_from_spec(_spec)
sys.modules["psprecomp_c1b_build_id_normalize"] = BUILD
_spec.loader.exec_module(BUILD)

LAYOUT = BUILD.LAYOUT
RECORD_SIZE = BUILD.RECORD_SIZE_BYTES
ROW_SIZE = BUILD.ROW_SIZE_BYTES
ROW_COUNT = BUILD.ROW_COUNT
CHECKSUM_OFFSET = LAYOUT["C1B_REC_STRUCTURAL_CHECKSUM"]
LINE_WORDS = LAYOUT["C1B_LINE_WORDS"]
LINE_MASK = LAYOUT["C1B_LINE_ADDRESS_MASK"]
SET_INDEX_BITS = LAYOUT["C1B_SET_INDEX_BITS"]
TAG_SHIFT = LAYOUT["C1B_TAG_ADDRESS_SHIFT"]
STATE_SHIFT = LAYOUT["C1B_TAG_STATE_SHIFT"]
STATE_MASK = LAYOUT["C1B_TAG_STATE_MASK"]

CLASSIFICATION = "bfc_miss_no_fill_no_evict_no_writeback"

RECORD_SCALARS = (
    ("module_uid", "C1B_REC_MODULE_UID", True),
    ("record_address", "C1B_REC_RECORD_ADDRESS", False),
    ("buffer_base", "C1B_REC_BUFFER_BASE", False),
    ("buffer_size", "C1B_REC_BUFFER_SIZE", False),
    ("buffer_p", "C1B_REC_BUFFER_P", False),
    ("buffer_end", "C1B_REC_BUFFER_END", False),
    ("a_cached", "C1B_REC_A_CACHED", False),
    ("b_cached", "C1B_REC_B_CACHED", False),
    ("a_uncached", "C1B_REC_A_UNCACHED", False),
    ("b_uncached", "C1B_REC_B_UNCACHED", False),
    ("target_line", "C1B_REC_TARGET_LINE", False),
    ("target_a0", "C1B_REC_TARGET_A0", False),
    ("target_word", "C1B_REC_TARGET_WORD", False),
    ("set_index_bits", "C1B_REC_SET_INDEX_BITS", False),
    ("way_delta", "C1B_REC_WAY_DELTA", False),
    ("line_bytes", "C1B_REC_LINE_BYTES", False),
    ("expected_config", "C1B_REC_EXPECTED_CONFIG", False),
    ("leaf_start", "C1B_REC_LEAF_START", False),
    ("leaf_end", "C1B_REC_LEAF_END", False),
    ("row_count", "C1B_REC_ROW_COUNT", False),
    ("row_size", "C1B_REC_ROW_SIZE", False),
    ("completed_rows", "C1B_REC_COMPLETED_ROWS", False),
    ("fatal_stage", "C1B_REC_FATAL_STAGE", False),
    ("fatal_row", "C1B_REC_FATAL_ROW", False),
    ("restore_failed", "C1B_REC_RESTORE_FAILED", False),
    ("host_io_skipped", "C1B_REC_HOST_IO_SKIPPED", False),
    ("output_open_attempted", "C1B_REC_OUTPUT_OPEN_ATTEMPTED", False),
    ("output_open_result", "C1B_REC_OUTPUT_OPEN_RESULT", True),
    ("unload_permitted", "C1B_REC_UNLOAD_PERMITTED", False),
)

ROW_SCALARS = (
    "a_cached", "b_cached", "a_uncached", "b_uncached", "row_index",
    "set_index_bits", "target_line", "target_a0",
    "entry_latch", "disabled_latch", "restored_latch",
    "saved_taglo", "saved_taghi", "restored_taglo", "restored_taghi",
    "config", "status_entry", "cause_entry",
    "initial_tag_way0", "initial_tag_way1", "initial_line_way0",
    "initial_line_way1", "initial_state_way0", "initial_state_way1",
    "pre_tag_way0", "pre_tag_way1", "pre_line_way0", "pre_line_way1",
    "pre_state_way0", "pre_state_way1", "pre_order",
    "pre_target_status", "pre_target_cause", "pre_target_latch",
    "post_target_status", "post_target_cause", "post_target_latch",
    "post_target_cp0_taglo", "post_target_cp0_taghi",
    "post_tag_way0", "post_tag_way1", "post_line_way0", "post_line_way1",
    "post_state_way0", "post_state_way1", "post_same_as_pre",
    "final_tag_way0", "final_tag_way1", "final_line_way0", "final_line_way1",
    "final_state_way0", "final_state_way1",
    "stage_flags", "observation_flags", "fatal_stage", "a0_after_target",
    "host_restore_ok", "host_leaf_called", "host_reserved0", "host_reserved1",
)

ROW_ARRAYS = (
    "seed_a", "seed_b", "dirty_a", "dirty_b",
    "before_a", "before_b", "after_a", "after_b",
    "cached_final_a", "cached_final_b", "cleanup_a", "cleanup_b",
)

PATTERN_KINDS = {
    "seed_a": LAYOUT["C1B_PATTERN_SEED_A"],
    "seed_b": LAYOUT["C1B_PATTERN_SEED_B"],
    "dirty_a": LAYOUT["C1B_PATTERN_DIRTY_A"],
    "dirty_b": LAYOUT["C1B_PATTERN_DIRTY_B"],
}

HYPOTHESIS_ANOMALIES = {
    "a_pre_target_set_is_exactly_owned_ab": "pre_target_set_not_exactly_owned_ab",
    "b_post_target_tags_identical": "post_target_tags_changed",
    "c_backing_unchanged_across_target": "backing_changed_across_target",
    "d_cached_peers_match_dirty": "cached_peers_do_not_match_dirty_patterns",
    "e_cleanup_backing_matches_dirty": "cleanup_backing_does_not_match_dirty_patterns",
    "f_context_unchanged_across_target": "context_changed_across_target",
    "g_config_is_expected": "config_not_expected",
    "h_restoration_verified": "restoration_not_verified",
}


class NormalizeError(ValueError):
    """The raw record could not be normalized; the raw bytes are preserved."""


class OutputAliasError(NormalizeError):
    """The requested output path aliases an input path."""


def checksum(data):
    if len(data) != RECORD_SIZE:
        raise NormalizeError("record size mismatch")
    value = 2166136261
    for index, byte in enumerate(data):
        if CHECKSUM_OFFSET <= index < CHECKSUM_OFFSET + 4:
            byte = 0
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def s32(value):
    return value - 0x100000000 if value & 0x80000000 else value


def hx(value):
    return f"0x{value & 0xFFFFFFFF:08X}"


def paths_alias(left, right):
    """True for the same path, an existing hard link, or a resolved alias."""
    left = pathlib.Path(left)
    right = pathlib.Path(right)
    try:
        if left.exists() and right.exists() and os.path.samefile(left, right):
            return True
    except OSError:
        # samefile is unavailable for this pair; fall through to the textual
        # comparison below, which is the conservative answer.
        return left.resolve(strict=False) == right.resolve(strict=False)
    return left.resolve(strict=False) == right.resolve(strict=False)


def reject_output_alias(raw_path, manifest_path, output_path):
    if output_path is None:
        return
    for label, source in (("raw", raw_path), ("manifest", manifest_path)):
        if source is not None and paths_alias(output_path, source):
            raise OutputAliasError(f"output aliases {label} input")


def failure_envelope(data, error):
    envelope = {
        "schema": "psprecomp.cache1b-bfc-probe.normalization-failure.v3",
        "probe_id": BUILD.PROBE_ID,
        "normalization_status": "rejected",
        "error": str(error),
    }
    if data is None:
        envelope.update({"raw_sha256": None, "raw_size": None, "raw_hex": ""})
    else:
        envelope.update(
            {
                "raw_sha256": hashlib.sha256(data).hexdigest(),
                "raw_size": len(data),
                "raw_hex": data.hex(),
            }
        )
    return envelope


def ascii_digest(raw, label):
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise NormalizeError(f"{label} is not ASCII") from error
    if len(text) != 64 or any(char not in "0123456789abcdef" for char in text):
        raise NormalizeError(f"{label} is not a lowercase SHA-256 digest")
    return text


def decode_tag(tag):
    return {
        "tag": hx(tag),
        "state": (tag >> STATE_SHIFT) & STATE_MASK,
        "line": hx((((tag << TAG_SHIFT) & 0xFFFFFFFF) | SET_INDEX_BITS)),
    }


def parse_row(data, index):
    base = LAYOUT["C1B_REC_ROWS"] + index * ROW_SIZE
    row = {}
    for name in ROW_SCALARS:
        row[name] = u32(data, base + LAYOUT["C1B_ROW_" + name.upper()])
    for name in ROW_ARRAYS:
        offset = base + LAYOUT["C1B_ROW_" + name.upper()]
        row[name] = list(struct.unpack_from(f"<{LINE_WORDS}I", data, offset))
    return row


def evaluate_row(row, index):
    anomalies = []
    a_line = row["a_cached"] & LINE_MASK
    b_line = row["b_cached"] & LINE_MASK

    def note(name):
        anomalies.append(f"row{index}.{name}")

    # The leaf's own decoding is re-derived here so a forged or corrupted
    # decoded field cannot carry a claim on its own.
    decode_consistent = True
    for prefix in ("initial", "pre", "post", "final"):
        for way in (0, 1):
            tag = row[f"{prefix}_tag_way{way}"]
            expected = decode_tag(tag)
            if row[f"{prefix}_state_way{way}"] != expected["state"]:
                decode_consistent = False
            if hx(row[f"{prefix}_line_way{way}"]) != expected["line"]:
                decode_consistent = False
    if not decode_consistent:
        note("decoded_lines_inconsistent_with_tags")

    patterns_canonical = True
    for name, kind in PATTERN_KINDS.items():
        expected = [BUILD.pattern(kind, row["row_index"], word) for word in range(LINE_WORDS)]
        if row[name] != expected:
            patterns_canonical = False
    if not patterns_canonical:
        note("patterns_not_canonical")

    hypotheses = {}

    hypotheses["a_pre_target_set_is_exactly_owned_ab"] = bool(
        row["pre_state_way0"] != 0
        and row["pre_state_way1"] != 0
        and decode_consistent
        and sorted((row["pre_line_way0"], row["pre_line_way1"])) == sorted((a_line, b_line))
        and a_line != b_line
        and (
            (row["pre_order"] == LAYOUT["C1B_PRE_ORDER_A_THEN_B"]
             and row["pre_line_way0"] == a_line and row["pre_line_way1"] == b_line)
            or (row["pre_order"] == LAYOUT["C1B_PRE_ORDER_B_THEN_A"]
                and row["pre_line_way0"] == b_line and row["pre_line_way1"] == a_line)
        )
        and (row["stage_flags"] & LAYOUT["C1B_STAGE_PRE_TAGS_OK"]) != 0
    )

    hypotheses["b_post_target_tags_identical"] = bool(
        row["post_tag_way0"] == row["pre_tag_way0"]
        and row["post_tag_way1"] == row["pre_tag_way1"]
        and row["post_same_as_pre"] == 1
        and (row["stage_flags"] & LAYOUT["C1B_STAGE_POST_TAGS"]) != 0
    )

    hypotheses["c_backing_unchanged_across_target"] = bool(
        patterns_canonical
        and row["before_a"] == row["seed_a"]
        and row["before_b"] == row["seed_b"]
        and row["after_a"] == row["seed_a"]
        and row["after_b"] == row["seed_b"]
        and (row["stage_flags"] & LAYOUT["C1B_STAGE_BEFORE_SNAPSHOT"]) != 0
        and (row["stage_flags"] & LAYOUT["C1B_STAGE_AFTER_SNAPSHOT"]) != 0
    )

    hypotheses["d_cached_peers_match_dirty"] = bool(
        patterns_canonical
        and row["cached_final_a"] == row["dirty_a"]
        and row["cached_final_b"] == row["dirty_b"]
        and (row["stage_flags"] & LAYOUT["C1B_STAGE_CACHED_FINAL"]) != 0
        and (row["observation_flags"] & LAYOUT["C1B_OBS_CACHED_FINAL_SKIPPED"]) == 0
    )

    hypotheses["e_cleanup_backing_matches_dirty"] = bool(
        patterns_canonical
        and row["cleanup_a"] == row["dirty_a"]
        and row["cleanup_b"] == row["dirty_b"]
        and (row["stage_flags"] & LAYOUT["C1B_STAGE_CLEANUP_SNAPSHOT"]) != 0
    )

    hypotheses["f_context_unchanged_across_target"] = bool(
        row["pre_target_status"] == row["post_target_status"]
        and row["pre_target_cause"] == row["post_target_cause"]
        and row["pre_target_latch"] == row["post_target_latch"]
        and row["pre_target_latch"] == 0
        and (row["stage_flags"] & LAYOUT["C1B_STAGE_TARGET_EXECUTED"]) != 0
    )

    hypotheses["g_config_is_expected"] = bool(
        row["config"] == LAYOUT["C1B_EXPECTED_CONFIG"]
    )

    hypotheses["h_restoration_verified"] = bool(
        row["entry_latch"] == LAYOUT["C1B_EXPECTED_ENTRY_LATCH"]
        and row["disabled_latch"] == 0
        and row["restored_latch"] == row["entry_latch"]
        and row["restored_taglo"] == row["saved_taglo"]
        and row["restored_taghi"] == row["saved_taghi"]
        and row["host_restore_ok"] == 1
        and (row["stage_flags"] & LAYOUT["C1B_STAGE_RESTORED"]) != 0
    )

    for key, passed in hypotheses.items():
        if not passed:
            note(HYPOTHESIS_ANOMALIES[key])

    if row["fatal_stage"] != 0:
        note("leaf_fatal_stage_nonzero")
    if row["host_leaf_called"] != 1:
        note("leaf_not_called")
    if row["a0_after_target"] != 0:
        note("a0_not_cleared_after_target")
    if row["stage_flags"] != LAYOUT["C1B_STAGE_ALL"]:
        note("stage_flags_incomplete")
    if row["target_line"] != LAYOUT["C1B_TARGET_LINE"] or row["target_a0"] != LAYOUT["C1B_TARGET_A0"]:
        note("row_target_constants_mismatch")
    if row["set_index_bits"] != SET_INDEX_BITS:
        note("row_set_index_bits_mismatch")
    if (row["a_cached"] & LAYOUT["C1B_SET_INDEX_MASK"]) != (
        LAYOUT["C1B_TARGET_LINE"] & LAYOUT["C1B_SET_INDEX_MASK"]
    ):
        note("owned_lines_do_not_share_the_target_set")

    observed = {
        "initial_way0_resident": bool(
            row["observation_flags"] & LAYOUT["C1B_OBS_INITIAL_WAY0_RESIDENT"]
        ),
        "initial_way1_resident": bool(
            row["observation_flags"] & LAYOUT["C1B_OBS_INITIAL_WAY1_RESIDENT"]
        ),
        "pre_target_order_swapped": bool(
            row["observation_flags"] & LAYOUT["C1B_OBS_PRE_ORDER_SWAPPED"]
        ),
        "cached_peer_reads_skipped": bool(
            row["observation_flags"] & LAYOUT["C1B_OBS_CACHED_FINAL_SKIPPED"]
        ),
    }

    decoded = {
        f"{prefix}_way{way}": decode_tag(row[f"{prefix}_tag_way{way}"])
        for prefix in ("initial", "pre", "post", "final")
        for way in (0, 1)
    }

    normalized = {
        "row_index": row["row_index"],
        "scalars": {
            name: (s32(row[name]) if name == "module_uid" else hx(row[name]))
            for name in ROW_SCALARS
        },
        "decoded_tags": decoded,
        "lines": {name: [hx(word) for word in row[name]] for name in ROW_ARRAYS},
        "hypotheses": hypotheses,
        "observations": observed,
        "anomalies": anomalies,
        "decode_consistent": decode_consistent,
        "patterns_canonical": patterns_canonical,
    }
    return normalized, anomalies, hypotheses


def parse_record(data, manifest=None):
    if len(data) != RECORD_SIZE:
        raise NormalizeError(
            f"raw size mismatch: expected {RECORD_SIZE}, got {len(data)}"
        )

    magic = data[LAYOUT["C1B_REC_MAGIC"]:LAYOUT["C1B_REC_MAGIC"] + LAYOUT["C1B_REC_MAGIC_BYTES"]]
    if magic != BUILD.RECORD_MAGIC:
        raise NormalizeError(f"record magic mismatch: {magic!r}")
    if u32(data, LAYOUT["C1B_REC_RECORD_SIZE"]) != RECORD_SIZE:
        raise NormalizeError("embedded record size mismatch")
    if u32(data, LAYOUT["C1B_REC_END_MAGIC"]) != BUILD.END_MAGIC:
        raise NormalizeError("record end magic mismatch")
    if u32(data, LAYOUT["C1B_REC_SCHEMA_VERSION"]) != BUILD.SCHEMA_VERSION:
        raise NormalizeError("record schema version mismatch")
    if u32(data, LAYOUT["C1B_REC_PAYLOAD_VERSION"]) != BUILD.PAYLOAD_VERSION_NUMBER:
        raise NormalizeError("record payload version mismatch")
    reserved = struct.unpack_from(
        f"<{LAYOUT['C1B_REC_RESERVED_WORDS']}I", data, LAYOUT["C1B_REC_RESERVED"]
    )
    if any(reserved):
        raise NormalizeError("reserved record fields are nonzero")
    stored_checksum = u32(data, CHECKSUM_OFFSET)
    if checksum(data) != stored_checksum:
        raise NormalizeError("structural checksum mismatch")

    source_sha = ascii_digest(
        data[LAYOUT["C1B_REC_SOURCE_BUNDLE_SHA256"]:
             LAYOUT["C1B_REC_SOURCE_BUNDLE_SHA256"] + 64],
        "source bundle digest",
    )
    sequence_sha = ascii_digest(
        data[LAYOUT["C1B_REC_SEQUENCE_WORDS_SHA256"]:
             LAYOUT["C1B_REC_SEQUENCE_WORDS_SHA256"] + 64],
        "sequence words digest",
    )
    profile_sha = ascii_digest(
        data[LAYOUT["C1B_REC_TRACE_PROFILE_SHA256"]:
             LAYOUT["C1B_REC_TRACE_PROFILE_SHA256"] + 64],
        "trace profile digest",
    )

    scalars = {}
    for name, macro, signed in RECORD_SCALARS:
        value = u32(data, LAYOUT[macro])
        scalars[name] = s32(value) if signed else value

    identity_errors = []
    manifest_valid = isinstance(manifest, dict)
    if manifest is None:
        identity_errors.append("manifest required for a qualified claim")
    elif not manifest_valid:
        identity_errors.append("manifest must be a JSON object")
    else:
        expected = {
            "schema": BUILD.SCHEMA,
            "probe_id": BUILD.PROBE_ID,
            "payload_version": BUILD.PAYLOAD_VERSION,
            "row_count": ROW_COUNT,
            "row_size_bytes": ROW_SIZE,
            "record_size_bytes": RECORD_SIZE,
            "output_path": BUILD.OUTPUT_PATH,
            "source_bundle_sha256": source_sha,
            "sequence_words_sha256": sequence_sha,
            "trace_profile_sha256": profile_sha,
        }
        for key, value in expected.items():
            if manifest.get(key) != value:
                identity_errors.append(f"manifest {key} mismatch")
    if sequence_sha != BUILD.sequence_digest():
        identity_errors.append("embedded sequence digest does not match this source tree")

    anomalies = []
    if scalars["row_count"] != ROW_COUNT:
        anomalies.append("record.row_count_mismatch")
    if scalars["row_size"] != ROW_SIZE:
        anomalies.append("record.row_size_mismatch")
    if scalars["completed_rows"] != ROW_COUNT:
        anomalies.append("record.completed_rows_less_than_row_count")
    if scalars["fatal_stage"] != 0:
        anomalies.append("record.fatal_stage_nonzero")
    if scalars["restore_failed"] != 0:
        anomalies.append("record.restore_failed")
    if scalars["host_io_skipped"] != 0:
        anomalies.append("record.host_io_skipped")
    if scalars["target_line"] != LAYOUT["C1B_TARGET_LINE"]:
        anomalies.append("record.target_line_mismatch")
    if scalars["target_a0"] != LAYOUT["C1B_TARGET_A0"]:
        anomalies.append("record.target_a0_mismatch")
    if scalars["target_word"] != LAYOUT["C1B_TARGET_WORD"]:
        anomalies.append("record.target_word_mismatch")
    if scalars["module_uid"] < 0:
        anomalies.append("record.module_uid_invalid")
    if scalars["output_open_attempted"] != 1 or scalars["output_open_result"] < 0:
        anomalies.append("record.output_open_not_successful")
    if (scalars["b_cached"] - scalars["a_cached"]) & 0xFFFFFFFF != LAYOUT["C1B_WAY_DELTA"]:
        anomalies.append("record.owned_line_way_delta_mismatch")

    rows = []
    hypothesis_totals = {key: True for key in HYPOTHESIS_ANOMALIES}
    for index in range(ROW_COUNT):
        row = parse_row(data, index)
        normalized_row, row_anomalies, hypotheses = evaluate_row(row, index)
        if row["row_index"] != index:
            row_anomalies.append(f"row{index}.row_index_mismatch")
            normalized_row["anomalies"] = row_anomalies
        rows.append(normalized_row)
        anomalies.extend(row_anomalies)
        for key, passed in hypotheses.items():
            hypothesis_totals[key] = hypothesis_totals[key] and passed

    qualified = (
        not anomalies
        and not identity_errors
        and all(hypothesis_totals.values())
        and scalars["completed_rows"] == ROW_COUNT
        and scalars["fatal_stage"] == 0
    )

    return {
        "schema": "psprecomp.cache1b-bfc-probe.normalized.v3",
        "probe_id": BUILD.PROBE_ID,
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "raw_size": len(data),
        "raw_hex": data.hex(),
        "structural_checksum": hx(stored_checksum),
        "source_bundle_sha256": source_sha,
        "sequence_words_sha256": sequence_sha,
        "trace_profile_sha256": profile_sha,
        "identity_errors": identity_errors,
        "record": {
            name: (hx(value) if name not in ("row_count", "row_size", "completed_rows",
                                             "fatal_stage", "fatal_row", "restore_failed",
                                             "host_io_skipped", "output_open_attempted",
                                             "unload_permitted", "module_uid",
                                             "output_open_result")
                   else value)
            for name, value in scalars.items()
        },
        "rows": rows,
        "hypotheses": hypothesis_totals,
        "anomalies": anomalies,
        "classification": CLASSIFICATION if qualified else None,
        "classification_claimed": qualified,
        "hardware_status": "raw record decoded; no claim is made beyond the listed hypotheses",
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()

    data = None
    try:
        reject_output_alias(args.raw, args.manifest, args.output)
        data = args.raw.read_bytes()
        manifest = (
            json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None
        )
        normalized = parse_record(data, manifest)
        text = json.dumps(normalized, indent=2, sort_keys=True) + "\n"
        if args.output:
            args.output.write_text(text, encoding="utf-8", newline="\n")
        else:
            print(text, end="")
    except (OSError, UnicodeError, json.JSONDecodeError, NormalizeError) as error:
        envelope = json.dumps(failure_envelope(data, error), indent=2, sort_keys=True) + "\n"
        if data is not None and args.output and not isinstance(error, OutputAliasError):
            try:
                args.output.write_text(envelope, encoding="utf-8", newline="\n")
            except OSError as write_error:
                print(f"failure envelope could not be written: {write_error}", file=sys.stderr)
        elif data is not None:
            print(envelope, end="")
        print(f"CACHE1B BFC normalization failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
