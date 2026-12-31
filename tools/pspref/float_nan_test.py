# SPDX-License-Identifier: GPL-3.0-only
"""NaN results do not depend on the host: PspllrFloat.h holds the PSP's rule and the generated code has no other way."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import xmb_aot


class FloatNan(unittest.TestCase):
    def test_the_recorded_results(self):
        compiler = os.environ.get('CXX') or shutil.which('g++')
        if not compiler: self.skipTest('no C++ compiler')
        with tempfile.TemporaryDirectory(prefix='pspllr-nan-') as folder:
            (Path(folder) / 'Common').mkdir()
            (Path(folder) / 'Common/CommonTypes.h').write_text('#pragma once\n#include <cstdint>\nusing u32=std::uint32_t;\n')
            for level in ('-O0', '-O2', '-O3'):
                with self.subTest(level):
                    program = Path(folder) / ('contract' + level + '.exe')
                    subprocess.run([compiler, '-std=c++17', level, '-Wall', '-Werror', '-static', '-I', folder, '-I', str(HERE / 'runtime'),
                                    str(HERE.parents[1] / 'tests/pspref/float_nan_contract.cpp'), '-o', str(program)], check=True)
                    result = subprocess.run([str(program)], capture_output=True, text=True)
                    self.assertEqual((result.returncode, result.stdout.strip()), (0, 'ok'))

    def test_generated_code_leaves_no_float_arithmetic_to_the_host(self):
        decoder, emitter, _ = xmb_aot.donor(HERE / 'third_party/allegrex-compiler')
        for function, name in enumerate(('Add', 'Sub', 'Mul', 'Div', 'Sqrt', None, None, None)):
            insn = decoder.decode(17 << 26 | 16 << 21 | 3 << 16 | 1 << 11 | 2 << 6 | function, 0x08804000)
            body = xmb_aot.expression(insn, emitter)
            with self.subTest(insn.op):
                self.assertIsNone(re.search(r'mips->f\[\d+\] = [^P]|mips->f\[\d+\] [-+*/] ', body), body)
                self.assertEqual(body.count('PspllrFloat::'), name is not None)
                if name: self.assertIn(f'mips->f[2] = PspllrFloat::{name}(mips->f[1]' + ('' if name == 'Sqrt' else ', mips->f[3]') + ');', body)


if __name__ == '__main__':
    unittest.main()
