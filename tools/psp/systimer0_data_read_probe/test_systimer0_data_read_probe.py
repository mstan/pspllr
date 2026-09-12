#!/usr/bin/env python3
import importlib.util, os, pathlib, struct
HERE = pathlib.Path(__file__).resolve().parent
def load(name, filename):
    spec = importlib.util.spec_from_file_location(name, HERE / filename); module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module); return module
BUILD = load("test_systimer0_build", "generate_build_id.py")
NORMALIZE = load("test_systimer0_normalize", "normalize_systimer0_data_read_probe.py")
INSPECT = load("test_systimer0_inspect", "inspect_systimer0_data_read_probe.py")
def digest(ch): return (ch * 64).encode("ascii")
def manifest(): return {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION, "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES, "source_bundle_sha256": "a" * 64, "sequence_words_sha256": "b" * 64, "trace_profile_sha256": "c" * 64}
def make_record():
    words = [BUILD.READ_ADDRESS, 1, 0, 0x00088601, 0x90000020, 1, 100, 10, 110, 200, 11, 211, 300, 30, 330, 400, 40, 0x00088601, 0x90000020, 1, BUILD.NOP_DELAY_SHORT, BUILD.NOP_DELAY_LONG, 0, 0, 0, 0, 0, 0, BUILD.RECORD_SIZE_BYTES, 0x31525453]
    raw = bytearray(NORMALIZE.RECORD.pack(b"PSPS0DR1", 1, 1, digest("a"), digest("b"), digest("c"), 0x04000001, *words))
    struct.pack_into("<I", raw, NORMALIZE.FNV_OFFSET, NORMALIZE.checksum(raw)); return bytes(raw)
def rejects(data, text):
    try: NORMALIZE.parse_record(data, manifest())
    except NORMALIZE.NormalizeError as error:
        assert text in str(error), (text, error); return
    raise AssertionError("mutation unexpectedly accepted")
def make_leaf():
    before = [0x00807821, 0x40086000, 0xADE800E0, 0x40086800, 0xADE800E4, 0x70080024, 0xADE800E8, 0x3C09BC50, 0x40084800, 0xADE800EC, 0x8D2A0000, 0xADE800F0, 0x40084800, 0xADE800F4]
    middle = [0x40084800, 0xADE800F8, 0x8D2A0000, 0xADE800FC, 0x40084800, 0xADE80100]
    late = [0x40084800, 0xADE80104, 0x8D2A0000, 0xADE80108, 0x40084800, 0xADE8010C, 0x40084800, 0xADE80110, 0x8D2A0000, 0xADE80114, 0x40086000, 0xADE80118, 0x40086800, 0xADE8011C, 0x70080024, 0xADE80120, 0x24080001, 0xADE800D8, 0x03E00008, 0]
    return tuple(before + [0] * 64 + middle + [0] * 4096 + late)
def rejects_leaf(words, mutation, text):
    bad = list(words); bad[mutation[0]] = mutation[1]
    try: INSPECT.validate_leaf_words(tuple(bad))
    except INSPECT.InspectionError as error:
        assert text in str(error), (text, error); return
    raise AssertionError("leaf mutation unexpectedly accepted")
def test_normalizer_hostility():
    data = make_record(); parsed = NORMALIZE.parse_record(data, manifest()); assert parsed["systimer0_data_deltas"] == [1, 19, 10]
    tampered = bytearray(data); tampered[240] ^= 1; rejects(bytes(tampered), "structural checksum")
    tampered = bytearray(data); struct.pack_into("<I", tampered, 212, 0); struct.pack_into("<I", tampered, NORMALIZE.FNV_OFFSET, NORMALIZE.checksum(tampered)); rejects(bytes(tampered), "SYSTIMER0 data read address")
    tampered = bytearray(data); struct.pack_into("<I", tampered, 296, 63); struct.pack_into("<I", tampered, NORMALIZE.FNV_OFFSET, NORMALIZE.checksum(tampered)); rejects(bytes(tampered), "NOP delay")
    tampered = bytearray(data); tampered[16] = ord("G"); struct.pack_into("<I", tampered, NORMALIZE.FNV_OFFSET, NORMALIZE.checksum(tampered)); rejects(bytes(tampered), "lowercase SHA-256")
def test_leaf_contract_hostility():
    leaf = make_leaf(); INSPECT.validate_leaf_words(leaf)
    rejects_leaf(leaf, (7, 0x3C09BC60), "base construction")
    rejects_leaf(leaf, (10, 0x8D2A0004), "unapproved loads")
    rejects_leaf(leaf, (2, 0xAD2900E0), "store escapes record base")
    rejects_leaf(leaf, (8, 0x40886000), "CP0 write")
    rejects_leaf(leaf, (5, 0x70080025), "interrupt-control write")
    rejects_leaf(leaf, (10, 0xBC2A0000), "CACHE operation")
    rejects_leaf(leaf, (10, 0xC12A0000), "LL/SC")
    rejects_leaf(leaf, (14, 1), "64-NOP gap")
def test_logical_source_digest():
    profile = HERE.parents[2] / "docs" / "hardware-results" / "PSP-1000-660ME-20260728.profile.json"
    names = ("main.c", "systimer0_data_read_sequence.S", "exports.exp", "Makefile", "generate_build_id.py", "inspect_systimer0_data_read_probe.py", "normalize_systimer0_data_read_probe.py", "test_systimer0_data_read_probe.py", "README.md")
    sources = [HERE / name for name in names] + [HERE.parent / "llsc_local" / "inspect_llsc_probe.py", HERE.parent / "metadata_handshake" / "inspect_metadata_handshake.py", profile]
    expected = BUILD.source_digest(sources, profile); old = pathlib.Path.cwd()
    try:
        os.chdir(HERE); relative = [pathlib.Path(path.name) for path in sources[:9]] + [pathlib.Path("../llsc_local/inspect_llsc_probe.py"), pathlib.Path("../metadata_handshake/inspect_metadata_handshake.py"), pathlib.Path("../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json")]
        assert BUILD.source_digest(relative, relative[-1]) == expected; assert BUILD.source_digest(list(reversed(relative)), relative[-1]) == expected
    finally: os.chdir(old)
def main(): test_normalizer_hostility(); test_leaf_contract_hostility(); test_logical_source_digest(); print("SYSTIMER0 data-read host fixtures passed")
if __name__ == "__main__": main()
