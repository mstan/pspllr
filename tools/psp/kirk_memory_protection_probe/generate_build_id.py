#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

PROBE_ID = "psprecomp-kirk-memory-protection-v1"
PAYLOAD_VERSION = 1
REG_ADDRESSES = (0xBC100040, 0xBC000000, 0xBC000004, 0xBC000008, 0xBC00000C, 0xBC000044, 0xBC000048)
REG_COUNT = len(REG_ADDRESSES)
SNAPSHOT_COUNT = 2
RECORD_SIZE_BYTES = 1420
PAYLOAD_BYTES = bytes(((index * 17 + 3) & 0xFF) for index in range(32))
PAYLOAD_SHA256 = "ba6cd1a2ce6f9e35b43c2b1df39404331d3c3bbececef613d02fcfacec8a0dee"
PAYLOAD_SHA1 = "31f7f4a85e75914af63b6017906dbc674f039db6"


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def digest_sources(paths):
    digest = hashlib.sha256()
    for raw_path in sorted(pathlib.Path(p).as_posix() for p in paths):
        path = pathlib.Path(raw_path)
        digest.update(raw_path.encode("utf-8"))
        digest.update(b"\\0")
        digest.update(hashlib.sha256(path.read_bytes()).hexdigest().encode("ascii"))
        digest.update(b"\\n")
    return digest.hexdigest()


def define_string(name, value):
    return f'#define {name} "{value}"\n'


def write_header(args, sources):
    text = "".join([
        "#pragma once\n",
        f"#define PSPRECOMP_KMP_PROBE_ID \"{PROBE_ID}\"\n",
        f"#define PSPRECOMP_KMP_PAYLOAD_VERSION {PAYLOAD_VERSION}u\n",
        f"#define PSPRECOMP_KMP_REG_COUNT {REG_COUNT}u\n",
        f"#define PSPRECOMP_KMP_RECORD_SIZE_BYTES {RECORD_SIZE_BYTES}u\n",
        define_string("PSPRECOMP_KMP_SOURCE_SHA256", digest_sources(sources)),
        define_string("PSPRECOMP_KMP_PROFILE_SHA256", sha256_file(args.profile)),
        define_string("PSPRECOMP_KMP_MEMORYOP_SHA256", sha256_file(args.memoryop)),
        define_string("PSPRECOMP_KMP_MEMLMD_SHA256", sha256_file(args.memlmd)),
        define_string("PSPRECOMP_KMP_KIRK_ROM_SHA256", sha256_file(args.kirk_rom)),
        define_string("PSPRECOMP_KMP_PAYLOAD_SHA256", PAYLOAD_SHA256),
    ])
    args.header.write_bytes(text.encode("utf-8"))


def write_manifest(args, sources):
    manifest = {
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "record_size_bytes": RECORD_SIZE_BYTES,
        "reg_addresses": [f"0x{addr:08X}" for addr in REG_ADDRESSES],
        "payload_sha1": PAYLOAD_SHA1,
        "payload_sha256": PAYLOAD_SHA256,
        "source_bundle_sha256": digest_sources(sources),
        "profile_sha256": sha256_file(args.profile),
        "uofw_memoryop_sha256": sha256_file(args.memoryop),
        "uofw_memlmd_sha256": sha256_file(args.memlmd),
        "uofw_kirk_rom_sha256": sha256_file(args.kirk_rom),
        "prx_sha256": sha256_file(args.prx),
        "boundary": "read-only memory-controller snapshots plus firmware service KIRK CMD11 over owned kernel buffer; no raw KIRK/MMIO writes by probe code",
    }
    args.manifest.write_bytes((json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8"))


def main():
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--header", type=pathlib.Path)
    mode.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", type=pathlib.Path, required=True)
    parser.add_argument("--memoryop", type=pathlib.Path, required=True)
    parser.add_argument("--memlmd", type=pathlib.Path, required=True)
    parser.add_argument("--kirk-rom", dest="kirk_rom", type=pathlib.Path, required=True)
    parser.add_argument("sources", nargs="*", type=pathlib.Path)
    args = parser.parse_args()
    if args.header:
        write_header(args, args.sources)
    else:
        if args.prx is None:
            parser.error("--manifest requires --prx")
        write_manifest(args, args.sources)


if __name__ == "__main__":
    raise SystemExit(main())
