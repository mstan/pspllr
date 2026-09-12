#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, pathlib, struct, sys
HERE = pathlib.Path(__file__).resolve().parent
def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path); module = importlib.util.module_from_spec(spec); sys.modules[name] = module; spec.loader.exec_module(module); return module
BUILD = load("systimer2_poststore_build", HERE / "generate_build_id.py")
UTIL = load("systimer2_poststore_llsc", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE
OUTPUT_PATH = b"host0:/psprecomp_systimer2_poststore_read_v1.bin\0"
EXPECTED_MODULE = b"psprecomp_st2post"
class InspectionError(ValueError): pass

def words_for(elf_path, image):
    symbols = UTIL.function_symbols(elf_path)
    if "psprecomp_systimer2_poststore_read_leaf" not in symbols: raise InspectionError("missing systimer2 post-store leaf")
    address, size = symbols["psprecomp_systimer2_poststore_read_leaf"]
    if not size or size % 4: raise InspectionError("invalid systimer2 post-store leaf size")
    return address, tuple(struct.unpack("<%dI" % (size // 4), image.read_virtual(address, size)))

def decode_mem(word): return ((word >> 21) & 31, (word >> 16) & 31, word & 0xffff)
def validate_leaf_words(words):
    if words[:2] != (0x00807821, 0x40086000): raise InspectionError("leaf entry changed")
    if words.count(0x3C09BC50) != 1 or words.count(0x25290020) != 1: raise InspectionError("systimer2 base construction mismatch")
    if any((word >> 26) == 0x2F for word in words): raise InspectionError("CACHE operation forbidden")
    if any((word >> 26) in (0x30, 0x38) for word in words): raise InspectionError("LL/SC forbidden")
    loads = [decode_mem(word) for word in words if word >> 26 == 0x23]
    expected_loads = [(9,10,0), (9,10,8), (9,10,12), (9,10,0), (15,10,236), (9,11,0), (15,10,240), (9,11,8), (15,10,244), (9,11,12), (9,10,0)]
    if loads != expected_loads: raise InspectionError("leaf contains unapproved loads")
    stores = [decode_mem(word) for word in words if word >> 26 == 0x2B]
    timer_stores = [item for item in stores if item[0] == 9]
    if timer_stores != [(9,10,0), (9,10,8), (9,10,12), (9,10,0), (9,10,8), (9,10,12)]: raise InspectionError("systimer2 MMIO store sequence mismatch")
    if any(item[0] not in (9, 15) for item in stores): raise InspectionError("leaf store escapes record base")
    if len(timer_stores) != 6: raise InspectionError("systimer2 MMIO store count mismatch")
    cop0 = [word for word in words if (word >> 26) == 0x10]
    if any(((word >> 21) & 31) != 0 for word in cop0): raise InspectionError("CP0 write or unapproved COP0 operation")
    special3 = [word for word in words if (word >> 26) == 0x1C]
    if any(word != 0x70080024 for word in special3): raise InspectionError("interrupt-control write or unapproved SPECIAL3 operation")
    if words.count(0x40086000) != 2 or words.count(0x40086800) != 2 or words.count(0x70080024) != 2: raise InspectionError("raw state read count mismatch")
    if words[-2:] != (0x03E00008, 0): raise InspectionError("leaf return mismatch")

def sha256_file(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def validate_manifest(manifest_path, prx, profile, sources):
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION, "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES, "prx_sha256": sha256_file(prx), "source_bundle_sha256": BUILD.source_digest(sources, profile), "sequence_words_sha256": BUILD.sequence_words(), "trace_profile_sha256": sha256_file(profile)}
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
    return {"schema": "psprecomp.systimer2-poststore-read.static-inspection.v1", "review_status": "static_inspection_passed_not_executed", "probe_id": BUILD.PROBE_ID, "manifest": manifest, "critical_leaf": {"address": f"0x{address:08X}", "word_count": len(words), "sha256": hashlib.sha256(leaf).hexdigest()}, "safety": {"systimer2_base_address": f"0x{BUILD.READ_ADDRESS:08X}", "systimer2_mmio_store_count": 6, "systimer2_mmio_store_offsets": [0, 8, 12, 0, 8, 12], "mtc0_count": 0, "mtic_count": 0, "cache_count": 0, "ll_sc_count": 0}}
def main():
    parser = argparse.ArgumentParser(); parser.add_argument("--elf", type=pathlib.Path, required=True); parser.add_argument("--prx", type=pathlib.Path, required=True); parser.add_argument("--manifest", type=pathlib.Path, required=True); parser.add_argument("--profile", type=pathlib.Path, required=True); parser.add_argument("--output", type=pathlib.Path, required=True); parser.add_argument("sources", nargs="+"); args = parser.parse_args()
    try: args.output.write_bytes((json.dumps(inspect(args.elf, args.prx, args.manifest, args.profile, args.sources), indent=2, sort_keys=True) + "\n").encode("utf-8"))
    except (OSError, json.JSONDecodeError, InspectionError, RuntimeError) as error: print(f"systimer2 post-store inspection failed: {error}", file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())
