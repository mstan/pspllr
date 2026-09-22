#!/usr/bin/env python3
import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path

from generate_build_id import (
    BUFFER_SIZE,
    COMMAND,
    INPUT_SIZE,
    RECORD_SIZE,
    ROW_COUNT,
    ROW_SIZE,
    SERVICE_OFFSET,
    source_digest,
)

FORBIDDEN_MMIO_LUI = re.compile(
    r'\blui\s+\w+,0x(?:1de0|bc00|bc10|bde0)\b')
FORBIDDEN_ASM = re.compile(r'\b(?:syscall|break)\b')


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def instructions(disassembly: str):
    return re.findall(r'^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s',
                      disassembly, re.MULTILINE)


def inspect(elf: Path, prx: Path, manifest_path: Path, profile: Path,
            memlmd: Path, kirk_rom: Path, objdump: Path, sources):
    manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    if manifest.get('probe_id') != 'psprecomp-kirk-cmd17-destination-v1':
        raise ValueError('unexpected probe identity')
    if manifest.get('payload_version') != 1 or manifest.get('command') != COMMAND:
        raise ValueError('unexpected command-17 payload identity')
    if manifest.get('record_size') != RECORD_SIZE or manifest.get('row_size') != ROW_SIZE:
        raise ValueError('record layout identity mismatch')
    if manifest.get('row_count') != ROW_COUNT:
        raise ValueError('row count identity mismatch')
    if manifest.get('input_size') != INPUT_SIZE or manifest.get('buffer_size') != BUFFER_SIZE:
        raise ValueError('buffer layout identity mismatch')
    if manifest.get('service_offset') != SERVICE_OFFSET:
        raise ValueError('service offset identity mismatch')
    if manifest.get('prx_sha256') != sha256(prx):
        raise ValueError('PRX hash mismatch')
    if manifest.get('elf_sha256') != sha256(elf):
        raise ValueError('ELF hash mismatch')
    if manifest.get('source_sha256') != source_digest(
            [path.resolve() for path in sources]):
        raise ValueError('source bundle hash mismatch')
    if manifest.get('profile_sha256') != sha256(profile):
        raise ValueError('profile hash mismatch')
    if manifest.get('memlmd_sha256') != sha256(memlmd) or manifest.get(
            'kirk_rom_sha256') != sha256(kirk_rom):
        raise ValueError('source hash mismatch')
    input_bytes = bytes.fromhex(manifest.get('command17_input_hex', ''))
    if len(input_bytes) != INPUT_SIZE or hashlib.sha256(input_bytes).hexdigest() != manifest.get(
            'command17_input_sha256'):
        raise ValueError('command-17 input identity mismatch')
    elf_bytes = elf.read_bytes()
    prx_bytes = prx.read_bytes()
    if input_bytes not in elf_bytes or input_bytes not in prx_bytes:
        raise ValueError('canonical input absent from linked artifacts')

    main_source = next((path for path in sources if path.name == 'main.c'), None)
    imports_source = next((path for path in sources if path.name == 'semaphore_imports.S'), None)
    if main_source is None or imports_source is None:
        raise ValueError('probe source list omitted main or semaphore import')
    main_text = main_source.read_text(encoding='utf-8')
    imports_text = imports_source.read_text(encoding='utf-8')
    required_source = (
        'sceUtilsBufferCopyWithRange', '(void *)0',
        'K17_VALID_NULL', 'K17_VALID_OWNED',
        'K17_MISMATCH_NULL', 'K17_MISMATCH_OWNED',
        'sceKernelDcacheWritebackInvalidateRange',
        'sceKernelDcacheInvalidateRange',
    )
    for fragment in required_source:
        if fragment not in main_text:
            raise ValueError(f'missing required API/safety fragment: {fragment}')
    if imports_text.count('sceUtilsBufferCopyWithRange') != 1 or '0x4C537C72' not in imports_text:
        raise ValueError('official semaphore import is missing or duplicated')
    if 'bde00000' in main_text.lower() or '1de00000' in main_text.lower():
        raise ValueError('source contains a raw KIRK or memory-controller MMIO address')

    disassembly = subprocess.check_output(
        [str(objdump), '-d', str(elf)], text=True)
    prx_disassembly = subprocess.check_output(
        [str(objdump), '-d', str(prx)], text=True)
    if FORBIDDEN_MMIO_LUI.search(disassembly) or FORBIDDEN_MMIO_LUI.search(prx_disassembly):
        raise ValueError('linked probe contains raw KIRK or memory-controller MMIO setup')
    if FORBIDDEN_ASM.search(disassembly) or FORBIDDEN_ASM.search(prx_disassembly):
        raise ValueError('linked probe contains syscall or break')
    elf_instructions = instructions(disassembly)
    if not elf_instructions or elf_instructions != instructions(prx_disassembly):
        raise ValueError('ELF/PRX executable instruction mismatch')
    return {
        'schema': 'psprecomp.kirk-cmd17-destination.static-inspection.v1',
        'manifest': manifest,
        'api_boundary': (
            'official semaphore API only; NULL destination size zero is an API '
            'capture and does not establish raw-register behavior'),
        'raw_mmio_disassembly_scan': 'passed; no raw KIRK or memory-controller setup',
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument('--elf', type=Path, required=True)
    parser.add_argument('--prx', type=Path, required=True)
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--memlmd', type=Path, required=True)
    parser.add_argument('--kirk-rom', dest='kirk_rom', type=Path, required=True)
    parser.add_argument('--objdump', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    parser.add_argument('sources', nargs='*', type=Path)
    args = parser.parse_args()
    try:
        result = inspect(args.elf, args.prx, args.manifest, args.profile,
                         args.memlmd, args.kirk_rom, args.objdump, args.sources)
    except (OSError, KeyError, ValueError, json.JSONDecodeError,
            subprocess.CalledProcessError) as error:
        print(f'KIRK command-17 inspection failed: {error}')
        return 2
    encoded = json.dumps(result, indent=2, sort_keys=True) + '\n'
    if args.output:
        args.output.write_text(encoded, encoding='utf-8', newline='\n')
    else:
        print(encoded, end='')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
