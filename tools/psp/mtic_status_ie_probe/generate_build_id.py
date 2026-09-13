#!/usr/bin/env python3
"""Build identity, shared layout parsing and canonical word table.

Every Python consumer in this package (inspector, normalizer, tests) derives
its record offsets, its row plan and its pinned instruction words from
``mtic_status_ie_layout.h`` through :data:`LAYOUT` so that the C module, the
assembly leaf and the tooling cannot drift apart.
"""

import argparse
import hashlib
import json
import pathlib
import re

HERE = pathlib.Path(__file__).resolve().parent
LAYOUT_HEADER = HERE / "mtic_status_ie_layout.h"

SCHEMA = "psprecomp.mtic-status-ie-probe.manifest.v1"
PROBE_ID = "psprecomp-mtic-status-ie-v1"
PAYLOAD_VERSION = "1"
PAYLOAD_VERSION_NUMBER = 1
OUTPUT_PATH = "host0:/psprecomp_mtic_status_ie_v1.bin"
MODULE_NAME = b"pspmticstatusie"
RECORD_MAGIC = b"PSPMSI01"
LEAF_SYMBOL = "psprecomp_mtic_status_ie_leaf"

_DEFINE = re.compile(r"^#define\s+(MSI_[A-Z0-9_]+)\s+(0[xX][0-9A-Fa-f]+|\d+)\s*$")


def parse_layout(path=LAYOUT_HEADER):
    """Parse the shared layout header into a name -> int mapping."""
    values = {}
    for line in pathlib.Path(path).read_text(encoding="utf-8").splitlines():
        match = _DEFINE.match(line.strip())
        if match is None:
            continue
        name, text = match.groups()
        values[name] = int(text, 0)
    if "MSI_REC_SIZE" not in values or "MSI_ROW_SIZE" not in values:
        raise ValueError(f"{path} does not define the record layout")
    return values


LAYOUT = parse_layout()
RECORD_SIZE_BYTES = LAYOUT["MSI_REC_SIZE"]
ROW_SIZE_BYTES = LAYOUT["MSI_ROW_SIZE"]
ROW_COUNT = LAYOUT["MSI_ROW_COUNT"]
ROW_KIND_COUNT = LAYOUT["MSI_ROW_KIND_COUNT"]
OP_CLASS_COUNT = LAYOUT["MSI_OP_CLASS_COUNT"]
ORDER_COUNT = LAYOUT["MSI_ORDER_COUNT"]
REPEAT_COUNT = LAYOUT["MSI_REPEAT_COUNT"]
END_MAGIC = LAYOUT["MSI_RECORD_END_MAGIC"]
SCHEMA_VERSION = LAYOUT["MSI_SCHEMA_VERSION"]

# The leaf touches no MMIO address at all.  Any lui in this window anywhere in
# the module is rejected by the static inspector.
MMIO_RANGE_LOW = 0xBC000000
MMIO_RANGE_HIGH = 0xC0000000

# ------------------------------------------------------------ registers ----

REG = {
    "zero": 0, "at": 1, "v0": 2, "v1": 3, "a0": 4, "a1": 5, "a2": 6, "a3": 7,
    "t0": 8, "t1": 9, "t2": 10, "t3": 11, "t4": 12, "t5": 13, "t6": 14, "t7": 15,
    "t8": 24, "t9": 25, "ra": 31,
}

CP0_COUNT = 9
CP0_STATUS = 12
CP0_CAUSE = 13
CP0_CONFIG = 16


def mfc0(rt, rd):
    return 0x40000000 | (rt << 16) | (rd << 11)


def mtc0(rt, rd):
    return 0x40800000 | (rt << 16) | (rd << 11)


def mfic(rt):
    return 0x70000000 | (rt << 16) | 0x24


def mtic(rt):
    return 0x70000000 | (rt << 16) | 0x26


def srl(rd, rt, sa):
    return 0x00000002 | (rt << 16) | (rd << 11) | (sa << 6)


def sll(rd, rt, sa):
    return 0x00000000 | (rt << 16) | (rd << 11) | (sa << 6)


def ori(rt, rs, imm):
    return (0x0D << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF)


