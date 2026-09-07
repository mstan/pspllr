#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.icache-index-zero.manifest.v1"
PROBE_ID = "psprecomp-icache-index-zero-v2"
PAYLOAD_VERSION = "2"
PAYLOAD_VERSION_NUMBER = 2
SELECTOR_MODES = (0, 1, 2)
OPERANDS = (0, 1, 2, 3)
FILL_ORDERS = (0, 1)
TOUCHES = (0, 1)
TARGET_OFFSETS = (0x1400, 0x1800)
REPEATS = 2
ROW_COUNT = (len(SELECTOR_MODES) * len(OPERANDS) * len(FILL_ORDERS) *
             len(TOUCHES) * len(TARGET_OFFSETS) * REPEATS)
HEADER_SIZE_BYTES = 272
ROW_SIZE_BYTES = 164
RECORD_SIZE_BYTES = HEADER_SIZE_BYTES + ROW_COUNT * ROW_SIZE_BYTES + 8
SEQUENCE_WORDS = {
    "critical_leaf_required": (
        0x70020024, 0x70000026, 0x70030024, 0x4008E000, 0x4009E800,
        0x4080E000, 0x4080E800, 0xBD810000, 0xBD830000, 0x408EE000,
        0x408FE800, 0x70020026, 0x70030024,
    ),
    "target_old_addiu": (0x24420001,),
    "target_new_addiu": (0x24420002,),
    "target_return": (0x03E00008, 0x00000000),
}


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source_digest(paths) -> str:
    digest = hashlib.sha256()
    for path in sorted(pathlib.Path(p) for p in paths):
        digest.update(str(path).replace("\\", "/").encode("utf-8"))
        digest.update(b"\0")
        digest.update(path.read_bytes())
        digest.update(b"\0")
    return digest.hexdigest()


def sequence_digest() -> str:
    digest = hashlib.sha256()
    for name in sorted(SEQUENCE_WORDS):
        digest.update(name.encode("ascii"))
        digest.update(b"\0")
        for word in SEQUENCE_WORDS[name]:
            digest.update(word.to_bytes(4, "little"))
    return digest.hexdigest()


def write_header(path: pathlib.Path, sources, profile: pathlib.Path) -> None:
    text = f"""#pragma once
#define PSPRECOMP_ICACHE_INDEX_ZERO_PROBE_ID \"{PROBE_ID}\"
#define PSPRECOMP_ICACHE_INDEX_ZERO_PAYLOAD_VERSION \"{PAYLOAD_VERSION}\"
#define PSPRECOMP_ICACHE_INDEX_ZERO_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_ICACHE_INDEX_ZERO_SOURCE_BUNDLE_SHA256 \"{source_digest(sources)}\"
#define PSPRECOMP_ICACHE_INDEX_ZERO_SEQUENCE_WORDS_SHA256 \"{sequence_digest()}\"
#define PSPRECOMP_ICACHE_INDEX_ZERO_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"
"""
    path.write_bytes(text.encode("utf-8"))


def write_manifest(path: pathlib.Path, prx: pathlib.Path, sources,
                   profile: pathlib.Path) -> None:
    manifest = {
        "schema": SCHEMA,
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "row_count": ROW_COUNT,
        "record_size_bytes": RECORD_SIZE_BYTES,
        "prx_sha256": sha256_file(prx),
        "source_bundle_sha256": source_digest(sources),
        "sequence_words_sha256": sequence_digest(),
        "trace_profile_sha256": sha256_file(profile),
    }
    path.write_bytes((json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--header", type=pathlib.Path)
    mode.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", type=pathlib.Path, required=True)
    parser.add_argument("sources", nargs="+")
    args = parser.parse_args()
    if args.header:
        write_header(args.header, args.sources, args.profile)
    else:
        if args.prx is None:
            parser.error("--manifest requires --prx")
        write_manifest(args.manifest, args.prx, args.sources, args.profile)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
