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


BASE = load_module("psprecomp_metadata_inspector", HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py")
EXPECTED_EXPORT_NIDS = (0xD632ACDB, 0xCEE8593C)
OUTPUT_PATH = b"host0:/psprecomp_kirk_memory_protection_v1.bin\0"
FORBIDDEN_STORAGE = (b"ms0:", b"ef0:", b"flash0:", b"flash1:")
MAX_PT_LOAD_EXTENT_BYTES = 16384
REQUIRED_IMPORT_NIDS = {
    "IoFileMgrForKernel": {0x810C4BC3, 0x109F50BC, 0x42EC03AC},
    "ModuleMgrForUser": {0xD8B73127},
    "UtilsForKernel": {0x34B9FA9E, 0xBFA98062},
    "semaphore": {0x4C537C72},
}


class InspectionError(ValueError):
    """The KIRK memory-protection probe violates its static safety contract."""


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def opcode(word): return word >> 26

def rs(word): return (word >> 21) & 0x1F

def rt(word): return (word >> 16) & 0x1F

def imm16(word): return word & 0xFFFF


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
        {"vaddr": f"0x{address:08X}", "memsz": memsz, "filesz": filesz, "flags": f"0x{flags:08X}", "align": align}
        for address, memsz, filesz, flags, align in loads]}


def inspect_imports(image):
    try:
        table = image.sections[".lib.stub"].data
    except KeyError as error:
        raise InspectionError("missing .lib.stub") from error
    if len(table) == 0 or len(table) % 20 != 0:
        raise InspectionError("malformed .lib.stub size")
    actual = {}
    rendered = []
    for offset in range(0, len(table), 20):
        name_address, version, flags, entry_words, variable_count, function_count, nid_address, stub_address = struct.unpack_from("<IHHBBHII", table, offset)
        if entry_words != 5 or variable_count != 0 or function_count == 0:
            raise InspectionError("unexpected import descriptor shape")
        library = image.read_c_string(name_address)
        nid_data = image.read_virtual(nid_address, function_count * 4)
        nids = struct.unpack(f"<{function_count}I", nid_data)
        actual[library] = {"version": version, "flags": flags, "nids": tuple(sorted(nids))}
        rendered.append({
            "name": library,
            "version": f"0x{version:04X}",
            "flags": f"0x{flags:04X}",
            "nids": [f"0x{nid:08X}" for nid in nids],
            "stub_addresses": [f"0x{stub_address + index * 8:08X}" for index in range(function_count)],
        })
    expected = {
        "IoFileMgrForKernel": {"version": 0, "flags": 0x0001, "nids": tuple(sorted(REQUIRED_IMPORT_NIDS["IoFileMgrForKernel"]))},
        "ModuleMgrForUser": {"version": 0, "flags": 0x4001, "nids": tuple(sorted(REQUIRED_IMPORT_NIDS["ModuleMgrForUser"]))},
        "UtilsForKernel": {"version": 0, "flags": 0x0009, "nids": tuple(sorted(REQUIRED_IMPORT_NIDS["UtilsForKernel"]))},
        "semaphore": {"version": 0x0011, "flags": 0x0001, "nids": tuple(sorted(REQUIRED_IMPORT_NIDS["semaphore"]))},
    }
    if actual != expected:
        raise InspectionError(f"unexpected import set: {actual!r}")
    return rendered


