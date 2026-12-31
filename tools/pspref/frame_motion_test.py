# SPDX-License-Identifier: GPL-3.0-only
"""Pictures between a title's own: the rules (GPU/Common/PspllrFrameMotionRules.h) and what is drawn again (PspllrFrameReplay)."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


class FrameMotion(unittest.TestCase):
    def build_and_run(self, *sources):
        compiler = os.environ.get('PSPLLR_OSK_CXX') or shutil.which('g++') or 'C:/msys64/mingw64/bin/g++.exe'
        environment = dict(os.environ, PATH=str(Path(compiler).parent) + os.pathsep + os.environ['PATH'])
        with tempfile.TemporaryDirectory(prefix='pspllr-motion-') as folder:
            program = Path(folder) / 'contract.exe'
            subprocess.run([compiler, '-std=c++17', '-O1', '-Wall', '-Werror', '-I', str(HERE / 'runtime'),
                            '-I', str(HERE.parents[1] / 'external/recomp-presentation-core/include'),
                            *map(str, sources), '-o', str(program)], check=True, env=environment)
            self.assertEqual(subprocess.run([str(program)], env=environment, capture_output=True, text=True).stdout.strip(), 'ok')

    def test_the_scene_and_the_2d_over_it_are_told_apart(self):
        self.build_and_run(HERE.parents[1] / 'tests/pspref/frame_motion_contract.cpp')

    def test_a_picture_is_kept_paired_and_posed(self):
        self.build_and_run(HERE.parents[1] / 'tests/pspref/frame_replay_contract.cpp', HERE / 'runtime/GPU/Common/PspllrFrameReplay.cpp')


if __name__ == '__main__':
    unittest.main()
