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


BUILD = load_module("psprecomp_cache1b_build", HERE / "generate_build_id.py")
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
OUTPUT_PATH = b"host0:/psprecomp_cache1b_enabled_latch_v4.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
EXPECTED_OBJECTS = {"record": BUILD.RECORD_SIZE_BYTES, "data_buffer": 32768}
MAX_PT_LOAD_EXTENT_BYTES = 131072
BRIDGED_SECTIONS = (
    ".text", ".sceStub.text", ".lib.ent.top", ".lib.ent", ".lib.ent.btm",
    ".lib.stub.top", ".lib.stub", ".lib.stub.btm", ".rodata.sceModuleInfo",
    ".rodata.sceResident", ".rodata.sceNid", ".rodata",
)
CACHE14_WORD = 0xBD940000
CACHE1B_WORD = 0xBC9BFFC0
LOAD_OPERAND_WORD = 0x8D040028
ADD_OPERAND_WORD = 0x24840040
CRITICAL_LEAF_KEY = "critical_leaf_exact"
EXPECTED_LEAF_WORDS = BUILD.SEQUENCE_WORDS[CRITICAL_LEAF_KEY]
ALLOWED_CACHE_WORDS = {CACHE14_WORD, CACHE1B_WORD}
ALLOWED_INTERRUPT_WORDS = {0x70020024, 0x70030024, 0x70060024}
ALLOWED_COP0_WORDS = {0x4008E000, 0x4009E800, 0x400C6000, 0x400D6800,
                      0x4080E000, 0x4080E800, 0x408EE000, 0x408FE800}
REQUIRED_SEQUENCE_WORDS = set(BUILD.SEQUENCE_WORDS["critical_leaf_required"])


class InspectionError(ValueError):
    """The CACHE 0x1B probe violates its static safety contract."""


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    return sha256_bytes(path.read_bytes())


def section_bytes(image, name: str) -> bytes:
    section = image.sections.get(name)
    return b"" if section is None else bytes(section.data)


def all_section_bytes(image) -> bytes:
    return b"".join(bytes(section.data) for section in image.sections.values())


def exact_leaf_hash() -> str:
    return sha256_bytes(b"".join(word.to_bytes(4, "little") for word in BUILD.SEQUENCE_WORDS["critical_leaf_exact"]))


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
    if (attributes, version, module_name) != (0x1006, 0x0100, b"psprecomp_c1be"):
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


def function_words(elf_path, image, name):
    functions = UTIL.function_symbols(elf_path)
    if name not in functions:
        raise InspectionError(f"missing function {name}")
    address, size = functions[name]
    if size == 0 or size % 4:
        raise InspectionError(f"function {name} has invalid size")
    raw = image.read_virtual(address, size)
    return address, tuple(struct.unpack_from("<I", raw, offset)[0] for offset in range(0, len(raw), 4))


def validate_leaf_words(words):
    if tuple(words) != EXPECTED_LEAF_WORDS:
        raise InspectionError("critical leaf exact word sequence mismatch")
    cache_words = [word for word in words if opcode(word) == 0x2F]
    if cache_words != [CACHE14_WORD, CACHE14_WORD, CACHE14_WORD, CACHE14_WORD, CACHE1B_WORD, CACHE1B_WORD]:
        raise InspectionError(f"unexpected critical leaf CACHE words {[hex(w) for w in cache_words]}")
    for index, word in enumerate(words):
        op = opcode(word)
        if op == 0x2F and word not in ALLOWED_CACHE_WORDS:
            raise InspectionError(f"unexpected CACHE word 0x{word:08X} at leaf index {index}")
        if op == 0x10 and word not in ALLOWED_COP0_WORDS:
            raise InspectionError(f"unexpected COP0 word 0x{word:08X} at leaf index {index}")
        if op == 0x1C and (word & 0x3F) in (0x24, 0x26) and word not in ALLOWED_INTERRUPT_WORDS:
            raise InspectionError(f"unexpected MFIC/MTIC word 0x{word:08X} at leaf index {index}")
        if op in (0x30, 0x38):
            raise InspectionError(f"critical leaf contains LL/SC at index {index}")
        if op == 0 and (word & 0x3F) in (0x0C, 0x0D):
            raise InspectionError("critical leaf contains syscall/break")
    cache_indices = [i for i, word in enumerate(words) if word == CACHE1B_WORD]
    if len(cache_indices) != 2:
        raise InspectionError("critical leaf must contain exactly two CACHE 0x1B words")
    for index in cache_indices:
        if index < 68 or tuple(words[index - 68:index - 66]) != (LOAD_OPERAND_WORD, ADD_OPERAND_WORD):
            raise InspectionError("CACHE 0x1B lacks lw a0,operand/addiu a0,64 before its observation block")
        if (words[index - 66], words[index - 44], words[index - 22]) != (0x400C6000, 0x400D6800, 0x70020024):
            raise InspectionError("CACHE 0x1B lacks the required serialized pre-CACHE Status/Cause/MFIC observation")
        if any(words[slot] != 0 for slot in tuple(range(index - 65, index - 45)) + tuple(range(index - 43, index - 23)) + tuple(range(index - 21, index - 1))):
            raise InspectionError("CACHE 0x1B observation settling tail changed")
    if words.count(0x4080E000) != 2 or words.count(0x4080E800) != 2:
        raise InspectionError("critical leaf must zero TagLo/TagHi before setup and before CACHE 0x1B")
    if words.count(0x408EE000) != 1 or words.count(0x408FE800) != 1:
        raise InspectionError("critical leaf must restore TagLo/TagHi once")
    if words[-2:] != (0x03200008, 0x00000000):
        raise InspectionError("critical leaf does not return through jr t9/nop")


