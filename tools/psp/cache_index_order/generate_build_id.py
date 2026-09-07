#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

PROBE_ID = "HW-CACHE-001-ORDER"
PAYLOAD_VERSION = "1"
SCHEMA = "psprecomp.cache-index-order-payload-manifest.v1"
ORDERS = ("A-only", "B-only", "A-then-B", "B-then-A")
TOUCHES = ("none", "A", "B")
OPERANDS = ("bare-low-index", "K0-A", "K0-B")
OFFSETS = (0, 64, 4096)
REPEATS = 2
ROW_COUNT = len(ORDERS) * len(TOUCHES) * len(OPERANDS) * len(OFFSETS) * REPEATS
RECORD_SIZE_BYTES = 33080
SEQUENCE_WORDS = {
    "psprecomp_cache_index_order_trial": (
        0x00804025, 0x70020024, 0xAD02007C, 0x70000026,
        0x70030024, 0xAD030080, 0x27A20004, 0xAD020088,
        0xAD00008C, 0xAD000090, 0xAD000094, 0x8D090000,
        0x8D0A0004, 0x8D0B0018, 0x8D0C0020, 0x8D0D0028,
        0x8D0E001C, 0x8D0F0024, 0x8D18002C, 0x8D190044,
        0x8D060048, 0x8D07004C, 0x1120000B, 0x00000000,
        0x2522FFFF, 0x1040000B, 0x00000000, 0x2522FFFE,
        0x1040000B, 0x00000000, 0xAD860000, 0xAD790000,
        0x10000009, 0x00000000, 0xAD790000, 0x10000006,
        0x00000000, 0xAD860000, 0x10000003, 0x00000000,
        0xAD790000, 0xAD860000, 0xADA70000, 0x1140000A,
        0x00000000, 0x2542FFFF, 0x14400004, 0x00000000,
        0x8D620000, 0x10000005, 0x00000000, 0x8D820000,
        0x10000002, 0x00000000, 0x00001025, 0xAD020054,
        0x8DC20000, 0xAD020058, 0x8DE20000, 0xAD02005C,
        0x8F020000, 0xAD020060, 0x8D050030, 0xBCB40000,
        0x0000000F, 0x8DC20000, 0xAD020064, 0x8DE20000,
        0xAD020068, 0x8F020000, 0xAD02006C, 0xBCB40000,
        0x0000000F, 0x8DC20000, 0xAD020070, 0x8DE20000,
        0xAD020074, 0x8F020000, 0xAD020078, 0x8D02007C,
        0x70020026, 0x70030024, 0xAD030084, 0x03E00008,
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
            f"#define PSPRECOMP_CACHE_INDEX_ORDER_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION}\n"
            f'#define PSPRECOMP_CACHE_INDEX_ORDER_SOURCE_BUNDLE_SHA256 "{source}"\n'
            f'#define PSPRECOMP_CACHE_INDEX_ORDER_SEQUENCE_WORDS_SHA256 "{sequence}"\n'
            f'#define PSPRECOMP_CACHE_INDEX_ORDER_TRACE_PROFILE_SHA256 "{profile}"\n',
            encoding="ascii")
    else:
        if args.prx is None:
            parser.error("--manifest requires --prx")
        args.manifest.write_text(json.dumps({
            "schema": SCHEMA,
            "probe_id": PROBE_ID,
            "payload_version": PAYLOAD_VERSION,
            "scope": "PSP-1000 Main-kernel CACHE 0x14 indexed line order discriminant",
            "orders": list(ORDERS),
            "touches": list(TOUCHES),
            "operands": list(OPERANDS),
            "offsets": [f"0x{x:04x}" for x in OFFSETS],
            "repeats": REPEATS,
            "row_count": ROW_COUNT,
            "record_size_bytes": RECORD_SIZE_BYTES,
            "prx_sha256": file_hash(args.prx),
            "source_bundle_sha256": source,
            "sequence_words_sha256": sequence,
            "trace_profile_sha256": profile,
        }, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
