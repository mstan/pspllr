#!/usr/bin/env python3
"""Tests for the CACHE1B BFC probe package.

The inspector tests run against the REAL linked ELF and PRX and mutate the
REAL leaf instruction words; nothing here re-derives the payload from source
text or from generated metadata.  The normalizer tests build a golden record
from the shared layout header and then break one hypothesis at a time.
"""

import importlib.util
import json
import pathlib
import struct
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


BUILD = load_module("c1b_build_id_test", HERE / "generate_build_id.py")
INSPECT = load_module("c1b_inspect_test", HERE / "inspect_cache1b_bfc_probe.py")
NORMALIZE = load_module("c1b_normalize_test", HERE / "normalize_cache1b_bfc_probe.py")

LAYOUT = BUILD.LAYOUT
ELF = HERE / "psprecomp_cache1b_bfc.elf"
PRX = HERE / "psprecomp_cache1b_bfc.prx"
MANIFEST = HERE / "psprecomp_cache1b_bfc.manifest.json"
PROFILE = (HERE / ".." / ".." / ".." / "docs" / "hardware-results" /
           "PSP-1000-660ME-20260728.profile.json").resolve()

FAILURES = []
CHECKS = [0]


def check(condition, message):
    CHECKS[0] += 1
    if not condition:
        FAILURES.append(message)


def expect_rejected(words, message, fragment=None):
    CHECKS[0] += 1
    try:
        INSPECT.analyze_leaf_words(words)
    except INSPECT.InspectionError as error:
        if fragment is not None and fragment not in str(error):
            FAILURES.append(f"{message}: expected {fragment!r}, got {error}")
        return
    FAILURES.append(f"{message}: mutation was accepted")


def expect_accepted(words, message):
    """Negative control: a benign mutation must NOT be rejected."""
    CHECKS[0] += 1
    try:
        INSPECT.analyze_leaf_words(words)
    except INSPECT.InspectionError as error:
        FAILURES.append(f"{message}: benign mutation was rejected: {error}")


# --------------------------------------------------------------- layout ----

def test_layout_is_self_consistent():
    row_scalars = NORMALIZE.ROW_SCALARS
    offset = 0
    for name in row_scalars:
        macro = "C1B_ROW_" + name.upper()
        check(LAYOUT[macro] == offset, f"row scalar {name} offset {LAYOUT[macro]:#x} != {offset:#x}")
        offset += 4
    for name in NORMALIZE.ROW_ARRAYS:
        macro = "C1B_ROW_" + name.upper()
        check(LAYOUT[macro] == offset, f"row array {name} offset {LAYOUT[macro]:#x} != {offset:#x}")
        offset += 4 * LAYOUT["C1B_LINE_WORDS"]
    check(offset == LAYOUT["C1B_ROW_SIZE"], "row layout does not fill C1B_ROW_SIZE")

    expected_rows_end = LAYOUT["C1B_REC_ROWS"] + LAYOUT["C1B_ROW_COUNT"] * LAYOUT["C1B_ROW_SIZE"]
    check(expected_rows_end == LAYOUT["C1B_REC_STRUCTURAL_CHECKSUM"],
          "record rows do not end at the checksum field")
    check(LAYOUT["C1B_REC_RECORD_SIZE"] == LAYOUT["C1B_REC_STRUCTURAL_CHECKSUM"] + 4,
          "record size field is misplaced")
    check(LAYOUT["C1B_REC_END_MAGIC"] == LAYOUT["C1B_REC_RECORD_SIZE"] + 4,
          "end magic field is misplaced")
    check(LAYOUT["C1B_REC_SIZE"] == LAYOUT["C1B_REC_END_MAGIC"] + 4,
          "record size constant is inconsistent")
    check(LAYOUT["C1B_REC_SIZE"] % LAYOUT["C1B_LINE_BYTES"] == 0,
          "record is not a whole number of cache lines")
    check(LAYOUT["C1B_REC_RESERVED"] + 4 * LAYOUT["C1B_REC_RESERVED_WORDS"] == LAYOUT["C1B_REC_ROWS"],
          "reserved words do not run up to the rows")
    check((LAYOUT["C1B_TARGET_LINE"] & LAYOUT["C1B_SET_INDEX_MASK"]) ==
          (LAYOUT["C1B_SET_INDEX_BITS"] & LAYOUT["C1B_SET_INDEX_MASK"]),
          "the recorded set index bits do not select the target set")
    check((LAYOUT["C1B_SET_INDEX_BITS"] >> 6) & 0x7F == LAYOUT["C1B_SET_INDEX"],
          "the recorded set index disagrees with the index bits")
    check(LAYOUT["C1B_B_OFFSET"] - LAYOUT["C1B_A_OFFSET"] == LAYOUT["C1B_WAY_DELTA"],
          "A and B are not one way apart")
    check((LAYOUT["C1B_TARGET_A0"] - 64) == LAYOUT["C1B_TARGET_LINE"],
          "the a0 operand does not address the target line through -64")
    check(((LAYOUT["C1B_TARGET_A0_HI"] << 16) | LAYOUT["C1B_TARGET_A0_LO"]) ==
          LAYOUT["C1B_TARGET_A0"], "the lui/ori halves do not build the a0 operand")


