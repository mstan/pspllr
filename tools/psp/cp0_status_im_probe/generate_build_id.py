#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent

SCHEMA = "psprecomp.cp0-status-im-probe.manifest.v1"
PROBE_ID = "psprecomp-cp0-status-im-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
ROW_COUNT = 4
HEADER_SIZE_BYTES = 248
ROW_SIZE_BYTES = 112
RECORD_SIZE_BYTES = HEADER_SIZE_BYTES + ROW_COUNT * ROW_SIZE_BYTES + 8
STATUS_IM_MASK = 0x0000FF00
NON_IM_MASK = 0xFFFF00FF
INIT_IM_VALUE = 0x00000400
ENABLE_IM_VALUE = 0x00008000
SEQUENCE_WORDS = {
    "critical_leaf_exact": (
        0x27BDFFF0, 0xAFB00000, 0xAFB10004, 0xAFB20008, 0xAFB3000C, 0x70110024, 0x70000026, 0x40126000,
        0x40136800, 0xAC9100E0, 0xAC9200E4, 0xAC9300E8, 0x248B00F8, 0x240C0000, 0xAD6C0000, 0x240C0000,
        0xAD6C0004, 0x240C0000, 0xAD6C0008, 0xAD72000C, 0xAD730010, 0xAD710014, 0xAD60006C, 0x400C6000,
        0xAD6C0018, 0x400D6800, 0xAD6D001C, 0x700E0024, 0xAD6E0020, 0x40086000, 0x7C087A04, 0x40886000,
        0x400C6000, 0xAD6C0028, 0xAD680024, 0x400D6800, 0xAD6D002C, 0x400C6000, 0xAD6C0030, 0x400D6800,
        0xAD6D0034, 0x700E0024, 0xAD6E0038, 0x40086000, 0x7C087A04, 0x35070400, 0x40876000, 0x400C6000,
        0xAD6C0040, 0xAD67003C, 0x400D6800, 0xAD6D0044, 0x400C6000, 0xAD6C0048, 0x400D6800, 0xAD6D004C,
        0x700E0024, 0xAD6E0050, 0x24100043, 0x3A0D0043, 0x34038000, 0x000D180B, 0x3070FF00, 0x400F6000,
        0x01F07025, 0x408E6000, 0x400C6000, 0xAD6C0058, 0xAD6E0054, 0x400D6800, 0xAD6D005C, 0x40926000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x400C6000, 0xAD6C0060, 0x400D6800, 0xAD6D0064,
        0x700E0024, 0xAD6E0068, 0x248B0168, 0x240C0000, 0xAD6C0000, 0x240C0001, 0xAD6C0004, 0x240C0001,
        0xAD6C0008, 0xAD72000C, 0xAD730010, 0xAD710014, 0xAD60006C, 0x400C6000, 0xAD6C0018, 0x400D6800,
        0xAD6D001C, 0x700E0024, 0xAD6E0020, 0x40086000, 0x7C087A04, 0x40886000, 0x400C6000, 0xAD6C0028,
        0xAD680024, 0x400D6800, 0xAD6D002C, 0x400C6000, 0xAD6C0030, 0x400D6800, 0xAD6D0034, 0x700E0024,
        0xAD6E0038, 0x40086000, 0x7C087A04, 0x35070400, 0x40876000, 0x400C6000, 0xAD6C0040, 0xAD67003C,
        0x400D6800, 0xAD6D0044, 0x400C6000, 0xAD6C0048, 0x400D6800, 0xAD6D004C, 0x700E0024, 0xAD6E0050,
        0x24100043, 0x3A0D0043, 0x34038000, 0x000D180B, 0x3070FF00, 0x400F6000, 0x01F07025, 0x408E6000,
        0x400C6000, 0xAD6C0058, 0xAD6E0054, 0x400D6800, 0xAD6D005C, 0x40926000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x400C6000, 0xAD6C0060, 0x400D6800, 0xAD6D0064, 0x700E0024, 0xAD6E0068,
        0x248B01D8, 0x240C0004, 0xAD6C0000, 0x240C0000, 0xAD6C0004, 0x240C0002, 0xAD6C0008, 0xAD72000C,
        0xAD730010, 0xAD710014, 0xAD60006C, 0x400C6000, 0xAD6C0018, 0x400D6800, 0xAD6D001C, 0x700E0024,
        0xAD6E0020, 0x40086000, 0x7C087A04, 0x40886000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
        0x400C6000, 0xAD6C0028, 0xAD680024, 0x400D6800, 0xAD6D002C, 0x400C6000, 0xAD6C0030, 0x400D6800,
        0xAD6D0034, 0x700E0024, 0xAD6E0038, 0x40086000, 0x7C087A04, 0x35070400, 0x40876000, 0x00000000,
        0x00000000, 0x00000000, 0x00000000, 0x400C6000, 0xAD6C0040, 0xAD67003C, 0x400D6800, 0xAD6D0044,
        0x400C6000, 0xAD6C0048, 0x400D6800, 0xAD6D004C, 0x700E0024, 0xAD6E0050, 0x24100043, 0x3A0D0043,
        0x34038000, 0x000D180B, 0x3070FF00, 0x400F6000, 0x01F07025, 0x408E6000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x400C6000, 0xAD6C0058, 0xAD6E0054, 0x400D6800, 0xAD6D005C, 0x40926000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x400C6000, 0xAD6C0060, 0x400D6800, 0xAD6D0064,
        0x700E0024, 0xAD6E0068, 0x248B0248, 0x240C0004, 0xAD6C0000, 0x240C0001, 0xAD6C0004, 0x240C0003,
        0xAD6C0008, 0xAD72000C, 0xAD730010, 0xAD710014, 0xAD60006C, 0x400C6000, 0xAD6C0018, 0x400D6800,
        0xAD6D001C, 0x700E0024, 0xAD6E0020, 0x40086000, 0x7C087A04, 0x40886000, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x400C6000, 0xAD6C0028, 0xAD680024, 0x400D6800, 0xAD6D002C, 0x400C6000,
        0xAD6C0030, 0x400D6800, 0xAD6D0034, 0x700E0024, 0xAD6E0038, 0x40086000, 0x7C087A04, 0x35070400,
        0x40876000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x400C6000, 0xAD6C0040, 0xAD67003C,
        0x400D6800, 0xAD6D0044, 0x400C6000, 0xAD6C0048, 0x400D6800, 0xAD6D004C, 0x700E0024, 0xAD6E0050,
        0x24100043, 0x3A0D0043, 0x34038000, 0x000D180B, 0x3070FF00, 0x400F6000, 0x01F07025, 0x408E6000,
        0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x400C6000, 0xAD6C0058, 0xAD6E0054, 0x400D6800,
        0xAD6D005C, 0x40926000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x400C6000, 0xAD6C0060,
        0x400D6800, 0xAD6D0064, 0x700E0024, 0xAD6E0068, 0x400C6000, 0xAC8C00F0, 0x400D6800, 0xAC8D00F4,
        0x70110026, 0x700E0024, 0xAC8E00EC, 0x240C0004, 0xAC8C00D8, 0x8FB00000, 0x8FB10004, 0x8FB20008,
        0x8FB3000C, 0x27BD0010, 0x03E00008, 0x00000000,
    ),
}

