#!/usr/bin/env python3
"""Fail-closed identity and static-contract verifier for M4a seed PRXs.

The verifier deliberately does *not* infer display-controller behaviour.  The
framebuffer fixture is just a CPU writer with a named post-store boundary.
"""

import argparse
import hashlib
import json
import pathlib
import struct
import sys
import tempfile
import unittest
from typing import Dict, Iterable, Mapping, Tuple


class VerificationError(ValueError):
    """The artifact set violates the intentionally narrow fixture contract."""


PT_LOAD = 1
SHT_NOBITS = 8
SHT_REL = 9
SHT_RELA = 4
SHT_SYMTAB = 2
SHT_PRX_REL = 0x700000A0
SHN_UNDEF = 0
SHF_ALLOC = 0x2
R_MIPS_32 = 2
R_MIPS_26 = 4
R_MIPS_HI16 = 5
R_MIPS_LO16 = 6

EXPECTED_FRAMEBUFFER_WORDS = {
    0x10: 0x3C080400,  # lui t0, 0x0400: intended CPU VRAM base
    0x20: 0x240B01E0,  # x bound = 480
    0x24: 0x240C0110,  # y bound = 272
    0x2C: 0x00032AC0,  # y * 2048 bytes (512 ABGR8888 pixels)
    0x34: 0x00A82821,  # row address + 0x04000000
    0x58: 0x24840001,  # x++
    0x5C: 0xACA20000,  # CPU sw color, 0(row address)
    0x60: 0x148BFFF6,  # x loop back to color computation
    0x64: 0x24A50004,  # delay slot: next ABGR8888 pixel
    0x68: 0x24630001,  # y++
    0x6C: 0x546CFFEF,  # y loop back to row-address computation
    0x70: 0x00033200,  # delay slot: next row color component
    0x74: 0x0C000000,  # jal named post-store boundary at address zero
}
EXPECTED_ELF_RELOCATIONS = {
    "lifecycle": {
        ".rel.text": ((0x04, 0x00000B05), (0x0C, 0x00000B06)),
        ".rel.lib.ent": ((0x30, 0x00000802),),
        ".rel.rodata.sceModuleInfo": ((0x60, 0x00001602), (0x64, 0x00001702),
                                        (0x68, 0x00001A02), (0x6C, 0x00002102),
                                        (0x70, 0x00001E02)),
        ".rel.rodata.sceResident": ((0x80, 0x00002202), (0x84, 0x00001D02),
                                      (0x88, 0x00001802)),
    },
    "framebuffer_blit": {
        ".rel.text": ((0x74, 0x00001A04),),
        ".rel.lib.ent": ((0xA0, 0x00000802),),
        ".rel.rodata.sceModuleInfo": ((0xD0, 0x00001502), (0xD4, 0x00001602),
                                        (0xD8, 0x00001902), (0xDC, 0x00002102),
                                        (0xE0, 0x00001E02)),
        ".rel.rodata.sceResident": ((0xF0, 0x00002202), (0xF4, 0x00001D02),
                                      (0xF8, 0x00001702)),
    },
}

CANONICAL_LOAD_ADDRESS = 0x08804000
FIXTURE_SPECS = {
    "lifecycle": {
        "module_name": "psprecomp_lifecycle",
        "entry_symbol": "module_start",
        "swap_boundary_symbol": None,
        "framebuffer": None,
    },
    "framebuffer_blit": {
        "module_name": "psprecomp_fb_blit",
        "entry_symbol": "module_start",
        "swap_boundary_symbol": "psprecomp_framebuffer_swap_boundary",
        "framebuffer": {
            "address": "0x04000000",
            "stride_pixels": 512,
            "format": "ABGR8888",
            "swap_boundary": "named CPU post-store boundary only; not a display swap",
        },
    },
}


