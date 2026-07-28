#!/usr/bin/env python3
"""Fail-closed post-link inspection for the metadata handshake ELF and PRX."""

import argparse
import dataclasses
import hashlib
import json
import pathlib
import struct
from typing import Dict, Iterable, List, Mapping, Sequence, Tuple


EXPECTED_IMPORTS = {
    "KUBridge": (0x24331850,),
    "SysMemUserForUser": (0x3FC9AE6A,),
    "IoFileMgrForUser": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
}
EXPECTED_IMPORT_FLAGS = {
    "KUBridge": 0x4000,
    "SysMemUserForUser": 0x4000,
    "IoFileMgrForUser": 0x4001,
}
EXPECTED_EXPORT_NIDS = (
    0xD632ACDB,  # module_start
    0xCEE8593C,  # module_stop
    0xF01D73A7,  # module_info
)


class InspectionError(ValueError):
    """The linked payload does not satisfy the reviewed static contract."""


@dataclasses.dataclass(frozen=True)
class Section:
    name: str
    address: int
    data: bytes


@dataclasses.dataclass(frozen=True)
class Import:
    library: str
    nids: Tuple[int, ...]
    stub_addresses: Tuple[int, ...]


@dataclasses.dataclass(frozen=True)
class ElfImage:
    entry: int
    sections: Mapping[str, Section]

    def read_virtual(self, address: int, size: int) -> bytes:
        for section in self.sections.values():
            start = section.address
            end = start + len(section.data)
            if start <= address and address + size <= end:
                offset = address - start
                return section.data[offset:offset + size]
        raise InspectionError(
            f"virtual range 0x{address:08x}+0x{size:x} is not file-backed"
        )

    def read_c_string(self, address: int) -> str:
        for section in self.sections.values():
            start = section.address
            end = start + len(section.data)
            if start <= address < end:
                offset = address - start
                terminator = section.data.find(b"\0", offset)
                if terminator < 0:
                    raise InspectionError(
                        f"unterminated string at 0x{address:08x}"
                    )
                try:
                    return section.data[offset:terminator].decode("ascii")
                except UnicodeDecodeError as error:
                    raise InspectionError(
                        f"non-ASCII string at 0x{address:08x}"
                    ) from error
        raise InspectionError(
            f"string address 0x{address:08x} is not file-backed"
        )


