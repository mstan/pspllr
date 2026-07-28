#!/usr/bin/env python3
"""Generate embedded identities and the cross-thread LL/SC manifest."""

import argparse
import hashlib
import json
import pathlib
from typing import List


PAYLOAD_VERSION = "1"
PROBE_ID = "HW-CPU-002-LLSC-002"
SEQUENCE_CONTRACT = (
    "direct:ll,sc;syscall:ll,sw(ll),jal(sceKernelGetThreadId),"
    "sw(status),sc;handoff:ll,sw(ll),jal(cross_thread_handoff),"
    "sw(status),sc;handoff-readback:action4=lw+4096,otherwise=lw+4;"
    "all-frames-before-ll"
)
WORKER_ACTION_WORDS = {
    "worker_action_control": (0x00001021, 0x03E00008, 0x00000000),
    "worker_action_load": (0x8C820000, 0x03E00008, 0x00000000),
    "worker_action_same_store": (
        0xAC850000, 0x00A01025, 0x03E00008, 0x00000000),
    "worker_action_near_store": (
        0xAC850004, 0x00A01025, 0x03E00008, 0x00000000),
    "worker_action_far_store": (
        0xAC851000, 0x00A01025, 0x03E00008, 0x00000000),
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


def sequence_contract_sha256() -> str:
    digest = hashlib.sha256()
    contract = SEQUENCE_CONTRACT.encode("ascii")
    digest.update(len(contract).to_bytes(4, "big"))
    digest.update(contract)
    for name in sorted(WORKER_ACTION_WORDS):
        encoded_name = name.encode("ascii")
        words = WORKER_ACTION_WORDS[name]
        digest.update(len(encoded_name).to_bytes(4, "big"))
        digest.update(encoded_name)
        digest.update(len(words).to_bytes(4, "big"))
        for word in words:
            digest.update(word.to_bytes(4, "big"))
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
    source_hash = source_bundle_sha256(args.sources)
    sequence_hash = sequence_contract_sha256()
    profile_hash = sha256_file(args.profile)
    if args.header is not None:
        args.header.write_text(
            "/* Generated; do not edit. */\n"
            "#ifndef PSPRECOMP_LLSC_XTHREAD_BUILD_ID_H\n"
            "#define PSPRECOMP_LLSC_XTHREAD_BUILD_ID_H\n"
            f"#define PSPRECOMP_LLSC_XTHREAD_PAYLOAD_VERSION_NUMBER "
            f"{PAYLOAD_VERSION}\n"
            f'#define PSPRECOMP_LLSC_XTHREAD_SOURCE_BUNDLE_SHA256 '
            f'"{source_hash}"\n'
            f'#define PSPRECOMP_LLSC_XTHREAD_SEQUENCE_CONTRACT_SHA256 '
            f'"{sequence_hash}"\n'
            f'#define PSPRECOMP_LLSC_XTHREAD_TRACE_PROFILE_SHA256 '
            f'"{profile_hash}"\n#endif\n',
            encoding="ascii",
        )
    else:
        manifest = {
            "schema": "psprecomp.llsc-cross-thread-payload-manifest.v1",
            "probe_id": PROBE_ID,
            "payload_version": PAYLOAD_VERSION,
            "prx_sha256": sha256_file(args.prx),
            "source_bundle_sha256": source_hash,
            "sequence_contract_sha256": sequence_hash,
            "trace_profile_sha256": profile_hash,
        }
        args.manifest.write_text(
            json.dumps(manifest, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