def test_build_id_header_matches_sources():
    header = HERE / "build_id.h"
    check(header.exists(), "build_id.h is missing")
    if not header.exists():
        return
    text = header.read_text(encoding="utf-8")
    manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
    check(f'"{manifest["source_bundle_sha256"]}"' in text,
          "build_id.h source digest does not match the manifest")
    check(f'"{manifest["sequence_words_sha256"]}"' in text,
          "build_id.h sequence digest does not match the manifest")
    check(f'"{manifest["trace_profile_sha256"]}"' in text,
          "build_id.h profile digest does not match the manifest")
    check(manifest["sequence_words_sha256"] == BUILD.sequence_digest(),
          "manifest sequence digest does not match the pinned word table")
    check(manifest["record_size_bytes"] == LAYOUT["C1B_REC_SIZE"],
          "manifest record size does not match the layout header")
    check(manifest["row_size_bytes"] == LAYOUT["C1B_ROW_SIZE"],
          "manifest row size does not match the layout header")


# ------------------------------------------------------------ inspector ----

def source_list():
    makefile = (HERE / "Makefile").read_text(encoding="utf-8")
    body = makefile.split("SOURCES :=", 1)[1].split("\nCPPFLAGS", 1)[0]
    tokens = body.replace("\\\n", " ").split()
    sources = []
    for token in tokens:
        if token == "$(PROFILE)":
            sources.append(PROFILE)
        else:
            sources.append(HERE / token)
    return sources


def test_inspector_accepts_the_linked_payload():
    result = INSPECT.inspect(ELF, PRX, MANIFEST, PROFILE, source_list())
    check(result["review_status"] == "static_inspection_passed_not_executed",
          "inspection status is wrong")
    check(result["leaf"]["cache_operation_counts"] == {"0x10": 4, "0x1B": 2},
          f"unexpected cache counts {result['leaf']['cache_operation_counts']}")
    check(result["leaf"]["registers"]["line_a"] != result["leaf"]["registers"]["line_b"],
          "A and B share a register")
    check(result["safety"]["bfc_cache_operations"] == 1, "unexpected BFC cache count")


def safe_nop_index(words, start=12):
    for index in range(start, len(words) - 4):
        if words[index] != 0:
            continue
        previous = words[index - 1]
        op = previous >> 26
        if op in (0x02, 0x03, 0x04, 0x05) or (op == 0 and (previous & 0x3F) in (0x08, 0x09)):
            continue
        return index
    raise AssertionError("no safe nop slot in the linked leaf")


