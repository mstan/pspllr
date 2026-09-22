#!/usr/bin/env python3
"""Host checks for the command-17 destination probe package."""

import importlib.util
import json
import pathlib
import struct
import tempfile

HERE = pathlib.Path(__file__).resolve().parent


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


BUILD = load('k17_build_id_test', HERE / 'generate_build_id.py')
INSPECT = load('k17_inspect_test', HERE / 'inspect_kirk_cmd17_destination_probe.py')
NORMALIZE = load('k17_normalize_test', HERE / 'normalize_kirk_cmd17_destination_probe.py')

ELF = HERE / 'psprecomp_kirk_cmd17_destination.elf'
PRX = HERE / 'psprecomp_kirk_cmd17_destination.prx'
MANIFEST = HERE / 'psprecomp_kirk_cmd17_destination.manifest.json'
PROFILE = (HERE / '..' / '..' / '..' / 'docs' / 'hardware-results' /
           'PSP-1000-660ME-20260728.profile.json').resolve()
MEMLMD = (HERE / '..' / '..' / '..' / '..' / 'refs' / 'uofw' / 'src' /
          'kd' / 'memlmd' / 'memlmd_02.c').resolve()
KIRK_ROM = (HERE / '..' / '..' / '..' / '..' / 'refs' / 'uofw' / 'src' /
            'kirk' / 'kirk-rom.c').resolve()
VECTOR_TEST = (HERE / '..' / '..' / '..' / 'tests' / 'm0' /
               'kirk_ecdsa_test.cpp').resolve()


def source_list():
    body = (HERE / 'Makefile').read_text(encoding='utf-8').split(
        'SOURCES :=', 1)[1].split('\nCPPFLAGS', 1)[0]
    tokens = body.replace('\\\n', ' ').split()
    paths = []
    replacements = {
        '$(PROFILE)': PROFILE,
        '$(MEMLMD)': MEMLMD,
        '$(KIRK_ROM)': KIRK_ROM,
        '$(VECTOR_TEST)': VECTOR_TEST,
    }
    for token in tokens:
        paths.append(replacements.get(token, HERE / token).resolve())
    return paths


def row(rep, operation, result):
    canonical = bytearray(bytes.fromhex(BUILD.INPUT_HEX))
    if operation >= NORMALIZE.MISMATCH_NULL:
        canonical[0x28] ^= 1
    owned = operation in (NORMALIZE.VALID_OWNED, NORMALIZE.MISMATCH_OWNED)
    input_before = bytearray((0x21 + rep * 0x20 + operation + i) & 0xff
                             for i in range(BUILD.BUFFER_SIZE))
    input_before[BUILD.SERVICE_OFFSET:BUILD.SERVICE_OFFSET + BUILD.INPUT_SIZE] = canonical
    output_before = bytearray((0xa1 + rep * 0x20 + operation + i) & 0xff
                              for i in range(BUILD.BUFFER_SIZE))
    output_after = bytearray(output_before)
    input_cached = 0x88010000
    output_cached = 0x88020000
    destination = output_cached + BUILD.SERVICE_OFFSET if owned else 0
    return NORMALIZE.ROW.pack(
        rep, operation, int(owned), BUILD.INPUT_SIZE,
        BUILD.INPUT_SIZE if owned else 0, result,
        input_cached, input_cached & NORMALIZE.PHYS_MASK,
        output_cached, output_cached & NORMALIZE.PHYS_MASK,
        destination, destination & NORMALIZE.PHYS_MASK,
        bytes(input_before), bytes(input_before), bytes(output_before),
        bytes(output_after))


def fixture_manifest():
    return {
        'probe_id': 'psprecomp-kirk-cmd17-destination-v1',
        'payload_version': 1,
        'command': 17,
        'record_size': BUILD.RECORD_SIZE,
        'row_size': BUILD.ROW_SIZE,
        'row_count': BUILD.ROW_COUNT,
        'input_size': BUILD.INPUT_SIZE,
        'buffer_size': BUILD.BUFFER_SIZE,
        'service_offset': BUILD.SERVICE_OFFSET,
        'command17_input_hex': BUILD.INPUT_HEX,
        'command17_input_sha256': '71937e6ed55958424e1c2bfd907a08b92bc9dfea739280f7d462700306154d7f',
        'source_sha256': 'a' * 64,
        'profile_sha256': 'b' * 64,
        'memlmd_sha256': 'c' * 64,
        'kirk_rom_sha256': 'd' * 64,
        'prx_sha256': 'e' * 64,
        'elf_sha256': 'f' * 64,
    }


def record(mismatch_result=5):
    rows = []
    for rep in (0, 1):
        for operation in range(4):
            result = mismatch_result if operation >= NORMALIZE.MISMATCH_NULL else 0
            rows.append(row(rep, operation, result))
    prefix = NORMALIZE.HEADER.pack(
        NORMALIZE.MAGIC0, NORMALIZE.MAGIC1, 1, 1,
        b'a' * 64, b'b' * 64, b'c' * 64, b'd' * 64,
        0x0405EF77, BUILD.RECORD_SIZE, 0, BUILD.ROW_COUNT, BUILD.ROW_COUNT)
    return prefix + b''.join(rows) + NORMALIZE.TRAILER.pack(
        BUILD.RECORD_SIZE, NORMALIZE.END_MAGIC)


def expect_rejected(raw, message):
    try:
        NORMALIZE.parse(raw, fixture_manifest())
    except ValueError:
        return
    raise AssertionError(message)


