#!/usr/bin/env python3
"""Fail-closed post-link inspection for the user-mode DIV-edge probe."""

import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys
from typing import Dict, Sequence


HERE = pathlib.Path(__file__).resolve().parent
METADATA_INSPECTOR_PATH = (
    HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py"
)
ELF_UTILITIES_PATH = (
    HERE.parent / "llsc_local" / "inspect_llsc_probe.py"
)


def load_module(name: str, path: pathlib.Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


UTIL = load_module("psprecomp_div_elf_utilities", ELF_UTILITIES_PATH)
BASE = UTIL.BASE
BUILD_ID = load_module(
    "psprecomp_div_edge_build_id", HERE / "generate_build_id.py"
)

EXPECTED_IMPORTS = {
    "IoFileMgrForUser": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_IMPORT_FLAGS = {
    "IoFileMgrForUser": 0x4001,
    "ModuleMgrForUser": 0x4001,
}
EXPECTED_SYMBOLS = {
    f"div_edge_{name}": words
    for name, words in BUILD_ID.SEQUENCE_WORDS.items()
}


class InspectionError(ValueError):
    """The linked DIV probe does not satisfy the reviewed static contract."""


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def validate_module(image) -> None:
    text = image.sections.get(".text")
    if text is None or not text.data:
        raise InspectionError("missing bare module text")
    if not text.address <= image.entry <= text.address + len(text.data) - 4:
        raise InspectionError("module entry is outside bare module text")
    for forbidden in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(forbidden)
        if section is not None and section.data:
            raise InspectionError(
                f"unexpected CRT lifecycle section {forbidden}"
            )
    data_section = image.sections.get(".data")
    if data_section is not None and data_section.data:
        raise InspectionError("unexpected writable initialized payload data")
    exports = image.sections.get(".lib.ent")
    if exports is None or not exports.data:
        raise InspectionError("missing bare syslib lifecycle export")
    BASE.inspect_lifecycle_exports(image)
    module_info = image.sections.get(".rodata.sceModuleInfo")
    if module_info is None or len(module_info.data) < 32:
        raise InspectionError("missing PSP module info")
    attributes, version = struct.unpack_from("<HH", module_info.data)
    module_name = module_info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version) != (0x0006, 0x0100):
        raise InspectionError("unexpected PSP module attributes or version")
    if module_name != b"psprecomp_div_edge":
        raise InspectionError(f"unexpected PSP module name {module_name!r}")


def inspect_imports(image):
    original_imports = BASE.EXPECTED_IMPORTS
    original_flags = BASE.EXPECTED_IMPORT_FLAGS
    try:
        BASE.EXPECTED_IMPORTS = EXPECTED_IMPORTS
        BASE.EXPECTED_IMPORT_FLAGS = EXPECTED_IMPORT_FLAGS
        imports = BASE.inspect_imports(image)
        BASE.validate_imports(imports)
        return imports
    finally:
        BASE.EXPECTED_IMPORTS = original_imports
        BASE.EXPECTED_IMPORT_FLAGS = original_flags


def validate_instruction_surface(image) -> None:
    text = image.sections[".text"].data
    if len(text) % 4:
        raise InspectionError("payload text is not word aligned")
    mdu_counts = {
        "mfhi": 0,
        "mthi": 0,
        "mflo": 0,
        "mtlo": 0,
        "div": 0,
        "divu": 0,
    }
    special_mdu = {
        0x10: "mfhi",
        0x11: "mthi",
        0x12: "mflo",
        0x13: "mtlo",
        0x18: "mult",
        0x19: "multu",
        0x1A: "div",
        0x1B: "divu",
    }
    special2_mdu = {
        0x00: "madd",
        0x01: "maddu",
        0x04: "msub",
        0x05: "msubu",
    }
    for offset in range(0, len(text), 4):
        word = struct.unpack_from("<I", text, offset)[0]
        opcode = word >> 26
        function = word & 0x3F
        if opcode == 0 and function in special_mdu:
            instruction = special_mdu[function]
            if instruction in ("mult", "multu"):
                raise InspectionError(
                    f"forbidden {instruction.upper()} at "
                    f".text+0x{offset:x}"
                )
            mdu_counts[instruction] += 1
        if opcode == 0x1C and function in special2_mdu:
            raise InspectionError(
                f"forbidden {special2_mdu[function].upper()} at "
                f".text+0x{offset:x}"
            )
        if opcode == 0x10:
            raise InspectionError(
                f"forbidden COP0 instruction at .text+0x{offset:x}"
            )
        if opcode == 0x2F:
            raise InspectionError(
                f"forbidden CACHE instruction at .text+0x{offset:x}"
            )
        if opcode == 0 and (word & 0x3F) in (0x0C, 0x0D):
            raise InspectionError(
                f"forbidden SYSCALL/BREAK at .text+0x{offset:x}"
            )
        if (opcode == 0 and (word & 0x3F) in (0x1A, 0x1B) and
                word not in (0x00A6001A, 0x00A6001B)):
            raise InspectionError(
                f"unexpected DIV/DIVU encoding at .text+0x{offset:x}"
            )
    expected_mdu_counts = {
        "mfhi": 3,
        "mthi": 3,
        "mflo": 3,
        "mtlo": 3,
        "div": 1,
        "divu": 1,
    }
    if mdu_counts != expected_mdu_counts:
        raise InspectionError(
            f"payload MDU instruction counts differ: {mdu_counts!r}"
        )


def writes_t0(word: int) -> bool:
    opcode = word >> 26
    if opcode == 0:
        function = word & 0x3F
        rd = (word >> 11) & 0x1F
        return rd == 8 and function not in (
            0x08, 0x0C, 0x0D, 0x11, 0x13, 0x18, 0x19, 0x1A, 0x1B,
        )
    if opcode == 0x1C:
        return ((word >> 11) & 0x1F) == 8
    if opcode == 0x1F:
        return (
            ((word >> 16) & 0x1F) == 8 or
            ((word >> 11) & 0x1F) == 8
        )
    if opcode in (0x10, 0x11, 0x12):
        coprocessor_subopcode = (word >> 21) & 0x1F
        return (
            ((word >> 16) & 0x1F) == 8 and
            coprocessor_subopcode in (0x00, 0x02, 0x03)
        )
    rt = (word >> 16) & 0x1F
    return rt == 8 and opcode in (
        0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
        0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
        0x30, 0x34, 0x37, 0x38, 0x3C,
    )


def validate_eabi_callsites(elf_path: pathlib.Path, image):
    """Pin the EABI fifth argument to a live t0 seed at every leaf call."""
    text = image.sections[".text"]
    words = struct.unpack(f"<{len(text.data) // 4}I", text.data)
    symbols = UTIL.function_symbols(elf_path)
    seed_pattern = (0x3C03B200, 0x01034025)
    seed_indices = [
        index + 1
        for index in range(len(words) - 1)
        if words[index:index + 2] == seed_pattern
    ]
    if len(seed_indices) != 1:
        raise InspectionError(
            "expected one EABI seed-lo materialization into t0"
        )
    seed_index = seed_indices[0]
    callsites: Dict[str, str] = {}
    call_indices: Dict[str, int] = {}
    for symbol in EXPECTED_SYMBOLS:
        if symbol not in symbols:
            raise InspectionError(f"missing EABI call target {symbol}")
        target, _ = symbols[symbol]
        jal_word = 0x0C000000 | ((target >> 2) & 0x03FFFFFF)
        indices = [
            index for index, word in enumerate(words) if word == jal_word
        ]
        if len(indices) != 1:
            raise InspectionError(
                f"{symbol} call count is {len(indices)}, expected 1"
            )
        call_index = indices[0]
        if call_index <= seed_index:
            raise InspectionError(
                f"{symbol} call does not follow t0 seed materialization"
            )
        clobbers = [
            index for index in range(seed_index + 1, call_index)
            if writes_t0(words[index])
        ]
        if clobbers:
            raise InspectionError(
                f"{symbol} call has a t0 clobber after seed materialization"
            )
        call_indices[symbol] = call_index
        callsites[symbol] = (
            f"0x{text.address + call_index * 4:08X}"
        )

    unsigned = call_indices["div_edge_unsigned"]
    signed = call_indices["div_edge_signed"]
    roundtrip = call_indices["div_edge_roundtrip"]
    common = unsigned + 4
    if min(unsigned - 3, signed - 3, roundtrip) < 0 or (
            max(unsigned + 3, signed + 3, roundtrip + 3) >= len(words)):
        raise InspectionError("EABI dispatch window is truncated")

    def branch_target(index: int, opcode: int, rs: int, rt: int) -> int:
        word = words[index]
        if (word >> 26, (word >> 21) & 0x1F,
                (word >> 16) & 0x1F) != (opcode, rs, rt):
            raise InspectionError(
                f"EABI dispatch branch differs at .text+0x{index * 4:x}"
            )
        immediate = word & 0xFFFF
        if immediate & 0x8000:
            immediate -= 0x10000
        return index + 1 + immediate

    exact_words = {
        unsigned - 3: 0x24020002,  # li v0, OPERATION_UNSIGNED
        unsigned - 1: 0x0120F025,  # move s8, t1
        unsigned + 1: 0x03A02025,  # move a0, sp
        unsigned + 2: 0x023E8821,  # addu s1, s1, s8
        unsigned + 3: 0x8FA20000,  # lw v0, 0(sp)
        signed - 3: 0x24020001,    # li v0, OPERATION_SIGNED
        signed - 1: 0x03A02025,    # move a0, sp
        signed + 1: 0x023E8821,    # addu s1, s1, s8
        signed + 3: 0x8FA20000,    # lw v0, 0(sp)
        roundtrip + 1: 0x023E8821,
        roundtrip + 3: 0x8FA20000,
    }
    if any(words[index] != expected
           for index, expected in exact_words.items()):
        raise InspectionError("EABI dispatch delay/fallthrough words differ")
    if branch_target(unsigned - 2, 0x05, 13, 2) != signed - 3:
        raise InspectionError("unsigned dispatch does not skip its JAL")
    if branch_target(signed - 2, 0x05, 13, 2) != roundtrip:
        raise InspectionError("signed dispatch does not skip its JAL")
    if branch_target(signed + 2, 0x04, 0, 0) != common:
        raise InspectionError("signed post-call branch target differs")
    if branch_target(roundtrip + 2, 0x04, 0, 0) != common:
        raise InspectionError("roundtrip post-call branch target differs")
    return callsites


def validate_payload_storage(elf_path: pathlib.Path, elf_image,
                             prx_path: pathlib.Path, prx_image) -> None:
    objects = UTIL.object_symbols(elf_path)
    if "record" not in objects:
        raise InspectionError("missing payload object record")
    _, size = objects["record"]
    if size != 25840:
        raise InspectionError(
            f"record size mismatch: expected 25840, got {size}"
        )

    output_path = b"host0:/psprecomp_div_edge_v1.bin\0"
    for label, path, image in (
            ("ELF", elf_path, elf_image),
            ("PRX", prx_path, prx_image)):
        if path.read_bytes().count(output_path) != 1:
            raise InspectionError(
                f"{label} does not contain exactly one reviewed host0 path"
            )
        all_data = b"".join(
            section.data for section in image.sections.values()
        ).lower()
        for forbidden in (b"ms0:", b"ef0:", b"flash0:", b"flash1:"):
            if forbidden in all_data:
                raise InspectionError(
                    f"{label} contains forbidden PSP storage path"
                )


def validate_io_calls(image, imports) -> None:
    text = image.sections[".text"].data
    words = struct.unpack(f"<{len(text) // 4}I", text)
    for imported_library in imports:
        for nid, address in zip(
                imported_library.nids, imported_library.stub_addresses):
            jal_word = 0x0C000000 | ((address >> 2) & 0x03FFFFFF)
            count = words.count(jal_word)
            if count != 1:
                raise InspectionError(
                    f"import NID 0x{nid:08X} call count is {count}, "
                    "expected 1"
                )
    required_argument_words = {
        0x24050A02: "open WRONLY|CREAT|EXCL flags in a1",
        0x240601A4: "open mode 0644 in a2",
        0x240664F0: "25840-byte write size in a2",
    }
    for word, description in required_argument_words.items():
        count = words.count(word)
        if count != 1:
            raise InspectionError(
                f"{description} instruction count is {count}, expected 1"
            )


def validate_sequences(elf_path: pathlib.Path, elf_image, prx_image):
    symbols = UTIL.function_symbols(elf_path)
    addresses: Dict[str, str] = {}
    for symbol, words in EXPECTED_SYMBOLS.items():
        if symbol not in symbols:
            raise InspectionError(f"missing sequence symbol {symbol}")
        address, size = symbols[symbol]
        expected = struct.pack(f"<{len(words)}I", *words)
        if size != len(expected):
            raise InspectionError(
                f"{symbol} size mismatch: expected {len(expected)}, got {size}"
            )
        if elf_image.read_virtual(address, size) != expected:
            raise InspectionError(f"{symbol} ELF instruction words differ")
        if prx_image.read_virtual(address, size) != expected:
            raise InspectionError(f"{symbol} PRX instruction words differ")
        addresses[symbol] = f"0x{address:08X}"
    return addresses


def inspect_payload(elf_path: pathlib.Path, prx_path: pathlib.Path,
                    manifest_path: pathlib.Path, profile_path: pathlib.Path,
                    sources: Sequence[pathlib.Path]):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    required = {
        "schema": "psprecomp.div-edge-payload-manifest.v1",
        "probe_id": BUILD_ID.PROBE_ID,
        "payload_version": BUILD_ID.PAYLOAD_VERSION,
    }
    for key, expected in required.items():
        if manifest.get(key) != expected:
            raise InspectionError(f"manifest {key} mismatch")

    prx_hash = sha256_file(prx_path)
    source_hash = BUILD_ID.source_bundle_sha256(list(sources))
    sequence_hash = BUILD_ID.sequence_words_sha256()
    profile_hash = sha256_file(profile_path)
    expected_hashes = {
        "prx_sha256": prx_hash,
        "source_bundle_sha256": source_hash,
        "sequence_words_sha256": sequence_hash,
        "trace_profile_sha256": profile_hash,
    }
    for key, expected in expected_hashes.items():
        if manifest.get(key) != expected:
            raise InspectionError(f"manifest {key} mismatch")

    prx_bytes = prx_path.read_bytes()
    for name, embedded_hash in (
            ("source bundle", source_hash),
            ("sequence words", sequence_hash),
            ("trace profile", profile_hash)):
        if prx_bytes.count(embedded_hash.encode("ascii")) != 1:
            raise InspectionError(
                f"PRX does not contain exactly one {name} hash"
            )

    elf_image = BASE.parse_elf(elf_path)
    prx_image = BASE.parse_elf(prx_path)
    validate_module(elf_image)
    validate_module(prx_image)
    elf_imports = inspect_imports(elf_image)
    prx_imports = inspect_imports(prx_image)
    if elf_imports != prx_imports:
        raise InspectionError("ELF and PRX import tables differ")
    validate_instruction_surface(elf_image)
    validate_instruction_surface(prx_image)
    eabi_callsites = validate_eabi_callsites(elf_path, elf_image)
    prx_eabi_callsites = validate_eabi_callsites(elf_path, prx_image)
    if prx_eabi_callsites != eabi_callsites:
        raise InspectionError("ELF and PRX EABI callsite contracts differ")
    validate_payload_storage(elf_path, elf_image, prx_path, prx_image)
    validate_io_calls(elf_image, elf_imports)
    validate_io_calls(prx_image, prx_imports)
    addresses = validate_sequences(elf_path, elf_image, prx_image)

    return {
        "schema": "psprecomp.div-edge-payload-inspection.v1",
        "probe_id": BUILD_ID.PROBE_ID,
        "review_status": "static_inspection_passed",
        "artifacts": {
            "base_inspector_sha256": sha256_file(METADATA_INSPECTOR_PATH),
            "elf_utilities_sha256": sha256_file(ELF_UTILITIES_PATH),
            "elf_sha256": sha256_file(elf_path),
            "inspector_sha256": sha256_file(pathlib.Path(__file__)),
            "manifest_sha256": sha256_file(manifest_path),
            **expected_hashes,
        },
        "module": {
            "attributes": "0x0006",
            "name": "psprecomp_div_edge",
            "startup": "bare finite module_start export",
            "stop": "bare module_stop return-zero export",
            "output": "exclusive host0 binary record",
        },
        "imports": [
            {
                "library": item.library,
                "nids": [f"0x{nid:08X}" for nid in item.nids],
            }
            for item in prx_imports
        ],
        "instruction_policy": {
            "exact_sequence_addresses": addresses,
            "eabi_fifth_argument": {
                "register": "t0",
                "callsites": eabi_callsites,
                "no_t0_clobber_after_seed_materialization": True,
                "exact_leaves_have_no_stack_argument_load": True,
            },
            "sequence_words_sha256": sequence_hash,
            "exact_leaves_have_no_guard_branches": True,
            "native_divide_words": ["0x00A6001A", "0x00A6001B"],
            "forbidden": [
                "COP0", "CACHE", "SYSCALL", "BREAK",
                "MULT", "MULTU", "MADD", "MADDU", "MSUB", "MSUBU",
            ],
        },
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", required=True, type=pathlib.Path)
    parser.add_argument("--prx", required=True, type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = inspect_payload(
            args.elf, args.prx, args.manifest, args.profile, args.sources
        )
    except (InspectionError, BASE.InspectionError, OSError, ValueError,
            json.JSONDecodeError) as error:
        parser.error(f"DIV-edge inspection failed: {error}")

    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(encoded)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(encoded)
        except OSError as error:
            parser.error(f"DIV-edge inspection output failed: {error}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
