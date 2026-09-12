#!/usr/bin/env python3
import argparse
import hashlib
import json
from pathlib import Path

PROBE_ID = 'psprecomp-kirk-cmd15-seed-v1'
PAYLOAD_VERSION = 1
RECORD_SIZE = 1084

def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()

def source_digest(paths):
    h = hashlib.sha256()
    for path in sorted(paths, key=lambda value: str(value).replace('\\', '/')):
        h.update(str(path).replace('\\', '/').encode('utf-8'))
        h.update(b'\0')
        h.update(path.read_bytes())
    return h.hexdigest()

def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument('--header', type=Path)
    parser.add_argument('--manifest', type=Path)
    parser.add_argument('--prx', type=Path)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--memlmd', type=Path, required=True)
    parser.add_argument('--kirk-rom', dest='kirk_rom', type=Path, required=True)
    parser.add_argument('--input', type=Path, help='Exact 28-byte captured firmware input; default is the historical synthetic probe input')
    parser.add_argument('sources', nargs='*', type=Path)
    args = parser.parse_args()
    if bool(args.header) == bool(args.manifest):
        parser.error('provide exactly one of --header or --manifest')
    all_sources = [path.resolve() for path in args.sources]
    digest = source_digest(all_sources)
    input_bytes = (args.input.read_bytes() if args.input else
                   bytes.fromhex('0123456789abcdefdbecfd0e1f30415263748596a7b8c9daebfc0d1e'))
    if len(input_bytes) != 28:
        parser.error('--input must contain exactly 28 bytes')
    if args.input and args.input.resolve() not in all_sources:
        parser.error('--input must also be included in the source identity list')
    values = {
        'probe_id': PROBE_ID,
        'payload_version': PAYLOAD_VERSION,
        'record_size': RECORD_SIZE,
        'source_sha256': digest,
        'profile_sha256': sha256(args.profile),
        'memlmd_sha256': sha256(args.memlmd),
        'kirk_rom_sha256': sha256(args.kirk_rom),
        'command15_input_sha256': hashlib.sha256(input_bytes).hexdigest(),
        'command15_input_hex': input_bytes.hex(),
    }
    if args.header:
        text = '\n'.join((
            '#pragma once',
            f'#define PSPRECOMP_K15_PROBE_ID "{PROBE_ID}"',
            f'#define PSPRECOMP_K15_PAYLOAD_VERSION {PAYLOAD_VERSION}u',
            f'#define PSPRECOMP_K15_RECORD_SIZE {RECORD_SIZE}u',
            f'#define PSPRECOMP_K15_SOURCE_SHA256 "{digest}"',
            f'#define PSPRECOMP_K15_PROFILE_SHA256 "{values["profile_sha256"]}"',
            f'#define PSPRECOMP_K15_MEMLMD_SHA256 "{values["memlmd_sha256"]}"',
            f'#define PSPRECOMP_K15_KIRK_ROM_SHA256 "{values["kirk_rom_sha256"]}"',
            '#define PSPRECOMP_K15_INPUT_BYTES {' + ','.join(f'0x{value:02x}u' for value in input_bytes) + '}',
            '',
        ))
        args.header.write_text(text, encoding='utf-8', newline='\n')
    else:
        if args.prx is None:
            parser.error('--manifest requires --prx')
        values.update(prx_sha256=sha256(args.prx), prx_size=args.prx.stat().st_size,
                      elf_sha256=sha256(args.prx.with_suffix('.elf')),
                      boundary='official semaphore service command 15 only; no raw KIRK MMIO or memory-controller writes')
        args.manifest.write_text(json.dumps(values, indent=2, sort_keys=True) + '\n', encoding='utf-8', newline='\n')
    return 0
if __name__ == '__main__':
    raise SystemExit(main())
