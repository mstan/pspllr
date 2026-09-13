#!/usr/bin/env python3
"""Build identity, shared layout parsing and canonical word table.

Every Python consumer in this package (inspector, normalizer, tests) derives
its record offsets, its MMIO address whitelists and its row plan from
``kirk_async_irq_layout.h`` through :data:`LAYOUT` so that the C module, the
assembly leaf and the tooling cannot drift apart.
"""

import argparse
import hashlib
import json
import pathlib
import re

HERE = pathlib.Path(__file__).resolve().parent
LAYOUT_HEADER = HERE / "kirk_async_irq_layout.h"

SCHEMA = "psprecomp.kirk-async-irq-probe.manifest.v3"
PROBE_ID = "psprecomp-kirk-async-irq-v3"
PAYLOAD_VERSION = "3"
PAYLOAD_VERSION_NUMBER = 3
OUTPUT_PATH = "host0:/psprecomp_kirk_async_irq_v3.bin"
MODULE_NAME = b"pspkirkasyncirq"
RECORD_MAGIC = b"PSPKAI03"
LEAF_SYMBOL = "psprecomp_kirk_async_irq_leaf"

_DEFINE = re.compile(r"^#define\s+(KAI_[A-Z0-9_]+)\s+(0[xX][0-9A-Fa-f]+|\d+)\s*$")


def parse_layout(path=LAYOUT_HEADER):
    """Parse the shared layout header into a name -> int mapping."""
    values = {}
    for line in pathlib.Path(path).read_text(encoding="utf-8").splitlines():
        match = _DEFINE.match(line.strip())
        if match is None:
            continue
        name, text = match.groups()
        values[name] = int(text, 0)
    if "KAI_REC_SIZE" not in values or "KAI_ROW_SIZE" not in values:
        raise ValueError(f"{path} does not define the record layout")
    return values


LAYOUT = parse_layout()
RECORD_SIZE_BYTES = LAYOUT["KAI_REC_SIZE"]
ROW_SIZE_BYTES = LAYOUT["KAI_ROW_SIZE"]
ROW_COUNT = LAYOUT["KAI_ROW_COUNT"]
ROW_KIND_COUNT = LAYOUT["KAI_ROW_KIND_COUNT"]
REPEAT_COUNT = LAYOUT["KAI_REPEAT_COUNT"]
END_MAGIC = LAYOUT["KAI_RECORD_END_MAGIC"]
SCHEMA_VERSION = LAYOUT["KAI_SCHEMA_VERSION"]

KIRK_BASE = LAYOUT["KAI_KIRK_BASE"]
INTC_BASE = LAYOUT["KAI_INTC_BASE"]
SYSREG_BASE = LAYOUT["KAI_SYSREG_BASE"]
BUSCLOCK_ADDR = SYSREG_BASE + LAYOUT["KAI_SYSREG_OFF_BUSCLOCK"]

# The complete MMIO contract of the leaf: address -> (name, exact occurrence
# count in the linked leaf).  Anything outside these two tables - a different
# address, a different count, or any MMIO access at all through a register the
# leaf did not pin - is rejected by the static inspector, which evaluates them
# over the real linked instruction words.
MMIO_STORE_WHITELIST = {
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_PHASE"]: ("KIRK_SET_PROCESSING_PHASE", 1),
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_COMMAND"]: ("KIRK_SET_COMMAND", 1),
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_INIT_ASYNC"]:
        ("KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN", 1),
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_END_ASYNC"]:
        ("KIRK_SET_END_ASYNC_PROCESSING_PATTERN", 1),
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_END_PROCESSING"]:
        ("KIRK_SET_END_PROCESSING_PATTERN", 3),
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_SOURCE"]: ("KIRK_SET_SOURCE_ADDR", 1),
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_DEST"]: ("KIRK_SET_DEST_ADDR", 1),
    # Enable before the first KIRK access, then the exact-value restore.
    BUSCLOCK_ADDR: ("SYSCONF_SET_BUS_CLOCK_MASK", 2),
}
MMIO_LOAD_WHITELIST = {
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_RESULT"]: ("KIRK_GET_PROCESSING_RESULT", 10),
    KIRK_BASE + LAYOUT["KAI_KIRK_OFF_STATUS"]:
        ("KIRK_GET_PROCESSING_STATUS_PATTERN", 15),
    INTC_BASE + LAYOUT["KAI_INTC_OFF_MASKED_PENDING"]: ("INTC_BANK0_MASKED_PENDING", 11),
    INTC_BASE + LAYOUT["KAI_INTC_OFF_RAW_PENDING"]: ("INTC_BANK0_RAW_PENDING", 11),
    # before, enable readback, restore readback.
    BUSCLOCK_ADDR: ("SYSCONF_GET_BUS_CLOCK_MASK", 3),
}
MMIO_BASES = {
    KIRK_BASE: "KIRK",
    INTC_BASE: "INTC",
    SYSREG_BASE: "SYSREG",
}
# Any lui immediate landing in this virtual range is treated as an MMIO base
# materialization and must be one of MMIO_BASES.
MMIO_RANGE_LOW = 0xBC000000
MMIO_RANGE_HIGH = 0xC0000000

