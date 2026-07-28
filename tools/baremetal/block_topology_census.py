#!/usr/bin/env python3
"""Count conservative C-emitter candidate spans in the locked 14-PRX corpus.

This is deliberately a syntactic topology census.  It does not infer entry
points, relocate direct targets, or claim that a candidate span is reachable.
"""

import argparse
import json
import pathlib

import instruction_census


BODY_NAMES = frozenset(("sll", "addiu", "addu", "lui", "lw", "sw"))
TERMINAL_NAMES = frozenset(("j", "jal", "jr", "jalr", "beq", "bne"))
DELAY_NAMES = frozenset(("addiu", "addu", "lui"))
DELAYED_CONTROLS = frozenset((
    "branch",
    "branch_likely",
    "call",
    "call_likely",
    "jump",
    "jump_register",
    "call_register",
))
MAXIMUM_BLOCK_WORDS = 128


class MainDecoder:
    """Small exact decoder over the declarative Main-profile ISA rows."""

    def __init__(self, spec):
        self.rows_by_primary = {opcode: [] for opcode in range(64)}
        for row in spec.ROWS:
            if "main" in row.profiles:
                self.rows_by_primary[row.match >> 26].append(row)

    def decode(self, word):
        matches = [
            row for row in self.rows_by_primary[word >> 26]
            if word & row.mask == row.match
        ]
        if len(matches) > 1:
            raise ValueError("ambiguous Main decode for %08x" % word)
        return matches[0] if matches else None


def is_body(word, row):
    return word == 0 or (row is not None and row.name in BODY_NAMES)


def is_safe_delay(word, row):
    return word == 0 or (row is not None and row.name in DELAY_NAMES)


def is_delayed_control(row):
    return row is not None and row.control in DELAYED_CONTROLS


def empty_counts():
    return {
        "admitted_body_words": 0,
        "admitted_control_words": 0,
        "admitted_delay_words": 0,
        "admitted_words": 0,
        "controlled_empty_body_spans": 0,
        "controlled_nonempty_body_spans": 0,
        "controlled_spans": 0,
        "controlled_terminal_counts": {
            name: 0 for name in sorted(TERMINAL_NAMES)
        },
        "linear_membership_words": 0,
        "linear_spans": 0,
        "maximum_span_words": 0,
        "other_singleton_words": 0,
        "out_of_scope_delayed_controls": 0,
        "raw_membership_words": 0,
        "raw_terminal_words": 0,
        "rejected_control_delay_pairs": 0,
        "rejected_control_words_without_delay": 0,
        "rejected_supported_control_delays": {
            "lui": 0,
            "memory": 0,
            "missing_at_eof": 0,
            "nested_control": 0,
            "other_linear_or_unsupported": 0,
        },
        "rejected_supported_controls": 0,
        "spans": 0,
        "supported_controls_swallowed_as_delay": 0,
        "suppressed_body_like_delay_words": 0,
        "total_words": 0,
    }


def classify_unsafe_delay(word, row):
    if row is None:
        return "other_linear_or_unsupported"
    if row.name == "lui":
        return "lui"
    if row.name in ("lw", "sw"):
        return "memory"
    if is_delayed_control(row):
        return "nested_control"
    return "other_linear_or_unsupported"


