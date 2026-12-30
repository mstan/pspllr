# SPDX-License-Identifier: GPL-3.0-only
"""A state holds a font library in any condition a title can leave it in: opening, refused by the
title's allocator, open, closed. Loading accepts all of those and nothing else.

Cuts FontLib's code out of sceFont.cpp with and without 0013-closed-font-library-state.patch and
runs both; the donor's own code has to fail, or the test no longer tests the fault.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from dialog_harness import HERE, runtime_source
from dialog_test import function
import native_source

SOURCE = 'Core/HLE/sceFont.cpp'
PATCH = '0013-closed-font-library-state.patch'
CONTRACT = HERE.parents[1] / 'tests/pspref/font_state_contract.cpp'


class FontState(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temporary = tempfile.TemporaryDirectory(prefix='pspllr-font-')
        cls.addClassCleanup(temporary.cleanup)
        work = Path(temporary.name)
        compiler = os.environ.get('PSPLLR_OSK_CXX') or shutil.which('g++') or 'C:/msys64/mingw64/bin/g++.exe'
        environment = dict(os.environ, PATH=str(Path(compiler).parent) + os.pathsep + os.environ['PATH'])
        donor = (runtime_source() / SOURCE).read_bytes().replace(b'\r\n', b'\n')
        patch = (HERE / 'runtime/patches' / PATCH).read_bytes().replace(b'\r\n', b'\n')
        ours = native_source.check_patch_order(runtime_source(), [(PATCH, patch)], work / 'patched')[SOURCE]
        cls.lines = {}
        for who, text in (('donor', donor.decode('utf-8')), ('ours', ours.decode('utf-8'))):
            folder = work / who
            folder.mkdir()
            library = text[text.index('class FontLib {'):]
            types = ''.join(function(text, f'struct {name} {{').rstrip('\n') + ';\n' for name in ('FontNewLibParams', 'NativeFontLib'))
            members = library[library.index('\tstd::vector<u32> fonts_;'):library.index('\tDISALLOW_COPY_AND_ASSIGN(FontLib);')]
            code = ''.join(function(library, name) for name in ('FontLib(FontNewLibParams *params, u32 errorCodePtr) {', 'void Done() {', 'void AllocDone(u32 allocatedAddr) {', 'void DoState(PointerWrap &p) {'))
            (folder / 'cut_types.inc').write_text(types, encoding='utf-8', newline='\n')
            (folder / 'cut_library.inc').write_text(code + members, encoding='utf-8', newline='\n')
            program = folder / 'contract.exe'
            subprocess.run([compiler, '-std=c++17', '-O1', '-D_GLIBCXX_ASSERTIONS', '-I', str(folder), str(CONTRACT), '-o', str(program)], check=True, env=environment)
            output = subprocess.run([str(program)], capture_output=True, encoding='utf-8', env=environment, check=True).stdout
            cls.lines[who] = [(name, *map(int, values)) for name, *values in map(str.split, output.splitlines())]

    def test_every_written_shape_loads_unchanged_and_opens_again(self):
        written = [line for line in self.lines['ours'] if not line[0].startswith('bad-')]
        self.assertEqual(len(written), 4 * 4 + 2 * 3)
        for line in written:
            self.assertEqual(line[1:], (1, 1, 1), line)

    def test_every_other_shape_is_refused(self):
        broken = [line for line in self.lines['ours'] if line[0].startswith('bad-')]
        self.assertEqual(len(broken), 9)
        for line in broken:
            self.assertEqual(line[1], 0, line)

    def test_the_donor_refuses_what_it_wrote(self):
        refused = {line[0] for line in self.lines['donor'] if not line[1] and not line[0].startswith('bad-')}
        self.assertEqual(refused, {'opening', 'closed', 'closed-twice', 'old-opening', 'old-closed'})
        # Our patch only accepts more: whatever the donor loaded still loads.
        for donor, ours in zip(self.lines['donor'], self.lines['ours']):
            self.assertLessEqual(donor[1], ours[1], donor)


if __name__ == '__main__':
    unittest.main()
