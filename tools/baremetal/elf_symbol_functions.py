#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Export bounded ELF function-symbol evidence for offline compiler checks.

Requires developer-only pyelftools. Output contains private program metadata;
keep it alongside the input, outside version control. No code is executed or
registered. Address interpretation is explicit: PSP debug files can retain
section-relative st_value even when e_type is ET_SCE_PRX rather than ET_REL.
"""
from __future__ import annotations

import argparse
from collections import Counter
import hashlib
from io import BytesIO
import json
from pathlib import Path

from elftools.elf.elffile import ELFFile


def extract(data: bytes, base: int, symbol_values: str) -> dict:
    if type(base) is not int or not 0 <= base <= 0xffffffff or base & 3:
        raise ValueError('Require an aligned unsigned 32-bit load bias')
    if symbol_values not in ('section-relative', 'virtual'):
        raise ValueError('Select section-relative or virtual symbol values')
    elf = ELFFile(BytesIO(data))
    if elf.elfclass != 32 or not elf.little_endian or elf['e_machine'] != 'EM_MIPS':
        raise ValueError('Require little-endian ELF32 MIPS')
    if elf['e_type'] not in ('ET_EXEC', 0xffa0):
        raise ValueError('Require an executable or PSP PRX with PT_LOAD evidence')
    sections = list(elf.iter_sections())
    loads = [s for s in elf.iter_segments() if s['p_type'] == 'PT_LOAD']
    table = elf.get_section_by_name('.symtab')
    if table is None or table['sh_type'] != 'SHT_SYMTAB':
        raise ValueError('Require a function symbol table')
    groups = {}
    rejected = Counter()
    total = 0
    for symbol in table.iter_symbols():
        if symbol['st_info']['type'] != 'STT_FUNC':
            continue
        total += 1
        index = symbol['st_shndx']
        if not isinstance(index, int) or not 0 < index < len(sections):
            rejected['undefined_or_special_section'] += 1
            continue
        section = sections[index]
        if section['sh_type'] != 'SHT_PROGBITS' or section['sh_flags'] & 6 != 6:
            rejected['not_allocated_executable_bytes'] += 1
            continue
        size = symbol['st_size']
        if not size:
            rejected['zero_size_no_inferred_boundary'] += 1
            continue
        start = symbol['st_value'] + (section['sh_addr'] if symbol_values == 'section-relative' else 0)
        offset = start - section['sh_addr']
        if start & 3 or size & 3 or not 0 <= offset < offset + size <= section['sh_size']:
            rejected['unaligned_or_outside_section'] += 1
            continue
        file_offset = section['sh_offset'] + offset
        if not 0 <= file_offset < file_offset + size <= len(data):
            rejected['outside_file'] += 1
            continue
        overlapping = [s for s in loads if start < s['p_vaddr'] + s['p_memsz'] and
                       s['p_vaddr'] < start + size]
        owners = [s for s in overlapping if s['p_flags'] & 1 and
                  s['p_vaddr'] <= start < start + size <= s['p_vaddr'] + s['p_filesz'] and
                  s['p_filesz'] <= s['p_memsz'] and
                  s['p_offset'] + start - s['p_vaddr'] == file_offset]
        if len(overlapping) != 1 or len(owners) != 1:
            rejected['not_one_executable_file_backed_load'] += 1
            continue
        address = base + start
        if not 0 <= address < address + size <= 0x100000000:
            rejected['address_wrap'] += 1
            continue
        origin = dict(name=symbol.name, section=section.name, section_index=index,
                      value=symbol['st_value'], size=size, binding=symbol['st_info']['bind'])
        groups.setdefault(address, []).append(origin)

    functions = []
    for address, origins in sorted(groups.items()):
        if len({o['size'] for o in origins}) != 1:
            rejected['conflicting_alias_extent'] += len(origins)
            continue
        origins.sort(key=lambda o: (o['name'], o['section_index'], o['value']))
        names = sorted({o['name'] for o in origins})
        size = origins[0]['size']
        functions.append(dict(addr=f'{address:08x}', name=names[0], aliases=names,
                              ranges=[[f'{address:08x}', f'{address + size - 1:08x}']],
                              origins=origins))
    accepted = sum(len(f['origins']) for f in functions)
    if accepted + sum(rejected.values()) != total:
        raise AssertionError('Symbol accounting does not reconcile')
    return dict(schema='psprecomp.elf-symbol-functions.v1',
                input_sha256=hashlib.sha256(data).hexdigest(), input_bytes=len(data),
                image_base=f'{base:08x}', symbol_values=symbol_values,
                functions=functions, jumptables=[],
                summary=dict(function_symbols=total, accepted_symbols=accepted,
                             unique_entries=len(functions), rejected=dict(sorted(rejected.items()))),
                limitations=['Symbol evidence only; no reachability or hardware-correctness claim.',
                             'Explicit extents only; no inferred sizes or jump tables.',
                             'Overlapping entries remain separate; interior entries do not cap other extents.',
                             'DWARF addresses require separate debug-relocation qualification.'])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    parser.add_argument('--base', required=True, type=lambda v: int(v, 0), help='Additive load bias; use 0 for ET_EXEC at linked addresses')
    parser.add_argument('--symbol-values', required=True, choices=['section-relative', 'virtual'])
    parser.add_argument('--output', required=True, type=Path, help='New private output; never overwrites')
    args = parser.parse_args()
    result = extract(args.elf.read_bytes(), args.base, args.symbol_values)
    with args.output.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print(json.dumps(result['summary'], sort_keys=True))


if __name__ == '__main__':
    main()
