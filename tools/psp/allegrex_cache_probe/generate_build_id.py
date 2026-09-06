#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

PROBE_ID = "HW-CACHE-001"
PAYLOAD_VERSION = "2"
SCHEMA = "psprecomp.allegrex-cache-payload-manifest.v1"
SPAN_BYTES = (0x1000, 0x2000, 0x4000, 0x8000)
DATA_OFFSETS = (0, 64, 4096)
ICACHE_OFFSETS = (0, 64, 4096)
HIT_SELECTORS = (0x19, 0x1A, 0x1B)
CACHE18_STATES = ("clean", "dirty", "cold")
CACHE18_OBSERVATION_MODES = ("direct-read", "refill-probe")
CACHE18_OPERAND_ALIASES = ("cached-k0", "uncached-k1")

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
    "allegrex_cache_18_line_trial": (
        0x70020024, 0xAC820270, 0x70000026, 0x70030024,
        0xAC830274, 0xAC80027C, 0xAC800280, 0xAC800284,
        0xAC800288, 0x8C880014, 0x8C890018, 0x8C8A001C,
        0x8C8B0020, 0x8C8C0024, 0x8C8D0028, 0x8C8E0000,
        0x8C8F0004, 0x24180001, 0x11D80005, 0x00000000,
        0x11C00013, 0x00000000, 0x1000001F, 0x00000000,
        0x24850070, 0x00003025, 0x00A63821, 0x8CF90000,
        0x01063821, 0xACF90000, 0x24C60004, 0x2CC70040,
        0x14E0FFF9, 0x00000000, 0x8C990238, 0xAD590000,
        0x8C99023C, 0xAD990000, 0x1000000F, 0x00000000,
        0x248500B0, 0x00003025, 0x01063821, 0x8CF90000,
        0x00A63821, 0xACF90000, 0x24C60004, 0x2CC70040,
        0x14E0FFF9, 0x00000000, 0x8D590000, 0xAC990240,
        0x8D990000, 0xAC990244, 0x248500F0, 0x00003025,
        0x01263821, 0x8CF90000, 0x00A63821, 0xACF90000,
        0x24C60004, 0x2CC70040, 0x14E0FFF9, 0x00000000,
        0x8D790000, 0xAC990248, 0x8DB90000, 0xAC99024C,
        0x8C8B002C, 0xBD78003F, 0x0000000F, 0x24850130,
        0x00003025, 0x01263821, 0x8CF90000, 0x00A63821,
        0xACF90000, 0x24C60004, 0x2CC70040, 0x14E0FFF9,
        0x00000000, 0x8C8B0020, 0x8D790000, 0xAC990250,
        0x8DB90000, 0xAC990254, 0x11E00006, 0x00000000,
        0x24180001, 0x11F80013, 0x00000000, 0x1000002E,
        0x00000000, 0x24850170, 0x00003025, 0x01063821,
        0x8CF90000, 0x00A63821, 0xACF90000, 0x24C60004,
        0x2CC70040, 0x14E0FFF9, 0x00000000, 0x8D590000,
        0xAC990258, 0x8D990000, 0xAC99025C, 0x1000001E,
        0x00000000, 0x248501B0, 0x00003025, 0x00A63821,
        0x8CF90000, 0x01263821, 0xACF90000, 0x24C60004,
        0x2CC70040, 0x14E0FFF9, 0x00000000, 0x8C990260,
        0xAD790000, 0x8C990264, 0xADB90000, 0x0000000F,
        0x248501F0, 0x00003025, 0x01063821, 0x8CF90000,
        0x00A63821, 0xACF90000, 0x24C60004, 0x2CC70040,
        0x14E0FFF9, 0x00000000, 0x8D590000, 0xAC990268,
        0x8D990000, 0xAC99026C, 0x8C820270, 0x70020026,
        0x70030024, 0xAC830278, 0x03E00008, 0x00000000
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
            f"#define PSPRECOMP_CACHE_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION}\n"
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
            "reboot_selectors_under_test": ["0x01", "0x03", "0x14", "0x18"],
            "hit_calibration_selectors": [f"0x{x:02x}" for x in HIT_SELECTORS],
            "cache18_states": list(CACHE18_STATES),
            "cache18_observation_modes": list(CACHE18_OBSERVATION_MODES),
            "cache18_operand_aliases": list(CACHE18_OPERAND_ALIASES),
            "cache18_line_trials": (len(CACHE18_STATES) *
                                    len(CACHE18_OBSERVATION_MODES) *
                                    len(CACHE18_OPERAND_ALIASES) *
                                    len(DATA_OFFSETS) * 2),
            "span_bytes": [f"0x{x:04x}" for x in SPAN_BYTES],
            "dcache_way_trials": 240,
            "record_size_bytes": 100592,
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
