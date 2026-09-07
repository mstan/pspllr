#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.cp0-count.manifest.v1"
PROBE_ID = "psprecomp-cp0-count-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
SPACINGS = (0, 1, 4, 16)
SPACING_REPEATS = 8
SANDWICH_KINDS = (0, 1, 2)
SANDWICH_REPEATS = 4
INTERVAL_KINDS = (0, 1, 2, 3)
INTERVAL_REPEATS = 4
BUSY_ITERATIONS = (1000, 10000)
DELAY_MICROSECONDS = (1000, 10000)
SPACING_ROW_COUNT = len(SPACINGS) * SPACING_REPEATS
SANDWICH_ROW_COUNT = len(SANDWICH_KINDS) * SANDWICH_REPEATS
INTERVAL_ROW_COUNT = len(INTERVAL_KINDS) * INTERVAL_REPEATS
HEADER_SIZE_BYTES = 376
SPACING_ROW_SIZE_BYTES = 32
SANDWICH_ROW_SIZE_BYTES = 56
INTERVAL_ROW_SIZE_BYTES = 64
RECORD_SIZE_BYTES = (HEADER_SIZE_BYTES +
                     SPACING_ROW_COUNT * SPACING_ROW_SIZE_BYTES +
                     SANDWICH_ROW_COUNT * SANDWICH_ROW_SIZE_BYTES +
                     INTERVAL_ROW_COUNT * INTERVAL_ROW_SIZE_BYTES + 8)
SEQUENCE_WORDS = {
    "read_count32": (0x40024800, 0x03E00008, 0x00000000),
    "spacing0_required": (0x40084800, 0x40094800, 0x400A4800),
    "spacing1_required": (0x40084800, 0x00000000, 0x40094800, 0x00000000, 0x400A4800),
    "spacing4_required": (0x40084800, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x40094800, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x400A4800),
    "spacing16_required": (0x40084800, *([0x00000000] * 16), 0x40094800, *([0x00000000] * 16), 0x400A4800),
    "busy_required": (0x40084800, 0xAC880018, 0x00A04825, 0x2529FFFF, 0x1520FFFE, 0x00000000, 0x400A4800, 0xAC8A0024),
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


def sequence_words():
    words = []
    for name in sorted(SEQUENCE_WORDS):
        words.extend(SEQUENCE_WORDS[name])
    return tuple(words)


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
#define PSPRECOMP_CP0_COUNT_PROBE_ID \"{PROBE_ID}\"
#define PSPRECOMP_CP0_COUNT_PAYLOAD_VERSION \"{PAYLOAD_VERSION}\"
#define PSPRECOMP_CP0_COUNT_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_CP0_COUNT_SOURCE_BUNDLE_SHA256 \"{source_digest(sources)}\"
#define PSPRECOMP_CP0_COUNT_SEQUENCE_WORDS_SHA256 \"{sequence_digest()}\"
#define PSPRECOMP_CP0_COUNT_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"
"""
    path.write_bytes(text.encode("utf-8"))


def write_manifest(path: pathlib.Path, prx: pathlib.Path, sources, profile: pathlib.Path) -> None:
    manifest = {
        "schema": SCHEMA,
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "spacing_rows": SPACING_ROW_COUNT,
        "sandwich_rows": SANDWICH_ROW_COUNT,
        "interval_rows": INTERVAL_ROW_COUNT,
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