def test_layout_and_fixture():
    assert NORMALIZE.HEADER.size == 292
    assert NORMALIZE.ROW.size == BUILD.ROW_SIZE == 1072
    assert len(record()) == BUILD.RECORD_SIZE
    parsed = NORMALIZE.parse(record(), fixture_manifest())
    assert len(parsed['rows']) == BUILD.ROW_COUNT
    assert parsed['valid_service_result'] == 0
    assert parsed['mismatch_service_result'] == 5


def test_normalizer_rejects_mutations():
    raw = record()
    row_offset = NORMALIZE.HEADER.size
    expect_rejected(raw[:16] + b'Z' + raw[17:], 'magic mutation accepted')
    changed_source = bytearray(raw)
    changed_source[16] ^= 1
    expect_rejected(bytes(changed_source), 'source guard mutation accepted')
    changed_input = bytearray(raw)
    changed_input[row_offset + 48 + BUILD.SERVICE_OFFSET] ^= 1
    expect_rejected(bytes(changed_input), 'input mutation accepted')
    changed_output_guard = bytearray(raw)
    changed_output_guard[row_offset + 816] ^= 1
    expect_rejected(bytes(changed_output_guard), 'output guard mutation accepted')
    changed_output_payload = bytearray(raw)
    changed_output_payload[row_offset + 816 + BUILD.SERVICE_OFFSET] ^= 1
    expect_rejected(bytes(changed_output_payload), 'output payload mutation accepted')
    changed_owned_payload = bytearray(raw)
    changed_owned_payload[row_offset + BUILD.ROW_SIZE + 816 + BUILD.SERVICE_OFFSET] ^= 1
    expect_rejected(bytes(changed_owned_payload), 'owned output payload mutation accepted')
    valid_result = bytearray(raw)
    valid_result[row_offset + 20:row_offset + 24] = struct.pack('<i', -1)
    expect_rejected(bytes(valid_result), 'valid vector nonzero return accepted')
    mismatch_result = bytearray(raw)
    mismatch_offset = row_offset + NORMALIZE.ROW.size * 2
    mismatch_result[mismatch_offset + 20:mismatch_offset + 24] = struct.pack('<i', 0)
    expect_rejected(bytes(mismatch_result), 'mismatch success return accepted')
    inconsistent = bytearray(record(5))
    mismatch_row = NORMALIZE.HEADER.size + NORMALIZE.ROW.size * 3
    inconsistent[mismatch_row + 20:mismatch_row + 24] = struct.pack('<i', -8)
    expect_rejected(bytes(inconsistent), 'inconsistent mismatch return accepted')
    missing_tail = raw[:-8]
    expect_rejected(missing_tail, 'incomplete trailer accepted')


def test_complete_buffer_spans():
    def with_addresses(input_payload, output_base):
        raw = bytearray(record())
        for index in range(BUILD.ROW_COUNT):
            offset = NORMALIZE.HEADER.size + index * BUILD.ROW_SIZE
            fields = list(NORMALIZE.ROW.unpack_from(raw, offset))
            destination = output_base + BUILD.SERVICE_OFFSET if index % 2 else 0
            fields[6:12] = [input_payload, input_payload & NORMALIZE.PHYS_MASK,
                            output_base, output_base & NORMALIZE.PHYS_MASK,
                            destination, destination & NORMALIZE.PHYS_MASK]
            raw[offset:offset + BUILD.ROW_SIZE] = NORMALIZE.ROW.pack(*fields)
        return bytes(raw)
    # Adjacent full buffers are valid; the input pointer is 64 bytes into its buffer.
    NORMALIZE.parse(with_addresses(0x88010040, 0x88010100), fixture_manifest())
    expect_rejected(with_addresses(0x88010040, 0x8800ff40),
                    'overlap confined to the input prefix guard was accepted')
    expect_rejected(with_addresses(0x88000000, 0x88020000),
                    'input prefix outside Main RAM was accepted')
    expect_rejected(with_addresses(0x88010040, 0x89ffffc0),
                    'output suffix outside Main RAM was accepted')


def test_linked_inspection_and_manifest_binding():
    assert ELF.exists() and PRX.exists() and MANIFEST.exists()
    result = INSPECT.inspect(
        ELF, PRX, MANIFEST, PROFILE, MEMLMD, KIRK_ROM,
        pathlib.Path('psp-objdump'), source_list())
    assert result['schema'] == 'psprecomp.kirk-cmd17-destination.static-inspection.v1'
    manifest = json.loads(MANIFEST.read_text(encoding='utf-8'))
    assert manifest['command17_input_hex'] == BUILD.INPUT_HEX
    with tempfile.TemporaryDirectory() as directory:
        bad_manifest = pathlib.Path(directory) / 'manifest.json'
        modified = dict(manifest)
        modified['record_size'] += 4
        bad_manifest.write_text(json.dumps(modified), encoding='utf-8')
        try:
            INSPECT.inspect(ELF, PRX, bad_manifest, PROFILE, MEMLMD,
                            KIRK_ROM, pathlib.Path('psp-objdump'), source_list())
        except ValueError as error:
            assert 'record layout identity mismatch' in str(error)
        else:
            raise AssertionError('manifest layout mutation accepted')


def main():
    test_layout_and_fixture()
    test_normalizer_rejects_mutations()
    test_complete_buffer_spans()
    test_linked_inspection_and_manifest_binding()
    print('KIRK command-17 destination probe host checks passed')


if __name__ == '__main__':
    main()
