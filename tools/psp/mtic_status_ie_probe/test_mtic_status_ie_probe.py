#!/usr/bin/env python3
"""Tests for the MTIC / Status.IE coupling probe package.

The inspector tests run against the REAL linked ELF and PRX and mutate the
REAL leaf instruction words; nothing here re-derives the payload from source
text or from generated metadata.  The normalizer tests build a golden record
from the shared layout header under two opposite hardware models - Status.IE
is the latch, and Status.IE is independent of the latch - and require BOTH to
qualify, because a surprising hardware answer must never be reported as a
failure.  They then break one hypothesis at a time.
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


BUILD = load_module("msi_build_id_test", HERE / "generate_build_id.py")
INSPECT = load_module("msi_inspect_test", HERE / "inspect_mtic_status_ie_probe.py")
NORMALIZE = load_module("msi_normalize_test", HERE / "normalize_mtic_status_ie_probe.py")

LAYOUT = BUILD.LAYOUT
ELF = HERE / "psprecomp_mtic_status_ie.elf"
PRX = HERE / "psprecomp_mtic_status_ie.prx"
MANIFEST = HERE / "psprecomp_mtic_status_ie.manifest.json"
PROFILE = (HERE / ".." / ".." / ".." / "docs" / "hardware-results" /
           "PSP-1000-660ME-20260728.profile.json").resolve()

STATUS_BASE = 0x00088600
IE = LAYOUT["MSI_STATUS_IE_BIT"]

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
    offset = 0
    for name in NORMALIZE.ROW_SCALARS:
        macro = "MSI_ROW_" + name.upper()
        check(LAYOUT[macro] == offset,
              f"row scalar {name} offset {LAYOUT[macro]:#x} != {offset:#x}")
        offset += 4
    check(LAYOUT["MSI_ROW_SAMPLES"] == offset,
          f"samples offset {LAYOUT['MSI_ROW_SAMPLES']:#x} != {offset:#x}")
    offset += 4 * LAYOUT["MSI_SAMPLE_WORDS_TOTAL"]
    check(offset == LAYOUT["MSI_ROW_SIZE"], "row layout does not fill MSI_ROW_SIZE")

    check(LAYOUT["MSI_SAMPLE_WORDS_TOTAL"] ==
          LAYOUT["MSI_SAMPLE_SLOTS"] * LAYOUT["MSI_SAMPLE_WORDS"],
          "sample geometry is inconsistent")
    check(LAYOUT["MSI_SAMPLE_SIZE"] == 4 * LAYOUT["MSI_SAMPLE_WORDS"],
          "sample block size is inconsistent")
    sample_offset = 0
    for name in NORMALIZE.SAMPLE_FIELDS:
        macro = "MSI_SAMPLE_" + name.upper()
        check(LAYOUT[macro] == sample_offset, f"sample field {name} misplaced")
        sample_offset += 4
    check(LAYOUT["MSI_ROW_COUNT"] == LAYOUT["MSI_ROW_KIND_COUNT"] * LAYOUT["MSI_REPEAT_COUNT"],
          "row count is not kinds times repetitions")
    check(LAYOUT["MSI_ROW_KIND_COUNT"] == LAYOUT["MSI_OP_CLASS_COUNT"] * LAYOUT["MSI_ORDER_COUNT"],
          "row kinds are not classes times orders")

    expected_rows_end = LAYOUT["MSI_REC_ROWS"] + LAYOUT["MSI_ROW_COUNT"] * LAYOUT["MSI_ROW_SIZE"]
    check(expected_rows_end == LAYOUT["MSI_REC_STRUCTURAL_CHECKSUM"],
          "record rows do not end at the checksum field")
    check(LAYOUT["MSI_REC_RECORD_SIZE"] == LAYOUT["MSI_REC_STRUCTURAL_CHECKSUM"] + 4,
          "record size field is misplaced")
    check(LAYOUT["MSI_REC_END_MAGIC"] == LAYOUT["MSI_REC_RECORD_SIZE"] + 4,
          "end magic field is misplaced")
    check(LAYOUT["MSI_REC_SIZE"] == LAYOUT["MSI_REC_END_MAGIC"] + 4,
          "record size constant is inconsistent")
    check(LAYOUT["MSI_REC_SIZE"] % LAYOUT["MSI_LINE_BYTES"] == 0,
          "record is not a whole number of cache lines")
    check(LAYOUT["MSI_REC_RESERVED"] + 4 * LAYOUT["MSI_REC_RESERVED_WORDS"] ==
          LAYOUT["MSI_REC_ROWS"], "reserved words do not run up to the rows")
    record_offset = LAYOUT["MSI_REC_MODULE_UID"]
    for name, macro, _ in NORMALIZE.RECORD_SCALARS:
        check(LAYOUT[macro] == record_offset, f"record scalar {name} misplaced")
        record_offset += 4
    check(record_offset == LAYOUT["MSI_REC_RESERVED"], "record scalars do not run up to reserved")

    for position, name in enumerate(NORMALIZE.SLOT_NAMES):
        check(LAYOUT["MSI_SLOT_" + name.upper()] == position, f"slot {name} index mismatch")
        check(LAYOUT["MSI_SLOT_BIT_" + name.upper()] == 1 << position, f"slot {name} bit mismatch")
    check(LAYOUT["MSI_SLOT_BITS_TWO_OPS"] == 0x01F, "two-op slot set is wrong")
    check(LAYOUT["MSI_SLOT_BITS_FOUR_OPS"] == 0x1FF, "four-op slot set is wrong")

    two = (LAYOUT["MSI_STAGE_ENTRY_SAMPLED"] | LAYOUT["MSI_STAGE_PRECONDITIONS_OK"] |
           LAYOUT["MSI_STAGE_OP1_DONE"] | LAYOUT["MSI_STAGE_OP1_SAMPLED"] |
           LAYOUT["MSI_STAGE_OP2_DONE"] | LAYOUT["MSI_STAGE_OP2_SAMPLED"] |
           LAYOUT["MSI_STAGE_RESTORED"] | LAYOUT["MSI_STAGE_RESTORED_SAMPLED"])
    four = two | (LAYOUT["MSI_STAGE_OP3_DONE"] | LAYOUT["MSI_STAGE_OP3_SAMPLED"] |
                  LAYOUT["MSI_STAGE_OP4_DONE"] | LAYOUT["MSI_STAGE_OP4_SAMPLED"])
    check(LAYOUT["MSI_STAGE_REQUIRED_TWO_OPS"] == two, "two-op required stage set is wrong")
    check(LAYOUT["MSI_STAGE_REQUIRED_FOUR_OPS"] == four, "four-op required stage set is wrong")
    check(LAYOUT["MSI_STAGE_ALL"] == four, "MSI_STAGE_ALL is not the union of the stage bits")
    check(LAYOUT["MSI_RECORD_END_MAGIC"] == int.from_bytes(b"MSI1", "little"),
          "end magic is not MSI1")


def test_row_plan_answers_the_question():
    plan = BUILD.ROW_PLAN
    check(len(plan) == LAYOUT["MSI_ROW_KIND_COUNT"], "the row plan has the wrong length")
    for entry in plan:
        check(entry["kind"] == entry["op_class"] * 2 + entry["sample_order"],
              f"kind {entry['kind']} is not class*2+order")
    classes = {entry["op_class"]: entry for entry in plan}
    mtic = classes[LAYOUT["MSI_OP_CLASS_MTIC_SUSPEND_RESTORE"]]["operations"]
    clear = classes[LAYOUT["MSI_OP_CLASS_MTC0_CLEAR_IE"]]["operations"]
    setop = classes[LAYOUT["MSI_OP_CLASS_MTIC_ZERO_MTC0_SET_IE"]]["operations"]
    check([op["op"] for op in mtic] == ["mtic", "mtic"], "class 0 is not mtic/mtic")
    check([op["written"] for op in mtic] == ["zero", "entry_latch"],
          "class 0 does not suspend then restore")
    check([op["op"] for op in clear] == ["mtc0_status", "mtc0_status"],
          "class 1 is not mtc0/mtc0")
    check([op["written"] for op in clear] == ["entry_status_ie_clear", "entry_status"],
          "class 1 does not clear IE then restore")
    check([op["op"] for op in setop] == ["mtic", "mtc0_status", "mtc0_status", "mtic"],
          "class 2 is not mtic/mtc0/mtc0/mtic")
    check([op["written"] for op in setop] ==
          ["zero", "latch0_status_ie_set", "latch0_status", "entry_latch"],
          "class 2 does not suspend, set IE, clear IE, restore")
    # Both sample orders appear for every class.
    for op_class in range(LAYOUT["MSI_OP_CLASS_COUNT"]):
        orders = {entry["sample_order"] for entry in plan if entry["op_class"] == op_class}
        check(orders == {0, 1}, f"class {op_class} lacks a sample order")
    check(BUILD.SAMPLE_COUNT == 38, f"sample count {BUILD.SAMPLE_COUNT} != 38")
    check(BUILD.MTIC_TOTAL == 8 and BUILD.MTC0_TOTAL == 8,
          "mtic/mtc0 totals are not the planned 8 and 8")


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
    check(manifest["record_size_bytes"] == LAYOUT["MSI_REC_SIZE"],
          "manifest record size does not match the layout header")
    check(manifest["row_size_bytes"] == LAYOUT["MSI_ROW_SIZE"],
          "manifest row size does not match the layout header")
    check(manifest["settle_nops"] == LAYOUT["MSI_SETTLE_NOPS"],
          "manifest settle nops does not match the layout header")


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
    leaf = result["leaf"]
    check(leaf["mtic"]["suspend_count"] == leaf["mtic"]["restore_count"] == 4,
          "mtic suspend/restore counts are not 4/4")
    check(leaf["mtc0"]["provenance_counts"] == {
        "status_read_back": 4, "status_read_back_ie_set": 2, "status_read_back_ie_clear": 2,
    }, f"mtc0 provenance counts are wrong: {leaf['mtc0']['provenance_counts']}")
    check(len(leaf["immediate_reads"]) == 16, "not every operation has an immediate read")
    check(len(leaf["settle_runs"]) == 16, "not every operation has a settle run")
    check(result["safety"]["mmio_accesses_anywhere"] == 0, "MMIO accesses are claimed")
    check(result["safety"]["cp0_writes"]["registers"] == ["Status"], "CP0 writes beyond Status")


def leaf_registers(words):
    registers = INSPECT._identify_registers(tuple(words))
    return words, registers


def hazard_nop_index(words):
    """The first nop of the 3-nop hazard run after the first 'mfc0 $v0,Cause'
    inside a sample block (safe to replace with any harmless instruction)."""
    cause = BUILD.SEQUENCE_WORDS["mfc0_v0_cause"][0]
    for index in range(2, len(words) - 4):
        if words[index] == cause and words[index + 1] == 0 and words[index + 2] == 0 \
                and words[index + 3] == 0:
            return index + 1
    raise AssertionError("no hazard nop run in the linked leaf")


def settle_run(words, operation_index):
    inspection = INSPECT.analyze_leaf_words(words)
    for run in inspection["settle_runs"]:
        if run["operation_index"] == operation_index:
            return run
    raise AssertionError("operation has no settle run")


def test_leaf_mutations_are_rejected():
    address, words = INSPECT.leaf_words(ELF)
    check(address != 0, "leaf address is zero")
    accepted = INSPECT.analyze_leaf_words(words)
    check(accepted["word_count"] == len(words), "leaf word count mismatch")

    _, registers = leaf_registers(words)
    row = registers["row_reg"]
    first_mtic = registers["mtic_indexes"][0]
    first_mtc0 = registers["mtc0_indexes"][0]
    nop = hazard_nop_index(words)
    run = settle_run(words, first_mtic)
    settle_last = run["settle_start"] + run["length"] - 1

    def mutate(pairs):
        copy = list(words)
        for index, value in pairs:
            copy[index] = value
        return copy

    def sw(base, rt, imm):
        return (0x2B << 26) | (base << 21) | (rt << 16) | (imm & 0xFFFF)

    def lw(base, rt, imm):
        return (0x23 << 26) | (base << 21) | (rt << 16) | (imm & 0xFFFF)

    # --- immediacy ------------------------------------------------------------
    expect_rejected(mutate([(first_mtic + 1, 0)]),
                    "a nop between mtic and its first read", "not an mfc0 Status or mfic")
    expect_rejected(mutate([(first_mtc0 + 1, 0)]),
                    "a nop between mtc0 and its first read", "not an mfc0 Status or mfic")
    expect_rejected(mutate([(first_mtic + 1, sw(row, 2, LAYOUT["MSI_ROW_ENTRY_CAUSE"]))]),
                    "a store between mtic and its first read", "not an mfc0 Status or mfic")

    # --- settle run ----------------------------------------------------------
    expect_rejected(mutate([(settle_last, 0x00200825)]),
                    "a non-nop inside the settle run", "are not all nops")
    expect_rejected(mutate([(run["settle_start"] - 1, 0)]),
                    "an extra nop before the settle run", "longer than")

    # --- CP0 writes ------------------------------------------------------------
    expect_rejected(mutate([(nop, BUILD.mtc0(2, BUILD.CP0_CAUSE))]),
                    "mtc0 Cause", "forbidden mtc0 of CP0 register 13")
    expect_rejected(mutate([(nop, BUILD.mtc0(2, BUILD.CP0_COUNT))]),
                    "mtc0 Count", "forbidden mtc0 of CP0 register 9")
    expect_rejected(mutate([(settle_last, BUILD.mtc0(2, BUILD.CP0_STATUS))]),
                    "mtc0 Status from an unpinned register", "unpinned instruction")
    expect_rejected(mutate([(settle_last, BUILD.mtc0(0, BUILD.CP0_STATUS))]),
                    "mtc0 Status from $zero", "mtc0 from $zero")
    expect_rejected(mutate([(nop, 0x42000018)]), "eret", "forbidden COP0 operation")
    expect_rejected(mutate([(nop, BUILD.mfc0(2, 15))]), "mfc0 of PRId", "mfc0 of CP0 register 15")

    # --- MTIC operand -----------------------------------------------------------
    expect_rejected(mutate([(settle_last, BUILD.mtic(24))]),
                    "mtic from an unpinned register", "only $zero or the entry latch")
    expect_rejected(mutate([(settle_last, BUILD.mtic(0))]),
                    "an unbalanced extra mtic suspend", "MTIC suspends but")

    # --- memory and addresses ----------------------------------------------------
    expect_rejected(mutate([(nop, (0x0F << 26) | (2 << 16) | 0xBDE0)]),
                    "lui of an MMIO base", "lui of a kernel or MMIO address")
    expect_rejected(mutate([(nop, (0x0F << 26) | (2 << 16) | 0x8800)]),
                    "lui of a kernel address", "lui of a kernel or MMIO address")
    expect_rejected(mutate([(nop, sw(9, 2, 0))]),
                    "store through an unpinned base", "unpinned base")
    expect_rejected(mutate([(nop, lw(row, 2, LAYOUT["MSI_ROW_SIZE"]))]),
                    "row load past the row", "out-of-range offset")
    expect_rejected(mutate([(nop, sw(row, 2, 2))]),
                    "misaligned row store", "out-of-range offset")
    expect_rejected(mutate([(nop, (0x2F << 26) | (row << 21) | (0x18 << 16))]),
                    "CACHE operation", "forbidden CACHE")
    expect_rejected(mutate([(nop, (0x30 << 26) | (row << 21) | (2 << 16))]),
                    "LL", "forbidden LL")
    expect_rejected(mutate([(nop, (0x38 << 26) | (row << 21) | (2 << 16))]),
                    "SC", "forbidden SC")

    # --- control flow -------------------------------------------------------------
    expect_rejected(mutate([(nop, 0x0000000C)]), "syscall", "forbidden SYSCALL/BREAK")
    expect_rejected(mutate([(nop, 0x0000000D)]), "break", "forbidden SYSCALL/BREAK")
    expect_rejected(mutate([(nop, (0x03 << 26) | 0x1000)]), "jal", "forbidden opcode 0x03")
    expect_rejected(mutate([(nop, 0x0040F809)]), "jalr", "forbidden JALR")
    expect_rejected(mutate([(1, 0x00000000)]), "missing row-pointer prologue", "leaf word 1")
    expect_rejected(mutate([(len(words) - 1, 0x00200825)]),
                    "non-nop return delay slot", "delay slot is not a nop")

    # --- pinned word table -----------------------------------------------------------
    config = BUILD.SEQUENCE_WORDS["mfc0_v1_config"][0]
    config_index = words.index(config)
    expect_rejected(mutate([(config_index, BUILD.mfc0(3, BUILD.CP0_COUNT))]),
                    "mfc0 Config replaced by mfc0 Count", "mfc0_v1_config")

    # --- negative control -----------------------------------------------------------
    expect_accepted(mutate([(nop, 0x00200825)]),
                    "a harmless ALU instruction in a hazard nop slot")


class FakeSection:
    def __init__(self, address, data):
        self.address = address
        self.data = data


class FakeImage:
    def __init__(self, words, address=0x88000000):
        self.sections = {".text": FakeSection(address, struct.pack(f"<{len(words)}I", *words))}


def test_module_wide_scans_are_not_vacuous():
    leaf_words = [0x00000000] * 8
    base = 0x88000000

    def expect_module_rejected(words, message, fragment, checker):
        CHECKS[0] += 1
        try:
            checker(FakeImage(words, base))
        except INSPECT.InspectionError as error:
            if fragment not in str(error):
                FAILURES.append(f"{message}: expected {fragment!r}, got {error}")
            return
        FAILURES.append(f"{message}: accepted")

    mmio = lambda image: INSPECT.validate_module_mmio_surface(image, "fake:")
    surface = lambda image: INSPECT.validate_module_instruction_surface(
        image, "fake:", base, 4 * len(leaf_words))

    expect_module_rejected(leaf_words + [(0x0F << 26) | (2 << 16) | 0xBC30],
                           "module-wide lui of INTC", "materializes MMIO base", mmio)
    expect_module_rejected(leaf_words + [(0x0F << 26) | (2 << 16) | 0xBDE0],
                           "module-wide lui of KIRK", "materializes MMIO base", mmio)
    expect_module_rejected(leaf_words + [BUILD.mtc0(2, BUILD.CP0_STATUS)],
                           "mtc0 outside the leaf", "mtc0 outside the reviewed leaf", surface)
    expect_module_rejected(leaf_words + [BUILD.mtic(2)],
                           "mtic outside the leaf", "mtic outside the reviewed leaf", surface)
    expect_module_rejected(leaf_words + [(0x30 << 26) | (8 << 21) | (2 << 16)],
                           "LL anywhere", "forbidden LL/SC", surface)
    expect_module_rejected(leaf_words + [0x42000018],
                           "eret anywhere", "CO-space", surface)


def test_prx_carries_the_same_leaf():
    address, words = INSPECT.leaf_words(ELF)
    prx = INSPECT.BASE.parse_elf(PRX)
    leaf_bytes = b"".join(word.to_bytes(4, "little") for word in words)
    check(prx.sections[".text"].data.count(leaf_bytes) == 1,
          "the PRX text does not carry the linked leaf exactly once")
    check(address != 0, "ELF leaf address is zero")


# ------------------------------------------------------------ normalizer ----

def put_u32(buffer, offset, value):
    struct.pack_into("<I", buffer, offset, value & 0xFFFFFFFF)


def get_u32(buffer, offset):
    return struct.unpack_from("<I", buffer, offset)[0]


def row_offset(index, macro):
    return LAYOUT["MSI_REC_ROWS"] + index * LAYOUT["MSI_ROW_SIZE"] + LAYOUT[macro]


def put_row_u32(buffer, index, macro, value):
    put_u32(buffer, row_offset(index, macro), value)


def get_row_u32(buffer, index, macro):
    return get_u32(buffer, row_offset(index, macro))


def sample_offset(index, slot):
    return row_offset(index, "MSI_ROW_SAMPLES") + slot * LAYOUT["MSI_SAMPLE_SIZE"]


def put_sample(buffer, index, slot, status, mfic, cause, count, order=0,
               status_b=None, mfic_b=None):
    base = sample_offset(index, slot)
    status_b = status if status_b is None else status_b
    mfic_b = mfic if mfic_b is None else mfic_b
    del order  # the word layout is order-independent; the order is a row input
    for position, value in enumerate((status, mfic, status_b, mfic_b, cause, count, 0, 0)):
        put_u32(buffer, base + 4 * position, value)
    macro = "MSI_SLOT_BIT_" + NORMALIZE.SLOT_NAMES[slot].upper()
    mask = get_row_u32(buffer, index, "MSI_ROW_SAMPLE_VALID_MASK") | LAYOUT[macro]
    put_row_u32(buffer, index, "MSI_ROW_SAMPLE_VALID_MASK", mask)


def put_sample_field(buffer, index, slot, position, value):
    put_u32(buffer, sample_offset(index, slot) + 4 * position, value)


def model_states(op_class, coupled):
    """(latch/mfic, status) after entry and after each operation, plus the
    latch0 Status and the written values, under one hardware model."""
    entry_status = STATUS_BASE | IE
    if op_class == LAYOUT["MSI_OP_CLASS_MTIC_SUSPEND_RESTORE"]:
        if coupled:
            states = [(1, entry_status), (0, STATUS_BASE), (1, entry_status)]
        else:
            states = [(1, entry_status), (0, entry_status), (1, entry_status)]
        written = [0, 1, 0, 0]
        latch0 = 0
    elif op_class == LAYOUT["MSI_OP_CLASS_MTC0_CLEAR_IE"]:
        if coupled:
            states = [(1, entry_status), (0, STATUS_BASE), (1, entry_status)]
        else:
            states = [(1, entry_status), (1, STATUS_BASE), (1, entry_status)]
        written = [STATUS_BASE, entry_status, 0, 0]
        latch0 = 0
    else:
        if coupled:
            latch0 = STATUS_BASE
            states = [(1, entry_status), (0, STATUS_BASE), (1, STATUS_BASE | IE),
                      (0, STATUS_BASE), (1, entry_status)]
        else:
            latch0 = entry_status
            states = [(1, entry_status), (0, entry_status), (0, entry_status),
                      (0, entry_status), (1, entry_status)]
        written = [0, latch0 | IE, latch0, 1]
    return entry_status, states, written, latch0


def build_golden_row(buffer, index, coupled=True, cause=0x00000000):
    kind = index % LAYOUT["MSI_ROW_KIND_COUNT"]
    plan = BUILD.ROW_PLAN[kind]
    op_class = plan["op_class"]
    order = plan["sample_order"]
    entry_status, states, written, latch0 = model_states(op_class, coupled)
    base_count = 0x00100000 + index * 0x1000

    put_row_u32(buffer, index, "MSI_ROW_ROW_INDEX", index)
    put_row_u32(buffer, index, "MSI_ROW_ROW_KIND", kind)
    put_row_u32(buffer, index, "MSI_ROW_REPETITION", index // LAYOUT["MSI_ROW_KIND_COUNT"])
    put_row_u32(buffer, index, "MSI_ROW_OP_CLASS", op_class)
    put_row_u32(buffer, index, "MSI_ROW_SAMPLE_ORDER", order)
    put_row_u32(buffer, index, "MSI_ROW_EXPECTED_ENTRY_LATCH", LAYOUT["MSI_EXPECTED_ENTRY_LATCH"])
    put_row_u32(buffer, index, "MSI_ROW_SETTLE_NOPS", LAYOUT["MSI_SETTLE_NOPS"])
    put_row_u32(buffer, index, "MSI_ROW_INPUT_RESERVED", 0)

    put_row_u32(buffer, index, "MSI_ROW_ENTRY_LATCH", 1)
    put_row_u32(buffer, index, "MSI_ROW_ENTRY_STATUS", entry_status)
    put_row_u32(buffer, index, "MSI_ROW_ENTRY_CAUSE", cause)
    put_row_u32(buffer, index, "MSI_ROW_ENTRY_CONFIG", 0x00000480)
    put_row_u32(buffer, index, "MSI_ROW_LATCH0_STATUS", latch0)
    for position in range(4):
        put_row_u32(buffer, index, f"MSI_ROW_OP{position + 1}_WRITTEN", written[position])
    put_row_u32(buffer, index, "MSI_ROW_RESTORED_LATCH", 1)
    put_row_u32(buffer, index, "MSI_ROW_RESTORED_STATUS", entry_status)
    put_row_u32(buffer, index, "MSI_ROW_RESTORED_CAUSE", cause)
    put_row_u32(buffer, index, "MSI_ROW_STAGE_FLAGS", plan["required_stage_flags"])
    observation = LAYOUT["MSI_OBS_ENTRY_IE_SET"]
    if latch0 & IE:
        observation |= LAYOUT["MSI_OBS_LATCH0_IE_SET"]
    put_row_u32(buffer, index, "MSI_ROW_OBSERVATION_FLAGS", observation)
    put_row_u32(buffer, index, "MSI_ROW_FATAL_STAGE", LAYOUT["MSI_FATAL_NONE"])
    put_row_u32(buffer, index, "MSI_ROW_SAMPLE_VALID_MASK", 0)
    put_row_u32(buffer, index, "MSI_ROW_HOST_LEAF_CALLED", 1)
    put_row_u32(buffer, index, "MSI_ROW_HOST_RESTORE_OK", 1)

    slot = LAYOUT["MSI_SLOT_ENTRY"]
    mfic, status = states[0]
    put_sample(buffer, index, slot, status, mfic, cause, base_count)
    for position, (mfic, status) in enumerate(states[1:], start=1):
        immediate = LAYOUT[f"MSI_SLOT_OP{position}_IMMEDIATE"]
        settled = LAYOUT[f"MSI_SLOT_OP{position}_SETTLED"]
        put_sample(buffer, index, immediate, status, mfic, cause, base_count + 0x40 * position)
        put_sample(buffer, index, settled, status, mfic, cause, base_count + 0x40 * position + 0x20)


def build_golden_record(manifest, coupled=True):
    buffer = bytearray(LAYOUT["MSI_REC_SIZE"])
    buffer[0:8] = BUILD.RECORD_MAGIC
    put_u32(buffer, LAYOUT["MSI_REC_SCHEMA_VERSION"], BUILD.SCHEMA_VERSION)
    put_u32(buffer, LAYOUT["MSI_REC_PAYLOAD_VERSION"], BUILD.PAYLOAD_VERSION_NUMBER)
    for key, macro in (
        ("source_bundle_sha256", "MSI_REC_SOURCE_BUNDLE_SHA256"),
        ("sequence_words_sha256", "MSI_REC_SEQUENCE_WORDS_SHA256"),
        ("trace_profile_sha256", "MSI_REC_TRACE_PROFILE_SHA256"),
    ):
        digest = manifest[key].encode("ascii")
        buffer[LAYOUT[macro]:LAYOUT[macro] + 64] = digest

    scalars = {
        "MSI_REC_MODULE_UID": 0x04083F55,
        "MSI_REC_RECORD_ADDRESS": 0x88100000,
        "MSI_REC_LEAF_START": 0x88000644,
        "MSI_REC_LEAF_END": 0x88001F34,
        "MSI_REC_ROW_COUNT": LAYOUT["MSI_ROW_COUNT"],
        "MSI_REC_ROW_SIZE": LAYOUT["MSI_ROW_SIZE"],
        "MSI_REC_REPEAT_COUNT": LAYOUT["MSI_REPEAT_COUNT"],
        "MSI_REC_COMPLETED_ROWS": LAYOUT["MSI_ROW_COUNT"],
        "MSI_REC_FATAL_STAGE": 0,
        "MSI_REC_FATAL_ROW": 0,
        "MSI_REC_RESTORE_FAILED": 0,
        "MSI_REC_HOST_IO_SKIPPED": 0,
        "MSI_REC_OUTPUT_OPEN_ATTEMPTED": 1,
        "MSI_REC_OUTPUT_OPEN_RESULT": 17,
        "MSI_REC_UNLOAD_PERMITTED": 1,
        "MSI_REC_EXPECTED_ENTRY_LATCH": LAYOUT["MSI_EXPECTED_ENTRY_LATCH"],
        "MSI_REC_SETTLE_NOPS": LAYOUT["MSI_SETTLE_NOPS"],
    }
    for macro, value in scalars.items():
        put_u32(buffer, LAYOUT[macro], value)

    for index in range(LAYOUT["MSI_ROW_COUNT"]):
        build_golden_row(buffer, index, coupled=coupled)

    put_u32(buffer, LAYOUT["MSI_REC_RECORD_SIZE"], LAYOUT["MSI_REC_SIZE"])
    put_u32(buffer, LAYOUT["MSI_REC_END_MAGIC"], BUILD.END_MAGIC)
    reseal(buffer)
    return buffer


def reseal(buffer):
    put_u32(buffer, LAYOUT["MSI_REC_STRUCTURAL_CHECKSUM"], 0)
    put_u32(buffer, LAYOUT["MSI_REC_STRUCTURAL_CHECKSUM"], NORMALIZE.checksum(bytes(buffer)))
    return buffer


def test_golden_records_qualify(manifest, coupled_golden, decoupled_golden):
    result = NORMALIZE.parse_record(bytes(coupled_golden), manifest)
    check(result["classification_claimed"] is True,
          f"coupled golden did not qualify: {result['anomalies']} {result['identity_errors']}")
    check(result["classification"] == NORMALIZE.CLASSIFICATION, "unexpected classification")
    check(result["anomalies"] == [], f"unexpected anomalies {result['anomalies']}")
    check(all(result["hypotheses"].values()), "a hypothesis did not hold on the coupled golden")
    check(result["raw_hex"] == bytes(coupled_golden).hex(), "raw bytes were not preserved")
    check(result["repetition_disagreements"] == [], "the golden repetitions disagree")
    check(result["findings"]["coupling_model"] == "status_ie_is_the_interrupt_latch",
          f"coupled model misreported: {result['findings']['coupling_model']}")
    check(result["findings"]["q2a_mtic_writes_status_ie"]["verdict"] == "mtic_writes_status_ie",
          "q2a verdict wrong on the coupled golden")
    check(result["findings"]["q2b_mtc0_clear_ie_visible_in_mfic"]["verdict"]
          == "mtc0_status_ie_drives_mfic", "q2b verdict wrong on the coupled golden")
    check(result["findings"]["q2c_mtc0_set_ie_under_suspended_latch"]["verdict"]
          == "mtc0_status_ie_drives_mfic_under_suspended_latch",
          "q2c verdict wrong on the coupled golden")
    check(result["findings"]["ordering"]["all_order_independent"] is True,
          "ordering finding wrong on the coupled golden")
    check(result["findings"]["timing"]["all_immediate_equal_settled"] is True,
          "timing finding wrong on the coupled golden")

    # The opposite answer must qualify just as well.
    other = NORMALIZE.parse_record(bytes(decoupled_golden), manifest)
    check(other["classification_claimed"] is True,
          f"decoupled golden did not qualify: {other['anomalies']} {other['identity_errors']}")
    check(other["findings"]["coupling_model"] == "status_ie_and_interrupt_latch_are_independent",
          f"decoupled model misreported: {other['findings']['coupling_model']}")
    check(other["findings"]["q2a_mtic_writes_status_ie"]["verdict"]
          == "mtic_leaves_status_ie_unchanged", "q2a verdict wrong on the decoupled golden")
    check(other["findings"]["q2b_mtc0_clear_ie_visible_in_mfic"]["verdict"]
          == "mfic_independent_of_mtc0_status_ie", "q2b verdict wrong on the decoupled golden")
    check(other["findings"]["q2c_mtc0_set_ie_under_suspended_latch"]["verdict"]
          == "mfic_stays_zero_despite_mtc0_status_ie_set",
          "q2c verdict wrong on the decoupled golden")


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
    return result


def test_hypothesis_failures(manifest, golden):
    def break_entry_latch(buffer):
        put_row_u32(buffer, 0, "MSI_ROW_ENTRY_LATCH", 0)
    expect_anomaly(manifest, golden, break_entry_latch,
                   "row0.entry_preconditions_not_met", "entry latch 0")

    def break_exl(buffer):
        put_row_u32(buffer, 1, "MSI_ROW_ENTRY_STATUS", STATUS_BASE | IE | 0x2)
        put_row_u32(buffer, 1, "MSI_ROW_RESTORED_STATUS", STATUS_BASE | IE | 0x2)
    expect_anomaly(manifest, golden, break_exl,
                   "row1.entry_preconditions_not_met", "EXL set at entry")

    def break_stage(buffer):
        stage = get_row_u32(buffer, 2, "MSI_ROW_STAGE_FLAGS") & ~LAYOUT["MSI_STAGE_OP2_SAMPLED"]
        put_row_u32(buffer, 2, "MSI_ROW_STAGE_FLAGS", stage)
    result = expect_anomaly(manifest, golden, break_stage,
                            "row2.required_stages_not_reached", "missing stage")
    check("row2.written_values_do_not_match_plan" in result["anomalies"],
          "a missing op stage should also fail the plan check")

    def break_slot(buffer):
        mask = get_row_u32(buffer, 4, "MSI_ROW_SAMPLE_VALID_MASK") & ~LAYOUT["MSI_SLOT_BIT_OP3_SETTLED"]
        put_row_u32(buffer, 4, "MSI_ROW_SAMPLE_VALID_MASK", mask)
    result = expect_anomaly(manifest, golden, break_slot,
                            "row4.required_stages_not_reached", "missing required slot")
    check("row4.untaken_slots_not_zero" in result["anomalies"],
          "an untaken slot with data must also be flagged")

    def break_fatal(buffer):
        put_row_u32(buffer, 3, "MSI_ROW_FATAL_STAGE", LAYOUT["MSI_FATAL_ENTRY_LATCH"])
    expect_anomaly(manifest, golden, break_fatal,
                   "row3.required_stages_not_reached", "row fatal stage")

    def break_written(buffer):
        put_row_u32(buffer, 2, "MSI_ROW_OP1_WRITTEN", STATUS_BASE | IE)
    expect_anomaly(manifest, golden, break_written,
                   "row2.written_values_do_not_match_plan", "clear row wrote IE set")

    def break_written_set(buffer):
        put_row_u32(buffer, 5, "MSI_ROW_OP2_WRITTEN", 0x00088400 | IE)
    expect_anomaly(manifest, golden, break_written_set,
                   "row5.written_values_do_not_match_plan", "set row wrote a foreign Status")

    def break_latch0_on_two_op_row(buffer):
        put_row_u32(buffer, 0, "MSI_ROW_LATCH0_STATUS", STATUS_BASE)
    expect_anomaly(manifest, golden, break_latch0_on_two_op_row,
                   "row0.written_values_do_not_match_plan", "latch0 on a two-op row")

    def break_restored_latch(buffer):
        put_row_u32(buffer, 6, "MSI_ROW_RESTORED_LATCH", 0)
    expect_anomaly(manifest, golden, break_restored_latch,
                   "row6.latch_or_status_not_restored", "restored latch")

    def break_restored_status(buffer):
        put_row_u32(buffer, 7, "MSI_ROW_RESTORED_STATUS", STATUS_BASE)
    expect_anomaly(manifest, golden, break_restored_status,
                   "row7.latch_or_status_not_restored", "restored status")

    def break_host_restore(buffer):
        put_row_u32(buffer, 8, "MSI_ROW_HOST_RESTORE_OK", 0)
    expect_anomaly(manifest, golden, break_host_restore,
                   "row8.latch_or_status_not_restored", "host restore flag")

    def break_untaken(buffer):
        put_sample_field(buffer, 0, LAYOUT["MSI_SLOT_OP3_IMMEDIATE"], 1, 1)
    expect_anomaly(manifest, golden, break_untaken,
                   "row0.untaken_slots_not_zero", "data in an untaken slot")

    def break_reserved_sample_word(buffer):
        put_sample_field(buffer, 0, LAYOUT["MSI_SLOT_ENTRY"], 6, 1)
    expect_anomaly(manifest, golden, break_reserved_sample_word,
                   "row0.untaken_slots_not_zero", "reserved sample word")

    def gate_out_set_row(buffer):
        obs = get_row_u32(buffer, 4, "MSI_ROW_OBSERVATION_FLAGS") | LAYOUT["MSI_OBS_PENDING_IP_AT_SET"]
        put_row_u32(buffer, 4, "MSI_ROW_OBSERVATION_FLAGS", obs)
    expect_anomaly(manifest, golden, gate_out_set_row,
                   "row4.mtc0_set_row_skipped_on_pending_ip", "set row gated out")

    def break_repetition(buffer):
        put_sample_field(buffer, 6, LAYOUT["MSI_SLOT_OP1_SETTLED"], 1, 1)
    expect_anomaly(manifest, golden, break_repetition,
                   "record.repetitions_disagree", "repetitions disagree")

    def break_completed(buffer):
        put_u32(buffer, LAYOUT["MSI_REC_COMPLETED_ROWS"], LAYOUT["MSI_ROW_COUNT"] - 1)
    expect_anomaly(manifest, golden, break_completed,
                   "record.completed_rows_less_than_row_count", "incomplete rows")

    def break_unload(buffer):
        put_u32(buffer, LAYOUT["MSI_REC_UNLOAD_PERMITTED"], 0)
    expect_anomaly(manifest, golden, break_unload, "record.unload_not_permitted", "unload refused")

    def break_record_fatal(buffer):
        put_u32(buffer, LAYOUT["MSI_REC_FATAL_STAGE"], LAYOUT["MSI_HOST_FATAL_RESTORE"])
    expect_anomaly(manifest, golden, break_record_fatal,
                   "record.fatal_stage_nonzero", "record fatal stage")

    def break_settle(buffer):
        put_u32(buffer, LAYOUT["MSI_REC_SETTLE_NOPS"], 4)
    expect_anomaly(manifest, golden, break_settle, "record.settle_nops_mismatch", "settle nops")

    def break_row_kind(buffer):
        put_row_u32(buffer, 1, "MSI_ROW_ROW_KIND", 0)
    expect_anomaly(manifest, golden, break_row_kind, "row1.row_kind_mismatch", "row kind")


def test_reported_only_hypotheses_do_not_block(manifest, golden):
    # Immediate read differs from settled: the answer "the change is not
    # instruction-visible at zero distance" is a finding, not a failure.
    buffer = bytearray(golden)
    slot = LAYOUT["MSI_SLOT_OP1_IMMEDIATE"]
    for index in (0, 6):  # both repetitions of kind 0, so the repetitions still agree
        put_sample_field(buffer, index, slot, 0, STATUS_BASE | IE)  # status_a still 1 after mtic 0
        put_sample_field(buffer, index, slot, 2, STATUS_BASE | IE)  # status_b as well
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check(result["classification_claimed"] is True,
          f"a lagging immediate read blocked the claim: {result['anomalies']}")
    check(result["hypotheses"]["h9_immediate_equals_settled"] is False,
          "the lagging immediate read was not reported")
    check(result["hypothesis_gates_the_claim"]["h9_immediate_equals_settled"] is False,
          "h9 is marked as gating")
    check(result["findings"]["timing"]["all_immediate_equal_settled"] is False,
          "timing finding did not see the lag")

    # The same lag in only ONE repetition is a reproducibility failure and
    # that one IS gating.
    buffer = bytearray(golden)
    put_sample_field(buffer, 0, slot, 0, STATUS_BASE | IE)
    put_sample_field(buffer, 0, slot, 2, STATUS_BASE | IE)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check("record.repetitions_disagree" in result["anomalies"],
          "a one-repetition lag was not flagged as a repetition disagreement")
    check(result["classification_claimed"] is False,
          "a one-repetition lag did not block the claim")

    # Intra-sample drift: status_a and status_b differ.
    buffer = bytearray(golden)
    for index in (0, 6):
        put_sample_field(buffer, index, slot, 0, STATUS_BASE | IE)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check(result["classification_claimed"] is True,
          f"intra-sample drift blocked the claim: {result['anomalies']}")
    check(result["hypotheses"]["h8_no_intra_sample_drift"] is False, "drift was not reported")
    check(result["findings"]["timing"]["any_intra_sample_drift"] is True,
          "timing finding did not see the drift")

    # An interrupt taken mid-row shows in Cause.IP; reported, not gating.
    buffer = bytearray(golden)
    put_sample_field(buffer, 2, LAYOUT["MSI_SLOT_OP1_SETTLED"], 4, 0x00008000)
    put_sample_field(buffer, 8, LAYOUT["MSI_SLOT_OP1_SETTLED"], 4, 0x00008000)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check(result["classification_claimed"] is True,
          f"a Cause.IP change blocked the claim: {result['anomalies']}")
    check(result["hypotheses"]["h10_no_interrupt_taken_mid_row"] is False,
          "the Cause.IP change was not reported")


def test_order_dependence_is_a_finding(manifest, golden):
    """If the Status-first rows read a different immediate value from the
    MFIC-first rows, the ordering finding says so and the claim still holds
    (both repetitions of each kind agree with each other)."""
    buffer = bytearray(golden)
    slot = LAYOUT["MSI_SLOT_OP1_IMMEDIATE"]
    for index in (0, 6):  # kind 0: mtic / status_first, both repetitions
        put_sample_field(buffer, index, slot, 0, STATUS_BASE | IE)
        put_sample_field(buffer, index, slot, 2, STATUS_BASE | IE)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check(result["classification_claimed"] is True,
          f"order dependence blocked the claim: {result['anomalies']}")
    check(result["findings"]["ordering"]["all_order_independent"] is False,
          "order dependence was not reported")
    entry = [op for op in result["findings"]["ordering"]["operations"]
             if op["op_class"] == "mtic_suspend_restore" and op["operation"] == "op1"][0]
    check(entry["order_independent"] is False, "the affected operation is not flagged")
    check(entry["immediate_first_pair_by_order"]["status_first"]["status_ie"] == [1],
          "status-first immediate value not reported")
    check(entry["immediate_first_pair_by_order"]["mfic_first"]["status_ie"] == [0],
          "mfic-first immediate value not reported")


def test_partial_coupling_is_named(manifest, golden):
    """MTIC writes Status.IE but mtc0 Status.IE is invisible to MFIC: the
    coupling model must say 'partial', never pick a side."""
    buffer = bytearray(golden)
    clear_kinds = (LAYOUT["MSI_ROW_KIND_MTC0_CLEAR_STATUS_FIRST"],
                   LAYOUT["MSI_ROW_KIND_MTC0_CLEAR_MFIC_FIRST"])
    for index in range(LAYOUT["MSI_ROW_COUNT"]):
        if index % LAYOUT["MSI_ROW_KIND_COUNT"] not in clear_kinds:
            continue
        for slot in (LAYOUT["MSI_SLOT_OP1_IMMEDIATE"], LAYOUT["MSI_SLOT_OP1_SETTLED"]):
            put_sample_field(buffer, index, slot, 1, 1)
            put_sample_field(buffer, index, slot, 3, 1)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check(result["classification_claimed"] is True,
          f"partial coupling blocked the claim: {result['anomalies']}")
    check(result["findings"]["coupling_model"] == "partially_coupled_see_per_class_verdicts",
          f"partial coupling misnamed: {result['findings']['coupling_model']}")
    check(result["findings"]["q2b_mtc0_clear_ie_visible_in_mfic"]["verdict"]
          == "mfic_independent_of_mtc0_status_ie", "q2b verdict wrong under partial coupling")


def test_findings_survive_a_blocked_claim(manifest, golden):
    buffer = bytearray(golden)
    put_u32(buffer, LAYOUT["MSI_REC_UNLOAD_PERMITTED"], 0)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check(result["classification_claimed"] is False, "an unload refusal did not block the claim")
    check(result["findings"]["coupling_model"] == "status_ie_is_the_interrupt_latch",
          "findings were not derived for a blocked claim")
    check(result["findings"]["q2a_mtic_writes_status_ie"]["rows_valid"] is True,
          "row validity is not independent of record-level anomalies")

    buffer = bytearray(golden)
    put_row_u32(buffer, 0, "MSI_ROW_RESTORED_LATCH", 0)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check(result["findings"]["q2a_mtic_writes_status_ie"]["rows_valid"] is False,
          "an invalid row still counted as valid evidence")
    check(result["findings"]["q2b_mtc0_clear_ie_visible_in_mfic"]["rows_valid"] is True,
          "an invalid row in one class invalidated another class")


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
    corrupt[LAYOUT["MSI_REC_ROWS"] + 8] ^= 0xFF
    expect_envelope(corrupt, "corrupted row byte", "structural checksum mismatch")

    altered = bytearray(golden)
    put_u32(altered, LAYOUT["MSI_REC_STRUCTURAL_CHECKSUM"],
            get_u32(altered, LAYOUT["MSI_REC_STRUCTURAL_CHECKSUM"]) ^ 1)
    expect_envelope(altered, "altered checksum", "structural checksum mismatch")

    bad_magic = bytearray(golden)
    bad_magic[0:8] = b"PSPKAI03"
    reseal(bad_magic)
    expect_envelope(bad_magic, "another probe's magic", "record magic mismatch")

    bad_end = bytearray(golden)
    put_u32(bad_end, LAYOUT["MSI_REC_END_MAGIC"], 0)
    reseal(bad_end)
    expect_envelope(bad_end, "bad end magic", "end magic mismatch")

    bad_size = bytearray(golden)
    put_u32(bad_size, LAYOUT["MSI_REC_RECORD_SIZE"], LAYOUT["MSI_REC_SIZE"] - 4)
    reseal(bad_size)
    expect_envelope(bad_size, "bad embedded size", "embedded record size mismatch")

    reserved = bytearray(golden)
    put_u32(reserved, LAYOUT["MSI_REC_RESERVED"], 1)
    reseal(reserved)
    expect_envelope(reserved, "nonzero reserved word", "reserved record fields are nonzero")

    version = bytearray(golden)
    put_u32(version, LAYOUT["MSI_REC_PAYLOAD_VERSION"], 2)
    reseal(version)
    expect_envelope(version, "wrong payload version", "payload version mismatch")


def test_manifest_identity_blocks_the_claim(manifest, golden):
    mismatched = dict(manifest)
    mismatched["source_bundle_sha256"] = "0" * 64
    result = NORMALIZE.parse_record(bytes(golden), mismatched)
    check(result["identity_errors"] != [], "a manifest mismatch produced no identity error")
    check(result["classification_claimed"] is False, "a manifest mismatch did not block the claim")

    missing = NORMALIZE.parse_record(bytes(golden), None)
    check(missing["classification_claimed"] is False, "a missing manifest did not block the claim")
    check(missing["anomalies"] == [], "a missing manifest should not invent anomalies")

    forged = bytearray(golden)
    forged[LAYOUT["MSI_REC_SEQUENCE_WORDS_SHA256"]] = ord("0") if forged[
        LAYOUT["MSI_REC_SEQUENCE_WORDS_SHA256"]] != ord("0") else ord("1")
    reseal(forged)
    result = NORMALIZE.parse_record(bytes(forged), manifest)
    check("embedded sequence digest does not match this source tree" in result["identity_errors"],
          "a forged embedded sequence digest was not detected")
    check(result["classification_claimed"] is False,
          "a forged embedded digest did not block the claim")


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
            [sys.executable, str(HERE / "normalize_mtic_status_ie_probe.py"), str(raw_path),
             "--manifest", str(manifest_path), "--output", str(good_output)],
            capture_output=True, text=True, check=False,
        )
        check(result.returncode == 0, f"normalizer CLI failed: {result.stderr}")
        if good_output.exists():
            payload = json.loads(good_output.read_text(encoding="utf-8"))
            check(payload["classification_claimed"] is True, "CLI run did not qualify")

        alias_result = subprocess.run(
            [sys.executable, str(HERE / "normalize_mtic_status_ie_probe.py"), str(raw_path),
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
    coupled = build_golden_record(manifest, coupled=True)
    decoupled = build_golden_record(manifest, coupled=False)

    test_layout_is_self_consistent()
    test_row_plan_answers_the_question()
    test_build_id_header_matches_sources()
    test_inspector_accepts_the_linked_payload()
    test_leaf_mutations_are_rejected()
    test_module_wide_scans_are_not_vacuous()
    test_prx_carries_the_same_leaf()
    test_golden_records_qualify(manifest, coupled, decoupled)
    test_hypothesis_failures(manifest, coupled)
    test_reported_only_hypotheses_do_not_block(manifest, coupled)
    test_order_dependence_is_a_finding(manifest, coupled)
    test_partial_coupling_is_named(manifest, coupled)
    test_findings_survive_a_blocked_claim(manifest, coupled)
    test_structural_failures(coupled)
    test_manifest_identity_blocks_the_claim(manifest, coupled)
    test_output_alias_is_rejected(coupled, MANIFEST)

    if FAILURES:
        for failure in FAILURES:
            print(f"FAIL {failure}", file=sys.stderr)
        print(f"{len(FAILURES)} of {CHECKS[0]} checks failed", file=sys.stderr)
        return 1
    print(f"mtic status ie probe: {CHECKS[0]} checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
