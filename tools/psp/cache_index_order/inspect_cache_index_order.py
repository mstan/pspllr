#!/usr/bin/env python3
import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
BUILD = None
BASE = None
UTIL = None

EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "LoadCoreForKernel": (0x2952F5AC,),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_IMPORT_FLAGS = {
    "IoFileMgrForKernel": 0x0001,
    "LoadCoreForKernel": 0x0001,
    "ModuleMgrForUser": 0x4001,
}
EXPECTED_OBJECTS = {
    "record": 33080,
    "data_buffer": 16384,
}
OUTPUT_PATH = b"host0:/psprecomp_cache_index_order_v1.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
ALLOWED_CACHE_WORDS = {0xBCB40000}
ALLOWED_INTERRUPT_WORDS = {0x70020024, 0x70030024, 0x70000026, 0x70020026}
MAX_BSS_BYTES = 65536
MAX_STATIC_SECTION_BYTES = 98304
MAX_PT_LOAD_EXTENT_BYTES = 131072


class InspectionError(ValueError):
    """A linked payload violates the reviewed instruction or storage contract."""


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def init_modules():
    global BUILD, BASE, UTIL
    if BUILD is None:
        BUILD = load_module("psprecomp_cache_index_order_build_id", HERE / "generate_build_id.py")
    if UTIL is None:
        UTIL = load_module("psprecomp_cache_index_order_elf_utilities", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
        BASE = UTIL.BASE


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def opcode(word): return word >> 26

def rs(word): return (word >> 21) & 0x1F

def rt(word): return (word >> 16) & 0x1F

def imm16(word):
    value = word & 0xFFFF
    return value - 0x10000 if value & 0x8000 else value


def assert_word(name, words, index, expected):
    if words[index] != expected:
        raise InspectionError(f"{name}[{index}] expected 0x{expected:08X}, got 0x{words[index]:08X}")


def assert_load(name, words, index, target, base, offset):
    word = words[index]
    if opcode(word) != 0x23 or rs(word) != base or rt(word) != target or imm16(word) != offset:
        raise InspectionError(f"{name}[{index}] is not lw r{target},{offset}(r{base})")


def assert_store(name, words, index, source, base, offset):
    word = words[index]
    if opcode(word) != 0x2B or rs(word) != base or rt(word) != source or imm16(word) != offset:
        raise InspectionError(f"{name}[{index}] is not sw r{source},{offset}(r{base})")


def assert_addiu(name, words, index, target, base, immediate):
    word = words[index]
    if opcode(word) != 0x09 or rs(word) != base or rt(word) != target or imm16(word) != immediate:
        raise InspectionError(f"{name}[{index}] is not addiu r{target},r{base},{immediate}")


def assert_cache(name, words, index, selector, base, offset=0):
    word = words[index]
    if opcode(word) != 0x2F or rs(word) != base or rt(word) != selector or imm16(word) != offset:
        raise InspectionError(f"{name}[{index}] is not cache 0x{selector:02X},{offset}(r{base})")


def assert_branch_to(name, words, index, op, left, right, target_index):
    word = words[index]
    if opcode(word) != op or rs(word) != left or rt(word) != right or index + 1 + imm16(word) != target_index:
        raise InspectionError(f"{name}[{index}] branch target mismatch")


def validate_decoded_sequence_contract(name, words):
    if name != "psprecomp_cache_index_order_trial":
        raise InspectionError(f"unexpected sequence {name}")
    if len(words) != 85:
        raise InspectionError(f"{name} length mismatch: {len(words)}")
    for index, expected in ((0, 0x00804025), (1, 0x70020024),
                            (3, 0x70000026), (4, 0x70030024),
                            (80, 0x70020026), (81, 0x70030024),
                            (83, 0x03E00008), (84, 0x00000000)):
        assert_word(name, words, index, expected)
    assert_addiu(name, words, 6, 2, 29, 4)
    for index, source, offset in ((2, 2, 124), (5, 3, 128),
                                  (7, 2, 136), (8, 0, 140),
                                  (9, 0, 144), (10, 0, 148),
                                  (55, 2, 84), (57, 2, 88),
                                  (59, 2, 92), (61, 2, 96),
                                  (66, 2, 100), (68, 2, 104),
                                  (70, 2, 108), (74, 2, 112),
                                  (76, 2, 116), (78, 2, 120),
                                  (82, 3, 132)):
        assert_store(name, words, index, source, 8, offset)
    for index, target, offset in ((11, 9, 0), (12, 10, 4),
                                  (13, 11, 24), (14, 12, 32),
                                  (15, 13, 40), (16, 14, 28),
                                  (17, 15, 36), (18, 24, 44),
                                  (19, 25, 68), (20, 6, 72),
                                  (21, 7, 76), (62, 5, 48),
                                  (79, 2, 124)):
        assert_load(name, words, index, target, 8, offset)
    for index, target, base in ((48, 2, 11), (51, 2, 12),
                                (56, 2, 14), (58, 2, 15),
                                (60, 2, 24), (65, 2, 14),
                                (67, 2, 15), (69, 2, 24),
                                (73, 2, 14), (75, 2, 15),
                                (77, 2, 24)):
        assert_load(name, words, index, target, base, 0)
    for index, source, base in ((30, 6, 12), (31, 25, 11),
                                (34, 25, 11), (37, 6, 12),
                                (40, 25, 11), (41, 6, 12),
                                (42, 7, 13)):
        assert_store(name, words, index, source, base, 0)
    assert_cache(name, words, 63, 0x14, 5)
    assert_cache(name, words, 71, 0x14, 5)
    assert_word(name, words, 64, 0x0000000F)
    assert_word(name, words, 72, 0x0000000F)
    assert_branch_to(name, words, 22, 0x04, 9, 0, 34)
    assert_branch_to(name, words, 25, 0x04, 2, 0, 37)
    assert_branch_to(name, words, 28, 0x04, 2, 0, 40)
    assert_branch_to(name, words, 32, 0x04, 0, 0, 42)
    assert_branch_to(name, words, 35, 0x04, 0, 0, 42)
    assert_branch_to(name, words, 38, 0x04, 0, 0, 42)
    assert_branch_to(name, words, 43, 0x04, 10, 0, 54)
    assert_branch_to(name, words, 46, 0x05, 2, 0, 51)
    assert_branch_to(name, words, 49, 0x04, 0, 0, 55)
    assert_branch_to(name, words, 52, 0x04, 0, 0, 55)


def inspect_imports(image):
    old_imports = BASE.EXPECTED_IMPORTS
    old_flags = BASE.EXPECTED_IMPORT_FLAGS
    try:
        BASE.EXPECTED_IMPORTS = EXPECTED_IMPORTS
        BASE.EXPECTED_IMPORT_FLAGS = EXPECTED_IMPORT_FLAGS
        imports = BASE.inspect_imports(image)
        BASE.validate_imports(imports)
        return imports
    finally:
        BASE.EXPECTED_IMPORTS = old_imports
        BASE.EXPECTED_IMPORT_FLAGS = old_flags



def pt_load_extent(path):
    data = path.read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise InspectionError("expected little-endian ELF32 image")
    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]
    if e_phentsize < 32:
        raise InspectionError("program-header entry too small")
    loads = []
    for index in range(e_phnum):
        offset = e_phoff + index * e_phentsize
        if offset + 32 > len(data):
            raise InspectionError("program-header table exceeds file")
        p_type, _p_offset, p_vaddr, _p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from("<IIIIIIII", data, offset)
        if p_type == 1:
            if p_memsz < p_filesz:
                raise InspectionError("PT_LOAD memsz smaller than filesz")
            loads.append((p_vaddr, p_memsz, p_filesz, p_flags, p_align))
    if not loads:
        raise InspectionError("missing PT_LOAD segment")
    start = min(address for address, _memsz, _filesz, _flags, _align in loads)
    end = max(address + memsz for address, memsz, _filesz, _flags, _align in loads)
    extent = end - start
    return {
        "pt_load_extent_bytes": extent,
        "max_pt_load_extent_bytes": MAX_PT_LOAD_EXTENT_BYTES,
        "segments": [
            {
                "vaddr": f"0x{address:08X}",
                "memsz": memsz,
                "filesz": filesz,
                "flags": f"0x{flags:08X}",
                "align": align,
            }
            for address, memsz, filesz, flags, align in loads
        ],
    }