def test_leaf_mutations_are_rejected():
    address, words = INSPECT.leaf_words(ELF)
    check(address != 0, "leaf address is zero")
    accepted = INSPECT.analyze_leaf_words(words)
    check(accepted["word_count"] == len(words), "leaf word count mismatch")

    target = accepted["target_word_index"]
    nop = safe_nop_index(words)

    def mutate(pairs):
        copy = list(words)
        for index, value in pairs:
            copy[index] = value
        return copy

    expect_rejected(mutate([(target, 0xBC9AFFC0)]),
                    "cache 0x1A in place of the measured word",
                    "exactly one measured word")
    expect_rejected(mutate([(nop, BUILD.TARGET_WORD)]),
                    "a second measured word",
                    "exactly one measured word")

    first_index_load = words.index(0xBD300000)
    expect_rejected(mutate([(first_index_load, 0xBC900000)]),
                    "cache 0x10 rebased on $a0",
                    "cache 0x10")

    expect_rejected(mutate([(nop, 0xC1020000)]), "injected LL", "forbidden LL")
    expect_rejected(mutate([(nop, 0xE1020000)]), "injected SC", "forbidden SC")
    expect_rejected(mutate([(nop, 0x40806000)]), "injected mtc0 Status",
                    "mtc0 of CP0 register 12")
    expect_rejected(mutate([(nop, 0x40024000)]), "injected mfc0 of an unlisted CP0 register",
                    "mfc0 of CP0 register 8")

    expect_rejected(mutate([(target + 1, 0x8C850000)]),
                    "scalar lw $a1,0($a0) after the measured word",
                    "scalar load through BFC register $a0")
    expect_rejected(mutate([(target + 1, 0x8C890000)]),
                    "scalar lw $t1,0($a0) after the measured word")
    expect_rejected(mutate([(target + 1, 0xAC850000)]),
                    "scalar sw $a1,0($a0) after the measured word",
                    "scalar store through BFC register $a0")

    # A BFC pointer copied into another register must stay tainted through
    # every ALU form the leaf whitelist allows, not just ori.
    expect_rejected(mutate([(target + 1, 0x24850000), (target + 2, 0x8CA20000)]),
                    "addiu $a1,$a0,0 then lw $v0,0($a1)",
                    "scalar load through BFC register $a1")
    expect_rejected(mutate([(target + 1, 0x00802825), (target + 2, 0xACA20000)]),
                    "or $a1,$a0,$zero then sw $v0,0($a1)",
                    "scalar store through BFC register $a1")
    expect_rejected(mutate([(target + 1, 0x24850000), (target + 2, 0x00A03025),
                            (target + 3, 0x8CC20000)]),
                    "two-hop copy of the BFC pointer then a load",
                    "scalar load through BFC register $a2")
    expect_rejected(mutate([(target + 1, 0x30850FFF), (target + 2, 0x8CA20000)]),
                    "andi $a1,$a0,0xfff then lw $v0,0($a1)",
                    "scalar load through BFC register $a1")
    expect_rejected(mutate([(target + 1, 0x00802825), (target + 2, 0xBCA00000)]),
                    "or $a1,$a0,$zero then a cache op through $a1",
                    "cache operation through BFC register $a1")

    # The laundering case that matters: copy the BFC pointer inside the clear
    # window, leave the $a0 clear in place so the window rule is satisfied,
    # then use the copy much later.  Only taint propagation catches this.
    later = safe_nop_index(words, target + 6)
    check(later > target + LAYOUT["C1B_A0_CLEAR_WINDOW"],
          "the laundering slot is not outside the a0 clear window")
    expect_rejected(mutate([(target + 1, 0x24850000), (later, 0x8CA20000)]),
                    "BFC pointer laundered through $a1 and used after the clear window",
                    "scalar load through BFC register $a1")
    expect_rejected(mutate([(target + 1, 0x00802825), (later, 0xACA20000)]),
                    "BFC pointer laundered through $a1 and stored through later",
                    "scalar store through BFC register $a1")

    # Negative controls: the owned-line registers never derive from a BFC
    # constant, so a load or store through them must still be accepted.
    expect_accepted(mutate([(nop, 0x8D220000)]), "lw $v0,0($t1) is benign")
    expect_accepted(mutate([(nop, 0xAD420000)]), "sw $v0,0($t2) is benign")
    expect_accepted(mutate([(nop, 0x8D620000)]), "lw $v0,0($t3) is benign")
    expect_accepted(mutate([(nop, 0x8D820000)]), "lw $v0,0($t4) is benign")
    expect_accepted(mutate([(nop, 0x8D020000)]), "lw $v0,0($t0) is benign")

    expect_rejected(mutate([(target - 2, 0), (target - 1, 0)]),
                    "removed lui/ori materialization")
    expect_rejected(mutate([(target - 1, 0)]), "removed ori half", "ori $a0")
    expect_rejected(mutate([(target - 1, 0x34840A80)]),
                    "ori half retargeted at another BFC line", "ori $a0")
    expect_rejected(mutate([(target - 2, 0x3C04BFC1)]),
                    "lui half retargeted at another BFC page", "lui $a0")
    expect_rejected(mutate([(target - 2, 0x3C05BFC0)]),
                    "materialization into a register other than $a0",
                    "does not use the materialized BFC register")

    first_hit_wbinv = words.index(0xBD3B0000)
    expect_rejected(mutate([(first_hit_wbinv, 0xBD7B0000)]),
                    "cache 0x1B rebased on the K1 alias register",
                    "owned line register")
    expect_rejected(mutate([(first_hit_wbinv, 0xBD3F0000)]),
                    "an unlisted cache operation",
                    "forbidden cache operation")

    jr_index = len(words) - 2
    expect_rejected(mutate([(jr_index, 0x03202009)]), "jr replaced by jalr", "JALR")
    expect_rejected(mutate([(nop, 0x0C000000)]), "injected jal", "forbidden opcode 0x03")
    expect_rejected(mutate([(nop, 0x0000000C)]), "injected syscall", "SYSCALL/BREAK")
    expect_rejected(mutate([(nop, 0x42000018)]), "injected eret", "forbidden COP0 operation")

    a_lw = None
    for index in range(2, 16):
        fields = INSPECT.fields(words[index])
        if fields["op"] == 0x23 and fields["imm"] == LAYOUT["C1B_ROW_A_CACHED"]:
            a_lw = index
            break
    check(a_lw is not None, "could not find the A prologue load")
    if a_lw is not None:
        a_reg = INSPECT.fields(words[a_lw])["rt"]
        redefine = 0x24000000 | (a_reg << 16)  # addiu rA,$zero,0
        expect_rejected(mutate([(nop, redefine)]),
                        "the A register redefined mid-leaf",
                        "redefines pinned register")

    # Dropping one index-load-tag must be caught by the pinned count.
    expect_rejected(mutate([(first_index_load, 0)]),
                    "one index-load-tag removed",
                    "index-load-tag")


def test_prx_carries_the_same_leaf():
    _, words = INSPECT.leaf_words(ELF)
    blob = b"".join(word.to_bytes(4, "little") for word in words)
    prx_text = INSPECT.BASE.parse_elf(PRX).sections[".text"].data
    check(prx_text.count(blob) == 1, "the linked leaf does not appear exactly once in the PRX")


