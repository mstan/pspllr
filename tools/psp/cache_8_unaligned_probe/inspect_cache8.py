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


BUILD = load_module("psprecomp_cache8_build", HERE / "generate_build_id.py")
UTIL = load_module("psprecomp_llsc_inspect", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE

EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "LoadCoreForKernel": (0x2952F5AC, 0xD8779AC6),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_IMPORT_FLAGS = {
    "IoFileMgrForKernel": 0x0001,
    "LoadCoreForKernel": 0x0001,
    "ModuleMgrForUser": 0x4001,
}
OUTPUT_PATH = b"host0:/psprecomp_cache8_unaligned_v1.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
EXPECTED_OBJECTS = {"record": BUILD.RECORD_SIZE_BYTES, "code_buffer": 32768}
MAX_STATIC_SECTION_BYTES = 98304
MAX_PT_LOAD_EXTENT_BYTES = 131072
CACHE8_WORD = 0xBC880000
LOAD_OPERAND_BASE_WORD = 0x8D040050  # lw a0,80(t0)
CRITICAL_LEAF_KEY = "critical_leaf_exact"
EXPECTED_LEAF_WORDS = BUILD.SEQUENCE_WORDS[CRITICAL_LEAF_KEY]
ALLOWED_INTERRUPT_WORDS = {0x70020024, 0x70030024, 0x70000026, 0x70020026}
ALLOWED_COP0_WORDS = {0x4008E000, 0x4009E800, 0x4080E000, 0x4080E800, 0x408EE000, 0x408FE800}
BRIDGED_SECTIONS = (
    ".text", ".sceStub.text", ".lib.ent.top", ".lib.ent", ".lib.ent.btm",
    ".lib.stub.top", ".lib.stub", ".lib.stub.btm", ".rodata.sceModuleInfo",
    ".rodata.sceResident", ".rodata.sceNid", ".rodata",
)


class InspectionError(ValueError):
    """The CACHE8 I-cache probe violates its static safety contract."""


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    return sha256_bytes(path.read_bytes())


def opcode(word):
    return word >> 26


def rs(word):
    return (word >> 21) & 0x1F


def rt(word):
    return (word >> 16) & 0x1F


def imm16(word):
    value = word & 0xFFFF
    return value - 0x10000 if value & 0x8000 else value


def section_bytes(image, name: str) -> bytes:
    section = image.sections.get(name)
    return b"" if section is None else bytes(section.data)


def all_section_bytes(image) -> bytes:
    return b"".join(section.data for section in image.sections.values())


def exact_leaf_hash() -> str:
    return sha256_bytes(b"".join(word.to_bytes(4, "little") for word in EXPECTED_LEAF_WORDS))


def pt_load_extent(path):
    data = path.read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise InspectionError("expected ELF32 little-endian image")
    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]
    if e_phentsize < 32 or e_phoff > len(data):
        raise InspectionError("invalid program-header table")
    loads = []
    for index in range(e_phnum):
        offset = e_phoff + index * e_phentsize
        if offset + 32 > len(data):
            raise InspectionError("program-header table exceeds file")
        p_type, p_offset, p_vaddr, _p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from("<IIIIIIII", data, offset)
        if p_type == 1:
            if p_memsz < p_filesz:
                raise InspectionError("PT_LOAD memsz smaller than filesz")
            if p_offset > len(data) or p_filesz > len(data) - p_offset:
                raise InspectionError("PT_LOAD file span exceeds image")
            if p_memsz and p_vaddr > 0xFFFFFFFF - p_memsz:
                raise InspectionError("PT_LOAD virtual span wraps")
            loads.append((p_vaddr, p_memsz, p_filesz, p_flags, p_align))
    if not loads:
        raise InspectionError("missing PT_LOAD segment")
    for i, (start, size, *_rest) in enumerate(loads):
        end = start + size
        for j, (other_start, other_size, *_other) in enumerate(loads):
            if i < j and start < other_start + other_size and other_start < end:
                raise InspectionError("overlapping PT_LOAD segments")
    start = min(address for address, *_ in loads)
    end = max(address + memsz for address, memsz, *_ in loads)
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
    BASE.inspect_lifecycle_exports(image)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    module_name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, module_name) != (0x1006, 0x0100, b"psprecomp_c8u"):
        raise InspectionError("module identity mismatch")


