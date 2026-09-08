#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib

HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent

SCHEMA = "psprecomp.cp0-status-pending-timer-probe.manifest.v1"
PROBE_ID = "psprecomp-cp0-status-pending-timer-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
ROW_COUNT = 3
ROW_SIZE_BYTES = 64
RECORD_SIZE_BYTES = 736
TEMP_DELTA = 0x00020000
POLL_AFTER_DEADLINE_DELTA = 0x00020000
POLL_ITERATION_MAX = 0x00010000
PREFLIGHT_COUNT_SAMPLE_MAX = 0x00010000
ORIG_MIN_DELTA = 0x00400000
CAUSE_IP_MASK = 0x0000FF00
CAUSE_IP7 = 0x00008000
REBOOT_STATUS_MASK = 0xFFBFFFF9
SEQUENCE_WORDS = {
    "critical_leaf_exact": (),
}

def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()

def logical_source_name(path: pathlib.Path, profile: pathlib.Path | None = None) -> str:
    resolved = path.resolve()
    if profile is not None and resolved == profile.resolve():
        return f"docs/hardware-results/{path.name}"
    if path.parent.name == "llsc_local":
        return f"tools/psp/llsc_local/{path.name}"
    return f"tools/psp/cp0_status_pending_timer_probe/{path.name}"

def bundle_hash(paths, profile: pathlib.Path | None = None) -> str:
    digest = hashlib.sha256()
    entries = []
    seen = set()
    for raw in paths:
        path = pathlib.Path(raw)
        logical = logical_source_name(path, profile)
        if logical in seen:
            raise ValueError(f"duplicate logical source path {logical}")
        seen.add(logical)
        entries.append((logical, path))
    for logical, path in sorted(entries):
        digest.update(logical.encode("utf-8"))
        digest.update(b"\0")
        digest.update(path.read_bytes())
        digest.update(b"\0")
    return digest.hexdigest()

def sequence_words():
    return SEQUENCE_WORDS["critical_leaf_exact"]

def sequence_hash() -> str:
    digest = hashlib.sha256()
    for name in sorted(SEQUENCE_WORDS):
        digest.update(name.encode("ascii"))
        digest.update(b"\0")
        for word in SEQUENCE_WORDS[name]:
            digest.update(word.to_bytes(4, "little"))
    return digest.hexdigest()

def write_header(path: pathlib.Path, sources, profile: pathlib.Path) -> None:
    text = (
        "#pragma once\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_PROBE_ID \"{PROBE_ID}\"\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_PAYLOAD_VERSION \"{PAYLOAD_VERSION}\"\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_ROW_COUNT {ROW_COUNT}u\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_ROW_SIZE_BYTES {ROW_SIZE_BYTES}u\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_RECORD_SIZE_BYTES {RECORD_SIZE_BYTES}u\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_SOURCE_BUNDLE_SHA256 \"{bundle_hash(sources, profile)}\"\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_SEQUENCE_WORDS_SHA256 \"{sequence_hash()}\"\n"
        f"#define PSPRECOMP_CP0_STATUS_PENDING_TIMER_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"\n"
    )
    path.write_text(text, encoding="utf-8", newline="\n")

def write_manifest(path: pathlib.Path, prx: pathlib.Path, sources, profile: pathlib.Path) -> None:
    manifest = {
        "schema": SCHEMA,
        "probe_id": PROBE_ID,
        "payload_version": PAYLOAD_VERSION,
        "row_count": ROW_COUNT,
        "row_size_bytes": ROW_SIZE_BYTES,
        "record_size_bytes": RECORD_SIZE_BYTES,
        "temp_delta": f"0x{TEMP_DELTA:08x}",
        "poll_after_deadline_delta": f"0x{POLL_AFTER_DEADLINE_DELTA:08x}",
        "poll_iteration_max": f"0x{POLL_ITERATION_MAX:08x}",
        "preflight_count_sample_max": f"0x{PREFLIGHT_COUNT_SAMPLE_MAX:08x}",
        "orig_min_delta": f"0x{ORIG_MIN_DELTA:08x}",
        "cause_ip_mask": f"0x{CAUSE_IP_MASK:08x}",
        "cause_ip7": f"0x{CAUSE_IP7:08x}",
        "reboot_status_mask": f"0x{REBOOT_STATUS_MASK:08x}",
        "compare_writes": "temporary future Compare and one exact original Compare restore only; no Count writes",
        "status_forms": [
            "mtc0 a0,Status no-op only when (Status & 0xffbffff9) == Status",
            "InterruptMan init IM: (Status & 0xffff00ff) | 0x00000400",
            "InterruptMan enable IM: Status | 0x00008000 via mfc0/or/mtc0",
        ],
        "prx_sha256": sha256_file(prx),
        "source_bundle_sha256": bundle_hash(sources, profile),
        "sequence_words_sha256": sequence_hash(),
        "trace_profile_sha256": sha256_file(profile),
    }
    path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--header", type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path)
    parser.add_argument("--prx", type=pathlib.Path)
    parser.add_argument("--profile", required=True, type=pathlib.Path)
    parser.add_argument("sources", nargs="+", type=pathlib.Path)
    args = parser.parse_args()
    if bool(args.header) == bool(args.manifest):
        raise SystemExit("choose exactly one of --header or --manifest")
    if args.manifest and args.prx is None:
        raise SystemExit("--manifest requires --prx")
    if args.header:
        write_header(args.header, args.sources, args.profile)
    else:
        write_manifest(args.manifest, args.prx, args.sources, args.profile)

if __name__ == "__main__":
    main()