def section_sizes(path):
    _data, headers, names = UTIL.section_headers(path)
    return {name: header[5] for header, name in zip(headers, names) if name}


def validate_footprint(path):
    sizes = section_sizes(path)
    bss = sizes.get(".bss", 0)
    static_total = 0
    ignored = {".symtab", ".strtab", ".shstrtab", ".comment", ".pdr",
               ".reginfo", ".MIPS.abiflags", ".gnu.attributes"}
    for name, size in sizes.items():
        if name.startswith(".") and name not in ignored:
            static_total += size
    pt = pt_load_extent(path)
    if bss > MAX_BSS_BYTES:
        raise InspectionError(f".bss footprint too large: {bss}")
    if static_total > MAX_STATIC_SECTION_BYTES:
        raise InspectionError(f"static section footprint too large: {static_total}")
    if pt["pt_load_extent_bytes"] > MAX_PT_LOAD_EXTENT_BYTES:
        raise InspectionError(f"PT_LOAD image extent too large: {pt['pt_load_extent_bytes']}")
    return {"bss_bytes": bss, "static_section_bytes": static_total,
            "max_bss_bytes": MAX_BSS_BYTES,
            "max_static_section_bytes": MAX_STATIC_SECTION_BYTES,
            **pt}


def validate_module(image):
    text = image.sections.get(".text")
    if text is None or not text.data:
        raise InspectionError("missing module text")
    if not text.address <= image.entry <= text.address + len(text.data) - 4:
        raise InspectionError("module entry is outside text")
    for forbidden in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(forbidden)
        if section is not None and section.data:
            raise InspectionError(f"unexpected lifecycle section {forbidden}")
    BASE.inspect_lifecycle_exports(image)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    module_name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, module_name) != (0x1006, 0x0100, b"psprecomp_cache_idx_order"):
        raise InspectionError("module identity mismatch")


