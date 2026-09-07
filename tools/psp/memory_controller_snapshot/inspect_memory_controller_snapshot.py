#!/usr/bin/env python3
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


BUILD = load_module("psprecomp_memory_controller_snapshot_build", HERE / "generate_build_id.py")
UTIL = load_module("psprecomp_llsc_inspect", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE

EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_IMPORT_FLAGS = {
    "IoFileMgrForKernel": 0x0001,
    "ModuleMgrForUser": 0x4001,
}
EXPECTED_EXPORT_NIDS = (
    0xD632ACDB,
    0xCEE8593C,
)
OUTPUT_PATH = b"host0:/psprecomp_memory_controller_snapshot_v2.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
MAX_STATIC_SECTION_BYTES = 16384
MAX_PT_LOAD_EXTENT_BYTES = 16384
MMIO_LOAD_SEQUENCE = (
    0x3C08BC10, 0x35080040, 0x8D090000,
    0x3C08BC00, 0x8D090000, 0x250A0004, 0x8D090004,
    0x250A0008, 0x8D090008, 0x250A000C, 0x8D09000C,
    0x250A0030, 0x8D090030, 0x250A0034, 0x8D090034,
    0x250A0038, 0x8D090038, 0x250A003C, 0x8D09003C,
    0x250A0040, 0x8D090040, 0x250A0044, 0x8D090044,
    0x250A0048, 0x8D090048,
)
EXPECTED_READ_LEAF_WORDS = (
    0xAC850000,
    0x3C08BC10,
    0x35080040,
    0x8D090000,
    0xAC880004,
    0xAC890008,
    0x3C08BC00,
    0x8D090000,
    0xAC88000C,
    0xAC890010,
    0x250A0004,
    0x8D090004,
    0xAC8A0014,
    0xAC890018,
    0x250A0008,
    0x8D090008,
    0xAC8A001C,
    0xAC890020,
    0x250A000C,
    0x8D09000C,
    0xAC8A0024,
    0xAC890028,
    0x250A0030,
    0x8D090030,
    0xAC8A002C,
    0xAC890030,
    0x250A0034,
    0x8D090034,
    0xAC8A0034,
    0xAC890038,
    0x250A0038,
    0x8D090038,
    0xAC8A003C,
    0xAC890040,
    0x250A003C,
    0x8D09003C,
    0xAC8A0044,
    0xAC890048,
    0x250A0040,
    0x8D090040,
    0xAC8A004C,
    0xAC890050,
    0x250A0044,
    0x8D090044,
    0xAC8A0054,
    0xAC890058,
    0x250A0048,
    0x8D090048,
    0xAC8A005C,
    0xAC890060,
    0x03E00008,
    0x00000000,
)


class InspectionError(ValueError):
    """The memory-controller snapshot probe violates its static safety contract."""


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def opcode(word):
    return word >> 26


def rs(word):
    return (word >> 21) & 0x1F


def rt(word):
    return (word >> 16) & 0x1F


def imm(word):
    return word & 0xFFFF


def pt_load_extent(path):
    data = path.read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise InspectionError("expected ELF32 little-endian image")
    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]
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
    if extent > MAX_PT_LOAD_EXTENT_BYTES:
        raise InspectionError(f"PT_LOAD image extent too large: {extent}")
    return {"pt_load_extent_bytes": extent, "segments": [
        {"vaddr": f"0x{address:08X}", "memsz": memsz, "filesz": filesz,
         "flags": f"0x{flags:08X}", "align": align}
        for address, memsz, filesz, flags, align in loads]}


def section_sizes(path):
    _data, headers, names = UTIL.section_headers(path)
    return {name: header[5] for header, name in zip(headers, names) if name}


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


def validate_module(image):
    text = image.sections.get(".text")
    if text is None or not text.data:
        raise InspectionError("missing module text")
    if not text.address <= image.entry <= text.address + len(text.data) - 4:
        raise InspectionError("module entry outside text")
    for forbidden in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(forbidden)
        if section is not None and section.data:
            raise InspectionError(f"unexpected lifecycle section {forbidden}")
    inspect_lifecycle_exports(image)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    module_name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, module_name) != (0x1000, 0x0100, b"psprecomp_mcsnap"):
        raise InspectionError("module identity mismatch")


