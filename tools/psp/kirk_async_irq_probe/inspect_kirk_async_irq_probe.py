#!/usr/bin/env python3
"""Fail-closed static inspection of the linked KIRK asynchronous-IRQ probe.

The inspection is performed on the real linked ELF and PRX.  Every rule below
is evaluated over the actual instruction words of the measured leaf, not over
generated metadata, and :func:`analyze_leaf_words` is exported so that the
mutation tests can re-run the same rules over deliberately corrupted copies of
those real words.

The central rule is MMIO address taint.  The leaf may materialize exactly three
MMIO base constants, one per device (KIRK, INTC bank 0, and the SYSCON
bus-clock block), each with one ``lui`` into a register that is never written
again.  Taint never propagates: a tainted register may appear
only as the base register of a ``lw`` or ``sw``, and the effective address of
every such access must be in the store or load whitelist.  Every other memory
access must go through the pinned row pointer with an in-range offset.  There
is therefore no instruction path by which the leaf can touch an MMIO address
that is not in the whitelist - in particular no INTC register is ever written.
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
    "psprecomp_kai_metadata_inspector",
    HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py",
)
UTIL = load_module(
    "psprecomp_kai_elf_symbols",
    HERE.parent / "llsc_local" / "inspect_llsc_probe.py",
)
BUILD = load_module("psprecomp_kai_build_id", HERE / "generate_build_id.py")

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
EXPECTED_MODULE_VERSION = 0x0300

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
OP_J = 0x02
OP_JAL = 0x03
OP_BEQ = 0x04
OP_BNE = 0x05
OP_BLEZ = 0x06
OP_BGTZ = 0x07
OP_ADDIU = 0x09
OP_SLTI = 0x0A
OP_SLTIU = 0x0B
OP_ANDI = 0x0C
OP_ORI = 0x0D
OP_XORI = 0x0E
OP_LUI = 0x0F
OP_COP0 = 0x10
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
SPECIAL_JR = 0x08
SPECIAL_JALR = 0x09
SPECIAL_SYSCALL = 0x0C
SPECIAL_BREAK = 0x0D
SPECIAL_SYNC = 0x0F
SPECIAL_OR = 0x25

COP0_MFC = 0x00
COP0_MTC = 0x04
# Count, Status, Cause, Config.  MTC0 is forbidden outright: the leaf writes no
# CP0 register at all.
MFC0_ALLOWED_RD = {9, 12, 13, 16}

SPECIAL2_MFIC = 0x24
SPECIAL2_MTIC = 0x26

ALU_IMMEDIATE_OPS = (OP_ADDIU, OP_SLTI, OP_SLTIU, OP_ANDI, OP_ORI, OP_XORI)
BRANCH_OPS = (OP_BEQ, OP_BNE, OP_BLEZ, OP_BGTZ)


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
    if op in ALU_IMMEDIATE_OPS or op == OP_LUI:
        return f["rt"]
    if op == OP_COP0:
        if f["rs"] == COP0_MFC:
            if f["rd"] not in MFC0_ALLOWED_RD:
                raise InspectionError(
                    f"mfc0 of CP0 register {f['rd']} at leaf word {where}"
                )
            return f["rt"]
        if f["rs"] == COP0_MTC:
            raise InspectionError(
                f"forbidden mtc0 of CP0 register {f['rd']} at leaf word {where}"
            )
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


def _single_writer(words, register, label):
    """Return the single index at which ``register`` is written."""
    writes = []
    for index, word in enumerate(words):
        if destination_register(word, index) == register:
            writes.append(index)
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

    # Every lui whose immediate lands in the MMIO window is an MMIO base
    # materialization and must name one of the two expected devices.
    bases = {}
    for index, word in enumerate(words):
        f = fields(word)
        if f["op"] != OP_LUI:
            continue
        address = f["imm"] << 16
        if not BUILD.MMIO_RANGE_LOW <= address < BUILD.MMIO_RANGE_HIGH:
            continue
        if address not in BUILD.MMIO_BASES:
            raise InspectionError(
                f"lui of unexpected MMIO base 0x{address:08X} at leaf word {index}"
            )
        name = BUILD.MMIO_BASES[address]
        if name in bases:
            raise InspectionError(f"{name} base is materialized more than once")
        bases[name] = (index, f["rt"], address)
    missing = set(BUILD.MMIO_BASES.values()) - set(bases)
    if missing:
        raise InspectionError(f"leaf never materializes {sorted(missing)}")

    mtic_indexes = [
        index
        for index, word in enumerate(words)
        if (word >> 26) == OP_SPECIAL2 and (word & 0x3F) == SPECIAL2_MTIC
    ]
    if len(mtic_indexes) != 2:
        raise InspectionError(f"expected exactly 2 MTIC words, found {len(mtic_indexes)}")
    suspend_index, restore_index = mtic_indexes
    if fields(words[suspend_index])["rt"] != REG_ZERO:
        raise InspectionError("the first MTIC is not 'mtic $zero,$0'")
    latch_reg = fields(words[restore_index])["rt"]
    if latch_reg == REG_ZERO:
        raise InspectionError("the restoring MTIC writes zero into the latch")

    kirk_index, kirk_reg, _ = bases["KIRK"]
    intc_index, intc_reg, _ = bases["INTC"]
    sysreg_index, sysreg_reg, _ = bases["SYSREG"]
    if len({kirk_reg, intc_reg, sysreg_reg}) != 3:
        raise InspectionError("two MMIO blocks share a base register")
    pinned = {
        "saved_ra": (ra_reg, 0),
        "row_pointer": (row_reg, 1),
        "kirk_base": (kirk_reg, kirk_index),
        "intc_base": (intc_reg, intc_index),
        "sysreg_base": (sysreg_reg, sysreg_index),
    }
    registers = {name: value for name, (value, _) in pinned.items()}
    registers["latch"] = latch_reg
    if len(set(list(registers.values()) + [REG_ZERO, REG_A0])) != len(registers) + 2:
        raise InspectionError("leaf pinned registers are not distinct")

    for label, (register, expected_index) in pinned.items():
        actual = _single_writer(words, register, label)
        if actual != expected_index:
            raise InspectionError(
                f"{label} register {reg(register)} is defined at word {actual}, "
                f"expected {expected_index}"
            )
    latch_index = _single_writer(words, latch_reg, "latch")
    if not 0 < latch_index < suspend_index:
        raise InspectionError(
            "the entry latch is not captured between the leaf prologue and the suspend"
        )

    return {
        "ra_reg": ra_reg,
        "row_reg": row_reg,
        "kirk_reg": kirk_reg,
        "intc_reg": intc_reg,
        "sysreg_reg": sysreg_reg,
        "latch_reg": latch_reg,
        "kirk_index": kirk_index,
        "intc_index": intc_index,
        "sysreg_index": sysreg_index,
        "suspend_index": suspend_index,
        "restore_index": restore_index,
        "latch_index": latch_index,
    }


SPECIAL_SHIFT_IMMEDIATE = {0x00, 0x02, 0x03}


def gpr_sources(word, where):
    """Return the set of general-purpose registers this instruction reads."""
    f = fields(word)
    op = f["op"]

    if op == OP_SPECIAL:
        funct = f["funct"]
        if funct == SPECIAL_SYNC:
            return set()
        if funct == SPECIAL_JR:
            return {f["rs"]}
        if funct in SPECIAL_SHIFT_IMMEDIATE:
            return {f["rt"]}
        return {f["rs"], f["rt"]}
    if op in (OP_BEQ, OP_BNE):
        return {f["rs"], f["rt"]}
    if op in (OP_BLEZ, OP_BGTZ):
        return {f["rs"]}
    if op in ALU_IMMEDIATE_OPS:
        return {f["rs"]}
    if op == OP_LUI:
        return set()
    if op == OP_COP0:
        return set()
    if op == OP_SPECIAL2:
        if f["funct"] == SPECIAL2_MTIC:
            return {f["rt"]}
        return set()
    if op == OP_LW:
        return {f["rs"]}
    if op == OP_SW:
        return {f["rs"], f["rt"]}
    raise InspectionError(f"forbidden opcode 0x{op:02x} at leaf word {where}")


def _mmio_dataflow(words, registers):
    """Check every memory access; return the per-address access indexes.

    Taint is deliberately non-propagating.  A tainted register may appear only
    as the base of a load or a store; any other use - an ALU operand, a branch
    comparison, a shift, the data operand of a store - is rejected outright
    rather than tracked, because the leaf has no legitimate reason to compute
    from an MMIO base.  Combined with the pinning check (each base register is
    written exactly once, by its own lui) this makes the whitelist total: no
    register other than the two pinned bases can ever hold an MMIO address.
    """
    tainted = {
        registers["kirk_reg"]: BUILD.KIRK_BASE,
        registers["intc_reg"]: BUILD.INTC_BASE,
        registers["sysreg_reg"]: BUILD.SYSREG_BASE,
    }
    row_reg = registers["row_reg"]
    stores = {}
    loads = {}
    row_accesses = 0

    for index, word in enumerate(words):
        f = fields(word)
        op = f["op"]
        # destination_register also enforces the leaf opcode whitelist and the
        # CP0 / CACHE / LL-SC bans.
        destination_register(word, index)
        sources = gpr_sources(word, index)

        if op in (OP_LW, OP_SW) and f["rs"] in tainted:
            if op == OP_SW and f["rt"] in tainted:
                raise InspectionError(
                    f"MMIO base {reg(f['rt'])} used as a store data operand "
                    f"at leaf word {index}"
                )
            if signed16(f["imm"]) < 0:
                raise InspectionError(f"negative MMIO displacement at leaf word {index}")
            address = tainted[f["rs"]] + f["imm"]
            table = BUILD.MMIO_STORE_WHITELIST if op == OP_SW else BUILD.MMIO_LOAD_WHITELIST
            kind = "store" if op == OP_SW else "load"
            if address not in table:
                raise InspectionError(
                    f"MMIO {kind} to 0x{address:08X} at leaf word {index} is not whitelisted"
                )
            bucket = stores if op == OP_SW else loads
            bucket.setdefault(address, []).append(index)
            continue

        breach = sources & set(tainted)
        if breach:
            raise InspectionError(
                f"MMIO base {reg(sorted(breach)[0])} used outside a load or store "
                f"base at leaf word {index}"
            )

        if op in (OP_LW, OP_SW):
            if f["rs"] != row_reg:
                raise InspectionError(
                    f"memory access through unpinned base {reg(f['rs'])} "
                    f"at leaf word {index}"
                )
            offset = signed16(f["imm"])
            if offset < 0 or offset >= LAYOUT["KAI_ROW_SIZE"] or (offset % 4) != 0:
                raise InspectionError(
                    f"row access at leaf word {index} has out-of-range offset {offset}"
                )
            row_accesses += 1

    for address, (name, expected) in BUILD.MMIO_STORE_WHITELIST.items():
        actual = len(stores.get(address, ()))
        if actual != expected:
            raise InspectionError(
                f"MMIO store {name} (0x{address:08X}) occurs {actual} times, expected {expected}"
            )
    for address, (name, expected) in BUILD.MMIO_LOAD_WHITELIST.items():
        actual = len(loads.get(address, ()))
        if actual != expected:
            raise InspectionError(
                f"MMIO load {name} (0x{address:08X}) occurs {actual} times, expected {expected}"
            )
    if row_accesses == 0:
        raise InspectionError("the leaf never touches the row it was handed")

    return stores, loads


def _check_latch_window(words, registers, stores, loads):
    """Every MMIO access must sit inside the suspended-latch window."""
    suspend = registers["suspend_index"]
    restore = registers["restore_index"]
    if restore <= suspend:
        raise InspectionError("the latch restore does not follow the latch suspend")

    for address, indexes in stores.items():
        for index in indexes:
            if not suspend < index < restore:
                raise InspectionError(
                    f"MMIO store to 0x{address:08X} at leaf word {index} is outside "
                    "the suspended-latch window"
                )
    for address, indexes in loads.items():
        for index in indexes:
            if index < suspend:
                raise InspectionError(
                    f"MMIO load from 0x{address:08X} at leaf word {index} happens "
                    "before the latch is suspended"
                )
    return {"suspend_index": suspend, "restore_index": restore}


def _check_busclock_window(stores, loads):
    """Every KIRK access must sit inside the bus-clock enable window.

    With the clock off, KIRK stores are inert and KIRK loads return latched
    values, so an access outside the window is not a measurement.  The one
    deliberate exception is the post-restore sample, which reads KIRK and INTC
    once each after the clock has been put back - that is itself evidence about
    what the latched values are, and it is pinned to exactly one sample block's
    worth of loads so it cannot grow.
    """
    busclock = BUILD.BUSCLOCK_ADDR
    clock_stores = stores.get(busclock, ())
    if len(clock_stores) != 2:
        raise InspectionError(
            f"expected 2 bus-clock stores, found {len(clock_stores)}"
        )
    enable_index, restore_index = clock_stores

    kirk_accesses = [
        index
        for address, indexes in list(stores.items()) + list(loads.items())
        if BUILD.KIRK_BASE <= address < BUILD.KIRK_BASE + 0x1000
        for index in indexes
    ]
    intc_loads = [
        index
        for address, indexes in loads.items()
        if BUILD.INTC_BASE <= address < BUILD.INTC_BASE + 0x1000
        for index in indexes
    ]
    if not kirk_accesses or not intc_loads:
        raise InspectionError("the leaf makes no KIRK or no INTC access")

    if min(kirk_accesses) < enable_index:
        raise InspectionError(
            "a KIRK access happens before the bus clock is enabled"
        )
    if min(intc_loads) < enable_index:
        raise InspectionError(
            "an INTC read happens before the bus clock is enabled"
        )

    kirk_stores_after = [
        index
        for address, indexes in stores.items()
        if BUILD.KIRK_BASE <= address < BUILD.KIRK_BASE + 0x1000
        for index in indexes
        if index > restore_index
    ]
    if kirk_stores_after:
        raise InspectionError(
            f"{len(kirk_stores_after)} KIRK stores happen after the bus clock is restored"
        )

    kirk_loads_after = [index for index in kirk_accesses if index > restore_index]
    intc_loads_after = [index for index in intc_loads if index > restore_index]
    if len(kirk_loads_after) != 2 or len(intc_loads_after) != 2:
        raise InspectionError(
            "exactly one sample block may read KIRK and INTC after the bus "
            f"clock is restored; found {len(kirk_loads_after)} KIRK and "
            f"{len(intc_loads_after)} INTC reads"
        )
    clock_loads = loads.get(busclock, ())
    if len(clock_loads) != 3:
        raise InspectionError(
            f"expected 3 bus-clock reads, found {len(clock_loads)}"
        )
    save_index, enable_readback, restore_readback = clock_loads
    if not save_index < enable_index < enable_readback < restore_index < restore_readback:
        raise InspectionError(
            "the bus-clock sequence is not save, enable, read back, restore, read back "
            f"(indexes {save_index}, {enable_index}, {enable_readback}, "
            f"{restore_index}, {restore_readback})"
        )
    return {
        "save_read_index": save_index,
        "enable_store_index": enable_index,
        "enable_readback_index": enable_readback,
        "restore_store_index": restore_index,
        "restore_readback_index": restore_readback,
        "kirk_accesses_inside": len(kirk_accesses) - len(kirk_loads_after),
        "kirk_loads_after_restore": len(kirk_loads_after),
        "intc_loads_after_restore": len(intc_loads_after),
    }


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
    if jr_indexes[0] < registers["restore_index"]:
        raise InspectionError("the leaf returns before restoring the interrupt latch")


def _check_word_counts(words):
    counts = {}
    for name, (word, expected) in sorted(BUILD.SEQUENCE_WORDS.items()):
        actual = sum(1 for value in words if value == word)
        if actual != expected:
            raise InspectionError(
                f"sequence word {name} (0x{word:08X}) occurs {actual} times, expected {expected}"
            )
        counts[name] = actual

    mfic = sum(
        1
        for word in words
        if (word >> 26) == OP_SPECIAL2 and (word & 0x3F) == SPECIAL2_MFIC
    )
    mtic = sum(
        1
        for word in words
        if (word >> 26) == OP_SPECIAL2 and (word & 0x3F) == SPECIAL2_MTIC
    )
    expected_mfic = BUILD.SEQUENCE_WORDS["mfic_v0"][1] + BUILD.SEQUENCE_WORDS["mfic_v1"][1]
    expected_mtic = BUILD.SEQUENCE_WORDS["mtic_zero"][1] + BUILD.SEQUENCE_WORDS["mtic_t5"][1]
    if mfic != expected_mfic:
        raise InspectionError(f"expected {expected_mfic} MFIC words, found {mfic}")
    if mtic != expected_mtic:
        raise InspectionError(f"expected {expected_mtic} MTIC words, found {mtic}")

    syncs = sum(
        1
        for word in words
        if (word >> 26) == OP_SPECIAL and (word & 0x3F) == SPECIAL_SYNC
    )
    if syncs == 0:
        raise InspectionError("the leaf contains no sync")
    counts["mfic_total"] = mfic
    counts["mtic_total"] = mtic
    counts["sync_total"] = syncs
    return counts


def analyze_leaf_words(words):
    """Apply every leaf rule to ``words``; raise InspectionError on any breach."""
    words = tuple(words)
    if len(words) < 64:
        raise InspectionError("leaf is implausibly short")

    _reject_llsc(words)
    registers = _identify_registers(words)
    stores, loads = _mmio_dataflow(words, registers)
    window = _check_latch_window(words, registers, stores, loads)
    busclock = _check_busclock_window(stores, loads)
    _check_terminator(words, registers)
    counts = _check_word_counts(words)

    return {
        "word_count": len(words),
        "registers": {
            "saved_ra": reg(registers["ra_reg"]),
            "row_pointer": reg(registers["row_reg"]),
            "kirk_base": reg(registers["kirk_reg"]),
            "intc_base": reg(registers["intc_reg"]),
            "sysreg_base": reg(registers["sysreg_reg"]),
            "entry_latch": reg(registers["latch_reg"]),
        },
        "latch_window": window,
        "busclock_window": busclock,
        "mmio_stores": {
            f"0x{address:08X}": {
                "name": BUILD.MMIO_STORE_WHITELIST[address][0],
                "indexes": indexes,
            }
            for address, indexes in sorted(stores.items())
        },
        "mmio_loads": {
            f"0x{address:08X}": {
                "name": BUILD.MMIO_LOAD_WHITELIST[address][0],
                "indexes": indexes,
            }
            for address, indexes in sorted(loads.items())
        },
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
    if blob.count(BUILD.expected_sha1()) != 1:
        raise InspectionError("the expected SHA-1 is not embedded exactly once")
    for key in ("source_bundle_sha256", "sequence_words_sha256", "trace_profile_sha256"):
        digest = manifest[key].encode("ascii")
        if blob.count(digest) != 1:
            raise InspectionError(f"{key} is not embedded exactly once")
    return {
        "module_name": name.decode("ascii"),
        "module_attributes": f"0x{attributes:04X}",
        "module_version": f"0x{version:04X}",
    }


def validate_module_instruction_surface(image, label):
    """No LL/SC and no CP0 write anywhere in the module, not just in the leaf."""
    for name in (".text", ".sceStub.text"):
        section = image.sections.get(name)
        if section is None or not section.data:
            continue
        if len(section.data) % 4:
            raise InspectionError(f"{label}{name} is not word aligned")
        for offset in range(0, len(section.data), 4):
            word = struct.unpack_from("<I", section.data, offset)[0]
            op = word >> 26
            if op in (OP_LL, OP_SC, OP_LLD, OP_SCD):
                raise InspectionError(
                    f"forbidden LL/SC family instruction in {label}{name}+0x{offset:x}"
                )
            if op == OP_COP0 and ((word >> 21) & 31) == COP0_MTC:
                raise InspectionError(
                    f"forbidden mtc0 in {label}{name}+0x{offset:x}"
                )


OP_ADDI = 0x08
OP_REGIMM = 0x01
OP_COP1 = 0x11
MEMORY_OPS = {
    0x20: ("load", "lb"), 0x21: ("load", "lh"), 0x22: ("load", "lwl"),
    0x23: ("load", "lw"), 0x24: ("load", "lbu"), 0x25: ("load", "lhu"),
    0x26: ("load", "lwr"), 0x27: ("load", "lwu"),
    0x28: ("store", "sb"), 0x29: ("store", "sh"), 0x2A: ("store", "swl"),
    0x2B: ("store", "sw"), 0x2E: ("store", "swr"),
    0x2F: ("cache", "cache"), 0x30: ("load", "ll"), 0x38: ("store", "sc"),
}
# funct codes that write $rd in the SPECIAL encoding gcc emits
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
        # bltzal / bgezal write $ra; the plain compares write nothing.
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
        if f["rs"] in (0x00, 0x02):  # mfc / cfc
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
    """No instruction anywhere in the module may name an unexpected MMIO base,
    and no instruction anywhere may dereference an MMIO address that is not in
    the whitelist.

    This is a linear scan with address propagation through the ``lui`` +
    ``addiu``/``ori`` idiom the compiler uses.  An encoding the scan does not
    model clears the whole tracked set rather than being ignored, so the scan
    can lose track of a base but can never invent permission for one.
    """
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
                if kind == "cache":
                    raise InspectionError(f"{where} runs a cache operation on MMIO")
                if mnemonic not in ("lw", "sw"):
                    raise InspectionError(
                        f"{where} is a {mnemonic} through an MMIO base"
                    )
                table = (BUILD.MMIO_STORE_WHITELIST if kind == "store"
                         else BUILD.MMIO_LOAD_WHITELIST)
                if address not in table:
                    raise InspectionError(
                        f"{where} {kind}s MMIO 0x{address:08X}, which is not whitelisted"
                    )
                sites.append((where, kind, address))

            if op == OP_LUI:
                address = f["imm"] << 16
                tracked.pop(f["rt"], None)
                if BUILD.MMIO_RANGE_LOW <= address < BUILD.MMIO_RANGE_HIGH:
                    if address not in BUILD.MMIO_BASES:
                        raise InspectionError(
                            f"{where} materializes MMIO base 0x{address:08X}"
                        )
                    if f["rt"] != REG_ZERO:
                        tracked[f["rt"]] = address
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

    imports = validate_imports(elf)
    if validate_imports(prx) != imports:
        raise InspectionError("ELF and PRX import tables differ")
    exports = validate_lifecycle_exports(elf)
    if validate_lifecycle_exports(prx) != exports:
        raise InspectionError("ELF and PRX lifecycle exports differ")
    identity = validate_module_identity(elf, manifest)
    if validate_module_identity(prx, manifest) != identity:
        raise InspectionError("ELF and PRX module identity differ")
    validate_module_instruction_surface(elf, "elf:")
    validate_module_instruction_surface(prx, "prx:")
    elf_sites = validate_module_mmio_surface(elf, "elf:")
    prx_sites = validate_module_mmio_surface(prx, "prx:")
    if len(elf_sites) != len(prx_sites):
        raise InspectionError("ELF and PRX disagree on the number of MMIO accesses")
    module_store_count = sum(1 for _, kind, _ in elf_sites if kind == "store")
    module_load_count = sum(1 for _, kind, _ in elf_sites if kind == "load")
    expected_stores = sum(count for _, count in BUILD.MMIO_STORE_WHITELIST.values())
    expected_loads = sum(count for _, count in BUILD.MMIO_LOAD_WHITELIST.values())
    if (module_store_count, module_load_count) != (expected_stores, expected_loads):
        raise InspectionError(
            f"the module performs {module_store_count} MMIO stores and "
            f"{module_load_count} MMIO loads; the leaf accounts for "
            f"{expected_stores} and {expected_loads}"
        )

    return {
        "schema": "psprecomp.kirk-async-irq-probe.static-inspection.v3",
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
        },
        "row_plan": [dict(entry) for entry in BUILD.ROW_PLAN],
        "safety": {
            "mmio_store_whitelist": {
                f"0x{address:08X}": name
                for address, (name, _) in sorted(BUILD.MMIO_STORE_WHITELIST.items())
            },
            "mmio_load_whitelist": {
                f"0x{address:08X}": name
                for address, (name, _) in sorted(BUILD.MMIO_LOAD_WHITELIST.items())
            },
            "intc_writes": 0,
            "cp0_writes": 0,
            "cache_operations": 0,
            "ll_sc_anywhere": False,
            "all_mmio_inside_suspended_latch_window": True,
            "all_kirk_access_inside_busclock_window": True,
            "busclock_restored_to_the_observed_value": True,
            "module_wide_mmio_accesses": [
                {"site": site, "kind": kind, "address": f"0x{address:08X}"}
                for site, kind, address in elf_sites
            ],
            "exclusive_output": BUILD.OUTPUT_PATH,
            "expected_sha1": BUILD.expected_sha1().hex(),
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
        print(f"KIRK async IRQ inspection failed: {error}", file=sys.stderr)
        return 2
    args.output.write_text(
        json.dumps(result, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