def validate_objects(elf_path):
    symbols = UTIL.object_symbols(elf_path)
    observed = {}
    for name, expected_size in EXPECTED_OBJECTS.items():
        if name not in symbols:
            raise InspectionError(f"missing object symbol {name}")
        address, size = symbols[name]
        if size != expected_size:
            raise InspectionError(f"{name} size mismatch: expected {expected_size}, got {size}")
        if name == "data_buffer" and address % 4096:
            raise InspectionError("data_buffer is not 4096-byte aligned")
        observed[name] = {"address": f"0x{address:08X}", "size": size}
    return observed


def validate_sequences(symbol_path, image):
    symbols = UTIL.function_symbols(symbol_path)
    text = image.sections[".text"]
    ranges = []
    addresses = {}
    for name, words in BUILD.SEQUENCE_WORDS.items():
        validate_decoded_sequence_contract(name, words)
        if name not in symbols:
            raise InspectionError(f"missing sequence symbol {name}")
        address, size = symbols[name]
        expected = struct.pack(f"<{len(words)}I", *words)
        if size != len(expected):
            raise InspectionError(f"{name} size mismatch")
        if image.read_virtual(address, size) != expected:
            raise InspectionError(f"{name} instruction words differ")
        start = address - text.address
        ranges.append((start, start + size, name))
        addresses[name] = f"0x{address:08X}"
    return ranges, addresses


