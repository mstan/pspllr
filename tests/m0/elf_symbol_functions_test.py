# SPDX-License-Identifier: MIT
"""Authored ELF fixtures pin section-relative PSP symbols and rejection rules."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).parents[2] / 'tools' / 'baremetal'))
from elf_symbol_functions import extract


def fixture(symbols=None, *, section_flags=6, file_size=32, load_flags=5, load_offset=0x100):
    # .text starts at virtual 0x40, but its first function's st_value is zero.
    # This is the nonzero section-origin case present in the Puzzle Bobble PRX.
    symbols = symbols if symbols is not None else [('entry', 0, 16, 1)]
    section_names = b'\0.text\0.symtab\0.strtab\0.shstrtab\0'
    strings = bytearray(b'\0')
    entries = bytearray(16)
    for name, value, size, section in symbols:
        at = len(strings)
        strings.extend(name.encode() + b'\0')
        entries.extend(struct.pack('<IIIBBH', at, value, size, 0x12, 0, section))
    data = bytearray(0x400)
    ident = b'\x7fELF\x01\x01\x01' + bytes(9)
    struct.pack_into('<16sHHIIIIIHHHHHH', data, 0, ident, 0xffa0, 8, 1, 0x40, 52, 0x300, 0, 52, 32, 1, 40, 5, 4)
    struct.pack_into('<8I', data, 52, 1, load_offset, 0x40, 0, file_size, 32, load_flags, 4)
    data[0x100:0x120] = bytes(32)
    data[0x140:0x140 + len(entries)] = entries
    data[0x200:0x200 + len(strings)] = strings
    data[0x240:0x240 + len(section_names)] = section_names
    headers = [(0,) * 10,
               (1, 1, section_flags, 0x40, 0x100, 32, 0, 0, 4, 0),
               (7, 2, 0, 0, 0x140, len(entries), 3, 1, 4, 16),
               (15, 3, 0, 0, 0x200, len(strings), 0, 0, 1, 0),
               (23, 3, 0, 0, 0x240, len(section_names), 0, 0, 1, 0)]
    for index, header in enumerate(headers):
        struct.pack_into('<10I', data, 0x300 + index * 40, *header)
    return bytes(data)


class SymbolFunctionsTest(unittest.TestCase):
    def test_section_origin_is_added_before_load_bias(self):
        result = extract(fixture(), 0x08804000, 'section-relative')
        self.assertEqual(result['functions'][0]['ranges'], [['08804040', '0880404f']])
        self.assertEqual(result['summary']['accepted_symbols'], 1)
        # Virtual interpretation must not silently recover the out-of-section value.
        self.assertEqual(extract(fixture(), 0x08804000, 'virtual')['functions'], [])

    def test_linked_virtual_values_do_not_get_section_origin_twice(self):
        result = extract(fixture([('entry', 0x40, 16, 1)]), 0, 'virtual')
        self.assertEqual(result['functions'][0]['addr'], '00000040')

    def test_zero_size_undefined_unaligned_and_out_of_bounds_are_not_roots(self):
        data = fixture([('zero', 0, 0, 1), ('undef', 0, 4, 0),
                        ('odd', 1, 4, 1), ('overrun', 28, 8, 1)])
        result = extract(data, 0, 'section-relative')
        self.assertEqual(result['functions'], [])
        self.assertEqual(sum(result['summary']['rejected'].values()), 4)

    def test_noncode_bss_and_inconsistent_loads_are_rejected(self):
        for kwargs in [dict(section_flags=2), dict(file_size=0),
                       dict(load_flags=6), dict(load_offset=0x104)]:
            with self.subTest(kwargs=kwargs):
                self.assertEqual(extract(fixture(**kwargs), 0, 'section-relative')['functions'], [])

    def test_aliases_merge_but_interior_entries_do_not_shorten_the_host(self):
        data = fixture([('host', 0, 32, 1), ('alias', 0, 32, 1), ('inside', 16, 16, 1)])
        result = extract(data, 0, 'section-relative')
        self.assertEqual(result['summary']['unique_entries'], 2)
        self.assertEqual(result['functions'][0]['aliases'], ['alias', 'host'])
        self.assertEqual(result['functions'][0]['ranges'], [['00000040', '0000005f']])

    def test_conflicting_alias_sizes_are_not_arbitrarily_chosen(self):
        result = extract(fixture([('a', 0, 16, 1), ('b', 0, 32, 1)]), 0, 'section-relative')
        self.assertEqual(result['functions'], [])
        self.assertEqual(result['summary']['rejected'], {'conflicting_alias_extent': 2})

    def test_an_overlapping_load_cannot_hide_behind_a_different_file_offset(self):
        data = bytearray(fixture())
        struct.pack_into('<H', data, 44, 2)
        struct.pack_into('<8I', data, 84, 1, 0x180, 0x48, 0, 16, 16, 5, 4)
        result = extract(bytes(data), 0, 'section-relative')
        self.assertEqual(result['summary']['rejected'], {'not_one_executable_file_backed_load': 1})

    def test_non_mips_and_non_executable_inputs_reject(self):
        for offset, value in [(18, 3), (16, 1)]:
            data = bytearray(fixture())
            struct.pack_into('<H', data, offset, value)
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                extract(bytes(data), 0, 'section-relative')

    def test_wrapping_address_and_invalid_configuration_are_rejected(self):
        self.assertEqual(extract(fixture(), 0xffffffc0, 'section-relative')['summary']['rejected'], {'address_wrap': 1})
        for base, mode in [(True, 'virtual'), (1, 'virtual'), (-4, 'virtual'), (0, 'guess')]:
            with self.subTest(base=base, mode=mode), self.assertRaises(ValueError):
                extract(fixture(), base, mode)


if __name__ == '__main__':
    unittest.main()
