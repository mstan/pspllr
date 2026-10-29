# SPDX-License-Identifier: MIT
"""Exercise owned ISO inspection with small synthetic containers, never games."""
import json
from pathlib import Path
import struct
import tempfile
import unittest

from game_input import Iso, SECTOR, inspect, sfo


def param():
    key = b'DISC_ID\0'
    value = b'ULUS00000\0'
    return struct.pack('<4sIIII', b'\0PSF', 0x101, 36, 36 + len(key), 1) + struct.pack(
        '<HHIII', 0, 0x204, len(value), len(value), 0) + key + value


def entry(name, sector, size, directory=False):
    name = name if isinstance(name, bytes) else name.encode()
    data = bytearray(33 + len(name) + (not len(name) % 2))
    data[0] = len(data)
    struct.pack_into('<I', data, 2, sector)
    struct.pack_into('>I', data, 6, sector)
    struct.pack_into('<I', data, 10, size)
    struct.pack_into('>I', data, 14, size)
    data[25] = 2 if directory else 0
    data[32] = len(name)
    data[33:33 + len(name)] = name
    return data


def fixture():
    data = bytearray(32 * SECTOR)
    data[16 * SECTOR:16 * SECTOR + 7] = b'\x01CD001\x01'
    struct.pack_into('<I', data, 16 * SECTOR + 80, 32)
    struct.pack_into('>I', data, 16 * SECTOR + 84, 32)
    root = entry(b'\0', 20, SECTOR, True)
    data[16 * SECTOR + 156:16 * SECTOR + 156 + len(root)] = root
    for sector, entries in [(20, [entry('PSP_GAME', 21, SECTOR, True)]),
                            (21, [entry('PARAM.SFO;1', 23, len(param())), entry('SYSDIR', 22, SECTOR, True)]),
                            (22, [entry('EBOOT.BIN;1', 24, 8)])]:
        raw = b''.join(entries)
        data[sector * SECTOR:sector * SECTOR + len(raw)] = raw
    data[23 * SECTOR:23 * SECTOR + len(param())] = param()
    data[24 * SECTOR:24 * SECTOR + 8] = b'~PSPtest'
    return data


class InputTests(unittest.TestCase):
    def test_inspection_pins_owned_input_and_bounded_boot_files(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            image = root / 'input.iso'
            image.write_bytes(fixture())
            result = inspect(image, root / 'capture')
            self.assertEqual(result['metadata']['DISC_ID'], 'ULUS00000')
            self.assertEqual(result['image']['bytes'], 32 * SECTOR)
            self.assertEqual((root / 'capture/EBOOT.BIN').read_bytes(), b'~PSPtest')
            self.assertEqual(json.loads((root / 'capture/receipt.json').read_text())['status'], 'inspected')
            self.assertFalse(result['executable_started'])
            with self.assertRaises(ValueError):
                inspect(image, root / 'capture')

    def test_rejects_descriptor_and_volume_bounds(self):
        for mutation in ('magic', 'volume', 'endian'):
            with self.subTest(mutation=mutation), tempfile.TemporaryFile() as stream:
                data = fixture()
                if mutation == 'magic':
                    data[16 * SECTOR + 1] = 0
                else:
                    struct.pack_into('<I', data, 16 * SECTOR + 80, 999)
                    if mutation == 'volume':
                        struct.pack_into('>I', data, 16 * SECTOR + 84, 999)
                stream.write(data)
                with self.assertRaises(ValueError):
                    Iso(stream)

    def test_rejects_missing_oversized_and_out_of_bounds_boot_extent(self):
        with tempfile.TemporaryFile() as stream:
            stream.write(fixture())
            iso = Iso(stream)
            with self.assertRaises(ValueError):
                iso.file('PSP_GAME/ABSENT', 1024)
            with self.assertRaises(ValueError):
                iso.file('PSP_GAME/SYSDIR/EBOOT.BIN', 4)
            with self.assertRaises(ValueError):
                iso.record(entry('bad', 999, 8))

    def test_sfo_rejects_bad_string_and_value_bounds(self):
        self.assertEqual(sfo(param()), {'DISC_ID': 'ULUS00000'})
        for offset, value in [(0, 65), (8, 0), (len(param()) - 1, 65)]:
            with self.subTest(offset=offset):
                data = bytearray(param())
                data[offset] = value
                with self.assertRaises(ValueError):
                    sfo(data)


if __name__ == '__main__':
    unittest.main()
