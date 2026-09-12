#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.cache1b-bfc-probe.manifest.v1"
PROBE_ID = "psprecomp-cache1b-bfc-miss-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
REPEATS = 2
ROW_COUNT = REPEATS
HEADER_SIZE_BYTES = 272
ROW_SIZE_BYTES = 1296
RECORD_SIZE_BYTES = HEADER_SIZE_BYTES + ROW_COUNT * ROW_SIZE_BYTES + 8
SEQUENCE_WORDS = {
    "required_sensitive_words": (
        0x70020024, 0x70000026, 0x70020026,
        0x4008E000, 0x4009E800, 0x400C6000, 0x400D6800,
        0x4080E000, 0x4080E800, 0x408EE000, 0x408FE800,
        0xBD900000, 0xBC9BFFC0, 0xBD9B0000,
    ),
    "target_contract": (0x8D040010, 0xBC9BFFC0),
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
    return f"tools/psp/cache1b_bfc_probe/{path.name}"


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
#define PSPRECOMP_CACHE1B_BFC_PROBE_ID "{PROBE_ID}"
#define PSPRECOMP_CACHE1B_BFC_PAYLOAD_VERSION "{PAYLOAD_VERSION}"
#define PSPRECOMP_CACHE1B_BFC_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_CACHE1B_BFC_SOURCE_BUNDLE_SHA256 "{source_digest(sources, profile)}"
#define PSPRECOMP_CACHE1B_BFC_SEQUENCE_WORDS_SHA256 "{sequence_digest()}"
#define PSPRECOMP_CACHE1B_BFC_TRACE_PROFILE_SHA256 "{sha256_file(profile)}"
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
