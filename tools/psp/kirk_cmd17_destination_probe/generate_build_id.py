#!/usr/bin/env python3
import argparse
import hashlib
import json
from pathlib import Path

PROBE_ID = 'psprecomp-kirk-cmd17-destination-v1'
PAYLOAD_VERSION = 1
COMMAND = 17
INPUT_SIZE = 100
BUFFER_SIZE = 256
SERVICE_OFFSET = 64
ROW_COUNT = 8
ROW_SIZE = 1072
RECORD_SIZE = 8876
INPUT_HEX = (
    '36d9782848ff248ecf6f9ca648e49cb182e8ab10'
    'e16199d6444ad1dfc951ce17528008c254488c7b'
    '0651e2e1570aa9dcbca5339e13e2fb20f9cd000c'
    'e841928e355cb0df28e1e2c60f1ff614d36adc76'
    'af509252268850804b948f00bc823cac4f7ce926'
)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source_digest(paths):
    digest = hashlib.sha256()
    for path in sorted(paths, key=lambda value: str(value).replace('\\', '/')):
        digest.update(str(path).replace('\\', '/').encode('utf-8'))
        digest.update(b'\0')
        digest.update(path.read_bytes())
    return digest.hexdigest()


def values(args, all_sources):
    input_bytes = bytes.fromhex(INPUT_HEX)
    return {
        'probe_id': PROBE_ID,
        'payload_version': PAYLOAD_VERSION,
        'command': COMMAND,
        'record_size': RECORD_SIZE,
        'row_size': ROW_SIZE,
        'row_count': ROW_COUNT,
        'input_size': INPUT_SIZE,
        'buffer_size': BUFFER_SIZE,
        'service_offset': SERVICE_OFFSET,
        'source_sha256': source_digest(all_sources),
        'profile_sha256': sha256(args.profile),
        'memlmd_sha256': sha256(args.memlmd),
        'kirk_rom_sha256': sha256(args.kirk_rom),
        'command17_input_sha256': hashlib.sha256(input_bytes).hexdigest(),
        'command17_input_hex': INPUT_HEX,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument('--header', type=Path)
    parser.add_argument('--manifest', type=Path)
    parser.add_argument('--prx', type=Path)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--memlmd', type=Path, required=True)
    parser.add_argument('--kirk-rom', dest='kirk_rom', type=Path, required=True)
    parser.add_argument('sources', nargs='*', type=Path)
    args = parser.parse_args()
    if bool(args.header) == bool(args.manifest):
        parser.error('provide exactly one of --header or --manifest')
    all_sources = [path.resolve() for path in args.sources]
    result = values(args, all_sources)
    if args.header:
        input_bytes = bytes.fromhex(result['command17_input_hex'])
        text = '\n'.join((
            '#pragma once',
            f'#define PSPRECOMP_K17_PROBE_ID "{PROBE_ID}"',
            f'#define PSPRECOMP_K17_PAYLOAD_VERSION {PAYLOAD_VERSION}u',
            f'#define PSPRECOMP_K17_COMMAND {COMMAND}u',
            f'#define PSPRECOMP_K17_INPUT_SIZE {INPUT_SIZE}u',
            f'#define PSPRECOMP_K17_BUFFER_SIZE {BUFFER_SIZE}u',
            f'#define PSPRECOMP_K17_SERVICE_OFFSET {SERVICE_OFFSET}u',
            f'#define PSPRECOMP_K17_ROW_COUNT {ROW_COUNT}u',
            f'#define PSPRECOMP_K17_ROW_SIZE {ROW_SIZE}u',
            f'#define PSPRECOMP_K17_RECORD_SIZE {RECORD_SIZE}u',
            f'#define PSPRECOMP_K17_SOURCE_SHA256 "{result["source_sha256"]}"',
            f'#define PSPRECOMP_K17_PROFILE_SHA256 "{result["profile_sha256"]}"',
            f'#define PSPRECOMP_K17_MEMLMD_SHA256 "{result["memlmd_sha256"]}"',
            f'#define PSPRECOMP_K17_KIRK_ROM_SHA256 "{result["kirk_rom_sha256"]}"',
            '#define PSPRECOMP_K17_INPUT_BYTES {' +
            ','.join(f'0x{value:02x}u' for value in input_bytes) + '}',
            '',
        ))
        args.header.write_text(text, encoding='utf-8', newline='\n')
    else:
        if args.prx is None:
            parser.error('--manifest requires --prx')
        result.update(
            prx_sha256=sha256(args.prx),
            prx_size=args.prx.stat().st_size,
            elf_sha256=sha256(args.prx.with_suffix('.elf')),
            boundary=(
                'official semaphore sceUtilsBufferCopyWithRange command 17; '
                'API-level destination NULL/size-zero capture; no raw KIRK MMIO '
                'or memory-controller writes'),
        )
        args.manifest.write_text(
            json.dumps(result, indent=2, sort_keys=True) + '\n',
            encoding='utf-8', newline='\n')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