def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()

def logical_source_name(path: pathlib.Path, profile: pathlib.Path | None = None) -> str:
    resolved = path.resolve()
    if profile is not None and resolved == profile.resolve():
        return f"docs/hardware-results/{path.name}"
    if path.parent.name == "llsc_local":
        return f"tools/psp/llsc_local/{path.name}"
    return f"tools/psp/cp0_status_im_probe/{path.name}"

def bundle_hash(paths, profile: pathlib.Path | None = None) -> str:
    digest = hashlib.sha256()
    entries = []
    seen = set()
    for raw in paths:
        path = pathlib.Path(raw)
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

def sequence_words():
    return SEQUENCE_WORDS["critical_leaf_exact"]

def sequence_hash() -> str:
    digest = hashlib.sha256()
    for name in sorted(SEQUENCE_WORDS):
        digest.update(name.encode("ascii"))
        digest.update(b"\0")
        for word in SEQUENCE_WORDS[name]:
            digest.update(word.to_bytes(4, "little"))
    return digest.hexdigest()

def write_header(path: pathlib.Path, sources, profile: pathlib.Path) -> None:
    text = (
        "#pragma once\n"
        f"#define PSPRECOMP_CP0_STATUS_IM_PROBE_ID \"{PROBE_ID}\"\n"
        f"#define PSPRECOMP_CP0_STATUS_IM_PAYLOAD_VERSION \"{PAYLOAD_VERSION}\"\n"
        f"#define PSPRECOMP_CP0_STATUS_IM_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u\n"
        f"#define PSPRECOMP_CP0_STATUS_IM_SOURCE_BUNDLE_SHA256 \"{bundle_hash(sources, profile)}\"\n"
        f"#define PSPRECOMP_CP0_STATUS_IM_SEQUENCE_WORDS_SHA256 \"{sequence_hash()}\"\n"
        f"#define PSPRECOMP_CP0_STATUS_IM_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"\n"
    )
    path.write_text(text, encoding="utf-8", newline="\n")

def write_manifest(path: pathlib.Path, prx: pathlib.Path, sources, profile: pathlib.Path) -> None:
    manifest = {
        "schema": SCHEMA,
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "row_count": ROW_COUNT,
        "row_size_bytes": ROW_SIZE_BYTES,
        "record_size_bytes": RECORD_SIZE_BYTES,
        "status_im_mask": f"0x{STATUS_IM_MASK:08x}",
        "prepare_transform": "entry & 0xffff00ff",
        "init_transform": "(Status & 0xffff00ff) | 0x00000400",
        "enable_transform": "Status | 0x00008000 after explicit init_transform",
        "prx_sha256": sha256_file(prx),
        "source_bundle_sha256": bundle_hash(sources, profile),
        "sequence_words_sha256": sequence_hash(),
        "trace_profile_sha256": sha256_file(profile),
    }
    path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--header", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    if bool(args.header) == bool(args.manifest):
        raise SystemExit("choose exactly one of --header or --manifest")
    if args.manifest and args.prx is None:
        raise SystemExit("--manifest requires --prx")
    if args.header:
        write_header(args.header, args.sources, args.profile)
    else:
        write_manifest(args.manifest, args.prx, args.sources, args.profile)

if __name__ == "__main__":
    main()
