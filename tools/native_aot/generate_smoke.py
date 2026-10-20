#!/usr/bin/env python3
"""Create the small, self-authored PSP PRX used by the AOT bridge smoke."""

from __future__ import annotations

import argparse
import struct
from pathlib import Path

BASE = 0x08804000
STUB_BASE = BASE + 0x20000


def i_type(op: int, rs: int, rt: int, immediate: int) -> int:
    return ((op & 0x3F) << 26) | ((rs & 0x1F) << 21) | ((rt & 0x1F) << 16) | (immediate & 0xFFFF)


def r_type(rs: int, rt: int, rd: int, funct: int, shamt: int = 0) -> int:
    return ((rs & 0x1F) << 21) | ((rt & 0x1F) << 16) | ((rd & 0x1F) << 11) | ((shamt & 0x1F) << 6) | (funct & 0x3F)


def j_type(op: int, target: int) -> int:
    return ((op & 0x3F) << 26) | ((target >> 2) & 0x03FFFFFF)


def guest_prx() -> bytes:
    # The guest deliberately keeps s0-s7 untouched.  The host seeds them with
    # sentinels and checks that the generated AOT path and service boundary do
    # not corrupt callee-saved arguments.
    alloc, head, free, max_free, total_free = (STUB_BASE + offset for offset in (0x180, 0x188, 0x190, 0x198, 0x1A0))
    words = [
        i_type(0x09, 0, 4, 2),                 # addiu a0,zero,2
        i_type(0x0F, 0, 5, 0x0880),             # lui   a1,0x0880
        i_type(0x0D, 5, 5, 0x4120),             # ori   a1,a1,0x4120
        i_type(0x09, 0, 6, 0),                 # addiu a2,zero,0
        i_type(0x09, 0, 7, 0x100),             # addiu a3,zero,0x100
        i_type(0x09, 0, 8, 0),                 # addiu t0,zero,0
        j_type(3, alloc), 0,                   # jal import, delay slot
        r_type(2, 0, 9, 0x25),                 # or t1,v0,zero
        r_type(9, 0, 4, 0x25),                 # or a0,t1,zero
        j_type(3, head), 0,
        r_type(2, 0, 10, 0x25),                # or t2,v0,zero
        i_type(0x0F, 0, 11, 0x1234),           # lui t3,0x1234
        i_type(0x0D, 11, 11, 0x5678),          # ori t3,t3,0x5678
        i_type(0x2B, 10, 11, 0),               # sw t3,0(t2)
        i_type(0x23, 10, 12, 0),               # lw t4,0(t2)
        r_type(12, 0, 13, 0x25),               # or t5,t4,zero
        r_type(9, 0, 4, 0x25),                 # or a0,t1,zero
        j_type(3, free), 0,
        j_type(3, max_free), 0,
        r_type(2, 0, 14, 0x25),                # or t6,v0,zero
        j_type(3, total_free), 0,
        r_type(2, 0, 15, 0x25),                # or t7,v0,zero
        j_type(2, BASE + 0xC0), 0,             # helper restores v0 and returns
    ]
    data = bytearray(0x20500)
    struct.pack_into("<" + "I" * len(words), data, 0, *words)
    struct.pack_into("<6I", data, 0xC0,
                     i_type(0x0F, 0, 24, 0x0BAD),
                     i_type(0x0D, 24, 24, 0xF00C),
                     r_type(24, 0, 31, 0x25),
                     r_type(13, 0, 2, 0x25),
                     r_type(31, 0, 0, 0x08), 0)
    data[0x100:0x112] = b"SysMemUserForUser\0"
    data[0x120:0x126] = b"smoke\0"
    struct.pack_into("<5I", data, 0x140,
                     0x237DBD4F, 0x9D9A5BA1, 0xB6D61D02,
                     0xF919F628, 0xA291F107)
    for offset in (0x180, 0x188, 0x190, 0x198, 0x1A0):
        struct.pack_into("<2I", data, 0x20000 + offset, 0x03E00008, 0x0000000C)
    # The donor analyzer consumes the standard module-info section followed by
    # one 20-byte import-library record.  All pointers are guest addresses.
    data[0x204:0x20A] = b"smoke\0"
    struct.pack_into("<5I", data, 0x220, 0, 0, 0, BASE + 0x280,
                     BASE + 0x294)
    struct.pack_into("<I", data, 0x280, BASE + 0x100)
    data[0x288] = 5
    struct.pack_into("<H", data, 0x28A, 5)
    struct.pack_into("<I", data, 0x28C, BASE + 0x140)
    struct.pack_into("<I", data, 0x290, STUB_BASE + 0x180)

    names = b"\0.text\0.data\0.lib.stub\0.sceModuleInfo\0.shstrtab\0"
    names_offset = 0x20E00
    section_table_offset = 0x21000
    output = bytearray(section_table_offset + 6 * 40)
    output[:16] = b"\x7fELF\x01\x01\x01" + bytes(9)
    struct.pack_into("<HHIIIIIHHHHHH", output, 16,
                     0xFFA0, 8, 1, 0, 52, section_table_offset, 0, 52, 32, 1, 40, 6, 5)
    struct.pack_into("<8I", output, 52, 1, 0x100, 0, 0, len(data), len(data), 7, 0x10)
    output[0x100:0x100 + len(data)] = data
    output[names_offset:names_offset + len(names)] = names
    for index, (name, kind, flags, address, offset, size) in enumerate([
        (1, 1, 6, 0, 0x100, 0x100),
        (7, 1, 3, 0x100, 0x200, 0x100),
        (13, 1, 2, 0x280, 0x380, 20),
        (23, 1, 2, 0x200, 0x300, 52),
        (38, 3, 0, 0, names_offset, len(names)),
    ], 1):
        struct.pack_into("<10I", output, section_table_offset + 40 * index,
                         name, kind, flags, address, offset, size, 0, 0, 4, 0)
    return bytes(output)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(guest_prx())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
