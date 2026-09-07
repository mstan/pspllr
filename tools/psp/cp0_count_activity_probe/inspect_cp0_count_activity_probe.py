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


BUILD = load_module("psprecomp_cp0_count_activity_build", HERE / "generate_build_id.py")
UTIL = load_module("psprecomp_llsc_inspect", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE
OUTPUT_PATH = b"host0:/psprecomp_cp0_count_activity_v1.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
EXPECTED_OBJECTS = {"record": BUILD.RECORD_SIZE_BYTES, "worker_state": BUILD.WORKER_STATE_SIZE_BYTES}
MAX_PT_LOAD_EXTENT_BYTES = 32768
EXPECTED_MFC0_COUNT = 1
COUNT_MFC0_WORD = 0x40024800
EXPECTED_EXPORT_NIDS = BASE.EXPECTED_EXPORT_NIDS
EXPECTED_IMPORT_NIDS = {
    "IoFileMgrForKernel": {0x810C4BC3, 0x109F50BC, 0x42EC03AC},
    "ModuleMgrForUser": {0xD8B73127},
    "ThreadManForKernel": {0x278C0DF5, 0xCEADEB47, 0x446D8DE6, 0x9FA03CD3, 0xF475845D, 0x616403BA, 0x293B45B8, 0x94AA61EE, 0x3B183E26, 0x82BC5777},
    "scePower_driver": {0xFDB5BFE9, 0xBD681969},
}


class InspectionError(ValueError):
    """The linked CP0 Count activity probe violates its static safety contract."""


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def opcode(word): return word >> 26

def function(word): return word & 0x3F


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
    start = min(address for address, _memsz, _filesz, _flags, _align in loads)
    end = max(address + memsz for address, memsz, _filesz, _flags, _align in loads)
    extent = end - start
    if extent > MAX_PT_LOAD_EXTENT_BYTES:
        raise InspectionError(f"PT_LOAD image extent too large: {extent}")
    return {"pt_load_extent_bytes": extent, "segments": [
        {"vaddr": f"0x{address:08X}", "memsz": memsz, "filesz": filesz,
         "flags": f"0x{flags:08X}", "align": align}
        for address, memsz, filesz, flags, align in loads]}


def inspect_imports(image):
    table = image.sections.get(".lib.stub")
    if table is None or len(table.data) == 0 or len(table.data) % 20 != 0:
        raise InspectionError("malformed .lib.stub")
    actual = {}
    rendered = []
    for offset in range(0, len(table.data), 20):
        name_address, version, flags, entry_words, variable_count, function_count, nid_address, stub_address = struct.unpack_from("<IHHBBHII", table.data, offset)
        if version != 0 or entry_words != 5 or variable_count != 0 or function_count == 0:
            raise InspectionError("unexpected import descriptor shape")
        library = image.read_c_string(name_address)
        if flags not in (0x0001, 0x4001):
            raise InspectionError(f"unexpected import flags for {library}: 0x{flags:04X}")
        nid_data = image.read_virtual(nid_address, function_count * 4)
        nids = tuple(struct.unpack(f"<{function_count}I", nid_data))
        actual[library] = set(nids)
        rendered.append({"name": library, "version": f"0x{version:04X}", "flags": f"0x{flags:04X}", "nids": [f"0x{nid:08X}" for nid in nids], "stub_addresses": [f"0x{stub_address + index * 8:08X}" for index in range(function_count)]})
    if actual != EXPECTED_IMPORT_NIDS:
        raise InspectionError(f"unexpected import set: {actual!r}")
    return rendered


def inspect_lifecycle_exports(image):
    table = image.sections[".lib.ent"].data
    if len(table) != 16:
        raise InspectionError("probe must have one 16-byte export table")
    (name_address, version, flags, entry_words, variable_count,
     function_count, resident_address) = struct.unpack("<IHHBBHI", table)
    if (name_address, version, flags, entry_words, variable_count,
            function_count) != (0, 0, 0x8000, 4, 1, 2):
        raise InspectionError("unexpected syslib export descriptor")
    count = variable_count + function_count
    resident = image.read_virtual(resident_address, count * 8)
    nids = struct.unpack_from(f"<{count}I", resident)
    addresses = struct.unpack_from(f"<{count}I", resident, count * 4)
    if nids != EXPECTED_EXPORT_NIDS:
        raise InspectionError(f"lifecycle export NID mismatch: {tuple(hex(nid) for nid in nids)}")
    if addresses[0] != image.entry:
        raise InspectionError("module_start export is not the ELF entry")
    text = image.sections[".text"]
    if not text.address <= addresses[1] <= text.address + len(text.data) - 72:
        raise InspectionError("module_stop export is outside payload text")
    stop_words = struct.unpack("<18I", image.read_virtual(addresses[1], 72))
    if stop_words[0:2] != (0x27BDFFF8, 0xAFB00000):
        raise InspectionError("module_stop does not save s0 in reviewed frame")
    if stop_words[2] >> 16 != 0x3C10 or (stop_words[3] & 0xFFFF0000) != 0x8E020000:
        raise InspectionError("module_stop does not load owned_worker_uid through s0")
    if (stop_words[4] & 0xFFFF0000) != 0x04400000 or stop_words[5] != 0xAFBF0004:
        raise InspectionError("module_stop does not branch around cleanup when no worker is owned")
    if stop_words[6] >> 26 != 0x03 or stop_words[7] != 0:
        raise InspectionError("module_stop does not retry cleanup for an owned worker")
    if (stop_words[8] & 0xFFFF0000) != 0x8E020000 or (stop_words[8] & 0xFFFF) != (stop_words[3] & 0xFFFF):
        raise InspectionError("module_stop does not reload owned_worker_uid after cleanup")
    if stop_words[9:15] != (0x8FBF0004, 0x8FB00000, 0x00021027, 0x000217C3, 0x03E00008, 0x27BD0008):
        raise InspectionError("module_stop does not return zero only when no owned worker remains")
    if stop_words[15] >> 26 != 0x03 or stop_words[16] != 0:
        raise InspectionError("module_stop does not refresh observations on the no-worker path")
    if (stop_words[17] & 0xFFFF0000) != 0x10000000:
        raise InspectionError("module_stop refresh path does not rejoin owned-worker return check")
    expected_module_info = image.sections[".rodata.sceModuleInfo"].address
    if addresses[2] != expected_module_info:
        raise InspectionError("module_info export address mismatch")
    return {"module_start": addresses[0], "module_stop": addresses[1], "module_info": addresses[2]}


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
    if (attributes, version, module_name) != (0x1006, 0x0100, b"psprecomp_cp0_cntact"):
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
        result[name] = {"address": f"0x{address:08X}", "size": size}
    return result


def function_words(elf_path, image, name):
    symbols = UTIL.function_symbols(elf_path)
    if name not in symbols:
        raise InspectionError(f"missing function symbol {name}")
    address, size = symbols[name]
    if size % 4 or size == 0:
        raise InspectionError(f"{name} size is not word-aligned")
    data = image.read_virtual(address, size)
    return address, tuple(struct.unpack(f"<{size // 4}I", data))


def require_subsequence(words, expected, label):
    if not expected:
        raise InspectionError(f"{label} expected sequence is empty")
    for index in range(0, len(words) - len(expected) + 1):
        if tuple(words[index:index + len(expected)]) == tuple(expected):
            return index
    raise InspectionError(f"{label} expected sequence missing")


def validate_function_sequences(elf_path, image):
    checked = {}
    for name, expected in (
        ("psprecomp_cp0_count_activity_read32", BUILD.SEQUENCE_WORDS["read_count32"]),
        ("psprecomp_cp0_count_activity_worker_spin", BUILD.SEQUENCE_WORDS["worker_loop_required"]),
    ):
        address, words = function_words(elf_path, image, name)
        require_subsequence(words, expected, name)
        checked[name] = {"address": f"0x{address:08X}", "size": len(words) * 4, "word_count": len(words)}
    return checked


def validate_instruction_surface(image):
    text = image.sections[".text"]
    mfc0_count = 0
    for offset in range(0, len(text.data), 4):
        word = struct.unpack_from("<I", text.data, offset)[0]
        op = opcode(word)
        fn = function(word)
        if op == 0x10:
            if word != COUNT_MFC0_WORD:
                raise InspectionError(f"unapproved COP0 word 0x{word:08X} at .text+0x{offset:x}")
            mfc0_count += 1
        if op == 0x2F:
            raise InspectionError(f"forbidden CACHE at .text+0x{offset:x}")
        if op in (0x30, 0x38):
            raise InspectionError(f"forbidden LL/SC at .text+0x{offset:x}")
        if op == 0 and fn in (0x0C, 0x0D):
            raise InspectionError(f"forbidden SYSCALL/BREAK at .text+0x{offset:x}")
        if op == 0x1C and fn in (0x24, 0x26):
            raise InspectionError(f"forbidden MFIC/MTIC at .text+0x{offset:x}")
    if mfc0_count != EXPECTED_MFC0_COUNT:
        raise InspectionError(f"unexpected MFC0 Count instruction count {mfc0_count}")
    return {"mfc0_count_words": mfc0_count, "mtc0_count_words": 0, "cache_words": 0, "ll_sc_words": 0}


def validate_storage(path, image):
    data = path.read_bytes()
    if data.count(OUTPUT_PATH) != 1:
        raise InspectionError(f"{path.name} output path is absent or duplicated")
    blob = b"".join(section.data for section in image.sections.values()).lower()
    for forbidden in FORBIDDEN_STORAGE:
        if forbidden in blob:
            raise InspectionError(f"{path.name} contains forbidden storage path")


def validate_manifest(manifest_path, prx_path, profile_path, sources):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {
        "schema": BUILD.SCHEMA,
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "mode_count": BUILD.MODE_COUNT,
        "repeats": BUILD.REPEATS,
        "delay_microseconds": BUILD.DELAY_MICROSECONDS,
        "row_count": BUILD.ROW_COUNT,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
        "prx_sha256": sha256_file(prx_path),
        "source_bundle_sha256": BUILD.source_digest(sources),
        "sequence_words_sha256": BUILD.sequence_digest(),
        "trace_profile_sha256": sha256_file(profile_path),
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise InspectionError(f"manifest {key} mismatch")
    return manifest


def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest = validate_manifest(manifest_path, prx_path, profile_path, sources)
    elf = BASE.parse_elf(elf_path)
    prx = BASE.parse_elf(prx_path)
    validate_module(elf)
    validate_module(prx)
    imports = inspect_imports(elf)
    if inspect_imports(prx) != imports:
        raise InspectionError("ELF/PRX imports differ")
    objects = validate_objects(elf_path)
    functions = validate_function_sequences(elf_path, elf)
    validate_function_sequences(elf_path, prx)
    instruction_policy = validate_instruction_surface(elf)
    validate_instruction_surface(prx)
    validate_storage(elf_path, elf)
    validate_storage(prx_path, prx)
    return {
        "schema": "psprecomp.cp0-count-activity.static-inspection.v1",
        "review_status": "static_inspection_passed_not_executed",
        "probe_id": BUILD.PROBE_ID,
        "manifest": manifest,
        "imports": imports,
        "objects": objects,
        "functions": functions,
        "instruction_policy": instruction_policy,
        "footprint": {"elf": pt_load_extent(elf_path), "prx": pt_load_extent(prx_path)},
        "artifacts": {"elf_sha256": sha256_file(elf_path), "prx_sha256": sha256_file(prx_path), "manifest_sha256": sha256_file(manifest_path), "source_bundle_sha256": manifest["source_bundle_sha256"], "sequence_words_sha256": manifest["sequence_words_sha256"], "trace_profile_sha256": manifest["trace_profile_sha256"]},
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
    except (OSError, json.JSONDecodeError, RuntimeError, InspectionError) as error:
        print(f"cp0-count-activity inspection failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
