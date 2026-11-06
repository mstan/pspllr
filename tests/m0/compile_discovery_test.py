# SPDX-License-Identifier: MIT
"""A checked profile cannot authorize changed code, extents or title hooks."""
import hashlib
import json
from pathlib import Path
import sys
import struct
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path[:0]=[str(Path(__file__).parents[2]/'tools/pspref'),str(Path(__file__).parents[2]/'tools/baremetal')]
import compile_discovery
from elf_symbol_functions import extract
from elf_symbol_functions_test import fixture


def module_fixture():
    raw=bytearray(fixture())
    names=b'\0.text\0.symtab\0.strtab\0.shstrtab\0.rodata.sceModuleInfo\0'
    raw[0x240:0x240+len(names)]=names
    struct.pack_into('<H',raw,44,2);struct.pack_into('<H',raw,48,6)
    struct.pack_into('<8I',raw,84,1,0x1a0,0x100,0,52,52,6,4)
    struct.pack_into('<10I',raw,0x300+5*40,33,1,2,0x100,0x1a0,52,0,0,4,0)
    struct.pack_into('<I',raw,0x300+4*40+20,len(names))
    struct.pack_into('<I',raw,0x100,0x03e00008)  # jr ra; nop
    return bytes(raw)


class CompileDiscoveryTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        self.elf=self.root/'UCUS98653.elf'
        self.raw=module_fixture();self.elf.write_bytes(self.raw)
        self.profile=extract(self.raw,0x08804000,'section-relative')
        self.discovery=self.root/'profile.json'
        self.args=SimpleNamespace(compiler_donor=self.root,elf=self.elf,discovery=self.discovery,output=self.root/'output')

    def write_profile(self):
        self.discovery.write_text(json.dumps(self.profile),encoding='utf-8')

    def test_forged_boundary_table_and_changed_elf_reject_before_compiler(self):
        for mutation in ['boundary','table','bytes']:
            with self.subTest(mutation=mutation):
                self.profile=extract(self.raw,0x08804000,'section-relative')
                self.elf.write_bytes(self.raw)
                if mutation=='boundary':self.profile['functions'][0]['ranges'][0][1]='0880405f'
                if mutation=='table':self.profile['jumptables']=[{'address':'08804040','targets':['08804044']}]
                if mutation=='bytes':self.elf.write_bytes(self.raw[:0x100]+b'\x01'+self.raw[0x101:])
                self.write_profile()
                with patch.object(compile_discovery,'donor') as compiler:
                    with self.assertRaisesRegex(ValueError,'Discovery differs'):compile_discovery.run(self.args)
                    compiler.assert_not_called()
                self.assertFalse(self.args.output.exists())

    def test_exact_bytes_are_frozen_and_filename_cannot_select_game_hooks(self):
        self.write_profile()
        for name in ['recomp/recomp.py','recomp/pspelf.py','recomp/runtime_funcs.json','re/out/psp_nids_ppsspp.tsv']:
            path=self.root/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(b'pinned')
        def driver(path,run_name):
            argv=sys.argv
            self.assertEqual(run_name,'__main__')
            frozen=Path(argv[argv.index('--elf')+1])
            self.assertEqual(frozen.name,'discovered.elf')
            self.assertEqual(frozen.read_bytes(),self.raw)
            self.elf.write_bytes(b'changed after validation')
            self.assertEqual(frozen.read_bytes(),self.raw)
            self.assertEqual(json.loads(Path(argv[argv.index('--ghidra')+1]).read_bytes()),self.profile)
            self.assertIn('--all',argv)
        previous=sys.argv
        with patch.object(compile_discovery,'donor'),patch.object(compile_discovery.subprocess,'check_output',return_value=b'pinned'),patch.object(compile_discovery.runpy,'run_path',side_effect=driver):
            self.assertEqual(compile_discovery.run(self.args),0)
        self.assertIs(sys.argv,previous)
        receipt=json.loads((self.args.output/'discovery-consumer.json').read_bytes())
        self.assertEqual(receipt['input_sha256'],hashlib.sha256(self.raw).hexdigest())
        self.assertFalse(receipt['runtime_or_gameplay_qualified'])

    def test_modified_pinned_compiler_input_is_rejected(self):
        self.write_profile()
        path=self.root/'recomp/recomp.py';path.parent.mkdir();path.write_bytes(b'changed')
        with patch.object(compile_discovery,'donor'),patch.object(compile_discovery.subprocess,'check_output',return_value=b'original'):
            with self.assertRaisesRegex(ValueError,'Pinned compiler input changed'):compile_discovery.run(self.args)
        self.assertFalse(self.args.output.exists())

    def test_generic_elf_without_psp_module_info_rejects_before_compiler(self):
        self.elf.write_bytes(fixture())
        self.profile=extract(fixture(),0x08804000,'section-relative');self.write_profile()
        with patch.object(compile_discovery,'donor') as compiler:
            with self.assertRaisesRegex(ValueError,'PSP module information'):compile_discovery.run(self.args)
            compiler.assert_not_called()
        self.assertFalse(self.args.output.exists())


if __name__=='__main__':unittest.main()
