#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

SCHEMA = "psprecomp.memory-controller-snapshot.manifest.v1"
PROBE_ID = "psprecomp-memory-controller-snapshot-v2"
PAYLOAD_VERSION = 2
ADDRESS_COUNT = 12
SNAPSHOT_COUNT = 2
RECORD_SIZE_BYTES = 576
OUTPUT_BASENAME = "psprecomp_memory_controller_snapshot_v2.bin"
MMIO_ADDRESSES = (
    0xBC100040,
    0xBC000000,
    0xBC000004,
    0xBC000008,
    0xBC00000C,
    0xBC000030,
    0xBC000034,
    0xBC000038,
    0xBC00003C,
    0xBC000040,
    0xBC000044,
    0xBC000048,
)


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source_digest(paths):
    h = hashlib.sha256()
    for raw in sorted(pathlib.Path(p) for p in paths):
        data = raw.read_bytes()
        normalized = raw.as_posix().encode("utf-8")
        h.update(len(normalized).to_bytes(4, "little"))
        h.update(normalized)
        h.update(len(data).to_bytes(8, "little"))
        h.update(data)
    return h.hexdigest()


def address_digest():
    h = hashlib.sha256()
    for address in MMIO_ADDRESSES:
        h.update(address.to_bytes(4, "little"))
    return h.hexdigest()


def write_header(path, profile, research, memoryop, sources):
    values = {
        "PSPRECOMP_MCSNAP_SCHEMA": SCHEMA,
        "PSPRECOMP_MCSNAP_PROBE_ID": PROBE_ID,
        "PSPRECOMP_MCSNAP_PAYLOAD_VERSION": PAYLOAD_VERSION,
        "PSPRECOMP_MCSNAP_ADDRESS_COUNT": ADDRESS_COUNT,
        "PSPRECOMP_MCSNAP_SNAPSHOT_COUNT": SNAPSHOT_COUNT,
        "PSPRECOMP_MCSNAP_RECORD_SIZE_BYTES": RECORD_SIZE_BYTES,
        "PSPRECOMP_MCSNAP_SOURCE_SHA256": source_digest(sources),
        "PSPRECOMP_MCSNAP_PROFILE_SHA256": sha256_file(profile),
        "PSPRECOMP_MCSNAP_RESEARCH_SHA256": sha256_file(research),
        "PSPRECOMP_MCSNAP_MEMORYOP_SHA256": sha256_file(memoryop),
        "PSPRECOMP_MCSNAP_ADDRESS_SHA256": address_digest(),
    }
    lines = ["#pragma once", ""]
    for key, value in values.items():
        if isinstance(value, int):
            lines.append(f"#define {key} {value}u")
        else:
            lines.append(f"#define {key} \"{value}\"")
    for index, address in enumerate(MMIO_ADDRESSES):
        lines.append(f"#define PSPRECOMP_MCSNAP_ADDRESS_{index} 0x{address:08X}u")
    path.write_bytes(("\n".join(lines) + "\n").encode("utf-8"))


def write_manifest(path, prx, profile, research, memoryop, sources):
    manifest = {
        "schema": SCHEMA,
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "address_count": ADDRESS_COUNT,
        "snapshot_count": SNAPSHOT_COUNT,
        "record_size_bytes": RECORD_SIZE_BYTES,
        "output_basename": OUTPUT_BASENAME,
        "mmio_addresses": [f"0x{address:08X}" for address in MMIO_ADDRESSES],
        "address_sha256": address_digest(),
        "source_bundle_sha256": source_digest(sources),
        "trace_profile_sha256": sha256_file(profile),
        "research_doc_sha256": sha256_file(research),
        "uofw_memoryop_sha256": sha256_file(memoryop),
        "prx_sha256": sha256_file(prx),
        "evidence_boundary": "read-only Main/kernel snapshot of twelve explicitly reached/source-backed memory-controller addresses; no reset-value or side-effect claim",
    }
    path.write_bytes((json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8"))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--header", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("--research", required=True, type=pathlib.Path)
    parser.add_argument("--memoryop", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    if bool(args.header) == bool(args.manifest):
        parser.error("exactly one of --header or --manifest is required")
    if args.header:
        write_header(args.header, args.profile, args.research, args.memoryop, args.sources)
        return 0
    if args.prx is None:
        parser.error("--prx is required with --manifest")
    write_manifest(args.manifest, args.prx, args.profile, args.research, args.memoryop, args.sources)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())