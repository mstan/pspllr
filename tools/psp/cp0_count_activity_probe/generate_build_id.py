#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.cp0-count-activity.manifest.v1"
PROBE_ID = "psprecomp-cp0-count-activity-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
MODE_BASELINE_NO_WORKER = 0
MODE_WORKER_ACTIVE = 1
MODE_COUNT = 2
REPEATS = 4
DELAY_MICROSECONDS = 10000
ROW_COUNT = MODE_COUNT * REPEATS
HEADER_SIZE_BYTES = 320
ROW_SIZE_BYTES = 76
LIFECYCLE_SIZE_BYTES = 88
WORKER_STATE_SIZE_BYTES = 24
WORKER_MAX_ITERATIONS = 0x01000000
RECORD_SIZE_BYTES = HEADER_SIZE_BYTES + LIFECYCLE_SIZE_BYTES + ROW_COUNT * ROW_SIZE_BYTES + 8
SEQUENCE_WORDS = {
    "read_count32": (0x40024800, 0x03E00008, 0x00000000),
    "worker_loop_required": (0x8C820000, 0x1440000B, 0x00000000, 0x8C830004, 0x8C880008, 0x24630001, 0xAC830004, 0x0068482B, 0x1520FFF7, 0x00000000),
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
#define PSPRECOMP_CP0_COUNT_ACTIVITY_PROBE_ID \"{PROBE_ID}\"
#define PSPRECOMP_CP0_COUNT_ACTIVITY_PAYLOAD_VERSION \"{PAYLOAD_VERSION}\"
#define PSPRECOMP_CP0_COUNT_ACTIVITY_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_CP0_COUNT_ACTIVITY_SOURCE_BUNDLE_SHA256 \"{source_digest(sources)}\"
#define PSPRECOMP_CP0_COUNT_ACTIVITY_SEQUENCE_WORDS_SHA256 \"{sequence_digest()}\"
#define PSPRECOMP_CP0_COUNT_ACTIVITY_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"
"""
    path.write_bytes(text.encode("utf-8"))


def write_manifest(path: pathlib.Path, prx: pathlib.Path, sources, profile: pathlib.Path) -> None:
    manifest = {
        "schema": SCHEMA,
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "mode_count": MODE_COUNT,
        "repeats": REPEATS,
        "delay_microseconds": DELAY_MICROSECONDS,
        "worker_max_iterations": WORKER_MAX_ITERATIONS,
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
