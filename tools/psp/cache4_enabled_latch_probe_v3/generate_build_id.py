#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.cache4-enabled-latch.manifest.v3"
PROBE_ID = "psprecomp-cache4-enabled-latch-v3"
PAYLOAD_VERSION = "3"
PAYLOAD_VERSION_NUMBER = 3
SELECTOR_MODES = (0, 1)
OPERANDS = (0, 1)
FILL_ORDERS = (0, 1)
TOUCHES = (0, 1)
TARGET_OFFSET_COUNT = 2
SELECTION_STRATEGY_RUNTIME_NONALIAS_V1 = 0x56334E41
REPEATS = 2
ROW_COUNT = (len(SELECTOR_MODES) * len(OPERANDS) * len(FILL_ORDERS) *
             len(TOUCHES) * TARGET_OFFSET_COUNT * REPEATS)
HEADER_SIZE_BYTES = 284
ROW_SIZE_BYTES = 188
RECORD_SIZE_BYTES = HEADER_SIZE_BYTES + ROW_COUNT * ROW_SIZE_BYTES + 8
SEQUENCE_WORDS = {
    "critical_leaf_required": (
        0x70020024, 0x70030024, 0x4008E000, 0x4009E800, 0x400C6000, 0x400D6800,
        0x4080E000, 0x4080E800, 0xBD840000, 0x408EE000,
        0x408FE800, 0x70020026, 0x70030024,
    ),
    "critical_leaf_exact": (
        0x03E0C825, 0x00804025, 0x00A04825, 0x00C05025, 0x00E0C025, 0x70020024, 0xAD020084, 0x70030024,
        0xAD030088, 0x4008E000, 0x4009E800, 0xAC880090, 0xAC890094, 0x00804025, 0x00A04825, 0x00001025,
        0x0300F809, 0x00000000, 0xAD02005C, 0x8D0B0008, 0x1560000A, 0x00000000, 0x00001025, 0x0120F809,
        0x00000000, 0xAD020060, 0x00001025, 0x0140F809, 0x00000000, 0x10000009, 0xAD020064, 0x00001025,
        0x0140F809, 0x00000000, 0xAD020060, 0x00001025, 0x0120F809, 0x00000000, 0xAD020064, 0x8D0C0050,
        0x8D0D0020, 0xADAC0000, 0xADAC0004, 0xADAC0008, 0xADAC000C, 0xADAC0010, 0xADAC0014, 0xADAC0018,
        0xADAC001C, 0xADAC0020, 0xADAC0024, 0xADAC0028, 0xADAC002C, 0xADAC0030, 0xADAC0034, 0xADAC0038,
        0xADAC003C, 0x8D0D0028, 0xADAC0000, 0xADAC0004, 0xADAC0008, 0xADAC000C, 0xADAC0010, 0xADAC0014,
        0xADAC0018, 0xADAC001C, 0xADAC0020, 0xADAC0024, 0xADAC0028, 0xADAC002C, 0xADAC0030, 0xADAC0034,
        0xADAC0038, 0xADAC003C, 0x8D0D0030, 0xADAC0000, 0xADAC0004, 0xADAC0008, 0xADAC000C, 0xADAC0010,
        0xADAC0014, 0xADAC0018, 0xADAC001C, 0xADAC0020, 0xADAC0024, 0xADAC0028, 0xADAC002C, 0xADAC0030,
        0xADAC0034, 0xADAC0038, 0xADAC003C, 0x0000000F, 0x00001025, 0x0300F809, 0x00000000, 0xAD020068,
        0x00001025, 0x0120F809, 0x00000000, 0xAD02006C, 0x00001025, 0x0140F809, 0x00000000, 0xAD020070,
        0x8D0B000C, 0x11600006, 0x00000000, 0x00001025, 0x0120F809, 0x00000000, 0x10000002, 0xAD020074,
        0xAD000074, 0x8D0C0098, 0x358C006F, 0x8D0B000C, 0x11600002, 0x00000000, 0x358C0010, 0xAD0C0098,
        0x4080E000, 0x4080E800, 0x8D0C009C, 0x358C0004, 0xAD0C009C, 0x400C6000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0xAD0C00A4, 0x400D6800, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0xAD0D00A8, 0x70020024, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xAD0200AC, 0x8D0C0048,
        0x8D0B0000, 0x15600006, 0x00000000, 0xBD840000, 0x8D0D009C, 0x35AD0001, 0x10000006, 0xAD0D009C,
        0xBD840000, 0xBD840000, 0x8D0D009C, 0x35AD0002, 0xAD0D009C, 0x400C6000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0xAD0C00B0, 0x400D6800, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0xAD0D00B4, 0x70020024, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xAD0200B8, 0x00001025,
        0x0300F809, 0x00000000, 0xAD020078, 0x00001025, 0x0120F809, 0x00000000, 0xAD02007C, 0x00001025,
        0x0140F809, 0x00000000, 0xAD020080, 0x8D0E0090, 0x8D0F0094, 0x408EE000, 0x408FE800, 0x8D020084,
        0x70020026, 0x70030024, 0xAD03008C, 0x8D0D009C, 0x35AD0008, 0xAD0D009C, 0x03200008, 0x00000000,
    ),
    "target_old_addiu": (0x24420001,),
    "target_new_addiu": (0x24420002,),
    "target_return": (0x03E00008, 0x00000000),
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
    return f"tools/psp/cache4_enabled_latch_probe_v3/{path.name}"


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
#define PSPRECOMP_CACHE4_INDEX_PROBE_ID \"{PROBE_ID}\"
#define PSPRECOMP_CACHE4_INDEX_PAYLOAD_VERSION \"{PAYLOAD_VERSION}\"
#define PSPRECOMP_CACHE4_INDEX_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_CACHE4_INDEX_SOURCE_BUNDLE_SHA256 \"{source_digest(sources, profile)}\"
#define PSPRECOMP_CACHE4_INDEX_SEQUENCE_WORDS_SHA256 \"{sequence_digest()}\"
#define PSPRECOMP_CACHE4_INDEX_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"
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