def sha256_file(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def source_bundle_sha256(paths: Iterable[pathlib.Path], root: pathlib.Path) -> str:
    digest = hashlib.sha256()
    for path in sorted(paths, key=lambda item: item.relative_to(root).as_posix()):
        name = path.relative_to(root).as_posix().encode("utf-8")
        data = path.read_bytes()
        digest.update(len(name).to_bytes(4, "big"))
        digest.update(name)
        digest.update(len(data).to_bytes(8, "big"))
        digest.update(data)
    return digest.hexdigest()


class Elf32:
    def __init__(self, path: pathlib.Path):
        self.path = path
        self.data = path.read_bytes()
        if len(self.data) < 52 or self.data[:6] != b"\x7fELF\x01\x01":
            raise VerificationError(f"{path} is not a 32-bit little-endian ELF")
        self.entry = struct.unpack_from("<I", self.data, 24)[0]
        self.etype = struct.unpack_from("<H", self.data, 16)[0]
        self.machine = struct.unpack_from("<H", self.data, 18)[0]
        self.elf_flags = struct.unpack_from("<I", self.data, 36)[0]
        self.phoff = struct.unpack_from("<I", self.data, 28)[0]
        self.shoff = struct.unpack_from("<I", self.data, 32)[0]
        self.phentsize = struct.unpack_from("<H", self.data, 42)[0]
        self.phnum = struct.unpack_from("<H", self.data, 44)[0]
        self.shentsize = struct.unpack_from("<H", self.data, 46)[0]
        self.shnum = struct.unpack_from("<H", self.data, 48)[0]
        self.shstrndx = struct.unpack_from("<H", self.data, 50)[0]
        if self.phentsize != 32 or self.shentsize != 40 or not self.shnum:
            raise VerificationError(f"{path} has unsupported ELF table sizes")
        if self.phoff + self.phnum * self.phentsize > len(self.data):
            raise VerificationError(f"{path} has a truncated program table")
        if self.shoff + self.shnum * self.shentsize > len(self.data):
            raise VerificationError(f"{path} has a truncated section table")
        if self.shstrndx >= self.shnum:
            raise VerificationError(f"{path} has invalid section-name table")
        self.program_headers = [struct.unpack_from("<IIIIIIII", self.data, self.phoff + 32 * i)
                                for i in range(self.phnum)]
        self.section_headers = [struct.unpack_from("<IIIIIIIIII", self.data, self.shoff + 40 * i)
                                for i in range(self.shnum)]
        string_header = self.section_headers[self.shstrndx]
        self.section_names = self._slice(string_header[4], string_header[5], "section-name table")
        self.sections = {}
        for index, header in enumerate(self.section_headers):
            name = self._cstring(self.section_names, header[0], "section name")
            section_type, offset, size = header[1], header[4], header[5]
            body = b"" if section_type == SHT_NOBITS else self._slice(offset, size, name)
            self.sections[name] = (index, header, body)

    def _slice(self, offset: int, size: int, label: str) -> bytes:
        if offset + size > len(self.data):
            raise VerificationError(f"{self.path} has truncated {label}")
        return self.data[offset:offset + size]

    @staticmethod
    def _cstring(strings: bytes, offset: int, label: str) -> str:
        if offset >= len(strings):
            raise VerificationError(f"invalid {label} offset")
        end = strings.find(b"\0", offset)
        if end < 0:
            raise VerificationError(f"unterminated {label}")
        try:
            return strings[offset:end].decode("ascii")
        except UnicodeDecodeError as error:
            raise VerificationError(f"non-ASCII {label}") from error

    def symbols(self) -> Mapping[str, Tuple[int, int, int]]:
        result: Dict[str, Tuple[int, int, int]] = {}
        for _, header, body in self.sections.values():
            if header[1] != SHT_SYMTAB:
                continue
            if header[9] != 16 or header[6] >= self.shnum:
                raise VerificationError("malformed symbol table")
            strings_header = self.section_headers[header[6]]
            strings = self._slice(strings_header[4], strings_header[5], "symbol strings")
            for offset in range(0, len(body), 16):
                name_offset, value, _, info, _, section_index = struct.unpack_from("<IIIBBH", body, offset)
                name = self._cstring(strings, name_offset, "symbol name") if name_offset else ""
                if name:
                    result[name] = (value, info >> 4, section_index)
        return result

    def read_virtual(self, address: int, size: int) -> bytes:
        for _, header, body in self.sections.values():
            start = header[3]
            if start <= address and address + size <= start + len(body):
                return body[address - start:address - start + size]
        raise VerificationError(f"virtual range 0x{address:08x}+0x{size:x} is not file-backed")

    def word_at_virtual(self, address: int) -> int:
        return struct.unpack("<I", self.read_virtual(address, 4))[0]

    def canonical_load_image(self, base: int) -> Tuple[int, bytes, int]:
        loads = [header for header in self.program_headers if header[0] == PT_LOAD and header[5] > 0]
        if not loads:
            raise VerificationError("ELF has no non-empty PT_LOAD segment")
        low = min(header[2] for header in loads)
        high = max(header[2] + header[5] for header in loads)
        image = bytearray(high - low)
        for header in loads:
            _, offset, vaddr, _, filesz, memsz, _, _ = header
            if filesz > memsz:
                raise VerificationError("PT_LOAD filesz exceeds memsz")
            segment = self._slice(offset, filesz, "PT_LOAD segment")
            start = vaddr - low
            image[start:start + filesz] = segment
        relocation_count = self._apply_relocations(image, low, base)
        return base, bytes(image), relocation_count

    def _apply_relocations(self, image: bytearray, low: int, base: int) -> int:
        records = []
        for _, header, body in self.sections.values():
            section_type = header[1]
            if section_type == SHT_RELA and body:
                raise VerificationError("RELA relocations are unsupported for this fixture contract")
            if section_type != SHT_REL or not body:
                continue
            if header[9] != 8 or len(body) % 8:
                raise VerificationError("malformed MIPS REL relocation section")
            if header[7] >= self.shnum:
                raise VerificationError("relocation section has an invalid target")
            for offset in range(0, len(body), 8):
                address, info = struct.unpack_from("<II", body, offset)
                kind = info & 0xff
                if kind not in (R_MIPS_32, R_MIPS_26, R_MIPS_HI16, R_MIPS_LO16):
                    raise VerificationError(f"unsupported MIPS relocation type {kind}")
                image_offset = address - low
                if image_offset < 0 or image_offset + 4 > len(image):
                    raise VerificationError("relocation is outside canonical load image")
                records.append((image_offset, kind))

        def get_word(offset: int) -> int:
            return struct.unpack_from("<I", image, offset)[0]

        def put_word(offset: int, value: int) -> None:
            struct.pack_into("<I", image, offset, value & 0xffffffff)

        pending_hi = []
        for offset, kind in records:
            word = get_word(offset)
            if kind == R_MIPS_32:
                put_word(offset, word + base)
            elif kind == R_MIPS_26:
                target = ((word & 0x03ffffff) << 2) + base
                if target & 3 or target >> 2 > 0x03ffffff:
                    raise VerificationError("R_MIPS_26 target cannot be represented")
                put_word(offset, (word & 0xfc000000) | (target >> 2))
            elif kind == R_MIPS_HI16:
                pending_hi.append((offset, word))
            else:  # R_MIPS_LO16
                if not pending_hi:
                    raise VerificationError("R_MIPS_LO16 has no preceding R_MIPS_HI16")
                low_value = word & 0xffff
                signed_low = low_value if low_value < 0x8000 else low_value - 0x10000
                for hi_offset, hi_word in pending_hi:
                    address = ((hi_word & 0xffff) << 16) + signed_low + base
                    put_word(hi_offset, (hi_word & 0xffff0000) |
                             ((address + 0x8000) >> 16))
                put_word(offset, (word & 0xffff0000) | (address & 0xffff))
                pending_hi.clear()
        if pending_hi:
            raise VerificationError("R_MIPS_HI16 has no matching R_MIPS_LO16")
        return len(records)


def validate_module_layout(image: Elf32, spec: Mapping[str, object]) -> Tuple[int, int, int]:
    imports = image.sections.get(".lib.stub")
    if imports is not None and imports[2]:
        raise VerificationError("no-import fixture has a non-empty .lib.stub")
    for forbidden in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(forbidden)
        if section is not None and section[2]:
            raise VerificationError(f"unexpected CRT lifecycle section {forbidden}")
    module_info = image.sections.get(".rodata.sceModuleInfo")
    if module_info is None or len(module_info[2]) < 32:
        raise VerificationError("missing PSP module-info section")
    attributes, version = struct.unpack_from("<HH", module_info[2])
    name = module_info[2][4:32].split(b"\0", 1)[0].decode("ascii")
    if attributes != 0x0006 or version != 0x0100 or name != spec["module_name"]:
        raise VerificationError("module info does not describe the reviewed user PRX")
    exports = image.sections.get(".lib.ent")
    if exports is None or len(exports[2]) != 16:
        raise VerificationError("missing bare syslib lifecycle export table")
    name_address, version, flags, words, variables, functions, resident = struct.unpack(
        "<IHHBBHI", exports[2])
    if (name_address, version, flags, words, variables, functions) != (0, 0, 0x8000, 4, 1, 2):
        raise VerificationError("unexpected bare syslib lifecycle export descriptor")
    resident_words = image.read_virtual(resident, 24)
    nids = struct.unpack_from("<3I", resident_words)
    addresses = struct.unpack_from("<3I", resident_words, 12)
    if nids != (0xD632ACDB, 0xCEE8593C, 0xF01D73A7):
        raise VerificationError("lifecycle export NIDs drifted")
    return addresses


def validate_framebuffer_semantics(elf: Elf32, symbols: Mapping[str, Tuple[int, int, int]]) -> None:
    text = elf.sections.get(".text")
    if text is None:
        raise VerificationError("framebuffer fixture has no text section")
    boundary = symbols["psprecomp_framebuffer_swap_boundary"][0]
    start = symbols["module_start"][0]
    if start != 0x08 or boundary != 0x00:
        raise VerificationError("framebuffer entry or post-store boundary moved")
    for address, expected in EXPECTED_FRAMEBUFFER_WORDS.items():
        if elf.word_at_virtual(address) != expected:
            raise VerificationError(f"framebuffer CPU-store geometry drifted at 0x{address:08x}")
    jal_target = (elf.word_at_virtual(0x74) & 0x03FFFFFF) << 2
    if jal_target != boundary or 0x74 <= 0x5C:
        raise VerificationError("framebuffer boundary is not a reachable post-store call")


def validate_elf_relocations(elf: Elf32, fixture: str) -> None:
    expected = EXPECTED_ELF_RELOCATIONS[fixture]
    actual = {}
    for name, (_, header, body) in elf.sections.items():
        if header[1] != SHT_REL:
            continue
        if len(body) % 8:
            raise VerificationError("malformed linked ELF REL record size")
        actual[name] = tuple(struct.unpack_from("<II", body, offset)
                             for offset in range(0, len(body), 8))
    if actual != expected:
        raise VerificationError("linked ELF relocation offsets/types/symbol indices drifted")


def validate_prx_program_mapping(elf: Elf32, prx: Elf32) -> None:
    if elf.machine != prx.machine or elf.elf_flags != prx.elf_flags:
        raise VerificationError("ELF and PRX machine/header flags differ")
    prx_loads = [header for header in prx.program_headers if header[0] == PT_LOAD]
    if len(prx_loads) != 1:
        raise VerificationError("fixture PRX must have exactly one PT_LOAD mapping")
    text = prx.sections.get(".text")
    bss = prx.sections.get(".bss")
    if text is None or bss is None:
        raise VerificationError("PRX lacks its expected text or BSS mapping section")
    _, offset, virtual, physical, file_size, memory_size, flags, align = prx_loads[0]
    if offset != text[1][4] or virtual != text[1][3] or \
            file_size != prx.shoff - offset or memory_size != file_size + bss[1][5] or \
            flags != 0x5 or align != 0x10:
        raise VerificationError("PRX PT_LOAD does not map the inspected payload sections")
    elf_abi = elf.sections.get(".MIPS.abiflags")
    if elf_abi is None or physical != elf_abi[1][3] + 0x10:
        raise VerificationError("PRX PT_LOAD physical mapping does not match the linked ELF ABI layout")


def validate_prx_equivalence(elf_path: pathlib.Path, prx_path: pathlib.Path,
                             spec: Mapping[str, object]) -> None:
    elf = Elf32(elf_path)
    prx = Elf32(prx_path)
    if prx.etype != 0xFFA0 or prx.entry != elf.entry:
        raise VerificationError("PRX is not the expected PRX-form ELF for its linked ELF")
    validate_prx_program_mapping(elf, prx)
    validate_module_layout(prx, spec)
    if ".symtab" in prx.sections:
        raise VerificationError("PRX unexpectedly retains an ELF symbol table")
    elf_allocated = {
        name: (header[3], header[5], body)
        for name, (_, header, body) in elf.sections.items()
        if header[2] & SHF_ALLOC and name != ".MIPS.abiflags"
    }
    prx_allocated = {
        name: (header[3], header[5], body)
        for name, (_, header, body) in prx.sections.items()
        if header[2] & SHF_ALLOC and name != ".MIPS.abiflags"
    }
    if prx_allocated != elf_allocated:
        raise VerificationError("PRX allocated section bytes/layout differ from inspected ELF")
    elf_abi = elf.sections.get(".MIPS.abiflags")
    prx_abi = prx.sections.get(".MIPS.abiflags")
    if elf_abi is None or prx_abi is None or (elf_abi[1][3], elf_abi[1][5]) != \
            (prx_abi[1][3], prx_abi[1][5]) or \
            any(prx_abi[2]):
        raise VerificationError("PRX did not perform the expected zeroed MIPS ABI-flags transform")
    def relocation_types(body: bytes) -> Tuple[Tuple[int, int], ...]:
        if len(body) % 8:
            raise VerificationError("malformed PRX relocation record size")
        return tuple((address, info & 0xFF)
                     for address, info in (struct.unpack_from("<II", body, offset)
                                           for offset in range(0, len(body), 8)))

    elf_relocations = {
        name: relocation_types(body) for name, (_, header, body) in elf.sections.items()
        if header[1] == SHT_REL
    }
    prx_relocations = {
        name: relocation_types(body) for name, (_, header, body) in prx.sections.items()
        if header[1] == SHT_PRX_REL
    }
    if not elf_relocations or prx_relocations != elf_relocations:
        raise VerificationError("PRX relocation records do not exactly match inspected ELF REL records")
    for _, (_, header, body) in prx.sections.items():
        if header[1] == SHT_PRX_REL and any(
                struct.unpack_from("<I", body, offset + 4)[0] >> 8
                for offset in range(0, len(body), 8)):
            raise VerificationError("PRX relocation records retain an unexpected symbol reference")
    for name, (_, header, _) in prx.sections.items():
        if header[1] == SHT_REL:
            raise VerificationError("PRX retains unconverted ELF REL relocation records")


def inspect_elf(elf_path: pathlib.Path, spec: Mapping[str, object]) -> Mapping[str, object]:
    elf = Elf32(elf_path)
    fixture = "framebuffer_blit" if spec["framebuffer"] is not None else "lifecycle"
    validate_elf_relocations(elf, fixture)
    export_addresses = validate_module_layout(elf, spec)
    symbols = elf.symbols()
    entry_symbol = str(spec["entry_symbol"])
    if entry_symbol not in symbols or symbols[entry_symbol][2] == SHN_UNDEF:
        raise VerificationError("missing defined module_start symbol")
    if elf.entry != symbols[entry_symbol][0]:
        raise VerificationError("ELF entry is not module_start")
    for required in ("module_start", "module_stop", "module_info"):
        if required not in symbols or symbols[required][2] == SHN_UNDEF:
            raise VerificationError(f"missing defined {required} lifecycle symbol")
    if export_addresses != (symbols["module_start"][0], symbols["module_stop"][0],
                            symbols["module_info"][0]):
        raise VerificationError("lifecycle export addresses drifted")
    boundary = spec["swap_boundary_symbol"]
    if boundary is not None and (boundary not in symbols or symbols[boundary][2] == SHN_UNDEF):
        raise VerificationError("missing defined framebuffer boundary symbol")
    if spec["framebuffer"] is not None:
        validate_framebuffer_semantics(elf, symbols)
    canonical_address, canonical, relocation_count = elf.canonical_load_image(CANONICAL_LOAD_ADDRESS)
    return {
        "elf_sha256": sha256_file(elf_path),
        "entry": f"0x{elf.entry:08x}",
        "canonical_load_address": f"0x{canonical_address:08x}",
        "canonical_relocated_sha256": hashlib.sha256(canonical).hexdigest(),
        "canonical_relocated_size": len(canonical),
        "canonical_relocation_count": relocation_count,
        "swap_boundary_entry": None if boundary is None else f"0x{symbols[boundary][0]:08x}",
    }


def build_manifest(fixture_dir: pathlib.Path, artifact_dir: pathlib.Path,
                   lock: Mapping[str, object]) -> Mapping[str, object]:
    sources = [fixture_dir / name for name in (
        "lifecycle.c", "framebuffer_blit.c", "exports.exp", "Makefile",
        "verify_fixtures.py", "toolchain.lock.json", "reproduce.ps1",
        "README.md")]
    if any(not path.is_file() for path in sources):
        raise VerificationError("fixture source bundle is incomplete")
    fixtures = {}
    for fixture, spec in FIXTURE_SPECS.items():
        elf = artifact_dir / f"{fixture}.elf"
        prx = artifact_dir / f"{fixture}.prx"
        if not elf.is_file() or not prx.is_file():
            raise VerificationError(f"missing built artifact for {fixture}")
        facts = dict(inspect_elf(elf, spec))
        validate_prx_equivalence(elf, prx, spec)
        facts["raw_prx_sha256"] = sha256_file(prx)
        facts["intended_framebuffer"] = spec["framebuffer"]
        fixtures[fixture] = facts
    return {
        "schema": "psprecomp.m4a-no-import-fixtures.v1",
        "toolchain_lock_sha256": hashlib.sha256(
            json.dumps(lock, sort_keys=True, separators=(",", ":")).encode("utf-8")).hexdigest(),
        "source_bundle_sha256": source_bundle_sha256(sources, fixture_dir),
        "relocation_policy": "Only local R_MIPS_32/R_MIPS_26/R_MIPS_HI16/R_MIPS_LO16 REL records are accepted and applied at canonical base 0x08804000; imported stubs remain forbidden.",
        "fixtures": fixtures,
    }


def validate_manifest(actual: Mapping[str, object], recorded: Mapping[str, object]) -> None:
    if recorded != actual:
        raise VerificationError("manifest does not exactly match current artifacts and source contract")


def run_self_test(fixture_dir: pathlib.Path | None = None,
                  artifact_dir: pathlib.Path | None = None) -> None:
    class VerifierTests(unittest.TestCase):
        def test_source_identity_changes_with_content(self) -> None:
            with tempfile.TemporaryDirectory() as temp:
                root = pathlib.Path(temp)
                first = root / "first"; second = root / "second"
                first.write_text("one\n", encoding="utf-8")
                second.write_text("two\n", encoding="utf-8")
                before = source_bundle_sha256([first, second], root)
                second.write_text("three\n", encoding="utf-8")
                self.assertNotEqual(before, source_bundle_sha256([first, second], root))

        def test_manifest_drift_is_rejected(self) -> None:
            with self.assertRaises(VerificationError):
                validate_manifest({"raw": "a"}, {"raw": "b"})

        def test_built_prx_and_framebuffer_mutations_reject(self) -> None:
            if fixture_dir is None or artifact_dir is None:
                self.skipTest("built artifacts were not supplied")
            elf_path = artifact_dir / "framebuffer_blit.elf"
            prx_path = artifact_dir / "framebuffer_blit.prx"
            self.assertTrue(elf_path.is_file() and prx_path.is_file())
            validate_prx_equivalence(elf_path, prx_path,
                                     FIXTURE_SPECS["framebuffer_blit"])
            validate_framebuffer_semantics(Elf32(elf_path), Elf32(elf_path).symbols())
            with tempfile.TemporaryDirectory() as temp:
                root = pathlib.Path(temp)
                bad_prx = root / "framebuffer_blit.prx"
                prx_bytes = bytearray(prx_path.read_bytes())
                text = Elf32(prx_path).sections[".text"][1]
                prx_bytes[text[4] + 0x5C] ^= 1
                bad_prx.write_bytes(prx_bytes)
                with self.assertRaises(VerificationError):
                    validate_prx_equivalence(elf_path, bad_prx,
                                             FIXTURE_SPECS["framebuffer_blit"])
                bad_load_prx = root / "framebuffer_blit-load.prx"
                load_bytes = bytearray(prx_path.read_bytes())
                prx_header = Elf32(prx_path)
                load_bytes[prx_header.phoff + 4] += 4
                bad_load_prx.write_bytes(load_bytes)
                with self.assertRaises(VerificationError):
                    validate_prx_equivalence(elf_path, bad_load_prx,
                                             FIXTURE_SPECS["framebuffer_blit"])
                bad_elf = root / "framebuffer_blit.elf"
                elf_bytes = bytearray(elf_path.read_bytes())
                elf_text = Elf32(elf_path).sections[".text"][1]
                elf_bytes[elf_text[4] + 0x5C] ^= 1
                bad_elf.write_bytes(elf_bytes)
                with self.assertRaises(VerificationError):
                    inspect_elf(bad_elf, FIXTURE_SPECS["framebuffer_blit"])
                bad_relocation_elf = root / "framebuffer_blit-rel.elf"
                relocation_bytes = bytearray(elf_path.read_bytes())
                relocation = Elf32(elf_path).sections[".rel.text"][1]
                relocation_bytes[relocation[4] + 4] = 0
                relocation_bytes[relocation[4] + 5] = 0
                relocation_bytes[relocation[4] + 6] = 0
                relocation_bytes[relocation[4] + 7] = 0
                bad_relocation_elf.write_bytes(relocation_bytes)
                with self.assertRaises(VerificationError):
                    inspect_elf(bad_relocation_elf, FIXTURE_SPECS["framebuffer_blit"])

    result = unittest.TextTestRunner(verbosity=2).run(
        unittest.defaultTestLoader.loadTestsFromTestCase(VerifierTests))
    if not result.wasSuccessful():
        raise SystemExit(1)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--fixture-dir", type=pathlib.Path)
    parser.add_argument("--artifact-dir", type=pathlib.Path)
    parser.add_argument("--toolchain-lock", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--write-manifest", type=pathlib.Path)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        if (args.fixture_dir is None) != (args.artifact_dir is None):
            parser.error("--self-test accepts fixture/artifact directories together or neither")
        run_self_test(None if args.fixture_dir is None else args.fixture_dir.resolve(),
                      None if args.artifact_dir is None else args.artifact_dir.resolve())
        return 0
    if not args.fixture_dir or not args.artifact_dir or not args.toolchain_lock:
        parser.error("fixture/artifact directories and toolchain lock are required")
    if bool(args.manifest) == bool(args.write_manifest):
        parser.error("provide exactly one of --manifest or --write-manifest")
    try:
        lock = json.loads(args.toolchain_lock.read_text(encoding="utf-8"))
        actual = build_manifest(args.fixture_dir.resolve(), args.artifact_dir.resolve(), lock)
        if args.write_manifest:
            with args.write_manifest.open("x", encoding="utf-8", newline="\n") as stream:
                json.dump(actual, stream, indent=2, sort_keys=True)
                stream.write("\n")
        else:
            recorded = json.loads(args.manifest.read_text(encoding="utf-8"))
            validate_manifest(actual, recorded)
            print(json.dumps(actual, indent=2, sort_keys=True))
    except (OSError, json.JSONDecodeError, VerificationError) as error:
        parser.error(f"fixture verification failed: {error}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
