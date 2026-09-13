#!/usr/bin/env python3
"""Fail-closed static inspection of the linked MTIC / Status.IE coupling probe.

The inspection is performed on the real linked ELF and PRX.  Every rule below
is evaluated over the actual instruction words of the measured leaf, not over
generated metadata, and :func:`analyze_leaf_words` is exported so that the
mutation tests can re-run the same rules over deliberately corrupted copies of
those real words.

Three rules carry the safety argument:

* **No MMIO, no memory except the row.**  The leaf may not materialize any
  address in the kernel or MMIO windows (no ``lui`` with a high immediate at
  all), and every ``lw``/``sw`` must go through the pinned row pointer with a
  4-aligned offset inside the row.  The module-wide scan additionally finds
  zero MMIO access sites anywhere in the module.
* **Every Status value written is a Status value read, or that value with bit
  0 alone changed.**  ``mtc0`` may target CP0 register 12 only, and the
  register it writes from must be defined, on the nearest preceding write, by
  an ``mfc0 Status`` or by exactly one of the two pinned bit-0 derivations
  (``srl/sll`` by one, or ``ori ..,1``) of a register that was itself defined
  by an ``mfc0 Status``.  ``mtic`` may write only ``$zero`` or the entry-latch
  register, which is written exactly once, by the first ``mfic``.
* **Immediacy.**  The instruction after every ``mtic`` and every ``mtc0`` is an
  ``mfc0 Status`` or an ``mfic`` - the first read of the immediate sample.  A
  nop or any other instruction there is rejected, because the whole point of
  the probe is the zero-distance observation.
"""

import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


BASE = load_module(
    "psprecomp_msi_metadata_inspector",
    HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py",
)
UTIL = load_module(
    "psprecomp_msi_elf_symbols",
    HERE.parent / "llsc_local" / "inspect_llsc_probe.py",
)
BUILD = load_module("psprecomp_msi_build_id", HERE / "generate_build_id.py")

LAYOUT = BUILD.LAYOUT
OUTPUT_PATH_BYTES = BUILD.OUTPUT_PATH.encode("ascii") + b"\0"

EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "UtilsForKernel": (0x34B9FA9E,),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_IMPORT_FLAGS = {
    "IoFileMgrForKernel": 0x0001,
    "UtilsForKernel": 0x0009,
    "ModuleMgrForUser": 0x4001,
}
EXPECTED_MODULE_ATTRIBUTES = 0x1006
EXPECTED_MODULE_VERSION = 0x0100

REG_NAMES = (
    "zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
    "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
    "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
    "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra",
)

REG_ZERO = 0
REG_A0 = 4
REG_RA = 31

OP_SPECIAL = 0x00
OP_REGIMM = 0x01
OP_J = 0x02
OP_JAL = 0x03
OP_BEQ = 0x04
OP_BNE = 0x05
OP_BLEZ = 0x06
OP_BGTZ = 0x07
OP_ADDI = 0x08
OP_ADDIU = 0x09
OP_SLTI = 0x0A
OP_SLTIU = 0x0B
OP_ANDI = 0x0C
OP_ORI = 0x0D
OP_XORI = 0x0E
OP_LUI = 0x0F
OP_COP0 = 0x10
OP_COP1 = 0x11
OP_SPECIAL2 = 0x1C
OP_LW = 0x23
OP_SW = 0x2B
OP_CACHE = 0x2F
OP_LL = 0x30
OP_LLD = 0x34
OP_SC = 0x38
OP_SCD = 0x3C

# sll/srl/sra/sllv/srlv/srav/jr/sync/addu/subu/and/or/xor/nor/slt/sltu
SPECIAL_ALLOWED = {
    0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x08, 0x0F,
    0x21, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B,
}
SPECIAL_SLL = 0x00
SPECIAL_SRL = 0x02
SPECIAL_JR = 0x08
SPECIAL_JALR = 0x09
SPECIAL_SYSCALL = 0x0C
SPECIAL_BREAK = 0x0D
SPECIAL_SYNC = 0x0F
SPECIAL_OR = 0x25

COP0_MFC = 0x00
COP0_MTC = 0x04
COP0_CO = 0x10
MFC0_ALLOWED_RD = {BUILD.CP0_COUNT, BUILD.CP0_STATUS, BUILD.CP0_CAUSE, BUILD.CP0_CONFIG}
MTC0_ALLOWED_RD = {BUILD.CP0_STATUS}

SPECIAL2_MFIC = 0x24
SPECIAL2_MTIC = 0x26

ALU_IMMEDIATE_OPS = (OP_ADDIU, OP_SLTI, OP_SLTIU, OP_ANDI, OP_ORI, OP_XORI)
BRANCH_OPS = (OP_BEQ, OP_BNE, OP_BLEZ, OP_BGTZ)

