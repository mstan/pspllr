#!/usr/bin/env python3
"""Reproduce the locked 14-PRX Allegrex instruction burndown census."""

import argparse
import importlib.util
import json
import pathlib
import struct
import sys


PROGRAMS = (
    "cpu_alu/cpu_alu.prx",
    "cpu_alu/cpu_branch.prx",
    "cpu_alu/cpu_branch2.prx",
    "fpu/fcr.prx",
    "fpu/fpu.prx",
    "lsu/lsu.prx",
    "vfpu/colors.prx",
    "vfpu/convert.prx",
    "vfpu/gum.prx",
    "vfpu/matrix.prx",
    "vfpu/prefixes.prx",
    "vfpu/vavg.prx",
    "vfpu/vector.prx",
    "vfpu/vregs.prx",
)


def load_spec(path):
    module_spec = importlib.util.spec_from_file_location("census_isa", path)
    if module_spec is None or module_spec.loader is None:
        raise ValueError("cannot load ISA specification")
    module = importlib.util.module_from_spec(module_spec)
    sys.modules[module_spec.name] = module
    module_spec.loader.exec_module(module)
    return module


def text_words(path):
    data = path.read_bytes()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise ValueError("expected ELF32 little-endian PRX: %s" % path)
    section_offset = struct.unpack_from("<I", data, 32)[0]
    section_size, section_count, string_index = struct.unpack_from(
        "<HHH", data, 46)
    if section_size < 40 or string_index >= section_count:
        raise ValueError("invalid ELF section table: %s" % path)
    sections = [
        struct.unpack_from("<IIIIIIIIII", data,
                           section_offset + index * section_size)
        for index in range(section_count)
    ]
    strings = sections[string_index]
    names = data[strings[4]:strings[4] + strings[5]]
    found = False
    for section in sections:
        end = names.find(b"\0", section[0])
        if end < 0:
            raise ValueError("unterminated ELF section name: %s" % path)
        if names[section[0]:end] != b".text":
            continue
        found = True
        if section[5] % 4 != 0:
            raise ValueError("non-word-sized .text section: %s" % path)
        text = data[section[4]:section[4] + section[5]]
        if len(text) != section[5]:
            raise ValueError("truncated .text section: %s" % path)
        for offset in range(0, len(text), 4):
            yield struct.unpack_from("<I", text, offset)[0]
    if not found:
        raise ValueError("missing .text section: %s" % path)


def census(corpus_root, isa_path):
    spec = load_spec(isa_path)
    rows_by_primary = {opcode: [] for opcode in range(64)}
    for row in spec.ROWS:
        if "main" in row.profiles:
            rows_by_primary[row.match >> 26].append(row)
    readiness = {name: 0 for name in spec.READINESS}
    readiness["unknown"] = 0
    mnemonics = {}
    total = 0
    for relative in PROGRAMS:
        for word in text_words(corpus_root / relative):
            total += 1
            matches = [row for row in rows_by_primary[word >> 26]
                       if word & row.mask == row.match]
            if len(matches) > 1:
                raise ValueError("ambiguous decode for %08x" % word)
            if not matches:
                readiness["unknown"] += 1
                continue
            row = matches[0]
            readiness[row.readiness] += 1
            mnemonics[row.name] = mnemonics.get(row.name, 0) + 1
    return {
        "mnemonics": dict(sorted(mnemonics.items())),
        "programs": list(PROGRAMS),
        "readiness": readiness,
        "schema": "psprecomp.allegrex-instruction-census.v1",
        "total_words": total,
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("corpus_root", type=pathlib.Path)
    parser.add_argument("isa_spec", type=pathlib.Path)
    arguments = parser.parse_args()
    print(json.dumps(census(arguments.corpus_root, arguments.isa_spec),
                     indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
