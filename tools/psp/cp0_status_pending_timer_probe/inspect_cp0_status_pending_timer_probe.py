#!/usr/bin/env python3
"""Fail-closed post-link inspection for the CP0 Status pending-timer probe."""
import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent
EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_FLAGS = {"IoFileMgrForKernel": 0x0001, "ModuleMgrForUser": 0x4001}
OUTPUT_PATH = b"host0:/psprecomp_cp0_status_pending_timer_v1.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
CRITICAL_LEAF = "cp0_status_pending_timer_probe_leaf"
CRITICAL_LEAF_KEY = "critical_leaf_exact"


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


UTIL = load_module("psprecomp_cp0_pending_elf_utilities", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE
BUILD = load_module("psprecomp_cp0_status_pending_timer_build_id", HERE / "generate_build_id.py")


class InspectionError(ValueError):
    """The linked CP0 Status pending-timer probe violates its static contract."""


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def inspect_imports(image):
    old_imports = BASE.EXPECTED_IMPORTS
    old_flags = BASE.EXPECTED_IMPORT_FLAGS
    try:
        BASE.EXPECTED_IMPORTS = EXPECTED_IMPORTS
        BASE.EXPECTED_IMPORT_FLAGS = EXPECTED_FLAGS
        found = BASE.inspect_imports(image)
        BASE.validate_imports(found)
        return found
    finally:
        BASE.EXPECTED_IMPORTS = old_imports
        BASE.EXPECTED_IMPORT_FLAGS = old_flags


def validate_module(image):
    text = image.sections.get(".text")
    if text is None or not text.data:
        raise InspectionError("missing module text")
    if not text.address <= image.entry <= text.address + len(text.data) - 4:
        raise InspectionError("module entry outside text")
    for name in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(name)
        if section is not None and section.data:
            raise InspectionError(f"unexpected lifecycle section {name}")
    BASE.inspect_lifecycle_exports(image)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    module_name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, module_name) != (0x1006, 0x0100, b"psprecomp_c0pt"):
        raise InspectionError("module identity mismatch")


def function_words(elf_path, image, name):
    symbols = UTIL.function_symbols(elf_path)
    if name not in symbols:
        raise InspectionError(f"missing function symbol {name}")
    address, size = symbols[name]
    if size % 4 or size == 0:
        raise InspectionError("leaf size is not word-aligned")
    words = struct.unpack(f"<{size // 4}I", image.read_virtual(address, size))
    return address, words


def is_mfc0(word, rd=None):
    return (word >> 26) == 0x10 and ((word >> 21) & 0x1F) == 0 and (rd is None or ((word >> 11) & 0x1F) == rd)


def is_mtc0(word, rd=None):
    return (word >> 26) == 0x10 and ((word >> 21) & 0x1F) == 4 and (rd is None or ((word >> 11) & 0x1F) == rd)


def is_mfic(word):
    return (word >> 26) == 0x1C and (word & 0x3F) == 0x24


def is_mtic(word):
    return (word >> 26) == 0x1C and (word & 0x3F) == 0x26


def count_leaf_instructions(words):
    counts = {
        "mfc0_status": 0,
        "mtc0_status": 0,
        "mfc0_cause": 0,
        "mfc0_count": 0,
        "mfc0_compare": 0,
        "mtc0_compare": 0,
        "mtc0_count": 0,
        "mfic": 0,
        "mtic": 0,
        "cache": 0,
        "ll": 0,
        "sc": 0,
        "calls": 0,
    }
    for word in words:
        opcode = word >> 26
        rd = (word >> 11) & 0x1F
        if is_mfc0(word, 12):
            counts["mfc0_status"] += 1
        elif is_mfc0(word, 13):
            counts["mfc0_cause"] += 1
        elif is_mfc0(word, 9):
            counts["mfc0_count"] += 1
        elif is_mfc0(word, 11):
            counts["mfc0_compare"] += 1
        elif is_mtc0(word, 12):
            counts["mtc0_status"] += 1
        elif is_mtc0(word, 11):
            counts["mtc0_compare"] += 1
        elif is_mtc0(word, 9):
            counts["mtc0_count"] += 1
        if is_mfic(word):
            counts["mfic"] += 1
        if is_mtic(word):
            counts["mtic"] += 1
        counts["cache"] += opcode == 0x2F
        counts["ll"] += opcode == 0x30
        counts["sc"] += opcode == 0x38
        counts["calls"] += opcode == 0x03 or (opcode == 0 and (word & 0x3F) == 0x09)
        _ = rd
    return counts


