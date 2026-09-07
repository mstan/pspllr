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
UTIL = None
BASE = None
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
EXPECTED_OBJECTS = {"record": 78008, "data_buffer": 32768}
OUTPUT_PATH = b"host0:/psprecomp_cache_create_dirty_v1.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
ALLOWED_CACHE_WORDS = {0xBD78003F, 0xBCB40000}
ALLOWED_INTERRUPT_WORDS = {0x70020024, 0x70030024, 0x70000026, 0x70020026}
MAX_BSS_BYTES = 120000
MAX_PT_LOAD_EXTENT_BYTES = 131072

EXPECTED_EXPORT_NIDS = (0xD632ACDB, 0xCEE8593C)

class InspectionError(ValueError):
    """Static inspection contract failure."""

def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module

def init_modules():
    global BUILD, UTIL, BASE
    if BUILD is None:
        BUILD = load_module("cache_create_dirty_build", HERE / "generate_build_id.py")
    if UTIL is None:
        UTIL = load_module("cache_create_dirty_elf_utilities", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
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

def assert_cache(name, words, index, selector, base, offset=0):
    word = words[index]
    if opcode(word) != 0x2F or rs(word) != base or rt(word) != selector or imm16(word) != offset:
        raise InspectionError(f"{name}[{index}] is not cache 0x{selector:02X},{offset}(r{base})")

def validate_decoded_sequence_contract(name, words):
    if name != "psprecomp_cache_create_dirty_trial":
        raise InspectionError(f"unexpected sequence {name}")
    if not words:
        raise InspectionError("empty sequence")
    if len(words) != 358:
        raise InspectionError(f"unexpected sequence word count: {len(words)}")
    cache18 = [i for i, word in enumerate(words) if word == 0xBD78003F]
    cache14 = [i for i, word in enumerate(words) if word == 0xBCB40000]
    if cache18 != [218] or cache14 != [174, 179, 283, 318]:
        raise InspectionError(f"unexpected CACHE sites: cache18={cache18} cache14={cache14}")
    assert_cache(name, words, 218, 0x18, 11, 63)
    for index in cache14:
        assert_cache(name, words, index, 0x14, 5, 0)
    for index, expected in {
        0: 0x00804025,      # move t0,a0; row pointer is the only entry argument
        1: 0x70020024,      # mfic entry latch
        3: 0x70000026,      # mtic disable
        4: 0x70030024,      # mfic disabled latch
        6: 0x27A20010,      # record linked post-flush stack load address sp+16
        217: 0x8D0B003C,    # load CACHE18 base from row+60
        282: 0x8D050044,    # reload CACHE14 index before cleanup 1
        317: 0x8D050044,    # reload CACHE14 index before cleanup 2 after copy macros clobber a1
        352: 0x8D02005C,    # reload saved interrupt latch
        353: 0x70020026,    # mtic restore
        354: 0x70030024,    # mfic restored latch
        355: 0xAD030064,    # store restored latch
        356: 0x03E00008,    # jr ra
    }.items():
        assert_word(name, words, index, expected)
    if words[-1] != 0x00000000:
        raise InspectionError("sequence does not end in jr ra/nop")
    if words[50:56] != (0x8D070038, 0x8D020638, 0xACE20000, 0x0000000F, 0x8D02063C, 0xAF220000):
        raise InspectionError("X off-index setup is not seed-K1/sync/dirty-K0")
    if words[215:221] != (0x8CC20000, 0xAD020640, 0x8D0B003C, 0xBD78003F, 0x0000000F, 0x8D0B001C):
        raise InspectionError("CACHE18 immediate observation sequence mismatch")
    if words[281:285] != (0x0000000F, 0x8D050044, 0xBCB40000, 0x0000000F):
        raise InspectionError("first cleanup CACHE14 is not after eviction-probe writeback loop")
    if words[315:320] != (0x8CC20000, 0xAD020648, 0x8D050044, 0xBCB40000, 0x0000000F):
        raise InspectionError("second cleanup CACHE14 lacks explicit index reload")
    loop_branches = [index for index, word in enumerate(words) if word == 0x1440FFF9]
    if len(loop_branches) != 24:
        raise InspectionError(f"unexpected 64-byte loop branch count: {len(loop_branches)}")

def section_sizes(path):
    _data, headers, names = UTIL.section_headers(path)
    return {name: header[5] for header, name in zip(headers, names) if name}

def is_power_of_two(value):
    return value > 0 and (value & (value - 1)) == 0

def checked_add_u32(base, size, label):
    end = base + size
    if end > 0x100000000:
        raise InspectionError(f"{label} wraps 32-bit address space")
    return end

def pt_load_extent(path):
    data = path.read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1 or data[6] != 1:
        raise InspectionError("expected ELF32 little-endian current-version image")
    e_type, e_machine, _e_version = struct.unpack_from("<HHI", data, 16)
    if e_machine != 8:
        raise InspectionError(f"unexpected ELF machine: {e_machine}")
    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_ehsize = struct.unpack_from("<H", data, 40)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]
    if e_ehsize != 52:
        raise InspectionError(f"unexpected ELF header size: {e_ehsize}")
    if e_phnum == 0:
        raise InspectionError("missing program headers")
    if e_phentsize < 32:
        raise InspectionError(f"program header entry too small: {e_phentsize}")
    table_end = e_phoff + e_phentsize * e_phnum
    if e_phoff < e_ehsize or table_end > len(data):
        raise InspectionError("program header table out of file bounds")
    loads = []
    for index in range(e_phnum):
        offset = e_phoff + index * e_phentsize
        fields = struct.unpack_from("<IIIIIIII", data, offset)
        p_type, p_offset, p_vaddr, _p_paddr, p_filesz, p_memsz, p_flags, p_align = fields
        if p_type != 1:
            continue
        if p_filesz > p_memsz:
            raise InspectionError(f"PT_LOAD {index} filesz exceeds memsz")
        if p_offset + p_filesz > len(data):
            raise InspectionError(f"PT_LOAD {index} file range out of bounds")
        end = checked_add_u32(p_vaddr, p_memsz, f"PT_LOAD {index}")
        if p_align not in (0, 1) and not is_power_of_two(p_align):
            raise InspectionError(f"PT_LOAD {index} alignment is not a power of two")
        if p_align not in (0, 1) and (p_vaddr % p_align) != (p_offset % p_align):
            raise InspectionError(f"PT_LOAD {index} address/file alignment mismatch")
        loads.append({
            "index": index,
            "vaddr": p_vaddr,
            "end": end,
            "memsz": p_memsz,
            "filesz": p_filesz,
            "flags": p_flags,
            "align": p_align,
        })
    if not loads:
        raise InspectionError("missing PT_LOAD")
    loads.sort(key=lambda item: (item["vaddr"], item["end"]))
    if loads[0]["vaddr"] != 0:
        raise InspectionError(f"first PT_LOAD does not start at zero: 0x{loads[0]['vaddr']:08X}")
    previous_end = None
    for item in loads:
        if previous_end is not None and item["vaddr"] < previous_end:
            raise InspectionError("PT_LOAD segments overlap")
        previous_end = item["end"]
    start = loads[0]["vaddr"]
    end = max(item["end"] for item in loads)
    return {"pt_load_extent_bytes": end - start,
            "max_pt_load_extent_bytes": MAX_PT_LOAD_EXTENT_BYTES,
            "segments": [{"index": item["index"],
                          "vaddr": f"0x{item['vaddr']:08X}",
                          "memsz": item["memsz"], "filesz": item["filesz"],
                          "flags": f"0x{item['flags']:08X}", "align": item["align"]}
                         for item in loads]}

