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


BUILD = load_module("psprecomp_cache1a_build", HERE / "generate_build_id.py")
UTIL = load_module("psprecomp_llsc_inspect", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE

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
OUTPUT_PATH = b"host0:/psprecomp_cache1a_probe_v1.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
EXPECTED_OBJECTS = {"record": BUILD.RECORD_SIZE_BYTES, "data_buffer": 32768}
MAX_PT_LOAD_EXTENT_BYTES = 131072
CACHE14_WORD = 0xBD940000
CACHE1A_WORD = 0xBD9A0000
ALLOWED_CACHE_WORDS = {CACHE14_WORD, CACHE1A_WORD}
ALLOWED_INTERRUPT_WORDS = {0x70020024, 0x70030024, 0x70000026, 0x70020026}
ALLOWED_COP0_WORDS = {0x4008E000, 0x4009E800, 0x4080E000, 0x4080E800, 0x408EE000, 0x408FE800}
REQUIRED_SEQUENCE_WORDS = set(BUILD.SEQUENCE_WORDS["critical_leaf_required"])


class InspectionError(ValueError):
    """The CACHE 0x1A probe violates its static safety contract."""


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def opcode(word): return word >> 26
def rs(word): return (word >> 21) & 0x1F
def rt(word): return (word >> 16) & 0x1F
def imm16(word):
    value = word & 0xFFFF
    return value - 0x10000 if value & 0x8000 else value


def pt_load_extent(path):
    data = path.read_bytes()
    if len(data) < 52 or data[:6] != b"\x7fELF\x01\x01":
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
    start = min(address for address, _memsz, _filesz, _flags, _align in loads)
    end = max(address + memsz for address, memsz, _filesz, _flags, _align in loads)
    extent = end - start
    if extent > MAX_PT_LOAD_EXTENT_BYTES:
        raise InspectionError(f"PT_LOAD image extent too large: {extent}")
    return {"pt_load_extent_bytes": extent, "segments": [
        {"vaddr": f"0x{address:08X}", "memsz": memsz, "filesz": filesz, "flags": f"0x{flags:08X}", "align": align}
        for address, memsz, filesz, flags, align in loads]}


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
    if (attributes, version, module_name) != (0x1006, 0x0100, b"psprecomp_c1a"):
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
        if name == "data_buffer" and address % 8192:
            raise InspectionError("data_buffer is not 8 KiB aligned")
        result[name] = {"address": f"0x{address:08X}", "size": size}
    return result


def function_words(elf_path, name):
    functions = UTIL.function_symbols(elf_path)
    if name not in functions:
        raise InspectionError(f"missing function {name}")
    address, size = functions[name]
    if size == 0 or size % 4:
        raise InspectionError(f"function {name} has invalid size")
    image = BASE.parse_elf(elf_path)
    raw = image.read_virtual(address, size)
    return address, tuple(struct.unpack_from("<I", raw, offset)[0] for offset in range(0, len(raw), 4))


def validate_leaf_words(words):
    expected = tuple(BUILD.SEQUENCE_WORDS["critical_leaf_exact"])
    if tuple(words) != expected:
        raise InspectionError("critical leaf exact word sequence mismatch")


def validate_leaf(elf_path):
    address, words = function_words(elf_path, "psprecomp_cache1a_trial")
    validate_leaf_words(words)
    cache_words = [word for word in words if opcode(word) == 0x2F]
    if cache_words != [CACHE14_WORD, CACHE14_WORD, CACHE14_WORD, CACHE14_WORD, CACHE1A_WORD, CACHE1A_WORD]:
        raise InspectionError(f"unexpected critical leaf CACHE words {[hex(w) for w in cache_words]}")
    seen = set(words)
    missing = REQUIRED_SEQUENCE_WORDS - seen
    if missing:
        raise InspectionError(f"critical leaf missing required words {[hex(w) for w in sorted(missing)]}")
    for index, word in enumerate(words):
        op = opcode(word)
        if op == 0x2F and word not in ALLOWED_CACHE_WORDS:
            raise InspectionError(f"unexpected CACHE word 0x{word:08X} at leaf index {index}")
        if op == 0x10 and word not in ALLOWED_COP0_WORDS:
            raise InspectionError(f"unexpected COP0 word 0x{word:08X} at leaf index {index}")
        if op == 0x1C and word not in ALLOWED_INTERRUPT_WORDS:
            raise InspectionError(f"unexpected special2 word 0x{word:08X} at leaf index {index}")
        if op == 0 and (word & 0x3F) in (0x0C, 0x0D):
            raise InspectionError("critical leaf contains syscall/break")
    return {"address": f"0x{address:08X}", "word_count": len(words), "cache_words": [f"0x{w:08X}" for w in cache_words]}


def validate_instruction_surface(image):
    text = image.sections[".text"].data
    all_cache_words = []
    for offset in range(0, len(text), 4):
        word = struct.unpack_from("<I", text, offset)[0]
        op = opcode(word)
        if op == 0x2F:
            all_cache_words.append(word)
            if word not in ALLOWED_CACHE_WORDS:
                raise InspectionError(f"unexpected CACHE word 0x{word:08X} at .text+0x{offset:X}")
        if op == 0x10 and word not in ALLOWED_COP0_WORDS:
            raise InspectionError(f"unexpected COP0 word 0x{word:08X} at .text+0x{offset:X}")
    if all_cache_words.count(CACHE1A_WORD) != 2 or all_cache_words.count(CACHE14_WORD) != 4:
        raise InspectionError("unexpected module CACHE instruction counts")


def validate_strings(image):
    found_output = False
    for section in image.sections.values():
        data = section.data
        if OUTPUT_PATH in data:
            found_output = True
        for forbidden in FORBIDDEN_STORAGE:
            if forbidden in data:
                raise InspectionError(f"forbidden storage path {forbidden!r}")
    if not found_output:
        raise InspectionError("exclusive host0 output path missing")



def validate_elf_prx_bridge(elf_image, prx_image):
    for name in (".text", ".rodata", ".lib.ent"):
        elf_section = elf_image.sections.get(name)
        prx_section = prx_image.sections.get(name)
        if elf_section is None or prx_section is None:
            raise InspectionError(f"missing {name} section for ELF/PRX bridge")
        if elf_section.data != prx_section.data:
            raise InspectionError(f"ELF/PRX {name} section content mismatch")


def validate_identity_binding(elf_image, manifest, profile_path, sources):
    source_paths = [pathlib.Path(item) for item in sources]
    if not source_paths:
        raise InspectionError("source list required for identity binding")
    expected_source = BUILD.source_digest(source_paths, profile_path)
    expected_sequence = BUILD.sequence_digest()
    expected_profile = sha256_file(profile_path)
    expected = {
        "source_bundle_sha256": expected_source,
        "sequence_words_sha256": expected_sequence,
        "trace_profile_sha256": expected_profile,
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise InspectionError(f"manifest {key} mismatch")
    rodata = elf_image.sections.get(".rodata")
    if rodata is None:
        raise InspectionError("missing rodata for embedded identity")
    for key, value in expected.items():
        if value.encode("ascii") not in rodata.data:
            raise InspectionError(f"embedded {key} digest missing from ELF")


def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    elf = BASE.parse_elf(elf_path)
    prx = BASE.parse_elf(prx_path)
    validate_module(elf)
    validate_instruction_surface(elf)
    validate_strings(elf)
    validate_elf_prx_bridge(elf, prx)
    imports = inspect_imports(prx)
    objects = validate_objects(elf_path)
    leaf = validate_leaf(elf_path)
    manifest = json.loads(manifest_path.read_text())
    if manifest.get("schema") != BUILD.SCHEMA or manifest.get("probe_id") != BUILD.PROBE_ID:
        raise InspectionError("manifest identity mismatch")
    if manifest.get("row_count") != BUILD.ROW_COUNT or manifest.get("record_size_bytes") != BUILD.RECORD_SIZE_BYTES:
        raise InspectionError("manifest dimensions mismatch")
    if manifest.get("prx_sha256") != sha256_file(prx_path):
        raise InspectionError("manifest PRX digest mismatch")
    validate_identity_binding(elf, manifest, profile_path, sources)
    return {
        "probe_id": BUILD.PROBE_ID,
        "elf_sha256": sha256_file(elf_path),
        "prx_sha256": sha256_file(prx_path),
        "profile_sha256": sha256_file(profile_path),
        "manifest": manifest,
        "imports": [import_item.__dict__ if hasattr(import_item, "__dict__") else str(import_item) for import_item in imports],
        "objects": objects,
        "leaf": leaf,
        "pt_load": pt_load_extent(elf_path),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", type=pathlib.Path, required=True)
    parser.add_argument("--prx", type=pathlib.Path, required=True)
    parser.add_argument("--manifest", type=pathlib.Path, required=True)
    parser.add_argument("--profile", type=pathlib.Path, required=True)
    parser.add_argument("--output", type=pathlib.Path)
    parser.add_argument("sources", nargs="*")
    args = parser.parse_args()
    result = inspect(args.elf, args.prx, args.manifest, args.profile, args.sources)
    text = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.write_text(text, encoding="utf-8", newline="\n")
    else:
        print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
