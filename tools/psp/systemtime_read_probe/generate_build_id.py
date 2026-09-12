#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.systemtime-read.manifest.v2"
PROBE_ID = "psprecomp-systemtime-rate-v2"
PAYLOAD_VERSION = "2"
PAYLOAD_VERSION_NUMBER = 2
READ_ADDRESS = 0xBC600000
INTERVAL_KIND_COUNT = 4
INTERVAL_REPEAT_COUNT = 3
INTERVAL_ROW_COUNT = INTERVAL_KIND_COUNT * INTERVAL_REPEAT_COUNT
BUSY_ITERATIONS = (1000, 10000)
DELAY_MICROSECONDS = (1000, 10000)
RECORD_SIZE_BYTES = 1700
STRUCTURAL_CHECKSUM_OFFSET = 1696
OUTPUT_PATH = "host0:/psprecomp_systemtime_rate_v2.bin"
V1_SCHEMA = "psprecomp.systemtime-read.manifest.v1"
V1_PROBE_ID = "psprecomp-systemtime-read-v1"
V1_PAYLOAD_VERSION = "1"
V1_PAYLOAD_VERSION_NUMBER = 1
V1_RECORD_SIZE_BYTES = 332
V1_NOP_DELAY_SHORT = 64
V1_NOP_DELAY_LONG = 4096

def sha256_file(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()

def logical_source_name(path, profile=None):
    path = pathlib.Path(path)
    if profile is not None and path.resolve() == pathlib.Path(profile).resolve():
        return "docs/hardware-results/" + path.name
    parent = path.parent.name
    if parent in ("llsc_local", "metadata_handshake"):
        return f"tools/psp/{parent}/{path.name}"
    return f"tools/psp/systemtime_read_probe/{path.name}"

def source_digest(paths, profile=None):
    entries, seen = [], set()
    for raw in paths:
        path = pathlib.Path(raw)
        logical = logical_source_name(path, profile)
        if logical in seen:
            raise ValueError(f"duplicate logical source path {logical}")
        seen.add(logical)
        entries.append((logical, path))
    digest = hashlib.sha256()
    for logical, path in sorted(entries):
        digest.update(logical.encode("utf-8")); digest.update(b"\0")
        digest.update(path.read_bytes()); digest.update(b"\0")
    return digest.hexdigest()

def sequence_words():
    digest = hashlib.sha256()
    constants = (
        ("read_address", READ_ADDRESS),
        ("interval_kind_count", INTERVAL_KIND_COUNT),
        ("interval_repeat_count", INTERVAL_REPEAT_COUNT),
        ("interval_row_count", INTERVAL_ROW_COUNT),
        ("busy_0", BUSY_ITERATIONS[0]),
        ("busy_1", BUSY_ITERATIONS[1]),
        ("delay_0", DELAY_MICROSECONDS[0]),
        ("delay_1", DELAY_MICROSECONDS[1]),
        ("record_size", RECORD_SIZE_BYTES),
        ("checksum_offset", STRUCTURAL_CHECKSUM_OFFSET),
    )
    for name, value in constants:
        digest.update(name.encode("ascii")); digest.update(b"\0")
        digest.update(value.to_bytes(4, "little"))
    digest.update(OUTPUT_PATH.encode("ascii")); digest.update(b"\0")
    return digest.hexdigest()

def write_header(path, sources, profile):
    text = (
        "#pragma once\n"
        f"#define PSPRECOMP_SYSTEMTIME_READ_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u\n"
        f"#define PSPRECOMP_SYSTEMTIME_READ_SOURCE_BUNDLE_SHA256 \"{source_digest(sources, profile)}\"\n"
        f"#define PSPRECOMP_SYSTEMTIME_READ_SEQUENCE_WORDS_SHA256 \"{sequence_words()}\"\n"
        f"#define PSPRECOMP_SYSTEMTIME_READ_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"\n"
    )
    pathlib.Path(path).write_bytes(text.encode("utf-8"))

def write_manifest(path, prx, sources, profile, elf=None):
    result = {"schema": SCHEMA, "probe_id": PROBE_ID, "payload_version": PAYLOAD_VERSION,
              "read_address": READ_ADDRESS, "record_size_bytes": RECORD_SIZE_BYTES,
              "interval_kind_count": INTERVAL_KIND_COUNT, "interval_repeat_count": INTERVAL_REPEAT_COUNT,
              "interval_row_count": INTERVAL_ROW_COUNT, "busy_iterations": list(BUSY_ITERATIONS),
              "delay_microseconds": list(DELAY_MICROSECONDS), "output_path": OUTPUT_PATH,
              "prx_sha256": sha256_file(prx), "source_bundle_sha256": source_digest(sources, profile),
              "sequence_words_sha256": sequence_words(), "trace_profile_sha256": sha256_file(profile),
              "elf_sha256": sha256_file(elf if elf is not None else pathlib.Path(prx).with_suffix(".elf"))}
    pathlib.Path(path).write_bytes((json.dumps(result, indent=2, sort_keys=True) + "\n").encode("utf-8"))

def main():
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--header", type=pathlib.Path); mode.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path); parser.add_argument("--elf", type=pathlib.Path); parser.add_argument("--profile", type=pathlib.Path, required=True)
    parser.add_argument("sources", nargs="+"); args = parser.parse_args()
    if args.header: write_header(args.header, args.sources, args.profile)
    else:
        if args.prx is None: parser.error("--manifest requires --prx")
        write_manifest(args.manifest, args.prx, args.sources, args.profile, args.elf)
    return 0
if __name__ == "__main__": raise SystemExit(main())