# One sample block reads Status twice (into $v0 and $a2), MFIC twice (into $v1
# and $a1), Cause and Count.  The leaf takes:
#   class 0 (2 orders): entry + 2 ops x (immediate, settled)      = 5 each
#   class 1 (2 orders): entry + 2 ops x (immediate, settled)      = 5 each
#   class 2 (2 orders): entry + 4 ops x (immediate, settled)      = 9 each
SAMPLES_PER_CLASS = (5, 5, 9)
SAMPLE_COUNT = sum(SAMPLES_PER_CLASS) * ORDER_COUNT  # 38

# Exact privileged/sensitive words the linked leaf must contain, with the
# exact number of occurrences.  Any change to the measured sequence changes the
# sequence digest and is rejected by the static inspector.
SEQUENCE_WORDS = {
    # sample-block reads
    "mfc0_v0_status": (mfc0(REG["v0"], CP0_STATUS), SAMPLE_COUNT + 1),   # + final block
    "mfc0_a2_status": (mfc0(REG["a2"], CP0_STATUS), SAMPLE_COUNT),
    "mfic_v1": (mfic(REG["v1"]), SAMPLE_COUNT),
    "mfic_a1": (mfic(REG["a1"]), SAMPLE_COUNT),
    # + prologue, + one per class-2 path (pending-IP gate), + final block
    "mfc0_v0_cause": (mfc0(REG["v0"], CP0_CAUSE), SAMPLE_COUNT + 1 + ORDER_COUNT + 1),
    "mfc0_v0_count": (mfc0(REG["v0"], CP0_COUNT), SAMPLE_COUNT),
    # prologue / final
    "mfic_t5_entry": (mfic(REG["t5"]), 1),
    "mfic_v0_final": (mfic(REG["v0"]), 1),
    "mfc0_t6_status_entry": (mfc0(REG["t6"], CP0_STATUS), 1),
    "mfc0_t7_status_latch0": (mfc0(REG["t7"], CP0_STATUS), ORDER_COUNT),
    "mfc0_v1_config": (mfc0(REG["v1"], CP0_CONFIG), 1),
    # the operations under measurement
    "mtic_zero": (mtic(REG["zero"]), 2 * ORDER_COUNT),      # classes 0 and 2
    "mtic_t5": (mtic(REG["t5"]), 2 * ORDER_COUNT),          # classes 0 and 2
    "mtc0_a1_status": (mtc0(REG["a1"], CP0_STATUS), 2 * ORDER_COUNT),  # classes 1 and 2
    "mtc0_t6_status": (mtc0(REG["t6"], CP0_STATUS), ORDER_COUNT),      # class 1 restore
    "mtc0_t7_status": (mtc0(REG["t7"], CP0_STATUS), ORDER_COUNT),      # class 2 clear
    # the only two derivations of a Status value the leaf performs
    "srl_a1_t6_1": (srl(REG["a1"], REG["t6"], 1), ORDER_COUNT),
    "sll_a1_a1_1": (sll(REG["a1"], REG["a1"], 1), ORDER_COUNT),
    "ori_a1_t7_ie": (ori(REG["a1"], REG["t7"], LAYOUT["MSI_STATUS_IE_BIT"]), ORDER_COUNT),
}

MFIC_TOTAL = sum(count for name, (_, count) in SEQUENCE_WORDS.items()
                 if name.startswith("mfic_"))
MTIC_TOTAL = sum(count for name, (_, count) in SEQUENCE_WORDS.items()
                 if name.startswith("mtic_"))
MTC0_TOTAL = sum(count for name, (_, count) in SEQUENCE_WORDS.items()
                 if name.startswith("mtc0_"))

# Words that may directly follow an operation word (the first read of an
# immediate sample).
IMMEDIATE_READ_WORDS = {
    SEQUENCE_WORDS["mfc0_v0_status"][0]: "mfc0_v0_status",
    SEQUENCE_WORDS["mfic_v1"][0]: "mfic_v1",
}