def word_positions(words, word):
    return [index for index, value in enumerate(words) if value == word]


def validate_exact_forms(words):
    required_counts = {
        0x40846000: 1,  # mtc0 a0,Status: no-op data-write dependency
        0x7C087A04: 1,  # ins t0,zero,8,8 in the InterruptMan init form
        0x35070400: 1,  # ori a3,t0,0x0400 in the InterruptMan init form
        0x40876000: 1,  # mtc0 a3,Status
        0x400F6000: 1,  # mfc0 t7,Status in the InterruptMan enable form
        0x01F07025: 1,  # or t6,t7,s0
        0x408E6000: 1,  # mtc0 t6,Status
    }
    for word, count in required_counts.items():
        actual = words.count(word)
        if actual != count:
            raise InspectionError(f"word 0x{word:08X} count mismatch: {actual}, expected {count}")
    for start, sequence in {
        "interruptman_init": [0x40086000, 0x7C087A04, 0x35070400, 0x40876000],
        "interruptman_enable": [0x400F6000, 0x01F07025, 0x408E6000],
    }.items():
        positions = [i for i in range(0, len(words) - len(sequence) + 1) if list(words[i:i + len(sequence)]) == sequence]
        if len(positions) != 1:
            raise InspectionError(f"{start} exact sequence count is {len(positions)}")


def validate_status_observation_spacing(words):
    measured_mtc0 = {
        "reboot_noop": 0x40846000,
        "interruptman_init": 0x40876000,
        "interruptman_enable": 0x408E6000,
    }
    spacing = {}
    for name, mtc0_word in measured_mtc0.items():
        positions = word_positions(words, mtc0_word)
        if len(positions) != 1:
            raise InspectionError(f"{name} mtc0 count is {len(positions)}")
        pos = positions[0]
        if pos + 1 >= len(words) or words[pos + 1] != 0x400C6000:
            raise InspectionError(f"{name} first post-MTC0 instruction is not mfc0 t4,Status")
        spacing[name] = {
            "mtc0_index": pos,
            "first_read_index": pos + 1,
            "first_read_spacing": "0 instructions between MTC0 Status and MFC0 Status",
        }
    return spacing


def validate_restore_layout(words):
    mtc0_compare = [index for index, word in enumerate(words) if is_mtc0(word, 11)]
    mtc0_status = [index for index, word in enumerate(words) if is_mtc0(word, 12)]
    mtic = [index for index, word in enumerate(words) if is_mtic(word)]
    if len(mtc0_compare) != 2:
        raise InspectionError(f"Compare write count is {len(mtc0_compare)}, expected 2")
    if len(mtc0_status) != 4:
        raise InspectionError(f"Status write count is {len(mtc0_status)}, expected 4")
    if len(mtic) != 3:
        raise InspectionError(f"MTIC count is {len(mtic)}, expected entry-disable plus two restore paths")
    if not word_positions(words, 0x40975800):
        raise InspectionError("missing temporary Compare write mtc0 s7,Compare")
    if not word_positions(words, 0x40935800):
        raise InspectionError("missing original Compare restore mtc0 s3,Compare")
    status_restore_positions = word_positions(words, 0x40916000)
    if len(status_restore_positions) != 1:
        raise InspectionError(f"Status restore mtc0 s1,Status count is {len(status_restore_positions)}")
    status_restore = status_restore_positions[0]
    compare_temp = word_positions(words, 0x40975800)[0]
    compare_restore = word_positions(words, 0x40935800)[0]
    if not (compare_temp < status_restore < compare_restore):
        raise InspectionError("postmutation restore order is not temp-Compare before Status restore before Compare restore")
    if words[status_restore + 1:status_restore + 5] != (0, 0, 0, 0):
        raise InspectionError("Status restore is not followed by four explicit nops")
    if words[compare_restore + 1:compare_restore + 5] != (0, 0, 0, 0):
        raise InspectionError("Compare restore is not followed by four explicit nops")
    post_compare_mtic = [index for index in mtic if index > compare_restore]
    if len(post_compare_mtic) != 1:
        raise InspectionError("postmutation latch restore MTIC is not uniquely after Compare restore")
    if mtic[0] >= compare_temp:
        raise InspectionError("entry latch disable is not before first Compare mutation")
    return {
        "mtic_indexes": mtic,
        "mtc0_compare_indexes": mtc0_compare,
        "mtc0_status_indexes": mtc0_status,
        "temporary_compare_index": compare_temp,
        "postmutation_status_restore_index": status_restore,
        "postmutation_compare_restore_index": compare_restore,
        "postmutation_latch_restore_index": post_compare_mtic[0],
    }


