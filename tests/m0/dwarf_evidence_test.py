# SPDX-License-Identifier: MIT
from pathlib import Path
import struct
import sys
from types import SimpleNamespace
import unittest

sys.path.insert(0,str(Path(__file__).parents[2]/'tools/baremetal'))
from dwarf_evidence import inspect_dwarf,member_offset
from elf_symbol_functions_test import fixture


def debug_fixture():
    raw=bytearray(fixture());raw.extend(bytes(0x800-len(raw)))
    names=b'\0.text\0.symtab\0.strtab\0.shstrtab\0.debug_info\0.debug_abbrev\0.rel.debug_info\0'
    raw[0x500:0x500+len(names)]=names
    abbreviation=bytes([1,0x11,1,0,0,2,0x2e,0,3,8,0x11,1,0x12,1,0,0,0])
    payload=struct.pack('<HIB',2,0,4)+b'\x01\x02entry\0'+struct.pack('<II',0,16)+b'\0'
    info=struct.pack('<I',len(payload))+payload
    raw[0x400:0x400+len(info)]=info;raw[0x440:0x440+len(abbreviation)]=abbreviation
    struct.pack_into('<IIII',raw,0x480,19,(1<<8)|2,23,(1<<8)|2)
    headers=[struct.unpack_from('<10I',raw,0x300+i*40) for i in range(5)]
    headers[4]=(23,3,0,0,0x500,len(names),0,0,1,0)
    headers.extend([(33,1,0,0,0x400,len(info),0,0,1,0),
                    (45,1,0,0,0x440,len(abbreviation),0,0,1,0),
                    (59,9,0,0,0x480,16,2,5,4,8)])
    for i,h in enumerate(headers):struct.pack_into('<10I',raw,0x600+i*40,*h)
    struct.pack_into('<I',raw,32,0x600);struct.pack_into('<H',raw,48,len(headers))
    return bytes(raw)


class DwarfEvidenceTests(unittest.TestCase):
    def test_section_relative_symbol_relocation_preserves_original_bytes(self):
        raw=debug_fixture();before=bytes(raw)
        result=inspect_dwarf(raw,'section-relative')
        self.assertEqual(raw,before)
        self.assertEqual([(f['low'],f['high']) for f in result['functions']],[(0x40,0x50)])
        self.assertEqual(result['normalized_symbol_values'],1)

    def test_virtual_mode_does_not_silently_add_section_origins(self):
        result=inspect_dwarf(debug_fixture(),'virtual')
        self.assertEqual([(f['low'],f['high']) for f in result['functions']],[(0,16)])

    def test_supported_member_offsets_and_unsupported_expressions(self):
        for expression,expected in [(4,4),([0x10,0],0),([0x10,0x84,1],132),
                                    ([0x23,36],36),([0x91,4],None),([0x10,0x80],None),
                                    ([0x10,1,0],None)]:
            with self.subTest(expression=expression):
                self.assertEqual(member_offset(SimpleNamespace(value=expression)),expected)


if __name__=='__main__':unittest.main()
