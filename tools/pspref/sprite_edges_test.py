# SPDX-License-Identifier: GPL-3.0-only
"""2D pictures rendered above the console's resolution read only their own texels (0014-sprite-edges.patch)."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


class SpriteEdges(unittest.TestCase):
    def test_the_contract(self):
        compiler = os.environ.get('PSPLLR_OSK_CXX') or shutil.which('g++') or 'C:/msys64/mingw64/bin/g++.exe'
        environment = dict(os.environ, PATH=str(Path(compiler).parent) + os.pathsep + os.environ['PATH'])
        with tempfile.TemporaryDirectory(prefix='pspllr-sprite-') as folder:
            program = Path(folder) / 'contract.exe'
            subprocess.run([compiler, '-std=c++20', '-O1', '-Wall', '-Werror', '-I', str(HERE / 'runtime'),
                            str(HERE.parents[1] / 'tests/pspref/sprite_edges_contract.cpp'), '-o', str(program)], check=True, env=environment)
            self.assertEqual(subprocess.run([str(program)], check=True, env=environment, capture_output=True, text=True).stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
