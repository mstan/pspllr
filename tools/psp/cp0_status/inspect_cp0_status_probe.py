#!/usr/bin/env python3
"""Fail-closed post-link inspection for the bounded CP0 Status probe."""

import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
RECORD_SIZE = 248
EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_FLAGS = {"IoFileMgrForKernel": 0x0001, "ModuleMgrForUser": 0x4001}


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


UTIL = load_module(
    "psprecomp_cp0_elf_utilities",
    HERE.parent / "llsc_local" / "inspect_llsc_probe.py",
)
BASE = UTIL.BASE
BUILD = load_module("psprecomp_cp0_status_build_id", HERE / "generate_build_id.py")


class InspectionError(ValueError):
    """The linked payload differs from its bounded static contract."""


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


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
        raise InspectionError("missing bare module text")
    if not text.address <= image.entry <= text.address + len(text.data) - 4:
        raise InspectionError("module entry is outside bare module text")
    for name in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(name)
        if section is not None and section.data:
            raise InspectionError(f"unexpected lifecycle section {name}")
    data = image.sections.get(".data")
    if data is not None and data.data:
        raise InspectionError("unexpected writable initialized data")
    BASE.inspect_lifecycle_exports(image)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, name) != (0x1006, 0x0100, b"psprecomp_cp0_status"):
        raise InspectionError("module identity mismatch")


def validate_surface(symbol_path, image):
    symbols = UTIL.function_symbols(symbol_path)
    address, size = symbols.get("cp0_status_reboot_mask_case", (None, None))
    expected_words = BUILD.sequence_words()
    expected = struct.pack(f"<{len(expected_words)}I", *expected_words)
    if address is None or size != len(expected):
        raise InspectionError("Status sequence symbol mismatch")
    if image.read_virtual(address, size) != expected:
        raise InspectionError("Status sequence differs from pinned words")

    text_section = image.sections[".text"]
    exact_start = address - text_section.address
    exact_end = exact_start + size
    mfc0_words = (0x40086000, 0x400A6000, 0x400B6000)
    mtc0_words = (0x40896000, 0x40886000)
    mfc0_count = 0
    mtc0_count = 0
    for offset in range(0, len(text_section.data), 4):
        word = struct.unpack_from("<I", text_section.data, offset)[0]
        opcode = word >> 26
        function = word & 0x3F
        if opcode == 0x10:
            if not exact_start <= offset < exact_end:
                raise InspectionError(f"unreviewed COP0 at .text+0x{offset:x}")
            if word not in (*mfc0_words, *mtc0_words):
                raise InspectionError("unapproved COP0 word")
            mfc0_count += word in mfc0_words
            mtc0_count += word in mtc0_words
        forbidden = (
            opcode in (0x2F, 0x30, 0x38)
            or (opcode == 0 and function in (0x0C, 0x0D))
            or (opcode == 0x1C and function in (0x24, 0x26))
        )
        if forbidden:
            raise InspectionError(f"forbidden instruction at .text+0x{offset:x}")
    if (mfc0_count, mtc0_count) != (3, 3):
        raise InspectionError("unexpected CP0 instruction count")
    return f"0x{address:08X}"


def validate_storage(elf_path, elf, prx_path, prx):
    record = UTIL.object_symbols(elf_path).get("record", (None, None))
    if record[1] != RECORD_SIZE:
        raise InspectionError("record size mismatch")
    output_path = b"host0:/psprecomp_cp0_status_v1.bin\0"
    for label, binary, image in (("ELF", elf_path, elf), ("PRX", prx_path, prx)):
        if binary.read_bytes().count(output_path) != 1:
            raise InspectionError(f"{label} output path mismatch")
        blob = b"".join(section.data for section in image.sections.values()).lower()
        if any(item in blob for item in (b"ms0:", b"ef0:", b"flash0:", b"flash1:")):
            raise InspectionError(f"{label} includes forbidden storage")


def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {
        "schema": "psprecomp.cp0-status-payload-manifest.v1",
        "probe_id": "HW-CP0-001",
        "payload_version": "1",
        "reboot_status_mask": "0xffbffff9",
        "prx_sha256": sha256(prx_path),
        "source_bundle_sha256": BUILD.bundle_hash(sources),
        "sequence_words_sha256": BUILD.sequence_hash(),
        "trace_profile_sha256": sha256(profile_path),
    }
    if any(manifest.get(key) != value for key, value in expected.items()):
        raise InspectionError("manifest digest or identity mismatch")
    elf = BASE.parse_elf(elf_path)
    prx = BASE.parse_elf(prx_path)
    validate_module(elf)
    validate_module(prx)
    if inspect_imports(elf) != inspect_imports(prx):
        raise InspectionError("ELF/PRX imports differ")
    address = validate_surface(elf_path, elf)
    if validate_surface(elf_path, prx) != address:
        raise InspectionError("ELF/PRX sequence address differs")
    validate_storage(elf_path, elf, prx_path, prx)
    return {
        "schema": "psprecomp.cp0-status-payload-inspection.v1",
        "probe_id": "HW-CP0-001",
        "review_status": "static_inspection_passed",
        "artifacts": {
            "elf_sha256": sha256(elf_path), "prx_sha256": sha256(prx_path),
            "manifest_sha256": sha256(manifest_path),
            "inspector_sha256": sha256(pathlib.Path(__file__)),
            **expected,
        },
        "module": {"attributes": "0x1006", "name": "psprecomp_cp0_status", "output": "exclusive host0 binary record"},
        "instruction_policy": {"reboot_status_mask": "0xffbffff9", "exact_sequence_address": address, "mfc0_status_count": 3, "mtc0_status_count": 3, "forbidden": ["additional COP0", "ERET", "CACHE", "LL", "SC", "MFIC", "MTIC", "SYSCALL", "BREAK"]},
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
        print(f"cp0-status inspection failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
