#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Inspect an owned UMD image in place; retain only bounded boot metadata privately.

Sector reads go through the shared recomp-image-core reader (plain ISO, CISO,
ZISO); this module keeps only the PSP ISO9660/PARAM.SFO semantics.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import struct

from image_source import open_image

SECTOR = 2048


def identity(path):
    path = Path(path).resolve(strict=True)
    with path.open('rb') as stream:
        sha = hashlib.file_digest(stream, 'sha256').hexdigest()
    return dict(path=str(path), sha256=sha, bytes=path.stat().st_size)


class Iso:
    """PSP ISO9660 view over an open recomp-image-core image (or a path to one)."""

    def __init__(self, image):
        self.owned = not (hasattr(image, 'read') and hasattr(image, 'size'))
        self.image = open_image(image) if self.owned else image
        try:
            self._validate()
        except BaseException:
            self.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def close(self):
        if self.owned:
            self.image.close()

    def _validate(self):
        self.size = self.image.size
        if self.size % SECTOR:
            raise ValueError('ISO size is not sector aligned')
        for sector in range(16, 32):
            data = self.read(sector * SECTOR, SECTOR)
            if data[1:7] != b'CD001\x01':
                raise ValueError('Invalid ISO9660 descriptor')
            if data[0] == 1:
                blocks = self.both32(data, 80)
                if not blocks or blocks * SECTOR > self.size:
                    raise ValueError('ISO volume exceeds physical input')
                self.root = self.record(data[156:156 + data[156]])
                if not self.root['directory']:
                    raise ValueError('ISO root is not a directory')
                break
            if data[0] == 255:
                raise ValueError('Missing ISO primary descriptor')
        else:
            raise ValueError('No bounded ISO primary descriptor')

    @staticmethod
    def both32(data, offset):
        value = struct.unpack_from('<I', data, offset)[0]
        if value != struct.unpack_from('>I', data, offset + 4)[0]:
            raise ValueError('Conflicting ISO endian fields')
        return value

    def read(self, offset, length):
        if offset < 0 or length < 0 or offset + length > self.size:
            raise ValueError('ISO extent out of bounds')
        data = self.image.read(offset, length)
        if len(data) != length:
            raise ValueError('Short ISO read')
        return data

    def record(self, data):
        if len(data) < 34 or data[0] != len(data) or 33 + data[32] > len(data):
            raise ValueError('Malformed ISO directory record')
        if data[25] & 0x80:
            raise ValueError('Multi-extent boot input is unsupported')
        extent, size = self.both32(data, 2), self.both32(data, 10)
        if extent * SECTOR + size > self.size:
            raise ValueError('ISO file extent out of bounds')
        return dict(offset=extent * SECTOR, bytes=size, directory=bool(data[25] & 2),
                    name=data[33:33 + data[32]].decode('ascii').split(';')[0])

    def file(self, path, bound):
        current = self.root
        for name in path.split('/'):
            if not current['directory'] or current['bytes'] > 2 * 1024 * 1024:
                raise ValueError('Invalid or oversized ISO directory')
            data = self.read(current['offset'], current['bytes'])
            entries, position = {}, 0
            while position < len(data):
                length = data[position]
                if not length:
                    position = (position // SECTOR + 1) * SECTOR
                    continue
                if position % SECTOR + length > SECTOR:
                    raise ValueError('ISO record crosses sector')
                entry = self.record(data[position:position + length])
                if entry['name'] in entries:
                    raise ValueError('Duplicate ISO entry')
                entries[entry['name']] = entry
                position += length
            if name not in entries:
                raise ValueError('Missing ISO path: ' + path)
            current = entries[name]
        if current['directory'] or not 0 < current['bytes'] <= bound:
            raise ValueError('Invalid or oversized ISO boot file')
        return self.read(current['offset'], current['bytes'])


def sfo(data):
    if len(data) < 20:
        raise ValueError('Short PARAM.SFO')
    magic, version, keys, values, count = struct.unpack_from('<4sIIII', data)
    if magic != b'\x00PSF' or version != 0x101 or count > 128 or not 20 + count * 16 <= keys <= values <= len(data):
        raise ValueError('Invalid PARAM.SFO header')
    result = {}
    for n in range(count):
        key, kind, length, capacity, value = struct.unpack_from('<HHIII', data, 20 + n * 16)
        if keys + key >= values or length > capacity or values + value + capacity > len(data):
            raise ValueError('PARAM.SFO entry out of bounds')
        end = data.find(b'\0', keys + key, values)
        if end < 0:
            raise ValueError('Unterminated PARAM.SFO key')
        name = data[keys + key:end].decode('utf-8')
        if name in result:
            raise ValueError('Duplicate PARAM.SFO key')
        raw = data[values + value:values + value + length]
        if kind == 0x204:
            if not raw.endswith(b'\0'):
                raise ValueError('Unterminated PARAM.SFO string')
            result[name] = raw[:-1].decode('utf-8')
        elif kind == 0x404 and length == 4:
            result[name] = struct.unpack('<I', raw)[0]
    return result


def inspect(image, output):
    image = image.resolve(strict=True)
    output = output.resolve()
    if output.exists() or image == output or output in image.parents:
        raise ValueError('Use a fresh separate private output')
    with open_image(image) as source:
        before = os.fstat(source.file.fileno())
        iso = Iso(source)
        param = iso.file('PSP_GAME/PARAM.SFO', 65536)
        boot = iso.file('PSP_GAME/SYSDIR/EBOOT.BIN', 64 * 1024 * 1024)
        metadata = sfo(param)
        sha, size = source.sha256(), source.size
        after = os.fstat(source.file.fileno())
        if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
            raise ValueError('Owned ISO changed during inspection')
    output.mkdir(parents=True)
    (output / 'PARAM.SFO').write_bytes(param)
    (output / 'EBOOT.BIN').write_bytes(boot)
    receipt = dict(schema='psprecomp.game-input.v1', status='inspected',
                   image=dict(path=str(image), bytes=size, sha256=sha),
                   metadata=metadata, boot_magic=boot[:4].hex(),
                   param=identity(output / 'PARAM.SFO'), boot=identity(output / 'EBOOT.BIN'),
                   inspector=identity(__file__), executable_started=False)
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    result = inspect(args.image, args.output)
    print(json.dumps(dict(metadata=result['metadata'], image=result['image'], boot_magic=result['boot_magic'])))


if __name__ == '__main__':
    main()