# Exact privileged/sensitive words the linked leaf must contain, with the exact
# number of occurrences.  Any change to the measured sequence changes the
# sequence digest and is rejected by the static inspector.
# addiu $at,$zero,-(KAI_STATUS_IDLE_MASK + 1): the quiescent-status mask the
# leaf tests the KIRK status word against, at the precondition, at the recovery
# acknowledge and at the final safety gate.  Deriving the word here from the
# layout constant means a silent widening of the mask in either the header or
# the assembly changes the sequence digest and fails static inspection.
STATUS_MASK_WORD = (
    (0x09 << 26) | (0 << 21) | (1 << 16) | ((-1 - LAYOUT["KAI_STATUS_IDLE_MASK"]) & 0xFFFF)
)
STATUS_MASK_SITES = 3

# ori $v0,$v0,KAI_BUSCLOCK_KIRK_BIT and andi $v1,$v0,KAI_BUSCLOCK_KIRK_BIT:
# the only two places the bus-clock bit itself appears as a constant.  Derived
# from the layout so a changed bit number changes the sequence digest.
BUSCLOCK_SET_WORD = (
    (0x0D << 26) | (2 << 21) | (2 << 16) | (LAYOUT["KAI_BUSCLOCK_KIRK_BIT"] & 0xFFFF)
)
BUSCLOCK_TEST_WORD = (
    (0x0C << 26) | (2 << 21) | (3 << 16) | (LAYOUT["KAI_BUSCLOCK_KIRK_BIT"] & 0xFFFF)
)

SEQUENCE_WORDS = {
    "addiu_at_status_idle_mask": (STATUS_MASK_WORD, STATUS_MASK_SITES),
    "ori_v0_busclock_kirk_bit": (BUSCLOCK_SET_WORD, 1),
    "andi_v1_busclock_kirk_bit": (BUSCLOCK_TEST_WORD, 1),
    "mfic_v0": (0x70020024, 11),
    "mfic_v1": (0x70030024, 1),
    "mtic_zero": (0x70000026, 1),
    "mtic_t5": (0x700D0026, 1),
    "mfc0_v0_config": (0x40028000, 1),
    "mfc0_v0_cause": (0x40026800, 9),
    "mfc0_v0_status": (0x40026000, 9),
    "mfc0_v0_count": (0x40024800, 11),
    "mfc0_v1_count": (0x40034800, 1),
    "mfc0_a3_count": (0x40074800, 1),
}

# One entry per row kind, read straight out of the layout header so the C
# table, the assembly leaf's inputs and this table cannot disagree.
ROW_KIND_NAMES = (
    "firmware",
    "arm_zero",
    "arm_one",
    "partial_ack",
    "superset_ack",
    "polled",
)


def row_plan():
    """Return the per-kind plan exactly as the layout header defines it."""
    plan = []
    for kind in range(ROW_KIND_COUNT):
        prefix = f"KAI_PLAN{kind}_"
        plan.append(
            {
                "kind": kind,
                "name": ROW_KIND_NAMES[kind],
                "arm_enable": LAYOUT[prefix + "ARM_ENABLE"],
                "arm_value": LAYOUT[prefix + "ARM_VALUE"],
                "ack_fixed_enable": LAYOUT[prefix + "ACK_FIXED_ENABLE"],
                "ack_fixed_value": LAYOUT[prefix + "ACK_FIXED_VALUE"],
                "ack_status_enable": LAYOUT[prefix + "ACK_STATUS_ENABLE"],
                "end_async_enable": LAYOUT[prefix + "END_ASYNC_ENABLE"],
                "end_async_value": LAYOUT[prefix + "END_ASYNC_VALUE"],
            }
        )
    return tuple(plan)