def inspect_lifecycle_exports(image):
    exports = image.sections.get(".lib.ent")
    if exports is None or len(exports.data) != 16:
        raise InspectionError("expected one 16-byte syslib export table")
    (name_address, version, flags, entry_words, variable_count,
     function_count, resident_address) = struct.unpack("<IHHBBHI", exports.data)
    if (name_address, version, flags, entry_words, variable_count, function_count) != (0, 0, 0x8000, 4, 0, 2):
        raise InspectionError("unexpected syslib export descriptor")
    resident = image.read_virtual(resident_address, 16)
    nids = struct.unpack_from("<2I", resident)
    addresses = struct.unpack_from("<2I", resident, 8)
    if nids != EXPECTED_EXPORT_NIDS:
        raise InspectionError(f"lifecycle export NID mismatch: {tuple(hex(nid) for nid in nids)}")
    if addresses[0] != image.entry:
        raise InspectionError("module_start export is not the ELF entry")
    text = image.sections[".text"]
    for address in addresses:
        if not text.address <= address <= text.address + len(text.data) - 8:
            raise InspectionError("lifecycle export target is outside text")
    return {"module_start": f"0x{addresses[0]:08X}", "module_stop": f"0x{addresses[1]:08X}"}


def validate_footprint(path):
    sizes = section_sizes(path)
    ignored = {".symtab", ".strtab", ".shstrtab", ".comment", ".pdr",
               ".reginfo", ".MIPS.abiflags", ".gnu.attributes"}
    static_total = sum(size for name, size in sizes.items()
                       if name.startswith(".") and name not in ignored)
    if static_total > MAX_STATIC_SECTION_BYTES:
        raise InspectionError(f"static footprint too large: {static_total}")
    return {"static_section_bytes": static_total, **pt_load_extent(path)}


def function_words(elf_path, image, name):
    symbols = UTIL.function_symbols(elf_path)
    if name not in symbols:
        raise InspectionError(f"missing function symbol {name}")
    address, size = symbols[name]
    if size % 4 or size == 0:
        raise InspectionError(f"{name} size is not word-aligned")
    data = image.read_virtual(address, size)
    return address, tuple(struct.unpack(f"<{size // 4}I", data))


def validate_read_leaf(elf_path, image):
    address, words = function_words(elf_path, image, "psprecomp_memory_controller_snapshot_read")
    validate_read_leaf_words(words)
    loads = [word for word in words if opcode(word) == 0x23]
    mmio_loads = [word for word in loads if rs(word) == 8]
    return address, len(words) * 4, mmio_loads


def validate_read_leaf_words(words):
    if tuple(words) != EXPECTED_READ_LEAF_WORDS:
        raise InspectionError("read leaf exact word tuple mismatch")
    cursor = 0
    for expected in MMIO_LOAD_SEQUENCE:
        while cursor < len(words) and words[cursor] != expected:
            cursor += 1
        if cursor >= len(words):
            raise InspectionError(f"read leaf missing ordered word 0x{expected:08X}")
        cursor += 1
    loads = [word for word in words if opcode(word) == 0x23]
    mmio_loads = [word for word in loads if rs(word) == 8]
    if len(mmio_loads) != BUILD.ADDRESS_COUNT:
        raise InspectionError(f"expected twelve t0-based loads, got {len(mmio_loads)}")
    if tuple(imm(word) for word in mmio_loads) != (0, 0, 4, 8, 12, 0x30, 0x34, 0x38, 0x3C, 0x40, 0x44, 0x48):
        raise InspectionError("MMIO load offsets mismatch")
    for word in words:
        op = opcode(word)
        if op == 0x2B and rs(word) != 4:
            raise InspectionError(f"leaf store does not target record pointer: 0x{word:08X}")
        if op in (0x28, 0x29, 0x2B) and rs(word) == 8:
            raise InspectionError(f"leaf contains MMIO store: 0x{word:08X}")
        if op == 0x2F:
            raise InspectionError("leaf contains CACHE")
        if op == 0x10:
            raise InspectionError("leaf contains COP0")
        if op in (0x30, 0x38):
            raise InspectionError("leaf contains LL/SC")


def validate_instruction_surface(image, leaf_address, leaf_size):
    text = image.sections[".text"]
    leaf_start = leaf_address - text.address
    leaf_end = leaf_start + leaf_size
    sensitive = {"cache": 0, "cop0": 0, "llsc": 0, "mmio_lui": 0, "mmio_store": 0}
    for offset in range(0, len(text.data), 4):
        word = struct.unpack_from("<I", text.data, offset)[0]
        op = opcode(word)
        in_leaf = leaf_start <= offset < leaf_end
        if op == 0x0F and rt(word) == 8 and imm(word) in (0xBC00, 0xBC10):
            sensitive["mmio_lui"] += 1
            if not in_leaf:
                raise InspectionError(f"MMIO base LUI outside read leaf at .text+0x{offset:x}")
        if op in (0x28, 0x29, 0x2B) and rs(word) == 8:
            sensitive["mmio_store"] += 1
            raise InspectionError(f"MMIO store through t0 at .text+0x{offset:x}")
        if op == 0x2F:
            sensitive["cache"] += 1
            raise InspectionError(f"CACHE instruction at .text+0x{offset:x}")
        if op == 0x10:
            sensitive["cop0"] += 1
            raise InspectionError(f"COP0 instruction at .text+0x{offset:x}")
        if op in (0x30, 0x38):
            sensitive["llsc"] += 1
            raise InspectionError(f"LL/SC instruction at .text+0x{offset:x}")
        if op == 0 and (word & 0x3F) in (0x0C, 0x0D):
            raise InspectionError(f"SYSCALL/BREAK at .text+0x{offset:x}")
    if sensitive["mmio_lui"] != 2:
        raise InspectionError(f"expected exactly two MMIO LUI words, got {sensitive['mmio_lui']}")
    return sensitive


