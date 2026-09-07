#!/usr/bin/env python3
"""Fail-closed post-link inspection for the Allegrex CACHE selector probe."""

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

EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "LoadCoreForKernel": (0x2952F5AC, 0xD8779AC6),
    "ModuleMgrForUser": (0xD8B73127,),
    "SysMemForKernel": (0x237DBD4F, 0xB6D61D02, 0x9D9A5BA1),
}
EXPECTED_IMPORT_FLAGS = {
    "IoFileMgrForKernel": 0x0001,
    "LoadCoreForKernel": 0x0001,
    "ModuleMgrForUser": 0x4001,
    "SysMemForKernel": 0x0001,
}
EXPECTED_OBJECTS = {
    "record": 100592,
    "data_buffer_block_id": 4,
    "data_buffer_allocation_base": 4,
    "data_buffer_allocation_end": 4,
    "data_buffer": 4,
    "executable_buffer": 8192,
}
MAX_BSS_BYTES = 131072
MAX_LOAD_MEMSZ_BYTES = 131072
OUTPUT_PATH = b"host0:/psprecomp_allegrex_cache_v3.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
ALLOWED_CACHE_WORDS = {0xBD610000, 0xBD630000, 0xBCF40000, 0xBCB40000,
                       0xBD78003F, 0xBC990000, 0xBC9A0000, 0xBC9B0000}
ALLOWED_COP0_WORDS = {0x4008E000, 0x4009E800, 0x4080E000, 0x4080E800,
                      0x4088E000, 0x4089E800}
ALLOWED_INTERRUPT_WORDS = {0x70020024, 0x70030024, 0x70000026, 0x70020026}


class InspectionError(ValueError):
    __doc__ = 'The linked payload differs from its bounded static contract.'


def opcode(word):
    return word >> 26


def rs(word):
    return (word >> 21) & 0x1F


def rt(word):
    return (word >> 16) & 0x1F


def rd(word):
    return (word >> 11) & 0x1F


def imm16(word):
    value = word & 0xFFFF
    return value - 0x10000 if value & 0x8000 else value


def assert_word(name, words, index, expected):
    if words[index] != expected:
        raise InspectionError(
            f"{name}[{index}] expected 0x{expected:08X}, "
            f"got 0x{words[index]:08X}")


def assert_store(name, words, index, source, base, offset):
    word = words[index]
    if opcode(word) != 0x2B or rs(word) != base or rt(word) != source or imm16(word) != offset:
        raise InspectionError(
            f"{name}[{index}] is not sw r{source},{offset}(r{base})")


def assert_load(name, words, index, target, base, offset):
    word = words[index]
    if opcode(word) != 0x23 or rs(word) != base or rt(word) != target or imm16(word) != offset:
        raise InspectionError(
            f"{name}[{index}] is not lw r{target},{offset}(r{base})")


def assert_sltu(name, words, index, target, left, right):
    word = words[index]
    if word & 0x3F != 0x2B or rs(word) != left or rt(word) != right or rd(word) != target:
        raise InspectionError(
            f"{name}[{index}] is not sltu r{target},r{left},r{right}")


def assert_branch_to(name, words, index, target_index):
    word = words[index]
    actual_target = index + 1 + imm16(word)
    if opcode(word) != 0x05 or rt(word) != 0 or actual_target != target_index:
        raise InspectionError(
            f"{name}[{index}] does not branch to instruction {target_index}")


def assert_cache(name, words, index, selector, base, offset=0):
    word = words[index]
    if opcode(word) != 0x2F or rs(word) != base or rt(word) != selector or imm16(word) != offset:
        raise InspectionError(
            f"{name}[{index}] is not cache 0x{selector:02X},{offset}(r{base})")


def assert_beq_to(name, words, index, left, right, target_index):
    word = words[index]
    actual_target = index + 1 + imm16(word)
    if opcode(word) != 0x04 or rs(word) != left or rt(word) != right or actual_target != target_index:
        raise InspectionError(
            f"{name}[{index}] is not beq r{left},r{right} to instruction {target_index}")