def scan_words(words, decoder):
    """Scan once, assigning every input word to exactly one census bucket."""

    rows = [decoder.decode(word) for word in words]
    counts = empty_counts()
    counts["total_words"] = len(words)
    counts["linear_membership_words"] = sum(
        is_body(word, row) for word, row in zip(words, rows)
    )
    counts["raw_terminal_words"] = sum(
        row is not None and row.name in TERMINAL_NAMES for row in rows
    )
    counts["raw_membership_words"] = (
        counts["linear_membership_words"] + counts["raw_terminal_words"]
    )

    index = 0
    while index < len(words):
        body_start = index
        while index < len(words) and is_body(words[index], rows[index]):
            index += 1
        body_words = index - body_start

        if index == len(words):
            if body_words:
                counts["linear_spans"] += 1
                counts["spans"] += 1
                counts["admitted_body_words"] += body_words
                counts["admitted_words"] += body_words
                counts["maximum_span_words"] = max(
                    counts["maximum_span_words"], body_words
                )
            break

        row = rows[index]
        terminal = row is not None and row.name in TERMINAL_NAMES
        delayed = is_delayed_control(row)
        has_delay = index + 1 < len(words)
        safe_delay = (
            has_delay and is_safe_delay(words[index + 1], rows[index + 1])
        )

        if terminal and safe_delay:
            span_words = body_words + 2
            counts["spans"] += 1
            counts["controlled_spans"] += 1
            counts["controlled_terminal_counts"][row.name] += 1
            if body_words:
                counts["controlled_nonempty_body_spans"] += 1
            else:
                counts["controlled_empty_body_spans"] += 1
            counts["admitted_body_words"] += body_words
            counts["admitted_control_words"] += 1
            counts["admitted_delay_words"] += 1
            counts["admitted_words"] += span_words
            counts["maximum_span_words"] = max(
                counts["maximum_span_words"], span_words
            )
            index += 2
            continue

        if body_words:
            counts["linear_spans"] += 1
            counts["spans"] += 1
            counts["admitted_body_words"] += body_words
            counts["admitted_words"] += body_words
            counts["maximum_span_words"] = max(
                counts["maximum_span_words"], body_words
            )

        if delayed:
            if terminal:
                counts["rejected_supported_controls"] += 1
                delay_class = (
                    classify_unsafe_delay(words[index + 1], rows[index + 1])
                    if has_delay else "missing_at_eof"
                )
                counts["rejected_supported_control_delays"][delay_class] += 1
            else:
                counts["out_of_scope_delayed_controls"] += 1

            if has_delay:
                delay_row = rows[index + 1]
                counts["rejected_control_delay_pairs"] += 1
                if is_body(words[index + 1], delay_row):
                    counts["suppressed_body_like_delay_words"] += 1
                if (delay_row is not None and
                        delay_row.name in TERMINAL_NAMES):
                    counts["supported_controls_swallowed_as_delay"] += 1
                index += 2
            else:
                counts["rejected_control_words_without_delay"] += 1
                index += 1
            continue

        counts["other_singleton_words"] += 1
        index += 1

    accounted_words = (
        counts["admitted_words"] + counts["other_singleton_words"] +
        2 * counts["rejected_control_delay_pairs"] +
        counts["rejected_control_words_without_delay"]
    )
    if accounted_words != counts["total_words"]:
        raise ValueError("topology scan did not partition every input word")
    return counts


def merge_counts(destination, source):
    for key, value in source.items():
        if isinstance(value, dict):
            for nested_key, nested_value in value.items():
                destination[key][nested_key] += nested_value
        elif key == "maximum_span_words":
            destination[key] = max(destination[key], value)
        else:
            destination[key] += value


def census(corpus_root, isa_path):
    decoder = MainDecoder(instruction_census.load_spec(isa_path))
    aggregate = empty_counts()
    per_program = {}
    for relative in instruction_census.PROGRAMS:
        counts = scan_words(
            list(instruction_census.text_words(corpus_root / relative)),
            decoder,
        )
        per_program[relative] = counts
        merge_counts(aggregate, counts)
    if aggregate["maximum_span_words"] > MAXIMUM_BLOCK_WORDS:
        raise ValueError(
            "candidate span exceeds the first general-emitter block cap"
        )
    if aggregate["spans"] != (
            aggregate["linear_spans"] + aggregate["controlled_spans"]):
        raise ValueError("candidate span accounting is inconsistent")
    if aggregate["admitted_words"] != (
            aggregate["admitted_body_words"] +
            aggregate["admitted_control_words"] +
            aggregate["admitted_delay_words"]):
        raise ValueError("admitted word accounting is inconsistent")
    if aggregate["raw_terminal_words"] != (
            aggregate["controlled_spans"] +
            aggregate["rejected_supported_controls"] +
            aggregate["supported_controls_swallowed_as_delay"]):
        raise ValueError("supported terminal accounting is inconsistent")

    return {
        "counts": aggregate,
        "grammar": {
            "body": ["sll", "addiu", "addu", "lui", "lw", "sw"],
            "delay": ["raw-zero-nop", "addiu", "addu", "lui"],
            "maximum_block_words": MAXIMUM_BLOCK_WORDS,
            "terminal": sorted(TERMINAL_NAMES),
        },
        "per_program": per_program,
        "programs": list(instruction_census.PROGRAMS),
        "scope": (
            "syntactic candidate spans only; no relocation, entry, "
            "reachability, or executable-coverage claim"
        ),
        "schema": "psprecomp.main-block-topology-census.v1",
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("corpus_root", type=pathlib.Path)
    parser.add_argument("isa_spec", type=pathlib.Path)
    arguments = parser.parse_args()
    print(json.dumps(census(arguments.corpus_root, arguments.isa_spec),
                     indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
