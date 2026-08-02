#!/usr/bin/env python3
"""Fail-closed post-link inspection for the kernel cache-line probe."""

import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys


HERE = pathlib.Path(__file__).resolve().parent
UTILITIES_PATH = HERE.parent / "llsc_local" / "inspect_llsc_probe.py"


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


UTIL = load_module("psprecomp_cache_elf_utilities", UTILITIES_PATH)
BASE = UTIL.BASE
BUILD_ID = load_module(
    "psprecomp_cache_line_build_id", HERE / "generate_build_id.py"
)

# Same NIDs and privilege split as the reviewed kernel IRQ-control probe:
# sceIoOpen/sceIoWrite/sceIoClose resolve through the kernel-side IoFileMgr
# import, and sceKernelGetModuleIdByAddress stays a user-callable NID.
EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "ModuleMgrForUser": (0xD8B73127,),
}
EXPECTED_IMPORT_FLAGS = {
    "IoFileMgrForKernel": 0x0001,
    "ModuleMgrForUser": 0x4001,
}
EXPECTED_SYMBOLS = {
    name: words for name, words in BUILD_ID.SEQUENCE_WORDS.items()
}
PROBE_ID = BUILD_ID.PROBE_ID
RECORD_SIZE = 228 + 36 * 8 * 40 + 8
CACHE_BUFFER_SIZE = 8192


class InspectionError(ValueError):
    """The linked cache-line probe does not satisfy the static contract."""


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def validate_module(image):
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
    BASE.inspect_lifecycle_exports(image)
    module_info = image.sections.get(".rodata.sceModuleInfo")
    if module_info is None or len(module_info.data) < 32:
        raise InspectionError("missing PSP module info")
    attributes, version = struct.unpack_from("<HH", module_info.data)
    name = module_info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version) != (0x1006, 0x0100):
        raise InspectionError("unexpected kernel module attributes or version")
    if name != b"psprecomp_cache_line":
        raise InspectionError(f"unexpected PSP module name {name!r}")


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


def validate_instruction_surface(image):
    """Forbid every privileged/undefined surface this probe does not need.

    CACHE (opcode 0x2F) is not forbidden here -- it is the entire point of
    this probe -- but its exact count and, more importantly, its exact
    per-symbol byte contents are pinned by validate_sequences below. Only the
    documented-safe encodings used by SEQUENCE_WORDS may appear; any other
    CACHE rt field, or any COP0/SYSCALL/BREAK/LL/SC/MFIC/MTIC word, fails
    closed.
    """
    text = image.sections[".text"].data
    if len(text) % 4:
        raise InspectionError("payload text is not word aligned")
    allowed_cache_words = set()
    for words in EXPECTED_SYMBOLS.values():
        for word in words:
            if (word >> 26) == 0x2F:
                allowed_cache_words.add(word)
    cache_count = 0
    for offset in range(0, len(text), 4):
        word = struct.unpack_from("<I", text, offset)[0]
        opcode = word >> 26
        function = word & 0x3F
        if opcode == 0x10:
            raise InspectionError(
                f"forbidden COP0 instruction at .text+0x{offset:x}"
            )
        if opcode in (0x30, 0x38):
            raise InspectionError(
                f"forbidden LL/SC instruction at .text+0x{offset:x}"
            )
        if opcode == 0x1C and function in (0x24, 0x26):
            raise InspectionError(
                f"forbidden MFIC/MTIC instruction at .text+0x{offset:x}"
            )
        if opcode == 0 and function in (0x0C, 0x0D):
            raise InspectionError(
                f"forbidden SYSCALL/BREAK at .text+0x{offset:x}"
            )
        if opcode == 0x2F:
            cache_count += 1
            if word not in allowed_cache_words:
                raise InspectionError(
                    "undocumented CACHE encoding at "
                    f".text+0x{offset:x}: 0x{word:08X}"
                )
    expected_cache_count = sum(
        1 for words in EXPECTED_SYMBOLS.values() for word in words
        if (word >> 26) == 0x2F
    )
    if cache_count != expected_cache_count:
        raise InspectionError(
            f"unexpected CACHE instruction count: {cache_count}, "
            f"expected {expected_cache_count}"
        )


def validate_storage(elf_path, elf_image, prx_path, prx_image):
    objects = UTIL.object_symbols(elf_path)
    if objects.get("record", (None, None))[1] != RECORD_SIZE:
        raise InspectionError(
            f"record object size is not {RECORD_SIZE} bytes"
        )
    buffer_entry = objects.get("cache_buffer", (None, None))
    if buffer_entry[1] != CACHE_BUFFER_SIZE:
        raise InspectionError(
            f"cache_buffer object size is not {CACHE_BUFFER_SIZE} bytes"
        )
    if buffer_entry[0] is not None and buffer_entry[0] % 4096:
        raise InspectionError("cache_buffer is not page aligned")
    output_path = b"host0:/psprecomp_cache_line_v1.bin\0"
    for label, path, image in (
            ("ELF", elf_path, elf_image),
            ("PRX", prx_path, prx_image)):
        if path.read_bytes().count(output_path) != 1:
            raise InspectionError(
                f"{label} does not contain exactly one reviewed host0 path"
            )
        data = b"".join(
            section.data for section in image.sections.values()
        ).lower()
        for forbidden in (b"ms0:", b"ef0:", b"flash0:", b"flash1:"):
            if forbidden in data:
                raise InspectionError(
                    f"{label} contains forbidden PSP storage path"
                )


