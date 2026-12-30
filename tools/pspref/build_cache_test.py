# SPDX-License-Identifier: MIT
"""Two build folders share compiled objects, and sharing does not change them."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
from unittest import mock

import native_build

SOURCE = '#include "part.h"\nconst char *where() { return __FILE__; }\nconst char *part() { return PART; }\n'


class SharedCacheTests(unittest.TestCase):
    def test_settings_follow_the_environment(self):
        with mock.patch.dict(os.environ, PSPLLR_SHARED_CACHE=tempfile.gettempdir()):
            os.environ.pop('CCACHE_DIR', None)
            root = Path(tempfile.gettempdir()).resolve()
            self.assertEqual(native_build.shared_root(), root)
            self.assertEqual(native_build.compiler_cache(root / 'work')['CCACHE_DIR'], str(root / 'objects'))
            os.environ['CCACHE_DIR'] = 'elsewhere'
            self.assertEqual(native_build.compiler_cache(root / 'work')['CCACHE_DIR'], 'elsewhere')

    def test_a_second_folder_reuses_the_objects_of_the_first(self):
        compiler, ccache = shutil.which('g++'), shutil.which('ccache')
        if not compiler or not ccache: self.skipTest('needs g++ and ccache on PATH')
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            def build(work, launcher=(ccache,), text=SOURCE):
                """What the build driver does: absolute paths, and the maps that native_build.build writes."""
                (work / 'Source/runtime').mkdir(parents=True, exist_ok=True); (work / 'build').mkdir(exist_ok=True)
                (work / 'Source/runtime/a.cpp').write_text(text)
                (work / 'Source/runtime/part.h').write_text('inline const char *PART = __FILE__;\n')
                env = dict(os.environ, CCACHE_DIR=str(root / 'objects'))
                with mock.patch.dict(os.environ, env): env.update(native_build.compiler_cache(work))
                source = (work / 'Source').as_posix()
                subprocess.run([*launcher, compiler, '-std=c++17', '-O2', '-g0', f'-ffile-prefix-map={source}=/pspllr-source',
                    '-ffile-prefix-map=../Source=pspllr-source', f'-I{source}/runtime', '-MD', '-MF', 'a.d', '-o', 'a.obj',
                    '-c', f'{source}/runtime/a.cpp'], cwd=work / 'build', env=env, check=True)
                return (work / 'build/a.obj').read_bytes()
            def hits():
                text = subprocess.run([ccache, '--print-stats'], env=dict(os.environ, CCACHE_DIR=str(root / 'objects')),
                                      capture_output=True, text=True, check=True).stdout
                counts = dict(re.findall(r'^(\w+)\t(\d+)$', text, re.M))
                return int(counts['direct_cache_hit']) + int(counts['preprocessed_cache_hit']), int(counts['cache_miss'])
            first = build(root / 'one')
            self.assertEqual(hits(), (0, 1))
            second = build(root / 'two/deeper')
            self.assertEqual(hits(), (1, 1))
            self.assertEqual(first, second)
            # Except for the spelling of source names it is the object of a build without ccache,
            # and it names no folder of this machine.
            plain = build(root / 'three', launcher=())
            for name in (b'a.cpp', b'part.h'):
                self.assertRegex(plain, rb'/pspllr-source[/\\]runtime[/\\]' + re.escape(name) + rb'\0', re.findall(rb'[ -~]*(?:a[.]cpp|part[.]h)', plain))
                self.assertRegex(first, rb'(?<!/)pspllr-source[/\\]runtime[/\\]' + re.escape(name) + rb'\0')
            def code(work):
                raw = root / 'text.bin'
                subprocess.run([shutil.which('objcopy'), '-O', 'binary', '-j', '.text', work / 'build/a.obj', raw], check=True)
                return raw.read_bytes()
            self.assertEqual(code(root / 'one'), code(root / 'three'))
            self.assertNotIn(root.name.encode(), first)
            build(root / 'two/deeper', text=SOURCE + 'int more;\n')
            self.assertEqual(hits(), (1, 2))


if __name__ == '__main__':
    unittest.main()