def validate_footprint(path):
    sizes = section_sizes(path)
    bss = sizes.get(".bss", 0)
    pt = pt_load_extent(path)
    if bss > MAX_BSS_BYTES:
        raise InspectionError(f".bss footprint too large: {bss}")
    if pt["pt_load_extent_bytes"] > MAX_PT_LOAD_EXTENT_BYTES:
        raise InspectionError(f"PT_LOAD image extent too large: {pt['pt_load_extent_bytes']}")
    return {"bss_bytes": bss, "max_bss_bytes": MAX_BSS_BYTES, **pt}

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

def inspect_lifecycle_exports(image):
    exports = image.sections.get(".lib.ent")
    if exports is None or len(exports.data) != 16:
        raise InspectionError("payload must have one 16-byte syslib export table")
    (name_address, version, flags, entry_words, variable_count,
     function_count, resident_address) = struct.unpack("<IHHBBHI", exports.data)
    if (name_address, version, flags, entry_words, variable_count,
            function_count) != (0, 0, 0x8000, 4, 0, 2):
        raise InspectionError("unexpected syslib export descriptor")
    resident = image.read_virtual(resident_address, 16)
    nids = struct.unpack_from("<2I", resident)
    addresses = struct.unpack_from("<2I", resident, 8)
    if nids != EXPECTED_EXPORT_NIDS:
        raise InspectionError(f"lifecycle export NID mismatch: {tuple(hex(nid) for nid in nids)}")
    if addresses[0] != image.entry:
        raise InspectionError("module_start export is not the ELF entry")
    text = image.sections[".text"]
    if not text.address <= addresses[1] <= text.address + len(text.data) - 8:
        raise InspectionError("module_stop export is outside payload text")
    return {"module_start": addresses[0], "module_stop": addresses[1]}

def validate_module(image):
    text = image.sections.get(".text")
    if text is None or not text.data or not text.address <= image.entry <= text.address + len(text.data) - 4:
        raise InspectionError("module entry is outside text")
    inspect_lifecycle_exports(image)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    module_name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, module_name) != (0x1006, 0x0100, b"psprecomp_cache_cdirty"):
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
        if size != len(expected) or image.read_virtual(address, size) != expected:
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
            if word != 0:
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
        "schema": "psprecomp.cache-create-dirty-inspection.v1",
        "probe_id": BUILD.PROBE_ID,
        "review_status": "static_inspection_passed_not_executed",
        "objects": objects,
        "footprint": {"elf": elf_footprint, "prx": prx_footprint},
        "instruction_policy": {"cache18_create_dirty_rows": BUILD.ROW_COUNT,
                               "allowed_cache_words": ["0xBD78003F", "0xBCB40000"],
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
        args.output.write_bytes((json.dumps(result, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    except (OSError, ValueError, InspectionError) as error:
        print(f"cache-create-dirty inspection failed: {error}", file=sys.stderr)
        return 2
    return 0

if __name__ == "__main__":
    raise SystemExit(main())