ROW_PLAN = row_plan()


def guard_word(kind, index):
    """Reproduce kai_guard_word() from main.c exactly."""
    base = LAYOUT["KAI_GUARD_BASE"] | (kind << 8) | index
    return (base ^ LAYOUT["KAI_GUARD_XOR"]) & 0xFFFFFFFF


def input_data():
    """The fixed 64-byte SHA-1 input, byte for byte as main.c writes it."""
    step = LAYOUT["KAI_INPUT_STEP"]
    bias = LAYOUT["KAI_INPUT_BIAS"]
    return bytes((index * step + bias) & 0xFF for index in range(LAYOUT["KAI_INPUT_BYTES"]))


def input_block():
    """The complete KIRK command-11 source block: 4-byte length then data.

    refs/uofw/src/kirk/kirk-rom.c:2291-2301 reads four bytes from HW_CPU_SRC
    and byteswaps them into SIZE, then hashes SIZE bytes from HW_CPU_SRC + 4.
    KIRK's core is big endian (kirk-rom.c:5), so the byteswap turns the word
    the little-endian CPU stored back into its numeric value: from the CPU's
    side the header is a plain native u32.  libkirk agrees
    (jpcsp .../libkirk/KirkEngine.java:1032-1047 with the little-endian
    Utilities.read32 at .../libkirk/Utilities.java:69-71).
    """
    data = input_data()
    return len(data).to_bytes(4, "little") + data


def expected_sha1():
    return hashlib.sha1(input_data()).digest()


def sha256_file(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()


def logical_source_name(path, profile=None):
    path = pathlib.Path(path)
    if profile is not None and path.resolve() == pathlib.Path(profile).resolve():
        return "docs/hardware-results/" + path.name
    parent = path.parent.name
    if parent in ("llsc_local", "metadata_handshake"):
        return f"tools/psp/{parent}/{path.name}"
    return f"tools/psp/kirk_async_irq_probe/{path.name}"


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
    for address in sorted(MMIO_STORE_WHITELIST):
        name, count = MMIO_STORE_WHITELIST[address]
        digest.update(b"store\0")
        digest.update(name.encode("ascii"))
        digest.update(b"\0")
        digest.update(address.to_bytes(4, "little"))
        digest.update(count.to_bytes(4, "little"))
    for address in sorted(MMIO_LOAD_WHITELIST):
        name, count = MMIO_LOAD_WHITELIST[address]
        digest.update(b"load\0")
        digest.update(name.encode("ascii"))
        digest.update(b"\0")
        digest.update(address.to_bytes(4, "little"))
        digest.update(count.to_bytes(4, "little"))
    return digest.hexdigest()


def c_byte_initializer(data):
    return "{" + ", ".join(f"0x{byte:02X}" for byte in data) + "}"


def write_header(path, sources, profile):
    text = (
        "#pragma once\n"
        f'#define PSPRECOMP_KIRK_ASYNC_IRQ_PROBE_ID "{PROBE_ID}"\n'
        f'#define PSPRECOMP_KIRK_ASYNC_IRQ_PAYLOAD_VERSION "{PAYLOAD_VERSION}"\n'
        f"#define PSPRECOMP_KIRK_ASYNC_IRQ_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u\n"
        f'#define PSPRECOMP_KIRK_ASYNC_IRQ_SOURCE_BUNDLE_SHA256 "{source_digest(sources, profile)}"\n'
        f'#define PSPRECOMP_KIRK_ASYNC_IRQ_SEQUENCE_WORDS_SHA256 "{sequence_digest()}"\n'
        f'#define PSPRECOMP_KIRK_ASYNC_IRQ_TRACE_PROFILE_SHA256 "{sha256_file(profile)}"\n'
        f"#define PSPRECOMP_KIRK_ASYNC_IRQ_EXPECTED_SHA1 {c_byte_initializer(expected_sha1())}\n"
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
        "output_path": OUTPUT_PATH,
        "expected_sha1": expected_sha1().hex(),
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
