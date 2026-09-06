#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib
import struct

import generate_build_id as BUILD

MAGIC = b"PSPACHE1"
END_MAGIC = 0x31484341
CONTROL = struct.Struct("<IIIIIII")
HEADER = struct.Struct("<8sII64s64s64si" + "I" * 13)
ICACHE_TRIAL = struct.Struct("<IIIIIIIIIII" + "I" * 7)
DCACHE_TRIAL = struct.Struct("<IIIIIIIII" + "I" * 7)
DCACHE_WAY_TRIAL = struct.Struct("<" + "I" * 38 + "I" * 7)
HIT_TRIAL = struct.Struct("<IIIIIIIII" + "I" * 7)
CACHE18_LINE_TRIAL = struct.Struct("<" + "I" * 183)
TAIL = struct.Struct("<II")
PAIR_REFILLS = (0, 1, 3)
TRIPLE_REFILLS = (0, 1, 2, 3)
EXPECTED_ICACHE_TRIALS = len(BUILD.SPAN_BYTES) * len(BUILD.ICACHE_OFFSETS) * 2
EXPECTED_DCACHE_TRIALS = len(BUILD.SPAN_BYTES) * len(BUILD.DATA_OFFSETS) * 2
EXPECTED_DCACHE_WAY_TRIALS = (
    len(BUILD.SPAN_BYTES) * len(BUILD.DATA_OFFSETS) * 2 * len(PAIR_REFILLS) * 2 +
    len(BUILD.SPAN_BYTES) * len(BUILD.DATA_OFFSETS) * 2 * len(TRIPLE_REFILLS)
)
EXPECTED_HIT_TRIALS = len(BUILD.HIT_SELECTORS) * len(BUILD.DATA_OFFSETS) * 2
CACHE18_STATES = (0, 1, 2)
CACHE18_OBSERVATION_MODES = (0, 1)
CACHE18_OPERAND_ALIASES = (0, 1)
EXPECTED_CACHE18_LINE_TRIALS = (len(CACHE18_STATES) *
                                len(CACHE18_OBSERVATION_MODES) *
                                len(CACHE18_OPERAND_ALIASES) *
                                len(BUILD.DATA_OFFSETS) * 2)
EXPECTED_SIZE = (HEADER.size + EXPECTED_ICACHE_TRIALS * ICACHE_TRIAL.size +
                 EXPECTED_DCACHE_TRIALS * DCACHE_TRIAL.size +
                 EXPECTED_DCACHE_WAY_TRIALS * DCACHE_WAY_TRIAL.size +
                 EXPECTED_HIT_TRIALS * HIT_TRIAL.size +
                 EXPECTED_CACHE18_LINE_TRIALS * CACHE18_LINE_TRIAL.size +
                 TAIL.size)


def ascii_digest(raw, label):
    try:
        value = raw.decode("ascii")
    except UnicodeDecodeError as exc:
        raise ValueError(f"{label} is not ASCII") from exc
    if len(value) != 64 or any(c not in "0123456789abcdef" for c in value):
        raise ValueError(f"{label} is not lowercase SHA-256")
    return value


def hex32(value):
    return f"0x{value & 0xffffffff:08X}"


def make_icache_value(base, span_index, offset_index, repeat):
    return base | (span_index << 12) | (offset_index << 4) | repeat


def make_data_value(base, major_index, offset_index, repeat):
    return base | (major_index << 12) | (offset_index << 4) | repeat


def control_dict(values):
    keys = (
        "entry_interrupt", "disabled_interrupt", "restored_interrupt",
        "taglo_before", "taghi_before", "reserved", "span")
    return {key: hex32(value) for key, value in zip(keys, values)}


def check_control(values, expected_span, anomalies, label):
    entry, disabled, restored, _, _, reserved, span = values
    if restored != entry:
        anomalies.append(f"{label}: interrupt latch restore mismatch")
    if expected_span is not None and span != expected_span:
        anomalies.append(f"{label}: control span mismatch")
    if expected_span is None and span != 0:
        anomalies.append(f"{label}: hit control span is nonzero")
    if disabled != 0:
        anomalies.append(f"{label}: interrupt disable observation is nonzero")
    if reserved != 0:
        anomalies.append(f"{label}: reserved control field is nonzero")


