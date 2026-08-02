#!/usr/bin/env python3
"""Generate embedded identities and the post-link cache-line manifest."""

import argparse
import hashlib
import json
import pathlib
from typing import Dict, List, Tuple


PAYLOAD_VERSION = "1"
PROBE_ID = "HW-CACHE-001"

SEQUENCE_WORDS: Dict[str, Tuple[int, ...]] = {
    "cache_i_index_invalidate_clean_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCA00000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_index_invalidate_clean_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCA00040, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_index_invalidate_clean_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCA01000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_index_invalidate_dirty_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCA00000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_index_invalidate_dirty_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCA00040,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_index_invalidate_dirty_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCA01000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_hit_invalidate_clean_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB00000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_hit_invalidate_clean_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB00040, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_hit_invalidate_clean_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB01000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_hit_invalidate_dirty_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB00000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_hit_invalidate_dirty_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB00040,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_i_hit_invalidate_dirty_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB01000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_index_wb_inv_clean_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCA10000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_index_wb_inv_clean_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCA10040, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_index_wb_inv_clean_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCA11000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_index_wb_inv_dirty_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCA10000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_index_wb_inv_dirty_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCA10040,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_index_wb_inv_dirty_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCA11000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_invalidate_clean_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB10000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_invalidate_clean_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB10040, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_invalidate_clean_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB11000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_invalidate_dirty_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB10000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_invalidate_dirty_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB10040,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_invalidate_dirty_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB11000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_writeback_clean_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB90000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_writeback_clean_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB90040, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_writeback_clean_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB91000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_writeback_dirty_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_writeback_dirty_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90040,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_writeback_dirty_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB91000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_wb_inv_clean_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB50000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_wb_inv_clean_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB50040, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_wb_inv_clean_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB90000,
        0xBCB51000, 0x8CA80000, 0x3C091FFF, 0x3529FFFF,
        0x00A95024, 0x3C0BA000, 0x014B5025, 0x8D4C0000,
        0xAC880000, 0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_wb_inv_dirty_self": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB50000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_wb_inv_dirty_near": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB50040,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
    "cache_d_hit_wb_inv_dirty_far": (
        0xACA60000, 0xBCB90000, 0xACA70000, 0xBCB51000,
        0x8CA80000, 0x3C091FFF, 0x3529FFFF, 0x00A95024,
        0x3C0BA000, 0x014B5025, 0x8D4C0000, 0xAC880000,
        0xAC8C0004, 0x03E00008, 0x00000000,
    ),
}


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source_bundle_sha256(paths: List[pathlib.Path]) -> str:
    digest = hashlib.sha256()
    for path in sorted(paths, key=lambda item: item.as_posix()):
        name = path.as_posix().encode("utf-8")
        data = path.read_bytes()
        digest.update(len(name).to_bytes(4, "big"))
        digest.update(name)
        digest.update(len(data).to_bytes(8, "big"))
        digest.update(data)
    return digest.hexdigest()


def sequence_words_sha256() -> str:
    digest = hashlib.sha256()
    for name, words in SEQUENCE_WORDS.items():
        encoded_name = name.encode("ascii")
        digest.update(len(encoded_name).to_bytes(4, "big"))
        digest.update(encoded_name)
        digest.update(len(words).to_bytes(4, "big"))
        for word in words:
            digest.update(word.to_bytes(4, "little"))
    return digest.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--header", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()

    if (args.header is None) == (args.manifest is None):
        parser.error("select exactly one of --header or --manifest")
    if args.manifest is not None and args.prx is None:
        parser.error("--manifest requires --prx")
    if args.header is not None and args.prx is not None:
        parser.error("--prx is only valid with --manifest")

    source_hash = source_bundle_sha256(args.sources)
    sequence_hash = sequence_words_sha256()
    profile_hash = sha256_file(args.profile)
    if args.header is not None:
        content = (
            "/* Generated by generate_build_id.py; do not edit. */\n"
            "#ifndef PSPRECOMP_CACHE_BUILD_ID_H\n"
            "#define PSPRECOMP_CACHE_BUILD_ID_H\n"
            f"#define PSPRECOMP_CACHE_PAYLOAD_VERSION_NUMBER "
            f"{PAYLOAD_VERSION}\n"
            f'#define PSPRECOMP_CACHE_SOURCE_BUNDLE_SHA256 "{source_hash}"\n'
            f'#define PSPRECOMP_CACHE_SEQUENCE_WORDS_SHA256 "{sequence_hash}"\n'
            f'#define PSPRECOMP_CACHE_TRACE_PROFILE_SHA256 "{profile_hash}"\n'
            "#endif\n"
        )
        args.header.write_text(content, encoding="ascii")
    else:
        manifest = {
            "schema": "psprecomp.cache-line-payload-manifest.v1",
            "probe_id": PROBE_ID,
            "payload_version": PAYLOAD_VERSION,
            "prx_sha256": sha256_file(args.prx),
            "source_bundle_sha256": source_hash,
            "sequence_words_sha256": sequence_hash,
            "trace_profile_sha256": profile_hash,
        }
        args.manifest.write_text(
            json.dumps(manifest, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
