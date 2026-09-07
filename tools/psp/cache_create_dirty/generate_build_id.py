#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

PROBE_ID = "HW-CACHE-002-CREATE-DIRTY"
PAYLOAD_VERSION = "1"
SCHEMA = "psprecomp.cache-create-dirty-payload-manifest.v1"
CASES = (
    "target-hit-clean",
    "target-hit-dirty",
    "two-known-invalid-ways",
    "one-known-invalid-way",
    "two-clean-valid-victims",
    "two-dirty-valid-victims",
)
TOUCHES = ("none", "touch-A-or-target")
OFFSETS = (0, 4096)
REPEATS = 2
ROW_COUNT = len(CASES) * len(TOUCHES) * len(OFFSETS) * REPEATS
RECORD_SIZE_BYTES = 78008
SEQUENCE_WORDS = {
    "psprecomp_cache_create_dirty_trial": (
        0x00804025, 0x70020024, 0xAD02005C, 0x70000026,
        0x70030024, 0xAD030060, 0x27A20010, 0xAD020068,
        0xAD00006C, 0xAD000070, 0xAD000074, 0x8D090000,
        0x8D0A0004, 0x8D0B001C, 0x8D0C0020, 0x8D0D0024,
        0x8D0E0028, 0x8D0F002C, 0x8D180030, 0x8D190034,
        0x25050078, 0x00002025, 0x00A41021, 0x8C470000,
        0x01841021, 0xAC470000, 0x24840004, 0x2C820040,
        0x1440FFF9, 0x00000000, 0x250500F8, 0x00002025,
        0x00A41021, 0x8C470000, 0x01C41021, 0xAC470000,
        0x24840004, 0x2C820040, 0x1440FFF9, 0x00000000,
        0x25050178, 0x00002025, 0x00A41021, 0x8C470000,
        0x03041021, 0xAC470000, 0x24840004, 0x2C820040,
        0x1440FFF9, 0x00000000, 0x8D070038, 0x8D020638,
        0xACE20000, 0x0000000F, 0x8D02063C, 0xAF220000,
        0x1120000F, 0x00000000, 0x2522FFFF, 0x1040000F,
        0x00000000, 0x2522FFFE, 0x10400018, 0x00000000,
        0x2522FFFD, 0x1040002B, 0x00000000, 0x2522FFFC,
        0x1040003E, 0x00000000, 0x10000040, 0x00000000,
        0x8D620000, 0x10000053, 0x00000000, 0x250500B8,
        0x00002025, 0x00A41021, 0x8C470000, 0x01641021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x10000047, 0x00000000, 0x25050138,
        0x00002025, 0x00A41021, 0x8C470000, 0x01A41021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x250501B8, 0x00002025, 0x00A41021,
        0x8C470000, 0x01E41021, 0xAC470000, 0x24840004,
        0x2C820040, 0x1440FFF9, 0x00000000, 0x10000037,
        0x00000000, 0x25050138, 0x00002025, 0x00A41021,
        0x8C470000, 0x01A41021, 0xAC470000, 0x24840004,
        0x2C820040, 0x1440FFF9, 0x00000000, 0x250501B8,
        0x00002025, 0x00A41021, 0x8C470000, 0x01E41021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x10000021, 0x00000000, 0x8DA20000,
        0x8DE20000, 0x1000001D, 0x00000000, 0x25050138,
        0x00002025, 0x00A41021, 0x8C470000, 0x01A41021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x250501B8, 0x00002025, 0x00A41021,
        0x8C470000, 0x01E41021, 0xAC470000, 0x24840004,
        0x2C820040, 0x1440FFF9, 0x00000000, 0x10000007,
        0x00000000, 0x11400017, 0x00000000, 0x8D620000,
        0xAD020054, 0x10000013, 0x00000000, 0x11400005,
        0x00000000, 0x8DA20000, 0xAD020054, 0x10000002,
        0x00000000, 0xAD000054, 0x8D030048, 0x10600009,
        0x00000000, 0x8D050044, 0xBCB40000, 0x0000000F,
        0x2463FFFF, 0x10600003, 0x00000000, 0xBCB40000,
        0x0000000F, 0x8D0C0020, 0x8D0E0028, 0x8D180030,
        0x8D060038, 0x250501F8, 0x00002025, 0x01841021,
        0x8C470000, 0x00A41021, 0xAC470000, 0x24840004,
        0x2C820040, 0x1440FFF9, 0x00000000, 0x25050238,
        0x00002025, 0x01C41021, 0x8C470000, 0x00A41021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x25050278, 0x00002025, 0x03041021,
        0x8C470000, 0x00A41021, 0xAC470000, 0x24840004,
        0x2C820040, 0x1440FFF9, 0x00000000, 0x8CC20000,
        0xAD020640, 0x8D0B003C, 0xBD78003F, 0x0000000F,
        0x8D0B001C, 0x8D0C0020, 0x8D0D0024, 0x8D0E0028,
        0x8D0F002C, 0x8D180030, 0x8D060038, 0x250502B8,
        0x00002025, 0x01841021, 0x8C470000, 0x00A41021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x250502F8, 0x00002025, 0x01C41021,
        0x8C470000, 0x00A41021, 0xAC470000, 0x24840004,
        0x2C820040, 0x1440FFF9, 0x00000000, 0x25050338,
        0x00002025, 0x03041021, 0x8C470000, 0x00A41021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x8CC20000, 0xAD020644, 0x25050378,
        0x00002025, 0x01641021, 0x8C470000, 0x00A41021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x8D620000, 0xAD020058, 0x250503B8,
        0x00002025, 0x00A41021, 0x8C470000, 0x01841021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x0000000F, 0x8D050044, 0xBCB40000,
        0x0000000F, 0x250503F8, 0x00002025, 0x01841021,
        0x8C470000, 0x00A41021, 0xAC470000, 0x24840004,
        0x2C820040, 0x1440FFF9, 0x00000000, 0x25050438,
        0x00002025, 0x01C41021, 0x8C470000, 0x00A41021,
        0xAC470000, 0x24840004, 0x2C820040, 0x1440FFF9,
        0x00000000, 0x25050478, 0x00002025, 0x03041021,
        0x8C470000, 0x00A41021, 0xAC470000, 0x24840004,
        0x2C820040, 0x1440FFF9, 0x00000000, 0x8CC20000,
        0xAD020648, 0x8D050044, 0xBCB40000, 0x0000000F,
        0x250504B8, 0x00002025, 0x01841021, 0x8C470000,
        0x00A41021, 0xAC470000, 0x24840004, 0x2C820040,
        0x1440FFF9, 0x00000000, 0x250504F8, 0x00002025,
        0x01C41021, 0x8C470000, 0x00A41021, 0xAC470000,
        0x24840004, 0x2C820040, 0x1440FFF9, 0x00000000,
        0x25050538, 0x00002025, 0x03041021, 0x8C470000,
        0x00A41021, 0xAC470000, 0x24840004, 0x2C820040,
        0x1440FFF9, 0x00000000, 0x8CC20000, 0xAD02064C,
        0x8D02005C, 0x70020026, 0x70030024, 0xAD030064,
        0x03E00008, 0x00000000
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
        args.header.write_bytes((
            "/* Generated; do not edit. */\n"
            f"#define PSPRECOMP_CACHE_CREATE_DIRTY_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION}\n"
            f'#define PSPRECOMP_CACHE_CREATE_DIRTY_SOURCE_BUNDLE_SHA256 "{source}"\n'
            f'#define PSPRECOMP_CACHE_CREATE_DIRTY_SEQUENCE_WORDS_SHA256 "{sequence}"\n'
            f'#define PSPRECOMP_CACHE_CREATE_DIRTY_TRACE_PROFILE_SHA256 "{profile}"\n'
        ).encode("ascii"))
    else:
        if args.prx is None:
            parser.error("--manifest requires --prx")
        args.manifest.write_bytes((json.dumps({
            "schema": SCHEMA,
            "probe_id": PROBE_ID,
            "payload_version": PAYLOAD_VERSION,
            "scope": "PSP-1000 Main-kernel CACHE 0x18 create/dirty allocation discriminant",
            "cases": list(CASES),
            "touches": list(TOUCHES),
            "offsets": [f"0x{x:04x}" for x in OFFSETS],
            "repeats": REPEATS,
            "row_count": ROW_COUNT,
            "record_size_bytes": RECORD_SIZE_BYTES,
            "canonical_cache18": {
                "instruction": "0xBD78003F",
                "base": "anchor+5",
                "immediate": 63,
                "target": "anchor+64",
                "effective": "target+4",
            },
            "prx_sha256": file_hash(args.prx),
            "source_bundle_sha256": source,
            "sequence_words_sha256": sequence,
            "trace_profile_sha256": profile,
        }, indent=2, sort_keys=True) + "\n").encode("utf-8"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())