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
import struct

from elftools.elf.elffile import ELFFile


def relocation_code_pointers(data: bytes, base: int) -> dict:
    """Find section-backed PSP R_MIPS_32 code pointers without consulting symbols.

    These are block candidates, never automatically function-walk roots. Only
    allocated non-executable source bytes and executable target bytes qualify.
    Overlapping relocation writes are excluded rather than partially relocated.
    """
    if type(base) is not int or base & 3 or not 0 <= base <= 0xffffffff:
        raise ValueError('Require an aligned unsigned 32-bit load bias')
    elf = ELFFile(BytesIO(data))
    if elf.elfclass != 32 or not elf.little_endian or elf['e_machine'] != 'EM_MIPS' or elf['e_type'] != 0xffa0:
        raise ValueError('Pointer discovery requires little-endian ELF32 PSP PRX')
    segments = list(elf.iter_segments())
    loads = [s for s in segments if s['p_type'] == 'PT_LOAD']
    for s in loads:
        if (s['p_filesz'] > s['p_memsz'] or s['p_offset'] + s['p_filesz'] > len(data) or
                base + s['p_vaddr'] + s['p_memsz'] > 0x100000000):
            raise ValueError('Invalid pointer-discovery PT_LOAD bounds')
    for n, left in enumerate(loads):
        for right in loads[n+1:]:
            if left['p_memsz'] and right['p_memsz'] and left['p_vaddr'] < right['p_vaddr'] + right['p_memsz'] and right['p_vaddr'] < left['p_vaddr'] + left['p_memsz']:
                raise ValueError('Overlapping pointer-discovery PT_LOAD extents')
    if any(s['p_type'] in (0x700000a0, 0x700000a1) for s in segments):
        raise ValueError('Only section-backed PSP relocations are supported here')
    sections = list(elf.iter_sections())
    records = []; writes = Counter()
    for section_index, section in enumerate(sections):
        if section['sh_type'] != 0x700000a0:
            continue
        if section['sh_size'] % 8 or section['sh_entsize'] != 8:
            raise ValueError('Invalid PSP relocation record size')
        if section['sh_offset'] + section['sh_size'] > len(data):
            raise ValueError('PSP relocation records exceed the file')
        for offset in range(0, section['sh_size'], 8):
            site_offset, info = struct.unpack_from('<II', data, section['sh_offset'] + offset)
            kind, source_index, target_index = info & 255, (info >> 8) & 255, (info >> 16) & 255
            if kind in (0, 7):
                continue
            if any(i >= len(segments) or segments[i]['p_type'] != 'PT_LOAD' for i in (source_index, target_index)):
                raise ValueError('PSP relocation references a non-load program header')
            source = segments[source_index]
            if site_offset + 4 > source['p_memsz']:
                raise ValueError('PSP relocation write exceeds source segment')
            site = source['p_vaddr'] + site_offset
            writes.update(range(site, site + 4))
            if kind == 2:
                records.append((section_index, offset // 8, site, site_offset, source_index, target_index))
    rejected = Counter(); candidates = []
    for section_index, record_index, site, site_offset, source_index, target_index in records:
        source = segments[source_index]
        source_sections = [s for s in sections if s['sh_type'] == 'SHT_PROGBITS' and s['sh_flags'] & 2 and
                           s['sh_addr'] <= site < site + 4 <= s['sh_addr'] + s['sh_size'] and
                           s['sh_offset'] + site - s['sh_addr'] == source['p_offset'] + site_offset]
        if site_offset + 4 > source['p_filesz'] or len(source_sections) != 1 or source_sections[0]['sh_flags'] & 4:
            rejected['not_file_backed_noncode_source'] += 1
            continue
        if any(writes[a] != 1 for a in range(site, site + 4)):
            rejected['overlapping_relocation_write'] += 1
            continue
        addend = struct.unpack_from('<I', data, source['p_offset'] + site_offset)[0]
        target_relative = (addend + base + segments[target_index]['p_vaddr']) & 0xffffffff
        target_relative -= base
        target_sections = [s for s in sections if s['sh_type'] == 'SHT_PROGBITS' and s['sh_flags'] & 6 == 6 and
                           s['sh_addr'] <= target_relative < target_relative + 4 <= s['sh_addr'] + s['sh_size']]
        target_loads = [s for s in loads if s['p_flags'] & 1 and
                        s['p_vaddr'] <= target_relative < target_relative + 4 <= s['p_vaddr'] + s['p_filesz']]
        if (target_relative & 3 or len(target_sections) != 1 or len(target_loads) != 1 or
                target_sections[0]['sh_offset'] + target_relative - target_sections[0]['sh_addr'] !=
                target_loads[0]['p_offset'] + target_relative - target_loads[0]['p_vaddr']):
            rejected['not_aligned_executable_file_bytes'] += 1
            continue
        candidates.append(dict(site=f'{base + site:08x}', target=f'{base + target_relative:08x}',
                               source_section=source_sections[0].name,
                               relocation_section_index=section_index, relocation_record_index=record_index,
                               source_program_header=source_index, address_program_header=target_index))
    candidates.sort(key=lambda c: (c['target'], c['site'], c['relocation_section_index'], c['relocation_record_index']))
    if len(candidates) + sum(rejected.values()) != len(records):
        raise AssertionError('Pointer accounting does not reconcile')
    return dict(candidates=candidates, r32_records=len(records), rejected=dict(sorted(rejected.items())),
                unique_targets=len({c['target'] for c in candidates}),
                authority='Relocation-backed block candidates; no automatic function boundaries or registration')


def extract(data: bytes, base: int, symbol_values: str) -> dict:
    if data[:4]!=b'\x7fELF':
        raise ValueError('Require a plaintext ELF; encrypted PSP executables and containers need prior unpacking/decryption')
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
    parser.add_argument('--relocation-pointers', action='store_true', help='Also export symbol-independent PSP R_MIPS_32 block candidates')
    parser.add_argument('--dwarf', action='store_true', help='Also export explicitly normalized DWARF ranges and structure evidence')
    args = parser.parse_args()
    data = args.elf.read_bytes()
    result = extract(data, args.base, args.symbol_values)
    if args.relocation_pointers:
        result['relocation_pointers'] = relocation_code_pointers(data, args.base)
    if args.dwarf:
        from dwarf_evidence import inspect_dwarf
        result['dwarf'] = inspect_dwarf(data, args.symbol_values)
    with args.output.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print(json.dumps(result['summary'], sort_keys=True))


if __name__ == '__main__':
    main()
