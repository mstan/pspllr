#!/usr/bin/env python3
import argparse
import hashlib
import importlib.util
import json
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path); module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module; spec.loader.exec_module(module); return module
BASE = load("metadata", HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py")
BUILD = load("build", HERE / "generate_build_id.py")
UTIL = load("elf_symbols", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")

EXPECTED_IMPORTS = {
    "IoFileMgrForKernel": (0x810C4BC3, 0x109F50BC, 0x42EC03AC),
    "ModuleMgrForUser": (0xD8B73127,),
    "SysTimerForKernel": (0x893DEC1A, 0x93B952D1, 0xEEE11CA5, 0x4BC8C61C, 0x973104D0),
}
EXPECTED_FLAGS = {"IoFileMgrForKernel": 0x0001, "ModuleMgrForUser": 0x4001,
                  "SysTimerForKernel": 0x0001}
LEGACY_SYSTIMER_NIDS = {0xC99073E3, 0xC105CF38, 0x975D8E84, 0xA95143E2, 0x4A01F9D3}
OUTPUT_PATH = b"host0:/psprecomp_systimer1_delivery_v1.bin\0"
EXPECTED_MODULE = b"psprecomp_stimer"
CALLBACK_CONTEXT_WORDS = (
    0x40086000, 0xAC880000, 0x40086800, 0xAC880004,
    0x70080024, 0xAC880008, 0x03E00008, 0x00000000,
)
class InspectionError(ValueError): pass

def sha256(path): return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()

def inspect_imports(image):
    old_imports, old_flags = BASE.EXPECTED_IMPORTS, BASE.EXPECTED_IMPORT_FLAGS
    try:
        BASE.EXPECTED_IMPORTS, BASE.EXPECTED_IMPORT_FLAGS = EXPECTED_IMPORTS, EXPECTED_FLAGS
        imports = BASE.inspect_imports(image); BASE.validate_imports(imports)
    except BASE.InspectionError as error:
        raise InspectionError(str(error)) from error
    finally:
        BASE.EXPECTED_IMPORTS, BASE.EXPECTED_IMPORT_FLAGS = old_imports, old_flags
    nids = {nid for item in imports for nid in item.nids}
    if nids & LEGACY_SYSTIMER_NIDS: raise InspectionError("legacy SysTimer NID survived remapping")
    return imports

def validate_image(image):
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32 or info.data[4:32].split(b"\0",1)[0] != EXPECTED_MODULE:
        raise InspectionError("module identity mismatch")
    blob = b"".join(section.data for section in image.sections.values())
    if blob.count(OUTPUT_PATH) != 1: raise InspectionError("exclusive host0 output path mismatch")
    if any(value in blob.lower() for value in (b"ms0:", b"ef0:", b"flash0:", b"flash1:")):
        raise InspectionError("forbidden output storage path")
    text = image.sections.get(".text")
    if text is None or len(text.data) % 4: raise InspectionError("invalid payload text")

def validate_instruction_surface(image, callback_address, callback_size):
    text = image.sections.get(".text")
    if text is None or len(text.data) % 4: raise InspectionError("invalid payload text")
    words = tuple(struct.unpack(f"<{len(text.data) // 4}I", text.data))
    for offset, word in enumerate(words):
        address = text.address + offset * 4
        in_callback = callback_address <= address < callback_address + callback_size
        opcode = word >> 26
        function = word & 0x3f
        if opcode == 0x10:
            if not in_callback:
                raise InspectionError(f"unreviewed COP0 instruction at .text+0x{offset * 4:x}")
            if word not in (0x40086000, 0x40086800):
                raise InspectionError(f"unapproved COP0 instruction at .text+0x{offset * 4:x}")
            if ((word >> 21) & 0x1f) != 0:
                raise InspectionError(f"COP0 write at .text+0x{offset * 4:x}")
        if opcode == 0x1c:
            if not in_callback:
                raise InspectionError(f"unreviewed SPECIAL3 instruction at .text+0x{offset * 4:x}")
            if word != 0x70080024:
                raise InspectionError(f"unapproved SPECIAL3 instruction at .text+0x{offset * 4:x}")
        if opcode == 0x2f: raise InspectionError(f"CACHE instruction at .text+0x{offset * 4:x}")
        if opcode in (0x30, 0x38): raise InspectionError(f"LL/SC instruction at .text+0x{offset * 4:x}")
        if opcode == 0 and function in (0x0c, 0x0d):
            raise InspectionError(f"SYSCALL/BREAK instruction at .text+0x{offset * 4:x}")
        if opcode == 0x10 and function in (0x18, 0x10):
            raise InspectionError(f"ERET/TLB-form COP0 instruction at .text+0x{offset * 4:x}")
        if opcode == 0x0f and (word & 0xffff) >> 8 == 0xbc:
            raise InspectionError(f"raw BCxx MMIO base construction at .text+0x{offset * 4:x}")

def validate_symbols(elf_path, image, label):
    objects = UTIL.object_symbols(elf_path)
    if objects.get("record", (None, None))[1] != BUILD.RECORD_SIZE_BYTES:
        raise InspectionError(f"{label} record object size mismatch")
    functions = UTIL.function_symbols(elf_path)
    if "psprecomp_capture_callback_context" not in functions:
        raise InspectionError(f"{label} missing callback context symbol")
    address, size = functions["psprecomp_capture_callback_context"]
    if size != len(CALLBACK_CONTEXT_WORDS) * 4:
        raise InspectionError(f"{label} callback context size mismatch")
    actual = struct.unpack(f"<{len(CALLBACK_CONTEXT_WORDS)}I", image.read_virtual(address, size))
    if actual != CALLBACK_CONTEXT_WORDS:
        raise InspectionError(f"{label} callback context instruction tuple mismatch")
    validate_instruction_surface(image, address, size)

def validate_io_calls(image, imports):
    text = image.sections[".text"].data
    words = struct.unpack(f"<{len(text) // 4}I", text)
    expected_counts = {
        0x810C4BC3: 2,  # sceIoClose, including the short-write error path
        0x109F50BC: 1,  # sceIoOpen
        0x42EC03AC: 1,  # sceIoWrite
        0xD8B73127: 1,  # sceKernelGetModuleIdByAddress
        0x893DEC1A: 1,  # sceSTimerAlloc
        0x93B952D1: 1,  # sceSTimerFree
        0xEEE11CA5: 2,  # sceSTimerSetHandler setup + cleanup
        0x4BC8C61C: 1,  # sceSTimerStartCount
        0x973104D0: 1,  # sceSTimerStopCount
    }
    seen = {}
    for item in imports:
        for nid, address in zip(item.nids, item.stub_addresses):
            jal_word = 0x0C000000 | ((address >> 2) & 0x03FFFFFF)
            seen[nid] = words.count(jal_word)
    for nid, expected in expected_counts.items():
        if seen.get(nid) != expected:
            raise InspectionError(f"import NID 0x{nid:08X} call count is {seen.get(nid)}, expected {expected}")

def validate_manifest(path, prx, profile, sources):
    manifest = json.loads(path.read_text(encoding="utf-8")); expected = {
        "schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION,
        "record_size_bytes": BUILD.RECORD_SIZE_BYTES, "prx_sha256": sha256(prx),
        "source_bundle_sha256": BUILD.source_digest(sources, profile),
        "import_map_sha256": sha256(HERE / "systimer_660.nidmap"),
        "trace_profile_sha256": sha256(profile)}
    for key, value in expected.items():
        if manifest.get(key) != value: raise InspectionError(f"manifest {key} mismatch")
    return manifest

def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest = validate_manifest(manifest_path, prx_path, profile_path, sources)
    try: elf, prx = BASE.parse_elf(elf_path), BASE.parse_elf(prx_path)
    except BASE.InspectionError as error: raise InspectionError(str(error)) from error
    validate_image(elf); validate_image(prx); validate_symbols(elf_path, elf, "ELF"); validate_symbols(elf_path, prx, "PRX")
    elf_imports, prx_imports = inspect_imports(elf), inspect_imports(prx)
    if elf_imports != prx_imports: raise InspectionError("ELF and PRX import tables differ")
    validate_io_calls(elf, elf_imports); validate_io_calls(prx, prx_imports)
    return {"schema": "psprecomp.systimer-delivery.static-inspection.v1",
            "review_status": "static_inspection_passed_not_executed", "probe_id": BUILD.PROBE_ID,
            "manifest": manifest,
            "safety": {"direct_timer_or_intc_mmio": False, "mtc0_or_mtic": False,
                       "read_only_callback_context": ["Status", "Cause", "interrupt_latch"],
                       "cache": False, "ll_sc": False, "exclusive_output": OUTPUT_PATH[:-1].decode("ascii"),
                       "cleanup_order": ["clear_handler", "stop", "free"]},
            "callback_context": {"exact_words": [f"0x{word:08X}" for word in CALLBACK_CONTEXT_WORDS],
                                 "observation_limit": "Cause is read inside the callback and may be after firmware acknowledgement"},
            "imports": [{"library": item.library, "nids": [f"0x{nid:08X}" for nid in item.nids]}
                        for item in prx_imports]}

def main():
    parser = argparse.ArgumentParser(); parser.add_argument("--elf", type=pathlib.Path, required=True); parser.add_argument("--prx", type=pathlib.Path, required=True); parser.add_argument("--manifest", type=pathlib.Path, required=True); parser.add_argument("--profile", type=pathlib.Path, required=True); parser.add_argument("--output", type=pathlib.Path, required=True); parser.add_argument("sources", nargs="+", type=pathlib.Path); args=parser.parse_args()
    try: args.output.write_text(json.dumps(inspect(args.elf,args.prx,args.manifest,args.profile,args.sources),indent=2,sort_keys=True)+"\n",encoding="utf-8",newline="\n")
    except (OSError,json.JSONDecodeError,InspectionError,RuntimeError) as error:
        print(f"SYSTIMER delivery inspection failed: {error}", file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())