def validate_decoded_sequence_contract(name, words):
    if name == "allegrex_reboot_icache_0103_trial":
        if len(words) != 35:
            raise InspectionError(f"{name} length mismatch")
        for index, source, offset in (
                (2, 2, 44), (5, 3, 48), (8, 8, 56), (9, 9, 60),
                (12, 0, 64), (13, 4, 68), (16, 2, 24),
                (26, 2, 28), (32, 3, 52)):
            assert_store(name, words, index, source, 5, offset)
        assert_load(name, words, 27, 2, 5, 44)
        assert_word(name, words, 10, 0x4080E000)
        assert_word(name, words, 11, 0x4080E800)
        assert_word(name, words, 14, 0x00C0F809)
        assert_cache(name, words, 18, 0x01, 11)
        assert_cache(name, words, 19, 0x03, 11)
        assert_sltu(name, words, 21, 12, 11, 4)
        assert_branch_to(name, words, 22, 18)
        assert_word(name, words, 24, 0x00C0F809)
        return
    if name == "allegrex_reboot_dcache_14_trial":
        if len(words) != 33:
            raise InspectionError(f"{name} length mismatch")
        assert_word(name, words, 0, 0x00E05025)
        for index, source, offset in (
                (2, 2, 36), (5, 3, 40), (9, 9, 24), (10, 0, 48),
                (11, 0, 52), (12, 0, 56), (13, 6, 60), (24, 9, 28),
                (26, 9, 32), (30, 3, 44)):
            assert_store(name, words, index, source, 10, offset)
        assert_load(name, words, 6, 8, 10, 20)
        assert_store(name, words, 7, 8, 4, 0)
        assert_load(name, words, 8, 9, 5, 0)
        assert_word(name, words, 14, 0x00C01825)
        assert_word(name, words, 15, 0x00003821)
        assert_cache(name, words, 16, 0x14, 7)
        assert_cache(name, words, 17, 0x14, 7)
        assert_sltu(name, words, 19, 2, 7, 3)
        assert_branch_to(name, words, 20, 16)
        assert_load(name, words, 23, 9, 5, 0)
        assert_load(name, words, 25, 9, 4, 0)
        assert_load(name, words, 27, 2, 10, 36)
        return
    if name == "allegrex_dcache_14_way_trial":
        if len(words) != 96:
            raise InspectionError(f"{name} length mismatch")
        for index, source, offset in (
                (1, 2, 152), (4, 3, 156), (5, 0, 128),
                (6, 0, 132), (7, 0, 136), (8, 0, 140),
                (30, 24, 96), (32, 24, 100), (34, 24, 104),
                (36, 24, 108), (41, 24, 112), (43, 24, 116),
                (45, 24, 120), (47, 24, 124), (55, 24, 128),
                (57, 24, 132), (59, 24, 136), (61, 24, 140),
                (89, 2, 148), (93, 3, 160)):
            assert_store(name, words, index, source, 4, offset)
        for index, target, offset in (
                (9, 8, 28), (10, 9, 32), (11, 10, 36),
                (12, 11, 40), (13, 12, 44), (14, 13, 48),
                (15, 14, 52), (16, 15, 56), (17, 24, 80),
                (19, 24, 84), (21, 2, 0), (25, 24, 88),
                (27, 24, 92), (37, 5, 60), (48, 2, 12),
                (62, 2, 16), (63, 3, 144), (64, 6, 28),
                (65, 7, 44), (74, 6, 40), (75, 7, 56),
                (80, 6, 32), (81, 7, 48), (84, 6, 36),
                (85, 7, 52), (90, 2, 152)):
            assert_load(name, words, index, target, 4, offset)
        for index, target, base in (
                (29, 24, 12), (31, 24, 13), (33, 24, 14),
                (35, 24, 15), (40, 24, 12), (42, 24, 13),
                (44, 24, 14), (46, 24, 15), (54, 24, 12),
                (56, 24, 13), (58, 24, 14), (60, 24, 15),
                (88, 2, 6)):
            assert_load(name, words, index, target, base, 0)
        for index, source, base in ((18, 24, 8), (20, 24, 9),
                                    (26, 24, 10), (28, 24, 11),
                                    (86, 3, 7)):
            assert_store(name, words, index, source, base, 0)
        assert_word(name, words, 22, 0x2442FFFD)
        assert_branch_to(name, words, 23, 27)
        assert_cache(name, words, 38, 0x14, 5)
        assert_word(name, words, 49, 0x2442FFFE)
        assert_branch_to(name, words, 50, 62)
        assert_cache(name, words, 52, 0x14, 5)
        assert_beq_to(name, words, 66, 2, 0, 78)
        assert_beq_to(name, words, 69, 24, 0, 80)
        assert_beq_to(name, words, 72, 24, 0, 84)
        assert_beq_to(name, words, 76, 0, 0, 86)
        assert_beq_to(name, words, 78, 0, 0, 86)
        assert_word(name, words, 94, 0x03E00008)
        return
    if name == "allegrex_cache_18_line_trial":
        if len(words) != 144:
            raise InspectionError(f"{name} length mismatch")
        for index, source, base, offset in (
                (1, 2, 4, 624), (4, 3, 4, 628),
                (5, 0, 4, 636), (6, 0, 4, 640),
                (7, 0, 4, 644), (8, 0, 4, 648),
                (29, 25, 7, 0), (35, 25, 10, 0),
                (37, 25, 12, 0), (45, 25, 7, 0),
                (51, 25, 4, 576), (53, 25, 4, 580),
                (59, 25, 7, 0), (65, 25, 4, 584),
                (67, 25, 4, 588), (76, 25, 7, 0),
                (83, 25, 4, 592), (85, 25, 4, 596),
                (98, 25, 7, 0), (104, 25, 4, 600),
                (106, 25, 4, 604), (114, 25, 7, 0),
                (120, 25, 11, 0), (122, 25, 13, 0),
                (129, 25, 7, 0), (135, 25, 4, 616),
                (137, 25, 4, 620), (141, 3, 4, 632)):
            assert_store(name, words, index, source, base, offset)
        for index, target, base, offset in (
                (9, 8, 4, 20), (10, 9, 4, 24),
                (11, 10, 4, 28), (12, 11, 4, 32),
                (13, 12, 4, 36), (14, 13, 4, 40),
                (15, 14, 4, 0), (16, 15, 4, 4),
                (27, 25, 7, 0), (34, 25, 4, 568),
                (36, 25, 4, 572), (43, 25, 7, 0),
                (50, 25, 10, 0), (52, 25, 12, 0),
                (57, 25, 7, 0), (64, 25, 11, 0),
                (66, 25, 13, 0), (68, 11, 4, 44),
                (74, 25, 7, 0), (81, 11, 4, 32),
                (82, 25, 11, 0), (84, 25, 13, 0),
                (96, 25, 7, 0), (103, 25, 10, 0),
                (105, 25, 12, 0), (112, 25, 7, 0),
                (119, 25, 4, 608), (121, 25, 4, 612),
                (127, 25, 7, 0), (134, 25, 10, 0),
                (136, 25, 12, 0), (138, 2, 4, 624)):
            assert_load(name, words, index, target, base, offset)
        for index, expected in (
                (24, 0x24850070), (25, 0x00003025),
                (26, 0x00A63821), (28, 0x01063821),
                (30, 0x24C60004), (31, 0x2CC70040),
                (32, 0x14E0FFF9), (40, 0x248500B0),
                (41, 0x00003025), (42, 0x01063821),
                (44, 0x00A63821), (46, 0x24C60004),
                (47, 0x2CC70040), (48, 0x14E0FFF9),
                (54, 0x248500F0), (55, 0x00003025),
                (56, 0x01263821), (58, 0x00A63821),
                (60, 0x24C60004), (61, 0x2CC70040),
                (62, 0x14E0FFF9), (71, 0x24850130),
                (72, 0x00003025), (73, 0x01263821),
                (75, 0x00A63821), (77, 0x24C60004),
                (78, 0x2CC70040), (79, 0x14E0FFF9),
                (93, 0x24850170), (94, 0x00003025),
                (95, 0x01063821), (97, 0x00A63821),
                (99, 0x24C60004), (100, 0x2CC70040),
                (101, 0x14E0FFF9), (109, 0x248501B0),
                (110, 0x00003025), (111, 0x00A63821),
                (113, 0x01263821), (115, 0x24C60004),
                (116, 0x2CC70040), (117, 0x14E0FFF9),
                (124, 0x248501F0), (125, 0x00003025),
                (126, 0x01063821), (128, 0x00A63821),
                (130, 0x24C60004), (131, 0x2CC70040),
                (132, 0x14E0FFF9)):
            assert_word(name, words, index, expected)
        assert_beq_to(name, words, 18, 14, 24, 24)
        assert_beq_to(name, words, 20, 14, 0, 40)
        assert_beq_to(name, words, 22, 0, 0, 54)
        assert_cache(name, words, 69, 0x18, 11, 63)
        assert_word(name, words, 70, 0x0000000F)
        assert_beq_to(name, words, 86, 15, 0, 93)
        assert_beq_to(name, words, 89, 15, 24, 109)
        assert_beq_to(name, words, 91, 0, 0, 138)
        assert_beq_to(name, words, 107, 0, 0, 138)
        assert_word(name, words, 139, 0x70020026)
        assert_word(name, words, 140, 0x70030024)
        assert_word(name, words, 142, 0x03E00008)
        return
    if name.startswith("allegrex_cache_hit_"):
        if len(words) != 25:
            raise InspectionError(f"{name} length mismatch")
        selector = int(name.split("_")[3], 16)
        for index, source, offset in (
                (1, 2, 36), (4, 3, 40), (8, 9, 24), (9, 0, 48),
                (10, 0, 52), (11, 0, 56), (12, 0, 60), (16, 9, 28),
                (18, 9, 32), (22, 3, 44)):
            assert_store(name, words, index, source, 7, offset)
        assert_load(name, words, 5, 8, 7, 20)
        assert_store(name, words, 6, 8, 4, 0)
        assert_load(name, words, 7, 9, 5, 0)
        assert_cache(name, words, 13, selector, 4)
        assert_load(name, words, 15, 9, 5, 0)
        assert_load(name, words, 17, 9, 4, 0)
        assert_load(name, words, 19, 2, 7, 36)
        return
    raise InspectionError(f"{name} has no decoded contract")


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def init_modules():
    global BUILD, BASE
    if BUILD is None:
        BUILD = load_module("psprecomp_allegrex_cache_build_id",
                            HERE / "generate_build_id.py")
    if BASE is None:
        util = load_module("psprecomp_cache_elf_utilities",
                           HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
        BASE = util.BASE
        globals()["UTIL"] = util


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def inspect_imports(image):
    # SysMemForKernel's SDK stub declares version 0x11. Keep every other
    # library at its original version and retain an exact import surface.
    table = image.sections.get(".lib.stub")
    if table is None or not table.data or len(table.data) % 20:
        raise InspectionError("malformed .lib.stub")
    imports = []
    seen = set()
    for offset in range(0, len(table.data), 20):
        name, version, flags, words, variables, count, nid, stub = struct.unpack_from(
            "<IHHBBHII", table.data, offset)
        library = image.read_c_string(name)
        if library not in EXPECTED_IMPORTS or library in seen:
            raise InspectionError("unknown or duplicate import library")
        expected_version = 0x11 if library == "SysMemForKernel" else 0
        if (version, flags, words, variables, count) != (
                expected_version, EXPECTED_IMPORT_FLAGS[library], 5, 0,
                len(EXPECTED_IMPORTS[library])):
            raise InspectionError(f"unexpected import descriptor for {library}")
        nids = struct.unpack(f"<{count}I", image.read_virtual(nid, count * 4))
        if nids != EXPECTED_IMPORTS[library]:
            raise InspectionError(f"unexpected import NIDs for {library}")
        image.read_virtual(stub, count * 8)
        imports.append(BASE.Import(library, nids,
                                   tuple(stub + j * 8 for j in range(count))))
        seen.add(library)
    if seen != set(EXPECTED_IMPORTS):
        raise InspectionError("missing import library")
    return tuple(imports)


def inspect_lifecycle_exports(image, symbols):
    table = image.sections[".lib.ent"].data
    if len(table) != 16:
        raise InspectionError("bare payload must have one 16-byte export table")
    (name_address, version, flags, entry_words, variable_count,
     function_count, resident_address) = struct.unpack("<IHHBBHI", table)
    if (name_address, version, flags, entry_words, variable_count,
            function_count) != (0, 0, 0x8000, 4, 1, 2):
        raise InspectionError("unexpected bare syslib export descriptor")
    count = variable_count + function_count
    resident = image.read_virtual(resident_address, count * 8)
    nids = struct.unpack_from(f"<{count}I", resident)
    addresses = struct.unpack_from(f"<{count}I", resident, count * 4)
    if nids != BASE.EXPECTED_EXPORT_NIDS:
        raise InspectionError(
            f"lifecycle export NID mismatch: {tuple(hex(nid) for nid in nids)}"
        )
    if addresses[0] != image.entry:
        raise InspectionError("module_start export is not the ELF entry")
    text = image.sections[".text"]
    if not text.address <= addresses[1] <= text.address + len(text.data) - 8:
        raise InspectionError("module_stop export is outside payload text")
    if symbols.get("module_stop") != (addresses[1], 8):
        raise InspectionError("module_stop symbol does not match export")
    release, release_size = symbols.get("release_data_buffer", (0, 0))
    if not release_size or not text.address <= release < release + release_size <= text.address + len(text.data):
        raise InspectionError("cleanup function is outside payload text")
    expected_jump = 0x08000000 | ((release & 0x0fffffff) >> 2)
    if image.read_virtual(addresses[1], 8) != struct.pack("<II", expected_jump, 0):
        raise InspectionError("module_stop must tail-call the reviewed cleanup")
    expected_module_info = image.sections[".rodata.sceModuleInfo"].address
    if addresses[2] != expected_module_info:
        raise InspectionError(
            "module_info export address mismatch: "
            f"expected {expected_module_info}, got {addresses[2]}"
        )
    return {
        "module_start": addresses[0],
        "module_stop": addresses[1],
        "module_info": addresses[2],
    }


def validate_module(image, symbols):
    text = image.sections.get(".text")
    if text is None or not text.data:
        raise InspectionError("missing module text")
    if not text.address <= image.entry <= text.address + len(text.data) - 4:
        raise InspectionError("module entry is outside text")
    for forbidden in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(forbidden)
        if section is not None and section.data:
            raise InspectionError(f"unexpected lifecycle section {forbidden}")
    inspect_lifecycle_exports(image, symbols)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, name) != (0x1006, 0x0100,
                                      b"psprecomp_allegrex_cache"):
        raise InspectionError("module identity mismatch")


