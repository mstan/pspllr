# SPDX-License-Identifier: MIT
"""Authored ELF fixtures pin section-relative PSP symbols and rejection rules."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).parents[2] / 'tools' / 'baremetal'))
from elf_symbol_functions import extract, relocation_code_pointers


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


def pointer_fixture(*, addend=0, source_file_size=16, target_file_size=32,
                    target_flags=5, target_section_flags=6, source_section_flags=3,
                    extra_kind=None, target_index=1, source_offset=0):
    # Deliberately stripped; program header 0 is non-load. PSP indices must not
    # be compacted to PT_LOAD-only indices, and symbols cannot guide this scan.
    data=bytearray(0x400)
    ident=b'\x7fELF\x01\x01\x01'+bytes(9)
    struct.pack_into('<16sHHIIIIIHHHHHH',data,0,ident,0xffa0,8,1,0x40,52,0x300,0,52,32,3,40,5,4)
    struct.pack_into('<8I',data,52,*([0]*8))
    struct.pack_into('<8I',data,84,1,0x100,0x40,0,target_file_size,32,target_flags,4)
    struct.pack_into('<8I',data,116,1,0x140,0x100,0,source_file_size,16,6,4)
    struct.pack_into('<I',data,0x140,addend)
    records=[(source_offset,(target_index<<16)|(2<<8)|2)]
    if extra_kind is not None:records.append((0,(1<<16)|(2<<8)|extra_kind))
    for index,record in enumerate(records):struct.pack_into('<II',data,0x160+index*8,*record)
    names=b'\0.text\0.data\0.rel.data\0.shstrtab\0'
    data[0x200:0x200+len(names)]=names
    headers=[(0,)*10,
             (1,1,target_section_flags,0x40,0x100,32,0,0,4,0),
             (7,1,source_section_flags,0x100,0x140,16,0,0,4,0),
             (13,0x700000a0,0,0,0x160,len(records)*8,0,2,4,8),
             (23,3,0,0,0x200,len(names),0,0,1,0)]
    for index,header in enumerate(headers):struct.pack_into('<10I',data,0x300+40*index,*header)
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


class RelocationPointersTest(unittest.TestCase):
    def test_stripped_input_uses_original_program_header_indices(self):
        result=relocation_code_pointers(pointer_fixture(),0x08804000)
        self.assertEqual(result['unique_targets'],1)
        item=result['candidates'][0]
        self.assertEqual((item['site'],item['target']),('08804100','08804040'))
        self.assertEqual((item['source_program_header'],item['address_program_header']),(2,1))

    def test_interior_pointer_is_a_block_candidate_without_a_function_extent(self):
        result=relocation_code_pointers(pointer_fixture(addend=4),0)
        self.assertEqual(result['candidates'][0]['target'],'00000044')
        self.assertNotIn('functions',result)
        self.assertNotIn('ranges',result['candidates'][0])

    def test_duplicate_and_overlapping_relocations_do_not_get_partial_values(self):
        for kind,count in [(2,2),(5,1)]:
            with self.subTest(kind=kind):
                result=relocation_code_pointers(pointer_fixture(extra_kind=kind),0)
                self.assertEqual(result['candidates'],[])
                self.assertEqual(result['rejected'],{'overlapping_relocation_write':count})

    def test_bss_data_nonexecutable_and_unaligned_targets_are_not_code_seeds(self):
        for kwargs in [dict(source_file_size=0),dict(target_file_size=0),
                       dict(target_flags=6),dict(target_section_flags=2),
                       dict(source_section_flags=7),dict(addend=1),dict(addend=32)]:
            with self.subTest(kwargs=kwargs):
                self.assertEqual(relocation_code_pointers(pointer_fixture(**kwargs),0)['candidates'],[])

    def test_invalid_segment_identity_and_source_extent_fail_closed(self):
        for kwargs in [dict(target_index=0),dict(source_offset=16)]:
            with self.subTest(kwargs=kwargs),self.assertRaises(ValueError):
                relocation_code_pointers(pointer_fixture(**kwargs),0)


if __name__ == '__main__':
    unittest.main()
