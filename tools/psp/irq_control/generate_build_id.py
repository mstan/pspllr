#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

PROBE_ID = "HW-IRQ-002"
SPACINGS = (0, 1, 2, 4, 8, 12, 16, 20)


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


def sequence_words(spacing):
    return (
        0x70080024, 0x70000026,
        *(0 for _ in range(spacing)),
        0x70090024, 0x70080026,
        *(0 for _ in range(spacing)),
        0x700A0024, 0x70080026,
        *(0 for _ in range(20)),
        0x700B0024, 0x70080026,
        *(0 for _ in range(20)),
        0xAC880000, 0xAC890004, 0xAC8A0008, 0xAC8B000C,
        0x03E00008, 0,
    )


def sequence_hash():
    digest = hashlib.sha256()
    for spacing in SPACINGS:
        digest.update(spacing.to_bytes(4, "little"))
        words = sequence_words(spacing)
        for word in words:
            digest.update(word.to_bytes(4, "little"))
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--header", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    if (args.header is None) == (args.manifest is None):
        parser.error("select exactly one output mode")
    source = bundle_hash(args.sources)
    sequence = sequence_hash()
    profile = file_hash(args.profile)
    if args.header:
        args.header.write_text(
            "/* Generated; do not edit. */\n"
            "#define PSPRECOMP_IRQ_PAYLOAD_VERSION_NUMBER 1\n"
            f'#define PSPRECOMP_IRQ_SOURCE_BUNDLE_SHA256 "{source}"\n'
            f'#define PSPRECOMP_IRQ_SEQUENCE_WORDS_SHA256 "{sequence}"\n'
            f'#define PSPRECOMP_IRQ_TRACE_PROFILE_SHA256 "{profile}"\n',
            encoding="ascii")
    else:
        if args.prx is None:
            parser.error("--manifest requires --prx")
        record = {
            "schema": "psprecomp.irq-control-payload-manifest.v1",
            "probe_id": PROBE_ID,
            "payload_version": "1",
            "prx_sha256": file_hash(args.prx),
            "source_bundle_sha256": source,
            "sequence_words_sha256": sequence,
            "trace_profile_sha256": profile,
        }
        args.manifest.write_text(
            json.dumps(record, indent=2, sort_keys=True) + "\n",
            encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
