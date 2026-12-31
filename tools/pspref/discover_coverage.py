# SPDX-License-Identifier: GPL-3.0-only
"""Derive a compilation coverage guide from original modules, without a route.

Roots are module entries, exported functions and relocation-backed code
pointers: R_MIPS_32 words and HI16/LO16 pairs whose relocated value lands in an
executable section. Linkers may also place code in writable data (static
initializers, for example). A pointer there is a root only when its closure holds
an instruction-format relocation (R_MIPS_26, HI16 or LO16, which patch instruction
fields and never data words) and rejects no path. The closure follows direct control flow through executable file-backed
segments with both branch outcomes and every delay slot. Register-indirect targets
are covered only when a relocation proves them; they are never guessed from
patterns. The guide holds addresses and extents only. Instruction words always
come from the player input.

A root that decodes to an invalid instruction rejects just that path and is
reported, so a pointer to data inside an executable section stays uncompiled
and keeps the counted interpreter path.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess

PSPREL = 0x700000A0
MAX_SPAN = 1024  # Matches the reached-block selection's bounded group size.


def sections(elf):
    """Section table of a plaintext PRX: (name, type, flags, address, offset, size, info)."""
    header = struct.unpack_from('<HHIIIIIHHHHHH', elf, 16)
    offset, entry, count, names = header[5], header[10], header[11], header[12]
    if not offset or count < 2:
        return []
    rows = [struct.unpack_from('<10I', elf, offset + entry * i) for i in range(count)]
    base = rows[names][4]
    return [(elf[base + r[0]:elf.index(b'\0', base + r[0])].decode('ascii', 'replace'),
             r[1], r[2], r[3], r[4], r[5], r[7]) for r in rows]


def within(ranges):
    return lambda a: a % 4 == 0 and any(s <= a and a + 4 <= s + n for s, n in ranges)


def segment_ranges(metadata):
    return [(s['address'], s['file_bytes']) for s in metadata['segments'] if s['flags'] & 1 and s['file_bytes']]


def executable_ranges(metadata, table):
    ranges = [(metadata['address'] + s[3], s[5]) for s in table
              if s[1] == 1 and s[2] & 6 == 6 and s[5]]
    if not ranges:  # Sectionless module: its executable file-backed segments.
        ranges = segment_ranges(metadata)
    if not ranges:
        raise ValueError('Module has no executable bytes: ' + metadata['name'])
    return ranges


def relocation_pointers(elf, table, metadata, image, inside):
    """Relocated values addressing executable bytes, pointer sites and instruction sites."""
    header = struct.unpack_from('<HHIIIIIHHHHHH', elf, 16)
    programs = [struct.unpack_from('<8I', elf, header[4] + header[8] * i) for i in range(header[9])]
    base = metadata['address']
    word = lambda address: struct.unpack_from('<I', image, address - base)[0]
    found, sites, instructions, seen = set(), set(), set(), False
    for section in table:
        if section[1] != PSPREL:
            continue
        seen = True
        if section[6] >= len(table) or not table[section[6]][2] & 2:
            continue
        pending = []
        for at in range(section[4], section[4] + section[5], 8):
            offset, info = struct.unpack_from('<II', elf, at)
            kind, segment = info & 255, info >> 8 & 255
            address = base + programs[segment][2] + offset
            if kind == 2:
                value = word(address) if address % 4 == 0 else 0
                sites.add(address)
                if inside(value):
                    found.add(value)
            if kind in (4, 5, 6):
                instructions.add(address)
            if kind == 5:
                pending.append(address)
            elif kind == 6 and pending:
                low = word(address)
                if low >> 26 == 9:  # addiu materializes an address; loads read data.
                    signed = (low & 0xffff) - (0x10000 if low & 0x8000 else 0)
                    for high in pending:
                        value = ((word(high) << 16) + signed) & 0xffffffff
                        if inside(value):
                            found.add(value)
                pending = []
    return found, sites, instructions, seen


def close(decoder, image, base, ranges, roots, data_words):
    """Closure over direct control flow. Returns compiled addresses and rejects."""
    inside = within(ranges)
    reached, rejected, stack = set(), {}, sorted(roots, reverse=True)
    while stack:
        pc = stack.pop()
        while inside(pc) and pc not in reached:
            instruction = decoder.decode(struct.unpack_from('<I', image, pc - base)[0], pc)
            if instruction.op == 'invalid' or pc in data_words:
                rejected[pc] = 'relocated data' if pc in data_words else 'invalid instruction'
                break
            reached.add(pc)
            if not instruction.has_delay_slot:
                if instruction.op == 'break':
                    break
                pc += 4
                continue
            slot = pc + 4
            if not inside(slot):
                rejected[pc] = 'delay slot outside executable bytes'
                break
            reached.add(slot)
            if instruction.flow in (decoder.BRANCH, decoder.JUMP, decoder.CALL):
                stack.append(instruction.target)
            # A linked jump returns; an unlinked jump or register jump does not.
            if instruction.flow == decoder.BRANCH or instruction.link:
                pc += 8
                # The slot may already be a reached block; the return point is new.
                continue
            break
    return reached, rejected


def spans(reached):
    """Contiguous extents, cut at the bounded size without splitting a delay slot."""
    result = []
    for pc in sorted(reached):
        if result and pc == result[-1][0] + result[-1][1] and result[-1][1] < MAX_SPAN:
            result[-1][1] += 4
        else:
            result.append([pc, 4])
    # A control instruction at a cut needs its delay word in the same extent.
    return [(pc, size + 4 if pc + size in reached else size) for pc, size in result]


def analyse(decoder, spec, folder):
    metadata = json.loads((folder / 'module.json').read_text())
    if metadata['address'] != spec['address']:
        raise ValueError('Relocated module address differs: ' + spec['input'])
    elf, image = (folder / 'module.elf').read_bytes(), (folder / 'module.bin').read_bytes()
    table = sections(elf)
    ranges = executable_ranges(metadata, table)
    inside, segments = within(ranges), segment_ranges(metadata)
    pointers, sites, instructions, relocations = relocation_pointers(elf, table, metadata, image, within(segments))
    direct = {address for library in metadata['exports'] for _, address in library['functions']}
    if metadata['entry'] != 0xffffffff:
        direct.add(metadata['entry'])
    direct = {a for a in direct if inside(a)}
    embedded = set()
    for pointer in pointers:
        if not inside(pointer):
            path, bad = close(decoder, image, metadata['address'], segments, {pointer}, sites)
            if not bad and path & instructions:
                embedded.add(pointer)
    pointers = {a for a in pointers if inside(a)}
    reached, rejected = close(decoder, image, metadata['address'], segments, direct | pointers | embedded, sites)
    total = sum(size for _, size in ranges)
    missed = [a for start, size in ranges for a in range(start, start + size - 3, 4)
              if a not in reached and struct.unpack_from('<I', image, a - metadata['address'])[0]]
    report = dict(name=metadata['name'], executable_bytes=total, entry_and_export_roots=len(direct),
        relocation_roots=len(pointers), relocation_evidence=relocations, compiled_bytes=4 * len(reached),
        data_section_roots=len(embedded), data_section_bytes=4 * sum(not inside(a) for a in reached),
        uncovered_nonzero_words=len(missed), rejected={hex(k): v for k, v in sorted(rejected.items())},
        module_sha256=hashlib.sha256(image).hexdigest())
    module = dict(name=metadata['name'], address=metadata['address'], size=metadata['size'], input=spec['input'])
    groups = [dict(module=metadata['name'], address=pc, size=size) for pc, size in spans(reached)]
    return module, groups, report


def guide(modules, groups, *, block_jobs=False):
    """The guide's text. Block jobs replace scalar jobs, and only when they are asked for."""
    return dict(schema='pspllr.recompile-coverage.v1',
        meaning='Compilation address/extent guide only; every instruction word comes from the player input',
        scope='whole', limit=1, scalar_jobs=not block_jobs, **(dict(block_jobs=True) if block_jobs else {}),
        modules=modules, groups=groups,
        provenance='Static discovery from entry, export and relocation evidence; no instruction bytes')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', type=Path, required=True, help='Original external ISO, read-only')
    parser.add_argument('--module', action='append', required=True, metavar='PATH@ADDRESS',
                        help='ISO module path and its runtime load address; repeat per module')
    parser.add_argument('--cache', type=Path, required=True)
    parser.add_argument('--toolchain', type=Path, default=Path('C:/msys64/mingw64' if os.name == 'nt' else '/usr'))
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--output', type=Path, required=True, help='Coverage guide: addresses and extents only')
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--block-jobs', action='store_true',
                        help='Select block jobs instead of scalar jobs (docs/PSPLLR_BLOCK_JOBS_RESULTS.md)')
    args = parser.parse_args()
    from game_input import Iso
    from image_source import open_image
    from input_generate import build_loader
    from native_build import donor_source
    from xmb_aot import donor
    cache = args.cache.resolve()
    engine = Path(__file__).resolve().parents[2]
    temporary = cache / 'tmp'
    temporary.mkdir(parents=True, exist_ok=True)
    (cache / 'logs').mkdir(exist_ok=True)
    os.environ.update(TEMP=str(temporary), TMP=str(temporary))
    os.environ.setdefault('PSPLLR_BUILD_LOG', str(cache / 'logs/discovery.log'))
    decoder = donor(Path(__file__).resolve().parent / 'third_party/allegrex-compiler')[0]
    loader, env = build_loader(engine, donor_source(), cache, args.toolchain, args.jobs)
    modules, groups, reports = [], [], []
    with open_image(args.image) as source:
        image_sha, iso = source.sha256(), Iso(source)
        for index, item in enumerate(args.module):
            path, _, address = item.rpartition('@')
            raw = iso.file(path, 64 * 1024 * 1024)
            folder = cache / 'discovery' / hashlib.sha256(raw + address.encode()).hexdigest()
            folder.mkdir(parents=True, exist_ok=True)
            (folder / 'input.prx').write_bytes(raw)
            subprocess.run([str(loader), str(folder / 'input.prx'), str(folder), address],
                           env=env, check=True, capture_output=True)
            module, found, report = analyse(decoder, dict(input=path, address=int(address, 0)), folder)
            modules.append(module); groups.extend(found); reports.append(report)
    if len({m['name'] for m in modules}) != len(modules):
        raise ValueError('Duplicate module name')
    if not 0 < len(groups) <= 32768:
        raise ValueError('Coverage guide exceeds the supported group count')
    args.output.write_text(json.dumps(guide(modules, groups, block_jobs=args.block_jobs), separators=(',', ':')) + '\n', encoding='utf-8')
    args.report.write_text(json.dumps(dict(schema='pspllr.static-discovery.v1', input_sha256=image_sha,
        groups=len(groups), modules=reports), indent=1) + '\n', encoding='utf-8')
    for row in reports:
        print(row['name'], 'compiled', row['compiled_bytes'] - row['data_section_bytes'], 'of', row['executable_bytes'],
              'executable-section bytes and', row['data_section_bytes'], 'data-section bytes;',
              row['uncovered_nonzero_words'], 'uncovered nonzero words;', len(row['rejected']), 'rejected paths')
    print('groups', len(groups))


if __name__ == '__main__':
    main()