def validate_memory_surface(words):
    allowed_bases = {29, 30, 24}  # sp, fp, t8(row pointer derived from fp)
    for index, word in enumerate(words):
        opcode = word >> 26
        function = word & 0x3F
        if opcode == 0x03 or (opcode == 0 and function == 0x09):
            raise InspectionError(f"forbidden call in leaf word {index}")
        if opcode == 0x2F:
            raise InspectionError(f"forbidden CACHE in leaf word {index}")
        if opcode in (0x30, 0x38):
            raise InspectionError(f"forbidden LL/SC in leaf word {index}")
        if opcode == 0 and function in (0x0C, 0x0D):
            raise InspectionError(f"forbidden SYSCALL/BREAK in leaf word {index}")
        if opcode == 0x10 and function in (0x18, 0x10):
            raise InspectionError(f"forbidden COP0 return/TLB-form instruction in leaf word {index}")
        if opcode in {0x20, 0x21, 0x23, 0x24, 0x25, 0x28, 0x29, 0x2B}:
            base = (word >> 21) & 0x1F
            if base not in allowed_bases:
                raise InspectionError(f"unexpected load/store base r{base} in leaf word {index}")


def validate_leaf(elf_path, image):
    address, words = function_words(elf_path, image, CRITICAL_LEAF)
    expected = BUILD.SEQUENCE_WORDS[CRITICAL_LEAF_KEY]
    if not expected:
        raise InspectionError("critical leaf tuple is not pinned")
    if tuple(words) != tuple(expected):
        raise InspectionError("critical leaf instruction tuple mismatch")
    counts = count_leaf_instructions(words)
    if counts["mtc0_count"] != 0:
        raise InspectionError("leaf writes Count")
    if counts["mtc0_compare"] != 2:
        raise InspectionError("leaf does not have exactly two Compare writes")
    if counts["cache"] or counts["ll"] or counts["sc"]:
        raise InspectionError(f"forbidden memory-control instruction count: {counts}")
    if counts["calls"]:
        raise InspectionError(f"leaf contains call instruction count: {counts['calls']}")
    validate_exact_forms(words)
    spacing = validate_status_observation_spacing(words)
    restore_layout = validate_restore_layout(words)
    validate_memory_surface(words)
    return address, words, counts, spacing, restore_layout


def validate_surface(elf_path, image):
    leaf_address, leaf_words, leaf_counts, spacing, restore_layout = validate_leaf(elf_path, image)
    text = image.sections[".text"]
    leaf_start = leaf_address - text.address
    leaf_end = leaf_start + len(leaf_words) * 4
    allowed_cop0_regs = {9, 11, 12, 13}
    for offset in range(0, len(text.data), 4):
        word = struct.unpack_from("<I", text.data, offset)[0]
        opcode = word >> 26
        function = word & 0x3F
        in_leaf = leaf_start <= offset < leaf_end
        if opcode == 0x10:
            if not in_leaf:
                raise InspectionError(f"unreviewed COP0 at .text+0x{offset:x}")
            cop0_reg = (word >> 11) & 0x1F
            if cop0_reg not in allowed_cop0_regs:
                raise InspectionError(f"forbidden CP0 register {cop0_reg} at .text+0x{offset:x}")
        if opcode == 0x1C and function in (0x24, 0x26) and not in_leaf:
            raise InspectionError(f"unreviewed MFIC/MTIC at .text+0x{offset:x}")
        if opcode in (0x2F, 0x30, 0x38) or (opcode == 0 and function in (0x0C, 0x0D)):
            raise InspectionError(f"forbidden instruction at .text+0x{offset:x}")
    return leaf_address, leaf_words, leaf_counts, spacing, restore_layout


