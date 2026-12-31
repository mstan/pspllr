#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Emit one private straight-line firmware leaf into the pinned donor core.

No firmware bytes or derived translation are distributed. Input is a private
debugger discovery receipt. Unsupported instructions reject before mutation.
The emitted source uses the existing replacement dispatcher and memory domain;
it neither interprets guest instructions nor creates another kernel.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import json
from pathlib import Path
import struct

from xmb_foundation import checked, digest, pin, write

FILES = ['Core/HLE/ReplaceTables.cpp', 'Core/HLE/sceKernelModule.cpp']
HEADER = 'Core/HLE/NativeXmbLeaf.inl'


def replace_once(body: str, old: str, new: str) -> str:
    if body.count(old) != 1:
        if body.replace('\r\n', '\n').count(old.replace('\r\n', '\n')) == 1:
            raise ValueError('Only the line endings differ (a checkout must keep them: core.autocrlf) at: ' + old[:70])
        raise ValueError('Pinned source anchor changed: ' + old[:70])
    return body.replace(old, new)


def translation(words: list[int], fault: bool, wrong_store: bool = False) -> str:
    if not 2 <= len(words) <= 8 or words[-2] != 0x03E00008:
        raise ValueError('Expected a 2-8 instruction scalar leaf ending in JR RA/delay')
    lines = []
    store_injected = False
    for index, word in enumerate(words):
        op, rs, rt, rd = word >> 26, (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
        imm = word & 65535
        simm = imm if imm < 32768 else imm - 65536
        if index == len(words) - 2:
            continue
        expr = None
        if word == 0:
            continue
        if op == 15 and rs == 0:  # LUI
            dest, expr = rt, f'0x{imm << 16:08x}u'
        elif op == 9:  # ADDIU, modulo 2^32
            dest, expr = rt, f'mips->r[{rs}] + 0x{simm & 0xffffffff:08x}u'
        elif op == 0 and (word & 63) in (33, 37) and ((word >> 6) & 31) == 0:
            dest = rd
            expr = f'mips->r[{rs}] ' + ('+' if (word & 63) == 33 else '|') + f' mips->r[{rt}]'
        elif op in (35, 43):  # aligned LW/SW in ordinary 01g RAM only
            addr = f'addr{index}'
            lines += [f'const u32 {addr} = mips->r[{rs}] + 0x{simm & 0xffffffff:08x}u;',
                      f'if ({addr} < 0x08000000u || {addr} > 0x09fffffcu || ({addr} & 3) != 0 || !Memory::IsValidRange({addr}, 4))',
                      '    throw std::runtime_error("native XMB leaf: unsupported data address");']
            if op == 43:
                value = f'mips->r[{rt}]'
                if wrong_store and not store_injected:
                    value += ' ^ 1u'
                    store_injected = True
                lines.append(f'mips->space->WriteUnchecked_U32({value}, {addr});')
                continue
            dest, expr = rt, f'mips->space->ReadUnchecked_U32({addr})'
        else:
            raise ValueError(f'Unsupported scalar instruction at index {index}')
        if dest == 31:
            raise ValueError('Leaf writes RA; return-delay semantics need separate support')
        lines.append(f'mips->r[{dest}] = {expr};' if dest else f'(void)({expr});')
    if wrong_store and not store_injected:
        raise ValueError('Wrong-store specimen requires a store in the selected leaf')
    if fault:
        lines.append('mips->r[2] ^= 1u;  // deliberately linked mismatch specimen')
    lines += ['mips->nextPC = mips->r[31];', 'mips->inDelaySlot = false;',
              f'return {len(words) - 1};  // dispatcher charges the remaining one cycle']
    return '\n'.join('    ' + line for line in lines)


def render(root: Path, target_file: Path, fault: bool, wrong_store: bool = False) -> dict[str, bytes]:
    from xmb_build import git
    record = json.loads(target_file.read_bytes())
    if record.get('status') != 'captured':
        raise ValueError('A successful actual-call discovery receipt is required')
    module, target = record['module'], record['target']
    calls=record.get('calls',[])
    if not calls or calls[0]['before']['status']['pc']!=target['address']:
        raise ValueError('An actual original entry/return observation is required')
    first=calls[0]
    if any('replacement:' in line.get('name','') for line in first['entry_display']['lines']):
        raise ValueError('The emitter requires an original interpreted counterpart')
    if module['name'] not in ('sceVshCommonUtil_Module','scePaf_Module'):
        raise ValueError('This bounded experiment supports only common-util or PAF')
    offset = target['address'] - module['address']
    words = target['words']
    if base64.b64decode(first['before']['code_memory']['base64'])!=struct.pack('<'+'I'*len(words),*words):
        raise ValueError('Selected words differ from the original entry code')
    gpr=first['before']['regs']['categories'][0]
    ra=gpr['uintValues'][gpr['registerNames'].index('ra')]
    if first['after']['status']['pc']!=ra:
        raise ValueError('Original call did not return to its observed caller')
    if offset != target['offset'] or offset < 0 or offset + 4 * len(words) > module['size']:
        raise ValueError('Invalid selected module offset')
    body = translation(words, fault, wrong_store)
    # All original instructions were observed as one block, with one cycle each.
    # Retain full exact code guards, including relocation immediates, privately.
    guards = '\n'.join(f'    if (Memory::ReadUnchecked_U32(address + {4*i}) != 0x{w:08x}u)\n'
                       '        throw std::runtime_error("native XMB leaf: code identity changed");'
                       for i, w in enumerate(words))
    header = f'''// Private translation emitted from owned code; do not redistribute.
#include <stdexcept>
static int Replace_NativeXmbLeaf(MIPSState *mips) {{
{body}
}}
'''
    original = {n: git(root, 'show', 'HEAD:' + n) + '\n' for n in FILES}
    replacements = replace_once(original[FILES[0]], 'static const ReplacementTableEntry entries[] = {',
                                '#include "Core/HLE/NativeXmbLeaf.inl"\n\nstatic const ReplacementTableEntry entries[] = {')
    replacements = replace_once(replacements, '\n\t{}\n};',
                                '\n\t{ "native_xmb_leaf", &Replace_NativeXmbLeaf, nullptr, 0, 0 },\n\t{}\n};')
    install = f'''void Replacement_InstallNativeXmbLeaf(const char *name, u32 base, u32 size) {{
    if (strcmp(name, "{module['name']}") != 0)
        return;
    if (base != 0x{module['address']:08x}u || size != {module['size']}u)
        throw std::runtime_error("native XMB leaf: module layout changed");
    const u32 address = base + {offset};
{guards}
    WriteReplaceInstruction(address, ARRAY_SIZE(entries) - 2, address, {len(words)*4}, HashReplacedFunc(address, {len(words)*4}));
}}

'''
    replacements = replace_once(replacements, 'void WriteReplaceInstructions(u32 address, u64 hash, int size) {',
                                install + 'void WriteReplaceInstructions(u32 address, u64 hash, int size) {')
    loader = replace_once(original[FILES[1]], '#include "Core/HLE/ReplaceTables.h"',
                          '#include "Core/HLE/ReplaceTables.h"\nvoid Replacement_InstallNativeXmbLeaf(const char *, u32, u32);')
    loader = replace_once(loader, '\t// Look at the exports, too.',
                          '\tReplacement_InstallNativeXmbLeaf(module->GetName(), module->memoryBlockAddr, module->memoryBlockSize);\n\n\t// Look at the exports, too.')
    return {FILES[0]: replacements.encode(), FILES[1]: loader.encode(), HEADER: header.encode()}


def validate_overlay(root: Path, overlay_path: Path) -> dict:
    overlay = json.loads(overlay_path.read_bytes())
    if overlay.get('schema') != 'psprecomp.xmb-native-leaf-overlay.v1':
        raise ValueError('Unexpected native overlay receipt')
    target = checked(Path(overlay['discovery']['path']), overlay['discovery']['sha256'])
    checked(Path(overlay['generator']['path']), overlay['generator']['sha256'])
    expected = render(root, target, overlay['injected_wrong_return'],overlay['injected_wrong_store'])
    for relative, data in expected.items():
        checked(root / relative, hashlib.sha256(data).hexdigest())
    return overlay


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-root', type=Path, required=True)
    p.add_argument('--discovery', type=Path)
    p.add_argument('--output', type=Path)
    p.add_argument('--wrong-return', action='store_true')
    p.add_argument('--wrong-store', action='store_true')
    p.add_argument('--restore-overlay', type=Path)
    args = p.parse_args()
    from xmb_build import git, validate_source
    root = args.source_root.resolve(strict=True)
    try:
        if args.restore_overlay:
            validate_overlay(root, args.restore_overlay)
            for relative in FILES:
                (root / relative).write_text(git(root, 'show', 'HEAD:' + relative) + '\n', encoding='utf-8', newline='\n')
            (root / HEADER).unlink()
            validate_source(root)
            print('Restored the two pinned source files; retained receipts/translations in the overlay output')
            return 0
        if args.discovery is None or args.output is None:
            raise ValueError('--discovery and --output are required when emitting')
        validate_source(root)
        if (root / HEADER).exists():
            raise ValueError('Unexpected existing private translation header')
        if args.wrong_store and args.wrong_return:
            raise ValueError('Select one independent injected specimen per build')
        files = render(root, args.discovery, args.wrong_return,args.wrong_store)
        out = args.output.resolve()
        if out.exists() or out == root or root in out.parents or out in root.parents:
            raise ValueError('Use a fresh overlay output outside the checkout')
        out.mkdir(parents=True)
        (out/'generator.py').write_bytes(Path(__file__).read_bytes())
        for relative, data in files.items():
            retained = out / relative
            retained.parent.mkdir(parents=True, exist_ok=True)
            retained.write_bytes(data)
            (root / relative).write_bytes(data)
        receipt = {'schema':'psprecomp.xmb-native-leaf-overlay.v1', 'discovery':pin(args.discovery),
                   'generator':pin(out/'generator.py'), 'injected_wrong_return':args.wrong_return,
                   'injected_wrong_store':args.wrong_store,
                   'files':[pin(out / n) for n in files],
                   'scope':'one observed scalar leaf; inherited kernel/device contracts remain unqualified'}
        write(out / 'receipt.json', receipt)
        print(json.dumps({'overlay':str(out / 'receipt.json'), 'wrong_return':args.wrong_return,'wrong_store':args.wrong_store}))
        return 0
    except Exception as exc:
        print(type(exc).__name__ + ': ' + str(exc))
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
