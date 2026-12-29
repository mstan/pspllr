# SPDX-License-Identifier: GPL-3.0-only
"""Runs the shipped system dialog sources without the emulator, for osk_test and dialog_test."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import tempfile
import unittest

from native_source import copy_changed
import osk_assets
from upstream_source import RUNTIME_REVISION

HERE = Path(__file__).resolve().parent
CACHE = Path(os.environ.get('PSPLLR_BUILD_CACHE') or 'G:/Caches/pspllr')
SOURCES = HERE / 'runtime/Core/Dialog'


def runtime_source():
    for choice in (os.environ.get('PSPLLR_RUNTIME_SOURCE'), CACHE / 'upstream-exports' / RUNTIME_REVISION):
        if choice and (Path(choice) / 'ext/imgui/imstb_truetype.h').is_file():
            return Path(choice)
    raise unittest.SkipTest('No runtime source: set PSPLLR_RUNTIME_SOURCE or PSPLLR_BUILD_CACHE')


class DialogTest(unittest.TestCase):
    # The driver, and the shipped sources it plays.
    DRIVER, PARTS = '', ()

    @classmethod
    def setUpClass(cls):
        if not cls.DRIVER:
            raise unittest.SkipTest('only the base of the dialog tests')
        cls.compiler = os.environ.get('PSPLLR_OSK_CXX') or shutil.which('g++') or 'C:/msys64/mingw64/bin/g++.exe'
        cls.temporary = tempfile.TemporaryDirectory(prefix='pspllr-dialog-')
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.work = Path(cls.temporary.name)
        cls.environment = dict(os.environ, PATH=str(Path(cls.compiler).parent) + os.pathsep + os.environ['PATH'])
        cls.assets = osk_assets.prepare(CACHE)
        program = cls.compile('driver', HERE / cls.DRIVER, *(SOURCES / part for part in cls.PARTS))
        cls.process = subprocess.Popen([str(program), str(cls.assets[osk_assets.DICTIONARY].parent)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                       encoding='utf-8', env=cls.environment)
        cls.addClassCleanup(cls.stop)

    @classmethod
    def compile(cls, name, *sources, options=('-Wall', '-Wextra', '-Werror')):
        program = cls.work / (name + '.exe')
        subprocess.run([cls.compiler, '-std=c++17', '-O2', *options, '-isystem', str(runtime_source()), '-I', str(SOURCES), '-I', str(HERE),
                        *map(str, sources), '-o', str(program)], check=True, env=cls.environment)
        return program

    @classmethod
    def stop(cls):
        cls.process.stdin.close()
        cls.process.wait(timeout=10)
        cls.process.stdout.close()

    def ask(self, line):
        self.process.stdin.write(line + '\n')
        self.process.stdin.flush()
        answer = self.process.stdout.readline()
        self.assertTrue(answer, 'the dialog stopped on ' + line)
        return answer.rstrip('\n')

    def do(self, *lines):
        for line in lines:
            self.assertEqual(self.ask(line), 'ok', line)

    def draw(self, name, scale=1, frame=0, command='draw'):
        path = self.work / (name + '.ppm')
        figures = json.loads(self.ask(f'{command} {scale} {frame} {path.as_posix()}'))
        data = path.read_bytes()
        header, pixels = data[:15], data[-480 * scale * 272 * scale * 3:]
        self.assertTrue(header.startswith(b'P6'))
        keep = os.environ.get('PSPLLR_OSK_PICTURES')
        if keep:
            copy_changed(path, Path(keep) / path.name)

        def pixel(x, y):
            at = (y * scale * 480 * scale + x * scale) * 3
            return tuple(pixels[at:at + 3])
        # One frame has to fit the runtime's vertex and list buffers.
        self.assertLess(figures['vertices'] * 24, 0x10000 * 0.6, name)
        self.assertLess(figures['stamps'] * 9 + figures['vertices'] * 3 // 2, 0x10000 // 4 * 0.6, name)
        return pixels, pixel

    def near(self, got, wanted, tolerance=14):
        self.assertTrue(all(abs(a - b) <= tolerance for a, b in zip(got, wanted)), f'{got} is not close to {wanted}')
