#!/usr/bin/env python3
import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path
from generate_build_id import source_digest

FORBIDDEN_MMIO_LUI = re.compile(r'\blui\s+\w+,0x(?:1de0|bc00|bc10|bde0)\b')

def sha256(path): return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--elf', type=Path, required=True); parser.add_argument('--prx', type=Path, required=True)
    parser.add_argument('--manifest', type=Path, required=True); parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--memlmd', type=Path, required=True); parser.add_argument('--kirk-rom', dest='kirk_rom', type=Path, required=True)
    parser.add_argument('--objdump', type=Path, required=True)
    parser.add_argument('--output', type=Path); parser.add_argument('sources', nargs='*', type=Path)
    args=parser.parse_args()
    try:
        manifest=json.loads(args.manifest.read_text(encoding='utf-8'))
        if manifest['probe_id'] != 'psprecomp-kirk-cmd15-seed-v1' or manifest['payload_version'] != 1:
            raise ValueError('unexpected manifest identity')
        if manifest['prx_sha256'] != sha256(args.prx): raise ValueError('PRX hash mismatch')
        if manifest['elf_sha256'] != sha256(args.elf): raise ValueError('ELF hash mismatch')
        if manifest['source_sha256'] != source_digest([path.resolve() for path in args.sources]):
            raise ValueError('source bundle hash mismatch')
        captured_input = bytes.fromhex(manifest['command15_input_hex'])
        if len(captured_input) != 28 or hashlib.sha256(captured_input).hexdigest() != manifest['command15_input_sha256']:
            raise ValueError('input identity mismatch')
        if captured_input not in args.elf.read_bytes() or captured_input not in args.prx.read_bytes():
            raise ValueError('captured input absent from linked artifacts')
        if manifest['profile_sha256'] != sha256(args.profile): raise ValueError('profile hash mismatch')
        if manifest['memlmd_sha256'] != sha256(args.memlmd) or manifest['kirk_rom_sha256'] != sha256(args.kirk_rom): raise ValueError('source hash mismatch')
        disassembly=subprocess.check_output([str(args.objdump), '-d', str(args.elf)], text=True)
        if FORBIDDEN_MMIO_LUI.search(disassembly): raise ValueError('linked probe contains raw KIRK or memory-controller MMIO setup')
        prx_disassembly = subprocess.check_output([str(args.objdump), '-d', str(args.prx)], text=True)
        instructions = re.compile(r'^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s', re.MULTILINE)
        if not instructions.findall(disassembly) or instructions.findall(disassembly) != instructions.findall(prx_disassembly):
            raise ValueError('ELF/PRX executable instruction mismatch')
    except (OSError, KeyError, ValueError, json.JSONDecodeError, subprocess.CalledProcessError) as error:
        print(f'KIRK command-15 inspection failed: {error}')
        return 2
    result={'schema':'psprecomp.kirk-cmd15-seed.static-inspection.v1','manifest':manifest,'raw_mmio_disassembly_scan':'passed; no raw KIRK or memory-controller LUI setup'}
    encoded=json.dumps(result,indent=2,sort_keys=True)+'\n'
    if args.output: args.output.write_text(encoded,encoding='utf-8',newline='\n')
    else: print(encoded,end='')
    return 0
if __name__ == '__main__': raise SystemExit(main())