def validate_alias_pair(cached, uncached, label):
    if cached & 0xE0000000 != 0x80000000:
        raise ValueError(f"{label}: cached alias is not KSEG0")
    if uncached & 0xE0000000 != 0xA0000000:
        raise ValueError(f"{label}: uncached alias is not KSEG1")
    if (cached & 0x1FFFFFFF) != (uncached & 0x1FFFFFFF):
        raise ValueError(f"{label}: alias physical bits mismatch")


def way_target_name(refill_target):
    return {0: "A", 1: "B", 2: "C", 3: "X"}.get(refill_target, f"unknown-{refill_target}")


def cache18_state_name(state):
    return {0: "clean", 1: "dirty", 2: "cold"}.get(state, f"unknown-{state}")


def cache18_observation_mode_name(mode):
    return {0: "direct-read", 1: "refill-probe"}.get(mode, f"unknown-{mode}")


def cache18_operand_alias_name(alias):
    return {0: "cached-k0", 1: "uncached-k1"}.get(alias, f"unknown-{alias}")


def hex_words(values):
    return [hex32(value) for value in values]


def normalize(raw_path, manifest_path):
    data = raw_path.read_bytes()
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    for key, expected in {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
    }.items():
        if manifest.get(key) != expected:
            raise ValueError(f"manifest {key} mismatch")
    if len(data) != EXPECTED_SIZE:
        raise ValueError(f"record size mismatch: {len(data)} != {EXPECTED_SIZE}")
    fields = HEADER.unpack_from(data, 0)
    magic, schema, payload = fields[:3]
    if (magic, schema, payload) != (MAGIC, 1, int(BUILD.PAYLOAD_VERSION)):
        raise ValueError("record identity mismatch")
    source = ascii_digest(fields[3], "source hash")
    sequence = ascii_digest(fields[4], "sequence hash")
    profile = ascii_digest(fields[5], "profile hash")
    if (source != manifest["source_bundle_sha256"] or
            sequence != manifest["sequence_words_sha256"] or
            profile != manifest["trace_profile_sha256"]):
        raise ValueError("embedded identity differs from manifest")
    module_uid = fields[6]
    (span_count, offset_count, repeat_count, hit_selector_count,
     cache18_state_count, cache18_observation_mode_count,
     cache18_operand_alias_count) = fields[7:14]
    completed_i, completed_d, completed_way, completed_hit, completed_cache18, fatal_stage = fields[14:20]
    if (span_count != len(BUILD.SPAN_BYTES) or
            offset_count != len(BUILD.DATA_OFFSETS) or
            repeat_count != 2 or
            hit_selector_count != len(BUILD.HIT_SELECTORS) or
            cache18_state_count != len(CACHE18_STATES) or
            cache18_observation_mode_count != len(CACHE18_OBSERVATION_MODES) or
            cache18_operand_alias_count != len(CACHE18_OPERAND_ALIASES)):
        raise ValueError("record dimensions mismatch")
    if (completed_i, completed_d, completed_way, completed_hit, completed_cache18, fatal_stage) != (
            EXPECTED_ICACHE_TRIALS, EXPECTED_DCACHE_TRIALS,
            EXPECTED_DCACHE_WAY_TRIALS, EXPECTED_HIT_TRIALS,
            EXPECTED_CACHE18_LINE_TRIALS, 0):
        raise ValueError("capture completion gate failed")

    anomalies = []
    offset = HEADER.size
    icache = []
    icache_ordinals = set()
    for span_index, span in enumerate(BUILD.SPAN_BYTES):
        for offset_index, byte_offset in enumerate(BUILD.ICACHE_OFFSETS):
            for repeat in range(2):
                values = ICACHE_TRIAL.unpack_from(data, offset)
                offset += ICACHE_TRIAL.size
                trial_offset, trial_span, trial_repeat, ordinal = values[:4]
                initial, modified_before, pre_cache, after = values[4:8]
                expected_initial, expected_modified, call_address = values[8:11]
                control = values[11:]
                label = f"icache span={span:#x} offset={byte_offset:#x} repeat={repeat}"
                if (trial_offset, trial_span, trial_repeat) != (byte_offset, span, repeat):
                    raise ValueError(f"{label}: coordinate mismatch")
                if ordinal in icache_ordinals or ordinal >= EXPECTED_ICACHE_TRIALS:
                    raise ValueError("icache execution ordinals are not a permutation")
                icache_ordinals.add(ordinal)
                if expected_initial != make_icache_value(0x11000000, span_index, offset_index, repeat):
                    raise ValueError(f"{label}: expected initial seed mismatch")
                if expected_modified != make_icache_value(0x22000000, span_index, offset_index, repeat):
                    raise ValueError(f"{label}: expected modified seed mismatch")
                if modified_before != expected_modified:
                    raise ValueError(f"{label}: modified-before-call value mismatch")
                if initial != expected_initial:
                    anomalies.append(f"{label}: initial firmware-cache baseline did not return expected value")
                stale_precondition = pre_cache == expected_initial
                if not stale_precondition:
                    anomalies.append(f"{label}: pre-cache call did not observe stale initial code")
                check_control(control, span, anomalies, label)
                icache.append({
                    "span": f"0x{span:04X}",
                    "offset": f"0x{byte_offset:04X}",
                    "repeat_index": repeat,
                    "execution_ordinal": ordinal,
                    "call_address": hex32(call_address),
                    "initial_return": hex32(initial),
                    "pre_cache_return": hex32(pre_cache),
                    "after_return": hex32(after),
                    "expected_initial_return": hex32(expected_initial),
                    "expected_modified_return": hex32(expected_modified),
                    "stale_precondition": stale_precondition,
                    "cache_effect_candidate": stale_precondition and after == expected_modified,
                    "control": control_dict(control),
                })
    if len(icache_ordinals) != EXPECTED_ICACHE_TRIALS:
        raise ValueError("icache ordinals are incomplete")

    dcache = []
    dcache_ordinals = set()
    for span_index, span in enumerate(BUILD.SPAN_BYTES):
        for offset_index, byte_offset in enumerate(BUILD.DATA_OFFSETS):
            for repeat in range(2):
                values = DCACHE_TRIAL.unpack_from(data, offset)
                offset += DCACHE_TRIAL.size
                trial_offset, trial_span, trial_repeat, ordinal = values[:4]
                backing_seed, written = values[4:6]
                uncached_before, uncached_after, cached_after = values[6:9]
                control = values[9:]
                label = f"dcache span={span:#x} offset={byte_offset:#x} repeat={repeat}"
                if (trial_offset, trial_span, trial_repeat) != (byte_offset, span, repeat):
                    raise ValueError(f"{label}: coordinate mismatch")
                if ordinal in dcache_ordinals or ordinal >= EXPECTED_DCACHE_TRIALS:
                    raise ValueError("dcache execution ordinals are not a permutation")
                dcache_ordinals.add(ordinal)
                if backing_seed != make_data_value(0x33000000, span_index, offset_index, repeat):
                    raise ValueError(f"{label}: backing seed mismatch")
                if written != make_data_value(0x44000000, span_index, offset_index, repeat):
                    raise ValueError(f"{label}: written seed mismatch")
                check_control(control, span, anomalies, label)
                dcache.append({
                    "span": f"0x{span:04X}",
                    "offset": f"0x{byte_offset:04X}",
                    "repeat_index": repeat,
                    "execution_ordinal": ordinal,
                    "backing_seed": hex32(backing_seed),
                    "written_value": hex32(written),
                    "uncached_before": hex32(uncached_before),
                    "uncached_after": hex32(uncached_after),
                    "cached_after": hex32(cached_after),
                    "control": control_dict(control),
                })
    if len(dcache_ordinals) != EXPECTED_DCACHE_TRIALS:
        raise ValueError("dcache ordinals are incomplete")

    dcache_way = []
    dcache_way_ordinals = set()
    way_offset = offset
    expected_rows = []
    for repeat in range(2):
        phase = (repeat + 1) % len(BUILD.DATA_OFFSETS)
        for span_index, span in enumerate(BUILD.SPAN_BYTES):
            for order in range(len(BUILD.DATA_OFFSETS)):
                offset_index = phase + order
                if offset_index >= len(BUILD.DATA_OFFSETS):
                    offset_index -= len(BUILD.DATA_OFFSETS)
                byte_offset = BUILD.DATA_OFFSETS[offset_index]
                for operation_count in (1, 2):
                    for refill_target in PAIR_REFILLS:
                        expected_rows.append((2, span_index, span, offset_index,
                                              byte_offset, operation_count,
                                              refill_target, repeat))
    for span_index, span in enumerate(BUILD.SPAN_BYTES):
        for offset_index, byte_offset in enumerate(BUILD.DATA_OFFSETS):
            for operation_count in (1, 2):
                for refill_target in TRIPLE_REFILLS:
                    expected_rows.append((3, span_index, span, offset_index,
                                          byte_offset, operation_count,
                                          refill_target, 0))
    if len(expected_rows) != EXPECTED_DCACHE_WAY_TRIALS:
        raise ValueError("dcache-way expectation construction mismatch")

    for expected_ordinal, expected in enumerate(expected_rows):
        values = DCACHE_WAY_TRIAL.unpack_from(data, offset)
        offset += DCACHE_WAY_TRIAL.size
        (family, span_index, span, offset_index, byte_offset,
         operation_count, refill_target, repeat) = expected
        label = (f"dcache-way family={family} span={span:#x} "
                 f"offset={byte_offset:#x} ops={operation_count} "
                 f"refill={way_target_name(refill_target)} repeat={repeat}")
        head = values[:38]
        control = values[38:]
        (trial_family, trial_offset, trial_span, trial_ops, trial_refill,
         trial_repeat, ordinal) = head[:7]
        if (trial_family, trial_offset, trial_span, trial_ops, trial_refill,
                trial_repeat) != (family, byte_offset, span, operation_count,
                                  refill_target, repeat):
            raise ValueError(f"{label}: coordinate mismatch")
        if ordinal != expected_ordinal or ordinal in dcache_way_ordinals:
            raise ValueError("dcache-way execution ordinals are not an ordered permutation")
        dcache_way_ordinals.add(ordinal)
        (a_cached, b_cached, c_cached, x_cached,
         a_uncached, b_uncached, c_uncached, x_uncached,
         index_address) = head[7:16]
        validate_alias_pair(a_cached, a_uncached, f"{label} A")
        validate_alias_pair(b_cached, b_uncached, f"{label} B")
        validate_alias_pair(c_cached, c_uncached, f"{label} C")
        validate_alias_pair(x_cached, x_uncached, f"{label} X")
        if index_address != a_cached:
            raise ValueError(f"{label}: index address is not A cached address")
        if (a_cached & 0x3F) != (b_cached & 0x3F) or (a_cached & 0x3F) != (c_cached & 0x3F):
            raise ValueError(f"{label}: candidate low line bits differ")
        if (a_cached & 0x1FFFFFFF) + span != (b_cached & 0x1FFFFFFF):
            raise ValueError(f"{label}: B candidate stride mismatch")
        if (b_cached & 0x1FFFFFFF) + span != (c_cached & 0x1FFFFFFF):
            raise ValueError(f"{label}: C candidate stride mismatch")
        if (a_cached & 0x1FFFFFFF) + 64 != (x_cached & 0x1FFFFFFF):
            raise ValueError(f"{label}: X off-index control stride mismatch")
        seed_a, seed_b, seed_c, seed_x = head[16:20]
        dirty_a, dirty_b, dirty_c, dirty_x = head[20:24]
        before_a, before_b, before_c, before_x = head[24:28]
        after_first_a, after_first_b, after_first_c, after_first_x = head[28:32]
        after_second_a, after_second_b, after_second_c, after_second_x = head[32:36]
        refill_value, selected_cached_refill = head[36:38]
        if seed_a != make_data_value(0x70000000, span_index, offset_index, repeat):
            raise ValueError(f"{label}: A seed mismatch")
        if seed_b != make_data_value(0x71000000, span_index, offset_index, repeat):
            raise ValueError(f"{label}: B seed mismatch")
        if seed_c != make_data_value(0x72000000, span_index, offset_index, repeat):
            raise ValueError(f"{label}: C seed mismatch")
        if seed_x != make_data_value(0x73000000, span_index, offset_index, repeat):
            raise ValueError(f"{label}: X seed mismatch")
        if dirty_a != make_data_value(0x80000000, operation_count, offset_index, repeat):
            raise ValueError(f"{label}: A dirty mismatch")
        if dirty_b != make_data_value(0x81000000, operation_count, offset_index, repeat):
            raise ValueError(f"{label}: B dirty mismatch")
        if dirty_c != make_data_value(0x82000000, operation_count, offset_index, repeat):
            raise ValueError(f"{label}: C dirty mismatch")
        if dirty_x != make_data_value(0x83000000, operation_count, offset_index, repeat):
            raise ValueError(f"{label}: X dirty mismatch")
        if refill_value != make_data_value(0x84000000, refill_target, offset_index, repeat):
            raise ValueError(f"{label}: refill seed mismatch")
        check_control(control, None, anomalies, label)
        paired_stale = before_a == seed_a and before_b == seed_b and before_x == seed_x
        triple_stale = paired_stale and before_c == seed_c
        if family == 2 and not paired_stale:
            anomalies.append(f"{label}: paired dirty-line stale precondition failed")
        if family == 3 and not triple_stale:
            anomalies.append(f"{label}: triple dirty-line stale precondition failed")
        selected_dirty = {
            0: dirty_a, 1: dirty_b, 2: dirty_c, 3: dirty_x,
        }[refill_target]
        selected_seed = {
            0: seed_a, 1: seed_b, 2: seed_c, 3: seed_x,
        }[refill_target]
        off_index_unchanged = after_first_x == seed_x and (operation_count == 1 or after_second_x == seed_x)
        dcache_way.append({
            "family": family,
            "span": f"0x{span:04X}",
            "offset": f"0x{byte_offset:04X}",
            "operation_count": operation_count,
            "refill_target": way_target_name(refill_target),
            "repeat_index": repeat,
            "execution_ordinal": ordinal,
            "candidate_addresses": {
                "A_cached": hex32(a_cached), "B_cached": hex32(b_cached),
                "C_cached": hex32(c_cached), "X_cached": hex32(x_cached),
                "A_uncached": hex32(a_uncached), "B_uncached": hex32(b_uncached),
                "C_uncached": hex32(c_uncached), "X_uncached": hex32(x_uncached),
                "index_address": hex32(index_address),
            },
            "seeds": {"A": hex32(seed_a), "B": hex32(seed_b),
                      "C": hex32(seed_c), "X": hex32(seed_x)},
            "dirty_values": {"A": hex32(dirty_a), "B": hex32(dirty_b),
                             "C": hex32(dirty_c), "X": hex32(dirty_x)},
            "before_uncached": {"A": hex32(before_a), "B": hex32(before_b),
                                "C": hex32(before_c), "X": hex32(before_x)},
            "after_first_uncached": {"A": hex32(after_first_a), "B": hex32(after_first_b),
                                      "C": hex32(after_first_c), "X": hex32(after_first_x)},
            "after_second_uncached": {"A": hex32(after_second_a), "B": hex32(after_second_b),
                                       "C": hex32(after_second_c), "X": hex32(after_second_x)},
            "refill_value": hex32(refill_value),
            "selected_cached_refill": hex32(selected_cached_refill),
            "paired_dirty_stale_precondition": paired_stale,
            "triple_dirty_stale_precondition": triple_stale if family == 3 else None,
            "off_index_control_unchanged_after_cache": off_index_unchanged,
            "selected_refill_observed_original_backing": selected_cached_refill == selected_seed,
            "selected_refill_observed_new_backing": selected_cached_refill == refill_value,
            "selected_refill_observed_dirty": selected_cached_refill == selected_dirty,
            "control": control_dict(control),
        })
    if len(dcache_way_ordinals) != EXPECTED_DCACHE_WAY_TRIALS:
        raise ValueError("dcache-way ordinals are incomplete")

    hit = []
    hit_ordinals = set()
    for selector_index, selector in enumerate(BUILD.HIT_SELECTORS):
        for offset_index, byte_offset in enumerate(BUILD.DATA_OFFSETS):
            for repeat in range(2):
                values = HIT_TRIAL.unpack_from(data, offset)
                offset += HIT_TRIAL.size
                trial_selector, trial_offset, trial_repeat, ordinal = values[:4]
                backing_seed, written = values[4:6]
                uncached_before, uncached_after, cached_after = values[6:9]
                control = values[9:]
                label = f"hit selector={selector:#x} offset={byte_offset:#x} repeat={repeat}"
                if (trial_selector, trial_offset, trial_repeat) != (selector, byte_offset, repeat):
                    raise ValueError(f"{label}: coordinate mismatch")
                if ordinal in hit_ordinals or ordinal >= EXPECTED_HIT_TRIALS:
                    raise ValueError("hit execution ordinals are not a permutation")
                hit_ordinals.add(ordinal)
                if backing_seed != make_data_value(0x55000000, selector_index, offset_index, repeat):
                    raise ValueError(f"{label}: backing seed mismatch")
                if written != make_data_value(0x66000000, selector_index, offset_index, repeat):
                    raise ValueError(f"{label}: written seed mismatch")
                check_control(control, None, anomalies, label)
                hit.append({
                    "selector": f"0x{selector:02X}",
                    "offset": f"0x{byte_offset:04X}",
                    "repeat_index": repeat,
                    "execution_ordinal": ordinal,
                    "backing_seed": hex32(backing_seed),
                    "written_value": hex32(written),
                    "uncached_before": hex32(uncached_before),
                    "uncached_after": hex32(uncached_after),
                    "cached_after": hex32(cached_after),
                    "control": control_dict(control),
                })
    if len(hit_ordinals) != EXPECTED_HIT_TRIALS:
        raise ValueError("hit ordinals are incomplete")

    cache18 = []
    cache18_ordinals = set()
    for repeat in range(2):
        for offset_index, byte_offset in enumerate(BUILD.DATA_OFFSETS):
            for operand_alias in CACHE18_OPERAND_ALIASES:
                for state in CACHE18_STATES:
                    for observation_mode in CACHE18_OBSERVATION_MODES:
                        values = CACHE18_LINE_TRIAL.unpack_from(data, offset)
                        offset += CACHE18_LINE_TRIAL.size
                        (trial_state, trial_observation_mode, trial_offset,
                         trial_repeat, ordinal, line_cached, line_uncached,
                         previous_cached, previous_uncached, next_cached,
                         next_uncached, cache_operand_base) = values[:12]
                        seed_line = values[12:28]
                        dirty_line = values[28:44]
                        warm_line = values[44:60]
                        before_uncached_line = values[60:76]
                        after_uncached_line = values[76:92]
                        cached_after_cache_line = values[92:108]
                        refill_line = values[108:124]
                        cached_after_refill_line = values[124:140]
                        (seed_previous, seed_next, dirty_previous, dirty_next,
                         warm_previous, warm_next, before_previous, before_next,
                         after_previous, after_next, cached_after_cache_previous,
                         cached_after_cache_next, refill_previous, refill_next,
                         cached_after_refill_previous,
                         cached_after_refill_next) = values[140:156]
                        control = values[156:163]
                        sdk_cleanup_uncached_line = values[163:179]
                        sdk_cleanup_previous, sdk_cleanup_next = values[179:181]
                        cache_effective_address, trial_operand_alias = values[181:183]
                        label = (f"cache18 alias={cache18_operand_alias_name(operand_alias)} "
                                 f"state={cache18_state_name(state)} "
                                 f"mode={cache18_observation_mode_name(observation_mode)} "
                                 f"offset={byte_offset:#x} repeat={repeat}")
                        if (trial_state, trial_observation_mode, trial_offset,
                                trial_repeat, trial_operand_alias) != (
                                    state, observation_mode, byte_offset,
                                    repeat, operand_alias):
                            raise ValueError(f"{label}: coordinate mismatch")
                        if ordinal in cache18_ordinals or ordinal >= EXPECTED_CACHE18_LINE_TRIALS:
                            raise ValueError("cache18 execution ordinals are not a permutation")
                        cache18_ordinals.add(ordinal)
                        validate_alias_pair(line_cached, line_uncached, f"{label} line")
                        validate_alias_pair(previous_cached, previous_uncached, f"{label} previous")
                        validate_alias_pair(next_cached, next_uncached, f"{label} next")
                        if (line_cached & 0x3F) != 0:
                            raise ValueError(f"{label}: line address is not 64-byte aligned")
                        if (previous_cached & 0x1FFFFFFF) != (line_cached & 0x1FFFFFFF) - 4:
                            raise ValueError(f"{label}: previous-line address mismatch")
                        if (next_cached & 0x1FFFFFFF) != (line_cached & 0x1FFFFFFF) + 64:
                            raise ValueError(f"{label}: next-line address mismatch")
                        expected_base = line_uncached if operand_alias == 1 else line_cached
                        if cache_operand_base != expected_base:
                            raise ValueError(f"{label}: CACHE operand base mismatch")
                        if cache_effective_address != ((cache_operand_base + 63) & 0xFFFFFFFF):
                            raise ValueError(f"{label}: CACHE effective address mismatch")
                        if (cache_effective_address & 0x1FFFFFFF) != ((line_cached + 63) & 0x1FFFFFFF):
                            raise ValueError(f"{label}: CACHE effective physical address mismatch")

                        expected_seed_line = tuple(make_data_value(
                            0x90000000 | (word_index << 16), state,
                            offset_index, repeat) for word_index in range(16))
                        expected_dirty_line = tuple(make_data_value(
                            0xA0000000 | (word_index << 16), state,
                            offset_index, repeat) for word_index in range(16))
                        expected_refill_line = tuple(make_data_value(
                            0xB0000000 | (word_index << 16), state,
                            offset_index, repeat) for word_index in range(16))
                        if seed_line != expected_seed_line:
                            raise ValueError(f"{label}: line seed mismatch")
                        if dirty_line != expected_dirty_line:
                            raise ValueError(f"{label}: line dirty mismatch")
                        if refill_line != expected_refill_line:
                            raise ValueError(f"{label}: line refill mismatch")
                        expected_seed_previous = make_data_value(0xC0000000, state, offset_index, repeat)
                        expected_seed_next = make_data_value(0xC1000000, state, offset_index, repeat)
                        expected_dirty_previous = make_data_value(0xD0000000, state, offset_index, repeat)
                        expected_dirty_next = make_data_value(0xD1000000, state, offset_index, repeat)
                        expected_refill_previous = make_data_value(0xE0000000, state, offset_index, repeat)
                        expected_refill_next = make_data_value(0xE1000000, state, offset_index, repeat)
                        if (seed_previous, seed_next) != (expected_seed_previous, expected_seed_next):
                            raise ValueError(f"{label}: sentinel seed mismatch")
                        if (dirty_previous, dirty_next) != (expected_dirty_previous, expected_dirty_next):
                            raise ValueError(f"{label}: sentinel dirty mismatch")
                        if (refill_previous, refill_next) != (expected_refill_previous, expected_refill_next):
                            raise ValueError(f"{label}: sentinel refill mismatch")
                        check_control(control, None, anomalies, label)
                        clean_warm = (warm_line == seed_line and
                                      warm_previous == seed_previous and
                                      warm_next == seed_next)
                        dirty_stale = (before_uncached_line == seed_line and
                                       before_previous == seed_previous and
                                       before_next == seed_next)
                        if state == 0 and not clean_warm:
                            anomalies.append(f"{label}: clean resident warm precondition failed")
                        if state == 1 and not dirty_stale:
                            anomalies.append(f"{label}: dirty-line stale precondition failed")
                        if observation_mode == 0:
                            cached_observation = cached_after_cache_line
                            cached_previous = cached_after_cache_previous
                            cached_next = cached_after_cache_next
                        else:
                            cached_observation = cached_after_refill_line
                            cached_previous = cached_after_refill_previous
                            cached_next = cached_after_refill_next
                        cache18.append({
                            "operand_alias": cache18_operand_alias_name(operand_alias),
                            "state": cache18_state_name(state),
                            "observation_mode": cache18_observation_mode_name(observation_mode),
                            "offset": f"0x{byte_offset:04X}",
                            "repeat_index": repeat,
                            "execution_ordinal": ordinal,
                            "addresses": {
                                "line_cached": hex32(line_cached),
                                "line_uncached": hex32(line_uncached),
                                "previous_cached": hex32(previous_cached),
                                "previous_uncached": hex32(previous_uncached),
                                "next_cached": hex32(next_cached),
                                "next_uncached": hex32(next_uncached),
                                "cache_operand_base": hex32(cache_operand_base),
                                "cache_encoded_immediate": 63,
                                "cache_effective_address": hex32(cache_effective_address),
                            },
                            "seed_line": hex_words(seed_line),
                            "dirty_line": hex_words(dirty_line),
                            "warm_line": hex_words(warm_line),
                            "before_uncached_line": hex_words(before_uncached_line),
                            "after_uncached_line": hex_words(after_uncached_line),
                            "cached_after_cache_line": hex_words(cached_after_cache_line),
                            "refill_line": hex_words(refill_line),
                            "cached_after_refill_line": hex_words(cached_after_refill_line),
                            "sdk_cleanup_uncached_line": hex_words(sdk_cleanup_uncached_line),
                            "sentinels": {
                                "seed_previous": hex32(seed_previous),
                                "seed_next": hex32(seed_next),
                                "dirty_previous": hex32(dirty_previous),
                                "dirty_next": hex32(dirty_next),
                                "warm_previous": hex32(warm_previous),
                                "warm_next": hex32(warm_next),
                                "before_previous": hex32(before_previous),
                                "before_next": hex32(before_next),
                                "after_previous": hex32(after_previous),
                                "after_next": hex32(after_next),
                                "cached_after_cache_previous": hex32(cached_after_cache_previous),
                                "cached_after_cache_next": hex32(cached_after_cache_next),
                                "refill_previous": hex32(refill_previous),
                                "refill_next": hex32(refill_next),
                                "cached_after_refill_previous": hex32(cached_after_refill_previous),
                                "cached_after_refill_next": hex32(cached_after_refill_next),
                                "sdk_cleanup_previous": hex32(sdk_cleanup_previous),
                                "sdk_cleanup_next": hex32(sdk_cleanup_next),
                            },
                            "clean_resident_precondition": clean_warm if state == 0 else None,
                            "dirty_stale_precondition": dirty_stale if state == 1 else None,
                            "cold_intended_precondition": state == 2,
                            "target_backing_matches_seed_after_cache": after_uncached_line == seed_line,
                            "target_backing_matches_dirty_after_cache": after_uncached_line == dirty_line,
                            "previous_backing_preserved_after_cache": after_previous == seed_previous,
                            "next_backing_preserved_after_cache": after_next == seed_next,
                            "target_cached_matches_seed_observation": cached_observation == seed_line,
                            "target_cached_matches_dirty_observation": cached_observation == dirty_line,
                            "target_cached_matches_refill_observation": cached_observation == refill_line,
                            "previous_cached_matches_seed_observation": cached_previous == seed_previous,
                            "previous_cached_matches_dirty_observation": cached_previous == dirty_previous,
                            "previous_cached_matches_refill_observation": cached_previous == refill_previous,
                            "next_cached_matches_seed_observation": cached_next == seed_next,
                            "next_cached_matches_dirty_observation": cached_next == dirty_next,
                            "next_cached_matches_refill_observation": cached_next == refill_next,
                            "sdk_cleanup_target_matches_seed": sdk_cleanup_uncached_line == seed_line,
                            "sdk_cleanup_target_matches_dirty": sdk_cleanup_uncached_line == dirty_line,
                            "sdk_cleanup_target_matches_refill": sdk_cleanup_uncached_line == refill_line,
                            "sdk_cleanup_previous_preserved_seed": sdk_cleanup_previous == seed_previous,
                            "sdk_cleanup_next_preserved_seed": sdk_cleanup_next == seed_next,
                            "sdk_cleanup_previous_matches_dirty": sdk_cleanup_previous == dirty_previous,
                            "sdk_cleanup_next_matches_dirty": sdk_cleanup_next == dirty_next,
                            "sdk_cleanup_previous_matches_refill": sdk_cleanup_previous == refill_previous,
                            "sdk_cleanup_next_matches_refill": sdk_cleanup_next == refill_next,
                            "control": control_dict(control),
                        })
    if len(cache18_ordinals) != EXPECTED_CACHE18_LINE_TRIALS:
        raise ValueError("cache18 ordinals are incomplete")

    record_size, end_magic = TAIL.unpack_from(data, offset)
    if offset + TAIL.size != EXPECTED_SIZE:
        raise ValueError("parser size accounting mismatch")
    if record_size != EXPECTED_SIZE or end_magic != END_MAGIC:
        raise ValueError("record tail mismatch")
    return {
        "schema": "psprecomp.hardware-allegrex-cache-result.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "captured_unreviewed",
        "module_uid": hex32(module_uid),
        "raw_sha256": hashlib.sha256(data).hexdigest(),
        "source_bundle_sha256": source,
        "sequence_words_sha256": sequence,
        "trace_profile_sha256": profile,
        "dimensions": {
            "spans": [f"0x{x:04X}" for x in BUILD.SPAN_BYTES],
            "offsets": [f"0x{x:04X}" for x in BUILD.DATA_OFFSETS],
            "repeats": 2,
            "pair_refill_targets": [way_target_name(x) for x in PAIR_REFILLS],
            "triple_refill_targets": [way_target_name(x) for x in TRIPLE_REFILLS],
            "hit_selectors": [f"0x{x:02X}" for x in BUILD.HIT_SELECTORS],
            "cache18_states": [cache18_state_name(x) for x in CACHE18_STATES],
            "cache18_observation_modes": [cache18_observation_mode_name(x)
                                          for x in CACHE18_OBSERVATION_MODES],
            "cache18_operand_aliases": [cache18_operand_alias_name(x)
                                        for x in CACHE18_OPERAND_ALIASES],
        },
        "anomalies": anomalies,
        "icache_reboot_0103": icache,
        "dcache_reboot_14_whole_loop": dcache,
        "dcache_reboot_14_way_observations": dcache_way,
        "hit_calibration": hit,
        "cache_18_line_observations": cache18,
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = normalize(args.raw, args.manifest)
        args.output.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n",
                               encoding="utf-8")
    except (OSError, ValueError, KeyError, struct.error) as error:
        raise SystemExit(f"allegrex-cache normalization failed: {error}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