def sha256_file(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def source_bundle_sha256(paths: Iterable[pathlib.Path]) -> str:
    digest = hashlib.sha256()
    for path in sorted(paths, key=lambda item: item.as_posix()):
        name = path.as_posix().encode("utf-8")
        data = path.read_bytes()
        digest.update(len(name).to_bytes(4, "big"))
        digest.update(name)
        digest.update(len(data).to_bytes(8, "big"))
        digest.update(data)
    return digest.hexdigest()


def parse_elf(path: pathlib.Path) -> ElfImage:
    data = path.read_bytes()
    if len(data) < 52 or data[:6] != b"\x7fELF\x01\x01":
        raise InspectionError(f"{path} is not a 32-bit little-endian ELF")
    entry = struct.unpack_from("<I", data, 24)[0]
    section_offset = struct.unpack_from("<I", data, 32)[0]
    section_size = struct.unpack_from("<H", data, 46)[0]
    section_count = struct.unpack_from("<H", data, 48)[0]
    string_index = struct.unpack_from("<H", data, 50)[0]
    if section_size != 40 or section_count == 0 or string_index >= section_count:
        raise InspectionError(f"{path} has an unsupported section table")
    table_end = section_offset + section_size * section_count
    if table_end > len(data):
        raise InspectionError(f"{path} has a truncated section table")

    headers = [
        struct.unpack_from("<IIIIIIIIII", data, section_offset + index * 40)
        for index in range(section_count)
    ]
    strings_header = headers[string_index]
    strings_start = strings_header[4]
    strings_end = strings_start + strings_header[5]
    if strings_end > len(data):
        raise InspectionError(f"{path} has a truncated section-name table")
    strings = data[strings_start:strings_end]

    sections: Dict[str, Section] = {}
    for header in headers:
        name_offset, section_type, _, address, offset, size = header[:6]
        if name_offset >= len(strings):
            raise InspectionError(f"{path} has an invalid section name")
        name_end = strings.find(b"\0", name_offset)
        if name_end < 0:
            raise InspectionError(f"{path} has an unterminated section name")
        name = strings[name_offset:name_end].decode("ascii")
        section_data = b""
        if section_type != 8:  # SHT_NOBITS
            if offset + size > len(data):
                raise InspectionError(f"{path} has a truncated {name} section")
            section_data = data[offset:offset + size]
        if name:
            sections[name] = Section(name, address, section_data)
    return ElfImage(entry, sections)


def inspect_imports(image: ElfImage) -> Tuple[Import, ...]:
    try:
        table = image.sections[".lib.stub"].data
    except KeyError as error:
        raise InspectionError("missing .lib.stub") from error
    if len(table) == 0 or len(table) % 20 != 0:
        raise InspectionError("malformed .lib.stub size")

    imports: List[Import] = []
    for offset in range(0, len(table), 20):
        (name_address, version, flags, entry_words, variable_count,
         function_count, nid_address, stub_address) = struct.unpack_from(
             "<IHHBBHII", table, offset
         )
        if (version, entry_words, variable_count) != (0, 5, 0):
            raise InspectionError(
                "unexpected import descriptor "
                f"{version=}, {flags=:#x}, {entry_words=}, {variable_count=}"
            )
        if function_count == 0:
            raise InspectionError("empty import descriptor")
        library = image.read_c_string(name_address)
        if flags != EXPECTED_IMPORT_FLAGS.get(library):
            raise InspectionError(
                f"unexpected import flags for {library}: 0x{flags:04x}"
            )
        nid_data = image.read_virtual(nid_address, function_count * 4)
        nids = struct.unpack(f"<{function_count}I", nid_data)
        stub_addresses = tuple(
            stub_address + index * 8 for index in range(function_count)
        )
        imports.append(Import(library, nids, stub_addresses))
    return tuple(imports)


def validate_imports(imports: Sequence[Import]) -> None:
    actual = {item.library: item.nids for item in imports}
    if len(actual) != len(imports):
        raise InspectionError("duplicate import library descriptors")
    if actual != EXPECTED_IMPORTS:
        raise InspectionError(
            f"import allow-list mismatch: expected {EXPECTED_IMPORTS}, got {actual}"
        )


def validate_bare_module_lifecycle(image: ElfImage) -> None:
    text = image.sections.get(".text")
    if text is None or not text.data:
        raise InspectionError("missing bare module text")
    if image.entry != text.address:
        raise InspectionError("module entry does not point at bare module_start")
    for forbidden in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(forbidden)
        if section is not None and section.data:
            raise InspectionError(f"unexpected CRT lifecycle section {forbidden}")
    data_section = image.sections.get(".data")
    if data_section is not None and data_section.data:
        raise InspectionError("unexpected writable initialized payload data")
    exports = image.sections.get(".lib.ent")
    if exports is None or not exports.data:
        raise InspectionError("missing bare syslib lifecycle export")


def inspect_lifecycle_exports(image: ElfImage) -> Mapping[str, int]:
    table = image.sections[".lib.ent"].data
    if len(table) != 16:
        raise InspectionError("bare payload must have one 16-byte export table")
    (name_address, version, flags, entry_words, variable_count,
     function_count, resident_address) = struct.unpack("<IHHBBHI", table)
    if (name_address, version, flags, entry_words, variable_count,
            function_count) != (0, 0, 0x8000, 4, 1, 2):
        raise InspectionError("unexpected bare syslib export descriptor")
    count = variable_count + function_count
    resident = image.read_virtual(resident_address, count * 8)
    nids = struct.unpack_from(f"<{count}I", resident)
    addresses = struct.unpack_from(f"<{count}I", resident, count * 4)
    if nids != EXPECTED_EXPORT_NIDS:
        raise InspectionError(
            f"lifecycle export NID mismatch: {tuple(hex(nid) for nid in nids)}"
        )
    if addresses[0] != image.entry:
        raise InspectionError("module_start export is not the ELF entry")
    text = image.sections[".text"]
    if not text.address <= addresses[1] <= text.address + len(text.data) - 8:
        raise InspectionError("module_stop export is outside payload text")
    if image.read_virtual(addresses[1], 8) != struct.pack(
            "<II", 0x03E00008, 0x00001025):
        raise InspectionError("module_stop is not the reviewed return-zero body")
    expected_module_info = image.sections[".rodata.sceModuleInfo"].address
    if addresses[2] != expected_module_info:
        raise InspectionError(
            "module_info export address mismatch: "
            f"expected {expected_module_info}, got {addresses[2]}"
        )
    return {
        "module_start": addresses[0],
        "module_stop": addresses[1],
        "module_info": addresses[2],
    }


def inspect_image(path: pathlib.Path) -> Tuple[ElfImage, Tuple[Import, ...]]:
    image = parse_elf(path)
    imports = inspect_imports(image)
    validate_imports(imports)
    validate_bare_module_lifecycle(image)
    inspect_lifecycle_exports(image)
    module_info = image.sections.get(".rodata.sceModuleInfo")
    if module_info is None or len(module_info.data) < 32:
        raise InspectionError("missing or truncated PSP module info")
    attributes, version = struct.unpack_from("<HH", module_info.data)
    module_name = module_info.data[4:32].split(b"\0", 1)[0]
    if attributes != 0x0006 or version != 0x0100:
        raise InspectionError("unexpected PSP module attributes or version")
    if module_name != b"psprecomp_metadata":
        raise InspectionError(f"unexpected PSP module name {module_name!r}")
    return image, imports


def inspect_payload(elf: pathlib.Path, prx: pathlib.Path,
                    manifest_path: pathlib.Path,
                    sources: Sequence[pathlib.Path]) -> Mapping[str, object]:
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    required_manifest = {
        "schema": "psprecomp.metadata-payload-manifest.v1",
        "probe_id": "HW-SETUP-001",
        "payload_version": "3",
    }
    for key, value in required_manifest.items():
        if manifest.get(key) != value:
            raise InspectionError(f"manifest {key} mismatch")

    prx_hash = sha256_file(prx)
    source_hash = source_bundle_sha256(sources)
    if manifest.get("prx_sha256") != prx_hash:
        raise InspectionError("manifest PRX hash mismatch")
    if manifest.get("source_bundle_sha256") != source_hash:
        raise InspectionError("manifest source-bundle hash mismatch")
    if prx.read_bytes().count(source_hash.encode("ascii")) != 1:
        raise InspectionError(
            "PRX does not contain exactly one embedded source-bundle hash"
        )

    elf_image, elf_imports = inspect_image(elf)
    prx_image, prx_imports = inspect_image(prx)
    if elf_imports != prx_imports:
        raise InspectionError("ELF and PRX import tables differ")
    if inspect_lifecycle_exports(elf_image) != inspect_lifecycle_exports(
            prx_image):
        raise InspectionError("ELF and PRX lifecycle exports differ")

    return {
        "schema": "psprecomp.metadata-payload-inspection.v1",
        "probe_id": "HW-SETUP-001",
        "review_status": "static_inspection_passed",
        "artifacts": {
            "elf_sha256": sha256_file(elf),
            "manifest_sha256": sha256_file(manifest_path),
            "prx_sha256": prx_hash,
            "source_bundle_sha256": source_hash,
        },
        "module": {
            "attributes": "0x0006",
            "name": "psprecomp_metadata",
            "startup": "bare module_start export",
            "stop": "bare module_stop export",
            "residency": "host-owned stop/unload after capture",
            "output": "exclusive host0 binary record",
            "export_nids": [
                f"0x{nid:08X}" for nid in EXPECTED_EXPORT_NIDS
            ],
        },
        "imports": [
            {
                "library": item.library,
                "nids": [f"0x{nid:08X}" for nid in item.nids],
            }
            for item in prx_imports
        ],
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", required=True, type=pathlib.Path)
    parser.add_argument("--prx", required=True, type=pathlib.Path)
    parser.add_argument("--manifest", required=True, type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = inspect_payload(
            args.elf, args.prx, args.manifest, args.sources
        )
    except (InspectionError, OSError, json.JSONDecodeError) as error:
        parser.error(f"metadata inspection failed: {error}")
    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        print(encoded, end="")
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(encoded)
        except OSError as error:
            parser.error(f"metadata inspection output failed: {error}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
