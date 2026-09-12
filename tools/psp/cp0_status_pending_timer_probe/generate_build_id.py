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
    "critical_leaf_exact": (
        0x27BDFFD8,
        0xAFB00000,
        0xAFB10004,
        0xAFB20008,
        0xAFB3000C,
        0xAFB40010,
        0xAFB50014,
        0xAFB60018,
        0xAFB7001C,
        0xAFBE0020,
        0x0080F021,
        0x70100024,
        0x70000026,
        0x40116000,
        0x40126800,
        0x40135800,
        0x40144800,
        0x40154800,
        0xAFD000E8,
        0xAFD100EC,
        0xAFD200F0,
        0xAFD300F4,
        0xAFD400F8,
        0xAFD500FC,
        0x02B44023,
        0xAFC80100,
        0x3249FF00,
        0x152000B2,
        0x00000000,
        0x24090001,
        0x0130502B,
        0x154000B1,
        0x00000000,
        0x3C090001,
        0x0128502B,
        0x154000B0,
        0x00000000,
        0x3C09FFBF,
        0x3529FFF9,
        0x02295024,
        0x155100AE,
        0x00000000,
        0x40164800,
        0xAFD60104,
        0x02764023,
        0xAFC80108,
        0x00084FC2,
        0x152000AA,
        0x00000000,
        0x3C090040,
        0x0109502B,
        0x154000A9,
        0x00000000,
        0x3C090002,
        0x02C9B821,
        0xAFD7010C,
        0x40975800,
        0x24080001,
        0xAFC800E4,
        0x00004021,
        0x40096800,
        0x400A4800,
        0xAFC80110,
        0xAFC90124,
        0xAFCA0120,
        0x01565823,
        0xAFCB0114,
        0x312C7F00,
        0x158000AC,
        0x00000000,
        0x312C8000,
        0x1580000C,
        0x00000000,
        0x3C0C0004,
        0x018B682B,
        0x15A000A8,
        0x00000000,
        0x25080001,
        0x3C0C0001,
        0x010C682B,
        0x15A0FFEB,
        0x00000000,
        0x100000A4,
        0x00000000,
        0xAFCA0118,
        0xAFC9011C,
        0x240C0014,
        0xAFCC00E4,
        0x27D80218,
        0x24080001,
        0xAF080000,
        0xAF000004,
        0xAF00003C,
        0xAF000038,
        0x40086000,
        0xAF080008,
        0x40096800,
        0xAF09000C,
        0x400A4800,
        0xAF0A0010,
        0x700B0024,
        0xAF0B0014,
        0x3C09FFBF,
        0x3529FFF9,
        0x01092024,
        0x14880090,
        0x00000000,
        0x40846000,
        0x400C6000,
        0xAF0C001C,
        0xAF040018,
        0x400D6800,
        0xAF0D0020,
        0x400E4800,
        0xAF0E0024,
        0x00000000,
        0x00000000,
        0x00000000,
        0x00000000,
        0x400C6000,
        0xAF0C0028,
        0x400D6800,
        0xAF0D002C,
        0x400E4800,
        0xAF0E0030,
        0x700F0024,
        0xAF0F0034,
        0x27D80258,
        0x24080002,
        0xAF080000,
        0xAF000004,
        0xAF00003C,
        0xAF000038,
        0x40086000,
        0xAF080008,
        0x40096800,
        0xAF09000C,
        0x400A4800,
        0xAF0A0010,
        0x700B0024,
        0xAF0B0014,
        0x40086000,
        0x7C087A04,
        0x35070400,
        0x40876000,
        0x400C6000,
        0xAF0C001C,
        0xAF070018,
        0x400D6800,
        0xAF0D0020,
        0x400E4800,
        0xAF0E0024,
        0x00000000,
        0x00000000,
        0x00000000,
        0x00000000,
        0x400C6000,
        0xAF0C0028,
        0x400D6800,
        0xAF0D002C,
        0x400E4800,
        0xAF0E0030,
        0x700F0024,
        0xAF0F0034,
        0x27D80298,
        0x24080003,
        0xAF080000,
        0xAF000004,
        0xAF00003C,
        0xAF000038,
        0x40086000,
        0xAF080008,
        0x40096800,
        0xAF09000C,
        0x400A4800,
        0xAF0A0010,
        0x700B0024,
        0xAF0B0014,
        0x34108000,
        0x400F6000,
        0x01F07025,
        0x408E6000,
        0x400C6000,
        0xAF0C001C,
        0xAF0E0018,
        0x400D6800,
        0xAF0D0020,
        0x400E4800,
        0xAF0E0024,
        0x00000000,
        0x00000000,
        0x00000000,
        0x00000000,
        0x400C6000,
        0xAF0C0028,
        0x400D6800,
        0xAF0D002C,
        0x400E4800,
        0xAF0E0030,
        0x700F0024,
        0xAF0F0034,
        0x240C0003,
        0xAFCC00DC,
        0x00007821,
        0x10000031,
        0x00000000,
        0x240F000A,
        0x10000010,
        0x00000000,
        0x240F000B,
        0x1000000D,
        0x00000000,
        0x240F000C,
        0x1000000A,
        0x00000000,
        0x240F000D,
        0x10000007,
        0x00000000,
        0x240F000E,
        0x10000004,
        0x00000000,
        0x240F000F,
        0x10000001,
        0x00000000,
        0xAFCF00E0,
        0x2408000A,
        0xAFC800E4,
        0x8FC800E8,
        0x70080026,
        0x70090024,
        0xAFC90148,
        0x400A6000,
        0xAFCA014C,
        0x400B6800,
        0xAFCB0150,
        0x400C4800,
        0xAFCC0154,
        0x400D5800,
        0xAFCD0158,
        0x10000047,
        0x00000000,
        0x240F0012,
        0x1000000B,
        0x00000000,
        0x240F0014,
        0x10000008,
        0x00000000,
        0x240F0015,
        0x10000005,
        0x00000000,
        0x240F0017,
        0xAF0F0038,
        0x10000001,
        0x00000000,
        0xAFCF00E0,
        0x24080064,
        0xAFC800E4,
        0x40916000,
        0x00000000,
        0x00000000,
        0x00000000,
        0x00000000,
        0x40086000,
        0xAFC80128,
        0x40096800,
        0xAFC9012C,
        0x400A4800,
        0xAFCA0130,
        0x40935800,
        0x00000000,
        0x00000000,
        0x00000000,
        0x00000000,
        0x40086000,
        0xAFC80134,
        0x40096800,
        0xAFC90138,
        0x400A4800,
        0xAFCA013C,
        0x400B5800,
        0xAFCB0140,
        0x026A6023,
        0xAFCC0144,
        0x15E0000F,
        0x00000000,
        0x312D8000,
        0x11A00005,
        0x00000000,
        0x240F001E,
        0xAFCF00E0,
        0x10000008,
        0x00000000,
        0x000C6FC2,
        0x15A00003,
        0x00000000,
        0x15800003,
        0x00000000,
        0x240F001F,
        0xAFCF00E0,
        0x8FC800E8,
        0x70080026,
        0x70090024,
        0xAFC90148,
        0x400A6000,
        0xAFCA014C,
        0x400B6800,
        0xAFCB0150,
        0x400C4800,
        0xAFCC0154,
        0x400D5800,
        0xAFCD0158,
        0x8FB00000,
        0x8FB10004,
        0x8FB20008,
        0x8FB3000C,
        0x8FB40010,
        0x8FB50014,
        0x8FB60018,
        0x8FB7001C,
        0x8FBE0020,
        0x27BD0028,
        0x03E00008,
        0x00000000,
    ),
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