def validate_objects(elf_path):
    objects = UTIL.object_symbols(elf_path)
    result = {}
    for name, expected_size in EXPECTED_OBJECTS.items():
        if name not in objects:
            raise InspectionError(f"missing object {name}")
        address, size = objects[name]
        if size != expected_size:
            raise InspectionError(f"{name} size mismatch: expected {expected_size}, got {size}")
        if name == "code_buffer" and address % 8192:
            raise InspectionError("code_buffer is not 8 KiB aligned")
        result[name] = {"address": f"0x{address:08X}", "size": size}
    return result


def validate_footprint(path):
    sizes = section_sizes(path)
    ignored = {".symtab", ".strtab", ".shstrtab", ".comment", ".pdr", ".reginfo", ".MIPS.abiflags", ".gnu.attributes"}
    static_total = sum(size for name, size in sizes.items() if name.startswith(".") and name not in ignored)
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


def validate_leaf_words(words):
    if tuple(words) != EXPECTED_LEAF_WORDS:
        raise InspectionError("critical leaf instruction tuple mismatch")
    if words.count(CACHE8_WORD) != 1:
        raise InspectionError("critical leaf must contain exactly one reached-form CACHE8 word")
    index = words.index(CACHE8_WORD)
    if index == 0 or words[index - 1] != LOAD_OPERAND_BASE_WORD:
        raise InspectionError("CACHE8 is not immediately preceded by lw a0,operand_base(row)")
    if opcode(CACHE8_WORD) != 0x2F or rt(CACHE8_WORD) != 8 or rs(CACHE8_WORD) != 4 or imm16(CACHE8_WORD) != 0:
        raise InspectionError("CACHE8 word does not decode as cache 0x08,0(a0)")
    if words.count(0x4080E000) != 1 or words.count(0x4080E800) != 1:
        raise InspectionError("critical leaf must zero TagLo/TagHi exactly once")
    if words.count(0x408EE000) != 1 or words.count(0x408FE800) != 1:
        raise InspectionError("critical leaf must restore TagLo/TagHi from saved registers")
    if words[-2:] != (0x03200008, 0x00000000):
        raise InspectionError("critical leaf does not return through jr t9/nop")


def validate_critical_leaf(elf_path, image):
    address, words = function_words(elf_path, image, "psprecomp_cache8_trial")
    validate_leaf_words(words)
    return address, len(words) * 4, exact_leaf_hash()


def validate_instruction_surface(image, leaf_address, leaf_size):
    text = image.sections[".text"]
    leaf_start = leaf_address - text.address
    leaf_end = leaf_start + leaf_size
    cache_count = cop0_count = interrupt_count = 0
    for offset in range(0, len(text.data), 4):
        word = struct.unpack_from("<I", text.data, offset)[0]
        op = opcode(word)
        function = word & 0x3F
        in_leaf = leaf_start <= offset < leaf_end
        if op == 0x2F:
            cache_count += 1
            if word != CACHE8_WORD or not in_leaf:
                raise InspectionError(f"unapproved CACHE word at .text+0x{offset:x}")
        if op == 0x10:
            cop0_count += 1
            if word not in ALLOWED_COP0_WORDS or not in_leaf:
                raise InspectionError(f"unapproved COP0 word at .text+0x{offset:x}")
        if op == 0x1C and function in (0x24, 0x26):
            interrupt_count += 1
            if word not in ALLOWED_INTERRUPT_WORDS or not in_leaf:
                raise InspectionError(f"unapproved MFIC/MTIC at .text+0x{offset:x}")
        if op in (0x30, 0x38):
            raise InspectionError(f"forbidden LL/SC at .text+0x{offset:x}")
        if op == 0 and function in (0x0C, 0x0D):
            raise InspectionError(f"forbidden SYSCALL/BREAK at .text+0x{offset:x}")
    if cache_count != 1 or cop0_count != 6 or interrupt_count != 5:
        raise InspectionError(f"unexpected sensitive instruction counts cache={cache_count} cop0={cop0_count} interrupt={interrupt_count}")
    return {"cache_count": cache_count, "cop0_count": cop0_count, "mfic_mtic_count": interrupt_count}


