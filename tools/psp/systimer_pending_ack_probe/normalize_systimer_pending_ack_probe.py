#!/usr/bin/env python3
import argparse
import hashlib
import importlib.util
import json
import os
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("build", HERE / "generate_build_id.py")
BUILD = importlib.util.module_from_spec(spec)
spec.loader.exec_module(BUILD)

MAGIC = b"PSPSPA02"
END_MAGIC = 0x32415053
FNV_OFFSET = 796
PENDING_BIT = 0x00010000
RECORD = struct.Struct("<8sII64s64s64s" + "I" * 150)


class NormalizeError(ValueError):
    """Raw record could not be normalized; the raw bytes are preserved."""


class OutputAliasError(NormalizeError):
    """Output path aliases an input path."""


def checksum(data):
    if len(data) != BUILD.RECORD_SIZE_BYTES:
        raise NormalizeError("record size mismatch")
    h = 2166136261
    for i, b in enumerate(data):
        if FNV_OFFSET <= i < FNV_OFFSET + 4:
            b = 0
        h = ((h ^ b) * 16777619) & 0xffffffff
    return h


def s32(v):
    return v - 0x100000000 if v & 0x80000000 else v


def hx(v):
    return f"0x{v & 0xffffffff:08X}"


def u32(v):
    return v & 0xffffffff


def snapshot_pending(snapshot):
    return bool(int(snapshot["bank0_pending_004"], 16) & PENDING_BIT)


def paths_alias(left, right):
    """Return true for the same path, an existing hard link, or an alias."""
    left = pathlib.Path(left)
    right = pathlib.Path(right)
    try:
        if left.exists() and right.exists() and os.path.samefile(left, right):
            return True
    except OSError:
        same_file_unknown = True
    return left.resolve(strict=False) == right.resolve(strict=False)


def reject_output_alias(raw_path, manifest_path, output_path):
    if output_path is None:
        return
    for label, source in (("raw", raw_path), ("manifest", manifest_path)):
        if source is not None and paths_alias(output_path, source):
            raise OutputAliasError(f"output aliases {label} input")


def failure_envelope(data, error):
    if data is None:
        return {
            "schema": "psprecomp.systimer-pending-ack.normalization-failure.v1",
            "normalization_status": "rejected",
            "raw_sha256": None,
            "raw_size": None,
            "raw_hex": "",
            "error": str(error),
        }
    return {
        "schema": "psprecomp.systimer-pending-ack.normalization-failure.v1",
        "normalization_status": "rejected",
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "raw_size": len(data),
        "raw_hex": data.hex(),
        "error": str(error),
    }


def digest(v, label):
    try:
        text = v.decode("ascii")
    except UnicodeDecodeError as exc:
        raise NormalizeError(f"{label} is not ASCII") from exc
    if len(text) != 64 or any(c not in "0123456789abcdef" for c in text):
        raise NormalizeError(f"{label} is not lowercase SHA-256")
    return text


def snap(vals, off):
    names = "count_before status cause interrupt_latch bank0_pending_004 bank0_enabled_008 count_after".split()
    result = {name: hx(vals[off + i]) for i, name in enumerate(names)}
    result["systimer1_pending"] = bool(vals[off + 4] & PENDING_BIT)
    return result


def tread(vals, off):
    return {
        "count_before": hx(vals[off]),
        "value": hx(vals[off + 1]),
        "count_after": hx(vals[off + 2]),
        "count_delta": (vals[off + 2] - vals[off]) & 0xffffffff,
    }