def validate_storage(path, image):
    data = path.read_bytes()
    if data.count(OUTPUT_PATH) != 1:
        raise InspectionError(f"{path.name} output path is absent or duplicated")
    blob = b"".join(section.data for section in image.sections.values()).lower()
    for forbidden in FORBIDDEN_STORAGE:
        if forbidden in blob:
            raise InspectionError(f"{path.name} contains forbidden storage path")


def validate_manifest(manifest_path, prx_path, profile_path, research_path, memoryop_path, sources):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "address_count": BUILD.ADDRESS_COUNT,
        "snapshot_count": BUILD.SNAPSHOT_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "prx_sha256": sha256_file(prx_path),
        "source_bundle_sha256": BUILD.source_digest(sources),
        "trace_profile_sha256": sha256_file(profile_path),
        "research_doc_sha256": sha256_file(research_path),
        "uofw_memoryop_sha256": sha256_file(memoryop_path),
        "address_sha256": BUILD.address_digest(),
        "mmio_addresses": [f"0x{address:08X}" for address in BUILD.MMIO_ADDRESSES],
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise InspectionError(f"manifest {key} mismatch")
    return manifest


def inspect(elf_path, prx_path, manifest_path, profile_path, research_path, memoryop_path, sources):
    manifest = validate_manifest(manifest_path, prx_path, profile_path, research_path, memoryop_path, sources)
    elf = BASE.parse_elf(elf_path)
    prx = BASE.parse_elf(prx_path)
    validate_module(elf)
    validate_module(prx)
    if inspect_imports(elf) != inspect_imports(prx):
        raise InspectionError("ELF/PRX imports differ")
    leaf_address, leaf_words = function_words(elf_path, elf, "psprecomp_memory_controller_snapshot_read")
    validate_read_leaf_words(leaf_words)
    leaf_size = len(leaf_words) * 4
    mmio_loads = [word for word in leaf_words if opcode(word) == 0x23 and rs(word) == 8]
    validate_read_leaf(elf_path, prx)
    surface = validate_instruction_surface(elf, leaf_address, leaf_size)
    validate_instruction_surface(prx, leaf_address, leaf_size)
    validate_storage(elf_path, elf)
    validate_storage(prx_path, prx)
    return {
        "schema": "psprecomp.memory-controller-snapshot.static-inspection.v2",
        "review_status": "static_inspection_passed_not_executed",
        "probe_id": BUILD.PROBE_ID,
        "manifest": manifest,
        "read_leaf": {
            "address": f"0x{leaf_address:08X}",
            "size": leaf_size,
            "exact_words": [f"0x{word:08X}" for word in leaf_words],
            "mmio_load_words": [f"0x{word:08X}" for word in mmio_loads],
            "mmio_addresses": [f"0x{address:08X}" for address in BUILD.MMIO_ADDRESSES],
        },
        "instruction_policy": surface,
        "footprint": {"elf": validate_footprint(elf_path), "prx": validate_footprint(prx_path)},
        "artifacts": {"elf_sha256": sha256_file(elf_path),
                      "prx_sha256": sha256_file(prx_path),
                      "manifest_sha256": sha256_file(manifest_path),
                      "source_bundle_sha256": manifest["source_bundle_sha256"],
                      "trace_profile_sha256": manifest["trace_profile_sha256"]},
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", required=True, type=pathlib.Path)
    parser.add_argument("--prx", required=True, type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("--research", required=True, type=pathlib.Path)
    parser.add_argument("--memoryop", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = inspect(args.elf, args.prx, args.manifest, args.profile, args.research, args.memoryop, args.sources)
        args.output.write_bytes((json.dumps(result, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    except (OSError, json.JSONDecodeError, RuntimeError, InspectionError) as error:
        print(f"memory-controller snapshot inspection failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