def validate_storage(path, image):
    data = path.read_bytes()
    if data.count(OUTPUT_PATH) != 1:
        raise InspectionError(f"{path.name} output path is absent or duplicated")
    blob = all_section_bytes(image).lower()
    for forbidden in FORBIDDEN_STORAGE:
        if forbidden in blob:
            raise InspectionError(f"{path.name} contains forbidden storage path")


def validate_section_bridge(elf_image, prx_image):
    bridged = []
    for name in BRIDGED_SECTIONS:
        elf_data = section_bytes(elf_image, name)
        prx_data = section_bytes(prx_image, name)
        if elf_data != prx_data:
            raise InspectionError(f"ELF/PRX section {name} differs")
        if elf_data:
            bridged.append({"section": name, "size": len(elf_data), "sha256": sha256_bytes(elf_data)})
    return bridged


def validate_embedded_identities(elf_image, prx_image, expected_hashes):
    result = {}
    for label, image in (("ELF", elf_image), ("PRX", prx_image)):
        blob = all_section_bytes(image)
        for name, digest in expected_hashes.items():
            count = blob.count(digest.encode("ascii"))
            if count != 1:
                raise InspectionError(f"{label} does not contain exactly one embedded {name} digest")
            result.setdefault(name, digest)
    return result


def validate_manifest(manifest_path, prx_path, profile_path, sources):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "row_size_bytes": BUILD.ROW_SIZE_BYTES,
        "prx_sha256": sha256_file(prx_path),
        "source_bundle_sha256": BUILD.source_digest(sources, profile_path),
        "sequence_words_sha256": BUILD.sequence_digest(),
        "trace_profile_sha256": sha256_file(profile_path),
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise InspectionError(f"manifest {key} mismatch")
    return manifest, expected


def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest, expected_hashes = validate_manifest(manifest_path, prx_path, profile_path, sources)
    elf = BASE.parse_elf(elf_path)
    prx = BASE.parse_elf(prx_path)
    validate_module(elf)
    validate_module(prx)
    if inspect_imports(elf) != inspect_imports(prx):
        raise InspectionError("ELF/PRX imports differ")
    bridged_sections = validate_section_bridge(elf, prx)
    objects = validate_objects(elf_path)
    leaf_address, leaf_size, leaf_hash = validate_critical_leaf(elf_path, elf)
    prx_leaf_address, prx_leaf_size, prx_leaf_hash = validate_critical_leaf(elf_path, prx)
    if (prx_leaf_address, prx_leaf_size, prx_leaf_hash) != (leaf_address, leaf_size, leaf_hash):
        raise InspectionError("ELF/PRX critical leaf identity differs")
    counts = validate_instruction_surface(elf, leaf_address, leaf_size)
    validate_instruction_surface(prx, leaf_address, leaf_size)
    validate_storage(elf_path, elf)
    validate_storage(prx_path, prx)
    embedded = validate_embedded_identities(elf, prx, {
        key: expected_hashes[key]
        for key in ("source_bundle_sha256", "sequence_words_sha256", "trace_profile_sha256")
    })
    return {
        "schema": "psprecomp.cache8-icache-unaligned.static-inspection.v1",
        "review_status": "static_inspection_passed_not_executed",
        "probe_id": BUILD.PROBE_ID,
        "manifest": manifest,
        "objects": objects,
        "critical_leaf": {"address": f"0x{leaf_address:08X}", "size": leaf_size,
                          "word_count": len(EXPECTED_LEAF_WORDS),
                          "tuple_key": CRITICAL_LEAF_KEY,
                          "sha256": leaf_hash, "cache8_word": f"0x{CACHE8_WORD:08X}"},
        "instruction_policy": counts,
        "elf_prx_bridge": bridged_sections,
        "embedded_identities": embedded,
        "footprint": {"elf": validate_footprint(elf_path), "prx": validate_footprint(prx_path)},
        "artifacts": {"elf_sha256": sha256_file(elf_path), "prx_sha256": sha256_file(prx_path),
                      "manifest_sha256": sha256_file(manifest_path),
                      "source_bundle_sha256": manifest["source_bundle_sha256"],
                      "sequence_words_sha256": manifest["sequence_words_sha256"],
                      "trace_profile_sha256": manifest["trace_profile_sha256"]},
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
        args.output.write_bytes((json.dumps(result, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    except (OSError, ValueError, json.JSONDecodeError, RuntimeError, InspectionError, BASE.InspectionError) as error:
        print(f"cache8 inspection failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