def inspect_lifecycle_exports(image):
    exports = image.sections.get(".lib.ent")
    if exports is None or len(exports.data) != 16:
        raise InspectionError("expected one 16-byte syslib export table")
    name_address, version, flags, entry_words, variable_count, function_count, resident_address = struct.unpack("<IHHBBHI", exports.data)
    if (name_address, version, flags, entry_words, variable_count, function_count) != (0, 0, 0x8000, 4, 0, 2):
        raise InspectionError("unexpected syslib export descriptor")
    resident = image.read_virtual(resident_address, 16)
    nids = struct.unpack_from("<2I", resident)
    addresses = struct.unpack_from("<2I", resident, 8)
    if nids != EXPECTED_EXPORT_NIDS:
        raise InspectionError("lifecycle export NID mismatch")
    if addresses[0] != image.entry:
        raise InspectionError("module_start export is not the ELF entry")
    text = image.sections[".text"]
    for address in addresses:
        if not text.address <= address <= text.address + len(text.data) - 8:
            raise InspectionError("lifecycle export target is outside text")
    return {"module_start": f"0x{addresses[0]:08X}", "module_stop": f"0x{addresses[1]:08X}"}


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
    lifecycle = inspect_lifecycle_exports(image)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    module_name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, module_name) != (0x1000, 0x0100, b"psprecomp_kirk_memprot"):
        raise InspectionError("module identity mismatch")
    return lifecycle


def validate_no_raw_mmio_writes(image):
    text = image.sections.get(".text")
    if text is None:
        raise InspectionError("missing text")
    high_by_reg = {}
    raw_mmio_loads = []
    raw_mmio_stores = []
    for offset in range(0, len(text.data) - 3, 4):
        word = struct.unpack_from("<I", text.data, offset)[0]
        op = opcode(word)
        if op == 0x0F:
            high_by_reg[rt(word)] = imm16(word)
        elif op in (0x23, 0x2B):
            high = high_by_reg.get(rs(word))
            if high in (0xBC00, 0xBC10, 0xBDE0):
                pc = text.address + offset
                if op == 0x23:
                    raw_mmio_loads.append((pc, word))
                else:
                    raw_mmio_stores.append((pc, word))
        elif op in (0x08, 0x09, 0x0C, 0x0D, 0x0E):
            high_by_reg.pop(rt(word), None)
    if raw_mmio_stores:
        raise InspectionError(f"raw MMIO store present: {[(hex(pc), hex(word)) for pc, word in raw_mmio_stores]}")
    return {"raw_mmio_load_count": len(raw_mmio_loads), "raw_mmio_store_count": len(raw_mmio_stores)}


def validate_strings(data):
    if OUTPUT_PATH not in data:
        raise InspectionError("missing exact host0 output path")
    for forbidden in FORBIDDEN_STORAGE:
        if forbidden in data:
            raise InspectionError(f"forbidden storage path {forbidden!r}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", type=pathlib.Path, required=True)
    parser.add_argument("--prx", type=pathlib.Path, required=True)
    parser.add_argument("--manifest", type=pathlib.Path, required=True)
    parser.add_argument("--profile", type=pathlib.Path, required=True)
    parser.add_argument("--memoryop", type=pathlib.Path, required=True)
    parser.add_argument("--memlmd", type=pathlib.Path, required=True)
    parser.add_argument("--kirk-rom", dest="kirk_rom", type=pathlib.Path, required=True)
    parser.add_argument("--output", type=pathlib.Path)
    parser.add_argument("sources", nargs="*", type=pathlib.Path)
    args = parser.parse_args()
    try:
        image = BASE.parse_elf(args.elf)
        validate_strings(args.elf.read_bytes() + args.prx.read_bytes())
        result = {
            "elf_sha256": sha256_file(args.elf),
            "prx_sha256": sha256_file(args.prx),
            "manifest_sha256": sha256_file(args.manifest),
            "footprint": pt_load_extent(args.elf),
            "imports": inspect_imports(image),
            "lifecycle": validate_module(image),
            "mmio_accesses": validate_no_raw_mmio_writes(image),
            "manifest": json.loads(args.manifest.read_text(encoding="utf-8")),
        }
    except (OSError, UnicodeDecodeError, struct.error, json.JSONDecodeError, InspectionError) as error:
        print(f"KIRK memory-protection inspect failed: {error}", file=sys.stderr)
        return 2
    text = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.write_bytes(text.encode("utf-8"))
    else:
        print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
