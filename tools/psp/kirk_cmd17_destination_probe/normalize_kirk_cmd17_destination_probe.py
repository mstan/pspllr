#!/usr/bin/env python3
import argparse
import hashlib
import json
import struct
from pathlib import Path

from generate_build_id import (
    BUFFER_SIZE,
    INPUT_HEX,
    INPUT_SIZE,
    RECORD_SIZE,
    ROW_COUNT,
    ROW_SIZE,
    SERVICE_OFFSET,
)

MAGIC0 = 0x4B505350
MAGIC1 = 0x3137314B
END_MAGIC = 0x3152444B
VALID_NULL = 0
VALID_OWNED = 1
MISMATCH_NULL = 2
MISMATCH_OWNED = 3
PHYS_MASK = 0x1FFFFFFF
HEADER = struct.Struct('<4I64s64s64s64siIIII')
ROW = struct.Struct('<5Ii6I256s256s256s256s')
TRAILER = struct.Struct('<2I')


def fixed_sha(raw: bytes) -> str:
    value = raw.decode('ascii')
    if len(value) != 64 or any(ch not in '0123456789abcdef' for ch in value):
        raise ValueError('invalid fixed SHA-256 field')
    return value


def validate_manifest(manifest):
    expected = {
        'probe_id': 'psprecomp-kirk-cmd17-destination-v1',
        'payload_version': 1,
        'command': 17,
        'record_size': RECORD_SIZE,
        'row_size': ROW_SIZE,
        'row_count': ROW_COUNT,
        'input_size': INPUT_SIZE,
        'buffer_size': BUFFER_SIZE,
        'service_offset': SERVICE_OFFSET,
        'command17_input_hex': INPUT_HEX,
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise ValueError(f'manifest {key} mismatch')
    if len(manifest.get('source_sha256', '')) != 64 or \
            len(manifest.get('profile_sha256', '')) != 64 or \
            len(manifest.get('memlmd_sha256', '')) != 64 or \
            len(manifest.get('kirk_rom_sha256', '')) != 64 or \
            len(manifest.get('prx_sha256', '')) != 64 or \
            len(manifest.get('elf_sha256', '')) != 64:
        raise ValueError('manifest is missing frozen artifact hashes')
    input_bytes = bytes.fromhex(manifest['command17_input_hex'])
    if hashlib.sha256(input_bytes).hexdigest() != manifest.get(
            'command17_input_sha256'):
        raise ValueError('manifest input hash mismatch')


def parse(raw: bytes, manifest):
    validate_manifest(manifest)
    expected = HEADER.size + ROW_COUNT * ROW_SIZE + TRAILER.size
    if expected != RECORD_SIZE or len(raw) != RECORD_SIZE:
        raise ValueError(f'record size {len(raw)} != {RECORD_SIZE}')
    fields = HEADER.unpack_from(raw, 0)
    (magic0, magic1, schema, payload, source, profile, memlmd, kirk_rom,
     uid, record_size, fatal, row_count, issued_calls) = fields
    if (magic0, magic1, schema, payload, record_size, row_count,
            issued_calls) != (MAGIC0, MAGIC1, 1, 1, RECORD_SIZE,
                              ROW_COUNT, ROW_COUNT):
        raise ValueError('record identity, row count, or call count mismatch')
    if fatal != 0:
        raise ValueError('probe recorded an I/O failure')

    source_sha = fixed_sha(source)
    profile_sha = fixed_sha(profile)
    memlmd_sha = fixed_sha(memlmd)
    kirk_rom_sha = fixed_sha(kirk_rom)
    if (source_sha != manifest['source_sha256'] or
            profile_sha != manifest['profile_sha256'] or
            memlmd_sha != manifest['memlmd_sha256'] or
            kirk_rom_sha != manifest['kirk_rom_sha256']):
        raise ValueError('raw record source identity does not match manifest')
    canonical = bytes.fromhex(INPUT_HEX)
    rows = []
    mismatch_results = []
    seen = set()
    stable_addresses = None
    stable_destinations = {}
    offset = HEADER.size
    for index in range(ROW_COUNT):
        row_fields = ROW.unpack_from(raw, offset)
        offset += ROW.size
        (repetition, operation, destination_mode, input_size, output_size,
         service_result, input_cached, input_physical, output_guard_cached,
         output_guard_physical, destination_cached, destination_physical,
         input_before, input_after, output_before, output_after) = row_fields
        if repetition != index // 4 or operation != index % 4:
            raise ValueError(f'row {index} has an invalid operation identity')
        key = (repetition, operation)
        if key in seen:
            raise ValueError(f'row {index} duplicates operation identity')
        seen.add(key)
        owned = operation in (VALID_OWNED, MISMATCH_OWNED)
        mismatch = operation in (MISMATCH_NULL, MISMATCH_OWNED)
        if destination_mode != int(owned) or input_size != INPUT_SIZE or output_size != (INPUT_SIZE if owned else 0):
            raise ValueError(f'row {index} has an invalid API size or destination mode')
        if input_physical != (input_cached & PHYS_MASK):
            raise ValueError(f'row {index} input cached/physical mismatch')
        if output_guard_physical != (output_guard_cached & PHYS_MASK):
            raise ValueError(f'row {index} output guard cached/physical mismatch')
        if owned:
            if destination_cached == 0 or destination_physical != (destination_cached & PHYS_MASK):
                raise ValueError(f'row {index} owned destination address mismatch')
            if (destination_cached - output_guard_cached) != SERVICE_OFFSET:
                raise ValueError(f'row {index} destination is outside the owned output payload')
            if destination_physical != ((output_guard_physical + SERVICE_OFFSET) & PHYS_MASK):
                raise ValueError(f'row {index} destination physical offset mismatch')
        elif destination_cached != 0 or destination_physical != 0:
            raise ValueError(f'row {index} NULL destination carried an address')
        for address in (input_cached, output_guard_cached):
            physical_address = address & PHYS_MASK
            if address & 0x3f or not (0x08000000 <= physical_address < 0x0a000000):
                raise ValueError(f'row {index} buffer is not an aligned Main RAM address')
        if owned and (destination_cached & 0x3f or
                      not (0x08000000 <= destination_physical < 0x0a000000)):
            raise ValueError(f'row {index} destination is not aligned Main RAM')
        current_addresses = (input_cached, input_physical,
                             output_guard_cached, output_guard_physical)
        if stable_addresses is None:
            stable_addresses = current_addresses
        elif current_addresses != stable_addresses:
            raise ValueError(f'row {index} changed its owned buffer addresses')
        destination_key = int(owned)
        destination_pair = (destination_cached, destination_physical)
        if destination_key not in stable_destinations:
            stable_destinations[destination_key] = destination_pair
        elif stable_destinations[destination_key] != destination_pair:
            raise ValueError(f'row {index} changed its destination address')
        # input_physical names the payload, not the start of its prefix guard.
        input_start = input_physical - SERVICE_OFFSET
        input_end = input_start + BUFFER_SIZE
        output_end = output_guard_physical + BUFFER_SIZE
        if not (0x08000000 <= input_start < input_end <= 0x0a000000 and
                0x08000000 <= output_guard_physical < output_end <= 0x0a000000):
            raise ValueError(f'row {index} complete owned buffers exceed Main RAM')
        if input_start < output_end and output_guard_physical < input_end:
            raise ValueError(f'row {index} source and output guards overlap')
        if input_before != input_after:
            raise ValueError(f'row {index} service modified source or source guards')
        expected_input = bytearray(canonical)
        if mismatch:
            expected_input[0x28] ^= 1
        expected_input_buffer = bytearray(
            (0x21 + repetition * 0x20 + operation + value) & 0xff
            for value in range(BUFFER_SIZE))
        expected_input_buffer[SERVICE_OFFSET:SERVICE_OFFSET + INPUT_SIZE] = expected_input
        if input_before != bytes(expected_input_buffer):
            raise ValueError(f'row {index} input poison/vector identity mismatch')
        expected_output = bytes(
            (0xa1 + repetition * 0x20 + operation + value) & 0xff
            for value in range(BUFFER_SIZE))
        if output_before != expected_output:
            raise ValueError(f'row {index} output poison identity mismatch')
        if output_before != output_after:
            raise ValueError(f'row {index} service modified output or output guards')
        if mismatch:
            if service_result != 5:
                raise ValueError(
                    f'row {index} digest mismatch returned {service_result}, expected API result 5')
            mismatch_results.append(service_result)
        elif service_result != 0:
            raise ValueError(f'row {index} valid vector returned {service_result}')
        rows.append({
            'row': index,
            'repetition': repetition,
            'operation': operation,
            'destination_mode': 'owned' if owned else 'null_size_zero',
            'input_cached_address': f'0x{input_cached:08x}',
            'input_physical_address': f'0x{input_physical:08x}',
            'output_guard_cached_address': f'0x{output_guard_cached:08x}',
            'output_guard_physical_address': f'0x{output_guard_physical:08x}',
            'destination_cached_address': f'0x{destination_cached:08x}',
            'destination_physical_address': f'0x{destination_physical:08x}',
            'service_result': service_result,
            'input_before_sha256': hashlib.sha256(input_before).hexdigest(),
            'input_after_sha256': hashlib.sha256(input_after).hexdigest(),
            'output_before_sha256': hashlib.sha256(output_before).hexdigest(),
            'output_after_sha256': hashlib.sha256(output_after).hexdigest(),
        })
    if seen != {(rep, op) for rep in (0, 1) for op in range(4)}:
        raise ValueError('rows do not contain exactly two complete repetitions')
    if not mismatch_results or len(set(mismatch_results)) != 1:
        raise ValueError('digest mismatch API results were not consistently 5')
    if uid <= 0:
        raise ValueError('record has no positive module UID')
    trailer = TRAILER.unpack_from(raw, offset)
    if trailer != (RECORD_SIZE, END_MAGIC):
        raise ValueError('record trailer is incomplete or corrupt')
    return {
        'schema': 'psprecomp.kirk-cmd17-destination.normalized.v1',
        'payload_version': payload,
        'module_uid': f'0x{uid & 0xffffffff:08x}',
        'source_bundle_sha256': source_sha,
        'profile_sha256': profile_sha,
        'uofw_memlmd_sha256': memlmd_sha,
        'uofw_kirk_rom_sha256': kirk_rom_sha,
        'command': 17,
        'input_sha256': hashlib.sha256(canonical).hexdigest(),
        'valid_service_result': 0,
        'mismatch_service_result': mismatch_results[0],
        'rows': rows,
        'evidence_boundary': (
            'official semaphore sceUtilsBufferCopyWithRange API capture; '
            'destination NULL/size-zero behavior is measured at the API '
            'boundary and does not establish raw-register semantics'),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument('--raw', type=Path, required=True)
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    try:
        result = parse(args.raw.read_bytes(),
                       json.loads(args.manifest.read_text(encoding='utf-8')))
    except (OSError, ValueError, struct.error) as error:
        print(f'KIRK command-17 normalization failed: {error}')
        return 2
    encoded = json.dumps(result, indent=2, sort_keys=True) + '\n'
    if args.output:
        args.output.write_text(encoded, encoding='utf-8', newline='\n')
    else:
        print(encoded, end='')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