# ------------------------------------------------------------ normalizer ---

def put_u32(buffer, offset, value):
    struct.pack_into("<I", buffer, offset, value & 0xFFFFFFFF)


def get_u32(buffer, offset):
    return struct.unpack_from("<I", buffer, offset)[0]


def row_offset(index, macro):
    return LAYOUT["C1B_REC_ROWS"] + index * LAYOUT["C1B_ROW_SIZE"] + LAYOUT[macro]


def put_row_u32(buffer, index, macro, value):
    put_u32(buffer, row_offset(index, macro), value)


def get_row_u32(buffer, index, macro):
    return get_u32(buffer, row_offset(index, macro))


def put_row_line(buffer, index, macro, words):
    base = row_offset(index, macro)
    for word_index, value in enumerate(words):
        put_u32(buffer, base + 4 * word_index, value)


def tag_for(address, state=1):
    return ((address >> LAYOUT["C1B_TAG_ADDRESS_SHIFT"]) & 0x7FFFF) | (
        state << LAYOUT["C1B_TAG_STATE_SHIFT"]
    )


def decoded_line(tag):
    return ((tag << LAYOUT["C1B_TAG_ADDRESS_SHIFT"]) & 0xFFFFFFFF) | LAYOUT["C1B_SET_INDEX_BITS"]


def set_way(buffer, index, prefix, way, tag):
    put_row_u32(buffer, index, f"C1B_ROW_{prefix}_TAG_WAY{way}", tag)
    put_row_u32(buffer, index, f"C1B_ROW_{prefix}_STATE_WAY{way}",
                (tag >> LAYOUT["C1B_TAG_STATE_SHIFT"]) & LAYOUT["C1B_TAG_STATE_MASK"])
    put_row_u32(buffer, index, f"C1B_ROW_{prefix}_LINE_WAY{way}", decoded_line(tag))


