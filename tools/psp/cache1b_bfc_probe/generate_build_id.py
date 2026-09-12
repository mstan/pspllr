#!/usr/bin/env python3
"""Build identity, shared layout parsing and canonical word table.

Every Python consumer in this package (inspector, normalizer, tests) derives
its record offsets from ``cache1b_bfc_layout.h`` through :data:`LAYOUT` so that
the C module, the assembly leaf and the tooling cannot drift apart.
"""

import argparse
import hashlib
import json
import pathlib
import re

HERE = pathlib.Path(__file__).resolve().parent
LAYOUT_HEADER = HERE / "cache1b_bfc_layout.h"

SCHEMA = "psprecomp.cache1b-bfc-probe.manifest.v3"
PROBE_ID = "psprecomp-cache1b-bfc-miss-v3"
PAYLOAD_VERSION = "3"
PAYLOAD_VERSION_NUMBER = 3
OUTPUT_PATH = "host0:/psprecomp_cache1b_bfc_miss_v3.bin"
MODULE_NAME = b"pspc1bbfcmiss"
RECORD_MAGIC = b"PSPC1B03"
LEAF_SYMBOL = "psprecomp_cache1b_bfc_leaf"

_DEFINE = re.compile(r"^#define\s+(C1B_[A-Z0-9_]+)\s+(0[xX][0-9A-Fa-f]+|\d+)\s*$")


def parse_layout(path=LAYOUT_HEADER):
    """Parse the shared layout header into a name -> int mapping."""
    values = {}
    for line in pathlib.Path(path).read_text(encoding="utf-8").splitlines():
        match = _DEFINE.match(line.strip())
        if match is None:
            continue
        name, text = match.groups()
        values[name] = int(text, 0)
    if "C1B_REC_SIZE" not in values or "C1B_ROW_SIZE" not in values:
        raise ValueError(f"{path} does not define the record layout")
    return values


LAYOUT = parse_layout()
RECORD_SIZE_BYTES = LAYOUT["C1B_REC_SIZE"]
ROW_SIZE_BYTES = LAYOUT["C1B_ROW_SIZE"]
ROW_COUNT = LAYOUT["C1B_ROW_COUNT"]
TARGET_WORD = LAYOUT["C1B_TARGET_WORD"]
END_MAGIC = LAYOUT["C1B_RECORD_END_MAGIC"]
SCHEMA_VERSION = LAYOUT["C1B_SCHEMA_VERSION"]

# Exact privileged/sensitive words the linked leaf must contain, with the exact
# number of occurrences.  Any change to the measured sequence changes the
# sequence digest and is rejected by the static inspector.
SEQUENCE_WORDS = {
    "mfic_v0": (0x70020024, 4),
    "mfic_v1": (0x70030024, 1),
    "mtic_zero": (0x70000026, 1),
    "mtic_t5": (0x700D0026, 1),
    "mfc0_t6_taglo": (0x400EE000, 1),
    "mfc0_t7_taghi": (0x400FE800, 1),
    "mfc0_v0_config": (0x40028000, 1),
    "mfc0_v0_status": (0x40026000, 3),
    "mfc0_v0_cause": (0x40026800, 3),
    "mfc0_v0_taglo": (0x4002E000, 6),
    "mfc0_v1_taghi": (0x4003E800, 6),
    "mtc0_zero_taglo": (0x4080E000, 1),
    "mtc0_zero_taghi": (0x4080E800, 1),
    "mtc0_t6_taglo": (0x408EE000, 1),
    "mtc0_t7_taghi": (0x408FE800, 1),
    "cache10_index_load_tag_a": (0xBD300000, 4),
    "cache1b_hit_wbinv_a": (0xBD3B0000, 1),
    "cache1b_hit_wbinv_b": (0xBD5B0000, 1),
    "cache1b_bfc_target": (0xBC9BFFC0, 1),
}