def validate_storage(elf_path, elf, prx_path, prx):
    record = UTIL.object_symbols(elf_path).get("record", (None, None))
    if record[1] != BUILD.RECORD_SIZE_BYTES:
        raise InspectionError(f"record size mismatch: {record[1]}")
    for label, binary, image in (("ELF", elf_path, elf), ("PRX", prx_path, prx)):
        if binary.read_bytes().count(OUTPUT_PATH) != 1:
            raise InspectionError(f"{label} output path mismatch")
        blob = b"".join(section.data for section in image.sections.values()).lower()
        if any(item in blob for item in FORBIDDEN_STORAGE):
            raise InspectionError(f"{label} includes forbidden storage")


def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "row_size_bytes": BUILD.ROW_SIZE_BYTES,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "prx_sha256": sha256(prx_path),
        "source_bundle_sha256": BUILD.bundle_hash(sources, profile_path),
        "sequence_words_sha256": BUILD.sequence_hash(),
        "trace_profile_sha256": sha256(profile_path),
        "temp_delta": f"0x{BUILD.TEMP_DELTA:08x}",
        "poll_after_deadline_delta": f"0x{BUILD.POLL_AFTER_DEADLINE_DELTA:08x}",
        "poll_iteration_max": f"0x{BUILD.POLL_ITERATION_MAX:08x}",
        "preflight_count_sample_max": f"0x{BUILD.PREFLIGHT_COUNT_SAMPLE_MAX:08x}",
        "orig_min_delta": f"0x{BUILD.ORIG_MIN_DELTA:08x}",
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise InspectionError(f"manifest {key} mismatch")
    elf = BASE.parse_elf(elf_path)
    prx = BASE.parse_elf(prx_path)
    validate_module(elf)
    validate_module(prx)
    if inspect_imports(elf) != inspect_imports(prx):
        raise InspectionError("ELF/PRX imports differ")
    leaf_address, leaf_words, leaf_counts, spacing, restore_layout = validate_surface(elf_path, elf)
    prx_leaf_address, prx_leaf_words, prx_leaf_counts, prx_spacing, prx_restore_layout = validate_surface(elf_path, prx)
    if (leaf_address, leaf_words, leaf_counts, spacing, restore_layout) != (prx_leaf_address, prx_leaf_words, prx_leaf_counts, prx_spacing, prx_restore_layout):
        raise InspectionError("ELF/PRX leaf differs")
    validate_storage(elf_path, elf, prx_path, prx)
    leaf_bytes = b"".join(word.to_bytes(4, "little") for word in BUILD.sequence_words())
    return {
        "schema": "psprecomp.cp0-status-pending-timer-probe.static-inspection.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "static_inspection_passed_not_executed",
        "artifacts": {
            "elf_sha256": sha256(elf_path),
            "prx_sha256": sha256(prx_path),
            "manifest_sha256": sha256(manifest_path),
            **expected,
        },
        "module": {"attributes": "0x1006", "name": "psprecomp_c0pt", "output": "exclusive host0 binary record"},
        "critical_leaf": {"address": f"0x{leaf_address:08X}", "size": len(leaf_bytes), "word_count": len(BUILD.sequence_words()), "sha256": sha256_bytes(leaf_bytes)},
        "instruction_policy": {
            **leaf_counts,
            "forbidden": ["Count writes", "extra Compare writes", "unreviewed COP0", "CACHE", "LL", "SC", "SYSCALL", "BREAK", "ERET", "raw MMIO load/store base"],
        },
        "status_observation_spacing": spacing,
        "restore_layout": restore_layout,
        "operational_limits": [
            "static inspection pins exact linked bytes; it is not a WCET proof under cache or memory stalls",
            "the second row observation is a later sample after stores and Cause/Count reads, not a 4-NOP hazard readback",
        ],
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", required=True, type=pathlib.Path)
    parser.add_argument("--prx", required=True, type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = inspect(args.elf, args.prx, args.manifest, args.profile, args.sources)
        args.output.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    except (OSError, ValueError, InspectionError) as error:
        print(f"cp0-status-pending-timer inspection failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
