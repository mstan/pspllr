#!/usr/bin/env python3
"""Fail-closed post-link inspection for the local user-mode LL/SC probe."""

import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys
from typing import Dict, Mapping, Sequence, Tuple


HERE = pathlib.Path(__file__).resolve().parent
METADATA_INSPECTOR_PATH = (
    HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py"
)


def load_module(name: str, path: pathlib.Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


BASE = load_module("psprecomp_metadata_inspector", METADATA_INSPECTOR_PATH)
BUILD_ID = load_module("psprecomp_llsc_build_id", HERE / "generate_build_id.py")

EXPECTED_IMPORTS = {
    "IoFileMgrForUser": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_IMPORT_FLAGS = {
    "IoFileMgrForUser": 0x4001,
    "ModuleMgrForUser": 0x4001,
}
EXPECTED_SYMBOLS = {
    f"llsc_{name}": words for name, words in BUILD_ID.SEQUENCE_WORDS.items()
}
PROBE_ID = BUILD_ID.PROBE_ID


class InspectionError(ValueError):
    """The linked probe does not satisfy the reviewed static contract."""


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def section_headers(path: pathlib.Path):
    data = path.read_bytes()
    if len(data) < 52 or data[:6] != b"\x7fELF\x01\x01":
        raise InspectionError(f"{path} is not a 32-bit little-endian ELF")
    offset = struct.unpack_from("<I", data, 32)[0]
    entry_size = struct.unpack_from("<H", data, 46)[0]
    count = struct.unpack_from("<H", data, 48)[0]
    string_index = struct.unpack_from("<H", data, 50)[0]
    if entry_size != 40 or count == 0 or string_index >= count:
        raise InspectionError("unsupported ELF section table")
    if offset + count * entry_size > len(data):
        raise InspectionError("truncated ELF section table")
    headers = [
        struct.unpack_from("<IIIIIIIIII", data, offset + index * entry_size)
        for index in range(count)
    ]
    names_header = headers[string_index]
    names = data[names_header[4]:names_header[4] + names_header[5]]

    def name_of(header) -> str:
        name_offset = header[0]
        end = names.find(b"\0", name_offset)
        if name_offset >= len(names) or end < 0:
            raise InspectionError("malformed ELF section name")
        return names[name_offset:end].decode("ascii")

    return data, headers, tuple(name_of(header) for header in headers)


def typed_symbols(path: pathlib.Path,
                  symbol_type: int) -> Mapping[str, Tuple[int, int]]:
    data, headers, names = section_headers(path)
    try:
        symbol_index = names.index(".symtab")
    except ValueError as error:
        raise InspectionError("ELF has no .symtab") from error
    symbol_header = headers[symbol_index]
    if symbol_header[1] != 2 or symbol_header[9] != 16:
        raise InspectionError("unsupported ELF symbol table")
    string_index = symbol_header[6]
    if string_index >= len(headers):
        raise InspectionError("symbol table has invalid string-table link")
    string_header = headers[string_index]
    strings = data[string_header[4]:string_header[4] + string_header[5]]
    table = data[symbol_header[4]:symbol_header[4] + symbol_header[5]]
    if len(table) % 16:
        raise InspectionError("truncated ELF symbol table")

    symbols: Dict[str, Tuple[int, int]] = {}
    for offset in range(0, len(table), 16):
        name_offset, value, size, info, _, section_index = struct.unpack_from(
            "<IIIBBH", table, offset
        )
        if ((info & 0x0F) != symbol_type or section_index == 0 or
                name_offset == 0):
            continue
        end = strings.find(b"\0", name_offset)
        if name_offset >= len(strings) or end < 0:
            raise InspectionError("malformed function symbol name")
        name = strings[name_offset:end].decode("ascii")
        if name in symbols:
            raise InspectionError(f"duplicate function symbol {name}")
        symbols[name] = (value, size)
    return symbols


def function_symbols(path: pathlib.Path) -> Mapping[str, Tuple[int, int]]:
    return typed_symbols(path, 2)


def object_symbols(path: pathlib.Path) -> Mapping[str, Tuple[int, int]]:
    return typed_symbols(path, 1)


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
    if module_name != b"psprecomp_llsc_local":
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
    ll_count = 0
    sc_count = 0
    for offset in range(0, len(text), 4):
        word = struct.unpack_from("<I", text, offset)[0]
        opcode = word >> 26
        ll_count += opcode == 0x30
        sc_count += opcode == 0x38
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
    if (ll_count, sc_count) != (
            len(EXPECTED_SYMBOLS), len(EXPECTED_SYMBOLS)):
        raise InspectionError(
            f"unexpected LL/SC count: {ll_count} LL, {sc_count} SC"
        )


def validate_payload_storage(elf_path: pathlib.Path, elf_image,
                             prx_path: pathlib.Path, prx_image) -> None:
    objects = object_symbols(elf_path)
    expected_objects = {
        "record": 2792,
        "test_memory": 8192,
    }
    for name, expected_size in expected_objects.items():
        if name not in objects:
            raise InspectionError(f"missing payload object {name}")
        address, size = objects[name]
        if size != expected_size:
            raise InspectionError(
                f"{name} size mismatch: expected {expected_size}, got {size}"
            )
        if name == "test_memory" and address % 4096:
            raise InspectionError("test_memory is not page aligned")
    test_address, test_size = objects["test_memory"]
    if test_address + 4096 + 4 > test_address + test_size:
        raise InspectionError("far-store word is outside test_memory")

    output_path = b"host0:/psprecomp_llsc_local_v1.bin\0"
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
        0x24060AE8: "2792-byte write size in a2",
    }
    for word, description in required_argument_words.items():
        count = words.count(word)
        if count != 1:
            raise InspectionError(
                f"{description} instruction count is {count}, expected 1"
            )


def validate_sequences(elf_path: pathlib.Path, elf_image, prx_image):
    symbols = function_symbols(elf_path)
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
        "schema": "psprecomp.llsc-local-payload-manifest.v1",
        "probe_id": PROBE_ID,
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
    validate_payload_storage(
        elf_path, elf_image, prx_path, prx_image
    )
    validate_io_calls(elf_image, elf_imports)
    validate_io_calls(prx_image, prx_imports)
    addresses = validate_sequences(
        elf_path, elf_image, prx_image
    )

    return {
        "schema": "psprecomp.llsc-local-payload-inspection.v1",
        "probe_id": PROBE_ID,
        "review_status": "static_inspection_passed",
        "artifacts": {
            "base_inspector_sha256": sha256_file(
                METADATA_INSPECTOR_PATH
            ),
            "elf_sha256": sha256_file(elf_path),
            "inspector_sha256": sha256_file(pathlib.Path(__file__)),
            "manifest_sha256": sha256_file(manifest_path),
            **expected_hashes,
        },
        "module": {
            "attributes": "0x0006",
            "name": "psprecomp_llsc_local",
            "startup": "bare module_start export",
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
            "sequence_words_sha256": sequence_hash,
            "forbidden": ["COP0", "CACHE", "SYSCALL", "BREAK"],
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
    except (InspectionError, BASE.InspectionError, OSError,
            json.JSONDecodeError) as error:
        parser.error(f"LL/SC inspection failed: {error}")
    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        print(encoded, end="")
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(encoded)
        except OSError as error:
            parser.error(f"LL/SC inspection output failed: {error}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