def validate_critical_leaf(elf_path, image):
    address, words = function_words(elf_path, image, "psprecomp_cache1b_trial")
    validate_leaf_words(words)
    return address, len(words) * 4, exact_leaf_hash()


def validate_instruction_surface(image, leaf_address, leaf_size):
    text = image.sections[".text"]
    leaf_start = leaf_address - text.address
    leaf_end = leaf_start + leaf_size
    cache_count = cop0_count = mfic_count = mtic_count = 0
    for offset in range(0, len(text.data), 4):
        word = struct.unpack_from("<I", text.data, offset)[0]
        op = opcode(word)
        function = word & 0x3F
        in_leaf = leaf_start <= offset < leaf_end
        if op == 0x2F:
            cache_count += 1
            if word not in ALLOWED_CACHE_WORDS or not in_leaf:
                raise InspectionError(f"unapproved CACHE word at .text+0x{offset:x}")
        if op == 0x10:
            cop0_count += 1
            if word not in ALLOWED_COP0_WORDS or not in_leaf:
                raise InspectionError(f"unapproved COP0 word at .text+0x{offset:x}")
        if op == 0x1C and function in (0x24, 0x26):
            if function == 0x24:
                mfic_count += 1
            else:
                mtic_count += 1
            if word not in ALLOWED_INTERRUPT_WORDS or not in_leaf:
                raise InspectionError(f"unapproved MFIC/MTIC at .text+0x{offset:x}")
        if op in (0x30, 0x38):
            raise InspectionError(f"forbidden LL/SC at .text+0x{offset:x}")
        if op == 0 and function in (0x0C, 0x0D):
            raise InspectionError(f"forbidden SYSCALL/BREAK at .text+0x{offset:x}")
    if cache_count != 6 or cop0_count != 16 or mfic_count != 7 or mtic_count != 0:
        raise InspectionError(f"unexpected sensitive instruction counts cache={cache_count} cop0={cop0_count} mfic={mfic_count} mtic={mtic_count}")
    return {"cache_count": cache_count, "cop0_count": cop0_count, "mfic_count": mfic_count, "mtic_count": mtic_count}


def validate_strings(path, image):
    data = path.read_bytes()
    if data.count(OUTPUT_PATH) != 1:
        raise InspectionError(f"{path.name} output path is absent or duplicated")
    blob = all_section_bytes(image).lower()
    for forbidden in FORBIDDEN_STORAGE:
        if forbidden in blob:
            raise InspectionError(f"{path.name} contains forbidden storage path")


def validate_elf_prx_bridge(elf_image, prx_image):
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
        for key, value in expected_hashes.items():
            count = blob.count(value.encode("ascii"))
            if count != 1:
                raise InspectionError(f"{label} does not contain exactly one embedded {key} digest")
            result[key] = value
    return result


def validate_manifest(manifest_path, prx_path, profile_path, sources):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if not sources:
        raise InspectionError("source list required for identity binding")
    expected = {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "row_size_bytes": BUILD.ROW_SIZE_BYTES,
        "prx_sha256": sha256_file(prx_path),
        "source_bundle_sha256": BUILD.source_digest([pathlib.Path(item) for item in sources], profile_path),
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
    bridged_sections = validate_elf_prx_bridge(elf, prx)
    objects = validate_objects(elf_path)
    leaf_address, leaf_size, leaf_hash = validate_critical_leaf(elf_path, elf)
    prx_leaf_address, prx_leaf_size, prx_leaf_hash = validate_critical_leaf(elf_path, prx)
    if (prx_leaf_address, prx_leaf_size, prx_leaf_hash) != (leaf_address, leaf_size, leaf_hash):
        raise InspectionError("ELF/PRX critical leaf identity differs")
    counts = validate_instruction_surface(elf, leaf_address, leaf_size)
    validate_instruction_surface(prx, leaf_address, leaf_size)
    validate_strings(elf_path, elf)
    validate_strings(prx_path, prx)
    embedded = validate_embedded_identities(elf, prx, {
        key: expected_hashes[key]
        for key in ("source_bundle_sha256", "sequence_words_sha256", "trace_profile_sha256")
    })
    return {
        "schema": "psprecomp.cache1b-probe.static-inspection.v1",
        "review_status": "static_inspection_passed_not_executed",
        "probe_id": BUILD.PROBE_ID,
        "manifest": manifest,
        "imports": [import_item.__dict__ if hasattr(import_item, "__dict__") else str(import_item) for import_item in inspect_imports(prx)],
        "objects": objects,
        "critical_leaf": {"address": f"0x{leaf_address:08X}", "size": leaf_size,
                          "word_count": len(EXPECTED_LEAF_WORDS),
                          "tuple_key": CRITICAL_LEAF_KEY,
                          "sha256": leaf_hash, "cache1b_word": f"0x{CACHE1B_WORD:08X}"},
        "instruction_policy": counts,
        "pt_load": {"elf": pt_load_extent(elf_path), "prx": pt_load_extent(prx_path)},
        "elf_prx_bridge": bridged_sections,
        "embedded_identities": embedded,
        "artifacts": {"elf_sha256": sha256_file(elf_path), "prx_sha256": sha256_file(prx_path),
                      "manifest_sha256": sha256_file(manifest_path),
                      "source_bundle_sha256": manifest["source_bundle_sha256"],
                      "sequence_words_sha256": manifest["sequence_words_sha256"],
                      "trace_profile_sha256": manifest["trace_profile_sha256"]},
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
