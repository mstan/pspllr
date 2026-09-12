#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, pathlib, struct, sys
HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent

def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path); module = importlib.util.module_from_spec(spec); sys.modules[name] = module; spec.loader.exec_module(module); return module
BUILD = load("systemtime_build", HERE / "generate_build_id.py")
UTIL = load("systemtime_llsc", HERE.parent / "llsc_local" / "inspect_llsc_probe.py")
BASE = UTIL.BASE
OUTPUT_PATH = BUILD.OUTPUT_PATH.encode("ascii") + b"\0"
EXPECTED_MODULE = b"psprecomp_strate"
class InspectionError(ValueError): pass

def words_for(elf_path, image, symbol):
    symbols = UTIL.function_symbols(elf_path)
    if symbol not in symbols: raise InspectionError(f"missing {symbol}")
    address, size = symbols[symbol]
    if not size or size % 4: raise InspectionError(f"invalid {symbol} size")
    return address, tuple(struct.unpack("<%dI" % (size // 4), image.read_virtual(address, size)))

def forbid_words(words, allow_mfic=True):
    for word in words:
        op = word >> 26
        rs = (word >> 21) & 31
        if op == 0x10 and rs != 0:
            raise InspectionError("unapproved COP0 write/control operation")
        if op == 0x1C and (word & 63) == 0x26:
            raise InspectionError("MTIC interrupt latch write forbidden")
        if op == 0x2F:
            raise InspectionError("CACHE operation forbidden")
        if op in (0x30, 0x38):
            raise InspectionError("LL/SC forbidden")
        if not allow_mfic and word == 0x70080024:
            raise InspectionError("interrupt latch read unexpected")

def validate_sample_words(words):
    expected = (0x00807821, 0x3C09BC60, 0x40084800, 0xADE80000, 0x8D2A0000,
                0xADEA0004, 0x40084800, 0xADE80008, 0x40086000, 0xADE8000C,
                0x40086800, 0xADE80010, 0x70080024, 0xADE80014, 0x03E00008, 0)
    if words != expected: raise InspectionError("direct sample leaf changed")
    loads = [word for word in words if word >> 26 == 0x23]
    if loads != [0x8D2A0000]: raise InspectionError("direct sample load sequence mismatch")
    stores = [word for word in words if word >> 26 == 0x2B]
    if any(((word >> 21) & 31) != 15 for word in stores): raise InspectionError("sample store escapes sample base")
    forbid_words(words)

def validate_busy_words(words):
    if any(word == 0x3C09BC60 for word in words): raise InspectionError("busy loop must not construct SystemTime base")
    if any((word >> 26) in (0x23, 0x2B) for word in words): raise InspectionError("busy loop must not load or store")
    forbid_words(words, allow_mfic=False)
    if words[-2:] != (0x03E00008, 0): raise InspectionError("busy loop return mismatch")

def sha256_file(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def validate_manifest(manifest_path, prx, profile, sources):
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION,
                "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
                "interval_kind_count": BUILD.INTERVAL_KIND_COUNT, "interval_repeat_count": BUILD.INTERVAL_REPEAT_COUNT,
                "interval_row_count": BUILD.INTERVAL_ROW_COUNT, "busy_iterations": list(BUILD.BUSY_ITERATIONS),
                "delay_microseconds": list(BUILD.DELAY_MICROSECONDS), "output_path": BUILD.OUTPUT_PATH,
                "prx_sha256": sha256_file(prx), "source_bundle_sha256": BUILD.source_digest(sources, profile),
                "sequence_words_sha256": BUILD.sequence_words(), "trace_profile_sha256": sha256_file(profile)}
    for key, value in expected.items():
        if data.get(key) != value: raise InspectionError(f"manifest {key} mismatch")
    return data

def image_blob(image): return b"".join(section.data for section in image.sections.values())
def text_words(image):
    words = []
    for name, section in image.sections.items():
        if name.startswith(".text"):
            data = section.data[:len(section.data) - (len(section.data) % 4)]
            words.extend(struct.unpack("<%dI" % (len(data)//4), data))
    return tuple(words)

def validate_image(path, image, sample_words, busy_words):
    info = image.sections.get(".rodata.sceModuleInfo")
    if info is None or len(info.data) < 32 or info.data[4:32].split(b"\0",1)[0] != EXPECTED_MODULE: raise InspectionError("module identity mismatch")
    blob = image_blob(image)
    if blob.count(OUTPUT_PATH) != 1: raise InspectionError("exclusive v2 host0 output path mismatch")
    if b"psprecomp_systemtime_read_v1.bin" in blob: raise InspectionError("old v1 output path still present")
    for forbidden in (b"ms0:", b"ef0:", b"flash0:", b"flash1:"):
        if forbidden in blob.lower(): raise InspectionError("forbidden output storage path")
    tw = text_words(image)
    if tw.count(0x3C09BC60) != 1: raise InspectionError("SystemTime base construction count mismatch")
    forbid_words(tw)
    sample_hash = hashlib.sha256(b"".join(w.to_bytes(4,"little") for w in sample_words)).hexdigest()
    busy_hash = hashlib.sha256(b"".join(w.to_bytes(4,"little") for w in busy_words)).hexdigest()
    return sample_hash, busy_hash

def inspect(elf_path, prx_path, manifest_path, profile_path, sources):
    manifest = validate_manifest(manifest_path, prx_path, profile_path, sources)
    if manifest.get("elf_sha256") != sha256_file(elf_path):
        raise InspectionError("manifest ELF identity mismatch")
    elf, prx = BASE.parse_elf(elf_path), BASE.parse_elf(prx_path)
    sample_addr, sample_words = words_for(elf_path, elf, "psprecomp_systemtime_direct_sample")
    psample_addr, psample_words = words_for(elf_path, prx, "psprecomp_systemtime_direct_sample")
    busy_addr, busy_words = words_for(elf_path, elf, "psprecomp_systemtime_busy_loop")
    pbusy_addr, pbusy_words = words_for(elf_path, prx, "psprecomp_systemtime_busy_loop")
    validate_sample_words(sample_words); validate_sample_words(psample_words)
    validate_busy_words(busy_words); validate_busy_words(pbusy_words)
    if (sample_addr, sample_words, busy_addr, busy_words) != (psample_addr, psample_words, pbusy_addr, pbusy_words):
        raise InspectionError("ELF/PRX helper identity differs")
    sample_hash, busy_hash = validate_image(elf_path, elf, sample_words, busy_words)
    psample_hash, pbusy_hash = validate_image(prx_path, prx, psample_words, pbusy_words)
    if (sample_hash, busy_hash) != (psample_hash, pbusy_hash): raise InspectionError("ELF/PRX helper hashes differ")
    return {"schema": "psprecomp.systemtime-read.static-inspection.v2", "review_status": "static_inspection_passed_not_executed",
            "probe_id": BUILD.PROBE_ID, "manifest": manifest,
            "critical_helpers": {"direct_sample": {"address": f"0x{sample_addr:08X}", "word_count": len(sample_words), "sha256": sample_hash},
                                 "busy_loop": {"address": f"0x{busy_addr:08X}", "word_count": len(busy_words), "sha256": busy_hash}},
            "safety": {"systemtime_read_address": f"0x{BUILD.READ_ADDRESS:08X}", "systemtime_load_count": 1,
                       "systemtime_store_count": 0, "mtc0_count": 0, "mtic_count": 0, "cache_count": 0,
                       "llsc_count": 0, "output_path": BUILD.OUTPUT_PATH,
                       "rows": BUILD.INTERVAL_ROW_COUNT, "delay_microseconds": list(BUILD.DELAY_MICROSECONDS),
                       "busy_iterations": list(BUILD.BUSY_ITERATIONS)}}

def main():
    parser=argparse.ArgumentParser(); parser.add_argument("--elf",type=pathlib.Path,required=True); parser.add_argument("--prx",type=pathlib.Path,required=True); parser.add_argument("--manifest",type=pathlib.Path,required=True); parser.add_argument("--profile",type=pathlib.Path,required=True); parser.add_argument("--output",type=pathlib.Path,required=True); parser.add_argument("sources",nargs="+"); args=parser.parse_args()
    try: args.output.write_bytes((json.dumps(inspect(args.elf,args.prx,args.manifest,args.profile,args.sources),indent=2,sort_keys=True)+"\n").encode("utf-8"))
    except (OSError,json.JSONDecodeError,InspectionError,RuntimeError) as error: print(f"systemtime-read inspection failed: {error}",file=sys.stderr); return 2
    return 0
if __name__ == "__main__": raise SystemExit(main())
