#!/usr/bin/env python3
"""Lossless normalizer for a raw KIRK asynchronous-IRQ probe record.

Structural failures never produce a repaired record: they produce a failure
envelope that preserves the raw bytes verbatim.

Two things are kept strictly apart.

* **Hypotheses** are statements about the *validity* of the observation - the
  preconditions held, the interrupt latch stayed suspended across the whole
  register sequence, the row reached every required stage, KIRK produced the
  SHA-1 the host computed independently, the guard lines are intact, the
  machine was left idle.  The top-level classification is claimed only when
  every hypothesis holds for every row.  No hypothesis asserts an answer to
  Q1, Q7 or Q8, so a surprising hardware answer can never look like a failure.
* **Findings** are the answers themselves, derived from the raw rows and
  reported whether or not the claim is made.  Each finding carries
  ``rows_valid``, which says whether the rows it rests on passed every
  hypothesis; a finding whose ``rows_valid`` is false is an observation, not
  evidence.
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
    "psprecomp_kai_build_id_normalize", HERE / "generate_build_id.py"
)
BUILD = importlib.util.module_from_spec(_spec)
sys.modules["psprecomp_kai_build_id_normalize"] = BUILD
_spec.loader.exec_module(BUILD)

LAYOUT = BUILD.LAYOUT
RECORD_SIZE = BUILD.RECORD_SIZE_BYTES
ROW_SIZE = BUILD.ROW_SIZE_BYTES
ROW_COUNT = BUILD.ROW_COUNT
ROW_KIND_COUNT = BUILD.ROW_KIND_COUNT
REPEAT_COUNT = BUILD.REPEAT_COUNT
CHECKSUM_OFFSET = LAYOUT["KAI_REC_STRUCTURAL_CHECKSUM"]
LINE_WORDS = LAYOUT["KAI_LINE_WORDS"]
SAMPLE_SLOTS = LAYOUT["KAI_SAMPLE_SLOTS"]
SAMPLE_WORDS = LAYOUT["KAI_SAMPLE_WORDS"]
IRQ_BIT = LAYOUT["KAI_KIRK_IRQ_BIT"]

CLASSIFICATION = "kirk_async_irq_observation_valid"

RECORD_SCALARS = (
    ("module_uid", "KAI_REC_MODULE_UID", True),
    ("record_address", "KAI_REC_RECORD_ADDRESS", False),
    ("buffer_base", "KAI_REC_BUFFER_BASE", False),
    ("buffer_size", "KAI_REC_BUFFER_SIZE", False),
    ("src_data_base", "KAI_REC_SRC_DATA_BASE", False),
    ("src_data_phys", "KAI_REC_SRC_DATA_PHYS", False),
    ("dst_data_base", "KAI_REC_DST_DATA_BASE", False),
    ("dst_data_phys", "KAI_REC_DST_DATA_PHYS", False),
    ("src_guard_pre_base", "KAI_REC_SRC_GUARD_PRE_BASE", False),
    ("src_guard_post_base", "KAI_REC_SRC_GUARD_POST_BASE", False),
    ("dst_guard_pre_base", "KAI_REC_DST_GUARD_PRE_BASE", False),
    ("dst_guard_post_base", "KAI_REC_DST_GUARD_POST_BASE", False),
    ("input_bytes", "KAI_REC_INPUT_BYTES", False),
    ("input_total_bytes", "KAI_REC_INPUT_TOTAL_BYTES", False),
    ("kirk_command", "KAI_REC_KIRK_COMMAND", False),
    ("kirk_base", "KAI_REC_KIRK_BASE", False),
    ("intc_base", "KAI_REC_INTC_BASE", False),
    ("kirk_irq_bit", "KAI_REC_KIRK_IRQ_BIT", False),
    ("sysreg_busclock_addr", "KAI_REC_SYSREG_BUSCLOCK_ADDR", False),
    ("busclock_kirk_bit", "KAI_REC_BUSCLOCK_KIRK_BIT", False),
    ("expected_config", "KAI_REC_EXPECTED_CONFIG", False),
    ("leaf_start", "KAI_REC_LEAF_START", False),
    ("leaf_end", "KAI_REC_LEAF_END", False),
    ("row_count", "KAI_REC_ROW_COUNT", False),
    ("row_size", "KAI_REC_ROW_SIZE", False),
    ("repeat_count", "KAI_REC_REPEAT_COUNT", False),
    ("completed_rows", "KAI_REC_COMPLETED_ROWS", False),
    ("fatal_stage", "KAI_REC_FATAL_STAGE", False),
    ("fatal_row", "KAI_REC_FATAL_ROW", False),
    ("restore_failed", "KAI_REC_RESTORE_FAILED", False),
    ("kirk_left_non_idle", "KAI_REC_KIRK_LEFT_NON_IDLE", False),
    ("pending_left_set", "KAI_REC_PENDING_LEFT_SET", False),
    ("guard_failed", "KAI_REC_GUARD_FAILED", False),
    ("busclock_restore_failed", "KAI_REC_BUSCLOCK_RESTORE_FAILED", False),
    ("host_io_skipped", "KAI_REC_HOST_IO_SKIPPED", False),
    ("output_open_attempted", "KAI_REC_OUTPUT_OPEN_ATTEMPTED", False),
    ("output_open_result", "KAI_REC_OUTPUT_OPEN_RESULT", True),
    ("unload_permitted", "KAI_REC_UNLOAD_PERMITTED", False),
)

PLAIN_RECORD_FIELDS = {
    "module_uid", "output_open_result", "row_count", "row_size", "repeat_count",
    "completed_rows", "fatal_stage", "fatal_row", "restore_failed",
    "kirk_left_non_idle", "pending_left_set", "guard_failed", "host_io_skipped",
    "output_open_attempted", "unload_permitted", "input_bytes",
    "input_total_bytes", "kirk_command", "busclock_restore_failed",
}

ROW_SCALARS = (
    "row_index", "row_kind", "repetition", "command", "source_phys", "dest_phys",
    "arm_enable", "arm_value", "end_async_enable", "end_async_value",
    "ack_fixed_enable", "ack_fixed_value", "ack_status_enable",
    "poll_loop_budget", "poll_count_budget", "expected_config",
    "entry_latch", "disabled_latch", "restored_latch", "config",
    "busclock_before", "busclock_enabled_read", "busclock_restored_read",
    "precheck_status_1c", "precheck_intc_raw", "precheck_intc_masked",
    "count_before_start", "count_after_start", "count_at_poll_exit", "count_delta",
    "poll_iterations", "poll_exit_reason", "status_at_poll_exit",
    "result_at_poll_exit", "ack_fixed_written", "ack_status_written",
    "ack_status_value", "end_async_written", "recovery_ack_used",
    "recovery_ack_value", "final_status_1c", "final_intc_raw", "final_intc_masked",
    "stage_flags", "observation_flags", "fatal_stage", "sample_valid_mask",
    "host_leaf_called", "host_restore_ok", "host_guard_ok", "host_digest_ok",
    "host_reserved0", "host_reserved1",
)

ROW_LINE_ARRAYS = (
    "dest_line", "guard_src_pre", "guard_src_post", "guard_dst_pre", "guard_dst_post",
)

GUARD_KINDS = {
    "guard_src_pre": LAYOUT["KAI_GUARD_SRC_PRE"],
    "guard_src_post": LAYOUT["KAI_GUARD_SRC_POST"],
    "guard_dst_pre": LAYOUT["KAI_GUARD_DST_PRE"],
    "guard_dst_post": LAYOUT["KAI_GUARD_DST_POST"],
}

SLOT_NAMES = (
    "pre", "started", "complete", "ack_fixed", "ack_status",
    "end_async", "recovery", "final", "restored",
)
SAMPLE_FIELDS = (
    "status_1c", "result_14", "intc_raw", "intc_masked",
    "cause", "cp0_status", "mfic", "count",
)
SLOT_BITS = {
    "pre": LAYOUT["KAI_SLOT_BIT_PRE"],
    "started": LAYOUT["KAI_SLOT_BIT_STARTED"],
    "complete": LAYOUT["KAI_SLOT_BIT_COMPLETE"],
    "ack_fixed": LAYOUT["KAI_SLOT_BIT_ACK_FIXED"],
    "ack_status": LAYOUT["KAI_SLOT_BIT_ACK_STATUS"],
    "end_async": LAYOUT["KAI_SLOT_BIT_END_ASYNC"],
    "recovery": LAYOUT["KAI_SLOT_BIT_RECOVERY"],
    "final": LAYOUT["KAI_SLOT_BIT_FINAL"],
    "restored": LAYOUT["KAI_SLOT_BIT_RESTORED"],
}

HYPOTHESIS_ANOMALIES = {
    "h1_preconditions_met": "preconditions_not_met",
    "h2_latch_suspended_throughout": "latch_not_suspended_throughout",
    "h3_required_stages_reached": "required_stages_not_reached",
    "h4_poll_ended_on_status": "poll_did_not_end_on_status",
    "h5_conditional_writes_match_plan": "conditional_writes_do_not_match_plan",
    "h6_kirk_safe_at_restore": "kirk_not_in_a_safe_state_at_restore",
    "h7_latch_restored": "latch_not_restored",
    "h8_kirk_result_success": "kirk_result_not_success",
    "h9_digest_matches_expected": "digest_does_not_match_expected",
    "h10_guards_intact": "guard_lines_not_intact",
    "h11_samples_consistent": "samples_inconsistent_with_scalars",
    "h12_count_fences_consistent": "count_fences_inconsistent",
    "h15_completion_evidence_sufficient": "completion_evidence_insufficient",
    "h16_precheck_taken_with_clock_on": "precheck_taken_without_the_bus_clock",
    "h17_busclock_restored": "bus_clock_not_restored_to_its_observed_value",
}
RECORD_HYPOTHESES = ("h13_repetitions_agree",)

# Reported but NOT gating.  h14 is an answer about the device, not a statement
# about the validity of the observation: hardware may legitimately leave
# PHASE1_FINISH set through the start write, in which case the poll exits on a
# stale value and the row's completion evidence falls back to the destination
# digest and the result register - which is exactly what h15 requires.  Gating
# on h14 would turn a hardware answer into a probe failure.
REPORTED_ONLY_HYPOTHESES = ("h14_start_clears_status",)

COMPLETION_UNAMBIGUOUS = "unambiguous"
COMPLETION_AMBIGUOUS = "completion_timing_ambiguous"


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


def bit24(value):
    return bool(value & IRQ_BIT)


def paths_alias(left, right):
    """True for the same path, an existing hard link, or a resolved alias."""
    left = pathlib.Path(left)
    right = pathlib.Path(right)
    try:
        if left.exists() and right.exists() and os.path.samefile(left, right):
            return True
    except OSError:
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
        "schema": "psprecomp.kirk-async-irq-probe.normalization-failure.v3",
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


def parse_row(data, index):
    base = LAYOUT["KAI_REC_ROWS"] + index * ROW_SIZE
    row = {}
    for name in ROW_SCALARS:
        row[name] = u32(data, base + LAYOUT["KAI_ROW_" + name.upper()])
    for name in ROW_LINE_ARRAYS:
        offset = base + LAYOUT["KAI_ROW_" + name.upper()]
        row[name] = list(struct.unpack_from(f"<{LINE_WORDS}I", data, offset))
    samples = []
    for slot in range(SAMPLE_SLOTS):
        offset = base + LAYOUT["KAI_ROW_SAMPLES"] + slot * LAYOUT["KAI_SAMPLE_SIZE"]
        words = struct.unpack_from(f"<{SAMPLE_WORDS}I", data, offset)
        samples.append(dict(zip(SAMPLE_FIELDS, words)))
    row["samples"] = samples
    return row


def slot_taken(row, name):
    return bool(row["sample_valid_mask"] & SLOT_BITS[name])


def sample_of(row, name):
    return row["samples"][SLOT_NAMES.index(name)]


def evaluate_row(row, index, expected_sha1):
    anomalies = []
    plan = BUILD.ROW_PLAN[row["row_kind"]] if row["row_kind"] < ROW_KIND_COUNT else None

    def note(name):
        anomalies.append(f"row{index}.{name}")

    stage = row["stage_flags"]
    taken = [name for name in SLOT_NAMES if slot_taken(row, name)]

    hypotheses = {}

    idle_mask = LAYOUT["KAI_STATUS_IDLE_MASK"]
    hypotheses["h1_preconditions_met"] = bool(
        row["entry_latch"] == LAYOUT["KAI_EXPECTED_ENTRY_LATCH"]
        and row["disabled_latch"] == 0
        and row["config"] == row["expected_config"]
        and row["config"] == LAYOUT["KAI_EXPECTED_CONFIG"]
        and (row["precheck_status_1c"] & ~idle_mask & 0xFFFFFFFF) == 0
        and not bit24(row["precheck_intc_raw"])
        and (stage & LAYOUT["KAI_STAGE_PRECONDITIONS_OK"]) != 0
    )

    # Every sample taken before the restore must show the latch suspended; the
    # post-restore sample must show it back at its entry value.
    latch_ok = True
    for name in taken:
        sample = sample_of(row, name)
        expected = row["entry_latch"] if name == "restored" else 0
        if sample["mfic"] != expected:
            latch_ok = False
    hypotheses["h2_latch_suspended_throughout"] = bool(
        latch_ok and slot_taken(row, "restored") and slot_taken(row, "pre")
    )

    hypotheses["h3_required_stages_reached"] = bool(
        (stage & LAYOUT["KAI_STAGE_REQUIRED"]) == LAYOUT["KAI_STAGE_REQUIRED"]
        and (stage & ~LAYOUT["KAI_STAGE_ALL"]) == 0
        and row["fatal_stage"] == LAYOUT["KAI_FATAL_NONE"]
        and row["host_leaf_called"] == 1
        and (row["sample_valid_mask"] & LAYOUT["KAI_SLOT_BITS_REQUIRED"])
        == LAYOUT["KAI_SLOT_BITS_REQUIRED"]
    )

    hypotheses["h4_poll_ended_on_status"] = bool(
        row["poll_exit_reason"] == LAYOUT["KAI_POLL_EXIT_STATUS"]
        and row["status_at_poll_exit"] != 0
        and (stage & LAYOUT["KAI_STAGE_POLL_DONE"]) != 0
        and (row["observation_flags"]
             & (LAYOUT["KAI_OBS_POLL_BUDGET_LOOP"] | LAYOUT["KAI_OBS_POLL_BUDGET_COUNT"])) == 0
    )

    if plan is None:
        hypotheses["h5_conditional_writes_match_plan"] = False
    else:
        pairs = (
            ("arm_enable", "arm_value", "KAI_STAGE_ARM_WRITTEN", "arm_value"),
            ("ack_fixed_enable", "ack_fixed_value", "KAI_STAGE_ACK_FIXED", "ack_fixed_value"),
            ("ack_status_enable", None, "KAI_STAGE_ACK_STATUS", None),
            ("end_async_enable", "end_async_value", "KAI_STAGE_END_ASYNC", "end_async_value"),
        )
        matches = row["arm_enable"] == plan["arm_enable"]
        matches = matches and row["arm_value"] == plan["arm_value"]
        matches = matches and row["ack_fixed_enable"] == plan["ack_fixed_enable"]
        matches = matches and row["ack_fixed_value"] == plan["ack_fixed_value"]
        matches = matches and row["ack_status_enable"] == plan["ack_status_enable"]
        matches = matches and row["end_async_enable"] == plan["end_async_enable"]
        matches = matches and row["end_async_value"] == plan["end_async_value"]
        for enable, _value, stage_macro, _plan_key in pairs:
            performed = (stage & LAYOUT[stage_macro]) != 0
            if performed != bool(row[enable]):
                matches = False
        if bool(row["ack_fixed_enable"]) != bool(row["ack_fixed_written"]):
            matches = False
        if bool(row["ack_status_enable"]) != bool(row["ack_status_written"]):
            matches = False
        if bool(row["end_async_enable"]) != bool(row["end_async_written"]):
            matches = False
        if slot_taken(row, "ack_fixed") != bool(row["ack_fixed_enable"]):
            matches = False
        if slot_taken(row, "ack_status") != bool(row["ack_status_enable"]):
            matches = False
        if slot_taken(row, "end_async") != bool(row["end_async_enable"]):
            matches = False
        if row["command"] != LAYOUT["KAI_KIRK_COMMAND_SHA1"]:
            matches = False
        hypotheses["h5_conditional_writes_match_plan"] = bool(matches)

    hypotheses["h6_kirk_safe_at_restore"] = bool(
        (row["final_status_1c"] & ~idle_mask & 0xFFFFFFFF) == 0
        and not bit24(row["final_intc_raw"])
        and (stage & LAYOUT["KAI_STAGE_SAFE_STATE_VERIFIED"]) != 0
        and (stage & LAYOUT["KAI_STAGE_FINAL_SAMPLED"]) != 0
    )

    hypotheses["h7_latch_restored"] = bool(
        row["restored_latch"] == row["entry_latch"]
        and row["host_restore_ok"] == 1
        and (stage & LAYOUT["KAI_STAGE_RESTORED"]) != 0
        and (stage & LAYOUT["KAI_STAGE_RESTORED_SAMPLED"]) != 0
    )

    hypotheses["h8_kirk_result_success"] = bool(
        row["result_at_poll_exit"] == LAYOUT["KAI_KIRK_RESULT_SUCCESS"]
    )

    # The digest is recomputed here from the pattern definition in the layout
    # header, not trusted from the record's own expected_sha1 field.
    digest_words = list(struct.unpack("<5I", expected_sha1))
    poison = [
        BUILD.guard_word(LAYOUT["KAI_GUARD_DST_POISON"], word)
        for word in range(LINE_WORDS)
    ]
    hypotheses["h9_digest_matches_expected"] = bool(
        row["dest_line"][: LAYOUT["KAI_SHA1_DIGEST_WORDS"]] == digest_words
        and row["dest_line"][LAYOUT["KAI_SHA1_DIGEST_WORDS"]:]
        == poison[LAYOUT["KAI_SHA1_DIGEST_WORDS"]:]
        and row["host_digest_ok"] == 1
    )

    guards_ok = row["host_guard_ok"] == 1
    for name, kind in GUARD_KINDS.items():
        expected = [BUILD.guard_word(kind, word) for word in range(LINE_WORDS)]
        if row[name] != expected:
            guards_ok = False
    hypotheses["h10_guards_intact"] = bool(guards_ok)

    complete = sample_of(row, "complete")
    consistent = (
        complete["status_1c"] == row["status_at_poll_exit"]
        and complete["result_14"] == row["result_at_poll_exit"]
        and bit24(complete["intc_raw"])
        == bool(row["observation_flags"] & LAYOUT["KAI_OBS_PENDING_RAW_AT_COMPLETE"])
        and bit24(complete["intc_masked"])
        == bool(row["observation_flags"] & LAYOUT["KAI_OBS_PENDING_MSK_AT_COMPLETE"])
    )
    final = sample_of(row, "final")
    consistent = consistent and bit24(final["intc_raw"]) == bool(
        row["observation_flags"] & LAYOUT["KAI_OBS_PENDING_RAW_AT_FINAL"]
    )
    # An untaken slot must be all zero: a partially written slot would be a
    # silent hole in the evidence.
    for position, name in enumerate(SLOT_NAMES):
        if slot_taken(row, name):
            continue
        if any(row["samples"][position][field] != 0 for field in SAMPLE_FIELDS):
            consistent = False
    hypotheses["h11_samples_consistent"] = bool(consistent)

    delta = (row["count_at_poll_exit"] - row["count_after_start"]) & 0xFFFFFFFF
    started = sample_of(row, "started")
    hypotheses["h12_count_fences_consistent"] = bool(
        row["count_delta"] == delta
        and ((row["count_after_start"] - row["count_before_start"]) & 0xFFFFFFFF) < 0x10000000
        and delta < row["poll_count_budget"] + 0x10000
        and started["count"] != 0
    )

    # h14: did the 0x0C = 1 store clear the status word?  The `started` sample
    # is taken immediately after that store and its sync.  If the status is
    # still set there, the poll loop below it can exit on a stale value and the
    # completion timing of every later sample in the row is unattributable.
    started_status = started["status_1c"]
    hypotheses["h14_start_clears_status"] = bool(
        slot_taken(row, "started")
        and started_status == 0
        and (stage & LAYOUT["KAI_STAGE_STARTED"]) != 0
    )

    # h15: whichever way h14 went, the row must still carry evidence that KIRK
    # really completed this row's command.  When the start cleared the status,
    # the poll exit is itself that evidence; when it did not, the evidence is
    # the destination digest plus a success result read after the poll.
    digest_backed = bool(
        hypotheses["h9_digest_matches_expected"]
        and hypotheses["h8_kirk_result_success"]
        and row["result_at_poll_exit"] == LAYOUT["KAI_KIRK_RESULT_SUCCESS"]
        and (stage & LAYOUT["KAI_STAGE_POLL_DONE"]) != 0
    )
    hypotheses["h15_completion_evidence_sufficient"] = bool(
        (hypotheses["h14_start_clears_status"] and hypotheses["h4_poll_ended_on_status"])
        or digest_backed
    )

    # h16: KIRK's register block is inert without its bus clock, so every
    # precondition read and every later observation must have been taken with
    # the clock enabled.  The leaf's instruction order is what guarantees this
    # and the static inspector checks it; here the runtime evidence is that the
    # enable stage was reached and the readback really carried the bit.
    busclock_bit = LAYOUT["KAI_BUSCLOCK_KIRK_BIT"]
    hypotheses["h16_precheck_taken_with_clock_on"] = bool(
        (stage & LAYOUT["KAI_STAGE_BUSCLOCK_ENABLED"]) != 0
        and (row["busclock_enabled_read"] & busclock_bit) == busclock_bit
        and (stage & LAYOUT["KAI_STAGE_PRECONDITIONS_OK"]) != 0
    )

    # h17: the mask is put back to the exact value observed at entry, not
    # cleared.  If it arrived enabled, it is left enabled.
    hypotheses["h17_busclock_restored"] = bool(
        (stage & LAYOUT["KAI_STAGE_BUSCLOCK_RESTORED"]) != 0
        and row["busclock_restored_read"] == row["busclock_before"]
    )

    for key, passed in hypotheses.items():
        if key in REPORTED_ONLY_HYPOTHESES:
            continue
        if not passed:
            note(HYPOTHESIS_ANOMALIES[key])

    if row["row_index"] != index:
        note("row_index_mismatch")
    if row["row_kind"] != index % ROW_KIND_COUNT:
        note("row_kind_mismatch")
    if row["repetition"] != index // ROW_KIND_COUNT:
        note("repetition_mismatch")
    if row["host_reserved0"] != 0 or row["host_reserved1"] != 0:
        note("row_reserved_fields_nonzero")

    observations = {
        "arm_written": bool(row["observation_flags"] & LAYOUT["KAI_OBS_ARM_WRITTEN"]),
        "end_async_written": bool(row["observation_flags"] & LAYOUT["KAI_OBS_END_ASYNC_WRITTEN"]),
        "ack_fixed_written": bool(row["observation_flags"] & LAYOUT["KAI_OBS_ACK_FIXED_WRITTEN"]),
        "ack_status_written": bool(
            row["observation_flags"] & LAYOUT["KAI_OBS_ACK_STATUS_WRITTEN"]
        ),
        "recovery_ack_used": bool(row["observation_flags"] & LAYOUT["KAI_OBS_RECOVERY_ACK_USED"]),
        "raw_pending_at_complete": bool(
            row["observation_flags"] & LAYOUT["KAI_OBS_PENDING_RAW_AT_COMPLETE"]
        ),
        "masked_pending_at_complete": bool(
            row["observation_flags"] & LAYOUT["KAI_OBS_PENDING_MSK_AT_COMPLETE"]
        ),
        "raw_pending_at_final": bool(
            row["observation_flags"] & LAYOUT["KAI_OBS_PENDING_RAW_AT_FINAL"]
        ),
        "poll_budget_loop_exhausted": bool(
            row["observation_flags"] & LAYOUT["KAI_OBS_POLL_BUDGET_LOOP"]
        ),
        "poll_budget_count_exhausted": bool(
            row["observation_flags"] & LAYOUT["KAI_OBS_POLL_BUDGET_COUNT"]
        ),
        # The strict observation: did the status read back as exactly zero at
        # the end of the row?  Hardware idles at KAI_STATUS_IDLE_MASK, so this
        # being false is expected and is not an anomaly.
        "final_status_exactly_zero": bool(
            row["stage_flags"] & LAYOUT["KAI_STAGE_IDLE_VERIFIED"]
        ),
        "final_state_safe": bool(
            row["stage_flags"] & LAYOUT["KAI_STAGE_SAFE_STATE_VERIFIED"]
        ),
        "bus_clock_was_already_on_at_entry": bool(
            row["busclock_before"] & LAYOUT["KAI_BUSCLOCK_KIRK_BIT"]
        ),
        "bus_clock_enabled_by_this_row": bool(
            row["stage_flags"] & LAYOUT["KAI_STAGE_BUSCLOCK_ENABLED"]
        ),
        "bus_clock_restored": bool(
            row["stage_flags"] & LAYOUT["KAI_STAGE_BUSCLOCK_RESTORED"]
        ),
    }

    completion_timing = (
        COMPLETION_UNAMBIGUOUS
        if hypotheses["h14_start_clears_status"]
        else COMPLETION_AMBIGUOUS
    )

    normalized = {
        "row_index": row["row_index"],
        "row_kind": row["row_kind"],
        "completion_timing": completion_timing,
        "started_status_1c": hx(started_status),
        "row_kind_name": BUILD.ROW_KIND_NAMES[row["row_kind"]]
        if row["row_kind"] < ROW_KIND_COUNT
        else None,
        "repetition": row["repetition"],
        "scalars": {name: hx(row[name]) for name in ROW_SCALARS},
        "samples": {
            SLOT_NAMES[slot]: {
                "taken": slot_taken(row, SLOT_NAMES[slot]),
                **{field: hx(row["samples"][slot][field]) for field in SAMPLE_FIELDS},
            }
            for slot in range(SAMPLE_SLOTS)
        },
        "lines": {
            name: [hx(word) for word in row[name]]
            for name in ROW_LINE_ARRAYS
        },
        "hypotheses": hypotheses,
        "observations": observations,
        "anomalies": anomalies,
    }
    return normalized, anomalies, hypotheses


def row_transitions(row):
    """The answer-bearing view of one row: status and pending at every step."""
    def step(name):
        if not slot_taken(row, name):
            return None
        sample = sample_of(row, name)
        return {
            "status_1c": hx(sample["status_1c"]),
            "result_14": hx(sample["result_14"]),
            "raw_pending_bit24": bit24(sample["intc_raw"]),
            "masked_pending_bit24": bit24(sample["intc_masked"]),
            "intc_raw": hx(sample["intc_raw"]),
            "intc_masked": hx(sample["intc_masked"]),
            "cause": hx(sample["cause"]),
            "cp0_status": hx(sample["cp0_status"]),
        }

    return {name: step(name) for name in SLOT_NAMES}


def classify_ack(before, after):
    """Describe what one acknowledge write did, without asserting a mechanism."""
    if before is None or after is None:
        return "not_observed"
    status_before = int(before["status_1c"], 16)
    status_after = int(after["status_1c"], 16)
    if status_before == status_after:
        status_effect = "status_unchanged"
    elif status_after == 0:
        status_effect = "status_cleared"
    elif (status_after & status_before) == status_after:
        status_effect = "status_partially_cleared"
    else:
        status_effect = "status_changed_unexpectedly"
    if before["raw_pending_bit24"] == after["raw_pending_bit24"]:
        pending_effect = (
            "pending_still_set" if after["raw_pending_bit24"] else "pending_still_clear"
        )
    elif before["raw_pending_bit24"]:
        pending_effect = "pending_cleared"
    else:
        pending_effect = "pending_raised"
    return f"{status_effect}/{pending_effect}"


def classify_status_after_ack(before, after):
    """Name what the status word did across one acknowledge, without asserting
    a mechanism.  The quiescent device reads KAI_STATUS_IDLE_MASK, so
    "kept the finished bit" is a real and expected outcome, not an error."""
    if before is None or after is None:
        return "not_observed"
    idle_mask = LAYOUT["KAI_STATUS_IDLE_MASK"]
    status_after = int(after["status_1c"], 16)
    if status_after == 0:
        return "cleared_to_zero"
    if status_after == idle_mask:
        return "kept_finished_bit"
    if (status_after & ~idle_mask & 0xFFFFFFFF) == 0:
        return "kept_idle_mask_bits_only"
    return f"other_{after['status_1c']}"


def derive_findings(rows, row_valid, row_timing):
    """Answers to Q1, Q7 and Q8, plus the PSPLink-idle latency samples."""
    by_kind = {}
    for index, row in enumerate(rows):
        by_kind.setdefault(row["row_kind"], []).append((index, row))

    def kind_rows(kind):
        return by_kind.get(kind, [])

    def kind_valid(*kinds):
        indexes = [index for kind in kinds for index, _ in kind_rows(kind)]
        return bool(indexes) and all(row_valid[index] for index in indexes)

    def kind_timing(*kinds):
        indexes = [index for kind in kinds for index, _ in kind_rows(kind)]
        if not indexes or any(row_timing[index] == COMPLETION_AMBIGUOUS
                              for index in indexes):
            return COMPLETION_AMBIGUOUS
        return COMPLETION_UNAMBIGUOUS

    def assertion_view(kind):
        entries = []
        for index, row in kind_rows(kind):
            steps = row_transitions(row)
            entries.append(
                {
                    "row_index": index,
                    "repetition": row["repetition"],
                    "completion_timing": row_timing[index],
                    "started_status_1c": hx(sample_of(row, "started")["status_1c"])
                    if slot_taken(row, "started") else None,
                    "arm_written": bool(row["arm_enable"]),
                    "arm_value": hx(row["arm_value"]),
                    "status_at_complete": steps["complete"]["status_1c"]
                    if steps["complete"]
                    else None,
                    "raw_pending_bit24_at_complete": steps["complete"]["raw_pending_bit24"]
                    if steps["complete"]
                    else None,
                    "masked_pending_bit24_at_complete":
                        steps["complete"]["masked_pending_bit24"]
                        if steps["complete"]
                        else None,
                    "raw_pending_bit24_at_final": steps["final"]["raw_pending_bit24"]
                    if steps["final"]
                    else None,
                }
            )
        return entries

    def asserted(kind):
        values = {
            entry["raw_pending_bit24_at_complete"] for entry in assertion_view(kind)
        }
        if values == {True}:
            return True
        if values == {False}:
            return False
        return None

    firmware = LAYOUT["KAI_ROW_KIND_FIRMWARE"]
    arm_zero = LAYOUT["KAI_ROW_KIND_ARM_ZERO"]
    arm_one = LAYOUT["KAI_ROW_KIND_ARM_ONE"]
    partial = LAYOUT["KAI_ROW_KIND_PARTIAL_ACK"]
    superset = LAYOUT["KAI_ROW_KIND_SUPERSET_ACK"]
    polled = LAYOUT["KAI_ROW_KIND_POLLED"]

    asserted_by_arm = {
        "arm_0x33": asserted(firmware),
        "arm_0x00": asserted(arm_zero),
        "arm_absent_polled": asserted(polled),
        "arm_0x01": asserted(arm_one),
    }
    q1_timing = kind_timing(firmware, arm_zero, arm_one, polled)
    values = [value for value in asserted_by_arm.values() if value is not None]
    if q1_timing == COMPLETION_AMBIGUOUS:
        # The samples may have been taken before KIRK finished, so no
        # conditioning conclusion can be drawn from them at all.
        conditioning = COMPLETION_AMBIGUOUS
    elif len(values) != len(asserted_by_arm):
        conditioning = None
    elif all(values):
        conditioning = "asserts_regardless_of_arm_pattern"
    elif not any(values):
        conditioning = "never_asserts"
    else:
        conditioning = "conditioned_on_arm_pattern"

    def ack_finding(kind, slot_before, slot_after, label):
        entries = []
        for index, row in kind_rows(kind):
            steps = row_transitions(row)
            entries.append(
                {
                    "row_index": index,
                    "repetition": row["repetition"],
                    "completion_timing": row_timing[index],
                    "written_value": label,
                    "before": steps[slot_before],
                    "after": steps[slot_after],
                    "effect": classify_ack(steps[slot_before], steps[slot_after]),
                    "status_after_verdict": classify_status_after_ack(
                        steps[slot_before], steps[slot_after]
                    ),
                    "recovery_ack_used": bool(row["recovery_ack_used"]),
                    "recovery_ack_value": hx(row["recovery_ack_value"]),
                }
            )
        return entries

    def finished_bit_finding():
        """Does the write-back-what-you-read acknowledge leave PHASE1_FINISH
        set?  Reported, never judged: hardware idles with the bit set."""
        entries = []
        for index, row in enumerate(rows):
            if not row["ack_status_enable"] or not slot_taken(row, "ack_status"):
                continue
            steps = row_transitions(row)
            entries.append(
                {
                    "row_index": index,
                    "row_kind": row["row_kind"],
                    "row_kind_name": BUILD.ROW_KIND_NAMES[row["row_kind"]]
                    if row["row_kind"] < ROW_KIND_COUNT else str(row["row_kind"]),
                    "completion_timing": row_timing[index],
                    "acknowledged_value": hx(row["ack_status_value"]),
                    "status_before": steps["complete"]["status_1c"]
                    if steps["complete"] else None,
                    "status_after": steps["ack_status"]["status_1c"],
                    "raw_pending_bit24_after": steps["ack_status"]["raw_pending_bit24"],
                    "verdict": classify_status_after_ack(
                        steps["complete"], steps["ack_status"]
                    ),
                }
            )
        verdicts = {entry["verdict"] for entry in entries}
        summary = verdicts.pop() if len(verdicts) == 1 else None
        return entries, summary

    latency = {}
    for kind, entries in sorted(by_kind.items()):
        latency[BUILD.ROW_KIND_NAMES[kind] if kind < ROW_KIND_COUNT else str(kind)] = [
            {
                "row_index": index,
                "count_before_start": hx(row["count_before_start"]),
                "count_after_start": hx(row["count_after_start"]),
                "count_at_poll_exit": hx(row["count_at_poll_exit"]),
                "count_delta_start_to_complete": row["count_delta"],
                "poll_iterations": row["poll_iterations"],
            }
            for index, row in entries
        ]

    finished_bit_rows, finished_bit_summary = finished_bit_finding()

    return {
        "q1_irq_assertion_and_arm_pattern": {
            "question": "Does KIRK assert INTC bank-0 bit 24 on phase completion, "
                        "and is that assertion conditioned on 0xBDE00020?",
            "rows_valid": kind_valid(firmware, arm_zero, arm_one, polled),
            "completion_timing": q1_timing,
            "asserted_by_arm_pattern": asserted_by_arm,
            "conditioning": conditioning,
            "rows": {
                "firmware_0x33": assertion_view(firmware),
                "arm_zero": assertion_view(arm_zero),
                "arm_one": assertion_view(arm_one),
                "polled_no_arm": assertion_view(polled),
            },
        },
        "q7_end_processing_pattern": {
            "question": "What does a write to 0xBDE00028 do to 0xBDE0001C and to the "
                        "INTC pending bit for a matching, a non-matching and a "
                        "superset mask?",
            "rows_valid": kind_valid(firmware, partial, superset),
            "completion_timing": kind_timing(firmware, partial, superset),
            "ack_leaves_status_finished_bit": {
                "question": "After writing back the status it read, does "
                            "0xBDE0001C stay at PHASE1_FINISH, go to zero, or "
                            "something else?",
                "summary": finished_bit_summary,
                "rows": finished_bit_rows,
            },
            "matching_mask_equal_to_status": ack_finding(
                firmware, "complete", "ack_status", "status_read_back"
            ),
            "non_matching_mask_0x10": ack_finding(
                partial, "complete", "ack_fixed", hx(LAYOUT["KAI_ACK_NON_MATCHING"])
            ),
            "non_matching_then_status": ack_finding(
                partial, "ack_fixed", "ack_status", "status_read_back"
            ),
            "superset_mask_0x33": ack_finding(
                superset, "complete", "ack_fixed", hx(LAYOUT["KAI_ACK_SUPERSET"])
            ),
        },
        "q8_polled_shape": {
            "question": "Does a polled completion with no arm pattern assert bit 24 "
                        "before the acknowledge, and does the acknowledge clear it?",
            "rows_valid": kind_valid(polled),
            "completion_timing": kind_timing(polled),
            "assertion": assertion_view(polled),
            "acknowledge": ack_finding(polled, "complete", "ack_status", "status_read_back"),
        },
        "bus_clock": {
            "question": "What did the SYSCON bus-clock mask at 0xBC100050 hold "
                        "before this module touched it, and did enabling "
                        "KIRK_BUS_CLOCK change what 0xBDE0001C reads?",
            "rows_valid": all(row_valid),
            "register": hx(LAYOUT["KAI_SYSREG_BASE"] + LAYOUT["KAI_SYSREG_OFF_BUSCLOCK"]),
            "kirk_bit": hx(LAYOUT["KAI_BUSCLOCK_KIRK_BIT"]),
            "rows": [
                {
                    "row_index": index,
                    "before": hx(row["busclock_before"]),
                    "kirk_clock_already_on": bool(
                        row["busclock_before"] & LAYOUT["KAI_BUSCLOCK_KIRK_BIT"]
                    ),
                    "enabled_readback": hx(row["busclock_enabled_read"]),
                    "restored_readback": hx(row["busclock_restored_read"]),
                    "restored_exactly": row["busclock_restored_read"]
                    == row["busclock_before"],
                    "first_status_1c_with_clock_on": hx(row["precheck_status_1c"]),
                    "status_1c_after_restore": hx(
                        sample_of(row, "restored")["status_1c"]
                    )
                    if slot_taken(row, "restored") else None,
                }
                for index, row in enumerate(rows)
            ],
        },
        "latency_count_deltas": {
            "units": "CP0 Count ticks between the fence after the 0x0C=1 store and "
                     "the fence at poll exit",
            "context": "psplink_idle_not_canonical",
            "rows_valid": all(row_valid),
            "by_kind": latency,
        },
    }


def check_repetitions(rows, normalized_rows):
    """The answer-bearing observations must agree across repetitions."""
    fields = (
        "status_at_poll_exit",
        "result_at_poll_exit",
        "final_status_1c",
        "poll_exit_reason",
        "recovery_ack_used",
    )
    disagreements = []
    for kind in range(ROW_KIND_COUNT):
        members = [row for row in rows if row["row_kind"] == kind]
        if len(members) < 2:
            disagreements.append(f"kind{kind}.missing_repetition")
            continue
        first = members[0]
        for other in members[1:]:
            for name in fields:
                if first[name] != other[name]:
                    disagreements.append(f"kind{kind}.{name}")
            for slot in SLOT_NAMES:
                if slot_taken(first, slot) != slot_taken(other, slot):
                    disagreements.append(f"kind{kind}.slot_{slot}_taken")
                    continue
                if not slot_taken(first, slot):
                    continue
                left = sample_of(first, slot)
                right = sample_of(other, slot)
                if left["status_1c"] != right["status_1c"]:
                    disagreements.append(f"kind{kind}.{slot}.status_1c")
                if bit24(left["intc_raw"]) != bit24(right["intc_raw"]):
                    disagreements.append(f"kind{kind}.{slot}.raw_pending_bit24")
                if bit24(left["intc_masked"]) != bit24(right["intc_masked"]):
                    disagreements.append(f"kind{kind}.{slot}.masked_pending_bit24")
    return sorted(set(disagreements))


def parse_record(data, manifest=None):
    if len(data) != RECORD_SIZE:
        raise NormalizeError(
            f"raw size mismatch: expected {RECORD_SIZE}, got {len(data)}"
        )

    magic = data[LAYOUT["KAI_REC_MAGIC"]:LAYOUT["KAI_REC_MAGIC"] + LAYOUT["KAI_REC_MAGIC_BYTES"]]
    if magic != BUILD.RECORD_MAGIC:
        raise NormalizeError(f"record magic mismatch: {magic!r}")
    if u32(data, LAYOUT["KAI_REC_RECORD_SIZE"]) != RECORD_SIZE:
        raise NormalizeError("embedded record size mismatch")
    if u32(data, LAYOUT["KAI_REC_END_MAGIC"]) != BUILD.END_MAGIC:
        raise NormalizeError("record end magic mismatch")
    if u32(data, LAYOUT["KAI_REC_SCHEMA_VERSION"]) != BUILD.SCHEMA_VERSION:
        raise NormalizeError("record schema version mismatch")
    if u32(data, LAYOUT["KAI_REC_PAYLOAD_VERSION"]) != BUILD.PAYLOAD_VERSION_NUMBER:
        raise NormalizeError("record payload version mismatch")
    reserved = struct.unpack_from(
        f"<{LAYOUT['KAI_REC_RESERVED_WORDS']}I", data, LAYOUT["KAI_REC_RESERVED"]
    )
    if any(reserved):
        raise NormalizeError("reserved record fields are nonzero")
    stored_checksum = u32(data, CHECKSUM_OFFSET)
    if checksum(data) != stored_checksum:
        raise NormalizeError("structural checksum mismatch")

    source_sha = ascii_digest(
        data[LAYOUT["KAI_REC_SOURCE_BUNDLE_SHA256"]:
             LAYOUT["KAI_REC_SOURCE_BUNDLE_SHA256"] + 64],
        "source bundle digest",
    )
    sequence_sha = ascii_digest(
        data[LAYOUT["KAI_REC_SEQUENCE_WORDS_SHA256"]:
             LAYOUT["KAI_REC_SEQUENCE_WORDS_SHA256"] + 64],
        "sequence words digest",
    )
    profile_sha = ascii_digest(
        data[LAYOUT["KAI_REC_TRACE_PROFILE_SHA256"]:
             LAYOUT["KAI_REC_TRACE_PROFILE_SHA256"] + 64],
        "trace profile digest",
    )
    recorded_sha1 = bytes(
        data[LAYOUT["KAI_REC_EXPECTED_SHA1"]:
             LAYOUT["KAI_REC_EXPECTED_SHA1"] + LAYOUT["KAI_REC_EXPECTED_SHA1_BYTES"]]
    )

    scalars = {}
    for name, macro, signed in RECORD_SCALARS:
        value = u32(data, LAYOUT[macro])
        scalars[name] = s32(value) if signed else value

    identity_errors = []
    if manifest is None:
        identity_errors.append("manifest required for a qualified claim")
    elif not isinstance(manifest, dict):
        identity_errors.append("manifest must be a JSON object")
    else:
        expected = {
            "schema": BUILD.SCHEMA,
            "probe_id": BUILD.PROBE_ID,
            "payload_version": BUILD.PAYLOAD_VERSION,
            "row_count": ROW_COUNT,
            "row_kind_count": ROW_KIND_COUNT,
            "repeat_count": REPEAT_COUNT,
            "row_size_bytes": ROW_SIZE,
            "record_size_bytes": RECORD_SIZE,
            "output_path": BUILD.OUTPUT_PATH,
            "expected_sha1": BUILD.expected_sha1().hex(),
            "source_bundle_sha256": source_sha,
            "sequence_words_sha256": sequence_sha,
            "trace_profile_sha256": profile_sha,
        }
        for key, value in expected.items():
            if manifest.get(key) != value:
                identity_errors.append(f"manifest {key} mismatch")
    if sequence_sha != BUILD.sequence_digest():
        identity_errors.append("embedded sequence digest does not match this source tree")
    # The record's own expected digest is never trusted for the hypothesis; it
    # is only cross-checked against the one this source tree computes.
    if recorded_sha1 != BUILD.expected_sha1():
        identity_errors.append("embedded expected SHA-1 does not match this source tree")

    anomalies = []
    if scalars["row_count"] != ROW_COUNT:
        anomalies.append("record.row_count_mismatch")
    if scalars["row_size"] != ROW_SIZE:
        anomalies.append("record.row_size_mismatch")
    if scalars["repeat_count"] != REPEAT_COUNT:
        anomalies.append("record.repeat_count_mismatch")
    if scalars["completed_rows"] != ROW_COUNT:
        anomalies.append("record.completed_rows_less_than_row_count")
    if scalars["fatal_stage"] != 0:
        anomalies.append("record.fatal_stage_nonzero")
    if scalars["restore_failed"] != 0:
        anomalies.append("record.restore_failed")
    if scalars["kirk_left_non_idle"] != 0:
        anomalies.append("record.kirk_left_non_idle")
    if scalars["pending_left_set"] != 0:
        anomalies.append("record.pending_left_set")
    if scalars["guard_failed"] != 0:
        anomalies.append("record.guard_failed")
    if scalars["busclock_restore_failed"] != 0:
        anomalies.append("record.busclock_restore_failed")
    if scalars["sysreg_busclock_addr"] != (
        LAYOUT["KAI_SYSREG_BASE"] + LAYOUT["KAI_SYSREG_OFF_BUSCLOCK"]
    ):
        anomalies.append("record.sysreg_busclock_addr_mismatch")
    if scalars["busclock_kirk_bit"] != LAYOUT["KAI_BUSCLOCK_KIRK_BIT"]:
        anomalies.append("record.busclock_kirk_bit_mismatch")
    if scalars["host_io_skipped"] != 0:
        anomalies.append("record.host_io_skipped")
    if scalars["unload_permitted"] != 1:
        anomalies.append("record.unload_not_permitted")
    if scalars["kirk_command"] != LAYOUT["KAI_KIRK_COMMAND_SHA1"]:
        anomalies.append("record.kirk_command_mismatch")
    if scalars["kirk_base"] != LAYOUT["KAI_KIRK_BASE"]:
        anomalies.append("record.kirk_base_mismatch")
    if scalars["intc_base"] != LAYOUT["KAI_INTC_BASE"]:
        anomalies.append("record.intc_base_mismatch")
    if scalars["kirk_irq_bit"] != IRQ_BIT:
        anomalies.append("record.kirk_irq_bit_mismatch")
    if scalars["input_bytes"] != LAYOUT["KAI_INPUT_BYTES"]:
        anomalies.append("record.input_bytes_mismatch")
    if scalars["input_total_bytes"] != LAYOUT["KAI_INPUT_TOTAL_BYTES"]:
        anomalies.append("record.input_total_bytes_mismatch")
    if scalars["module_uid"] < 0:
        anomalies.append("record.module_uid_invalid")
    if scalars["output_open_attempted"] != 1 or scalars["output_open_result"] < 0:
        anomalies.append("record.output_open_not_successful")
    if scalars["src_data_phys"] != (scalars["src_data_base"] & LAYOUT["KAI_PHYS_MASK"]):
        anomalies.append("record.source_physical_address_mismatch")
    if scalars["dst_data_phys"] != (scalars["dst_data_base"] & LAYOUT["KAI_PHYS_MASK"]):
        anomalies.append("record.destination_physical_address_mismatch")

    raw_rows = []
    normalized_rows = []
    row_valid = []
    row_timing = []
    hypothesis_totals = {
        key: True for key in list(HYPOTHESIS_ANOMALIES) + list(REPORTED_ONLY_HYPOTHESES)
    }
    expected_sha1 = BUILD.expected_sha1()
    for index in range(ROW_COUNT):
        row = parse_row(data, index)
        normalized_row, row_anomalies, hypotheses = evaluate_row(row, index, expected_sha1)
        raw_rows.append(row)
        normalized_rows.append(normalized_row)
        row_timing.append(normalized_row["completion_timing"])
        gating = {
            key: value
            for key, value in hypotheses.items()
            if key not in REPORTED_ONLY_HYPOTHESES
        }
        row_valid.append(all(gating.values()) and not row_anomalies)
        anomalies.extend(row_anomalies)
        for key, passed in hypotheses.items():
            hypothesis_totals[key] = hypothesis_totals[key] and passed

    disagreements = check_repetitions(raw_rows, normalized_rows)
    hypothesis_totals["h13_repetitions_agree"] = not disagreements
    if disagreements:
        anomalies.append("record.repetitions_disagree")

    findings = derive_findings(raw_rows, row_valid, row_timing)
    ambiguous_rows = [
        index for index, timing in enumerate(row_timing) if timing == COMPLETION_AMBIGUOUS
    ]

    gating_totals = {
        key: value
        for key, value in hypothesis_totals.items()
        if key not in REPORTED_ONLY_HYPOTHESES
    }
    qualified = (
        not anomalies
        and not identity_errors
        and all(gating_totals.values())
        and scalars["completed_rows"] == ROW_COUNT
        and scalars["fatal_stage"] == 0
    )

    return {
        "schema": "psprecomp.kirk-async-irq-probe.normalized.v3",
        "probe_id": BUILD.PROBE_ID,
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "raw_size": len(data),
        "raw_hex": data.hex(),
        "structural_checksum": hx(stored_checksum),
        "source_bundle_sha256": source_sha,
        "sequence_words_sha256": sequence_sha,
        "trace_profile_sha256": profile_sha,
        "expected_sha1": expected_sha1.hex(),
        "recorded_expected_sha1": recorded_sha1.hex(),
        "identity_errors": identity_errors,
        "record": {
            name: (value if name in PLAIN_RECORD_FIELDS else hx(value))
            for name, value in scalars.items()
        },
        "rows": normalized_rows,
        "hypotheses": hypothesis_totals,
        "hypothesis_gates_the_claim": {
            key: key not in REPORTED_ONLY_HYPOTHESES for key in hypothesis_totals
        },
        "completion_timing": (
            COMPLETION_UNAMBIGUOUS if not ambiguous_rows else COMPLETION_AMBIGUOUS
        ),
        "completion_timing_ambiguous_rows": ambiguous_rows,
        "repetition_disagreements": disagreements,
        "anomalies": anomalies,
        "findings": findings,
        "classification": CLASSIFICATION if qualified else None,
        "classification_claimed": qualified,
        "hardware_status": "raw record decoded; the classification states only that "
                           "the observation is valid, never what KIRK does. A claimed "
                           "classification with completion_timing "
                           "'completion_timing_ambiguous' means the record is sound but "
                           "the per-sample timing of KIRK's completion cannot be "
                           "attributed, so the Q1/Q7/Q8 findings are observations only.",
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
        print(f"KIRK async IRQ normalization failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
