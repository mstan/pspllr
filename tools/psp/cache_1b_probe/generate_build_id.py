#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.cache1b-probe.manifest.v1"
PROBE_ID = "psprecomp-cache1b-writeback-invalidate-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
TARGET_STATES = (0, 1, 2)
TARGET_OFFSETS = (0x00, 0x2C, 0x3C)
REPEATS = 2
ROW_COUNT = len(TARGET_STATES) * len(TARGET_OFFSETS) * REPEATS
HEADER_SIZE_BYTES = 272
ROW_SIZE_BYTES = 1368
RECORD_SIZE_BYTES = HEADER_SIZE_BYTES + ROW_COUNT * ROW_SIZE_BYTES + 8
SEQUENCE_WORDS = {
    "critical_leaf_exact": (
        0x03E0C825, 0x00804025, 0x70020024, 0xAD020038, 0x70000026, 0x70030024, 0xAD03003C, 0x4008E000,
        0x4009E800, 0xAC880044, 0xAC890048, 0x00804025, 0x4080E000, 0x4080E800, 0x8D0C0010, 0xBD940000,
        0xBD940000, 0x8D0C0020, 0xBD940000, 0xBD940000, 0x0000000F, 0x25090058, 0x8D0A0014, 0x240B0010,
        0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x25090098,
        0x8D0A001C, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA,
        0x00000000, 0x250900D8, 0x8D0A0024, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004,
        0x256BFFFF, 0x1560FFFA, 0x00000000, 0x0000000F, 0x8D0D0000, 0x11A00006, 0x00000000, 0x240E0001,
        0x11AE0011, 0x00000000, 0x1000001D, 0x00000000, 0x25090118, 0x8D0A0010, 0x240B0010, 0x8D2C0000,
        0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D0E004C, 0x35CE0001,
        0x1000000F, 0xAD0E004C, 0x8D090010, 0x250A0398, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004,
        0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D0E004C, 0x35CE0002, 0x10000001, 0xAD0E004C,
        0x8D0D0000, 0x240E0002, 0x15AE0004, 0x00000000, 0x8D0F004C, 0x35EF0004, 0xAD0F004C, 0x25090158,
        0x8D0A0018, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA,
        0x00000000, 0x25090198, 0x8D0A0020, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004,
        0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D0E004C, 0x35CE0018, 0xAD0E004C, 0x0000000F, 0x8D090014,
        0x250A0218, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA,
        0x00000000, 0x8D09001C, 0x250A0258, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004,
        0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D090024, 0x250A0298, 0x240B0010, 0x8D2C0000, 0xAD4C0000,
        0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D0E004C, 0x35CE0020, 0xAD0E004C,
        0x4080E000, 0x4080E800, 0x8D0E0050, 0x35CE0008, 0xAD0E0050, 0x8D040028, 0x24840040, 0xBC9BFFC0,
        0x0000000F, 0x8D0E0050, 0x35CE0001, 0xAD0E0050, 0x8D090014, 0x250A02D8, 0x240B0010, 0x8D2C0000,
        0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D09001C, 0x250A0318,
        0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000,
        0x8D090024, 0x250A0358, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF,
        0x1560FFFA, 0x00000000, 0x250901D8, 0x8D0A0014, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004,
        0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x0000000F, 0x8D090010, 0x250A0398, 0x240B0010,
        0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D0E0050,
        0x35CE0002, 0xAD0E0050, 0x8D090014, 0x250A03D8, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004,
        0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D040028, 0x24840040, 0xBC9BFFC0, 0x0000000F,
        0x8D0E0050, 0x35CE0004, 0xAD0E0050, 0x8D090014, 0x250A0418, 0x240B0010, 0x8D2C0000, 0xAD4C0000,
        0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D09001C, 0x250A0458, 0x240B0010,
        0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D090024,
        0x250A0498, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA,
        0x00000000, 0x8D090018, 0x250A04D8, 0x240B0010, 0x8D2C0000, 0xAD4C0000, 0x25290004, 0x254A0004,
        0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D090020, 0x250A0518, 0x240B0010, 0x8D2C0000, 0xAD4C0000,
        0x25290004, 0x254A0004, 0x256BFFFF, 0x1560FFFA, 0x00000000, 0x8D0E0044, 0x8D0F0048, 0x408EE000,
        0x408FE800, 0x8D020038, 0x70020026, 0x70030024, 0xAD030040, 0x8D0E0050, 0x35CE0010, 0xAD0E0050,
        0x03200008, 0x00000000,
    ),
    "critical_leaf_required": (
        0x70020024, 0x70000026, 0x70030024,
        0x4008E000, 0x4009E800,
        0xBD940000, 0xBD940000, 0xBC9BFFC0, 0xBC9BFFC0,
        0x408EE000, 0x408FE800, 0x70020026, 0x70030024,
    ),
    "line_words": (0x11110000, 0x22220000, 0x33330000, 0x44440000, 0x55550000, 0x66660000, 0x77770000),
}


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def logical_source_name(path: pathlib.Path, profile: pathlib.Path | None = None) -> str:
    path = pathlib.Path(path)
    if profile is not None and path.resolve() == pathlib.Path(profile).resolve():
        return "docs/hardware-results/" + path.name
    parent = path.parent.name
    if parent in ("llsc_local", "metadata_handshake"):
        return f"tools/psp/{parent}/{path.name}"
    return f"tools/psp/cache_1b_probe/{path.name}"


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
#define PSPRECOMP_CACHE1B_PROBE_ID "{PROBE_ID}"
#define PSPRECOMP_CACHE1B_PAYLOAD_VERSION "{PAYLOAD_VERSION}"
#define PSPRECOMP_CACHE1B_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_CACHE1B_SOURCE_BUNDLE_SHA256 "{source_digest(sources, profile)}"
#define PSPRECOMP_CACHE1B_SEQUENCE_WORDS_SHA256 "{sequence_digest()}"
#define PSPRECOMP_CACHE1B_TRACE_PROFILE_SHA256 "{sha256_file(profile)}"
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