def validate_io_calls(image, imports):
    text = image.sections[".text"].data
    words = struct.unpack(f"<{len(text) // 4}I", text)
    for library in imports:
        for nid, address in zip(library.nids, library.stub_addresses):
            jal = 0x0C000000 | ((address >> 2) & 0x03FFFFFF)
            if words.count(jal) != 1:
                raise InspectionError(
                    f"import NID 0x{nid:08X} call count is not one"
                )
    arguments = {
        0x24050A02: "open WRONLY|CREAT|EXCL flags",
        0x240601A4: "open mode 0644",
    }
    for word, description in arguments.items():
        if words.count(word) != 1:
            raise InspectionError(
                f"{description} instruction count is not one"
            )


def validate_sequences(elf_path, elf_image, prx_image):
    symbols = UTIL.function_symbols(elf_path)
    addresses = {}
    for name, words in EXPECTED_SYMBOLS.items():
        if name not in symbols:
            raise InspectionError(f"missing sequence symbol {name}")
        address, size = symbols[name]
        expected = struct.pack(f"<{len(words)}I", *words)
        if size != len(expected):
            raise InspectionError(f"{name} size mismatch")
        if elf_image.read_virtual(address, size) != expected:
            raise InspectionError(f"{name} ELF words differ")
        if prx_image.read_virtual(address, size) != expected:
            raise InspectionError(f"{name} PRX words differ")
        addresses[name] = f"0x{address:08X}"
    return addresses


def inspect_payload(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    required = {
        "schema": "psprecomp.cache-line-payload-manifest.v1",
        "probe_id": PROBE_ID,
        "payload_version": BUILD_ID.PAYLOAD_VERSION,
    }
    for key, expected in required.items():
        if manifest.get(key) != expected:
            raise InspectionError(f"manifest {key} mismatch")
    expected_hashes = {
        "prx_sha256": sha256_file(prx_path),
        "source_bundle_sha256": BUILD_ID.source_bundle_sha256(list(sources)),
        "sequence_words_sha256": BUILD_ID.sequence_words_sha256(),
        "trace_profile_sha256": sha256_file(profile_path),
    }
    for key, expected in expected_hashes.items():
        if manifest.get(key) != expected:
            raise InspectionError(f"manifest {key} mismatch")
    prx_bytes = prx_path.read_bytes()
    for label, digest in expected_hashes.items():
        if label == "prx_sha256":
            continue
        if prx_bytes.count(digest.encode("ascii")) != 1:
            raise InspectionError(f"PRX does not embed one {label}")

    elf_image = BASE.parse_elf(elf_path)
    prx_image = BASE.parse_elf(prx_path)
    validate_module(elf_image)
    validate_module(prx_image)
    elf_imports = inspect_imports(elf_image)
    prx_imports = inspect_imports(prx_image)
    if elf_imports != prx_imports:
        raise InspectionError("ELF and PRX imports differ")
    validate_instruction_surface(elf_image)
    validate_instruction_surface(prx_image)
    validate_storage(elf_path, elf_image, prx_path, prx_image)
    validate_io_calls(elf_image, elf_imports)
    validate_io_calls(prx_image, prx_imports)
    addresses = validate_sequences(elf_path, elf_image, prx_image)
    return {
        "schema": "psprecomp.cache-line-payload-inspection.v1",
        "probe_id": PROBE_ID,
        "review_status": "static_inspection_passed",
        "artifacts": {
            "elf_sha256": sha256_file(elf_path),
            "inspector_sha256": sha256_file(pathlib.Path(__file__)),
            "manifest_sha256": sha256_file(manifest_path),
            **expected_hashes,
        },
        "module": {
            "attributes": "0x1006",
            "name": "psprecomp_cache_line",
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
            "sequence_words_sha256":
                expected_hashes["sequence_words_sha256"],
            "cache_op_allowlist": sorted(
                f"0x{word:08X}"
                for words in EXPECTED_SYMBOLS.values()
                for word in words if (word >> 26) == 0x2F
            ),
            "forbidden": [
                "COP0", "LL", "SC", "MFIC", "MTIC", "SYSCALL", "BREAK",
                "any CACHE encoding outside cache_op_allowlist",
            ],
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
        result = inspect_payload(
            args.elf, args.prx, args.manifest, args.profile, args.sources
        )
        encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
        with args.output.open("x", encoding="utf-8", newline="\n") as stream:
            stream.write(encoded)
    except (InspectionError, BASE.InspectionError, OSError,
            json.JSONDecodeError) as error:
        parser.error(f"cache-line inspection failed: {error}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