def pattern(kind, row, index):
    """Reproduce c1b_pattern() from main.c exactly."""
    base = LAYOUT["C1B_PATTERN_BASE"] | (kind << 12) | (row << 8) | index
    return (base ^ LAYOUT["C1B_PATTERN_XOR"]) & 0xFFFFFFFF


def sha256_file(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()


def logical_source_name(path, profile=None):
    path = pathlib.Path(path)
    if profile is not None and path.resolve() == pathlib.Path(profile).resolve():
        return "docs/hardware-results/" + path.name
    parent = path.parent.name
    if parent in ("llsc_local", "metadata_handshake"):
        return f"tools/psp/{parent}/{path.name}"
    return f"tools/psp/cache1b_bfc_probe/{path.name}"


def source_digest(paths, profile=None):
    entries = []
    seen = set()
    for raw_path in paths:
        path = pathlib.Path(raw_path)
        logical = logical_source_name(path, profile)
        if logical in seen:
            raise ValueError(f"duplicate logical source path {logical}")
        seen.add(logical)
        entries.append((logical, path))
    digest = hashlib.sha256()
    for logical, path in sorted(entries):
        digest.update(logical.encode("utf-8"))
        digest.update(b"\0")
        digest.update(path.read_bytes())
        digest.update(b"\0")
    return digest.hexdigest()


def sequence_digest():
    digest = hashlib.sha256()
    for name in sorted(SEQUENCE_WORDS):
        word, count = SEQUENCE_WORDS[name]
        digest.update(name.encode("ascii"))
        digest.update(b"\0")
        digest.update(word.to_bytes(4, "little"))
        digest.update(count.to_bytes(4, "little"))
    return digest.hexdigest()


def write_header(path, sources, profile):
    text = (
        "#pragma once\n"
        f'#define PSPRECOMP_CACHE1B_BFC_PROBE_ID "{PROBE_ID}"\n'
        f'#define PSPRECOMP_CACHE1B_BFC_PAYLOAD_VERSION "{PAYLOAD_VERSION}"\n'
        f"#define PSPRECOMP_CACHE1B_BFC_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u\n"
        f'#define PSPRECOMP_CACHE1B_BFC_SOURCE_BUNDLE_SHA256 "{source_digest(sources, profile)}"\n'
        f'#define PSPRECOMP_CACHE1B_BFC_SEQUENCE_WORDS_SHA256 "{sequence_digest()}"\n'
        f'#define PSPRECOMP_CACHE1B_BFC_TRACE_PROFILE_SHA256 "{sha256_file(profile)}"\n'
    )
    pathlib.Path(path).write_text(text, encoding="utf-8", newline="\n")


def manifest_dict(prx, sources, profile, elf=None):
    prx = pathlib.Path(prx)
    elf_path = pathlib.Path(elf) if elf is not None else prx.with_suffix(".elf")
    return {
        "schema": SCHEMA,
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "row_count": ROW_COUNT,
        "row_size_bytes": ROW_SIZE_BYTES,
        "record_size_bytes": RECORD_SIZE_BYTES,
        "output_path": OUTPUT_PATH,
        "prx_sha256": sha256_file(prx),
        "elf_sha256": sha256_file(elf_path),
        "source_bundle_sha256": source_digest(sources, profile),
        "sequence_words_sha256": sequence_digest(),
        "trace_profile_sha256": sha256_file(profile),
    }


def write_manifest(path, prx, sources, profile, elf=None):
    manifest = manifest_dict(prx, sources, profile, elf)
    pathlib.Path(path).write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
        newline="\n",
    )


def main():
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--header", type=pathlib.Path)
    mode.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--elf", type=pathlib.Path)
    parser.add_argument("--profile", type=pathlib.Path, required=True)
    parser.add_argument("sources", nargs="+")
    args = parser.parse_args()

    if args.header:
        write_header(args.header, args.sources, args.profile)
        return 0
    if args.prx is None:
        parser.error("--manifest requires --prx")
    write_manifest(args.manifest, args.prx, args.sources, args.profile, args.elf)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
