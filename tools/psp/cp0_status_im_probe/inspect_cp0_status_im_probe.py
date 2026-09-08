#!/usr/bin/env python3
"""Fail-closed post-link inspection for the CP0 Status IM-mask probe."""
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
OUTPUT_PATH = b"host0:/psprecomp_cp0_status_im_v1.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
CRITICAL_LEAF = "cp0_status_im_probe_leaf"
CRITICAL_LEAF_KEY = "critical_leaf_exact"

def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module

UTIL = load_module("psprecomp_cp0_im_elf_utilities", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE
BUILD = load_module("psprecomp_cp0_status_im_build_id", HERE / "generate_build_id.py")

class InspectionError(ValueError):
    """The linked CP0 Status IM probe violates its static contract."""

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
    if (attributes, version, module_name) != (0x1006, 0x0100, b"psprecomp_c0im"):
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

def count_leaf_instructions(words):
    counts = {"mfc0_status": 0, "mtc0_status": 0, "mfc0_cause": 0, "mfic": 0, "mtic": 0}
    for word in words:
        opcode = word >> 26
        rs = (word >> 21) & 0x1F
        cop0_reg = (word >> 11) & 0x1F
        function = word & 0x3F
        if opcode == 0x10 and rs == 0 and cop0_reg == 12:
            counts["mfc0_status"] += 1
        elif opcode == 0x10 and rs == 4 and cop0_reg == 12:
            counts["mtc0_status"] += 1
        elif opcode == 0x10 and rs == 0 and cop0_reg == 13:
            counts["mfc0_cause"] += 1
        elif opcode == 0x1C and function == 0x24:
            counts["mfic"] += 1
        elif opcode == 0x1C and function == 0x26:
            counts["mtic"] += 1
    return counts

def validate_leaf(elf_path, image):
    address, words = function_words(elf_path, image, CRITICAL_LEAF)
    expected = BUILD.SEQUENCE_WORDS[CRITICAL_LEAF_KEY]
    if not expected:
        raise InspectionError("critical leaf tuple is not pinned")
    if tuple(words) != tuple(expected):
        raise InspectionError("critical leaf instruction tuple mismatch")
    required_words = {
        0x40086000: 2,  # mfc0 t0,Status: prepare and exact firmware init
        0x7C087A04: 2,  # ins t0,zero,8,8: prepare and exact firmware init
        0x40886000: 1,  # mtc0 t0,Status: prepare IM zero
        0x35070400: 1,  # ori a3,t0,0x400
        0x40876000: 1,  # mtc0 a3,Status
        0x400F6000: 1,  # mfc0 t7,Status
        0x408E6000: 1,  # mtc0 t6,Status
    }
    for word, count in required_words.items():
        if words.count(word) != 4 * count:
            raise InspectionError(f"word 0x{word:08x} count mismatch")
    counts = count_leaf_instructions(words)
    expected_counts = {
        "mfc0_status": 42,
        "mtc0_status": 16,
        "mfc0_cause": 30,
        "mfic": 18,
        "mtic": 2,
    }
    if counts != expected_counts:
        raise InspectionError(f"critical leaf instruction counts mismatch: {counts}")
    return address, words, counts

def validate_surface(elf_path, image):
    leaf_address, leaf_words, leaf_counts = validate_leaf(elf_path, image)
    text = image.sections[".text"]
    leaf_start = leaf_address - text.address
    leaf_end = leaf_start + len(leaf_words) * 4
    allowed_cop0_regs = {12, 13}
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
        forbidden = (
            opcode in (0x2F, 0x30, 0x38)
            or (opcode == 0 and function in (0x0C, 0x0D))
            or (opcode == 0x10 and function in (0x18, 0x10))
            or (opcode == 0x1C and function in (0x24, 0x26) and not in_leaf)
        )
        if forbidden:
            raise InspectionError(f"forbidden instruction at .text+0x{offset:x}")
    leaf_counts = count_leaf_instructions(leaf_words)
    return leaf_address, leaf_words, leaf_counts

def validate_storage(elf_path, elf, prx_path, prx):
    record = UTIL.object_symbols(elf_path).get("record", (None, None))
    if record[1] != BUILD.RECORD_SIZE_BYTES:
        raise InspectionError("record size mismatch")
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
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise InspectionError(f"manifest {key} mismatch")
    elf = BASE.parse_elf(elf_path)
    prx = BASE.parse_elf(prx_path)
    validate_module(elf); validate_module(prx)
    if inspect_imports(elf) != inspect_imports(prx):
        raise InspectionError("ELF/PRX imports differ")
    leaf_address, leaf_words, leaf_counts = validate_surface(elf_path, elf)
    prx_leaf_address, prx_leaf_words, prx_leaf_counts = validate_surface(elf_path, prx)
    if (leaf_address, leaf_words, leaf_counts) != (prx_leaf_address, prx_leaf_words, prx_leaf_counts):
        raise InspectionError("ELF/PRX leaf differs")
    validate_storage(elf_path, elf, prx_path, prx)
    leaf_bytes = b"".join(word.to_bytes(4, "little") for word in BUILD.sequence_words())
    return {
        "schema": "psprecomp.cp0-status-im-probe.static-inspection.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "static_inspection_passed_not_executed",
        "artifacts": {"elf_sha256": sha256(elf_path), "prx_sha256": sha256(prx_path), "manifest_sha256": sha256(manifest_path), **expected},
        "module": {"attributes": "0x1006", "name": "psprecomp_c0im", "output": "exclusive host0 binary record"},
        "critical_leaf": {"address": f"0x{leaf_address:08X}", "size": len(leaf_bytes), "word_count": len(BUILD.sequence_words()), "sha256": sha256_bytes(leaf_bytes)},
        "instruction_policy": {**leaf_counts, "forbidden": ["Count", "Compare", "TagLo", "TagHi", "CACHE", "LL", "SC", "SYSCALL", "BREAK", "ERET"]},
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
        print(f"cp0-status-im inspection failed: {error}", file=sys.stderr)
        return 2
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