def validate_objects(elf_path):
    symbols = globals()["UTIL"].object_symbols(elf_path)
    observed = {}
    for name, expected_size in EXPECTED_OBJECTS.items():
        if name not in symbols:
            raise InspectionError(f"missing object symbol {name}")
        address, size = symbols[name]
        if size != expected_size:
            raise InspectionError(
                f"{name} size mismatch: expected {expected_size}, got {size}")
        if name == "executable_buffer" and address % 4096:
            raise InspectionError(f"{name} is not 4096-byte aligned")
        observed[name] = {"address": f"0x{address:08X}", "size": size}
    return observed


def section_sizes(path):
    _data, headers, names = globals()["UTIL"].section_headers(path)
    return {name: header[5] for header, name in zip(headers, names) if name}


def validate_load_footprint(data):
    if len(data) < 52 or data[:6] != b"\x7fELF\x01\x01":
        raise InspectionError("expected ELF32 little-endian program headers")
    offset = struct.unpack_from("<I", data, 28)[0]
    stride, count = struct.unpack_from("<HH", data, 42)
    if stride != 32 or not count or offset + stride * count > len(data):
        raise InspectionError("invalid program header table")
    spans = []
    for index in range(count):
        kind, file_offset, address, _physical, file_size, memory_size, _flags, align = struct.unpack_from(
            "<8I", data, offset + index * stride)
        if kind != 1 or memory_size == 0:
            continue
        if (file_size > memory_size or file_offset + file_size > len(data) or
                address + memory_size > 0x100000000 or
                align == 0 or align & (align - 1) or align > 4096):
            raise InspectionError("invalid load segment geometry")
        spans.append((address, address + memory_size))
    spans.sort()
    if not spans or spans[0][0] != 0:
        raise InspectionError("expected a zero-based relocatable image")
    if any(left[1] > right[0] for left, right in zip(spans, spans[1:])):
        raise InspectionError("overlapping load segments")
    extent = spans[-1][1]
    if extent > MAX_LOAD_MEMSZ_BYTES:
        raise InspectionError(f"kernel image extent {extent} exceeds {MAX_LOAD_MEMSZ_BYTES}")
    return extent