def build_golden_record(manifest):
    buffer = bytearray(LAYOUT["C1B_REC_SIZE"])
    buffer[0:8] = BUILD.RECORD_MAGIC
    put_u32(buffer, LAYOUT["C1B_REC_SCHEMA_VERSION"], BUILD.SCHEMA_VERSION)
    put_u32(buffer, LAYOUT["C1B_REC_PAYLOAD_VERSION"], BUILD.PAYLOAD_VERSION_NUMBER)
    for key, macro in (
        ("source_bundle_sha256", "C1B_REC_SOURCE_BUNDLE_SHA256"),
        ("sequence_words_sha256", "C1B_REC_SEQUENCE_WORDS_SHA256"),
        ("trace_profile_sha256", "C1B_REC_TRACE_PROFILE_SHA256"),
    ):
        digest = manifest[key].encode("ascii")
        buffer[LAYOUT[macro]:LAYOUT[macro] + 64] = digest

    aligned_p = 0x88200000
    a_cached = aligned_p + LAYOUT["C1B_A_OFFSET"]
    b_cached = aligned_p + LAYOUT["C1B_B_OFFSET"]
    scalars = {
        "C1B_REC_MODULE_UID": 0x04083F55,
        "C1B_REC_RECORD_ADDRESS": 0x88100000,
        "C1B_REC_BUFFER_BASE": aligned_p,
        "C1B_REC_BUFFER_SIZE": LAYOUT["C1B_BUFFER_BYTES"],
        "C1B_REC_BUFFER_P": aligned_p,
        "C1B_REC_BUFFER_END": aligned_p + LAYOUT["C1B_BUFFER_BYTES"],
        "C1B_REC_A_CACHED": a_cached,
        "C1B_REC_B_CACHED": b_cached,
        "C1B_REC_A_UNCACHED": a_cached | LAYOUT["C1B_UNCACHED_BIT"],
        "C1B_REC_B_UNCACHED": b_cached | LAYOUT["C1B_UNCACHED_BIT"],
        "C1B_REC_TARGET_LINE": LAYOUT["C1B_TARGET_LINE"],
        "C1B_REC_TARGET_A0": LAYOUT["C1B_TARGET_A0"],
        "C1B_REC_TARGET_WORD": LAYOUT["C1B_TARGET_WORD"],
        "C1B_REC_SET_INDEX_BITS": LAYOUT["C1B_SET_INDEX_BITS"],
        "C1B_REC_WAY_DELTA": LAYOUT["C1B_WAY_DELTA"],
        "C1B_REC_LINE_BYTES": LAYOUT["C1B_LINE_BYTES"],
        "C1B_REC_EXPECTED_CONFIG": LAYOUT["C1B_EXPECTED_CONFIG"],
        "C1B_REC_LEAF_START": 0x88000644,
        "C1B_REC_LEAF_END": 0x88000F34,
        "C1B_REC_ROW_COUNT": LAYOUT["C1B_ROW_COUNT"],
        "C1B_REC_ROW_SIZE": LAYOUT["C1B_ROW_SIZE"],
        "C1B_REC_COMPLETED_ROWS": LAYOUT["C1B_ROW_COUNT"],
        "C1B_REC_FATAL_STAGE": 0,
        "C1B_REC_FATAL_ROW": 0,
        "C1B_REC_RESTORE_FAILED": 0,
        "C1B_REC_HOST_IO_SKIPPED": 0,
        "C1B_REC_OUTPUT_OPEN_ATTEMPTED": 1,
        "C1B_REC_OUTPUT_OPEN_RESULT": 17,
        "C1B_REC_UNLOAD_PERMITTED": 1,
    }
    for macro, value in scalars.items():
        put_u32(buffer, LAYOUT[macro], value)

    for index in range(LAYOUT["C1B_ROW_COUNT"]):
        put_row_u32(buffer, index, "C1B_ROW_A_CACHED", a_cached)
        put_row_u32(buffer, index, "C1B_ROW_B_CACHED", b_cached)
        put_row_u32(buffer, index, "C1B_ROW_A_UNCACHED", a_cached | LAYOUT["C1B_UNCACHED_BIT"])
        put_row_u32(buffer, index, "C1B_ROW_B_UNCACHED", b_cached | LAYOUT["C1B_UNCACHED_BIT"])
        put_row_u32(buffer, index, "C1B_ROW_ROW_INDEX", index)
        put_row_u32(buffer, index, "C1B_ROW_SET_INDEX_BITS", LAYOUT["C1B_SET_INDEX_BITS"])
        put_row_u32(buffer, index, "C1B_ROW_TARGET_LINE", LAYOUT["C1B_TARGET_LINE"])
        put_row_u32(buffer, index, "C1B_ROW_TARGET_A0", LAYOUT["C1B_TARGET_A0"])
        put_row_u32(buffer, index, "C1B_ROW_ENTRY_LATCH", 1)
        put_row_u32(buffer, index, "C1B_ROW_DISABLED_LATCH", 0)
        put_row_u32(buffer, index, "C1B_ROW_RESTORED_LATCH", 1)
        put_row_u32(buffer, index, "C1B_ROW_SAVED_TAGLO", 0x11112222)
        put_row_u32(buffer, index, "C1B_ROW_SAVED_TAGHI", 0x33334444)
        put_row_u32(buffer, index, "C1B_ROW_RESTORED_TAGLO", 0x11112222)
        put_row_u32(buffer, index, "C1B_ROW_RESTORED_TAGHI", 0x33334444)
        put_row_u32(buffer, index, "C1B_ROW_CONFIG", LAYOUT["C1B_EXPECTED_CONFIG"])
        put_row_u32(buffer, index, "C1B_ROW_STATUS_ENTRY", 0x00008600)
        put_row_u32(buffer, index, "C1B_ROW_CAUSE_ENTRY", 0)

        set_way(buffer, index, "INITIAL", 0, 0)
        set_way(buffer, index, "INITIAL", 1, 0)
        set_way(buffer, index, "PRE", 0, tag_for(a_cached))
        set_way(buffer, index, "PRE", 1, tag_for(b_cached))
        put_row_u32(buffer, index, "C1B_ROW_PRE_ORDER", LAYOUT["C1B_PRE_ORDER_A_THEN_B"])
        set_way(buffer, index, "POST", 0, tag_for(a_cached))
        set_way(buffer, index, "POST", 1, tag_for(b_cached))
        put_row_u32(buffer, index, "C1B_ROW_POST_SAME_AS_PRE", 1)
        set_way(buffer, index, "FINAL", 0, 0)
        set_way(buffer, index, "FINAL", 1, 0)

        put_row_u32(buffer, index, "C1B_ROW_PRE_TARGET_STATUS", 0x00008600)
        put_row_u32(buffer, index, "C1B_ROW_PRE_TARGET_CAUSE", 0)
        put_row_u32(buffer, index, "C1B_ROW_PRE_TARGET_LATCH", 0)
        put_row_u32(buffer, index, "C1B_ROW_POST_TARGET_STATUS", 0x00008600)
        put_row_u32(buffer, index, "C1B_ROW_POST_TARGET_CAUSE", 0)
        put_row_u32(buffer, index, "C1B_ROW_POST_TARGET_LATCH", 0)
        put_row_u32(buffer, index, "C1B_ROW_POST_TARGET_CP0_TAGLO", 0)
        put_row_u32(buffer, index, "C1B_ROW_POST_TARGET_CP0_TAGHI", 0)

        put_row_u32(buffer, index, "C1B_ROW_STAGE_FLAGS", LAYOUT["C1B_STAGE_ALL"])
        put_row_u32(buffer, index, "C1B_ROW_OBSERVATION_FLAGS", 0)
        put_row_u32(buffer, index, "C1B_ROW_FATAL_STAGE", 0)
        put_row_u32(buffer, index, "C1B_ROW_A0_AFTER_TARGET", 0)
        put_row_u32(buffer, index, "C1B_ROW_HOST_RESTORE_OK", 1)
        put_row_u32(buffer, index, "C1B_ROW_HOST_LEAF_CALLED", 1)

        seed_a = [BUILD.pattern(LAYOUT["C1B_PATTERN_SEED_A"], index, word)
                  for word in range(LAYOUT["C1B_LINE_WORDS"])]
        seed_b = [BUILD.pattern(LAYOUT["C1B_PATTERN_SEED_B"], index, word)
                  for word in range(LAYOUT["C1B_LINE_WORDS"])]
        dirty_a = [BUILD.pattern(LAYOUT["C1B_PATTERN_DIRTY_A"], index, word)
                   for word in range(LAYOUT["C1B_LINE_WORDS"])]
        dirty_b = [BUILD.pattern(LAYOUT["C1B_PATTERN_DIRTY_B"], index, word)
                   for word in range(LAYOUT["C1B_LINE_WORDS"])]
        put_row_line(buffer, index, "C1B_ROW_SEED_A", seed_a)
        put_row_line(buffer, index, "C1B_ROW_SEED_B", seed_b)
        put_row_line(buffer, index, "C1B_ROW_DIRTY_A", dirty_a)
        put_row_line(buffer, index, "C1B_ROW_DIRTY_B", dirty_b)
        put_row_line(buffer, index, "C1B_ROW_BEFORE_A", seed_a)
        put_row_line(buffer, index, "C1B_ROW_BEFORE_B", seed_b)
        put_row_line(buffer, index, "C1B_ROW_AFTER_A", seed_a)
        put_row_line(buffer, index, "C1B_ROW_AFTER_B", seed_b)
        put_row_line(buffer, index, "C1B_ROW_CACHED_FINAL_A", dirty_a)
        put_row_line(buffer, index, "C1B_ROW_CACHED_FINAL_B", dirty_b)
        put_row_line(buffer, index, "C1B_ROW_CLEANUP_A", dirty_a)
        put_row_line(buffer, index, "C1B_ROW_CLEANUP_B", dirty_b)

    put_u32(buffer, LAYOUT["C1B_REC_RECORD_SIZE"], LAYOUT["C1B_REC_SIZE"])
    put_u32(buffer, LAYOUT["C1B_REC_END_MAGIC"], BUILD.END_MAGIC)
    reseal(buffer)
    return buffer


