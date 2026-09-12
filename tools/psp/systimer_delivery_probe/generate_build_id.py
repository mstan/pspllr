#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.systimer-delivery.manifest.v1"
PROBE_ID = "psprecomp-systimer-delivery-v1"
PAYLOAD_VERSION = "4"
PAYLOAD_VERSION_NUMBER = 4
RECORD_SIZE_BYTES = 392

def sha256_file(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()

def logical_source_name(path, profile=None):
    path = pathlib.Path(path)
    if profile is not None and path.resolve() == pathlib.Path(profile).resolve():
        return "docs/hardware-results/" + path.name
    if path.parent.name == "metadata_handshake":
        return "tools/psp/metadata_handshake/" + path.name
    return "tools/psp/systimer_delivery_probe/" + path.name

def source_digest(paths, profile=None):
    entries, seen = [], set()
    for raw in paths:
        path = pathlib.Path(raw); logical = logical_source_name(path, profile)
        if logical in seen: raise ValueError(f"duplicate logical source path {logical}")
        seen.add(logical); entries.append((logical, path))
    digest = hashlib.sha256()
    for logical, path in sorted(entries):
        digest.update(logical.encode("utf-8")); digest.update(b"\0")
        digest.update(path.read_bytes()); digest.update(b"\0")
    return digest.hexdigest()

def write_header(path, sources, profile):
    map_path = pathlib.Path(__file__).with_name("systimer_660.nidmap")
    text = f'''#pragma once
#define PSPRECOMP_SYSTIMER_DELIVERY_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_SYSTIMER_DELIVERY_SOURCE_BUNDLE_SHA256 "{source_digest(sources, profile)}"
#define PSPRECOMP_SYSTIMER_DELIVERY_IMPORT_MAP_SHA256 "{sha256_file(map_path)}"
#define PSPRECOMP_SYSTIMER_DELIVERY_TRACE_PROFILE_SHA256 "{sha256_file(profile)}"
'''
    pathlib.Path(path).write_text(text, encoding="utf-8", newline="\n")

def write_manifest(path, prx, sources, profile):
    map_path = pathlib.Path(__file__).with_name("systimer_660.nidmap")
    result = {"schema": SCHEMA, "probe_id": PROBE_ID, "payload_version": PAYLOAD_VERSION,
              "record_size_bytes": RECORD_SIZE_BYTES, "prx_sha256": sha256_file(prx),
              "source_bundle_sha256": source_digest(sources, profile),
              "import_map_sha256": sha256_file(map_path),
              "trace_profile_sha256": sha256_file(profile)}
    pathlib.Path(path).write_text(json.dumps(result, indent=2, sort_keys=True) + "\n",
                                  encoding="utf-8", newline="\n")

def main():
    parser = argparse.ArgumentParser(); mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--header", type=pathlib.Path); mode.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path); parser.add_argument("--profile", type=pathlib.Path, required=True)
    parser.add_argument("sources", nargs="+"); args = parser.parse_args()
    if args.header: write_header(args.header, args.sources, args.profile)
    else:
        if args.prx is None: parser.error("--manifest requires --prx")
        write_manifest(args.manifest, args.prx, args.sources, args.profile)
    return 0

if __name__ == "__main__": raise SystemExit(main())
