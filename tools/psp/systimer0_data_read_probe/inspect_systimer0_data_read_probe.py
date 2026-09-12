#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, pathlib, struct, sys
HERE = pathlib.Path(__file__).resolve().parent
def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path); module = importlib.util.module_from_spec(spec); sys.modules[name] = module; spec.loader.exec_module(module); return module
BUILD = load("systimer0_data_build", HERE / "generate_build_id.py")
UTIL = load("systimer0_data_llsc", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE
OUTPUT_PATH = b"host0:/psprecomp_systimer0_data_read_v1.bin\0"
EXPECTED_MODULE = b"psprecomp_st0read"
class InspectionError(ValueError): pass

def words_for(elf_path, image):
    symbols = UTIL.function_symbols(elf_path)
    if "psprecomp_systimer0_data_read_leaf" not in symbols: raise InspectionError("missing SYSTIMER0 data read leaf")
    address, size = symbols["psprecomp_systimer0_data_read_leaf"]
    if not size or size % 4: raise InspectionError("invalid SYSTIMER0 data read leaf size")
    return address, tuple(struct.unpack("<%dI" % (size // 4), image.read_virtual(address, size)))

def validate_leaf_words(words):
    if words[:2] != (0x00807821, 0x40086000): raise InspectionError("leaf entry changed")
    if words.count(0x3C09BC50) != 1: raise InspectionError("SYSTIMER0 data base construction mismatch")
    if any((word >> 26) == 0x2F for word in words): raise InspectionError("CACHE operation forbidden")
    if any((word >> 26) in (0x30, 0x38) for word in words): raise InspectionError("LL/SC forbidden")
    loads = [word for word in words if word >> 26 == 0x23]
    if loads != [0x8D2A0000] * 4: raise InspectionError("leaf contains unapproved loads or SYSTIMER0 data reads")
    stores = [word for word in words if word >> 26 == 0x2B]
    if any(((word >> 21) & 31) != 15 for word in stores): raise InspectionError("leaf store escapes record base")
    cop0 = [word for word in words if (word >> 26) == 0x10]
    if any(((word >> 21) & 31) != 0 for word in cop0): raise InspectionError("CP0 write or unapproved COP0 operation")
    special3 = [word for word in words if (word >> 26) == 0x1C]
    if any(word != 0x70080024 for word in special3): raise InspectionError("interrupt-control write or unapproved SPECIAL3 operation")
    if words.count(0x40084800) != 7 or words.count(0x40086000) != 2 or words.count(0x40086800) != 2: raise InspectionError("CP0 read count mismatch")
    if words.count(0x70080024) != 2: raise InspectionError("MFIC read count mismatch")
    short_start = words.index(0xADE800F4) + 1; short_end = short_start + BUILD.NOP_DELAY_SHORT
    if words[short_start:short_end] != (0,) * BUILD.NOP_DELAY_SHORT or words[short_end] != 0x40084800: raise InspectionError("64-NOP gap mismatch")
    long_start = words.index(0xADE80100) + 1; long_end = long_start + BUILD.NOP_DELAY_LONG
    if words[long_start:long_end] != (0,) * BUILD.NOP_DELAY_LONG or words[long_end] != 0x40084800: raise InspectionError("4096-NOP gap mismatch")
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
    return {"schema": "psprecomp.systimer0-data-read.static-inspection.v1", "review_status": "static_inspection_passed_not_executed", "probe_id": BUILD.PROBE_ID, "manifest": manifest, "critical_leaf": {"address": f"0x{address:08X}", "word_count": len(words), "sha256": hashlib.sha256(leaf).hexdigest()}, "safety": {"systimer0_data_read_address": f"0x{BUILD.READ_ADDRESS:08X}", "systimer0_data_load_count": 4, "systimer0_data_store_count": 0, "mtc0_count": 0, "mtic_count": 0, "nop_delays": [BUILD.NOP_DELAY_SHORT, BUILD.NOP_DELAY_LONG]}}
def main():
    parser = argparse.ArgumentParser(); parser.add_argument("--elf", type=pathlib.Path, required=True); parser.add_argument("--prx", type=pathlib.Path, required=True); parser.add_argument("--manifest", type=pathlib.Path, required=True); parser.add_argument("--profile", type=pathlib.Path, required=True); parser.add_argument("--output", type=pathlib.Path, required=True); parser.add_argument("sources", nargs="+"); args = parser.parse_args()
    try: args.output.write_bytes((json.dumps(inspect(args.elf, args.prx, args.manifest, args.profile, args.sources), indent=2, sort_keys=True) + "\n").encode("utf-8"))
    except (OSError, json.JSONDecodeError, InspectionError, RuntimeError) as error: print(f"SYSTIMER0 data-read inspection failed: {error}", file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())