def reseal(buffer):
    put_u32(buffer, LAYOUT["C1B_REC_STRUCTURAL_CHECKSUM"], 0)
    put_u32(buffer, LAYOUT["C1B_REC_STRUCTURAL_CHECKSUM"], NORMALIZE.checksum(bytes(buffer)))
    return buffer


def test_golden_record_qualifies(manifest, golden):
    result = NORMALIZE.parse_record(bytes(golden), manifest)
    check(result["classification_claimed"] is True,
          f"golden record did not qualify: {result['anomalies']} {result['identity_errors']}")
    check(result["classification"] == NORMALIZE.CLASSIFICATION, "unexpected classification")
    check(result["anomalies"] == [], f"unexpected anomalies {result['anomalies']}")
    check(all(result["hypotheses"].values()), "a hypothesis did not hold on the golden record")
    check(result["raw_hex"] == bytes(golden).hex(), "raw bytes were not preserved")


def expect_anomaly(manifest, golden, mutator, anomaly, label):
    buffer = bytearray(golden)
    mutator(buffer)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    CHECKS[0] += 1
    if anomaly not in result["anomalies"]:
        FAILURES.append(f"{label}: expected anomaly {anomaly}, got {result['anomalies']}")
    CHECKS[0] += 1
    if result["classification_claimed"]:
        FAILURES.append(f"{label}: the claim was not blocked")


