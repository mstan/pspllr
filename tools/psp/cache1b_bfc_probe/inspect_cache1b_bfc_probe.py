#!/usr/bin/env python3
"""Fail-closed static inspection of the linked CACHE1B BFC probe.

The inspection is performed on the real linked ELF and PRX.  Every rule below
is evaluated over the actual instruction words of the measured leaf, not over
generated metadata, and :func:`analyze_leaf_words` is exported so that the
mutation tests can re-run the same rules over deliberately corrupted copies of
those real words.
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
    "psprecomp_c1b_metadata_inspector",
    HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py",
)
UTIL = load_module(
    "psprecomp_c1b_elf_symbols",
    HERE.parent / "llsc_local" / "inspect_llsc_probe.py",
)
BUILD = load_module("psprecomp_c1b_build_id", HERE / "generate_build_id.py")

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
OP_BEQ = 0x04
OP_BNE = 0x05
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
MFC0_ALLOWED_RD = {12, 13, 16, 28, 29}
MTC0_ALLOWED_RD = {28, 29}

SPECIAL2_MFIC = 0x24
SPECIAL2_MTIC = 0x26

BFC_LOW = 0xBFC00000
BFC_HIGH = 0xBFD00000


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
    if op in (OP_BEQ, OP_BNE):
        return None
    if op in (OP_ADDIU, OP_SLTI, OP_SLTIU, OP_ANDI, OP_ORI, OP_XORI, OP_LUI):
        return f["rt"]
    if op == OP_COP0:
        if f["rs"] == COP0_MFC:
            if f["rd"] not in MFC0_ALLOWED_RD:
                raise InspectionError(
                    f"mfc0 of CP0 register {f['rd']} at leaf word {where}"
                )
            return f["rt"]
        if f["rs"] == COP0_MTC:
            if f["rd"] not in MTC0_ALLOWED_RD:
                raise InspectionError(
                    f"mtc0 of CP0 register {f['rd']} at leaf word {where}"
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
    if op in (OP_SW, OP_CACHE):
        return None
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
    if row_reg in (REG_ZERO, REG_A0, ra_reg):
        raise InspectionError("leaf row pointer register is not a distinct register")

    found = {}
    for index in range(2, min(len(words), 16)):
        f = fields(words[index])
        if f["op"] != OP_LW or f["rs"] != row_reg:
            continue
        if f["imm"] == LAYOUT["C1B_ROW_A_CACHED"]:
            found.setdefault("a", (index, f["rt"]))
        elif f["imm"] == LAYOUT["C1B_ROW_B_CACHED"]:
            found.setdefault("b", (index, f["rt"]))
    if "a" not in found or "b" not in found:
        raise InspectionError("leaf does not load A and B from the row prologue")

    a_index, a_reg = found["a"]
    b_index, b_reg = found["b"]
    if len({a_reg, b_reg, row_reg, ra_reg, REG_ZERO, REG_A0}) != 6:
        raise InspectionError("leaf A/B/row/ra registers are not distinct")

    pinned = {ra_reg: 0, row_reg: 1, a_reg: a_index, b_reg: b_index}
    for index, word in enumerate(words):
        written = destination_register(word, index)
        if written is None:
            continue
        if written in pinned and index != pinned[written]:
            raise InspectionError(
                f"leaf redefines pinned register {reg(written)} at word {index}"
            )
    return {
        "ra_reg": ra_reg,
        "row_reg": row_reg,
        "a_reg": a_reg,
        "b_reg": b_reg,
        "a_index": a_index,
        "b_index": b_index,
    }


ALU_IMMEDIATE_OPS = (OP_ADDIU, OP_SLTI, OP_SLTIU, OP_ANDI, OP_ORI, OP_XORI)


def _bfc_dataflow(words, target_index):
    """Track every register holding a BFC-derived value; reject any scalar use.

    Taint propagates through every ALU form the leaf whitelist allows, not
    just ``ori``: a copy such as ``addiu $a1,$a0,0`` or ``or $a1,$a0,$zero``
    carries the BFC pointer into another register, and a later load or store
    through that register would otherwise pass inspection.  Instructions that
    define a fresh value (``lw``, ``mfc0``, ``mfic``) clear the destination's
    taint, and ``lui`` always clears it before re-establishing it from its own
    constant.
    """
    tainted = set()
    materializations = []

    for index, word in enumerate(words):
        f = fields(word)
        op = f["op"]

        # Uses are checked against the taint state as it stands before this
        # instruction's own write effect is applied.
        if op in (OP_LW, OP_SW) and f["rs"] in tainted:
            raise InspectionError(
                f"scalar {'load' if op == OP_LW else 'store'} through BFC register "
                f"{reg(f['rs'])} at leaf word {index}"
            )
        if op == OP_CACHE and f["rs"] in tainted and index != target_index:
            raise InspectionError(
                f"cache operation through BFC register {reg(f['rs'])} at leaf word {index}"
            )
        if op == OP_CACHE and index == target_index and f["rs"] not in tainted:
            raise InspectionError(
                "the measured word does not use the materialized BFC register"
            )

        # destination_register also enforces the leaf opcode whitelist.
        written = destination_register(word, index)

        if op == OP_LUI:
            tainted.discard(f["rt"])
            if BFC_LOW <= (f["imm"] << 16) < BFC_HIGH:
                materializations.append(index)
                tainted.add(f["rt"])
            continue

        if written is None:
            continue

        if op in ALU_IMMEDIATE_OPS:
            propagates = f["rs"] in tainted
        elif op == OP_SPECIAL:
            propagates = f["rs"] in tainted or f["rt"] in tainted
        else:
            # lw, mfc0 and mfic define a value that is not derived from a
            # BFC constant held in a general-purpose register.
            propagates = False

        if propagates and written != REG_ZERO:
            tainted.add(written)
        else:
            tainted.discard(written)
        tainted.discard(REG_ZERO)

    if len(materializations) != 1:
        raise InspectionError(
            f"expected exactly one BFC constant materialization, found {len(materializations)}"
        )
    return materializations[0]


def _check_target_window(words, target_index, materialization_index):
    if target_index < 2:
        raise InspectionError("the measured word has no room for its lui/ori pair")

    lui = fields(words[target_index - 2])
    ori = fields(words[target_index - 1])
    if (lui["op"], lui["rt"], lui["imm"]) != (
        OP_LUI, REG_A0, LAYOUT["C1B_TARGET_A0_HI"]
    ):
        raise InspectionError("the measured word is not preceded by 'lui $a0,0xBFC0'")
    if (ori["op"], ori["rs"], ori["rt"], ori["imm"]) != (
        OP_ORI, REG_A0, REG_A0, LAYOUT["C1B_TARGET_A0_LO"]
    ):
        raise InspectionError("the measured word is not preceded by 'ori $a0,$a0,0x0A40'")
    if materialization_index != target_index - 2:
        raise InspectionError("the BFC materialization is not the target's lui")

    window = LAYOUT["C1B_A0_CLEAR_WINDOW"]
    for index in range(target_index + 1, min(len(words), target_index + 1 + window)):
        f = fields(words[index])
        if f["op"] == OP_LUI and BFC_LOW <= (f["imm"] << 16) < BFC_HIGH:
            continue
        if destination_register(words[index], index) == REG_A0:
            return index
    raise InspectionError(
        f"$a0 is not overwritten within {window} instructions after the measured word"
    )


def _check_cache_operations(words, registers, target_index):
    a_reg = registers["a_reg"]
    b_reg = registers["b_reg"]
    counts = {0x10: 0, 0x1B: 0}

    for index, word in enumerate(words):
        f = fields(word)
        if f["op"] != OP_CACHE:
            continue
        if index == target_index:
            continue
        operation = f["rt"]
        if operation == 0x10:
            if f["rs"] != a_reg:
                raise InspectionError(
                    f"cache 0x10 at leaf word {index} uses base {reg(f['rs'])}, "
                    f"expected {reg(a_reg)}"
                )
            if signed16(f["imm"]) != 0:
                raise InspectionError(f"cache 0x10 at leaf word {index} has a nonzero offset")
        elif operation == 0x1B:
            if f["rs"] not in (a_reg, b_reg):
                raise InspectionError(
                    f"cache 0x1B at leaf word {index} uses base {reg(f['rs'])}, "
                    f"expected an owned line register"
                )
            if signed16(f["imm"]) != 0:
                raise InspectionError(f"cache 0x1B at leaf word {index} has a nonzero offset")
        else:
            raise InspectionError(
                f"forbidden cache operation 0x{operation:02x} at leaf word {index}"
            )
        counts[operation] += 1

    if counts[0x10] != 4:
        raise InspectionError(f"expected 4 index-load-tag operations, found {counts[0x10]}")
    if counts[0x1B] != 2:
        raise InspectionError(
            f"expected 2 owned hit-writeback-invalidate operations, found {counts[0x1B]}"
        )
    return counts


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
    counts["mfic_total"] = mfic
    counts["mtic_total"] = mtic
    return counts


def analyze_leaf_words(words):
    """Apply every leaf rule to ``words``; raise InspectionError on any breach."""
    words = tuple(words)
    if len(words) < 16:
        raise InspectionError("leaf is implausibly short")

    _reject_llsc(words)

    target_indexes = [
        index for index, word in enumerate(words) if word == BUILD.TARGET_WORD
    ]
    if len(target_indexes) != 1:
        raise InspectionError(
            f"expected exactly one measured word 0x{BUILD.TARGET_WORD:08X}, "
            f"found {len(target_indexes)}"
        )
    target_index = target_indexes[0]

    registers = _identify_registers(words)
    materialization_index = _bfc_dataflow(words, target_index)
    clear_index = _check_target_window(words, target_index, materialization_index)
    cache_counts = _check_cache_operations(words, registers, target_index)
    _check_terminator(words, registers)
    counts = _check_word_counts(words)

    return {
        "word_count": len(words),
        "target_word_index": target_index,
        "bfc_materialization_index": materialization_index,
        "a0_cleared_index": clear_index,
        "registers": {
            "saved_ra": reg(registers["ra_reg"]),
            "row_pointer": reg(registers["row_reg"]),
            "line_a": reg(registers["a_reg"]),
            "line_b": reg(registers["b_reg"]),
        },
        "cache_operation_counts": {f"0x{k:02X}": v for k, v in cache_counts.items()},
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


def validate_module_instruction_surface(image, label):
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

    return {
        "schema": "psprecomp.cache1b-bfc-probe.static-inspection.v3",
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
        },
        "safety": {
            "scalar_bfc_access": False,
            "bfc_cache_operations": 1,
            "bfc_cleanup_operations": 0,
            "global_cache_flush": False,
            "ll_sc_anywhere": False,
            "cop0_writes_restricted_to_taglo_taghi": True,
            "single_measured_word": f"0x{BUILD.TARGET_WORD:08X}",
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
        print(f"CACHE1B BFC inspection failed: {error}", file=sys.stderr)
        return 2
    args.output.write_text(
        json.dumps(result, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
