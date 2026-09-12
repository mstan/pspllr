#!/usr/bin/env python3
import argparse, hashlib, json, pathlib

SCHEMA = "psprecomp.systimer0-poststore-read.manifest.v1"
PROBE_ID = "psprecomp-systimer0-poststore-read-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
BASE_ADDRESS = 0xBC500000
RECORD_SIZE_BYTES = 324

def sha256_file(path): return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()
def logical_source_name(path, profile=None):
    path = pathlib.Path(path)
    if profile is not None and path.resolve() == pathlib.Path(profile).resolve(): return "docs/hardware-results/" + path.name
    if path.parent.name in ("llsc_local", "metadata_handshake"): return f"tools/psp/{path.parent.name}/{path.name}"
    return f"tools/psp/systimer0_poststore_read_probe/{path.name}"
def source_digest(paths, profile=None):
    entries, seen = [], set()
    for raw in paths:
        path = pathlib.Path(raw); logical = logical_source_name(path, profile)
        if logical in seen: raise ValueError(f"duplicate logical source path {logical}")
        seen.add(logical); entries.append((logical, path))
    digest = hashlib.sha256()
    for logical, path in sorted(entries):
        digest.update(logical.encode("utf-8")); digest.update(b"\0"); digest.update(path.read_bytes()); digest.update(b"\0")
    return digest.hexdigest()
def sequence_words():
    digest = hashlib.sha256()
    for name, value in (("base_address", BASE_ADDRESS), ("store0", 0x80000000), ("store8", 0xffffffff), ("storec", 0xffffffff), ("record_size", RECORD_SIZE_BYTES)):
        digest.update(name.encode("ascii")); digest.update(b"\0"); digest.update(value.to_bytes(4, "little"))
    return digest.hexdigest()
def write_header(path, sources, profile):
    pathlib.Path(path).write_text(f'''#pragma once
#define PSPRECOMP_SYSTIMER0_POSTSTORE_READ_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u
#define PSPRECOMP_SYSTIMER0_POSTSTORE_READ_SOURCE_BUNDLE_SHA256 "{source_digest(sources, profile)}"
#define PSPRECOMP_SYSTIMER0_POSTSTORE_READ_SEQUENCE_WORDS_SHA256 "{sequence_words()}"
#define PSPRECOMP_SYSTIMER0_POSTSTORE_READ_TRACE_PROFILE_SHA256 "{sha256_file(profile)}"
''', encoding="utf-8")
def write_manifest(path, prx, sources, profile):
    data = {"schema": SCHEMA, "probe_id": PROBE_ID, "payload_version": PAYLOAD_VERSION, "base_address": BASE_ADDRESS, "record_size_bytes": RECORD_SIZE_BYTES, "prx_sha256": sha256_file(prx), "source_bundle_sha256": source_digest(sources, profile), "sequence_words_sha256": sequence_words(), "trace_profile_sha256": sha256_file(profile)}
    pathlib.Path(path).write_text(json.dumps(data, indent=2, sort_keys=True) + "\n", encoding="utf-8")
def main():
    parser = argparse.ArgumentParser(); mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--header", type=pathlib.Path); mode.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path); parser.add_argument("--profile", type=pathlib.Path, required=True); parser.add_argument("sources", nargs="+"); args = parser.parse_args()
    if args.header: write_header(args.header, args.sources, args.profile)
    else:
        if args.prx is None: parser.error("--manifest requires --prx")
        write_manifest(args.manifest, args.prx, args.sources, args.profile)
    return 0
if __name__ == "__main__": raise SystemExit(main())