def test_hypothesis_failures(manifest, golden):
    a_cached = get_u32(golden, LAYOUT["C1B_REC_A_CACHED"])

    def break_a(buffer):
        foreign = (a_cached + 0x4000) & 0xFFFFFFFF
        set_way(buffer, 0, "PRE", 1, tag_for(foreign))
        set_way(buffer, 0, "POST", 1, tag_for(foreign))

    expect_anomaly(manifest, golden, break_a,
                   "row0.pre_target_set_not_exactly_owned_ab", "hypothesis (a)")

    def break_b(buffer):
        put_row_u32(buffer, 0, "C1B_ROW_POST_TAG_WAY0",
                    get_row_u32(buffer, 0, "C1B_ROW_POST_TAG_WAY0") ^ 0x40)
        put_row_u32(buffer, 0, "C1B_ROW_POST_LINE_WAY0",
                    decoded_line(get_row_u32(buffer, 0, "C1B_ROW_POST_TAG_WAY0")))

    expect_anomaly(manifest, golden, break_b,
                   "row0.post_target_tags_changed", "hypothesis (b)")

    def break_c(buffer):
        put_u32(buffer, row_offset(1, "C1B_ROW_AFTER_A") + 12, 0xDEADBEEF)

    expect_anomaly(manifest, golden, break_c,
                   "row1.backing_changed_across_target", "hypothesis (c)")

    def break_c_before(buffer):
        put_u32(buffer, row_offset(0, "C1B_ROW_BEFORE_B"), 0x00000001)

    expect_anomaly(manifest, golden, break_c_before,
                   "row0.backing_changed_across_target", "hypothesis (c) before snapshot")

    def break_d(buffer):
        put_u32(buffer, row_offset(0, "C1B_ROW_CACHED_FINAL_B"), 0x12345678)

    expect_anomaly(manifest, golden, break_d,
                   "row0.cached_peers_do_not_match_dirty_patterns", "hypothesis (d)")

    def break_d_skipped(buffer):
        put_row_u32(buffer, 1, "C1B_ROW_OBSERVATION_FLAGS",
                    LAYOUT["C1B_OBS_CACHED_FINAL_SKIPPED"])

    expect_anomaly(manifest, golden, break_d_skipped,
                   "row1.cached_peers_do_not_match_dirty_patterns", "hypothesis (d) skipped")

    def break_e(buffer):
        put_u32(buffer, row_offset(1, "C1B_ROW_CLEANUP_A") + 20, 0)

    expect_anomaly(manifest, golden, break_e,
                   "row1.cleanup_backing_does_not_match_dirty_patterns", "hypothesis (e)")

    def break_f(buffer):
        put_row_u32(buffer, 0, "C1B_ROW_POST_TARGET_CAUSE", 0x00000400)

    expect_anomaly(manifest, golden, break_f,
                   "row0.context_changed_across_target", "hypothesis (f)")

    def break_f_latch(buffer):
        put_row_u32(buffer, 1, "C1B_ROW_PRE_TARGET_LATCH", 1)
        put_row_u32(buffer, 1, "C1B_ROW_POST_TARGET_LATCH", 1)

    expect_anomaly(manifest, golden, break_f_latch,
                   "row1.context_changed_across_target", "hypothesis (f) latch")

    def break_g(buffer):
        put_row_u32(buffer, 1, "C1B_ROW_CONFIG", 0x00000481)

    expect_anomaly(manifest, golden, break_g, "row1.config_not_expected", "hypothesis (g)")

    def break_h(buffer):
        put_row_u32(buffer, 0, "C1B_ROW_RESTORED_TAGLO", 0xDEADBEEF)

    expect_anomaly(manifest, golden, break_h,
                   "row0.restoration_not_verified", "hypothesis (h)")

    def break_h_latch(buffer):
        put_row_u32(buffer, 1, "C1B_ROW_RESTORED_LATCH", 0)

    expect_anomaly(manifest, golden, break_h_latch,
                   "row1.restoration_not_verified", "hypothesis (h) latch")

    def break_decode(buffer):
        put_row_u32(buffer, 0, "C1B_ROW_PRE_LINE_WAY0", 0x88000000)

    expect_anomaly(manifest, golden, break_decode,
                   "row0.decoded_lines_inconsistent_with_tags", "forged decoded line")

    def break_patterns(buffer):
        put_u32(buffer, row_offset(0, "C1B_ROW_SEED_A"), 0)
        put_u32(buffer, row_offset(0, "C1B_ROW_BEFORE_A"), 0)
        put_u32(buffer, row_offset(0, "C1B_ROW_AFTER_A"), 0)

    expect_anomaly(manifest, golden, break_patterns,
                   "row0.patterns_not_canonical", "non-canonical seed pattern")

    def break_fatal(buffer):
        put_row_u32(buffer, 1, "C1B_ROW_FATAL_STAGE", LAYOUT["C1B_FATAL_PRE_TARGET_TAGS"])
        put_u32(buffer, LAYOUT["C1B_REC_FATAL_STAGE"], LAYOUT["C1B_FATAL_PRE_TARGET_TAGS"])
        put_u32(buffer, LAYOUT["C1B_REC_FATAL_ROW"], 1)

    expect_anomaly(manifest, golden, break_fatal,
                   "record.fatal_stage_nonzero", "fatal row")

    def break_completed(buffer):
        put_u32(buffer, LAYOUT["C1B_REC_COMPLETED_ROWS"], 1)

    expect_anomaly(manifest, golden, break_completed,
                   "record.completed_rows_less_than_row_count", "short run")

    def break_a0(buffer):
        put_row_u32(buffer, 0, "C1B_ROW_A0_AFTER_TARGET", LAYOUT["C1B_TARGET_A0"])

    expect_anomaly(manifest, golden, break_a0,
                   "row0.a0_not_cleared_after_target", "a0 left holding a BFC value")


def expect_envelope(buffer, label, fragment=None):
    CHECKS[0] += 1
    try:
        NORMALIZE.parse_record(bytes(buffer), None)
    except NORMALIZE.NormalizeError as error:
        if fragment is not None and fragment not in str(error):
            FAILURES.append(f"{label}: expected {fragment!r}, got {error}")
        envelope = NORMALIZE.failure_envelope(bytes(buffer), error)
        if envelope["raw_hex"] != bytes(buffer).hex():
            FAILURES.append(f"{label}: the failure envelope did not preserve the raw bytes")
        if envelope["normalization_status"] != "rejected":
            FAILURES.append(f"{label}: the failure envelope is not a rejection")
        return
    FAILURES.append(f"{label}: a structural failure was accepted")