def validate_instruction_surface(image, ranges):
    text = image.sections[".text"].data
    def expected(offset):
        return any(start <= offset < end for start, end, _ in ranges)
    cache_count = interrupt_count = cop0_count = 0
    for offset in range(0, len(text), 4):
        word = struct.unpack_from("<I", text, offset)[0]
        op = word >> 26
        function = word & 0x3F
        if op == 0x2F:
            cache_count += 1
            if word not in ALLOWED_CACHE_WORDS or not expected(offset):
                raise InspectionError(f"unapproved CACHE word at .text+0x{offset:x}")
        if op == 0x10:
            cop0_count += 1
            if word not in (0,):
                raise InspectionError(f"unapproved COP0 word at .text+0x{offset:x}")
        if op == 0x1C and function in (0x24, 0x26):
            interrupt_count += 1
            if word not in ALLOWED_INTERRUPT_WORDS or not expected(offset):
                raise InspectionError(f"unapproved MFIC/MTIC at .text+0x{offset:x}")
        if op in (0x30, 0x38):
            raise InspectionError(f"forbidden LL/SC at .text+0x{offset:x}")
        if op == 0 and function in (0x0C, 0x0D):
            raise InspectionError(f"forbidden SYSCALL/BREAK at .text+0x{offset:x}")
    expected_cache = sum(1 for words in BUILD.SEQUENCE_WORDS.values() for word in words if word >> 26 == 0x2F)
    expected_interrupt = sum(1 for words in BUILD.SEQUENCE_WORDS.values() for word in words if word in ALLOWED_INTERRUPT_WORDS)
    if cache_count != expected_cache or interrupt_count != expected_interrupt:
        raise InspectionError("instruction count mismatch")
    return {"cache_count": cache_count, "mfic_mtic_count": interrupt_count, "cop0_count": cop0_count}


def validate_storage(elf_path, elf, prx_path, prx):
    for label, path, image in (("ELF", elf_path, elf), ("PRX", prx_path, prx)):
        data = path.read_bytes()
        if data.count(OUTPUT_PATH) != 1:
            raise InspectionError(f"{label} output path mismatch")
        blob = b"".join(section.data for section in image.sections.values()).lower()
        for forbidden in FORBIDDEN_STORAGE:
            if forbidden in blob:
                raise InspectionError(f"{label} contains forbidden storage path")


def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    init_modules()
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "prx_sha256": sha256_file(prx_path),
        "source_bundle_sha256": BUILD.bundle_hash(sources),
        "sequence_words_sha256": BUILD.sequence_hash(),
        "trace_profile_sha256": sha256_file(profile_path),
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
    objects = validate_objects(elf_path)
    elf_footprint = validate_footprint(elf_path)
    prx_footprint = validate_footprint(prx_path)
    elf_ranges, addresses = validate_sequences(elf_path, elf)
    prx_ranges, prx_addresses = validate_sequences(elf_path, prx)
    if addresses != prx_addresses or elf_ranges != prx_ranges:
        raise InspectionError("ELF/PRX sequence placement differs")
    counts = validate_instruction_surface(elf, elf_ranges)
    validate_instruction_surface(prx, prx_ranges)
    validate_storage(elf_path, elf, prx_path, prx)
    return {
        "schema": "psprecomp.cache-index-order-inspection.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "static_inspection_passed_not_executed",
        "objects": objects,
        "footprint": {"elf": elf_footprint, "prx": prx_footprint},
        "instruction_policy": {"cache14_order_rows": BUILD.ROW_COUNT,
                               "allowed_cache_words": ["0xBCB40000"],
                               "sequence_addresses": addresses,
                               **counts},
        "artifacts": {
            "elf_sha256": sha256_file(elf_path),
            "prx_sha256": sha256_file(prx_path),
            "manifest_sha256": sha256_file(manifest_path),
            "source_bundle_sha256": expected["source_bundle_sha256"],
            "sequence_words_sha256": expected["sequence_words_sha256"],
            "trace_profile_sha256": expected["trace_profile_sha256"],
        },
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
        print(f"cache-index-order inspection failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
