#!/usr/bin/env python3
"""Fail-closed post-link inspection for the cross-thread LL/SC probe."""

import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys
from typing import Dict, Sequence


HERE = pathlib.Path(__file__).resolve().parent
LOCAL_INSPECTOR_PATH = HERE.parent / "llsc_local" / "inspect_llsc_probe.py"


def load_module(name: str, path: pathlib.Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


LOCAL = load_module("psprecomp_llsc_local_inspector", LOCAL_INSPECTOR_PATH)
BASE = LOCAL.BASE
BUILD_ID = load_module(
    "psprecomp_llsc_xthread_build_id", HERE / "generate_build_id.py"
)

EXPECTED_IMPORTS = {
    "IoFileMgrForUser": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "ModuleMgrForUser": (0xD8B73127,),
    "ThreadManForUser": (
        0x278C0DF5,  # sceKernelWaitThreadEnd
        0xD6DA4BA1,  # sceKernelCreateSema
        0x28B6489C,  # sceKernelDeleteSema
        0x3F53E640,  # sceKernelSignalSema
        0x4E3A1105,  # sceKernelWaitSema
        0x446D8DE6,  # sceKernelCreateThread
        0x9FA03CD3,  # sceKernelDeleteThread
        0xF475845D,  # sceKernelStartThread
        0x616403BA,  # sceKernelTerminateThread
        0x293B45B8,  # sceKernelGetThreadId
        0x94AA61EE,  # sceKernelGetThreadCurrentPriority
        0x3B183E26,  # sceKernelGetThreadExitStatus
    ),
}
EXPECTED_IMPORT_FLAGS = {
    name: 0x4001 for name in EXPECTED_IMPORTS
}


class InspectionError(ValueError):
    """The payload violates its reviewed post-link contract."""


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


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


def validate_module(image) -> None:
    text = image.sections.get(".text")
    if text is None or not text.data:
        raise InspectionError("missing module text")
    if not text.address <= image.entry <= text.address + len(text.data) - 4:
        raise InspectionError("module entry is outside text")
    for name in (".init", ".fini", ".ctors", ".dtors"):
        section = image.sections.get(name)
        if section is not None and section.data:
            raise InspectionError(f"unexpected CRT section {name}")
    data = image.sections.get(".data")
    if data is not None and data.data:
        raise InspectionError("unexpected initialized writable data")
    BASE.inspect_lifecycle_exports(image)
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32:
        raise InspectionError("missing module info")
    attributes, version = struct.unpack_from("<HH", info.data)
    name = info.data[4:32].split(b"\0", 1)[0]
    if (attributes, version, name) != (
            0x0006, 0x0100, b"psprecomp_llsc_xthread"):
        raise InspectionError("module identity/attributes mismatch")


def words_for_symbol(elf_path: pathlib.Path, image, name: str):
    symbols = LOCAL.function_symbols(elf_path)
    if name not in symbols:
        raise InspectionError(f"missing function symbol {name}")
    address, size = symbols[name]
    if size == 0 or size % 4:
        raise InspectionError(f"invalid function size for {name}")
    data = image.read_virtual(address, size)
    return address, list(struct.unpack(f"<{size // 4}I", data))


def jump_target(pc: int, word: int) -> int:
    return ((pc + 4) & 0xF0000000) | ((word & 0x03FFFFFF) << 2)


def validate_sequence_windows(elf_path: pathlib.Path, image, imports):
    symbols = LOCAL.function_symbols(elf_path)
    get_tid_stub = None
    for imported in imports:
        if imported.library == "ThreadManForUser":
            for nid, address in zip(imported.nids, imported.stub_addresses):
                if nid == 0x293B45B8:
                    get_tid_stub = address
    if get_tid_stub is None:
        raise InspectionError("GetThreadId import stub is absent")
    if "cross_thread_handoff" not in symbols:
        raise InspectionError("cross_thread_handoff symbol is absent")
    helper_address = symbols["cross_thread_handoff"][0]
    addresses: Dict[str, str] = {}
    for name in (
            "llsc_direct_baseline", "llsc_syscall_only",
            "llsc_cross_handoff"):
        address, words = words_for_symbol(elf_path, image, name)
        ll_indexes = [i for i, word in enumerate(words)
                      if word >> 26 == 0x30]
        sc_indexes = [i for i, word in enumerate(words)
                      if word >> 26 == 0x38]
        if len(ll_indexes) != 1 or len(sc_indexes) != 1:
            raise InspectionError(f"{name} must contain exactly one LL/SC")
        ll_index, sc_index = ll_indexes[0], sc_indexes[0]
        if ll_index >= sc_index:
            raise InspectionError(f"{name} has reversed LL/SC")
        if words[ll_index] != (0xC0A80000 if name ==
                              "llsc_direct_baseline" else 0xC2280000):
            raise InspectionError(f"{name} LL word drift")
        expected_sc = (0xE0A70000 if name == "llsc_direct_baseline"
                       else (0xE2320000 if name == "llsc_syscall_only"
                             else 0xE2330000))
        if words[sc_index] != expected_sc:
            raise InspectionError(f"{name} SC word drift")
        window = words[ll_index + 1:sc_index]
        if name == "llsc_direct_baseline":
            if window:
                raise InspectionError("direct baseline LL/SC window drift")
        elif name == "llsc_syscall_only":
            if len(window) != 4 or window[0] != 0xAE080000 or \
                    window[2] != 0 or window[3] != 0xAE020010 or \
                    window[1] >> 26 != 3:
                raise InspectionError("syscall-only LL/SC window drift")
            pc = address + (ll_index + 2) * 4
            if jump_target(pc, window[1]) != get_tid_stub:
                raise InspectionError("syscall-only call target drift")
        else:
            if len(window) != 6 or window[0] != 0xAE080000 or \
                    window[1] != 0x02002025 or \
                    window[2] != 0x02402825 or \
                    window[4] != 0 or window[5] != 0xAE020010 or \
                    window[3] >> 26 != 3:
                raise InspectionError("cross-handoff LL/SC window drift")
            pc = address + (ll_index + 4) * 4
            if jump_target(pc, window[3]) != helper_address:
                raise InspectionError("cross-handoff call target drift")
            readback = tuple(words[sc_index + 1:sc_index + 12])
            expected_readback = (
                0xAE130004, 0x8E290000, 0xAE090008, 0x240A0004,
                0x164A0004, 0x00000000, 0x8E291000, 0x10000002,
                0x00000000, 0x8E290004, 0xAE09000C,
            )
            if readback != expected_readback:
                raise InspectionError(
                    "cross-handoff near/far readback window drift"
                )
        # All frame creation and argument stack loads must precede LL.
        for word in window:
            opcode = word >> 26
            if opcode in (2, 4, 5, 6, 7):
                raise InspectionError(f"branch in {name} LL/SC window")
            if opcode in (0x23, 0x2B) and ((word >> 21) & 31) == 29:
                raise InspectionError(f"stack access in {name} LL/SC window")
        addresses[name] = f"0x{address:08X}"
    return addresses


def validate_surface(image) -> None:
    text = image.sections[".text"].data
    if len(text) % 4:
        raise InspectionError("text is not word aligned")
    words = struct.unpack(f"<{len(text) // 4}I", text)
    ll_count = sum(word >> 26 == 0x30 for word in words)
    sc_count = sum(word >> 26 == 0x38 for word in words)
    if (ll_count, sc_count) != (3, 3):
        raise InspectionError(f"unexpected LL/SC count {ll_count}/{sc_count}")
    for index, word in enumerate(words):
        opcode = word >> 26
        if opcode == 0x10 or opcode == 0x2F or (
                opcode == 0 and (word & 0x3F) in (0x0C, 0x0D)):
            raise InspectionError(
                f"forbidden COP0/CACHE/SYSCALL/BREAK at word {index}"
            )


def validate_worker_actions(elf_path: pathlib.Path, elf_image, prx_image):
    addresses = {}
    for name, expected_words in BUILD_ID.WORKER_ACTION_WORDS.items():
        address, words = words_for_symbol(elf_path, elf_image, name)
        if tuple(words) != expected_words:
            raise InspectionError(f"{name} ELF instruction words drift")
        size = len(expected_words) * 4
        expected = struct.pack(f"<{len(expected_words)}I", *expected_words)
        if prx_image.read_virtual(address, size) != expected:
            raise InspectionError(f"{name} PRX instruction words drift")
        addresses[name] = f"0x{address:08X}"
    return addresses


def validate_import_calls(image, imports):
    text = image.sections[".text"].data
    words = struct.unpack(f"<{len(text) // 4}I", text)
    call_counts = {}
    for imported in imports:
        for nid, address in zip(imported.nids, imported.stub_addresses):
            jal = 0x0C000000 | ((address >> 2) & 0x03FFFFFF)
            count = words.count(jal)
            if count < 1:
                raise InspectionError(
                    f"import NID 0x{nid:08X} has no static call")
            if imported.library in ("IoFileMgrForUser",
                                    "ModuleMgrForUser") and count != 1:
                raise InspectionError(
                    f"singleton import NID 0x{nid:08X} call count {count}")
            call_counts[f"0x{nid:08X}"] = count
    required_words = {
        0x24050A02: "open WRONLY|CREAT|EXCL flags",
        0x240601A4: "open 0644 mode",
        0x240627BC: "10172-byte single write size",
    }
    for word, label in required_words.items():
        if words.count(word) != 1:
            raise InspectionError(f"{label} instruction count drift")
    return call_counts


def validate_storage(elf_path: pathlib.Path, elf_image,
                     prx_path: pathlib.Path, prx_image) -> None:
    objects = LOCAL.object_symbols(elf_path)
    for name, size in (
            ("record", 10172), ("test_memory", 8192), ("command", 32)):
        if name not in objects or objects[name][1] != size:
            raise InspectionError(f"{name} missing or size drifted")
    if objects["test_memory"][0] % 4096:
        raise InspectionError("test_memory is not page aligned")
    output = b"host0:/psprecomp_llsc_xthread_v1.bin\0"
    for label, path, image in (
            ("ELF", elf_path, elf_image),
            ("PRX", prx_path, prx_image)):
        if path.read_bytes().count(output) != 1:
            raise InspectionError(f"{label} host0 path count drift")
        sections = b"".join(item.data
                            for item in image.sections.values()).lower()
        if any(value in sections for value in (
                b"ms0:", b"ef0:", b"flash0:", b"flash1:")):
            raise InspectionError(f"{label} contains PSP storage path")


def inspect_payload(elf_path: pathlib.Path, prx_path: pathlib.Path,
                    manifest_path: pathlib.Path, profile_path: pathlib.Path,
                    sources: Sequence[pathlib.Path]):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    required = {
        "schema": "psprecomp.llsc-cross-thread-payload-manifest.v1",
        "probe_id": BUILD_ID.PROBE_ID,
        "payload_version": BUILD_ID.PAYLOAD_VERSION,
    }
    if any(manifest.get(key) != value for key, value in required.items()):
        raise InspectionError("manifest identity mismatch")
    expected_hashes = {
        "prx_sha256": sha256_file(prx_path),
        "source_bundle_sha256":
            BUILD_ID.source_bundle_sha256(list(sources)),
        "sequence_contract_sha256":
            BUILD_ID.sequence_contract_sha256(),
        "trace_profile_sha256": sha256_file(profile_path),
    }
    if any(manifest.get(key) != value
           for key, value in expected_hashes.items()):
        raise InspectionError("manifest artifact hash mismatch")
    prx_bytes = prx_path.read_bytes()
    for key in (
            "source_bundle_sha256", "sequence_contract_sha256",
            "trace_profile_sha256"):
        if prx_bytes.count(expected_hashes[key].encode("ascii")) != 1:
            raise InspectionError(f"embedded {key} count drift")
    elf_image = BASE.parse_elf(elf_path)
    prx_image = BASE.parse_elf(prx_path)
    validate_module(elf_image)
    validate_module(prx_image)
    elf_imports = inspect_imports(elf_image)
    prx_imports = inspect_imports(prx_image)
    if elf_imports != prx_imports:
        raise InspectionError("ELF/PRX imports differ")
    validate_surface(elf_image)
    validate_surface(prx_image)
    validate_storage(elf_path, elf_image, prx_path, prx_image)
    addresses = validate_sequence_windows(elf_path, elf_image, elf_imports)
    validate_sequence_windows(elf_path, prx_image, prx_imports)
    worker_addresses = validate_worker_actions(
        elf_path, elf_image, prx_image)
    call_counts = validate_import_calls(elf_image, elf_imports)
    validate_import_calls(prx_image, prx_imports)
    return {
        "schema": "psprecomp.llsc-cross-thread-payload-inspection.v1",
        "probe_id": BUILD_ID.PROBE_ID,
        "review_status": "static_inspection_passed",
        "artifacts": {
            "elf_sha256": sha256_file(elf_path),
            "inspector_sha256": sha256_file(pathlib.Path(__file__)),
            "manifest_sha256": sha256_file(manifest_path),
            **expected_hashes,
        },
        "module": {
            "name": "psprecomp_llsc_xthread",
            "attributes": "0x0006",
            "output": "exclusive host0 binary record",
        },
        "imports": [
            {"library": item.library,
             "nids": [f"0x{nid:08X}" for nid in item.nids]}
            for item in prx_imports
        ],
        "instruction_policy": {
            "exact_ll_sc_windows": addresses,
            "exact_worker_actions": worker_addresses,
            "sequence_contract_sha256":
                expected_hashes["sequence_contract_sha256"],
            "forbidden": ["COP0", "CACHE", "SYSCALL", "BREAK"],
            "import_call_counts": call_counts,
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
        encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.output is None:
            sys.stdout.write(encoded)
        else:
            with args.output.open("x", encoding="utf-8", newline="\n") as out:
                out.write(encoded)
    except (InspectionError, BASE.InspectionError, OSError,
            json.JSONDecodeError) as error:
        parser.error(f"cross-thread LL/SC inspection failed: {error}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
