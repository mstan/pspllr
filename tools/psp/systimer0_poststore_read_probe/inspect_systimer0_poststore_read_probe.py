#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, pathlib, struct, sys
HERE = pathlib.Path(__file__).resolve().parent
def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path); module = importlib.util.module_from_spec(spec); sys.modules[name] = module; spec.loader.exec_module(module); return module
BUILD = load("systimer0_poststore_build", HERE / "generate_build_id.py")
UTIL = load("systimer0_poststore_llsc", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE
OUTPUT_PATH = b"host0:/psprecomp_systimer0_poststore_read_v1.bin\0"
EXPECTED_MODULE = b"psprecomp_st0post"
class InspectionError(ValueError): pass
def words_for(elf_path, image):
    symbols = UTIL.function_symbols(elf_path)
    if "psprecomp_systimer0_poststore_read_leaf" not in symbols: raise InspectionError("missing SYSTIMER0 post-store leaf")
    address, size = symbols["psprecomp_systimer0_poststore_read_leaf"]
    if not size or size % 4: raise InspectionError("invalid SYSTIMER0 post-store leaf size")
    return address, tuple(struct.unpack("<%dI" % (size // 4), image.read_virtual(address, size)))
def validate_leaf_words(words):
    if words[:2] != (0x00807821, 0x40086000): raise InspectionError("leaf entry changed")
    if words.count(0x3C09BC50) != 1 or words.count(0x3C0B8000) != 1 or words.count(0x240AFFFF) != 1: raise InspectionError("firmware store value construction mismatch")
    if any((word >> 26) == 0x2f for word in words): raise InspectionError("CACHE operation forbidden")
    if any((word >> 26) in (0x30, 0x38) for word in words): raise InspectionError("LL/SC forbidden")
    loads = [word for word in words if word >> 26 == 0x23]
    expected_loads = [0x8D2C0000, 0x8D2D0008, 0x8D2E000C, 0x8D2A0000, 0x8D2A0000, 0x8D2A0008, 0x8D2A000C, 0x8D2A0000, 0x8D2A0008, 0x8D2A000C]
    if loads != expected_loads: raise InspectionError("unapproved SYSTIMER0 loads")
    stores = [word for word in words if word >> 26 == 0x2b]
    record_stores = [0xADE800E0, 0xADE800E4, 0xADE800E8, 0xADEC00EC, 0xADED00F0, 0xADEE00F4, 0xADEB00F8, 0xADEA00FC, 0xADEA0100, 0xADEA0104, 0xADEC0108, 0xADEA010C, 0xADED0110, 0xADEA0114, 0xADEE0118, 0xADEA011C, 0xADEA0120, 0xADEA0124, 0xADEA0128, 0xADE8012C, 0xADE80130, 0xADE80134, 0xADE800D8]
    mmio_stores = [0xAD2B0000, 0xAD2A0008, 0xAD2A000C, 0xAD2C0000, 0xAD2D0008, 0xAD2E000C]
    if stores != record_stores[:9] + mmio_stores[:3] + record_stores[9:10] + mmio_stores[3:4] + record_stores[10:12] + mmio_stores[4:5] + record_stores[12:14] + mmio_stores[5:] + record_stores[14:]: raise InspectionError("store whitelist or firmware/restore store order mismatch")
    if any(((word >> 21) & 31) not in (9, 15) for word in stores): raise InspectionError("store escapes SYSTIMER0 or record base")
    cop0 = [word for word in words if (word >> 26) == 0x10]
    if any(((word >> 21) & 31) != 0 for word in cop0): raise InspectionError("CP0 write or unapproved COP0 operation")
    if words.count(0x40086000) != 2 or words.count(0x40086800) != 2: raise InspectionError("Status/Cause capture mismatch")
    special3 = [word for word in words if (word >> 26) == 0x1c]
    if any(word != 0x70080024 for word in special3) or words.count(0x70080024) != 2: raise InspectionError("interrupt-control write or latch capture mismatch")
    if any((word >> 26) in (0x02, 0x03) for word in words) or any((word & 0xfc00003f) == 0x00000008 and word != 0x03e00008 for word in words): raise InspectionError("unexpected control transfer")
    if words[-2:] != (0x03E00008, 0): raise InspectionError("leaf return mismatch")
def sha256_file(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def validate_manifest(manifest_path, prx, profile, sources):
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION, "base_address": BUILD.BASE_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES, "prx_sha256": sha256_file(prx), "source_bundle_sha256": BUILD.source_digest(sources, profile), "sequence_words_sha256": BUILD.sequence_words(), "trace_profile_sha256": sha256_file(profile)}
    for key, value in expected.items():
        if data.get(key) != value: raise InspectionError(f"manifest {key} mismatch")
    return data
def validate_image(image):
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32 or info.data[4:32].split(b"\0", 1)[0] != EXPECTED_MODULE: raise InspectionError("module identity mismatch")
    blob = b"".join(section.data for section in image.sections.values())
    if blob.count(OUTPUT_PATH) != 1: raise InspectionError("exclusive host0 output path mismatch")
    if any(forbidden in blob.lower() for forbidden in (b"ms0:", b"ef0:", b"flash0:", b"flash1:")): raise InspectionError("forbidden output storage path")
def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest = validate_manifest(manifest_path, prx_path, profile_path, sources); elf, prx = BASE.parse_elf(elf_path), BASE.parse_elf(prx_path)
    validate_image(elf); validate_image(prx); address, words = words_for(elf_path, elf); paddress, pwords = words_for(elf_path, prx)
    validate_leaf_words(words); validate_leaf_words(pwords)
    if (address, words) != (paddress, pwords): raise InspectionError("ELF/PRX leaf identity differs")
    leaf = b"".join(word.to_bytes(4, "little") for word in words)
    return {"schema": "psprecomp.systimer0-poststore-read.static-inspection.v1", "review_status": "static_inspection_passed_not_executed", "probe_id": BUILD.PROBE_ID, "manifest": manifest, "critical_leaf": {"address": f"0x{address:08X}", "word_count": len(words), "sha256": hashlib.sha256(leaf).hexdigest()}, "safety": {"systimer0_base_address": f"0x{BUILD.BASE_ADDRESS:08X}", "firmware_store_words": ["0x80000000@+0", "0xffffffff@+8", "0xffffffff@+c"], "systimer0_store_count": 6, "systimer0_load_count": 10, "record_store_count": 23, "mtc0_count": 0, "mtic_count": 0}}
def main():
    parser = argparse.ArgumentParser(); parser.add_argument("--elf", type=pathlib.Path, required=True); parser.add_argument("--prx", type=pathlib.Path, required=True); parser.add_argument("--manifest", type=pathlib.Path, required=True); parser.add_argument("--profile", type=pathlib.Path, required=True); parser.add_argument("--output", type=pathlib.Path, required=True); parser.add_argument("sources", nargs="+"); args = parser.parse_args()
    try: args.output.write_text(json.dumps(inspect(args.elf, args.prx, args.manifest, args.profile, args.sources), indent=2, sort_keys=True) + "\n", encoding="utf-8")
    except (OSError, json.JSONDecodeError, InspectionError, RuntimeError) as error: print(f"SYSTIMER0 post-store inspection failed: {error}", file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())
