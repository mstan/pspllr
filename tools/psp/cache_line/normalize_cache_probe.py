#!/usr/bin/env python3
"""Strictly normalize the fixed kernel cache-line result record.

Unlike the LL/SC probe, there is no architecturally known-correct
cached/uncached read value for any (operation, state, boundary) cell -- that
is exactly what HW-CACHE-001 asks. This normalizer therefore only validates
record structure, identity, and internal arithmetic consistency (the
deterministic backing_seed/written_value seeds); it never accepts or rejects
a trial based on what the cached or uncached read "should" be.
"""

import argparse
import hashlib
import json
import pathlib
import struct
import sys
from typing import Dict, List, Optional


MAGIC = b"PSPCACH1"
END_MAGIC = 0x31444E45
OP_NAMES = (
    "i_index_invalidate",
    "i_hit_invalidate",
    "d_index_wb_inv",
    "d_hit_invalidate",
    "d_hit_writeback",
    "d_hit_wb_inv",
)
OP_ENCODINGS = (
    (0, 0), (0, 4), (1, 0), (1, 4), (1, 6), (1, 5),
)
STATE_NAMES = ("clean", "dirty")
BOUNDARY_NAMES = ("self", "near", "far")
BOUNDARY_OFFSETS = (0, 64, 4096)
OP_COUNT = len(OP_NAMES)
STATE_COUNT = len(STATE_NAMES)
BOUNDARY_COUNT = len(BOUNDARY_NAMES)
CASE_COUNT = OP_COUNT * STATE_COUNT * BOUNDARY_COUNT  # 36
REPEAT_COUNT = 8

HEADER = struct.Struct("<8sII64s64s64siIIII")
TRIAL = struct.Struct("<IIIIIIIIII")
TAIL = struct.Struct("<II")
RECORD_SIZE = (
    HEADER.size + CASE_COUNT * REPEAT_COUNT * TRIAL.size + TAIL.size
)


class CacheError(ValueError):
    """The host0 cache-line record is malformed or violates expectations."""


def case_label(case_index: int) -> Dict[str, object]:
    op_index, remainder = divmod(case_index, STATE_COUNT * BOUNDARY_COUNT)
    state_index, boundary_index = divmod(remainder, BOUNDARY_COUNT)
    cache_sel, op_sel = OP_ENCODINGS[op_index]
    return {
        "op_name": OP_NAMES[op_index],
        "cache_sel": cache_sel,
        "op_sel": op_sel,
        "state_name": STATE_NAMES[state_index],
        "state": state_index,
        "boundary_name": BOUNDARY_NAMES[boundary_index],
        "boundary_offset": BOUNDARY_OFFSETS[boundary_index],
    }


def decode_hash(raw: bytes, name: str) -> str:
    try:
        value = raw.decode("ascii")
    except UnicodeDecodeError as error:
        raise CacheError(f"{name} is not ASCII") from error
    if (len(value) != 64 or
            any(character not in "0123456789abcdef" for character in value)):
        raise CacheError(f"{name} is malformed")
    return value


