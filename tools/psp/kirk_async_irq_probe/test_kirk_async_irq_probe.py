#!/usr/bin/env python3
"""Tests for the KIRK asynchronous-IRQ probe package.

The inspector tests run against the REAL linked ELF and PRX and mutate the
REAL leaf instruction words; nothing here re-derives the payload from source
text or from generated metadata.  The normalizer tests build a golden record
from the shared layout header, then break one hypothesis at a time, and then
check that the Q1/Q7/Q8 findings are derived correctly from synthetic rows -
including rows whose answer is the opposite of the expected one, because a
surprising hardware answer must never be reported as a failure.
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


BUILD = load_module("kai_build_id_test", HERE / "generate_build_id.py")
INSPECT = load_module("kai_inspect_test", HERE / "inspect_kirk_async_irq_probe.py")
NORMALIZE = load_module("kai_normalize_test", HERE / "normalize_kirk_async_irq_probe.py")

LAYOUT = BUILD.LAYOUT
ELF = HERE / "psprecomp_kirk_async_irq.elf"
PRX = HERE / "psprecomp_kirk_async_irq.prx"
MANIFEST = HERE / "psprecomp_kirk_async_irq.manifest.json"
PROFILE = (HERE / ".." / ".." / ".." / "docs" / "hardware-results" /
           "PSP-1000-660ME-20260728.profile.json").resolve()

IRQ_BIT = LAYOUT["KAI_KIRK_IRQ_BIT"]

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
        macro = "KAI_ROW_" + name.upper()
        check(LAYOUT[macro] == offset,
              f"row scalar {name} offset {LAYOUT[macro]:#x} != {offset:#x}")
        offset += 4
    check(LAYOUT["KAI_ROW_SAMPLES"] == offset,
          f"samples offset {LAYOUT['KAI_ROW_SAMPLES']:#x} != {offset:#x}")
    offset += 4 * LAYOUT["KAI_SAMPLE_WORDS_TOTAL"]
    for name in NORMALIZE.ROW_LINE_ARRAYS:
        macro = "KAI_ROW_" + name.upper()
        check(LAYOUT[macro] == offset,
              f"row array {name} offset {LAYOUT[macro]:#x} != {offset:#x}")
        offset += 4 * LAYOUT["KAI_LINE_WORDS"]
    check(offset == LAYOUT["KAI_ROW_SIZE"], "row layout does not fill KAI_ROW_SIZE")

    check(LAYOUT["KAI_SAMPLE_WORDS_TOTAL"] ==
          LAYOUT["KAI_SAMPLE_SLOTS"] * LAYOUT["KAI_SAMPLE_WORDS"],
          "sample geometry is inconsistent")
    check(LAYOUT["KAI_SAMPLE_SIZE"] == 4 * LAYOUT["KAI_SAMPLE_WORDS"],
          "sample block size is inconsistent")
    check(LAYOUT["KAI_ROW_COUNT"] == LAYOUT["KAI_ROW_KIND_COUNT"] * LAYOUT["KAI_REPEAT_COUNT"],
          "row count is not kinds times repetitions")

    expected_rows_end = LAYOUT["KAI_REC_ROWS"] + LAYOUT["KAI_ROW_COUNT"] * LAYOUT["KAI_ROW_SIZE"]
    check(expected_rows_end == LAYOUT["KAI_REC_STRUCTURAL_CHECKSUM"],
          "record rows do not end at the checksum field")
    check(LAYOUT["KAI_REC_RECORD_SIZE"] == LAYOUT["KAI_REC_STRUCTURAL_CHECKSUM"] + 4,
          "record size field is misplaced")
    check(LAYOUT["KAI_REC_END_MAGIC"] == LAYOUT["KAI_REC_RECORD_SIZE"] + 4,
          "end magic field is misplaced")
    check(LAYOUT["KAI_REC_SIZE"] == LAYOUT["KAI_REC_END_MAGIC"] + 4,
          "record size constant is inconsistent")
    check(LAYOUT["KAI_REC_SIZE"] % LAYOUT["KAI_LINE_BYTES"] == 0,
          "record is not a whole number of cache lines")
    check(LAYOUT["KAI_REC_RESERVED"] + 4 * LAYOUT["KAI_REC_RESERVED_WORDS"] ==
          LAYOUT["KAI_REC_ROWS"], "reserved words do not run up to the rows")
    check(LAYOUT["KAI_BUFFER_BYTES"] % LAYOUT["KAI_LINE_BYTES"] == 0,
          "the owned buffer is not a whole number of cache lines")
    for offset_macro in ("KAI_OFF_SRC_GUARD_PRE", "KAI_OFF_SRC_DATA", "KAI_OFF_SRC_GUARD_POST",
                         "KAI_OFF_DST_GUARD_PRE", "KAI_OFF_DST_DATA", "KAI_OFF_DST_GUARD_POST"):
        check(LAYOUT[offset_macro] % LAYOUT["KAI_LINE_BYTES"] == 0,
              f"{offset_macro} is not cache-line aligned")
    check(LAYOUT["KAI_OFF_SRC_DATA"] + LAYOUT["KAI_SRC_DATA_BYTES"] ==
          LAYOUT["KAI_OFF_SRC_GUARD_POST"], "the source region does not abut its post guard")
    check(LAYOUT["KAI_OFF_DST_DATA"] + LAYOUT["KAI_DST_DATA_BYTES"] ==
          LAYOUT["KAI_OFF_DST_GUARD_POST"], "the destination does not abut its post guard")
    check(LAYOUT["KAI_OFF_DST_GUARD_POST"] + LAYOUT["KAI_LINE_BYTES"] ==
          LAYOUT["KAI_BUFFER_BYTES"], "the buffer does not end at its last guard")
    check(LAYOUT["KAI_INPUT_TOTAL_BYTES"] ==
          LAYOUT["KAI_INPUT_HEADER_BYTES"] + LAYOUT["KAI_INPUT_BYTES"],
          "the source block size is inconsistent")

    required = LAYOUT["KAI_STAGE_REQUIRED"]
    unconditional = (
        LAYOUT["KAI_STAGE_ENTRY_SAMPLED"] | LAYOUT["KAI_STAGE_LATCH_SUSPENDED"] |
        LAYOUT["KAI_STAGE_PRECONDITIONS_OK"] | LAYOUT["KAI_STAGE_COMMAND_WRITTEN"] |
        LAYOUT["KAI_STAGE_ADDRESSES_WRITTEN"] | LAYOUT["KAI_STAGE_STARTED"] |
        LAYOUT["KAI_STAGE_POLL_DONE"] | LAYOUT["KAI_STAGE_COMPLETE_SAMPLED"] |
        LAYOUT["KAI_STAGE_FINAL_SAMPLED"] | LAYOUT["KAI_STAGE_SAFE_STATE_VERIFIED"] |
        LAYOUT["KAI_STAGE_RESTORED"] | LAYOUT["KAI_STAGE_RESTORED_SAMPLED"] |
        LAYOUT["KAI_STAGE_BUSCLOCK_ENABLED"] | LAYOUT["KAI_STAGE_BUSCLOCK_RESTORED"]
    )
    check(required == unconditional,
          f"KAI_STAGE_REQUIRED {required:#x} is not the unconditional stage set {unconditional:#x}")
    check(required & LAYOUT["KAI_STAGE_IDLE_VERIFIED"] == 0,
          "the strict status==0 observation must not be a required stage")
    conditional = (
        LAYOUT["KAI_STAGE_ARM_WRITTEN"] | LAYOUT["KAI_STAGE_ACK_FIXED"] |
        LAYOUT["KAI_STAGE_ACK_STATUS"] | LAYOUT["KAI_STAGE_END_ASYNC"] |
        LAYOUT["KAI_STAGE_RECOVERY_ACK"] | LAYOUT["KAI_STAGE_IDLE_VERIFIED"]
    )
    check(required & conditional == 0, "a conditional stage is marked required")
    check(LAYOUT["KAI_STAGE_ALL"] == required | conditional,
          "KAI_STAGE_ALL is not the union of the stage bits")

    required_slots = (
        LAYOUT["KAI_SLOT_BIT_PRE"] | LAYOUT["KAI_SLOT_BIT_STARTED"] |
        LAYOUT["KAI_SLOT_BIT_COMPLETE"] | LAYOUT["KAI_SLOT_BIT_FINAL"] |
        LAYOUT["KAI_SLOT_BIT_RESTORED"]
    )
    check(LAYOUT["KAI_SLOT_BITS_REQUIRED"] == required_slots,
          "KAI_SLOT_BITS_REQUIRED is not the unconditional slot set")


def test_row_plan_answers_the_questions():
    plan = BUILD.ROW_PLAN
    check(len(plan) == LAYOUT["KAI_ROW_KIND_COUNT"], "the row plan has the wrong length")
    firmware, arm_zero, arm_one, partial, superset, polled = plan

    check(firmware["arm_enable"] == 1 and firmware["arm_value"] == LAYOUT["KAI_ARM_FIRMWARE"],
          "row 0 is not the firmware arm pattern")
    check(firmware["ack_status_enable"] == 1 and firmware["ack_fixed_enable"] == 0,
          "row 0 does not acknowledge with the status it read")
    check(arm_zero["arm_enable"] == 1 and arm_zero["arm_value"] == 0,
          "row 1 does not arm with zero")
    check(arm_one["arm_enable"] == 1 and arm_one["arm_value"] == 1,
          "row 2 does not arm with one")
    check(partial["ack_fixed_enable"] == 1 and
          partial["ack_fixed_value"] == LAYOUT["KAI_ACK_NON_MATCHING"] and
          partial["ack_status_enable"] == 1,
          "row 3 is not a non-matching ack followed by a status ack")
    check(superset["ack_fixed_enable"] == 1 and
          superset["ack_fixed_value"] == LAYOUT["KAI_ACK_SUPERSET"] and
          superset["ack_status_enable"] == 0,
          "row 4 is not a superset ack alone")
    check(polled["arm_enable"] == 0 and polled["end_async_enable"] == 0 and
          polled["ack_status_enable"] == 1,
          "row 5 is not the polled shape")
    # The three arm patterns Q1 asks about must be distinct.
    check(len({firmware["arm_value"], arm_zero["arm_value"], arm_one["arm_value"]}) == 3,
          "the three arm patterns are not distinct")


def test_input_block_matches_kirk_command11():
    block = BUILD.input_block()
    check(len(block) == LAYOUT["KAI_INPUT_TOTAL_BYTES"], "the source block has the wrong size")
    check(struct.unpack_from("<I", block)[0] == LAYOUT["KAI_INPUT_BYTES"],
          "the source block header is not the little-endian data length")
    data = BUILD.input_data()
    check(block[4:] == data, "the source block payload is not the fixed pattern")
    check(len(set(data)) > 8, "the fixed input pattern is degenerate")
    import hashlib
    check(BUILD.expected_sha1() == hashlib.sha1(data).digest(),
          "the expected digest is not the SHA-1 of the data the module writes")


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
    check(manifest["expected_sha1"] == BUILD.expected_sha1().hex(),
          "manifest expected SHA-1 does not match the computed one")
    check(manifest["record_size_bytes"] == LAYOUT["KAI_REC_SIZE"],
          "manifest record size does not match the layout header")
    check(manifest["row_size_bytes"] == LAYOUT["KAI_ROW_SIZE"],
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
    stores = result["leaf"]["mmio_stores"]
    loads = result["leaf"]["mmio_loads"]
    check(set(stores) == {f"0x{address:08X}" for address in BUILD.MMIO_STORE_WHITELIST},
          f"unexpected MMIO store set {sorted(stores)}")
    check(set(loads) == {f"0x{address:08X}" for address in BUILD.MMIO_LOAD_WHITELIST},
          f"unexpected MMIO load set {sorted(loads)}")
    check(all(not key.startswith("0xBC30") for key in stores),
          "the leaf stores to an INTC register")
    check(result["safety"]["intc_writes"] == 0, "INTC writes are claimed")
    check(result["safety"]["cp0_writes"] == 0, "CP0 writes are claimed")
    check(result["safety"]["cache_operations"] == 0, "cache operations are claimed")
    check(result["leaf"]["registers"]["kirk_base"] != result["leaf"]["registers"]["intc_base"],
          "the two MMIO bases share a register")


def safe_nop_index(words, start=16):
    """A nop slot that is not a branch delay slot and is inside the window."""
    _, registers = leaf_registers(words)
    for index in range(max(start, registers["suspend_index"] + 1),
                       registers["restore_index"] - 1):
        if words[index] != 0:
            continue
        previous = words[index - 1]
        op = previous >> 26
        if op in (0x02, 0x03, 0x04, 0x05, 0x06, 0x07) or (
            op == 0 and (previous & 0x3F) in (0x08, 0x09)
        ):
            continue
        return index
    raise AssertionError("no safe nop slot in the linked leaf")


def leaf_registers(words):
    registers = INSPECT._identify_registers(tuple(words))
    return words, registers


def nop_slot_after(words, start):
    """A nop that is not a branch delay slot, at or after ``start``."""
    for index in range(start, len(words) - 2):
        if words[index] != 0:
            continue
        previous = words[index - 1]
        op = previous >> 26
        if op in (0x02, 0x03, 0x04, 0x05, 0x06, 0x07) or (
            op == 0 and (previous & 0x3F) in (0x08, 0x09)
        ):
            continue
        return index
    return None


def test_leaf_mutations_are_rejected():
    address, words = INSPECT.leaf_words(ELF)
    check(address != 0, "leaf address is zero")
    accepted = INSPECT.analyze_leaf_words(words)
    check(accepted["word_count"] == len(words), "leaf word count mismatch")

    _, registers = leaf_registers(words)
    kirk = registers["kirk_reg"]
    intc = registers["intc_reg"]
    row = registers["row_reg"]
    nop = safe_nop_index(words)

    def mutate(pairs):
        copy = list(words)
        for index, value in pairs:
            copy[index] = value
        return copy

    def sw(base, rt, imm):
        return (0x2B << 26) | (base << 21) | (rt << 16) | (imm & 0xFFFF)

    def lw(base, rt, imm):
        return (0x23 << 26) | (base << 21) | (rt << 16) | (imm & 0xFFFF)

    # --- MMIO address whitelist -------------------------------------------
    expect_rejected(mutate([(nop, sw(kirk, 2, LAYOUT["KAI_KIRK_OFF_ERROR"]))]),
                    "store to the KIRK error register 0xBDE00008",
                    "is not whitelisted")
    expect_rejected(mutate([(nop, sw(intc, 2, LAYOUT["KAI_INTC_OFF_MASKED_PENDING"]))]),
                    "store to INTC bank-0 masked pending",
                    "is not whitelisted")
    expect_rejected(mutate([(nop, sw(intc, 2, 0x08))]),
                    "store to the INTC bank-0 enable register",
                    "is not whitelisted")
    expect_rejected(mutate([(nop, lw(kirk, 2, 0x00))]),
                    "load from the KIRK signature register",
                    "is not whitelisted")
    expect_rejected(mutate([(nop, lw(intc, 2, 0x08))]),
                    "load from the INTC bank-0 enable register",
                    "is not whitelisted")
    expect_rejected(mutate([(nop, lw(kirk, 2, 0xFFFC))]),
                    "negative displacement off the KIRK base",
                    "negative MMIO displacement")

    # --- MMIO access counts ------------------------------------------------
    first_start = INSPECT._mmio_dataflow(tuple(words), registers)[0][
        BUILD.KIRK_BASE + LAYOUT["KAI_KIRK_OFF_PHASE"]][0]
    expect_rejected(mutate([(first_start, 0)]),
                    "the phase-start store removed",
                    "KIRK_SET_PROCESSING_PHASE")
    expect_rejected(mutate([(nop, sw(kirk, 2, LAYOUT["KAI_KIRK_OFF_PHASE"]))]),
                    "a second phase-start store",
                    "KIRK_SET_PROCESSING_PHASE")
    expect_rejected(mutate([(nop, sw(kirk, 2, LAYOUT["KAI_KIRK_OFF_INIT_ASYNC"]))]),
                    "a second arm-pattern store",
                    "KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN")
    expect_rejected(mutate([(nop, lw(kirk, 2, LAYOUT["KAI_KIRK_OFF_STATUS"]))]),
                    "an extra KIRK status read",
                    "KIRK_GET_PROCESSING_STATUS_PATTERN")

    # --- MMIO base taint ---------------------------------------------------
    expect_rejected(mutate([(nop, (0x25 | (kirk << 21) | (2 << 11)))]),
                    "the KIRK base copied into $v0 (or $v0,$t?,$zero)",
                    "used outside a load or store base")
    expect_rejected(mutate([(nop, (0x09 << 26) | (kirk << 21) | (2 << 16) | 0x20)]),
                    "addiu $v0,kirk,0x20",
                    "used outside a load or store base")
    expect_rejected(mutate([(nop, (0x09 << 26) | (kirk << 21) | (kirk << 16) | 0x04)]),
                    "the KIRK base advanced in place",
                    "written 2 times")
    expect_rejected(mutate([(nop, sw(row, kirk, 0))]),
                    "the KIRK base stored through the row pointer",
                    "used outside a load or store base")
    expect_rejected(mutate([(nop, (0x05 << 26) | (kirk << 21) | (0 << 16) | 1)]),
                    "a branch that compares the KIRK base",
                    "used outside a load or store base")

    # --- foreign MMIO bases ------------------------------------------------
    expect_rejected(mutate([(nop, (0x0F << 26) | (2 << 16) | 0xBC10)]),
                    "a second SYSCON base materialization",
                    "materialized more than once")
    expect_rejected(mutate([(nop, (0x0F << 26) | (2 << 16) | 0xBE30)]),
                    "lui of the Power base 0xBE300000",
                    "unexpected MMIO base")
    expect_rejected(mutate([(nop, (0x0F << 26) | (2 << 16) | 0xBC60)]),
                    "lui of the SystemTime base 0xBC600000",
                    "unexpected MMIO base")
    expect_rejected(mutate([(nop, (0x0F << 26) | (2 << 16) | 0xBDE0)]),
                    "a second KIRK base materialization",
                    "materialized more than once")

    # --- the quiescent-status mask is pinned --------------------------------
    mask_word = BUILD.STATUS_MASK_WORD
    mask_sites = [i for i, word in enumerate(words) if word == mask_word]
    check(len(mask_sites) == BUILD.STATUS_MASK_SITES,
          f"expected {BUILD.STATUS_MASK_SITES} status-mask words, found {len(mask_sites)}")
    check(mask_word == 0x2401FFFE,
          f"the status mask word is 0x{mask_word:08X}, not addiu $at,$zero,-2")
    for site in mask_sites:
        # Widening the mask to ~0x33 would silently accept a busy/unacked
        # device at the precondition and at the safety gate.
        expect_rejected(mutate([(site, (0x09 << 26) | (1 << 16) | (0xFFCC & 0xFFFF))]),
                        f"the quiescent-status mask widened at word {site}",
                        "addiu_at_status_idle_mask")
        # Narrowing it back to "status must be exactly zero" is equally a
        # change to the reviewed contract.
        expect_rejected(mutate([(site, (0x09 << 26) | (1 << 16) | 0xFFFF)]),
                        f"the quiescent-status mask narrowed at word {site}",
                        "addiu_at_status_idle_mask")
    expect_rejected(mutate([(nop, mask_word)]),
                    "a fourth status-mask site", "addiu_at_status_idle_mask")

    # --- the SYSCON bus-clock register ---------------------------------------
    sysreg = registers["sysreg_reg"]
    busclock_off = LAYOUT["KAI_SYSREG_OFF_BUSCLOCK"]
    check(sysreg not in (kirk, intc, row), "the sysreg base shares a pinned register")
    for other in (0x00, 0x40, 0x54, 0x60, 0x04):
        expect_rejected(mutate([(nop, sw(sysreg, 2, other))]),
                        f"a store to sysreg +0x{other:02x}", "is not whitelisted")
        expect_rejected(mutate([(nop, lw(sysreg, 2, other))]),
                        f"a load from sysreg +0x{other:02x}", "is not whitelisted")
    expect_rejected(mutate([(nop, sw(sysreg, 2, busclock_off))]),
                    "a third bus-clock store", "SYSCONF_SET_BUS_CLOCK_MASK")
    expect_rejected(mutate([(nop, lw(sysreg, 2, busclock_off))]),
                    "a fourth bus-clock load", "SYSCONF_GET_BUS_CLOCK_MASK")

    set_word = BUILD.BUSCLOCK_SET_WORD
    test_word = BUILD.BUSCLOCK_TEST_WORD
    check(set_word == 0x34420080 and test_word == 0x30430080,
          f"unexpected bus-clock constant words 0x{set_word:08X}/0x{test_word:08X}")
    set_site = words.index(set_word)
    test_site = words.index(test_word)
    for site, word, label in ((set_site, set_word, "set"), (test_site, test_word, "test")):
        base = (word >> 26) << 26 | (word & 0x03FF0000)
        # A different bit number would enable or test the wrong bus clock.
        expect_rejected(mutate([(site, base | 0x0040)]),
                        f"the bus-clock {label} mask changed to 0x40",
                        "busclock_kirk_bit")
        expect_rejected(mutate([(site, base | 0x00C0)]),
                        f"the bus-clock {label} mask widened to 0xC0",
                        "busclock_kirk_bit")

    # Moving the enable store after the first KIRK access would take every
    # measurement with the clock still off - exactly the v2 failure.
    first_kirk = min(
        index
        for address, entry in accepted["mmio_loads"].items()
        for index in entry["indexes"]
        if address.startswith("0xBDE0")
    )
    enable_site = accepted["busclock_window"]["enable_store_index"]
    restore_site = accepted["busclock_window"]["restore_store_index"]
    check(enable_site < first_kirk, "the bus clock is not enabled before the first KIRK read")
    expect_rejected(mutate([(enable_site, 0)]),
                    "the bus-clock enable store removed",
                    "SYSCONF_SET_BUS_CLOCK_MASK")
    expect_rejected(mutate([(restore_site, 0)]),
                    "the bus-clock restore store removed",
                    "SYSCONF_SET_BUS_CLOCK_MASK")
    # Re-ordering the enable so it no longer precedes the readback (and so no
    # longer precedes the KIRK reads it is supposed to make meaningful).
    late = nop_slot_after(words, restore_site + 4)
    check(late is not None, "no nop slot after the bus-clock restore")
    if late is not None:
        expect_rejected(mutate([(enable_site, 0), (late, sw(sysreg, 2, busclock_off))]),
                        "the bus-clock enable moved after every KIRK read",
                        "a KIRK access happens before the bus clock is enabled")

    after_latch = nop_slot_after(words, registers["restore_index"] + 1)
    check(after_latch is not None, "no nop slot after the latch restore")
    if after_latch is not None:
        expect_rejected(
            mutate([(restore_site, 0), (after_latch, sw(sysreg, 2, busclock_off))]),
            "the bus-clock restore moved after the latch restore",
            "outside the suspended-latch window",
        )

    # --- forbidden instruction classes -------------------------------------
    expect_rejected(mutate([(nop, 0xC1020000)]), "injected LL", "forbidden LL")
    expect_rejected(mutate([(nop, 0xE1020000)]), "injected SC", "forbidden SC")
    expect_rejected(mutate([(nop, 0x40806000)]), "injected mtc0 Status", "forbidden mtc0")
    expect_rejected(mutate([(nop, 0x4080E000)]), "injected mtc0 TagLo", "forbidden mtc0")
    expect_rejected(mutate([(nop, 0x40024000)]), "mfc0 of an unlisted CP0 register",
                    "mfc0 of CP0 register 8")
    expect_rejected(mutate([(nop, 0xBD3B0000)]), "injected cache 0x1b", "forbidden CACHE")
    expect_rejected(mutate([(nop, 0x0C000000)]), "injected jal", "forbidden opcode 0x03")
    expect_rejected(mutate([(nop, 0x0000000C)]), "injected syscall", "SYSCALL/BREAK")
    expect_rejected(mutate([(nop, 0x42000018)]), "injected eret", "forbidden COP0 operation")
    expect_rejected(mutate([(nop, 0x03202009)]), "injected jalr", "forbidden JALR")

    # --- the suspended-latch window ----------------------------------------
    restore = registers["restore_index"]
    after_restore = None
    for index in range(restore + 1, len(words) - 2):
        if words[index] == 0:
            previous = words[index - 1]
            op = previous >> 26
            if op in (0x02, 0x03, 0x04, 0x05, 0x06, 0x07) or (
                op == 0 and (previous & 0x3F) in (0x08, 0x09)
            ):
                continue
            after_restore = index
            break
    check(after_restore is not None, "no nop slot after the latch restore")
    if after_restore is not None:
        expect_rejected(
            mutate([
                (first_start, 0),
                (after_restore, sw(kirk, 2, LAYOUT["KAI_KIRK_OFF_PHASE"])),
            ]),
            "the phase-start store moved after the latch restore",
            "outside the suspended-latch window",
        )
    suspend = registers["suspend_index"]
    expect_rejected(mutate([(suspend, 0)]), "the latch suspend removed",
                    "expected exactly 2 MTIC")
    expect_rejected(mutate([(restore, 0)]), "the latch restore removed",
                    "expected exactly 2 MTIC")

    # --- row accesses -------------------------------------------------------
    expect_rejected(mutate([(nop, sw(row, 2, LAYOUT["KAI_ROW_SIZE"]))]),
                    "a row store past the end of the row", "out-of-range offset")
    expect_rejected(mutate([(nop, sw(row, 2, 0x0002))]),
                    "an unaligned row store", "out-of-range offset")
    expect_rejected(mutate([(nop, sw(2, 3, 0))]),
                    "a store through an unpinned base", "unpinned base")

    # --- terminator ---------------------------------------------------------
    jr_index = len(words) - 2
    check(INSPECT.fields(words[jr_index])["rs"] != 31,
          "the leaf already returns through $ra, so this mutation proves nothing")
    expect_rejected(mutate([(jr_index, (31 << 21) | 0x08)]),
                    "the leaf returns through $ra instead of the saved copy",
                    "saved return address")
    expect_rejected(mutate([(len(words) - 1, 0x00000021)]),
                    "the return delay slot is not a nop",
                    "delay slot is not a nop")

    # --- negative controls --------------------------------------------------
    expect_accepted(mutate([(nop, lw(row, 2, 0))]), "lw from the row is benign")
    expect_accepted(mutate([(nop, sw(row, 2, 0))]), "sw to the row is benign")
    expect_accepted(mutate([(nop, (0x0D << 26) | (2 << 21) | (2 << 16) | 0x1234)]),
                    "ori $v0,$v0,0x1234 is benign")
    expect_accepted(mutate([(nop, (0x0F << 26) | (2 << 16) | 0x0100)]),
                    "lui $v0,0x0100 (the IRQ bit) is benign")


class FakeSection:
    def __init__(self, words):
        self.data = b"".join(word.to_bytes(4, "little") for word in words)
        self.address = 0x88000000


class FakeImage:
    def __init__(self, words):
        self.sections = {".text": FakeSection(words)}


def test_module_wide_mmio_scan_is_not_vacuous():
    """The module-wide scan must catch an MMIO dereference the leaf rules
    would never see, because it runs over every instruction in .text."""
    def lui(rt, imm):
        return (0x0F << 26) | (rt << 16) | (imm & 0xFFFF)

    def addiu(rt, rs, imm):
        return (0x09 << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF)

    def mem(op, base, rt, imm):
        return (op << 26) | (base << 21) | (rt << 16) | (imm & 0xFFFF)

    def expect_scan_rejected(words, label, fragment):
        CHECKS[0] += 1
        try:
            INSPECT.validate_module_mmio_surface(FakeImage(words), "fake:")
        except INSPECT.InspectionError as error:
            if fragment not in str(error):
                FAILURES.append(f"{label}: expected {fragment!r}, got {error}")
            return
        FAILURES.append(f"{label}: the module-wide scan accepted it")

    def expect_scan_accepted(words, label):
        CHECKS[0] += 1
        try:
            INSPECT.validate_module_mmio_surface(FakeImage(words), "fake:")
        except INSPECT.InspectionError as error:
            FAILURES.append(f"{label}: the module-wide scan rejected it: {error}")

    expect_scan_rejected([lui(2, 0xBDE0), mem(0x2B, 2, 3, 0x08)],
                         "sw to the KIRK error register outside the leaf",
                         "not whitelisted")
    expect_scan_rejected([lui(2, 0xBC30), mem(0x2B, 2, 3, 0x00)],
                         "sw to INTC bank-0 pending outside the leaf",
                         "not whitelisted")
    expect_scan_rejected([lui(2, 0xBDE0), addiu(2, 2, 0x08), mem(0x23, 2, 3, 0)],
                         "lw of the KIRK error register through lui+addiu",
                         "not whitelisted")
    expect_scan_rejected([lui(2, 0xBDE0), mem(0x20, 2, 3, 0x1C)],
                         "a byte load through an MMIO base", "is a lb through")
    expect_scan_rejected([lui(2, 0xBDE0), mem(0x28, 2, 3, 0x28)],
                         "a byte store through an MMIO base", "is a sb through")
    expect_scan_rejected([lui(2, 0xBDE0), mem(0x2F, 2, 0x1B, 0)],
                         "a cache operation on an MMIO base", "cache operation on MMIO")
    expect_scan_rejected([lui(2, 0xBE30)],
                         "the Power base materialized outside the leaf",
                         "materializes MMIO base")
    expect_scan_rejected([lui(2, 0xBC10), mem(0x2B, 2, 3, 0x60)],
                         "a store to an unlisted sysreg offset", "not whitelisted")
    expect_scan_rejected([lui(2, 0xBC10), mem(0x23, 2, 3, 0x04)],
                         "a load from an unlisted sysreg offset", "not whitelisted")
    expect_scan_accepted([lui(2, 0xBC10), mem(0x2B, 2, 3, 0x50)],
                         "a whitelisted bus-clock store")
    expect_scan_accepted([lui(2, 0xBC10), mem(0x23, 2, 3, 0x50)],
                         "a whitelisted bus-clock read")
    expect_scan_rejected([lui(2, 0xBC60)],
                         "the SystemTime base materialized outside the leaf",
                         "materializes MMIO base")

    # Whitelisted accesses, through both the plain and the lui+addiu form.
    expect_scan_accepted([lui(2, 0xBDE0), mem(0x23, 2, 3, 0x1C)],
                         "a whitelisted KIRK status read")
    expect_scan_accepted([lui(2, 0xBDE0), addiu(2, 2, 0x28), mem(0x2B, 2, 3, 0)],
                         "a whitelisted acknowledge through lui+addiu")
    expect_scan_accepted([lui(2, 0xBC30), mem(0x23, 2, 3, 0x04)],
                         "a whitelisted INTC raw-pending read")
    # Recording the constant rather than dereferencing it must stay legal:
    # main.c writes 0xBDE00000 and 0xBC300000 into the record.
    expect_scan_accepted([lui(2, 0xBDE0), mem(0x2B, 8, 2, 0x10C)],
                         "the KIRK base stored into the record as data")


def test_prx_carries_the_same_leaf():
    _, words = INSPECT.leaf_words(ELF)
    blob = b"".join(word.to_bytes(4, "little") for word in words)
    prx_text = INSPECT.BASE.parse_elf(PRX).sections[".text"].data
    check(prx_text.count(blob) == 1,
          "the linked leaf does not appear exactly once in the PRX")


# ------------------------------------------------------------ normalizer ---

def put_u32(buffer, offset, value):
    struct.pack_into("<I", buffer, offset, value & 0xFFFFFFFF)


def get_u32(buffer, offset):
    return struct.unpack_from("<I", buffer, offset)[0]


def row_offset(index, macro):
    return LAYOUT["KAI_REC_ROWS"] + index * LAYOUT["KAI_ROW_SIZE"] + LAYOUT[macro]


def put_row_u32(buffer, index, macro, value):
    put_u32(buffer, row_offset(index, macro), value)


def get_row_u32(buffer, index, macro):
    return get_u32(buffer, row_offset(index, macro))


def put_row_line(buffer, index, macro, words):
    base = row_offset(index, macro)
    for word_index, value in enumerate(words):
        put_u32(buffer, base + 4 * word_index, value)


def sample_offset(index, slot):
    return row_offset(index, "KAI_ROW_SAMPLES") + slot * LAYOUT["KAI_SAMPLE_SIZE"]


def put_sample(buffer, index, slot, status, result, raw, masked, mfic, count):
    base = sample_offset(index, slot)
    for position, value in enumerate(
        (status, result, raw, masked, 0, 0x00008600, mfic, count)
    ):
        put_u32(buffer, base + 4 * position, value)
    macro = "KAI_SLOT_BIT_" + NORMALIZE.SLOT_NAMES[slot].upper()
    mask = get_row_u32(buffer, index, "KAI_ROW_SAMPLE_VALID_MASK") | LAYOUT[macro]
    put_row_u32(buffer, index, "KAI_ROW_SAMPLE_VALID_MASK", mask)


def get_sample_field(buffer, index, slot, position):
    return get_u32(buffer, sample_offset(index, slot) + 4 * position)


def put_sample_field(buffer, index, slot, position, value):
    put_u32(buffer, sample_offset(index, slot) + 4 * position, value)


def build_golden_row(buffer, index, asserts_irq=True, start_clears=True,
                     ack_keeps_bit=False, busclock_before=0x00000203):
    kind = index % LAYOUT["KAI_ROW_KIND_COUNT"]
    idle = LAYOUT["KAI_STATUS_IDLE_MASK"] if ack_keeps_bit else 0
    plan = BUILD.ROW_PLAN[kind]
    base_count = 0x00100000 + index * 0x1000

    put_row_u32(buffer, index, "KAI_ROW_ROW_INDEX", index)
    put_row_u32(buffer, index, "KAI_ROW_ROW_KIND", kind)
    put_row_u32(buffer, index, "KAI_ROW_REPETITION", index // LAYOUT["KAI_ROW_KIND_COUNT"])
    put_row_u32(buffer, index, "KAI_ROW_COMMAND", LAYOUT["KAI_KIRK_COMMAND_SHA1"])
    put_row_u32(buffer, index, "KAI_ROW_SOURCE_PHYS", 0x08200040)
    put_row_u32(buffer, index, "KAI_ROW_DEST_PHYS", 0x08200140)
    put_row_u32(buffer, index, "KAI_ROW_ARM_ENABLE", plan["arm_enable"])
    put_row_u32(buffer, index, "KAI_ROW_ARM_VALUE", plan["arm_value"])
    put_row_u32(buffer, index, "KAI_ROW_END_ASYNC_ENABLE", plan["end_async_enable"])
    put_row_u32(buffer, index, "KAI_ROW_END_ASYNC_VALUE", plan["end_async_value"])
    put_row_u32(buffer, index, "KAI_ROW_ACK_FIXED_ENABLE", plan["ack_fixed_enable"])
    put_row_u32(buffer, index, "KAI_ROW_ACK_FIXED_VALUE", plan["ack_fixed_value"])
    put_row_u32(buffer, index, "KAI_ROW_ACK_STATUS_ENABLE", plan["ack_status_enable"])
    put_row_u32(buffer, index, "KAI_ROW_POLL_LOOP_BUDGET", LAYOUT["KAI_POLL_LOOP_BUDGET"])
    put_row_u32(buffer, index, "KAI_ROW_POLL_COUNT_BUDGET", LAYOUT["KAI_POLL_COUNT_BUDGET"])
    put_row_u32(buffer, index, "KAI_ROW_EXPECTED_CONFIG", LAYOUT["KAI_EXPECTED_CONFIG"])

    put_row_u32(buffer, index, "KAI_ROW_ENTRY_LATCH", 1)
    put_row_u32(buffer, index, "KAI_ROW_DISABLED_LATCH", 0)
    put_row_u32(buffer, index, "KAI_ROW_RESTORED_LATCH", 1)
    put_row_u32(buffer, index, "KAI_ROW_CONFIG", LAYOUT["KAI_EXPECTED_CONFIG"])
    put_row_u32(buffer, index, "KAI_ROW_BUSCLOCK_BEFORE", busclock_before)
    put_row_u32(buffer, index, "KAI_ROW_BUSCLOCK_ENABLED_READ",
                busclock_before | LAYOUT["KAI_BUSCLOCK_KIRK_BIT"])
    put_row_u32(buffer, index, "KAI_ROW_BUSCLOCK_RESTORED_READ", busclock_before)
    put_row_u32(buffer, index, "KAI_ROW_PRECHECK_STATUS_1C", 0)
    put_row_u32(buffer, index, "KAI_ROW_PRECHECK_INTC_RAW", 0)
    put_row_u32(buffer, index, "KAI_ROW_PRECHECK_INTC_MASKED", 0)
    put_row_u32(buffer, index, "KAI_ROW_COUNT_BEFORE_START", base_count)
    put_row_u32(buffer, index, "KAI_ROW_COUNT_AFTER_START", base_count + 0x20)
    put_row_u32(buffer, index, "KAI_ROW_COUNT_AT_POLL_EXIT", base_count + 0x420)
    put_row_u32(buffer, index, "KAI_ROW_COUNT_DELTA", 0x400)
    put_row_u32(buffer, index, "KAI_ROW_POLL_ITERATIONS", 5)
    put_row_u32(buffer, index, "KAI_ROW_POLL_EXIT_REASON", LAYOUT["KAI_POLL_EXIT_STATUS"])
    put_row_u32(buffer, index, "KAI_ROW_STATUS_AT_POLL_EXIT", LAYOUT["KAI_KIRK_STATUS_PHASE1"])
    put_row_u32(buffer, index, "KAI_ROW_RESULT_AT_POLL_EXIT", LAYOUT["KAI_KIRK_RESULT_SUCCESS"])
    put_row_u32(buffer, index, "KAI_ROW_ACK_FIXED_WRITTEN", plan["ack_fixed_enable"])
    put_row_u32(buffer, index, "KAI_ROW_ACK_STATUS_WRITTEN", plan["ack_status_enable"])
    put_row_u32(buffer, index, "KAI_ROW_ACK_STATUS_VALUE",
                LAYOUT["KAI_KIRK_STATUS_PHASE1"] if plan["ack_status_enable"] else 0)
    put_row_u32(buffer, index, "KAI_ROW_END_ASYNC_WRITTEN", plan["end_async_enable"])
    put_row_u32(buffer, index, "KAI_ROW_RECOVERY_ACK_USED", 0)
    put_row_u32(buffer, index, "KAI_ROW_RECOVERY_ACK_VALUE", 0)
    put_row_u32(buffer, index, "KAI_ROW_FINAL_STATUS_1C", idle)
    put_row_u32(buffer, index, "KAI_ROW_FINAL_INTC_RAW", 0)
    put_row_u32(buffer, index, "KAI_ROW_FINAL_INTC_MASKED", 0)
    put_row_u32(buffer, index, "KAI_ROW_HOST_LEAF_CALLED", 1)
    put_row_u32(buffer, index, "KAI_ROW_HOST_RESTORE_OK", 1)
    put_row_u32(buffer, index, "KAI_ROW_HOST_GUARD_OK", 1)
    put_row_u32(buffer, index, "KAI_ROW_HOST_DIGEST_OK", 1)

    stage = LAYOUT["KAI_STAGE_REQUIRED"]
    observation = 0
    if plan["arm_enable"]:
        stage |= LAYOUT["KAI_STAGE_ARM_WRITTEN"]
        observation |= LAYOUT["KAI_OBS_ARM_WRITTEN"]
    if plan["ack_fixed_enable"]:
        stage |= LAYOUT["KAI_STAGE_ACK_FIXED"]
        observation |= LAYOUT["KAI_OBS_ACK_FIXED_WRITTEN"]
    if plan["ack_status_enable"]:
        stage |= LAYOUT["KAI_STAGE_ACK_STATUS"]
        observation |= LAYOUT["KAI_OBS_ACK_STATUS_WRITTEN"]
    if plan["end_async_enable"]:
        stage |= LAYOUT["KAI_STAGE_END_ASYNC"]
        observation |= LAYOUT["KAI_OBS_END_ASYNC_WRITTEN"]
    pending = IRQ_BIT if asserts_irq else 0
    if asserts_irq:
        observation |= LAYOUT["KAI_OBS_PENDING_RAW_AT_COMPLETE"]
        observation |= LAYOUT["KAI_OBS_PENDING_MSK_AT_COMPLETE"]
    if idle == 0:
        # The strict "status read back as exactly zero" observation.
        stage |= LAYOUT["KAI_STAGE_IDLE_VERIFIED"]
    put_row_u32(buffer, index, "KAI_ROW_STAGE_FLAGS", stage)
    put_row_u32(buffer, index, "KAI_ROW_OBSERVATION_FLAGS", observation)
    put_row_u32(buffer, index, "KAI_ROW_FATAL_STAGE", LAYOUT["KAI_FATAL_NONE"])
    put_row_u32(buffer, index, "KAI_ROW_SAMPLE_VALID_MASK", 0)

    put_sample(buffer, index, LAYOUT["KAI_SLOT_PRE"],
               LAYOUT["KAI_STATUS_IDLE_MASK"] if ack_keeps_bit else 0, 0, 0, 0, 0,
               base_count - 0x40)
    put_sample(buffer, index, LAYOUT["KAI_SLOT_STARTED"],
               0 if start_clears else LAYOUT["KAI_KIRK_STATUS_PHASE1"],
               0, 0, 0, 0, base_count + 0x30)
    put_sample(buffer, index, LAYOUT["KAI_SLOT_COMPLETE"],
               LAYOUT["KAI_KIRK_STATUS_PHASE1"], 0, pending, pending, 0, base_count + 0x430)
    if plan["ack_fixed_enable"]:
        cleared = plan["ack_fixed_value"] == LAYOUT["KAI_ACK_SUPERSET"]
        put_sample(buffer, index, LAYOUT["KAI_SLOT_ACK_FIXED"],
                   idle if cleared else LAYOUT["KAI_KIRK_STATUS_PHASE1"], 0,
                   0 if cleared else pending, 0 if cleared else pending,
                   0, base_count + 0x440)
    if plan["ack_status_enable"]:
        put_sample(buffer, index, LAYOUT["KAI_SLOT_ACK_STATUS"], idle, 0, 0, 0, 0,
                   base_count + 0x450)
    if plan["end_async_enable"]:
        put_sample(buffer, index, LAYOUT["KAI_SLOT_END_ASYNC"], idle, 0, 0, 0, 0,
                   base_count + 0x460)
    put_sample(buffer, index, LAYOUT["KAI_SLOT_FINAL"], idle, 0, 0, 0, 0,
               base_count + 0x470)
    put_sample(buffer, index, LAYOUT["KAI_SLOT_RESTORED"], idle, 0, 0, 0, 1,
               base_count + 0x480)

    digest_words = list(struct.unpack("<5I", BUILD.expected_sha1()))
    poison = [BUILD.guard_word(LAYOUT["KAI_GUARD_DST_POISON"], word)
              for word in range(LAYOUT["KAI_LINE_WORDS"])]
    put_row_line(buffer, index, "KAI_ROW_DEST_LINE",
                 digest_words + poison[LAYOUT["KAI_SHA1_DIGEST_WORDS"]:])
    for name, kind_macro in (
        ("KAI_ROW_GUARD_SRC_PRE", "KAI_GUARD_SRC_PRE"),
        ("KAI_ROW_GUARD_SRC_POST", "KAI_GUARD_SRC_POST"),
        ("KAI_ROW_GUARD_DST_PRE", "KAI_GUARD_DST_PRE"),
        ("KAI_ROW_GUARD_DST_POST", "KAI_GUARD_DST_POST"),
    ):
        put_row_line(buffer, index, name,
                     [BUILD.guard_word(LAYOUT[kind_macro], word)
                      for word in range(LAYOUT["KAI_LINE_WORDS"])])


def build_golden_record(manifest, asserting_kinds=None, start_clears=True,
                        ack_keeps_bit=False, precheck_status=0,
                        busclock_before=0x00000203):
    buffer = bytearray(LAYOUT["KAI_REC_SIZE"])
    buffer[0:8] = BUILD.RECORD_MAGIC
    put_u32(buffer, LAYOUT["KAI_REC_SCHEMA_VERSION"], BUILD.SCHEMA_VERSION)
    put_u32(buffer, LAYOUT["KAI_REC_PAYLOAD_VERSION"], BUILD.PAYLOAD_VERSION_NUMBER)
    for key, macro in (
        ("source_bundle_sha256", "KAI_REC_SOURCE_BUNDLE_SHA256"),
        ("sequence_words_sha256", "KAI_REC_SEQUENCE_WORDS_SHA256"),
        ("trace_profile_sha256", "KAI_REC_TRACE_PROFILE_SHA256"),
    ):
        digest = manifest[key].encode("ascii")
        buffer[LAYOUT[macro]:LAYOUT[macro] + 64] = digest
    buffer[LAYOUT["KAI_REC_EXPECTED_SHA1"]:
           LAYOUT["KAI_REC_EXPECTED_SHA1"] + 20] = BUILD.expected_sha1()

    buffer_base = 0x88200000
    scalars = {
        "KAI_REC_MODULE_UID": 0x04083F55,
        "KAI_REC_RECORD_ADDRESS": 0x88100000,
        "KAI_REC_BUFFER_BASE": buffer_base,
        "KAI_REC_BUFFER_SIZE": LAYOUT["KAI_BUFFER_BYTES"],
        "KAI_REC_SRC_DATA_BASE": buffer_base + LAYOUT["KAI_OFF_SRC_DATA"],
        "KAI_REC_SRC_DATA_PHYS":
            (buffer_base + LAYOUT["KAI_OFF_SRC_DATA"]) & LAYOUT["KAI_PHYS_MASK"],
        "KAI_REC_DST_DATA_BASE": buffer_base + LAYOUT["KAI_OFF_DST_DATA"],
        "KAI_REC_DST_DATA_PHYS":
            (buffer_base + LAYOUT["KAI_OFF_DST_DATA"]) & LAYOUT["KAI_PHYS_MASK"],
        "KAI_REC_SRC_GUARD_PRE_BASE": buffer_base + LAYOUT["KAI_OFF_SRC_GUARD_PRE"],
        "KAI_REC_SRC_GUARD_POST_BASE": buffer_base + LAYOUT["KAI_OFF_SRC_GUARD_POST"],
        "KAI_REC_DST_GUARD_PRE_BASE": buffer_base + LAYOUT["KAI_OFF_DST_GUARD_PRE"],
        "KAI_REC_DST_GUARD_POST_BASE": buffer_base + LAYOUT["KAI_OFF_DST_GUARD_POST"],
        "KAI_REC_INPUT_BYTES": LAYOUT["KAI_INPUT_BYTES"],
        "KAI_REC_INPUT_TOTAL_BYTES": LAYOUT["KAI_INPUT_TOTAL_BYTES"],
        "KAI_REC_KIRK_COMMAND": LAYOUT["KAI_KIRK_COMMAND_SHA1"],
        "KAI_REC_KIRK_BASE": LAYOUT["KAI_KIRK_BASE"],
        "KAI_REC_INTC_BASE": LAYOUT["KAI_INTC_BASE"],
        "KAI_REC_KIRK_IRQ_BIT": IRQ_BIT,
        "KAI_REC_SYSREG_BUSCLOCK_ADDR":
            LAYOUT["KAI_SYSREG_BASE"] + LAYOUT["KAI_SYSREG_OFF_BUSCLOCK"],
        "KAI_REC_BUSCLOCK_KIRK_BIT": LAYOUT["KAI_BUSCLOCK_KIRK_BIT"],
        "KAI_REC_BUSCLOCK_RESTORE_FAILED": 0,
        "KAI_REC_EXPECTED_CONFIG": LAYOUT["KAI_EXPECTED_CONFIG"],
        "KAI_REC_LEAF_START": 0x88000644,
        "KAI_REC_LEAF_END": 0x88000F34,
        "KAI_REC_ROW_COUNT": LAYOUT["KAI_ROW_COUNT"],
        "KAI_REC_ROW_SIZE": LAYOUT["KAI_ROW_SIZE"],
        "KAI_REC_REPEAT_COUNT": LAYOUT["KAI_REPEAT_COUNT"],
        "KAI_REC_COMPLETED_ROWS": LAYOUT["KAI_ROW_COUNT"],
        "KAI_REC_FATAL_STAGE": 0,
        "KAI_REC_FATAL_ROW": 0,
        "KAI_REC_RESTORE_FAILED": 0,
        "KAI_REC_KIRK_LEFT_NON_IDLE": 0,
        "KAI_REC_PENDING_LEFT_SET": 0,
        "KAI_REC_GUARD_FAILED": 0,
        "KAI_REC_HOST_IO_SKIPPED": 0,
        "KAI_REC_OUTPUT_OPEN_ATTEMPTED": 1,
        "KAI_REC_OUTPUT_OPEN_RESULT": 17,
        "KAI_REC_UNLOAD_PERMITTED": 1,
    }
    for macro, value in scalars.items():
        put_u32(buffer, LAYOUT[macro], value)

    for index in range(LAYOUT["KAI_ROW_COUNT"]):
        kind = index % LAYOUT["KAI_ROW_KIND_COUNT"]
        asserts = True if asserting_kinds is None else kind in asserting_kinds
        build_golden_row(buffer, index, asserts_irq=asserts,
                         start_clears=start_clears, ack_keeps_bit=ack_keeps_bit,
                         busclock_before=busclock_before)
        if precheck_status:
            put_row_u32(buffer, index, "KAI_ROW_PRECHECK_STATUS_1C", precheck_status)

    put_u32(buffer, LAYOUT["KAI_REC_RECORD_SIZE"], LAYOUT["KAI_REC_SIZE"])
    put_u32(buffer, LAYOUT["KAI_REC_END_MAGIC"], BUILD.END_MAGIC)
    reseal(buffer)
    return buffer


def reseal(buffer):
    put_u32(buffer, LAYOUT["KAI_REC_STRUCTURAL_CHECKSUM"], 0)
    put_u32(buffer, LAYOUT["KAI_REC_STRUCTURAL_CHECKSUM"], NORMALIZE.checksum(bytes(buffer)))
    return buffer


def test_golden_record_qualifies(manifest, golden):
    result = NORMALIZE.parse_record(bytes(golden), manifest)
    check(result["classification_claimed"] is True,
          f"golden record did not qualify: {result['anomalies']} {result['identity_errors']}")
    check(result["classification"] == NORMALIZE.CLASSIFICATION, "unexpected classification")
    check(result["anomalies"] == [], f"unexpected anomalies {result['anomalies']}")
    check(all(result["hypotheses"].values()), "a hypothesis did not hold on the golden record")
    check(result["raw_hex"] == bytes(golden).hex(), "raw bytes were not preserved")
    check(result["repetition_disagreements"] == [], "the golden repetitions disagree")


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
    def break_preconditions(buffer):
        # 0x02 is PHASE2_FINISH: outside KAI_STATUS_IDLE_MASK, so a device that
        # reads it before any KIRK write is not quiescent.  0x01 alone is the
        # measured idle value and is covered by its own test.
        put_row_u32(buffer, 0, "KAI_ROW_PRECHECK_STATUS_1C", 0x02)

    expect_anomaly(manifest, golden, break_preconditions,
                   "row0.preconditions_not_met", "hypothesis h1")

    def break_precondition_pending(buffer):
        put_row_u32(buffer, 2, "KAI_ROW_PRECHECK_INTC_RAW", IRQ_BIT)

    expect_anomaly(manifest, golden, break_precondition_pending,
                   "row2.preconditions_not_met", "hypothesis h1 pending")

    def break_latch_window(buffer):
        put_sample_field(buffer, 1, LAYOUT["KAI_SLOT_COMPLETE"], 6, 1)

    expect_anomaly(manifest, golden, break_latch_window,
                   "row1.latch_not_suspended_throughout", "hypothesis h2")

    def break_stages(buffer):
        stage = get_row_u32(buffer, 3, "KAI_ROW_STAGE_FLAGS")
        put_row_u32(buffer, 3, "KAI_ROW_STAGE_FLAGS",
                    stage & ~LAYOUT["KAI_STAGE_COMPLETE_SAMPLED"])

    expect_anomaly(manifest, golden, break_stages,
                   "row3.required_stages_not_reached", "hypothesis h3")

    def break_poll(buffer):
        put_row_u32(buffer, 4, "KAI_ROW_POLL_EXIT_REASON", LAYOUT["KAI_POLL_EXIT_COUNT"])

    expect_anomaly(manifest, golden, break_poll,
                   "row4.poll_did_not_end_on_status", "hypothesis h4")

    def break_plan(buffer):
        put_row_u32(buffer, 5, "KAI_ROW_ARM_ENABLE", 1)

    expect_anomaly(manifest, golden, break_plan,
                   "row5.conditional_writes_do_not_match_plan", "hypothesis h5")

    def break_idle(buffer):
        put_row_u32(buffer, 0, "KAI_ROW_FINAL_STATUS_1C", 0x22)

    expect_anomaly(manifest, golden, break_idle,
                   "row0.kirk_not_in_a_safe_state_at_restore", "hypothesis h6")

    def break_idle_pending(buffer):
        put_row_u32(buffer, 1, "KAI_ROW_FINAL_INTC_RAW", IRQ_BIT)
        put_row_u32(buffer, 1, "KAI_ROW_OBSERVATION_FLAGS",
                    get_row_u32(buffer, 1, "KAI_ROW_OBSERVATION_FLAGS")
                    | LAYOUT["KAI_OBS_PENDING_RAW_AT_FINAL"])

    expect_anomaly(manifest, golden, break_idle_pending,
                   "row1.kirk_not_in_a_safe_state_at_restore", "hypothesis h6 pending")

    def break_restore(buffer):
        put_row_u32(buffer, 6, "KAI_ROW_HOST_RESTORE_OK", 0)

    expect_anomaly(manifest, golden, break_restore,
                   "row6.latch_not_restored", "hypothesis h7")

    def break_result(buffer):
        put_row_u32(buffer, 7, "KAI_ROW_RESULT_AT_POLL_EXIT", 1)
        put_sample_field(buffer, 7, LAYOUT["KAI_SLOT_COMPLETE"], 1, 1)

    expect_anomaly(manifest, golden, break_result,
                   "row7.kirk_result_not_success", "hypothesis h8")

    def break_digest(buffer):
        put_u32(buffer, row_offset(8, "KAI_ROW_DEST_LINE"), 0xDEADBEEF)

    expect_anomaly(manifest, golden, break_digest,
                   "row8.digest_does_not_match_expected", "hypothesis h9")

    def break_digest_tail(buffer):
        put_u32(buffer, row_offset(9, "KAI_ROW_DEST_LINE") + 4 * 15, 0)

    expect_anomaly(manifest, golden, break_digest_tail,
                   "row9.digest_does_not_match_expected", "hypothesis h9 tail")

    def break_guard(buffer):
        put_u32(buffer, row_offset(10, "KAI_ROW_GUARD_DST_POST") + 8, 0)

    expect_anomaly(manifest, golden, break_guard,
                   "row10.guard_lines_not_intact", "hypothesis h10")

    def break_sample_consistency(buffer):
        put_sample_field(buffer, 11, LAYOUT["KAI_SLOT_COMPLETE"], 0, 0x22)

    expect_anomaly(manifest, golden, break_sample_consistency,
                   "row11.samples_inconsistent_with_scalars", "hypothesis h11")

    def break_untaken_slot(buffer):
        put_sample_field(buffer, 5, LAYOUT["KAI_SLOT_RECOVERY"], 0, 1)

    expect_anomaly(manifest, golden, break_untaken_slot,
                   "row5.samples_inconsistent_with_scalars", "hypothesis h11 untaken slot")

    def break_count(buffer):
        put_row_u32(buffer, 0, "KAI_ROW_COUNT_DELTA", 0x401)

    expect_anomaly(manifest, golden, break_count,
                   "row0.count_fences_inconsistent", "hypothesis h12")

    def break_repetitions(buffer):
        put_row_u32(buffer, 6, "KAI_ROW_FINAL_STATUS_1C", 0)
        put_row_u32(buffer, 0, "KAI_ROW_POLL_EXIT_REASON", LAYOUT["KAI_POLL_EXIT_STATUS"])
        put_sample_field(buffer, 6, LAYOUT["KAI_SLOT_COMPLETE"], 2, 0)
        put_row_u32(buffer, 6, "KAI_ROW_OBSERVATION_FLAGS",
                    get_row_u32(buffer, 6, "KAI_ROW_OBSERVATION_FLAGS")
                    & ~LAYOUT["KAI_OBS_PENDING_RAW_AT_COMPLETE"])

    result = expect_anomaly(manifest, golden, break_repetitions,
                            "record.repetitions_disagree", "hypothesis h13")
    check(result["hypotheses"]["h13_repetitions_agree"] is False,
          "the repetition hypothesis was not marked failed")

    def break_row_index(buffer):
        put_row_u32(buffer, 2, "KAI_ROW_ROW_INDEX", 7)

    expect_anomaly(manifest, golden, break_row_index,
                   "row2.row_index_mismatch", "row index")

    def break_completed(buffer):
        put_u32(buffer, LAYOUT["KAI_REC_COMPLETED_ROWS"], 3)

    expect_anomaly(manifest, golden, break_completed,
                   "record.completed_rows_less_than_row_count", "short run")

    def break_left_non_idle(buffer):
        put_u32(buffer, LAYOUT["KAI_REC_KIRK_LEFT_NON_IDLE"], 1)

    expect_anomaly(manifest, golden, break_left_non_idle,
                   "record.kirk_left_non_idle", "kirk left non idle")

    def break_pending_left(buffer):
        put_u32(buffer, LAYOUT["KAI_REC_PENDING_LEFT_SET"], 1)

    expect_anomaly(manifest, golden, break_pending_left,
                   "record.pending_left_set", "pending left set")

    def break_guard_flag(buffer):
        put_u32(buffer, LAYOUT["KAI_REC_GUARD_FAILED"], 1)

    expect_anomaly(manifest, golden, break_guard_flag,
                   "record.guard_failed", "guard failed flag")

    def break_busclock_enable(buffer):
        put_row_u32(buffer, 4, "KAI_ROW_BUSCLOCK_ENABLED_READ", 0x00000203)

    expect_anomaly(manifest, golden, break_busclock_enable,
                   "row4.precheck_taken_without_the_bus_clock", "hypothesis h16")

    def break_busclock_stage(buffer):
        stage = get_row_u32(buffer, 5, "KAI_ROW_STAGE_FLAGS")
        put_row_u32(buffer, 5, "KAI_ROW_STAGE_FLAGS",
                    stage & ~LAYOUT["KAI_STAGE_BUSCLOCK_ENABLED"])

    expect_anomaly(manifest, golden, break_busclock_stage,
                   "row5.precheck_taken_without_the_bus_clock", "hypothesis h16 stage")

    def break_busclock_restore(buffer):
        # Cleared bit 7 instead of restoring the exact observed value.
        put_row_u32(buffer, 6, "KAI_ROW_BUSCLOCK_RESTORED_READ",
                    get_row_u32(buffer, 6, "KAI_ROW_BUSCLOCK_BEFORE") | 0x80)

    expect_anomaly(manifest, golden, break_busclock_restore,
                   "row6.bus_clock_not_restored_to_its_observed_value", "hypothesis h17")

    def break_busclock_restore_stage(buffer):
        stage = get_row_u32(buffer, 7, "KAI_ROW_STAGE_FLAGS")
        put_row_u32(buffer, 7, "KAI_ROW_STAGE_FLAGS",
                    stage & ~LAYOUT["KAI_STAGE_BUSCLOCK_RESTORED"])

    expect_anomaly(manifest, golden, break_busclock_restore_stage,
                   "row7.bus_clock_not_restored_to_its_observed_value",
                   "hypothesis h17 stage")

    def break_record_busclock(buffer):
        put_u32(buffer, LAYOUT["KAI_REC_BUSCLOCK_RESTORE_FAILED"], 1)

    expect_anomaly(manifest, golden, break_record_busclock,
                   "record.busclock_restore_failed", "record bus-clock flag")

    def break_physical(buffer):
        put_u32(buffer, LAYOUT["KAI_REC_SRC_DATA_PHYS"], 0x08200000)

    expect_anomaly(manifest, golden, break_physical,
                   "record.source_physical_address_mismatch", "physical address")


# ------------------------------------------------------------- findings ----

def test_findings_are_reported_and_correct(manifest, golden):
    result = NORMALIZE.parse_record(bytes(golden), manifest)
    findings = result["findings"]

    q1 = findings["q1_irq_assertion_and_arm_pattern"]
    check(q1["rows_valid"] is True, "Q1 rows were not valid on the golden record")
    check(q1["conditioning"] == "asserts_regardless_of_arm_pattern",
          f"unexpected Q1 conditioning {q1['conditioning']}")
    check(all(value is True for value in q1["asserted_by_arm_pattern"].values()),
          "Q1 did not see an assertion for every arm pattern")

    q7 = findings["q7_end_processing_pattern"]
    check(q7["rows_valid"] is True, "Q7 rows were not valid on the golden record")
    matching = q7["matching_mask_equal_to_status"]
    check(len(matching) == LAYOUT["KAI_REPEAT_COUNT"],
          "Q7 did not report both repetitions of the matching ack")
    check(matching[0]["effect"] == "status_cleared/pending_cleared",
          f"unexpected matching-ack effect {matching[0]['effect']}")
    non_matching = q7["non_matching_mask_0x10"]
    check(non_matching[0]["effect"] == "status_unchanged/pending_still_set",
          f"unexpected non-matching-ack effect {non_matching[0]['effect']}")
    check(non_matching[0]["written_value"] == "0x00000010",
          "the non-matching ack value is not reported")
    superset = q7["superset_mask_0x33"]
    check(superset[0]["effect"] == "status_cleared/pending_cleared",
          f"unexpected superset-ack effect {superset[0]['effect']}")

    q8 = findings["q8_polled_shape"]
    check(q8["rows_valid"] is True, "Q8 rows were not valid on the golden record")
    check(q8["assertion"][0]["arm_written"] is False,
          "the polled rows are reported as armed")

    latency = findings["latency_count_deltas"]
    check(latency["context"] == "psplink_idle_not_canonical",
          "the latency finding is not labelled as PSPLink-idle")
    check(latency["by_kind"]["firmware"][0]["count_delta_start_to_complete"] == 0x400,
          "the latency finding does not carry the recorded delta")


def test_findings_report_a_conditioned_answer(manifest):
    """A record in which only the firmware arm pattern asserts must be read as
    'conditioned', and the claim must still be made: this is an answer, not a
    failure."""
    only_firmware = build_golden_record(manifest, asserting_kinds={
        LAYOUT["KAI_ROW_KIND_FIRMWARE"], LAYOUT["KAI_ROW_KIND_ARM_ONE"]})
    result = NORMALIZE.parse_record(bytes(only_firmware), manifest)
    check(result["classification_claimed"] is True,
          f"a conditioned answer blocked the claim: {result['anomalies']}")
    q1 = result["findings"]["q1_irq_assertion_and_arm_pattern"]
    check(q1["conditioning"] == "conditioned_on_arm_pattern",
          f"unexpected conditioning {q1['conditioning']}")
    check(q1["asserted_by_arm_pattern"]["arm_0x33"] is True, "arm 0x33 should assert")
    check(q1["asserted_by_arm_pattern"]["arm_0x00"] is False, "arm 0 should not assert")
    check(q1["asserted_by_arm_pattern"]["arm_absent_polled"] is False,
          "the polled row should not assert")

    none_assert = build_golden_record(manifest, asserting_kinds=set())
    result = NORMALIZE.parse_record(bytes(none_assert), manifest)
    check(result["classification_claimed"] is True,
          f"a never-asserts answer blocked the claim: {result['anomalies']}")
    check(result["findings"]["q1_irq_assertion_and_arm_pattern"]["conditioning"]
          == "never_asserts", "a never-asserting record was not classified as such")


def test_precondition_accepts_the_measured_idle_status(manifest):
    """HW-KIRK-ASYNC v1 read 0xBDE0001C == 1 at an idle PSPLink prompt.  That
    value must satisfy the precondition; any bit outside the idle mask must
    not."""
    idle = LAYOUT["KAI_STATUS_IDLE_MASK"]
    check(idle == 0x00000001, f"the idle mask is {idle:#x}, not the measured 0x1")

    accepted = build_golden_record(manifest, precheck_status=idle, ack_keeps_bit=True)
    result = NORMALIZE.parse_record(bytes(accepted), manifest)
    check(result["classification_claimed"] is True,
          f"the measured idle status blocked the claim: {result['anomalies'][:6]}")

    for bad in (0x02, 0x10, 0x11, 0x33, 0x20):
        rejected = bytearray(build_golden_record(manifest, ack_keeps_bit=True))
        put_row_u32(rejected, 0, "KAI_ROW_PRECHECK_STATUS_1C", bad)
        reseal(rejected)
        result = NORMALIZE.parse_record(bytes(rejected), manifest)
        check("row0.preconditions_not_met" in result["anomalies"],
              f"precheck status {bad:#x} was accepted")


def test_ack_keeping_the_finished_bit_is_a_finding_not_a_failure(manifest):
    """The device idles with PHASE1_FINISH set, so an acknowledge that leaves
    0xBDE0001C at 1 must still qualify and must be reported as a verdict."""
    record = build_golden_record(manifest, ack_keeps_bit=True)
    result = NORMALIZE.parse_record(bytes(record), manifest)
    check(result["classification_claimed"] is True,
          f"a kept finished bit blocked the claim: {result['anomalies'][:6]}")
    finding = result["findings"]["q7_end_processing_pattern"]["ack_leaves_status_finished_bit"]
    check(finding["summary"] == "kept_finished_bit",
          f"unexpected finished-bit summary {finding['summary']}")
    check(len(finding["rows"]) == 5 * LAYOUT["KAI_REPEAT_COUNT"],
          f"expected every status-acking row to be reported, got {len(finding['rows'])}")
    check(all(entry["status_after"] == "0x00000001" for entry in finding["rows"]),
          "the raw post-acknowledge status was not reported")
    check(result["rows"][0]["observations"]["final_status_exactly_zero"] is False,
          "the strict zero observation should be false when the bit is kept")
    check(result["rows"][0]["observations"]["final_state_safe"] is True,
          "the safety gate should still hold when only the idle-mask bit is set")

    cleared = NORMALIZE.parse_record(bytes(build_golden_record(manifest)), manifest)
    cleared_finding = (cleared["findings"]["q7_end_processing_pattern"]
                       ["ack_leaves_status_finished_bit"])
    check(cleared_finding["summary"] == "cleared_to_zero",
          f"unexpected cleared summary {cleared_finding['summary']}")


def test_start_not_clearing_status_is_reported_not_failed(manifest):
    """If 0x0C = 1 does not clear the status, the poll exit is on a stale value.
    The record must still qualify on digest-backed completion evidence, h14 must
    read false, and every Q1/Q7/Q8 finding must be labelled ambiguous."""
    record = build_golden_record(manifest, start_clears=False, ack_keeps_bit=True)
    result = NORMALIZE.parse_record(bytes(record), manifest)
    check(result["classification_claimed"] is True,
          f"an ambiguous start blocked the claim: {result['anomalies'][:6]}")
    check(result["hypotheses"]["h14_start_clears_status"] is False, "h14 should be false")
    check(result["hypotheses"]["h15_completion_evidence_sufficient"] is True,
          "h15 should hold on digest-backed evidence")
    check(result["hypothesis_gates_the_claim"]["h14_start_clears_status"] is False,
          "h14 must not gate the claim")
    check(result["hypothesis_gates_the_claim"]["h15_completion_evidence_sufficient"] is True,
          "h15 must gate the claim")
    check(result["completion_timing"] == NORMALIZE.COMPLETION_AMBIGUOUS,
          "the record-level completion timing is not ambiguous")
    check(result["completion_timing_ambiguous_rows"] == list(range(LAYOUT["KAI_ROW_COUNT"])),
          "every row should be flagged ambiguous")
    findings = result["findings"]
    check(findings["q1_irq_assertion_and_arm_pattern"]["conditioning"]
          == NORMALIZE.COMPLETION_AMBIGUOUS,
          "a conditioning conclusion was drawn from ambiguous samples")
    for key in ("q1_irq_assertion_and_arm_pattern", "q7_end_processing_pattern",
                "q8_polled_shape"):
        check(findings[key]["completion_timing"] == NORMALIZE.COMPLETION_AMBIGUOUS,
              f"{key} is not labelled ambiguous")
    check(findings["q1_irq_assertion_and_arm_pattern"]["rows"]["firmware_0x33"][0]
          ["started_status_1c"] == "0x00000001",
          "the started-sample status is not reported alongside the finding")

    # And with no digest to fall back on, the claim must be blocked outright.
    broken = bytearray(record)
    put_u32(broken, row_offset(0, "KAI_ROW_DEST_LINE"), 0xDEADBEEF)
    reseal(broken)
    blocked = NORMALIZE.parse_record(bytes(broken), manifest)
    check(blocked["classification_claimed"] is False,
          "an ambiguous start with no digest evidence still qualified")
    check("row0.completion_evidence_insufficient" in blocked["anomalies"],
          f"h15 did not fire: {blocked['anomalies'][:6]}")


def test_bus_clock_finding_is_reported(manifest):
    """The bus-clock state the module found, and whether it restored it, must be
    reported for every row - including the case where it was already on."""
    off = build_golden_record(manifest, busclock_before=0x00000203)
    result = NORMALIZE.parse_record(bytes(off), manifest)
    check(result["classification_claimed"] is True,
          f"the bus-clock golden did not qualify: {result['anomalies'][:6]}")
    finding = result["findings"]["bus_clock"]
    check(finding["register"] == "0xBC100050",
          f"unexpected bus-clock register {finding['register']}")
    check(finding["kirk_bit"] == "0x00000080", "unexpected KIRK bus-clock bit")
    check(len(finding["rows"]) == LAYOUT["KAI_ROW_COUNT"],
          "the bus-clock finding does not cover every row")
    check(finding["rows"][0]["kirk_clock_already_on"] is False,
          "the clock should read as off in this golden")
    check(finding["rows"][0]["restored_exactly"] is True, "the exact restore was not reported")
    check(result["rows"][0]["observations"]["bus_clock_was_already_on_at_entry"] is False,
          "the already-on observation is wrong")

    # If the clock arrived enabled, the exact-value restore must leave it
    # enabled - restoring must never be a blind clear.
    on = build_golden_record(manifest, busclock_before=0x00000283)
    result = NORMALIZE.parse_record(bytes(on), manifest)
    check(result["classification_claimed"] is True,
          f"an already-on bus clock blocked the claim: {result['anomalies'][:6]}")
    finding = result["findings"]["bus_clock"]
    check(finding["rows"][0]["kirk_clock_already_on"] is True,
          "the already-on case was not detected")
    check(finding["rows"][0]["restored_readback"] == "0x00000283",
          "the restore did not put back the observed value")
    check(result["rows"][0]["observations"]["bus_clock_was_already_on_at_entry"] is True,
          "the already-on observation is wrong")


def test_findings_survive_a_blocked_claim(manifest, golden):
    buffer = bytearray(golden)
    put_row_u32(buffer, 0, "KAI_ROW_HOST_RESTORE_OK", 0)
    reseal(buffer)
    result = NORMALIZE.parse_record(bytes(buffer), manifest)
    check(result["classification_claimed"] is False, "the claim was not blocked")
    q1 = result["findings"]["q1_irq_assertion_and_arm_pattern"]
    check(q1["rows_valid"] is False, "Q1 rows_valid was not lowered")
    check(q1["conditioning"] == "asserts_regardless_of_arm_pattern",
          "the finding itself disappeared when the claim was blocked")
    check(len(q1["rows"]["firmware_0x33"]) == LAYOUT["KAI_REPEAT_COUNT"],
          "the raw per-row view disappeared when the claim was blocked")


# ------------------------------------------------------------- structure ---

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
    corrupt[LAYOUT["KAI_REC_ROWS"] + 8] ^= 0xFF
    expect_envelope(corrupt, "corrupted row byte", "structural checksum mismatch")

    altered = bytearray(golden)
    put_u32(altered, LAYOUT["KAI_REC_STRUCTURAL_CHECKSUM"],
            get_u32(altered, LAYOUT["KAI_REC_STRUCTURAL_CHECKSUM"]) ^ 1)
    expect_envelope(altered, "altered checksum", "structural checksum mismatch")

    bad_magic = bytearray(golden)
    bad_magic[0:8] = b"PSPXXXXX"[:8]
    reseal(bad_magic)
    expect_envelope(bad_magic, "bad magic", "record magic mismatch")

    bad_end = bytearray(golden)
    put_u32(bad_end, LAYOUT["KAI_REC_END_MAGIC"], 0)
    reseal(bad_end)
    expect_envelope(bad_end, "bad end magic", "end magic mismatch")

    bad_size = bytearray(golden)
    put_u32(bad_size, LAYOUT["KAI_REC_RECORD_SIZE"], LAYOUT["KAI_REC_SIZE"] - 4)
    reseal(bad_size)
    expect_envelope(bad_size, "bad embedded size", "embedded record size mismatch")

    reserved = bytearray(golden)
    put_u32(reserved, LAYOUT["KAI_REC_RESERVED"], 1)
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

    forged = bytearray(golden)
    forged[LAYOUT["KAI_REC_EXPECTED_SHA1"]] ^= 0xFF
    reseal(forged)
    result = NORMALIZE.parse_record(bytes(forged), manifest)
    check("embedded expected SHA-1 does not match this source tree" in result["identity_errors"],
          "a forged embedded digest was not detected")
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
            [sys.executable, str(HERE / "normalize_kirk_async_irq_probe.py"), str(raw_path),
             "--manifest", str(manifest_path), "--output", str(good_output)],
            capture_output=True, text=True, check=False,
        )
        check(result.returncode == 0, f"normalizer CLI failed: {result.stderr}")
        if good_output.exists():
            payload = json.loads(good_output.read_text(encoding="utf-8"))
            check(payload["classification_claimed"] is True, "CLI run did not qualify")

        alias_result = subprocess.run(
            [sys.executable, str(HERE / "normalize_kirk_async_irq_probe.py"), str(raw_path),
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
    test_row_plan_answers_the_questions()
    test_input_block_matches_kirk_command11()
    test_build_id_header_matches_sources()
    test_inspector_accepts_the_linked_payload()
    test_leaf_mutations_are_rejected()
    test_module_wide_mmio_scan_is_not_vacuous()
    test_prx_carries_the_same_leaf()
    test_golden_record_qualifies(manifest, golden)
    test_hypothesis_failures(manifest, golden)
    test_findings_are_reported_and_correct(manifest, golden)
    test_findings_report_a_conditioned_answer(manifest)
    test_precondition_accepts_the_measured_idle_status(manifest)
    test_ack_keeping_the_finished_bit_is_a_finding_not_a_failure(manifest)
    test_start_not_clearing_status_is_reported_not_failed(manifest)
    test_bus_clock_finding_is_reported(manifest)
    test_findings_survive_a_blocked_claim(manifest, golden)
    test_structural_failures(golden)
    test_manifest_identity_blocks_the_claim(manifest, golden)
    test_output_alias_is_rejected(golden, MANIFEST)

    if FAILURES:
        for failure in FAILURES:
            print(f"FAIL {failure}", file=sys.stderr)
        print(f"{len(FAILURES)} of {CHECKS[0]} checks failed", file=sys.stderr)
        return 1
    print(f"kirk async irq probe: {CHECKS[0]} checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
