#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.cache8-icache.manifest.v1"
PROBE_ID = "psprecomp-cache8-icache-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
TARGET_MODES = (0, 1)  # hit A, miss M
FILL_ORDERS = (0, 1)   # A then B, B then A
TOUCHES = (0, 1)       # none, touch A
REPEATS = 2
ROW_COUNT = len(TARGET_MODES) * len(FILL_ORDERS) * len(TOUCHES) * REPEATS
HEADER_SIZE_BYTES = 272
ROW_SIZE_BYTES = 492
RECORD_SIZE_BYTES = HEADER_SIZE_BYTES + ROW_COUNT * ROW_SIZE_BYTES + 8
SEQUENCE_WORDS = {
    # Stable public key used by the normalizer and post-link inspector to bind
    # reported relocated leaf extent to this exact reviewed instruction stream.
    "critical_leaf_exact": (
        0x03E0C825, 0x00804025, 0x70020024, 0xAD020060, 0x70000026, 0x70030024, 0xAD030064, 0x4008E000,
        0x4009E800, 0xAC88006C, 0xAC890070, 0x00804025, 0x25090080, 0x8D0A0038, 0x240B0010, 0x8D2C0000,
        0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x250900C0, 0x8D0A0034,
        0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000,
        0x0000000F, 0x8D090038, 0x250A0100, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004,
        0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D0E0074, 0x35CE0020, 0xAD0E0074, 0x00001025, 0x8D180024,
        0x0300F809, 0x00000000, 0xAD0201C0, 0x8D0B0004, 0x1560000C, 0x00000000, 0x00001025, 0x8D090014,
        0x0120F809, 0x00000000, 0xAD0201C4, 0x00001025, 0x8D0A001C, 0x0140F809, 0x00000000, 0x1000000B,
        0xAD0201C8, 0x00001025, 0x8D0A001C, 0x0140F809, 0x00000000, 0xAD0201C4, 0x00001025, 0x8D090014,
        0x0120F809, 0x00000000, 0xAD0201C8, 0x8D0E0074, 0x35CE0003, 0xAD0E0074, 0x3C0C2442, 0x358C0002,
        0x8D0D0018, 0xADAC0000, 0xADAC0004, 0xADAC0008, 0xADAC000C, 0xADAC0010, 0xADAC0014, 0xADAC0018,
        0xADAC001C, 0xADAC0020, 0xADAC0024, 0xADAC0028, 0xADAC002C, 0xADAC0030, 0xADAC0034, 0xADAC0038,
        0xADAC003C, 0x8D0D0020, 0xADAC0000, 0xADAC0004, 0xADAC0008, 0xADAC000C, 0xADAC0010, 0xADAC0014,
        0xADAC0018, 0xADAC001C, 0xADAC0020, 0xADAC0024, 0xADAC0028, 0xADAC002C, 0xADAC0030, 0xADAC0034,
        0xADAC0038, 0xADAC003C, 0x8D0D0028, 0xADAC0000, 0xADAC0004, 0xADAC0008, 0xADAC000C, 0xADAC0010,
        0xADAC0014, 0xADAC0018, 0xADAC001C, 0xADAC0020, 0xADAC0024, 0xADAC0028, 0xADAC002C, 0xADAC0030,
        0xADAC0034, 0xADAC0038, 0xADAC003C, 0x0000000F, 0x8D0E0074, 0x35CE0004, 0xAD0E0074, 0x00001025,
        0x8D180024, 0x0300F809, 0x00000000, 0xAD0201CC, 0x00001025, 0x8D090014, 0x0120F809, 0x00000000,
        0xAD0201D0, 0x00001025, 0x8D0A001C, 0x0140F809, 0x00000000, 0xAD0201D4, 0x8D0E0074, 0x35CE0008,
        0xAD0E0074, 0x8D0B0008, 0x1160000A, 0x00000000, 0x00001025, 0x8D090014, 0x0120F809, 0x00000000,
        0xAD0201D8, 0x8D0E0074, 0x35CE0010, 0x10000002, 0xAD0E0074, 0xAD0001D8, 0x8D0E0074, 0x35CE0040,
        0xAD0E0074, 0x4080E000, 0x4080E800, 0x8D0E0078, 0x35CE0008, 0xAD0E0078, 0x8D04004C, 0xBC88FFC0,
        0x0000000F, 0x8D0E0078, 0x35CE0001, 0xAD0E0078, 0x00001025, 0x8D180024, 0x0300F809, 0x00000000,
        0xAD0201DC, 0x00001025, 0x8D0A001C, 0x0140F809, 0x00000000, 0xAD0201E0, 0x00001025, 0x8D090014,
        0x0120F809, 0x00000000, 0xAD0201E4, 0x8D090034, 0x250A0140, 0x240B0010, 0x8D2C0000, 0xAD4C0000,
        0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D090038, 0x250A0180, 0x240B0010,
        0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D0E0078,
        0x35CE0002, 0xAD0E0078, 0x3C0C2442, 0x358C0003, 0x8D0D0030, 0xADAC0000, 0xADAC0004, 0xADAC0008,
        0xADAC000C, 0xADAC0010, 0xADAC0014, 0xADAC0018, 0xADAC001C, 0xADAC0020, 0xADAC0024, 0xADAC0028,
        0xADAC002C, 0xADAC0030, 0xADAC0034, 0xADAC0038, 0xADAC003C, 0x0000000F, 0x00001025, 0x8D0F002C,
        0x01E0F809, 0x00000000, 0xAD0201E8, 0x8D0E0078, 0x35CE0004, 0xAD0E0078, 0x8D0E006C, 0x8D0F0070,
        0x408EE000, 0x408FE800, 0x8D020060, 0x70020026, 0x70030024, 0xAD030068, 0x8D0E0078, 0x35CE0010,
        0xAD0E0078, 0x03200008, 0x00000000,
    ),
    "target_old_addiu": (0x24420001,),
    "target_new_addiu": (0x24420002,),
    "miss_target_new_addiu": (0x24420003,),
    "target_return": (0x03E00008, 0x00000000),
}


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def logical_source_name(path: pathlib.Path, profile: pathlib.Path | None = None) -> str:
    resolved = path.resolve()
    if profile is not None and resolved == profile.resolve():
        return f"docs/hardware-results/{path.name}"
    if path.parent.name in ("llsc_local", "metadata_handshake"):
        return f"tools/psp/{path.parent.name}/{path.name}"
    return f"tools/psp/cache_8_probe/{path.name}"