OP_CLASS_NAMES = (
    "mtic_suspend_restore",
    "mtc0_clear_ie",
    "mtic_zero_mtc0_set_ie",
)
ORDER_NAMES = ("status_first", "mfic_first")
ROW_KIND_NAMES = tuple(
    f"{OP_CLASS_NAMES[kind // ORDER_COUNT]}/{ORDER_NAMES[kind % ORDER_COUNT]}"
    for kind in range(ROW_KIND_COUNT)
)

# Operation descriptions per class, in order.  ``written`` names how the
# normalizer recomputes the value the leaf must have written.
OP_PLAN = {
    0: (
        {"op": "mtic", "written": "zero"},
        {"op": "mtic", "written": "entry_latch"},
    ),
    1: (
        {"op": "mtc0_status", "written": "entry_status_ie_clear"},
        {"op": "mtc0_status", "written": "entry_status"},
    ),
    2: (
        {"op": "mtic", "written": "zero"},
        {"op": "mtc0_status", "written": "latch0_status_ie_set"},
        {"op": "mtc0_status", "written": "latch0_status"},
        {"op": "mtic", "written": "entry_latch"},
    ),
}


def row_plan():
    """Return the per-kind plan exactly as the layout header defines it."""
    plan = []
    for kind in range(ROW_KIND_COUNT):
        op_class = kind // ORDER_COUNT
        order = kind % ORDER_COUNT
        plan.append(
            {
                "kind": kind,
                "name": ROW_KIND_NAMES[kind],
                "op_class": op_class,
                "op_class_name": OP_CLASS_NAMES[op_class],
                "sample_order": order,
                "sample_order_name": ORDER_NAMES[order],
                "operations": [dict(entry) for entry in OP_PLAN[op_class]],
                "required_stage_flags": (
                    LAYOUT["MSI_STAGE_REQUIRED_FOUR_OPS"]
                    if len(OP_PLAN[op_class]) == 4
                    else LAYOUT["MSI_STAGE_REQUIRED_TWO_OPS"]
                ),
                "required_slot_bits": (
                    LAYOUT["MSI_SLOT_BITS_FOUR_OPS"]
                    if len(OP_PLAN[op_class]) == 4
                    else LAYOUT["MSI_SLOT_BITS_TWO_OPS"]
                ),
            }
        )
    return tuple(plan)


ROW_PLAN = row_plan()


def sha256_file(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()


def logical_source_name(path, profile=None):
    path = pathlib.Path(path)
    if profile is not None and path.resolve() == pathlib.Path(profile).resolve():
        return "docs/hardware-results/" + path.name
    parent = path.parent.name
    if parent in ("llsc_local", "metadata_handshake"):
        return f"tools/psp/{parent}/{path.name}"
    return f"tools/psp/mtic_status_ie_probe/{path.name}"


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
    digest.update(b"settle_nops\0")
    digest.update(LAYOUT["MSI_SETTLE_NOPS"].to_bytes(4, "little"))
    digest.update(b"expected_entry_latch\0")
    digest.update(LAYOUT["MSI_EXPECTED_ENTRY_LATCH"].to_bytes(4, "little"))
    return digest.hexdigest()


def write_header(path, sources, profile):
    text = (
        "#pragma once\n"
        f'#define PSPRECOMP_MTIC_STATUS_IE_PROBE_ID "{PROBE_ID}"\n'
        f'#define PSPRECOMP_MTIC_STATUS_IE_PAYLOAD_VERSION "{PAYLOAD_VERSION}"\n'
        f"#define PSPRECOMP_MTIC_STATUS_IE_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u\n"
        f'#define PSPRECOMP_MTIC_STATUS_IE_SOURCE_BUNDLE_SHA256 "{source_digest(sources, profile)}"\n'
        f'#define PSPRECOMP_MTIC_STATUS_IE_SEQUENCE_WORDS_SHA256 "{sequence_digest()}"\n'
        f'#define PSPRECOMP_MTIC_STATUS_IE_TRACE_PROFILE_SHA256 "{sha256_file(profile)}"\n'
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
        "row_kind_count": ROW_KIND_COUNT,
        "repeat_count": REPEAT_COUNT,
        "row_size_bytes": ROW_SIZE_BYTES,
        "record_size_bytes": RECORD_SIZE_BYTES,
        "settle_nops": LAYOUT["MSI_SETTLE_NOPS"],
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
