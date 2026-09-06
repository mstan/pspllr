#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

PROBE_ID = "HW-CP0-001"
PAYLOAD_VERSION = "1"
REBOOT_STATUS_MASK = 0xFFBFFFF9


def file_hash(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def bundle_hash(paths):
    digest = hashlib.sha256()
    for path in sorted(paths, key=lambda item: item.as_posix()):
        name = path.as_posix().encode("utf-8")
        data = path.read_bytes()
        digest.update(len(name).to_bytes(4, "big"))
        digest.update(name)
        digest.update(len(data).to_bytes(8, "big"))
        digest.update(data)
    return digest.hexdigest()


def sequence_words():
    return (0x40086000, 0x3C09FFBF, 0x3529FFF9, 0x01094824,
            0x40896000, 0, 0, 0, 0, 0x400A6000, 0x40886000,
            0, 0, 0, 0, 0x400B6000, 0x40886000, 0, 0, 0, 0,
            0xAC880000, 0xAC890004, 0xAC8A0008, 0xAC8B000C,
            0x03E00008, 0)


def sequence_hash():
    digest = hashlib.sha256()
    for word in sequence_words(): digest.update(word.to_bytes(4, "little"))
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--header", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    if (args.header is None) == (args.manifest is None): parser.error("select exactly one output mode")
    source, sequence, profile = bundle_hash(args.sources), sequence_hash(), file_hash(args.profile)
    if args.header:
        args.header.write_text("/* Generated; do not edit. */\n"
            "#define PSPRECOMP_CP0_PAYLOAD_VERSION_NUMBER 1\n"
            f'#define PSPRECOMP_CP0_SOURCE_BUNDLE_SHA256 "{source}"\n'
            f'#define PSPRECOMP_CP0_SEQUENCE_WORDS_SHA256 "{sequence}"\n'
            f'#define PSPRECOMP_CP0_TRACE_PROFILE_SHA256 "{profile}"\n', encoding="ascii")
    else:
        if args.prx is None: parser.error("--manifest requires --prx")
        args.manifest.write_text(json.dumps({"schema": "psprecomp.cp0-status-payload-manifest.v1", "probe_id": PROBE_ID, "payload_version": PAYLOAD_VERSION, "reboot_status_mask": f"0x{REBOOT_STATUS_MASK:08x}", "prx_sha256": file_hash(args.prx), "source_bundle_sha256": source, "sequence_words_sha256": sequence, "trace_profile_sha256": profile}, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__": raise SystemExit(main())
