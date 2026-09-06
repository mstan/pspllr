#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

PROBE_ID = "HW-CACHE-001"
PAYLOAD_VERSION = "1"
SCHEMA = "psprecomp.allegrex-cache-payload-manifest.v1"
SPAN_BYTES = (0x1000, 0x2000, 0x4000, 0x8000)
DATA_OFFSETS = (0, 64, 4096)
ICACHE_OFFSETS = (0, 64, 4096)
HIT_SELECTORS = (0x19, 0x1A, 0x1B)

SEQUENCE_WORDS = {
    "allegrex_reboot_icache_0103_trial": (
        0x03E06825, 0x70020024, 0xACA2002C, 0x70000026,
        0x70030024, 0xACA30030, 0x4008E000, 0x4009E800,
        0xACA80038, 0xACA9003C, 0x4080E000, 0x4080E800,
        0xACA00040, 0xACA40044, 0x00C0F809, 0x00000000,
        0xACA20018, 0x00005825, 0xBD610000, 0xBD630000,
        0x256B0040, 0x0164602B, 0x1580FFFB, 0x00000000,
        0x00C0F809, 0x00000000, 0xACA2001C, 0x8CA2002C,
        0x4088E000, 0x4089E800, 0x70020026, 0x70030024,
        0xACA30034, 0x01A00008, 0x00000000
    ),
    "allegrex_reboot_dcache_14_trial": (
        0x00E05025, 0x70020024, 0xAD420024, 0x70000026,
        0x70030024, 0xAD430028, 0x8D480014, 0xAC880000,
        0x8CA90000, 0xAD490018, 0xAD400030, 0xAD400034,
        0xAD400038, 0xAD46003C, 0x00C01825, 0x00003821,
        0xBCF40000, 0xBCF40000, 0x24E70040, 0x00E3102B,
        0x1440FFFB, 0x00000000, 0x0000000F, 0x8CA90000,
        0xAD49001C, 0x8C890000, 0xAD490020, 0x8D420024,
        0x70020026, 0x70030024, 0xAD43002C, 0x03E00008,
        0x00000000
    ),
    "allegrex_dcache_14_way_trial": (
        0x70020024, 0xAC820098, 0x70000026, 0x70030024,
        0xAC83009C, 0xAC800080, 0xAC800084, 0xAC800088,
        0xAC80008C, 0x8C88001C, 0x8C890020, 0x8C8A0024,
        0x8C8B0028, 0x8C8C002C, 0x8C8D0030, 0x8C8E0034,
        0x8C8F0038, 0x8C980050, 0xAD180000, 0x8C980054,
        0xAD380000, 0x8C820000, 0x2442FFFD, 0x14400003,
        0x00000000, 0x8C980058, 0xAD580000, 0x8C98005C,
        0xAD780000, 0x8D980000, 0xAC980060, 0x8DB80000,
        0xAC980064, 0x8DD80000, 0xAC980068, 0x8DF80000,
        0xAC98006C, 0x8C85003C, 0xBCB40000, 0x0000000F,
        0x8D980000, 0xAC980070, 0x8DB80000, 0xAC980074,
        0x8DD80000, 0xAC980078, 0x8DF80000, 0xAC98007C,
        0x8C82000C, 0x2442FFFE, 0x1440000B, 0x00000000,
        0xBCB40000, 0x0000000F, 0x8D980000, 0xAC980080,
        0x8DB80000, 0xAC980084, 0x8DD80000, 0xAC980088,
        0x8DF80000, 0xAC98008C, 0x8C820010, 0x8C830090,
        0x8C86001C, 0x8C87002C, 0x1040000B, 0x00000000,
        0x2458FFFF, 0x1300000A, 0x00000000, 0x2458FFFE,
        0x1300000B, 0x00000000, 0x8C860028, 0x8C870038,
        0x10000009, 0x00000000, 0x10000007, 0x00000000,
        0x8C860020, 0x8C870030, 0x10000003, 0x00000000,
        0x8C860024, 0x8C870034, 0xACE30000, 0x0000000F,
        0x8CC20000, 0xAC820094, 0x8C820098, 0x70020026,
        0x70030024, 0xAC8300A0, 0x03E00008, 0x00000000
    ),
    "allegrex_cache_hit_19_trial": (
        0x70020024, 0xACE20024, 0x70000026, 0x70030024,
        0xACE30028, 0x8CE80014, 0xAC880000, 0x8CA90000,
        0xACE90018, 0xACE00030, 0xACE00034, 0xACE00038,
        0xACE0003C, 0xBC990000, 0x0000000F, 0x8CA90000,
        0xACE9001C, 0x8C890000, 0xACE90020, 0x8CE20024,
        0x70020026, 0x70030024, 0xACE3002C, 0x03E00008,
        0x00000000
    ),
    "allegrex_cache_hit_1a_trial": (
        0x70020024, 0xACE20024, 0x70000026, 0x70030024,
        0xACE30028, 0x8CE80014, 0xAC880000, 0x8CA90000,
        0xACE90018, 0xACE00030, 0xACE00034, 0xACE00038,
        0xACE0003C, 0xBC9A0000, 0x0000000F, 0x8CA90000,
        0xACE9001C, 0x8C890000, 0xACE90020, 0x8CE20024,
        0x70020026, 0x70030024, 0xACE3002C, 0x03E00008,
        0x00000000
    ),
    "allegrex_cache_hit_1b_trial": (
        0x70020024, 0xACE20024, 0x70000026, 0x70030024,
        0xACE30028, 0x8CE80014, 0xAC880000, 0x8CA90000,
        0xACE90018, 0xACE00030, 0xACE00034, 0xACE00038,
        0xACE0003C, 0xBC9B0000, 0x0000000F, 0x8CA90000,
        0xACE9001C, 0x8C890000, 0xACE90020, 0x8CE20024,
        0x70020026, 0x70030024, 0xACE3002C, 0x03E00008,
        0x00000000
    ),
}
def file_hash(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def bundle_hash(paths):
    digest = hashlib.sha256()
    for path in sorted(paths, key=lambda item: item.as_posix()):
        name = path.as_posix().encode("utf-8")
        data = path.read_bytes()
        digest.update(len(name).to_bytes(4, "big"))
        digest.update(name)
        digest.update(len(data).to_bytes(8, "big"))
        digest.update(data)
    return digest.hexdigest()

def sequence_hash():
    digest = hashlib.sha256()
    for name in sorted(SEQUENCE_WORDS):
        digest.update(name.encode("ascii"))
        digest.update(b"\0")
        for word in SEQUENCE_WORDS[name]:
            digest.update(word.to_bytes(4, "little"))
    return digest.hexdigest()

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--header", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    if (args.header is None) == (args.manifest is None):
        parser.error("select exactly one output mode")
    source = bundle_hash(args.sources)
    sequence = sequence_hash()
    profile = file_hash(args.profile)
    if args.header:
        args.header.write_text(
            "/* Generated; do not edit. */\n"
            "#define PSPRECOMP_CACHE_PAYLOAD_VERSION_NUMBER 1\n"
            f'#define PSPRECOMP_CACHE_SOURCE_BUNDLE_SHA256 "{source}"\n'
            f'#define PSPRECOMP_CACHE_SEQUENCE_WORDS_SHA256 "{sequence}"\n'
            f'#define PSPRECOMP_CACHE_TRACE_PROFILE_SHA256 "{profile}"\n',
            encoding="ascii")
    else:
        if args.prx is None:
            parser.error("--manifest requires --prx")
        args.manifest.write_text(json.dumps({
            "schema": SCHEMA,
            "probe_id": PROBE_ID,
            "payload_version": PAYLOAD_VERSION,
            "scope": "PSP-1000 6.60 ME-1.6-profile Main-kernel Allegrex CACHE selector probe",
            "reboot_selectors_under_test": ["0x01", "0x03", "0x14"],
            "hit_calibration_selectors": [f"0x{x:02x}" for x in HIT_SELECTORS],
            "span_bytes": [f"0x{x:04x}" for x in SPAN_BYTES],
            "dcache_way_trials": 240,
            "record_size_bytes": 47872,
            "data_offsets": [f"0x{x:04x}" for x in DATA_OFFSETS],
            "icache_offsets": [f"0x{x:04x}" for x in ICACHE_OFFSETS],
            "prx_sha256": file_hash(args.prx),
            "source_bundle_sha256": source,
            "sequence_words_sha256": sequence,
            "trace_profile_sha256": profile,
        }, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