def parse_record(data, manifest=None):
    if len(data) != BUILD.RECORD_SIZE_BYTES:
        raise NormalizeError(f"raw size mismatch: expected {BUILD.RECORD_SIZE_BYTES}, got {len(data)}")

    fields = RECORD.unpack(data)
    magic, schema, payload = fields[:3]
    source_digest, import_digest, profile_digest = fields[3:6]
    vals = list(fields[6:])
    errors = []

    if magic != MAGIC or schema != 2 or payload != BUILD.PAYLOAD_VERSION_NUMBER:
        errors.append("identity mismatch")
    if vals[148] != BUILD.RECORD_SIZE_BYTES or vals[149] != END_MAGIC:
        errors.append("tail mismatch")
    if any(vals[139:147]):
        errors.append("reserved fields are nonzero")
    if checksum(data) != vals[147]:
        errors.append("structural checksum mismatch")

    try:
        source_sha = digest(source_digest, "source digest")
        import_sha = digest(import_digest, "import digest")
        profile_sha = digest(profile_digest, "profile digest")
    except NormalizeError as exc:
        errors.append(str(exc))
        source_sha = source_digest.hex()
        import_sha = import_digest.hex()
        profile_sha = profile_digest.hex()

    raw_structural_errors = list(errors)

    manifest_valid = isinstance(manifest, dict)
    if manifest is None:
        # A raw record can still be decoded without its sidecar.  Keep the
        # observation available, but let qualification below reject claims
        # that lack the identity binding.
        manifest_valid = False
    elif not manifest_valid:
        errors.append("manifest must be a JSON object")
    else:
        expected = {
            "schema": BUILD.SCHEMA,
            "probe_id": BUILD.PROBE_ID,
            "payload_version": BUILD.PAYLOAD_VERSION,
            "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
            "output_path": BUILD.OUTPUT_PATH,
            "source_bundle_sha256": source_sha,
            "import_map_sha256": import_sha,
            "trace_profile_sha256": profile_sha,
        }
        for key, value in expected.items():
            if manifest.get(key) != value:
                errors.append(f"manifest {key} mismatch")

    result = {
        "schema": "psprecomp.systimer-pending-ack.normalized.v2",
        "probe_id": BUILD.PROBE_ID,
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "raw_hex": data.hex(),
        "raw_structural_errors": raw_structural_errors,
        "structural_errors": errors,
        "source_bundle_sha256": source_sha,
        "import_map_sha256": import_sha,
        "trace_profile_sha256": profile_sha,
    }

    signed = {
        "module_uid",
        "allocation_result",
        "timer_id",
        "set_handler_result",
        "cpu_suspend_token",
        "start_result",
        "callback_timer_id",
        "cleanup_clear_handler_result",
        "cleanup_stop_result",
        "cleanup_free_result",
        "first_failure_result",
        "output_open_result",
    }
    scalar_names = "module_uid record_address allocation_result timer_id timer_index compare_value loop_limit count_limit post_restore_wait_iterations set_handler_result cpu_suspend_token start_result cpu_suspend_attempted cpu_suspend_latch_matches_pre_start cpu_suspend_latch_observed_zero cpu_restore_attempted cpu_restore_completed cpu_restore_latch_matches_token callback_count callback_count_before_suspend callback_count_at_pending callback_count_before_restore callback_timer_id callback_timer_count callback_common callback_unknown".split()
    for i, key in enumerate(scalar_names):
        result[key] = s32(vals[i]) if key in signed else vals[i]

    off = 26
    for name in ["entry", "pre_start", "after_suspend", "pending", "before_base_read"]:
        result[name] = snap(vals, off)
        off += 7
    result["base_read"] = tread(vals, off)
    off += 3
    for name in ["after_base_read", "before_data_read"]:
        result[name] = snap(vals, off)
        off += 7
    result["data_read"] = tread(vals, off)
    off += 3
    for name in ["after_data_read", "before_restore", "after_restore", "callback", "post_restore"]:
        result[name] = snap(vals, off)
        off += 7

    result["poll"] = {
        "count_start": hx(vals[off]),
        "count_end": hx(vals[off + 1]),
        "iterations": vals[off + 2],
        "pending_seen": vals[off + 3] == 1,
        "pending_seen_raw": vals[off + 3],
        "last_bank0_pending_004": hx(vals[off + 4]),
        "exit_reason": vals[off + 5],
    }
    off += 6

    result["base_read_attempted"] = vals[off]
    result["data_read_attempted"] = vals[off + 1]
    result["data_read_skipped_not_pending_after_base"] = vals[off + 2]
    off += 3

    cleanup_names = "cleanup_clear_handler_result cleanup_stop_result cleanup_free_result cleanup_attempted cleanup_succeeded completed_phase first_failure_stage first_failure_result output_open_attempted output_open_result".split()
    for i, key in enumerate(cleanup_names):
        result[key] = s32(vals[off + i]) if key in signed else vals[off + i]
    off += len(cleanup_names)

    result["stale_pending_refused"] = vals[off]
    result["early_callback_refused"] = vals[off + 1]
    result["pending_claim_disqualified"] = vals[off + 2]
    result["reserved_reason"] = vals[off + 3]

    qualification_reasons = []
    if not manifest_valid:
        qualification_reasons.append("manifest required and must be a JSON object")

    cleanup_ok = (
        result["cleanup_attempted"] == 7
        and result["cleanup_succeeded"] == 7
        and result["cleanup_clear_handler_result"] == 0
        and result["cleanup_stop_result"] == 0
        and result["cleanup_free_result"] == 0
    )
    pre_handler_counts_zero = (
        result["callback_count_before_suspend"] == 0
        and result["callback_count_at_pending"] == 0
        and result["callback_count_before_restore"] == 0
    )

    # The boolean fields are probe-side diagnostics.  Recheck the raw token and
    # snapshots as well so a forged or stale flag cannot qualify a claim.
    suspend_ok = (
        result["cpu_suspend_attempted"] == 1
        and result["cpu_suspend_latch_matches_pre_start"] == 1
        and result["cpu_suspend_latch_observed_zero"] == 1
        and int(result["pre_start"]["interrupt_latch"], 16) == 1
        and u32(result["cpu_suspend_token"])
        == int(result["pre_start"]["interrupt_latch"], 16)
        and int(result["after_suspend"]["interrupt_latch"], 16) == 0
    )
    restore_ok = (
        result["cpu_restore_attempted"] == 1
        and result["cpu_restore_completed"] == 1
        and result["cpu_restore_latch_matches_token"] == 1
        and int(result["before_restore"]["interrupt_latch"], 16) == 0
        and int(result["after_restore"]["interrupt_latch"], 16)
        == u32(result["cpu_suspend_token"])
    )
    lifecycle_ok = (
        result["module_uid"] >= 0
        and result["record_address"] != 0
        and result["allocation_result"] >= 0
        and result["timer_id"] == result["allocation_result"]
        and result["timer_index"] == 1
        and (u32(result["timer_id"]) & 3) == result["timer_index"]
        and result["compare_value"] == 65535
        and result["loop_limit"] == 1000000
        and result["count_limit"] == 1000000
        and result["post_restore_wait_iterations"] == 2000000
        and result["set_handler_result"] == 0
        and result["start_result"] == 0
        and result["completed_phase"] == 11
        and suspend_ok
        and restore_ok
        and pre_handler_counts_zero
        and result["first_failure_stage"] == 0
        and result["first_failure_result"] == 0
        and result["stale_pending_refused"] == 0
        and result["early_callback_refused"] == 0
        and result["pending_claim_disqualified"] == 0
        and not snapshot_pending(result["pre_start"])
        and result["output_open_attempted"] == 1
        and result["output_open_result"] >= 0
        and result["poll"]["pending_seen"]
        and result["poll"]["exit_reason"] == 1
        and result["poll"]["iterations"] <= result["loop_limit"]
        and bool(int(result["poll"]["last_bank0_pending_004"], 16) & PENDING_BIT)
        and snapshot_pending(result["pending"])
        and snapshot_pending(result["before_base_read"])
        and all(
            int(result[name]["interrupt_latch"], 16) == 0
            for name in (
                "after_suspend",
                "pending",
                "before_base_read",
                "after_base_read",
                "before_data_read",
                "after_data_read",
                "before_restore",
            )
        )
        and cleanup_ok
    )
    if not lifecycle_ok:
        qualification_reasons.append("raw lifecycle, pending, or cleanup evidence is incomplete or inconsistent")

    manifest_matches = (
        manifest_valid
        and not raw_structural_errors
        and not any(error.startswith("manifest ") for error in errors)
    )
    result["qualification"] = {
        "manifest_valid": manifest_matches,
        "pre_handler_pending_claims_qualified": bool(
            lifecycle_ok and manifest_matches and not errors
        ),
        "reasons": qualification_reasons + list(errors),
    }
    raw_pending_snapshot_observed = (
        not raw_structural_errors
        and result["poll"]["pending_seen"]
        and bool(int(result["poll"]["last_bank0_pending_004"], 16) & PENDING_BIT)
        and snapshot_pending(result["pending"])
    )
    raw_base_read_cleared_pending = (
        not raw_structural_errors
        and result["base_read_attempted"] == 1
        and snapshot_pending(result["before_base_read"])
        and not snapshot_pending(result["after_base_read"])
    )
    raw_data_read_cleared_pending = (
        not raw_structural_errors
        and result["data_read_attempted"] == 1
        and result["data_read_skipped_not_pending_after_base"] == 0
        and snapshot_pending(result["before_data_read"])
        and not snapshot_pending(result["after_data_read"])
    )
    result["raw_base_read_cleared_pending"] = raw_base_read_cleared_pending
    result["raw_data_read_cleared_pending"] = raw_data_read_cleared_pending
    result["raw_callback_observed"] = (
        not raw_structural_errors and result["callback_count"] > 0
    )
    qualified = lifecycle_ok and manifest_matches and not errors
    # Keep the raw observation independent from manifest identity and lifecycle
    # qualification.  The established bool remains a qualified claim for
    # callers that consumed it before this distinction was made explicit.
    result["raw_pending_snapshot_observed"] = raw_pending_snapshot_observed
    result["pre_handler_pending_claim_qualified"] = bool(
        qualified and raw_pending_snapshot_observed
    )
    result["raw_pending_observed"] = qualified
    result["base_read_cleared_pending"] = (
        qualified and raw_base_read_cleared_pending
    )
    result["data_read_cleared_pending"] = (
        qualified and raw_data_read_cleared_pending
    )
    result["delivery_observed"] = (
        qualified
        and result["callback_count"] == 1
        and result["callback_timer_id"] == result["timer_id"]
        and result["callback_common"] == result["record_address"]
        and result["record_address"] != 0
    )
    return result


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
        manifest = json.loads(args.manifest.read_text(encoding="utf-8")) if args.manifest else None
        normalized = parse_record(data, manifest)
        if normalized["structural_errors"]:
            raise NormalizeError("; ".join(normalized["structural_errors"]))
        text = json.dumps(normalized, indent=2, sort_keys=True) + "\n"
        if args.output:
            args.output.write_text(text, encoding="utf-8", newline="\n")
        else:
            print(text, end="")
    except (OSError, UnicodeError, json.JSONDecodeError, NormalizeError) as exc:
        envelope = json.dumps(failure_envelope(data, exc), indent=2, sort_keys=True) + "\n"
        if data is not None and args.output:
            try:
                args.output.write_text(envelope, encoding="utf-8", newline="\n")
            except OSError as write_error:
                print(f"failure envelope could not be written: {write_error}", file=sys.stderr)
        elif data is not None:
            print(envelope, end="")
        print(f"SYSTIMER pending-ack normalization failed: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