def source_digest(paths, profile: pathlib.Path | None = None) -> str:
    digest = hashlib.sha256()
    entries = []
    seen = set()
    for raw_path in paths:
        path = pathlib.Path(raw_path)
        logical = logical_source_name(path, profile)
        if logical in seen:
            raise ValueError(f"duplicate logical source path {logical}")
        seen.add(logical)
        entries.append((logical, path))
    for logical, path in sorted(entries):
        digest.update(logical.encode("utf-8"))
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
#define PSPRECOMP_CACHE8_PROBE_ID \"{PROBE_ID}\"
#define PSPRECOMP_CACHE8_PAYLOAD_VERSION \"{PAYLOAD_VERSION}\"
#define PSPRECOMP_CACHE8_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_CACHE8_SOURCE_BUNDLE_SHA256 \"{source_digest(sources, profile)}\"
#define PSPRECOMP_CACHE8_SEQUENCE_WORDS_SHA256 \"{sequence_digest()}\"
#define PSPRECOMP_CACHE8_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"
"""
    path.write_bytes(text.encode("utf-8"))


def write_manifest(path: pathlib.Path, prx: pathlib.Path, sources, profile: pathlib.Path) -> None:
    manifest = {
        "schema": SCHEMA,
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "row_count": ROW_COUNT,
        "record_size_bytes": RECORD_SIZE_BYTES,
        "row_size_bytes": ROW_SIZE_BYTES,
        "prx_sha256": sha256_file(prx),
        "source_bundle_sha256": source_digest(sources, profile),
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
