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
import native_source
import upstream_source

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

    def test_without_a_setting_the_cache_is_the_users_own(self):
        with mock.patch.dict(os.environ), tempfile.TemporaryDirectory() as home:
            os.environ.pop('PSPLLR_SHARED_CACHE', None); os.environ.pop('CCACHE_DIR', None)
            own = Path(home).resolve() / '.cache/pspllr'
            # Every drive exists, and none of them is taken.
            with mock.patch.object(Path, 'home', return_value=Path(home)), mock.patch.object(Path, 'is_dir', return_value=True):
                self.assertEqual(native_build.shared_root(), own)
                self.assertEqual(native_build.compiler_cache(own / 'work')['CCACHE_DIR'], str(own / 'objects'))
                os.environ['PSPLLR_SHARED_CACHE'] = ''
                self.assertEqual(native_build.shared_root(), own)

    def test_the_argument_names_both_caches(self):
        def started(*arguments, **settings):
            seen = {}
            def build(args, cache): seen.update(cache=cache, shared=native_build.shared_root())
            with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ):
                for name in ('PSPLLR_SHARED_CACHE', 'PSPLLR_BUILD_CACHE'): os.environ.pop(name, None)
                root = Path(folder).resolve(); os.environ.update({k: str(root / v) for k, v in settings.items()})
                given = [a if a.startswith('-') else str(root / a) for a in arguments]
                with mock.patch.object(native_build, 'build', build), mock.patch('sys.argv', ['native_build.py', '--output', str(root / 'out'), *given]), \
                     mock.patch.object(Path, 'home', return_value=root / 'home'), mock.patch('builtins.print'):
                    native_build.main()
                return {k: v.relative_to(root).as_posix() for k, v in seen.items()}
        own = 'home/.cache/pspllr'
        self.assertEqual(started(), dict(cache=own, shared=own))
        self.assertEqual(started('--shared-cache', 'a'), dict(cache='a', shared='a'))
        self.assertEqual(started('--shared-cache', 'a', '--cache', 'b'), dict(cache='b', shared='a'))
        self.assertEqual(started('--shared-cache', 'a', PSPLLR_SHARED_CACHE='c', PSPLLR_BUILD_CACHE='d'), dict(cache='d', shared='a'))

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


@unittest.skipUnless(os.name == 'nt', 'Windows path lengths')
class PathLengthTests(unittest.TestCase):
    """A build fits below an ordinary user folder, and says so before any work when it does not."""
    def test_ordinary_folders_fit(self):
        user = 'C:/Users/' + 'n' * 20
        self.assertEqual(native_build.too_long(Path(user, 'source/repos/dothackLinkRecomp/build/cache'), Path(user, '.cache/pspllr'),
            Path(user, 'source/repos/dothackLinkRecomp/build/app'), 'native-release'), '')

    def test_each_folder_is_measured_against_its_own_limit(self):
        short, folder = Path('C:/x'), lambda length: Path('C:/' + 'd' * (length - 3))
        for place, option, most in ((0, '-Cache', 101), (1, '-SharedCache', 80), (2, '-Output', 139)):
            def said(length):
                folders = [short] * 3; folders[place] = folder(length)
                return native_build.too_long(*folders, 'native-release')
            self.assertEqual(said(most), '')
            self.assertIn(f'has {most + 1} characters and at most {most} fit', said(most + 1))
            self.assertIn('with ' + option, said(most + 1))

    def test_the_build_stops_before_it_creates_anything(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ):
            root = Path(folder).resolve(); deep = root / ('d' * (110 - len(str(root))))
            argv = ['native_build.py', '--output', str(root / 'out'), '--shared-cache', str(root / 's'), '--cache', str(deep)]
            with mock.patch('sys.argv', argv), mock.patch.object(native_build, 'build') as build, mock.patch('builtins.print'), \
                 self.assertRaisesRegex(SystemExit, 'too long for Windows'): native_build.main()
            build.assert_not_called()
            self.assertEqual(list(root.iterdir()), [])

    def test_the_stated_length_is_the_donors(self):
        shared = os.environ.get('PSPLLR_SHARED_CACHE')
        donor = shared and Path(shared) / 'upstream-exports' / upstream_source.RUNTIME_REVISION
        if not donor or not donor.is_dir(): self.skipTest('Set PSPLLR_SHARED_CACHE to a cache with the donor')
        names = (os.path.relpath(os.path.join(folder, name), donor).replace(os.sep, '/')
                 for folder, _, files in os.walk(donor) for name in files)
        self.assertEqual(max(len(name) for name in names if not native_source.unused(name)), native_source.LONGEST_NAME)

    def test_a_donor_name_beyond_the_limit_is_fetched_and_left_out(self):
        """With Git's default settings: the user's and the system's configuration are not read."""
        long = 'reference/' + '/'.join(['n' * 60] * 3) + '/shader.comp'
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve(); (root / 'git.ini').write_text(
                '[protocol "file"]\nallow = always\n[user]\nname = t\nemail = t\n[core]\nautocrlf = false\n')
            def extended(path): return '\\\\?\\' + str(path).replace('/', '\\')
            def git(where, *arguments): return subprocess.run(['git', '-c', 'core.longpaths=true', '-C', str(where), *arguments], check=True, capture_output=True, text=True).stdout.strip()
            def write(where, names):
                for name in names:
                    path = Path(extended(where / name)); path.parent.mkdir(parents=True, exist_ok=True); path.write_text(name)
            with mock.patch.dict(os.environ, GIT_CONFIG_GLOBAL=str(root / 'git.ini'), GIT_CONFIG_NOSYSTEM='1', PSPLLR_BUILD_LOG=str(root / 'log.txt')):
                for name, files in (('cross', ('spirv.cpp', 'shaders-msl/a.comp', long)), ('donor', ('CMakeLists.txt', 'ios/main.mm', 'Core/a.cpp'))):
                    (root / name).mkdir(); git(root / name, 'init', '-q'); write(root / name, files)
                    if name == 'donor': git(root / name, 'submodule', '--quiet', 'add', (root / 'cross').as_uri(), 'ext/SPIRV-Cross')
                    git(root / name, 'add', '-A'); git(root / name, 'commit', '-q', '-m', name)
                shared = root / ('s' * 60); checkout = shared / 'upstream/ppsspp'
                self.assertGreater(len(str(checkout / 'ext/SPIRV-Cross' / long)), native_build.WINDOWS_PATH)
                revision = git(root / 'donor', 'rev-parse', 'HEAD')
                with mock.patch('builtins.print'):
                    output = native_source.export(upstream_source.checkout(checkout, (root / 'donor').as_uri(), revision), shared, revision)
                expected = {'.gitmodules', 'CMakeLists.txt', 'Core/a.cpp', 'ext/SPIRV-Cross/spirv.cpp', 'pspllr-export.json'}
                found = lambda where: {path.relative_to(where).as_posix() for path in where.rglob('*') if path.is_file()}
                self.assertEqual(found(output), expected)
                # An export from before the rule holds them; the build's own copy does not.
                write(output, ('ios/main.mm', 'ext/SPIRV-Cross/shaders-msl/a.comp'))
                native_source.copy_donor(output, root / 'copy')
                self.assertEqual(found(root / 'copy'), expected)
            for name in ('cross', 'donor', shared.name):  # Git's objects are read-only, and some names too long to remove
                for where, _, files in os.walk(extended(root / name)):
                    for file in files: os.chmod(os.path.join(where, file), 0o600)
                shutil.rmtree(extended(root / name))

if __name__ == '__main__':
    unittest.main()
