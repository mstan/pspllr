#!/usr/bin/env python3
"""Lossless normalizer for a raw MTIC / Status.IE coupling probe record.

Structural failures never produce a repaired record: they produce a failure
envelope that preserves the raw bytes verbatim.

Two things are kept strictly apart.

* **Hypotheses** are statements about the *validity* of the observation - the
  entry preconditions held, every required stage was reached, every value the
  leaf wrote is the value its plan says it wrote, the latch and Status were
  restored exactly, untaken sample slots are all zero, the two repetitions
  agree.  The top-level classification is claimed only when every gating
  hypothesis holds for every row.  No hypothesis asserts an answer to the
  coupling question, so a surprising hardware answer - "MTIC does not touch
  Status bit 0", "mtc0 Status.IE is invisible to MFIC", "the immediate read
  lags the settled one" - can never look like a failure.
* **Findings** are the answers themselves, derived from the raw rows and
  reported whether or not the claim is made.  Each finding carries
  ``rows_valid``; a finding whose ``rows_valid`` is false is an observation,
  not evidence.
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
    "psprecomp_msi_build_id_normalize", HERE / "generate_build_id.py"
)
BUILD = importlib.util.module_from_spec(_spec)
sys.modules["psprecomp_msi_build_id_normalize"] = BUILD
_spec.loader.exec_module(BUILD)

LAYOUT = BUILD.LAYOUT
RECORD_SIZE = BUILD.RECORD_SIZE_BYTES
ROW_SIZE = BUILD.ROW_SIZE_BYTES
ROW_COUNT = BUILD.ROW_COUNT
ROW_KIND_COUNT = BUILD.ROW_KIND_COUNT
ORDER_COUNT = BUILD.ORDER_COUNT
REPEAT_COUNT = BUILD.REPEAT_COUNT
CHECKSUM_OFFSET = LAYOUT["MSI_REC_STRUCTURAL_CHECKSUM"]
SAMPLE_SLOTS = LAYOUT["MSI_SAMPLE_SLOTS"]
SAMPLE_WORDS = LAYOUT["MSI_SAMPLE_WORDS"]
IE_BIT = LAYOUT["MSI_STATUS_IE_BIT"]
EXL_ERL = LAYOUT["MSI_STATUS_EXL_ERL_MASK"]
IP_MASK = LAYOUT["MSI_CAUSE_IP_MASK"]

CLASSIFICATION = "mtic_status_ie_observation_valid"

RECORD_SCALARS = (
    ("module_uid", "MSI_REC_MODULE_UID", True),
    ("record_address", "MSI_REC_RECORD_ADDRESS", False),
    ("leaf_start", "MSI_REC_LEAF_START", False),
    ("leaf_end", "MSI_REC_LEAF_END", False),
    ("row_count", "MSI_REC_ROW_COUNT", False),
    ("row_size", "MSI_REC_ROW_SIZE", False),
    ("repeat_count", "MSI_REC_REPEAT_COUNT", False),
    ("completed_rows", "MSI_REC_COMPLETED_ROWS", False),
    ("fatal_stage", "MSI_REC_FATAL_STAGE", False),
    ("fatal_row", "MSI_REC_FATAL_ROW", False),
    ("restore_failed", "MSI_REC_RESTORE_FAILED", False),
    ("host_io_skipped", "MSI_REC_HOST_IO_SKIPPED", False),
    ("output_open_attempted", "MSI_REC_OUTPUT_OPEN_ATTEMPTED", False),
    ("output_open_result", "MSI_REC_OUTPUT_OPEN_RESULT", True),
    ("unload_permitted", "MSI_REC_UNLOAD_PERMITTED", False),
    ("expected_entry_latch", "MSI_REC_EXPECTED_ENTRY_LATCH", False),
    ("settle_nops", "MSI_REC_SETTLE_NOPS", False),
)

PLAIN_RECORD_FIELDS = {
    "module_uid", "output_open_result", "row_count", "row_size", "repeat_count",
    "completed_rows", "fatal_stage", "fatal_row", "restore_failed",
    "host_io_skipped", "output_open_attempted", "unload_permitted",
    "expected_entry_latch", "settle_nops",
}

ROW_SCALARS = (
    "row_index", "row_kind", "repetition", "op_class", "sample_order",
    "expected_entry_latch", "settle_nops", "input_reserved",
    "entry_latch", "entry_status", "entry_cause", "entry_config", "latch0_status",
    "op1_written", "op2_written", "op3_written", "op4_written",
    "restored_latch", "restored_status", "restored_cause",
    "stage_flags", "observation_flags", "fatal_stage", "sample_valid_mask",
    "host_leaf_called", "host_restore_ok", "host_reserved0", "host_reserved1",
)

SLOT_NAMES = (
    "entry",
    "op1_immediate", "op1_settled",
    "op2_immediate", "op2_settled",
    "op3_immediate", "op3_settled",
    "op4_immediate", "op4_settled",
)
SAMPLE_FIELDS = (
    "status_a", "mfic_a", "status_b", "mfic_b", "cause", "count", "reserved0", "reserved1",
)
SLOT_BITS = {name: LAYOUT["MSI_SLOT_BIT_" + name.upper()] for name in SLOT_NAMES}

OP_DONE_STAGE = {
    1: LAYOUT["MSI_STAGE_OP1_DONE"],
    2: LAYOUT["MSI_STAGE_OP2_DONE"],
    3: LAYOUT["MSI_STAGE_OP3_DONE"],
    4: LAYOUT["MSI_STAGE_OP4_DONE"],
}
OP_SAMPLED_STAGE = {
    1: LAYOUT["MSI_STAGE_OP1_SAMPLED"],
    2: LAYOUT["MSI_STAGE_OP2_SAMPLED"],
    3: LAYOUT["MSI_STAGE_OP3_SAMPLED"],
    4: LAYOUT["MSI_STAGE_OP4_SAMPLED"],
}

HYPOTHESIS_ANOMALIES = {
    "h1_entry_preconditions_met": "entry_preconditions_not_met",
    "h2_required_stages_reached": "required_stages_not_reached",
    "h3_written_values_match_plan": "written_values_do_not_match_plan",
    "h4_latch_and_status_restored": "latch_or_status_not_restored",
    "h5_untaken_slots_zero": "untaken_slots_not_zero",
    "h6_set_row_not_gated_out": "mtc0_set_row_skipped_on_pending_ip",
}
RECORD_HYPOTHESES = ("h7_repetitions_agree",)

# Reported, never gating: these are answers about the CPU, not statements about
# the validity of the observation.
REPORTED_ONLY_HYPOTHESES = (
    "h8_no_intra_sample_drift",
    "h9_immediate_equals_settled",
    "h10_no_interrupt_taken_mid_row",
)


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


def ie(value):
    return value & IE_BIT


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
        "schema": "psprecomp.mtic-status-ie-probe.normalization-failure.v1",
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
    base = LAYOUT["MSI_REC_ROWS"] + index * ROW_SIZE
    row = {}
    for name in ROW_SCALARS:
        row[name] = u32(data, base + LAYOUT["MSI_ROW_" + name.upper()])
    samples = []
    for slot in range(SAMPLE_SLOTS):
        offset = base + LAYOUT["MSI_ROW_SAMPLES"] + slot * LAYOUT["MSI_SAMPLE_SIZE"]
        words = struct.unpack_from(f"<{SAMPLE_WORDS}I", data, offset)
        samples.append(dict(zip(SAMPLE_FIELDS, words)))
    row["samples"] = samples
    return row


def slot_taken(row, name):
    return bool(row["sample_valid_mask"] & SLOT_BITS[name])


def sample_of(row, name):
    return row["samples"][SLOT_NAMES.index(name)]


def planned_value(row, spec):
    """Recompute the value one operation must have written, from the row's own
    entry/latch0 reads and the plan in generate_build_id.OP_PLAN."""
    if spec == "zero":
        return 0
    if spec == "entry_latch":
        return row["entry_latch"]
    if spec == "entry_status":
        return row["entry_status"]
    if spec == "entry_status_ie_clear":
        return row["entry_status"] & ~IE_BIT & 0xFFFFFFFF
    if spec == "latch0_status":
        return row["latch0_status"]
    if spec == "latch0_status_ie_set":
        return row["latch0_status"] | IE_BIT
    raise NormalizeError(f"unknown plan value {spec}")


def evaluate_row(row, index):
    anomalies = []
    kind = row["row_kind"]
    plan = BUILD.ROW_PLAN[kind] if kind < ROW_KIND_COUNT else None

    def note(name):
        anomalies.append(f"row{index}.{name}")

    stage = row["stage_flags"]
    obs = row["observation_flags"]
    hypotheses = {}

    hypotheses["h1_entry_preconditions_met"] = bool(
        row["entry_latch"] == row["expected_entry_latch"]
        and row["expected_entry_latch"] == LAYOUT["MSI_EXPECTED_ENTRY_LATCH"]
        and (row["entry_status"] & EXL_ERL) == 0
        and (stage & LAYOUT["MSI_STAGE_PRECONDITIONS_OK"]) != 0
        and (stage & LAYOUT["MSI_STAGE_ENTRY_SAMPLED"]) != 0
        and row["settle_nops"] == LAYOUT["MSI_SETTLE_NOPS"]
        and row["input_reserved"] == 0
    )

    if plan is None:
        hypotheses["h2_required_stages_reached"] = False
        hypotheses["h3_written_values_match_plan"] = False
        hypotheses["h6_set_row_not_gated_out"] = False
    else:
        required = plan["required_stage_flags"]
        required_slots = plan["required_slot_bits"]
        hypotheses["h2_required_stages_reached"] = bool(
            (stage & required) == required
            and (stage & ~LAYOUT["MSI_STAGE_ALL"]) == 0
            and row["fatal_stage"] == LAYOUT["MSI_FATAL_NONE"]
            and row["host_leaf_called"] == 1
            and (row["sample_valid_mask"] & required_slots) == required_slots
            and (row["sample_valid_mask"] & ~LAYOUT["MSI_SLOT_BITS_FOUR_OPS"]) == 0
            and row["op_class"] == plan["op_class"]
            and row["sample_order"] == plan["sample_order"]
        )
        matches = True
        operations = plan["operations"]
        for position in range(1, 5):
            written = row[f"op{position}_written"]
            if position <= len(operations):
                expected = planned_value(row, operations[position - 1]["written"])
                if written != expected:
                    matches = False
                if (stage & OP_DONE_STAGE[position]) == 0:
                    matches = False
                if (stage & OP_SAMPLED_STAGE[position]) == 0:
                    matches = False
            else:
                if written != 0:
                    matches = False
                if (stage & (OP_DONE_STAGE[position] | OP_SAMPLED_STAGE[position])) != 0:
                    matches = False
        if plan["op_class"] != LAYOUT["MSI_OP_CLASS_MTIC_ZERO_MTC0_SET_IE"]:
            if row["latch0_status"] != 0:
                matches = False
        hypotheses["h3_written_values_match_plan"] = bool(matches)
        hypotheses["h6_set_row_not_gated_out"] = bool(
            plan["op_class"] != LAYOUT["MSI_OP_CLASS_MTIC_ZERO_MTC0_SET_IE"]
            or ((obs & LAYOUT["MSI_OBS_PENDING_IP_AT_SET"]) == 0
                and row["fatal_stage"] != LAYOUT["MSI_FATAL_PENDING_IP_AT_SET"])
        )

    hypotheses["h4_latch_and_status_restored"] = bool(
        row["restored_latch"] == row["entry_latch"]
        and row["restored_status"] == row["entry_status"]
        and row["host_restore_ok"] == 1
        and (stage & LAYOUT["MSI_STAGE_RESTORED"]) != 0
        and (stage & LAYOUT["MSI_STAGE_RESTORED_SAMPLED"]) != 0
    )

    untaken_zero = True
    for position, name in enumerate(SLOT_NAMES):
        sample = row["samples"][position]
        if sample["reserved0"] != 0 or sample["reserved1"] != 0:
            untaken_zero = False
        if slot_taken(row, name):
            continue
        if any(sample[field] != 0 for field in SAMPLE_FIELDS):
            untaken_zero = False
    hypotheses["h5_untaken_slots_zero"] = bool(untaken_zero)

    # Reported-only hypotheses.
    drift_free = True
    immediate_equals_settled = True
    taken = [name for name in SLOT_NAMES if slot_taken(row, name)]
    for name in taken:
        sample = sample_of(row, name)
        if ie(sample["status_a"]) != ie(sample["status_b"]) or sample["mfic_a"] != sample["mfic_b"]:
            drift_free = False
    for position in range(1, 5):
        immediate = f"op{position}_immediate"
        settled = f"op{position}_settled"
        if slot_taken(row, immediate) and slot_taken(row, settled):
            left = sample_of(row, immediate)
            right = sample_of(row, settled)
            if ie(left["status_a"]) != ie(right["status_a"]) or left["mfic_a"] != right["mfic_a"]:
                immediate_equals_settled = False
    hypotheses["h8_no_intra_sample_drift"] = bool(drift_free)
    hypotheses["h9_immediate_equals_settled"] = bool(immediate_equals_settled)
    # An interrupt taken mid-row would show as a change in Cause.IP or as an
    # EPC-bearing exception; the leaf records Cause in every sample.  A row in
    # which every taken sample's Cause.IP equals the entry Cause.IP had no
    # pending-bit change while it ran.
    entry_ip = row["entry_cause"] & IP_MASK
    hypotheses["h10_no_interrupt_taken_mid_row"] = bool(
        all((sample_of(row, name)["cause"] & IP_MASK) == entry_ip for name in taken)
        and (row["restored_cause"] & IP_MASK) == entry_ip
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
        "entry_ie_set": bool(obs & LAYOUT["MSI_OBS_ENTRY_IE_SET"]),
        "entry_exl_or_erl": bool(obs & LAYOUT["MSI_OBS_ENTRY_EXL_OR_ERL"]),
        "entry_cause_ip_nonzero": bool(obs & LAYOUT["MSI_OBS_ENTRY_CAUSE_IP_NONZERO"]),
        "latch0_ie_set": bool(obs & LAYOUT["MSI_OBS_LATCH0_IE_SET"]),
        "pending_ip_at_set": bool(obs & LAYOUT["MSI_OBS_PENDING_IP_AT_SET"]),
        "clear_was_noop": bool(obs & LAYOUT["MSI_OBS_CLEAR_WAS_NOOP"]),
        "entry_status_ie_bit": ie(row["entry_status"]),
        "entry_latch": row["entry_latch"],
    }

    normalized = {
        "row_index": row["row_index"],
        "row_kind": row["row_kind"],
        "row_kind_name": BUILD.ROW_KIND_NAMES[kind] if kind < ROW_KIND_COUNT else None,
        "op_class": row["op_class"],
        "sample_order": row["sample_order"],
        "repetition": row["repetition"],
        "scalars": {name: hx(row[name]) for name in ROW_SCALARS},
        "samples": {
            SLOT_NAMES[slot]: {
                "taken": slot_taken(row, SLOT_NAMES[slot]),
                **{field: hx(row["samples"][slot][field]) for field in SAMPLE_FIELDS},
                "status_a_ie": ie(row["samples"][slot]["status_a"]),
                "status_b_ie": ie(row["samples"][slot]["status_b"]),
            }
            for slot in range(SAMPLE_SLOTS)
        },
        "hypotheses": hypotheses,
        "observations": observations,
        "anomalies": anomalies,
    }
    return normalized, anomalies, hypotheses


def step_view(row, name):
    if not slot_taken(row, name):
        return None
    sample = sample_of(row, name)
    return {
        "status": hx(sample["status_a"]),
        "status_ie": ie(sample["status_a"]),
        "mfic": sample["mfic_a"],
        "status_second_read": hx(sample["status_b"]),
        "status_second_read_ie": ie(sample["status_b"]),
        "mfic_second_read": sample["mfic_b"],
        "cause": hx(sample["cause"]),
    }


def coupled_verdict(pairs):
    """Given (status_ie, mfic) pairs, name the relation without judging it."""
    if any(pair is None for pair in pairs):
        return "not_observed"
    if all(status == mfic for status, mfic in pairs):
        return "status_ie_equals_mfic"
    if all(status != mfic for status, mfic in pairs):
        return "status_ie_never_equals_mfic"
    return "status_ie_and_mfic_disagree_in_some_samples"


def derive_findings(rows, row_valid):
    """The coupling answers, per operation class, plus ordering and timing."""
    by_class = {}
    for index, row in enumerate(rows):
        by_class.setdefault(row["op_class"], []).append((index, row))

    def class_valid(op_class):
        entries = by_class.get(op_class, [])
        return bool(entries) and all(row_valid[index] for index, _ in entries)

    def rows_view(op_class, slots):
        entries = []
        for index, row in by_class.get(op_class, []):
            entries.append(
                {
                    "row_index": index,
                    "repetition": row["repetition"],
                    "sample_order": BUILD.ORDER_NAMES[row["sample_order"]]
                    if row["sample_order"] < ORDER_COUNT else str(row["sample_order"]),
                    "entry_status": hx(row["entry_status"]),
                    "entry_latch": row["entry_latch"],
                    "latch0_status": hx(row["latch0_status"]),
                    "written": {
                        f"op{position}": hx(row[f"op{position}_written"])
                        for position in range(1, 5)
                    },
                    "steps": {name: step_view(row, name) for name in slots},
                }
            )
        return entries

    def pairs(op_class, slot, field="status_ie"):
        result = []
        for _, row in by_class.get(op_class, []):
            view = step_view(row, slot)
            if view is None:
                result.append(None)
            else:
                result.append((view[field], view["mfic"]))
        return result

    def uniform(values):
        distinct = {value for value in values}
        if len(distinct) == 1:
            return distinct.pop()
        return None

    mtic_class = LAYOUT["MSI_OP_CLASS_MTIC_SUSPEND_RESTORE"]
    clear_class = LAYOUT["MSI_OP_CLASS_MTC0_CLEAR_IE"]
    set_class = LAYOUT["MSI_OP_CLASS_MTIC_ZERO_MTC0_SET_IE"]

    # --- Q2a: does MTIC write Status bit 0?
    two_op_slots = ("entry", "op1_immediate", "op1_settled", "op2_immediate", "op2_settled")
    mtic_status_after_zero = uniform(
        [view["status_ie"] for _, row in by_class.get(mtic_class, [])
         for view in [step_view(row, "op1_settled")] if view is not None]
    )
    mtic_status_after_restore = uniform(
        [view["status_ie"] for _, row in by_class.get(mtic_class, [])
         for view in [step_view(row, "op2_settled")] if view is not None]
    )
    mtic_status_at_entry = uniform(
        [ie(row["entry_status"]) for _, row in by_class.get(mtic_class, [])]
    )
    if None in (mtic_status_at_entry, mtic_status_after_zero, mtic_status_after_restore):
        mtic_verdict = None
    elif (mtic_status_at_entry, mtic_status_after_zero, mtic_status_after_restore) == (1, 0, 1):
        mtic_verdict = "mtic_writes_status_ie"
    elif mtic_status_at_entry == mtic_status_after_zero == mtic_status_after_restore:
        mtic_verdict = "mtic_leaves_status_ie_unchanged"
    else:
        mtic_verdict = "mtic_changes_status_ie_asymmetrically"

    # --- Q2b: does an mtc0 that clears Status.IE (latch untouched) read back
    # through MFIC?
    clear_mfic_after_clear = uniform(
        [view["mfic"] for _, row in by_class.get(clear_class, [])
         for view in [step_view(row, "op1_settled")] if view is not None]
    )
    clear_mfic_after_restore = uniform(
        [view["mfic"] for _, row in by_class.get(clear_class, [])
         for view in [step_view(row, "op2_settled")] if view is not None]
    )
    clear_noop = any(
        row["observation_flags"] & LAYOUT["MSI_OBS_CLEAR_WAS_NOOP"]
        for _, row in by_class.get(clear_class, [])
    )
    if clear_noop:
        clear_verdict = "entry_ie_already_clear_no_transition_measured"
    elif None in (clear_mfic_after_clear, clear_mfic_after_restore):
        clear_verdict = None
    elif (clear_mfic_after_clear, clear_mfic_after_restore) == (0, 1):
        clear_verdict = "mtc0_status_ie_drives_mfic"
    elif clear_mfic_after_clear == clear_mfic_after_restore == 1:
        clear_verdict = "mfic_independent_of_mtc0_status_ie"
    else:
        clear_verdict = "mtc0_status_ie_and_mfic_relate_asymmetrically"

    # --- Q2c: with the latch suspended, does setting Status.IE by mtc0 raise
    # MFIC, and does clearing it again drop MFIC?
    four_op_slots = two_op_slots + ("op3_immediate", "op3_settled", "op4_immediate", "op4_settled")
    set_mfic_after_zero = uniform(
        [view["mfic"] for _, row in by_class.get(set_class, [])
         for view in [step_view(row, "op1_settled")] if view is not None]
    )
    set_status_after_zero = uniform(
        [view["status_ie"] for _, row in by_class.get(set_class, [])
         for view in [step_view(row, "op1_settled")] if view is not None]
    )
    set_mfic_after_set = uniform(
        [view["mfic"] for _, row in by_class.get(set_class, [])
         for view in [step_view(row, "op2_settled")] if view is not None]
    )
    set_status_after_set = uniform(
        [view["status_ie"] for _, row in by_class.get(set_class, [])
         for view in [step_view(row, "op2_settled")] if view is not None]
    )
    set_mfic_after_clear = uniform(
        [view["mfic"] for _, row in by_class.get(set_class, [])
         for view in [step_view(row, "op3_settled")] if view is not None]
    )
    set_mfic_after_restore = uniform(
        [view["mfic"] for _, row in by_class.get(set_class, [])
         for view in [step_view(row, "op4_settled")] if view is not None]
    )
    if None in (set_mfic_after_zero, set_status_after_zero, set_mfic_after_set,
                set_status_after_set, set_mfic_after_clear, set_mfic_after_restore):
        set_verdict = None
    elif (set_mfic_after_zero, set_mfic_after_set, set_mfic_after_clear,
          set_mfic_after_restore) == (0, 1, 0, 1) and set_status_after_set == 1:
        set_verdict = "mtc0_status_ie_drives_mfic_under_suspended_latch"
    elif (set_mfic_after_zero, set_mfic_after_set, set_mfic_after_clear) == (0, 0, 0):
        set_verdict = "mfic_stays_zero_despite_mtc0_status_ie_set"
    else:
        set_verdict = "mtc0_status_ie_and_mfic_relate_asymmetrically"

    verdicts = (mtic_verdict, clear_verdict, set_verdict)
    if None in verdicts:
        coupling = None
    elif verdicts == ("mtic_writes_status_ie", "mtc0_status_ie_drives_mfic",
                      "mtc0_status_ie_drives_mfic_under_suspended_latch"):
        coupling = "status_ie_is_the_interrupt_latch"
    elif (mtic_verdict == "mtic_leaves_status_ie_unchanged"
          and clear_verdict == "mfic_independent_of_mtc0_status_ie"
          and set_verdict == "mfic_stays_zero_despite_mtc0_status_ie_set"):
        coupling = "status_ie_and_interrupt_latch_are_independent"
    else:
        coupling = "partially_coupled_see_per_class_verdicts"

    # --- ordering and timing: does the first read after an operation depend
    # on whether it is Status or MFIC, and does the immediate read differ from
    # the settled one?
    order_sensitivity = []
    timing = []
    for op_class, entries in sorted(by_class.items()):
        slots = four_op_slots if op_class == set_class else two_op_slots
        for position in range(1, 5):
            immediate = f"op{position}_immediate"
            settled = f"op{position}_settled"
            if immediate not in slots:
                continue
            by_order = {}
            for index, row in entries:
                view = step_view(row, immediate)
                if view is None:
                    continue
                by_order.setdefault(row["sample_order"], []).append(
                    (view["status_ie"], view["mfic"])
                )
            first_reads = {}
            for order, values in by_order.items():
                status_values = {status for status, _ in values}
                mfic_values = {mfic for _, mfic in values}
                first_reads[BUILD.ORDER_NAMES[order]] = {
                    "status_ie": sorted(status_values),
                    "mfic": sorted(mfic_values),
                }
            order_sensitivity.append(
                {
                    "op_class": BUILD.OP_CLASS_NAMES[op_class],
                    "operation": f"op{position}",
                    "immediate_first_pair_by_order": first_reads,
                    "order_independent": len(
                        {json.dumps(value, sort_keys=True) for value in first_reads.values()}
                    ) <= 1,
                }
            )
            for index, row in entries:
                left = step_view(row, immediate)
                right = step_view(row, settled)
                if left is None or right is None:
                    continue
                timing.append(
                    {
                        "row_index": index,
                        "op_class": BUILD.OP_CLASS_NAMES[op_class],
                        "operation": f"op{position}",
                        "sample_order": BUILD.ORDER_NAMES[row["sample_order"]],
                        "immediate": {"status_ie": left["status_ie"], "mfic": left["mfic"]},
                        "settled": {"status_ie": right["status_ie"], "mfic": right["mfic"]},
                        "immediate_equals_settled": (
                            left["status_ie"] == right["status_ie"]
                            and left["mfic"] == right["mfic"]
                        ),
                        "intra_sample_drift": (
                            left["status_ie"] != left["status_second_read_ie"]
                            or left["mfic"] != left["mfic_second_read"]
                        ),
                    }
                )

    return {
        "coupling_model": coupling,
        "q2a_mtic_writes_status_ie": {
            "question": "Does mtic $zero clear CP0 Status bit 0, and does mtic restore set it?",
            "rows_valid": class_valid(mtic_class),
            "status_ie_at_entry": mtic_status_at_entry,
            "status_ie_after_mtic_zero_settled": mtic_status_after_zero,
            "status_ie_after_mtic_restore_settled": mtic_status_after_restore,
            "status_ie_vs_mfic_after_mtic_zero": coupled_verdict(pairs(mtic_class, "op1_settled")),
            "status_ie_vs_mfic_after_restore": coupled_verdict(pairs(mtic_class, "op2_settled")),
            "verdict": mtic_verdict,
            "rows": rows_view(mtic_class, two_op_slots),
        },
        "q2b_mtc0_clear_ie_visible_in_mfic": {
            "question": "With the latch untouched, does an mtc0 that clears Status bit 0 make MFIC read 0, and does writing the entry Status back make it read 1 again?",
            "rows_valid": class_valid(clear_class),
            "mfic_after_mtc0_clear_settled": clear_mfic_after_clear,
            "mfic_after_mtc0_restore_settled": clear_mfic_after_restore,
            "clear_was_noop": clear_noop,
            "verdict": clear_verdict,
            "rows": rows_view(clear_class, two_op_slots),
        },
        "q2c_mtc0_set_ie_under_suspended_latch": {
            "question": "With the latch suspended by mtic $zero, does an mtc0 that sets Status bit 0 make MFIC read 1, and does clearing it again make MFIC read 0?",
            "rows_valid": class_valid(set_class),
            "mfic_after_mtic_zero_settled": set_mfic_after_zero,
            "status_ie_after_mtic_zero_settled": set_status_after_zero,
            "mfic_after_mtc0_set_settled": set_mfic_after_set,
            "status_ie_after_mtc0_set_settled": set_status_after_set,
            "mfic_after_mtc0_clear_settled": set_mfic_after_clear,
            "mfic_after_mtic_restore_settled": set_mfic_after_restore,
            "verdict": set_verdict,
            "rows": rows_view(set_class, four_op_slots),
        },
        "ordering": {
            "question": "Does the first value read after an operation depend on whether Status or MFIC is read first?",
            "rows_valid": all(row_valid),
            "operations": order_sensitivity,
            "all_order_independent": all(entry["order_independent"] for entry in order_sensitivity),
        },
        "timing": {
            "question": "Does the read immediately after an operation equal the read settle_nops later?",
            "settle_nops": LAYOUT["MSI_SETTLE_NOPS"],
            "rows_valid": all(row_valid),
            "all_immediate_equal_settled": all(entry["immediate_equals_settled"] for entry in timing),
            "any_intra_sample_drift": any(entry["intra_sample_drift"] for entry in timing),
            "operations": timing,
        },
        "entry_state": {
            "question": "What did CP0 Status, Cause and Config and the interrupt latch read at row entry?",
            "rows": [
                {
                    "row_index": index,
                    "entry_latch": row["entry_latch"],
                    "entry_status": hx(row["entry_status"]),
                    "entry_cause": hx(row["entry_cause"]),
                    "entry_config": hx(row["entry_config"]),
                }
                for index, row in enumerate(rows)
            ],
        },
    }


def check_repetitions(rows):
    """The answer-bearing observations must agree across repetitions."""
    disagreements = []
    for kind in range(ROW_KIND_COUNT):
        members = [row for row in rows if row["row_kind"] == kind]
        if len(members) < 2:
            disagreements.append(f"kind{kind}.missing_repetition")
            continue
        first = members[0]
        for other in members[1:]:
            if ie(first["entry_status"]) != ie(other["entry_status"]):
                disagreements.append(f"kind{kind}.entry_status_ie")
            if first["entry_latch"] != other["entry_latch"]:
                disagreements.append(f"kind{kind}.entry_latch")
            for slot in SLOT_NAMES:
                if slot_taken(first, slot) != slot_taken(other, slot):
                    disagreements.append(f"kind{kind}.slot_{slot}_taken")
                    continue
                if not slot_taken(first, slot):
                    continue
                left = sample_of(first, slot)
                right = sample_of(other, slot)
                if ie(left["status_a"]) != ie(right["status_a"]):
                    disagreements.append(f"kind{kind}.{slot}.status_a_ie")
                if ie(left["status_b"]) != ie(right["status_b"]):
                    disagreements.append(f"kind{kind}.{slot}.status_b_ie")
                if left["mfic_a"] != right["mfic_a"]:
                    disagreements.append(f"kind{kind}.{slot}.mfic_a")
                if left["mfic_b"] != right["mfic_b"]:
                    disagreements.append(f"kind{kind}.{slot}.mfic_b")
    return sorted(set(disagreements))


def parse_record(data, manifest=None):
    if len(data) != RECORD_SIZE:
        raise NormalizeError(
            f"raw size mismatch: expected {RECORD_SIZE}, got {len(data)}"
        )

    magic = data[LAYOUT["MSI_REC_MAGIC"]:LAYOUT["MSI_REC_MAGIC"] + LAYOUT["MSI_REC_MAGIC_BYTES"]]
    if magic != BUILD.RECORD_MAGIC:
        raise NormalizeError(f"record magic mismatch: {magic!r}")
    if u32(data, LAYOUT["MSI_REC_RECORD_SIZE"]) != RECORD_SIZE:
        raise NormalizeError("embedded record size mismatch")
    if u32(data, LAYOUT["MSI_REC_END_MAGIC"]) != BUILD.END_MAGIC:
        raise NormalizeError("record end magic mismatch")
    if u32(data, LAYOUT["MSI_REC_SCHEMA_VERSION"]) != BUILD.SCHEMA_VERSION:
        raise NormalizeError("record schema version mismatch")
    if u32(data, LAYOUT["MSI_REC_PAYLOAD_VERSION"]) != BUILD.PAYLOAD_VERSION_NUMBER:
        raise NormalizeError("record payload version mismatch")
    reserved = struct.unpack_from(
        f"<{LAYOUT['MSI_REC_RESERVED_WORDS']}I", data, LAYOUT["MSI_REC_RESERVED"]
    )
    if any(reserved):
        raise NormalizeError("reserved record fields are nonzero")
    stored_checksum = u32(data, CHECKSUM_OFFSET)
    if checksum(data) != stored_checksum:
        raise NormalizeError("structural checksum mismatch")

    source_sha = ascii_digest(
        data[LAYOUT["MSI_REC_SOURCE_BUNDLE_SHA256"]:
             LAYOUT["MSI_REC_SOURCE_BUNDLE_SHA256"] + 64],
        "source bundle digest",
    )
    sequence_sha = ascii_digest(
        data[LAYOUT["MSI_REC_SEQUENCE_WORDS_SHA256"]:
             LAYOUT["MSI_REC_SEQUENCE_WORDS_SHA256"] + 64],
        "sequence words digest",
    )
    profile_sha = ascii_digest(
        data[LAYOUT["MSI_REC_TRACE_PROFILE_SHA256"]:
             LAYOUT["MSI_REC_TRACE_PROFILE_SHA256"] + 64],
        "trace profile digest",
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
            "settle_nops": LAYOUT["MSI_SETTLE_NOPS"],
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
    if scalars["repeat_count"] != REPEAT_COUNT:
        anomalies.append("record.repeat_count_mismatch")
    if scalars["completed_rows"] != ROW_COUNT:
        anomalies.append("record.completed_rows_less_than_row_count")
    if scalars["fatal_stage"] != 0:
        anomalies.append("record.fatal_stage_nonzero")
    if scalars["restore_failed"] != 0:
        anomalies.append("record.restore_failed")
    if scalars["host_io_skipped"] != 0:
        anomalies.append("record.host_io_skipped")
    if scalars["unload_permitted"] != 1:
        anomalies.append("record.unload_not_permitted")
    if scalars["expected_entry_latch"] != LAYOUT["MSI_EXPECTED_ENTRY_LATCH"]:
        anomalies.append("record.expected_entry_latch_mismatch")
    if scalars["settle_nops"] != LAYOUT["MSI_SETTLE_NOPS"]:
        anomalies.append("record.settle_nops_mismatch")
    if scalars["module_uid"] < 0:
        anomalies.append("record.module_uid_invalid")
    if scalars["output_open_attempted"] != 1 or scalars["output_open_result"] < 0:
        anomalies.append("record.output_open_not_successful")
    if not (0x80000000 <= scalars["leaf_start"] < scalars["leaf_end"] < 0xA0000000):
        anomalies.append("record.leaf_range_not_kernel")

    raw_rows = []
    normalized_rows = []
    row_valid = []
    hypothesis_totals = {
        key: True for key in list(HYPOTHESIS_ANOMALIES) + list(REPORTED_ONLY_HYPOTHESES)
    }
    for index in range(ROW_COUNT):
        row = parse_row(data, index)
        normalized_row, row_anomalies, hypotheses = evaluate_row(row, index)
        raw_rows.append(row)
        normalized_rows.append(normalized_row)
        gating = {
            key: value
            for key, value in hypotheses.items()
            if key not in REPORTED_ONLY_HYPOTHESES
        }
        row_valid.append(all(gating.values()) and not row_anomalies)
        anomalies.extend(row_anomalies)
        for key, passed in hypotheses.items():
            hypothesis_totals[key] = hypothesis_totals[key] and passed

    disagreements = check_repetitions(raw_rows)
    hypothesis_totals["h7_repetitions_agree"] = not disagreements
    if disagreements:
        anomalies.append("record.repetitions_disagree")

    findings = derive_findings(raw_rows, row_valid)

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
        "schema": "psprecomp.mtic-status-ie-probe.normalized.v1",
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
            name: (value if name in PLAIN_RECORD_FIELDS else hx(value))
            for name, value in scalars.items()
        },
        "rows": normalized_rows,
        "hypotheses": hypothesis_totals,
        "hypothesis_gates_the_claim": {
            key: key not in REPORTED_ONLY_HYPOTHESES for key in hypothesis_totals
        },
        "repetition_disagreements": disagreements,
        "anomalies": anomalies,
        "findings": findings,
        "classification": CLASSIFICATION if qualified else None,
        "classification_claimed": qualified,
        "hardware_status": "raw record decoded; the classification states only that "
                           "the observation is valid, never what the CPU does. The "
                           "coupling_model finding is the answer, and it is reported "
                           "whether or not the classification is claimed; read its "
                           "rows_valid flags before treating it as evidence.",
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
        print(f"MTIC/Status.IE normalization failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