def normalize(data: bytes, *,
              expect_source_sha256: Optional[str] = None,
              expect_sequence_sha256: Optional[str] = None,
              expect_profile_sha256: Optional[str] = None
              ) -> Dict[str, object]:
    if len(data) != RECORD_SIZE:
        raise CacheError(
            f"record size mismatch: expected {RECORD_SIZE}, got {len(data)}"
        )
    (magic, schema_version, payload_version, source_raw, sequence_raw,
     profile_raw, raw_module_uid, case_count, repeat_count, undefined_mask,
     fatal_stage) = HEADER.unpack_from(data)
    if magic != MAGIC:
        raise CacheError("record magic mismatch")
    if (schema_version, payload_version) != (1, 1):
        raise CacheError("record schema or payload version mismatch")
    if (case_count, repeat_count) != (CASE_COUNT, REPEAT_COUNT):
        raise CacheError("record case or repeat count mismatch")
    if undefined_mask != 0:
        raise CacheError("record has unexpected undefined fields")
    if fatal_stage != 0:
        raise CacheError("record was written before every trial completed")
    if raw_module_uid <= 0:
        raise CacheError("record module UID is invalid")

    source_sha256 = decode_hash(source_raw, "source bundle hash")
    sequence_sha256 = decode_hash(sequence_raw, "sequence words hash")
    profile_sha256 = decode_hash(profile_raw, "trace profile hash")
    for label, actual, expected in (
            ("source bundle", source_sha256, expect_source_sha256),
            ("sequence words", sequence_sha256, expect_sequence_sha256),
            ("trace profile", profile_sha256, expect_profile_sha256)):
        if expected is not None and actual != expected:
            raise CacheError(f"{label} SHA-256 mismatch")

    tail_offset = RECORD_SIZE - TAIL.size
    record_size, end_magic = TAIL.unpack_from(data, tail_offset)
    if record_size != RECORD_SIZE or end_magic != END_MAGIC:
        raise CacheError("record terminator mismatch")

    cases: List[Dict[str, object]] = []
    offset = HEADER.size
    for case_index in range(CASE_COUNT):
        label = case_label(case_index)
        trials: List[Dict[str, object]] = []
        for repeat_index in range(REPEAT_COUNT):
            (record_case_index, cache_sel, op_sel, state, boundary_offset,
             record_repeat_index, backing_seed, written_value,
             cached_after, uncached_after) = TRIAL.unpack_from(data, offset)
            offset += TRIAL.size
            anomalies: List[str] = []
            if record_case_index != case_index:
                anomalies.append("case_index")
            if cache_sel != label["cache_sel"] or op_sel != label["op_sel"]:
                anomalies.append("op_encoding")
            if state != label["state"]:
                anomalies.append("state")
            if boundary_offset != label["boundary_offset"]:
                anomalies.append("boundary_offset")
            if record_repeat_index != repeat_index:
                anomalies.append("repeat_index")
            expected_backing = 0x11000000 | (case_index << 8) | repeat_index
            expected_written = 0x22000000 | (case_index << 8) | repeat_index
            if backing_seed != expected_backing:
                anomalies.append("backing_seed")
            if written_value != expected_written:
                anomalies.append("written_value")
            trials.append({
                "repeat_index": repeat_index,
                "backing_seed": f"0x{backing_seed:08X}",
                "written_value": f"0x{written_value:08X}",
                "cached_read_after": f"0x{cached_after:08X}",
                "uncached_read_after": f"0x{uncached_after:08X}",
                "anomalies": anomalies,
            })
        observed_pairs = {
            (trial["cached_read_after"], trial["uncached_read_after"])
            for trial in trials
        }
        anomaly_count = sum(len(trial["anomalies"]) for trial in trials)
        cases.append({
            "case_index": case_index,
            "op_name": label["op_name"],
            "cache_sel": label["cache_sel"],
            "op_sel": label["op_sel"],
            "state": label["state_name"],
            "boundary": label["boundary_name"],
            "boundary_offset": label["boundary_offset"],
            "repeat_count": REPEAT_COUNT,
            "anomaly_count": anomaly_count,
            "stable_within_run": anomaly_count == 0 and len(observed_pairs) == 1,
            "observed_pair": (
                {
                    "cached_read_after": next(iter(observed_pairs))[0],
                    "uncached_read_after": next(iter(observed_pairs))[1],
                }
                if anomaly_count == 0 and len(observed_pairs) == 1 else None
            ),
            "trials": trials,
        })
    if offset != tail_offset:
        raise CacheError("internal record-layout mismatch")

    return {
        "schema": "psprecomp.hardware-cache-line-result.v1",
        "probe_id": "HW-CACHE-001",
        "review_status": "captured_unreviewed",
        "module_uid": f"0x{raw_module_uid:08X}",
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "source_bundle_sha256": source_sha256,
        "sequence_words_sha256": sequence_sha256,
        "trace_profile_sha256": profile_sha256,
        "profile": {
            "scope": (
                "bare kernel PRX, scratchpad-sized module-owned main-RAM "
                "buffer, one PSPLink load"
            ),
            "geometry_assumed": False,
        },
        "cases": cases,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=pathlib.Path)
    parser.add_argument("--expect-source-sha256")
    parser.add_argument("--expect-sequence-sha256")
    parser.add_argument("--expect-profile-sha256")
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = normalize(
            args.capture.read_bytes(),
            expect_source_sha256=args.expect_source_sha256,
            expect_sequence_sha256=args.expect_sequence_sha256,
            expect_profile_sha256=args.expect_profile_sha256,
        )
    except (OSError, CacheError) as error:
        print(f"cache-line normalization failed: {error}", file=sys.stderr)
        return 2

    serialized = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(serialized)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as output:
                output.write(serialized)
        except OSError as error:
            print(f"cache-line normalization failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