def validate_module_footprint(path):
    bss_size = section_sizes(path).get(".bss", 0)
    if bss_size > MAX_BSS_BYTES:
        raise InspectionError("BSS exceeds kernel memory budget")
    extent = validate_load_footprint(path.read_bytes())
    return {"bss_bytes": bss_size, "linked_image_extent_bytes": extent,
            "max_bss_bytes": MAX_BSS_BYTES,
            "max_linked_image_extent_bytes": MAX_LOAD_MEMSZ_BYTES}


def validate_sequences(symbol_path, image):
    symbols = globals()["UTIL"].function_symbols(symbol_path)
    text = image.sections[".text"]
    expected_ranges = []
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
        expected_ranges.append((start, start + size, name))
        addresses[name] = f"0x{address:08X}"
    return expected_ranges, addresses


def validate_instruction_surface(image, expected_ranges):
    text = image.sections[".text"].data
    if len(text) % 4:
        raise InspectionError("text is not word aligned")

    def in_expected(offset):
        return any(start <= offset < end for start, end, _ in expected_ranges)

    cache_count = 0
    cop0_count = 0
    interrupt_count = 0
    for offset in range(0, len(text), 4):
        word = struct.unpack_from("<I", text, offset)[0]
        opcode = word >> 26
        function = word & 0x3F
        special2 = opcode == 0x1C
        if opcode == 0x2F:
            cache_count += 1
            if not in_expected(offset) or word not in ALLOWED_CACHE_WORDS:
                raise InspectionError(f"unapproved CACHE word at .text+0x{offset:x}")
        if opcode == 0x10:
            cop0_count += 1
            if not in_expected(offset) or word not in ALLOWED_COP0_WORDS:
                raise InspectionError(f"unapproved COP0 word at .text+0x{offset:x}")
        if special2 and function in (0x24, 0x26):
            interrupt_count += 1
            if not in_expected(offset) or word not in ALLOWED_INTERRUPT_WORDS:
                raise InspectionError(f"unapproved MFIC/MTIC at .text+0x{offset:x}")
        if opcode in (0x30, 0x38):
            raise InspectionError(f"forbidden LL/SC at .text+0x{offset:x}")
        if opcode == 0 and function in (0x0C, 0x0D):
            raise InspectionError(f"forbidden SYSCALL/BREAK at .text+0x{offset:x}")
    expected_cache_count = sum(
        1 for words in BUILD.SEQUENCE_WORDS.values()
        for word in words if word >> 26 == 0x2F)
    expected_cop0_count = sum(
        1 for words in BUILD.SEQUENCE_WORDS.values()
        for word in words if word >> 26 == 0x10)
    expected_interrupt_count = sum(
        1 for words in BUILD.SEQUENCE_WORDS.values()
        for word in words if word in ALLOWED_INTERRUPT_WORDS)
    if (cache_count, cop0_count, interrupt_count) != (
            expected_cache_count, expected_cop0_count, expected_interrupt_count):
        raise InspectionError("instruction count mismatch")
    return {
        "cache_count": cache_count,
        "cop0_count": cop0_count,
        "mfic_mtic_count": interrupt_count,
    }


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
    symbols = globals()["UTIL"].function_symbols(elf_path)
    validate_module(elf, symbols)
    validate_module(prx, symbols)
    if inspect_imports(elf) != inspect_imports(prx):
        raise InspectionError("ELF/PRX imports differ")
    objects = validate_objects(elf_path)
    elf_footprint = validate_module_footprint(elf_path)
    prx_footprint = validate_module_footprint(prx_path)
    elf_ranges, addresses = validate_sequences(elf_path, elf)
    prx_ranges, prx_addresses = validate_sequences(elf_path, prx)
    if addresses != prx_addresses or elf_ranges != prx_ranges:
        raise InspectionError("ELF/PRX sequence placement differs")
    counts = validate_instruction_surface(elf, elf_ranges)
    validate_instruction_surface(prx, prx_ranges)
    validate_storage(elf_path, elf, prx_path, prx)
    return {
        "schema": "psprecomp.allegrex-cache-payload-inspection.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "static_inspection_passed_not_executed",
        "module": {
            "attributes": "0x1006",
            "name": "psprecomp_allegrex_cache",
            "output": "exclusive host0 binary record",
        },
        "objects": objects,
        "footprint": {"elf": elf_footprint, "prx": prx_footprint},
        "instruction_policy": {
            "reboot_selectors_under_test": ["0x01", "0x03", "0x14", "0x18"],
            "hit_calibration_selectors": ["0x19", "0x1a", "0x1b"],
            "cache18_line_trials": 72,
            "allowed_cache_words": [f"0x{x:08X}" for x in sorted(ALLOWED_CACHE_WORDS)],
            "sequence_addresses": addresses,
            **counts,
            "forbidden": ["unapproved CACHE", "unapproved COP0",
                          "unapproved MFIC/MTIC", "LL", "SC", "SYSCALL",
                          "BREAK", "flash/ms/ef storage paths"],
        },
        "artifacts": {
            "elf_sha256": sha256_file(elf_path),
            "prx_sha256": sha256_file(prx_path),
            "manifest_sha256": sha256_file(manifest_path),
            "inspector_sha256": sha256_file(pathlib.Path(__file__)),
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
        result = inspect(args.elf, args.prx, args.manifest, args.profile,
                         args.sources)
        args.output.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n",
                               encoding="utf-8")
    except (OSError, ValueError, InspectionError) as error:
        print(f"allegrex-cache inspection failed: {error}", file=sys.stderr)
        return 2
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