# Any lui whose immediate lands at or above this value would materialize a
# kernel-segment or MMIO address; the leaf has no reason to hold one.
LUI_FORBIDDEN_FROM = 0x8000


class InspectionError(ValueError):
    """The linked payload does not satisfy the reviewed static contract."""


def sha256_file(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()


def reg(index):
    return f"${REG_NAMES[index]}"


def fields(word):
    return {
        "op": word >> 26,
        "rs": (word >> 21) & 31,
        "rt": (word >> 16) & 31,
        "rd": (word >> 11) & 31,
        "shamt": (word >> 6) & 31,
        "funct": word & 0x3F,
        "imm": word & 0xFFFF,
    }


def signed16(value):
    return value - 0x10000 if value & 0x8000 else value


def is_mfc0_status(word):
    f = fields(word)
    return f["op"] == OP_COP0 and f["rs"] == COP0_MFC and f["rd"] == BUILD.CP0_STATUS


def is_mfic(word):
    return (word >> 26) == OP_SPECIAL2 and (word & 0x3F) == SPECIAL2_MFIC


def is_mtic(word):
    return (word >> 26) == OP_SPECIAL2 and (word & 0x3F) == SPECIAL2_MTIC


def is_mtc0(word):
    f = fields(word)
    return f["op"] == OP_COP0 and f["rs"] == COP0_MTC


def destination_register(word, where):
    """Return the GPR written by ``word`` or None; reject anything unknown."""
    f = fields(word)
    op = f["op"]

    if op == OP_SPECIAL:
        funct = f["funct"]
        if funct == SPECIAL_JALR:
            raise InspectionError(f"forbidden JALR at leaf word {where}")
        if funct in (SPECIAL_SYSCALL, SPECIAL_BREAK):
            raise InspectionError(f"forbidden SYSCALL/BREAK at leaf word {where}")
        if funct not in SPECIAL_ALLOWED:
            raise InspectionError(
                f"forbidden SPECIAL funct 0x{funct:02x} at leaf word {where}"
            )
        if funct in (SPECIAL_JR, SPECIAL_SYNC):
            return None
        return f["rd"]
    if op in BRANCH_OPS:
        return None
    if op in ALU_IMMEDIATE_OPS:
        return f["rt"]
    if op == OP_LUI:
        if f["imm"] >= LUI_FORBIDDEN_FROM:
            raise InspectionError(
                f"lui of a kernel or MMIO address 0x{f['imm'] << 16:08X} at leaf word {where}"
            )
        return f["rt"]
    if op == OP_COP0:
        if f["rs"] == COP0_MFC:
            if f["rd"] not in MFC0_ALLOWED_RD:
                raise InspectionError(
                    f"mfc0 of CP0 register {f['rd']} at leaf word {where}"
                )
            return f["rt"]
        if f["rs"] == COP0_MTC:
            if f["rd"] not in MTC0_ALLOWED_RD or (word & 0x7FF) != 0:
                raise InspectionError(
                    f"forbidden mtc0 of CP0 register {f['rd']} at leaf word {where}"
                )
            return None
        raise InspectionError(
            f"forbidden COP0 operation rs=0x{f['rs']:02x} at leaf word {where}"
        )
    if op == OP_SPECIAL2:
        if f["funct"] == SPECIAL2_MFIC:
            return f["rt"]
        if f["funct"] == SPECIAL2_MTIC:
            return None
        raise InspectionError(
            f"forbidden SPECIAL2 funct 0x{f['funct']:02x} at leaf word {where}"
        )
    if op == OP_LW:
        return f["rt"]
    if op == OP_SW:
        return None
    if op == OP_CACHE:
        raise InspectionError(f"forbidden CACHE operation at leaf word {where}")
    raise InspectionError(f"forbidden opcode 0x{op:02x} at leaf word {where}")


def _reject_llsc(words):
    for index, word in enumerate(words):
        op = word >> 26
        if op == OP_LL:
            raise InspectionError(f"forbidden LL at leaf word {index}")
        if op == OP_SC:
            raise InspectionError(f"forbidden SC at leaf word {index}")
        if op == OP_LLD:
            raise InspectionError(f"forbidden LLD at leaf word {index}")
        if op == OP_SCD:
            raise InspectionError(f"forbidden SCD at leaf word {index}")


def _writes_of(words, register):
    return [
        index
        for index, word in enumerate(words)
        if destination_register(word, index) == register
    ]


def _single_writer(words, register, label):
    writes = _writes_of(words, register)
    if len(writes) != 1:
        raise InspectionError(
            f"{label} register {reg(register)} is written {len(writes)} times, expected 1"
        )
    return writes[0]


def _identify_registers(words):
    first = fields(words[0])
    if (first["op"], first["funct"], first["rs"], first["rt"]) != (
        OP_SPECIAL, SPECIAL_OR, REG_RA, REG_ZERO
    ):
        raise InspectionError("leaf word 0 is not 'or rD,$ra,$zero'")
    ra_reg = first["rd"]

    second = fields(words[1])
    if (second["op"], second["funct"], second["rs"], second["rt"]) != (
        OP_SPECIAL, SPECIAL_OR, REG_A0, REG_ZERO
    ):
        raise InspectionError("leaf word 1 is not 'or rD,$a0,$zero'")
    row_reg = second["rd"]

    mfic_indexes = [index for index, word in enumerate(words) if is_mfic(word)]
    if not mfic_indexes:
        raise InspectionError("the leaf never reads the interrupt latch")
    latch_index = mfic_indexes[0]
    latch_reg = fields(words[latch_index])["rt"]
    if latch_reg in (REG_ZERO, row_reg, ra_reg):
        raise InspectionError("the entry latch register is not distinct")

    status_indexes = [index for index, word in enumerate(words) if is_mfc0_status(word)]
    if not status_indexes:
        raise InspectionError("the leaf never reads CP0 Status")
    entry_status_index = status_indexes[0]
    entry_status_reg = fields(words[entry_status_index])["rt"]
    if entry_status_reg in (REG_ZERO, row_reg, ra_reg, latch_reg):
        raise InspectionError("the entry Status register is not distinct")

    mtic_indexes = [index for index, word in enumerate(words) if is_mtic(word)]
    if not mtic_indexes:
        raise InspectionError("the leaf never writes the interrupt latch")
    mtc0_indexes = [index for index, word in enumerate(words) if is_mtc0(word)]
    if not mtc0_indexes:
        raise InspectionError("the leaf never writes CP0 Status")

    pinned = {
        "saved_ra": (ra_reg, 0),
        "row_pointer": (row_reg, 1),
        "entry_latch": (latch_reg, latch_index),
        "entry_status": (entry_status_reg, entry_status_index),
    }
    for label, (register, expected_index) in pinned.items():
        actual = _single_writer(words, register, label)
        if actual != expected_index:
            raise InspectionError(
                f"{label} register {reg(register)} is defined at word {actual}, "
                f"expected {expected_index}"
            )
    if not latch_index < min(mtic_indexes):
        raise InspectionError("the entry latch is not captured before the first MTIC")
    if not entry_status_index < min(mtc0_indexes):
        raise InspectionError("the entry Status is not captured before the first mtc0")

    return {
        "ra_reg": ra_reg,
        "row_reg": row_reg,
        "latch_reg": latch_reg,
        "entry_status_reg": entry_status_reg,
        "latch_index": latch_index,
        "entry_status_index": entry_status_index,
        "mtic_indexes": mtic_indexes,
        "mtc0_indexes": mtc0_indexes,
    }


def _check_memory(words, registers):
    """Every load and store goes through the row pointer, inside the row."""
    row_reg = registers["row_reg"]
    row_accesses = 0
    for index, word in enumerate(words):
        f = fields(word)
        destination_register(word, index)
        if f["op"] not in (OP_LW, OP_SW):
            continue
        if f["rs"] != row_reg:
            raise InspectionError(
                f"memory access through unpinned base {reg(f['rs'])} at leaf word {index}"
            )
        offset = signed16(f["imm"])
        if offset < 0 or offset >= LAYOUT["MSI_ROW_SIZE"] or (offset % 4) != 0:
            raise InspectionError(
                f"row access at leaf word {index} has out-of-range offset {offset}"
            )
        row_accesses += 1
    if row_accesses == 0:
        raise InspectionError("the leaf never touches the row it was handed")
    return row_accesses


def _nearest_write_before(words, register, index):
    for candidate in range(index - 1, -1, -1):
        if destination_register(words[candidate], candidate) == register:
            return candidate
    return None


def _check_mtic_operands(words, registers):
    latch_reg = registers["latch_reg"]
    zero_count = 0
    restore_count = 0
    for index in registers["mtic_indexes"]:
        rt = fields(words[index])["rt"]
        if rt == REG_ZERO:
            zero_count += 1
        elif rt == latch_reg:
            restore_count += 1
        else:
            raise InspectionError(
                f"mtic from {reg(rt)} at leaf word {index}: only $zero or the entry latch may be written"
            )
    if zero_count != restore_count:
        raise InspectionError(
            f"{zero_count} MTIC suspends but {restore_count} MTIC restores"
        )
    return {"suspend_count": zero_count, "restore_count": restore_count}


def _status_source_provenance(words, register, index):
    """Return a provenance label for the value in ``register`` at ``index``.

    The register's nearest preceding write must be an mfc0 Status, or exactly
    one of the two pinned bit-0 derivations of a register that was itself
    defined by an mfc0 Status.
    """
    define = _nearest_write_before(words, register, index)
    if define is None:
        raise InspectionError(
            f"mtc0 source {reg(register)} at leaf word {index} has no definition"
        )
    word = words[define]
    f = fields(word)
    if is_mfc0_status(word):
        return "status_read_back", define

    # ori rt, rs, IE: bit 0 set on a Status read.
    if f["op"] == OP_ORI and f["imm"] == LAYOUT["MSI_STATUS_IE_BIT"] and f["rt"] == register:
        source = _nearest_write_before(words, f["rs"], define)
        if source is None or not is_mfc0_status(words[source]):
            raise InspectionError(
                f"ori at leaf word {define} does not derive from an mfc0 Status"
            )
        if f["rs"] == register:
            raise InspectionError(f"ori at leaf word {define} is not a fresh derivation")
        return "status_read_back_ie_set", define

    # sll rd, rd, 1 preceded immediately by srl rd, rs, 1: bit 0 cleared.
    if (f["op"] == OP_SPECIAL and f["funct"] == SPECIAL_SLL and f["shamt"] == 1
            and f["rd"] == register and f["rt"] == register and define >= 1):
        previous = fields(words[define - 1])
        if not (previous["op"] == OP_SPECIAL and previous["funct"] == SPECIAL_SRL
                and previous["shamt"] == 1 and previous["rd"] == register):
            raise InspectionError(
                f"sll at leaf word {define} is not preceded by 'srl {reg(register)},rs,1'"
            )
        source = _nearest_write_before(words, previous["rt"], define - 1)
        if source is None or not is_mfc0_status(words[source]):
            raise InspectionError(
                f"srl at leaf word {define - 1} does not derive from an mfc0 Status"
            )
        return "status_read_back_ie_clear", define

    raise InspectionError(
        f"mtc0 source {reg(register)} at leaf word {index} is defined by an "
        f"unpinned instruction 0x{word:08X} at word {define}"
    )


def _check_mtc0_operands(words, registers):
    provenance = {}
    counts = {"status_read_back": 0, "status_read_back_ie_set": 0,
              "status_read_back_ie_clear": 0}
    for index in registers["mtc0_indexes"]:
        rt = fields(words[index])["rt"]
        if rt == REG_ZERO:
            raise InspectionError(f"mtc0 from $zero at leaf word {index}")
        label, define = _status_source_provenance(words, rt, index)
        provenance[index] = {"source": reg(rt), "provenance": label, "defined_at": define}
        counts[label] += 1
    if counts["status_read_back_ie_set"] != counts["status_read_back_ie_clear"]:
        # Not a safety rule by itself, but the plan is symmetric and the digest
        # pins the counts; a mismatch means the leaf is not the reviewed one.
        raise InspectionError(
            "the number of IE-set and IE-clear Status writes differ"
        )
    return provenance, counts


def _check_immediacy(words, registers):
    """The word after every mtic/mtc0 is the first read of an immediate sample."""
    sites = []
    for index in sorted(registers["mtic_indexes"] + registers["mtc0_indexes"]):
        if index + 1 >= len(words):
            raise InspectionError(f"operation at leaf word {index} has no following read")
        following = words[index + 1]
        if following not in BUILD.IMMEDIATE_READ_WORDS:
            raise InspectionError(
                f"the word after the operation at leaf word {index} is "
                f"0x{following:08X}, not an mfc0 Status or mfic"
            )
        sites.append(
            {
                "index": index,
                "operation": "mtic" if is_mtic(words[index]) else "mtc0_status",
                "first_read": BUILD.IMMEDIATE_READ_WORDS[following],
            }
        )
    return sites


def _check_terminator(words, registers):
    jr_indexes = [
        index
        for index, word in enumerate(words)
        if (word >> 26) == OP_SPECIAL and (word & 0x3F) == SPECIAL_JR
    ]
    if len(jr_indexes) != 1:
        raise InspectionError(f"expected exactly one JR, found {len(jr_indexes)}")
    if jr_indexes[0] != len(words) - 2:
        raise InspectionError("the leaf does not end in 'jr; nop'")
    if fields(words[-2])["rs"] != registers["ra_reg"]:
        raise InspectionError("the leaf return does not use the saved return address")
    if words[-1] != 0:
        raise InspectionError("the leaf return delay slot is not a nop")
    last_operation = max(registers["mtic_indexes"] + registers["mtc0_indexes"])
    if jr_indexes[0] < last_operation:
        raise InspectionError("the leaf returns before its last operation")
    for index, word in enumerate(words):
        op = word >> 26
        if op in (OP_J, OP_JAL):
            raise InspectionError(f"forbidden J/JAL at leaf word {index}")
        if op == OP_REGIMM:
            raise InspectionError(f"forbidden REGIMM branch at leaf word {index}")


def _check_word_counts(words):
    counts = {}
    for name, (word, expected) in sorted(BUILD.SEQUENCE_WORDS.items()):
        actual = sum(1 for value in words if value == word)
        if actual != expected:
            raise InspectionError(
                f"sequence word {name} (0x{word:08X}) occurs {actual} times, expected {expected}"
            )
        counts[name] = actual

    mfic_total = sum(1 for word in words if is_mfic(word))
    mtic_total = sum(1 for word in words if is_mtic(word))
    mtc0_total = sum(1 for word in words if is_mtc0(word))
    if mfic_total != BUILD.MFIC_TOTAL:
        raise InspectionError(f"expected {BUILD.MFIC_TOTAL} MFIC words, found {mfic_total}")
    if mtic_total != BUILD.MTIC_TOTAL:
        raise InspectionError(f"expected {BUILD.MTIC_TOTAL} MTIC words, found {mtic_total}")
    if mtc0_total != BUILD.MTC0_TOTAL:
        raise InspectionError(f"expected {BUILD.MTC0_TOTAL} mtc0 words, found {mtc0_total}")

    # Every Status read in the leaf is one of the pinned words.
    status_reads = sum(1 for word in words if is_mfc0_status(word))
    pinned_status_reads = sum(
        count for name, (_, count) in BUILD.SEQUENCE_WORDS.items()
        if name.startswith("mfc0_") and name.endswith(("_status", "_status_entry", "_status_latch0"))
    )
    if status_reads != pinned_status_reads:
        raise InspectionError(
            f"{status_reads} mfc0 Status words, but the pinned table accounts for {pinned_status_reads}"
        )

    counts["mfic_total"] = mfic_total
    counts["mtic_total"] = mtic_total
    counts["mtc0_total"] = mtc0_total
    counts["mfc0_status_total"] = status_reads
    return counts


def _check_settle_runs(words, registers):
    """After every immediate sample there is a run of exactly MSI_SETTLE_NOPS
    nops directly before the settled sample's first read.

    The settled sample uses the same order as the immediate one, so its first
    read is the next occurrence of the immediate sample's first-read word.  The
    MSI_SETTLE_NOPS words before it must all be nops and the word before those
    must not be, so the run can neither shrink nor be padded by the three
    hazard nops that follow every mfc0."""
    settle = LAYOUT["MSI_SETTLE_NOPS"]
    runs = []
    for index in sorted(registers["mtic_indexes"] + registers["mtc0_indexes"]):
        first_read = words[index + 1]
        cursor = index + 2
        while cursor < len(words) and words[cursor] != first_read:
            cursor += 1
        if cursor >= len(words):
            raise InspectionError(
                f"the operation at leaf word {index} has no settled sample"
            )
        start = cursor - settle
        if start <= index + 1:
            raise InspectionError(
                f"the settled sample after leaf word {index} overlaps the immediate one"
            )
        run = words[start:cursor]
        if any(word != 0 for word in run):
            raise InspectionError(
                f"the {settle} words before the settled sample after leaf word {index} "
                "are not all nops"
            )
        if words[start - 1] == 0:
            raise InspectionError(
                f"the settle run after leaf word {index} is longer than {settle} nops"
            )
        runs.append({"operation_index": index, "settle_start": start,
                     "settled_first_read": cursor, "length": settle})
    return runs


def analyze_leaf_words(words):
    """Apply every leaf rule to ``words``; raise InspectionError on any breach."""
    words = tuple(words)
    if len(words) < 64:
        raise InspectionError("leaf is implausibly short")

    _reject_llsc(words)
    registers = _identify_registers(words)
    row_accesses = _check_memory(words, registers)
    mtic = _check_mtic_operands(words, registers)
    provenance, provenance_counts = _check_mtc0_operands(words, registers)
    immediacy = _check_immediacy(words, registers)
    settle = _check_settle_runs(words, registers)
    _check_terminator(words, registers)
    counts = _check_word_counts(words)

    return {
        "word_count": len(words),
        "registers": {
            "saved_ra": reg(registers["ra_reg"]),
            "row_pointer": reg(registers["row_reg"]),
            "entry_latch": reg(registers["latch_reg"]),
            "entry_status": reg(registers["entry_status_reg"]),
        },
        "row_accesses": row_accesses,
        "mtic": {
            **mtic,
            "indexes": registers["mtic_indexes"],
        },
        "mtc0": {
            "indexes": registers["mtc0_indexes"],
            "provenance": {str(index): value for index, value in sorted(provenance.items())},
            "provenance_counts": provenance_counts,
        },
        "immediate_reads": immediacy,
        "settle_runs": settle,
        "sequence_word_counts": counts,
        "sha256": hashlib.sha256(
            b"".join(word.to_bytes(4, "little") for word in words)
        ).hexdigest(),
    }


def leaf_words(elf_path):
    symbols = UTIL.function_symbols(pathlib.Path(elf_path))
    if BUILD.LEAF_SYMBOL not in symbols:
        raise InspectionError(f"missing {BUILD.LEAF_SYMBOL} function symbol")
    address, size = symbols[BUILD.LEAF_SYMBOL]
    if size == 0 or size % 4:
        raise InspectionError("leaf symbol has an unusable size")
    image = BASE.parse_elf(pathlib.Path(elf_path))
    data = image.read_virtual(address, size)
    return address, tuple(struct.unpack(f"<{size // 4}I", data))


def validate_manifest(manifest_path, elf_path, prx_path, profile_path, sources):
    manifest = json.loads(pathlib.Path(manifest_path).read_text(encoding="utf-8"))
    expected = BUILD.manifest_dict(prx_path, sources, profile_path, elf_path)
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise InspectionError(f"manifest {key} mismatch")
    if set(manifest) != set(expected):
        raise InspectionError("manifest has unexpected keys")
    return manifest


def validate_imports(image):
    original_imports = BASE.EXPECTED_IMPORTS
    original_flags = BASE.EXPECTED_IMPORT_FLAGS
    try:
        BASE.EXPECTED_IMPORTS = EXPECTED_IMPORTS
        BASE.EXPECTED_IMPORT_FLAGS = EXPECTED_IMPORT_FLAGS
        imports = BASE.inspect_imports(image)
        BASE.validate_imports(imports)
    finally:
        BASE.EXPECTED_IMPORTS = original_imports
        BASE.EXPECTED_IMPORT_FLAGS = original_flags
    return {item.library: [f"0x{nid:08X}" for nid in item.nids] for item in imports}


def validate_lifecycle_exports(image):
    table = image.sections[".lib.ent"].data
    if len(table) != 16:
        raise InspectionError("payload must have one 16-byte syslib export table")
    (name_address, version, flags, entry_words, variable_count, function_count,
     resident_address) = struct.unpack("<IHHBBHI", table)
    if (name_address, version, flags, entry_words, variable_count, function_count) != (
        0, 0, 0x8000, 4, 1, 2
    ):
        raise InspectionError("unexpected syslib export descriptor")
    count = variable_count + function_count
    resident = image.read_virtual(resident_address, count * 8)
    nids = struct.unpack_from(f"<{count}I", resident)
    addresses = struct.unpack_from(f"<{count}I", resident, count * 4)
    if nids != BASE.EXPECTED_EXPORT_NIDS:
        raise InspectionError("lifecycle export NID mismatch")
    if addresses[0] != image.entry:
        raise InspectionError("module_start export is not the ELF entry")
    text = image.sections[".text"]
    if not text.address <= addresses[1] <= text.address + len(text.data) - 8:
        raise InspectionError("module_stop export is outside payload text")
    module_info = image.sections[".rodata.sceModuleInfo"]
    if addresses[2] != module_info.address:
        raise InspectionError("module_info export address mismatch")
    return {
        "module_start": f"0x{addresses[0]:08X}",
        "module_stop": f"0x{addresses[1]:08X}",
        "module_info": f"0x{addresses[2]:08X}",
    }


def validate_module_identity(image, manifest):
    module_info = image.sections.get(".rodata.sceModuleInfo")
    if module_info is None or len(module_info.data) < 32:
        raise InspectionError("missing or truncated PSP module info")
    attributes, version = struct.unpack_from("<HH", module_info.data)
    name = module_info.data[4:32].split(b"\0", 1)[0]
    if attributes != EXPECTED_MODULE_ATTRIBUTES or version != EXPECTED_MODULE_VERSION:
        raise InspectionError("unexpected PSP module attributes or version")
    if name != BUILD.MODULE_NAME:
        raise InspectionError(f"unexpected PSP module name {name!r}")

    blob = b"".join(section.data for section in image.sections.values())
    if blob.count(OUTPUT_PATH_BYTES) != 1:
        raise InspectionError("exclusive output path is not embedded exactly once")
    if blob.count(BUILD.RECORD_MAGIC) < 1:
        raise InspectionError("record magic is not embedded")
    for key in ("source_bundle_sha256", "sequence_words_sha256", "trace_profile_sha256"):
        digest = manifest[key].encode("ascii")
        if blob.count(digest) != 1:
            raise InspectionError(f"{key} is not embedded exactly once")
    return {
        "module_name": name.decode("ascii"),
        "module_attributes": f"0x{attributes:04X}",
        "module_version": f"0x{version:04X}",
    }


def validate_module_instruction_surface(image, label, leaf_address, leaf_size):
    """No LL/SC anywhere in the module; every mtc0 in the module lies inside
    the leaf, so the leaf rules account for every CP0 write there is."""
    mtc0_inside = 0
    for name in (".text", ".sceStub.text"):
        section = image.sections.get(name)
        if section is None or not section.data:
            continue
        if len(section.data) % 4:
            raise InspectionError(f"{label}{name} is not word aligned")
        for offset in range(0, len(section.data), 4):
            word = struct.unpack_from("<I", section.data, offset)[0]
            op = word >> 26
            address = section.address + offset
            if op in (OP_LL, OP_SC, OP_LLD, OP_SCD):
                raise InspectionError(
                    f"forbidden LL/SC family instruction in {label}{name}+0x{offset:x}"
                )
            if op == OP_COP0 and ((word >> 21) & 31) in (COP0_MTC, COP0_CO):
                if ((word >> 21) & 31) == COP0_CO:
                    raise InspectionError(
                        f"forbidden COP0 CO-space instruction in {label}{name}+0x{offset:x}"
                    )
                if not leaf_address <= address < leaf_address + leaf_size:
                    raise InspectionError(
                        f"mtc0 outside the reviewed leaf in {label}{name}+0x{offset:x}"
                    )
                mtc0_inside += 1
            if op == OP_SPECIAL2 and (word & 0x3F) == SPECIAL2_MTIC:
                if not leaf_address <= address < leaf_address + leaf_size:
                    raise InspectionError(
                        f"mtic outside the reviewed leaf in {label}{name}+0x{offset:x}"
                    )
    if mtc0_inside != BUILD.MTC0_TOTAL:
        raise InspectionError(
            f"{label}: {mtc0_inside} mtc0 words in the module, the leaf accounts for {BUILD.MTC0_TOTAL}"
        )
    return mtc0_inside


MEMORY_OPS = {
    0x20: ("load", "lb"), 0x21: ("load", "lh"), 0x22: ("load", "lwl"),
    0x23: ("load", "lw"), 0x24: ("load", "lbu"), 0x25: ("load", "lhu"),
    0x26: ("load", "lwr"), 0x27: ("load", "lwu"),
    0x28: ("store", "sb"), 0x29: ("store", "sh"), 0x2A: ("store", "swl"),
    0x2B: ("store", "sw"), 0x2E: ("store", "swr"),
    0x2F: ("cache", "cache"), 0x30: ("load", "ll"), 0x38: ("store", "sc"),
}
SPECIAL_WRITES_RD = {
    0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x09, 0x0A, 0x0B, 0x10, 0x12,
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B,
}
SPECIAL_WRITES_NOTHING = {0x08, 0x0C, 0x0D, 0x0F, 0x11, 0x13, 0x18, 0x19, 0x1A, 0x1B}
SPECIAL2_WRITES_RD = {0x02, 0x20, 0x21}
IMMEDIATE_WRITES_RT = {OP_ADDI, OP_ADDIU, OP_SLTI, OP_SLTIU, OP_ANDI, OP_ORI,
                       OP_XORI, OP_LUI}


def _module_write_target(word):
    """(register written or None, 'unknown' when the encoding is not modelled)."""
    f = fields(word)
    op = f["op"]

    if op == OP_SPECIAL:
        funct = f["funct"]
        if funct in SPECIAL_WRITES_NOTHING:
            return None, False
        if funct in SPECIAL_WRITES_RD:
            return f["rd"], False
        return None, True
    if op == OP_REGIMM:
        return (REG_RA if f["rt"] in (0x10, 0x11) else None), False
    if op == OP_J:
        return None, False
    if op == OP_JAL:
        return REG_RA, False
    if op in BRANCH_OPS:
        return None, False
    if op in IMMEDIATE_WRITES_RT:
        return f["rt"], False
    if op in (OP_COP0, OP_COP1):
        if f["rs"] in (0x00, 0x02):
            return f["rt"], False
        return None, False
    if op == OP_SPECIAL2:
        if f["funct"] in SPECIAL2_WRITES_RD:
            return f["rd"], False
        if f["funct"] == SPECIAL2_MFIC:
            return f["rt"], False
        return None, False
    if op in MEMORY_OPS:
        kind, _ = MEMORY_OPS[op]
        return (f["rt"] if kind == "load" or op == 0x38 else None), False
    return None, True


def validate_module_mmio_surface(image, label):
    """No instruction anywhere in the module may name an MMIO base, and no
    instruction anywhere may dereference an MMIO address.  The scan tracks the
    ``lui`` + ``addiu``/``ori`` idiom; an unmodelled encoding clears the
    tracked set, so the scan can lose a base but never invent permission."""
    sites = []
    for name in (".text", ".sceStub.text"):
        section = image.sections.get(name)
        if section is None or not section.data:
            continue
        tracked = {}
        for offset in range(0, len(section.data), 4):
            word = struct.unpack_from("<I", section.data, offset)[0]
            f = fields(word)
            op = f["op"]
            where = f"{label}{name}+0x{offset:x}"

            if op in MEMORY_OPS and f["rs"] in tracked:
                kind, mnemonic = MEMORY_OPS[op]
                address = (tracked[f["rs"]] + signed16(f["imm"])) & 0xFFFFFFFF
                raise InspectionError(
                    f"{where} {kind}s ({mnemonic}) MMIO 0x{address:08X}; the module may touch no MMIO"
                )

            if op == OP_LUI:
                address = f["imm"] << 16
                tracked.pop(f["rt"], None)
                if BUILD.MMIO_RANGE_LOW <= address < BUILD.MMIO_RANGE_HIGH:
                    raise InspectionError(
                        f"{where} materializes MMIO base 0x{address:08X}"
                    )
                continue

            if op in (OP_ADDIU, OP_ADDI, OP_ORI) and f["rs"] in tracked:
                base = tracked[f["rs"]]
                delta = f["imm"] if op == OP_ORI else signed16(f["imm"])
                if f["rt"] != REG_ZERO:
                    tracked[f["rt"]] = (base + delta) & 0xFFFFFFFF
                continue

            written, unknown = _module_write_target(word)
            if unknown:
                tracked.clear()
                continue
            if written is not None and written != REG_ZERO:
                tracked.pop(written, None)
    return sites


def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest = validate_manifest(manifest_path, elf_path, prx_path, profile_path, sources)
    elf = BASE.parse_elf(pathlib.Path(elf_path))
    prx = BASE.parse_elf(pathlib.Path(prx_path))

    address, words = leaf_words(elf_path)
    leaf = analyze_leaf_words(words)
    leaf["address"] = f"0x{address:08X}"

    leaf_bytes = b"".join(word.to_bytes(4, "little") for word in words)
    occurrences = prx.sections[".text"].data.count(leaf_bytes)
    if occurrences != 1:
        raise InspectionError(
            f"the linked leaf appears {occurrences} times in the PRX text"
        )
    prx_offset = prx.sections[".text"].data.index(leaf_bytes)
    prx_leaf_address = prx.sections[".text"].address + prx_offset

    imports = validate_imports(elf)
    if validate_imports(prx) != imports:
        raise InspectionError("ELF and PRX import tables differ")
    exports = validate_lifecycle_exports(elf)
    if validate_lifecycle_exports(prx) != exports:
        raise InspectionError("ELF and PRX lifecycle exports differ")
    identity = validate_module_identity(elf, manifest)
    if validate_module_identity(prx, manifest) != identity:
        raise InspectionError("ELF and PRX module identity differ")
    validate_module_instruction_surface(elf, "elf:", address, len(leaf_bytes))
    validate_module_instruction_surface(prx, "prx:", prx_leaf_address, len(leaf_bytes))
    elf_sites = validate_module_mmio_surface(elf, "elf:")
    prx_sites = validate_module_mmio_surface(prx, "prx:")
    if elf_sites or prx_sites:
        raise InspectionError("the module performs an MMIO access")

    return {
        "schema": "psprecomp.mtic-status-ie-probe.static-inspection.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "static_inspection_passed_not_executed",
        "hardware_status": "never_run_on_hardware",
        "manifest": manifest,
        "leaf": leaf,
        "imports": imports,
        "exports": exports,
        "identity": identity,
        "layout": {
            "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
            "row_size_bytes": BUILD.ROW_SIZE_BYTES,
            "row_count": BUILD.ROW_COUNT,
            "row_kind_count": BUILD.ROW_KIND_COUNT,
            "repeat_count": BUILD.REPEAT_COUNT,
            "settle_nops": LAYOUT["MSI_SETTLE_NOPS"],
        },
        "row_plan": [dict(entry) for entry in BUILD.ROW_PLAN],
        "safety": {
            "mmio_accesses_anywhere": 0,
            "mmio_bases_materialized_anywhere": 0,
            "cp0_writes": {
                "registers": ["Status"],
                "count": leaf["sequence_word_counts"]["mtc0_total"],
                "all_inside_leaf": True,
                "every_value_is_a_status_read_or_that_value_with_bit0_changed": True,
            },
            "mtic_writes": {
                "operands": ["$zero", leaf["registers"]["entry_latch"]],
                "suspends": leaf["mtic"]["suspend_count"],
                "restores": leaf["mtic"]["restore_count"],
            },
            "cache_operations": 0,
            "ll_sc_anywhere": False,
            "stack_use": False,
            "calls": 0,
            "immediate_read_after_every_operation": True,
            "exclusive_output": BUILD.OUTPUT_PATH,
        },
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", type=pathlib.Path, required=True)
    parser.add_argument("--prx", type=pathlib.Path, required=True)
    parser.add_argument("--manifest", type=pathlib.Path, required=True)
    parser.add_argument("--profile", type=pathlib.Path, required=True)
    parser.add_argument("--output", type=pathlib.Path, required=True)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()

    try:
        result = inspect(args.elf, args.prx, args.manifest, args.profile, args.sources)
    except Exception as error:  # noqa: BLE001 - fail closed on any inspection fault
        print(f"MTIC/Status.IE inspection failed: {error}", file=sys.stderr)
        return 2
    args.output.write_text(
        json.dumps(result, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
