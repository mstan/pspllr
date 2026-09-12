#!/usr/bin/env python3
import argparse
import hashlib
import json
import struct
from pathlib import Path

MAGIC0, MAGIC1, END_MAGIC = 0x4B505350, 0x3135314B, 0x3152444B
SIZE = 1084
HEADER = struct.Struct('<4I64s64s64s64siIIIiIIII192s192s192s192sII')

def text(raw):
    value = raw.decode('ascii')
    if len(value) != 64 or any(ch not in '0123456789abcdef' for ch in value):
        raise ValueError('invalid fixed SHA-256 field')
    return value

def parse(raw: bytes):
    if len(raw) != SIZE:
        raise ValueError(f'record size {len(raw)} != {SIZE}')
    fields = HEADER.unpack(raw)
    (magic0, magic1, schema, payload, source, profile, memlmd, kirk_rom, uid,
     record_size, fatal, issued, result, input_cached, input_physical,
     output_cached, output_physical, input_before, input_after, output_before,
     output_after, tail_size, end_magic) = fields
    if (magic0, magic1, schema, payload, record_size, tail_size, end_magic) != (MAGIC0, MAGIC1, 1, 1, SIZE, SIZE, END_MAGIC):
        raise ValueError('record identity or size fields mismatch')
    if fatal != 0 or issued != 1 or result != 0:
        raise ValueError('official command-15 service did not complete successfully')
    if input_physical != (input_cached & 0x1fffffff) or output_physical != (output_cached & 0x1fffffff):
        raise ValueError('cached and physical buffer addresses disagree')
    if input_before != input_after:
        raise ValueError('command-15 service modified its source/guard buffer')
    if output_before[:64] != output_after[:64] or output_before[128:] != output_after[128:]:
        raise ValueError('command-15 service modified an output guard line')
    if output_before[92:128] != output_after[92:128]:
        raise ValueError('command-15 service modified output bytes beyond its 0x1c span')
    if output_before[64:92] == output_after[64:92]:
        raise ValueError('command-15 output was unchanged')
    return {
        'schema': 'psprecomp.kirk-cmd15-seed.normalized.v1',
        'payload_version': payload,
        'module_uid': f'0x{uid & 0xffffffff:08x}',
        'source_bundle_sha256': text(source),
        'profile_sha256': text(profile),
        'uofw_memlmd_sha256': text(memlmd),
        'uofw_kirk_rom_sha256': text(kirk_rom),
        'service_result': result,
        'input_cached_address': f'0x{input_cached:08x}',
        'input_physical_address': f'0x{input_physical:08x}',
        'output_cached_address': f'0x{output_cached:08x}',
        'output_physical_address': f'0x{output_physical:08x}',
        'input_before_sha256': hashlib.sha256(input_before).hexdigest(),
        'input_after_sha256': hashlib.sha256(input_after).hexdigest(),
        'output_before_sha256': hashlib.sha256(output_before).hexdigest(),
        'output_after_sha256': hashlib.sha256(output_after).hexdigest(),
        'command15_output_sha256': hashlib.sha256(output_after[64:92]).hexdigest(),
        'evidence_boundary': 'official semaphore service command 15 over owned aligned kernel buffers; output bytes are hashed, not emitted; no raw KIRK MMIO or memory-controller writes',
    }

def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument('--raw', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    try:
        result = parse(args.raw.read_bytes())
    except (OSError, ValueError, struct.error) as error:
        print(f'KIRK command-15 normalization failed: {error}')
        return 2
    encoded = json.dumps(result, indent=2, sort_keys=True) + '\n'
    if args.output: args.output.write_text(encoded, encoding='utf-8', newline='\n')
    else: print(encoded, end='')
    return 0
if __name__ == '__main__':
    raise SystemExit(main())