def test_structural_failures(golden):
    expect_envelope(bytearray(golden)[:-4], "truncated record", "size mismatch")
    expect_envelope(bytearray(golden) + b"\0", "over-long record", "size mismatch")

    corrupt = bytearray(golden)
    corrupt[LAYOUT["C1B_REC_ROWS"] + 8] ^= 0xFF
    expect_envelope(corrupt, "corrupted row byte", "structural checksum mismatch")

    altered = bytearray(golden)
    put_u32(altered, LAYOUT["C1B_REC_STRUCTURAL_CHECKSUM"],
            get_u32(altered, LAYOUT["C1B_REC_STRUCTURAL_CHECKSUM"]) ^ 1)
    expect_envelope(altered, "altered checksum", "structural checksum mismatch")

    bad_magic = bytearray(golden)
    bad_magic[0:8] = b"PSPXXXXX"[:8]
    reseal(bad_magic)
    expect_envelope(bad_magic, "bad magic", "record magic mismatch")

    bad_end = bytearray(golden)
    put_u32(bad_end, LAYOUT["C1B_REC_END_MAGIC"], 0)
    reseal(bad_end)
    expect_envelope(bad_end, "bad end magic", "end magic mismatch")

    bad_size = bytearray(golden)
    put_u32(bad_size, LAYOUT["C1B_REC_RECORD_SIZE"], LAYOUT["C1B_REC_SIZE"] - 4)
    reseal(bad_size)
    expect_envelope(bad_size, "bad embedded size", "embedded record size mismatch")

    reserved = bytearray(golden)
    put_u32(reserved, LAYOUT["C1B_REC_RESERVED"], 1)
    reseal(reserved)
    expect_envelope(reserved, "nonzero reserved word", "reserved record fields are nonzero")


def test_manifest_identity_blocks_the_claim(manifest, golden):
    mismatched = dict(manifest)
    mismatched["source_bundle_sha256"] = "0" * 64
    result = NORMALIZE.parse_record(bytes(golden), mismatched)
    check(result["identity_errors"] != [], "a manifest mismatch produced no identity error")
    check(result["classification_claimed"] is False, "a manifest mismatch did not block the claim")

    missing = NORMALIZE.parse_record(bytes(golden), None)
    check(missing["classification_claimed"] is False, "a missing manifest did not block the claim")
    check(missing["anomalies"] == [], "a missing manifest should not invent anomalies")


def test_output_alias_is_rejected(golden, manifest_path):
    with tempfile.TemporaryDirectory() as directory:
        raw_path = pathlib.Path(directory) / "raw.bin"
        raw_path.write_bytes(bytes(golden))

        for output in (raw_path, manifest_path):
            CHECKS[0] += 1
            try:
                NORMALIZE.reject_output_alias(raw_path, manifest_path, output)
            except NORMALIZE.OutputAliasError:
                continue
            FAILURES.append(f"output alias {output} was accepted")

        good_output = pathlib.Path(directory) / "normalized.json"
        result = subprocess.run(
            [sys.executable, str(HERE / "normalize_cache1b_bfc_probe.py"), str(raw_path),
             "--manifest", str(manifest_path), "--output", str(good_output)],
            capture_output=True, text=True, check=False,
        )
        check(result.returncode == 0, f"normalizer CLI failed: {result.stderr}")
        if good_output.exists():
            payload = json.loads(good_output.read_text(encoding="utf-8"))
            check(payload["classification_claimed"] is True, "CLI run did not qualify")

        alias_result = subprocess.run(
            [sys.executable, str(HERE / "normalize_cache1b_bfc_probe.py"), str(raw_path),
             "--manifest", str(manifest_path), "--output", str(raw_path)],
            capture_output=True, text=True, check=False,
        )
        check(alias_result.returncode == 2, "the CLI accepted an aliasing output path")
        check(raw_path.read_bytes() == bytes(golden), "the CLI overwrote its own input")


def main():
    for path in (ELF, PRX, MANIFEST, PROFILE):
        if not path.exists():
            print(f"missing build artifact {path}", file=sys.stderr)
            return 2

    manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
    golden = build_golden_record(manifest)

    test_layout_is_self_consistent()
    test_build_id_header_matches_sources()
    test_inspector_accepts_the_linked_payload()
    test_leaf_mutations_are_rejected()
    test_prx_carries_the_same_leaf()
    test_golden_record_qualifies(manifest, golden)
    test_hypothesis_failures(manifest, golden)
    test_structural_failures(golden)
    test_manifest_identity_blocks_the_claim(manifest, golden)
    test_output_alias_is_rejected(golden, MANIFEST)

    if FAILURES:
        for failure in FAILURES:
            print(f"FAIL {failure}", file=sys.stderr)
        print(f"{len(FAILURES)} of {CHECKS[0]} checks failed", file=sys.stderr)
        return 1
    print(f"cache1b bfc probe: {CHECKS[0]} checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
