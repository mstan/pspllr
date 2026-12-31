# SPDX-License-Identifier: MIT
"""What a Linux package holds, what it leaves to the player's system, and how long it lives."""
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

import linux_appimage
import linux_package
import linux_run_package
import native_package
import pspllr_launcher

ELF = b'\x7fELF' + b'\0' * 60
COVER = b'\xff\xd8\xff\xe0cover'


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(); self.addCleanup(folder.cleanup)
        self.work = Path(folder.name).resolve(); self.output = self.work / 'app'

    def stage(self, extra=()):
        for name, data in {'Game': ELF, 'native/PSPLLR': ELF, 'lib/libSDL3.so.0': ELF, 'python/bin/python3': b'#!/bin/sh\n',
                           'title.json': json.dumps(dict(title='.hack//Link')).encode(), 'assets/img/boxart.jpg': COVER,
                           'README.txt': b'Hello', **dict(extra)}.items():
            path = self.output / name; path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(data)
            path.chmod(0o755 if data[:2] in (b'\x7fE', b'#!') else 0o644)
        return sorted(path for path in self.output.rglob('*') if path.is_file())


class LayoutTests(Case):
    def test_the_player_folder_is_carried_whole(self):
        files = self.stage(); root = linux_appimage.lay_out(self.work / 'AppDir', self.output, files, 'Game', '.hack//Link')
        for path in files:
            self.assertEqual((root / 'app' / path.relative_to(self.output)).read_bytes(), path.read_bytes())
        self.assertEqual({path.name for path in root.iterdir()}, {'AppRun', 'Game.desktop', 'Game.svg', '.DirIcon', 'app'})
        self.assertIn('mimalloc', (root / 'app/licenses/appimage/RUNTIME-NOTICES.txt').read_text(encoding='utf-8'))
        self.assertIn('\nName=.hack//Link\nExec=Game\nIcon=Game\n', (root / 'Game.desktop').read_text())

    def test_the_start_script_keeps_the_mount_and_the_library_path(self):
        root = linux_appimage.lay_out(self.work / 'AppDir', self.output, self.stage(), 'Game', 'Game')
        lines = [line for line in (root / 'AppRun').read_text().splitlines() if not line.startswith('#')]
        self.assertIn('export PSPLLR_STAY=1', lines); self.assertEqual(lines[-1], 'exec "${here%/*}/app/Game" "$@"')
        self.assertNotIn('LD_LIBRARY_PATH', '\n'.join(lines))

    def test_the_launcher_must_be_in_the_stage(self):
        for name in ('Other', '../Game', 'My Game'):
            with self.assertRaisesRegex(ValueError, 'package launcher'):
                linux_appimage.lay_out(self.work / 'AppDir', self.output, self.stage(), name, 'Game')

    def test_the_picture_is_the_icon_then_the_cover_then_a_plain_one(self):
        self.stage(); png = lambda text: b'\x89PNG\r\n\x1a\n' + text
        pictures = [(16, png(b'small')), (0, png(b'large')), (48, b'a bitmap')]
        icon, at = struct.pack('<HHH', 0, 1, len(pictures)), 6 + 16 * len(pictures)
        for width, data in pictures:
            icon += struct.pack('<BBBBHHII', width, width, 0, 0, 1, 32, len(data), at); at += len(data)
        icon += b''.join(data for _, data in pictures)
        self.assertEqual(linux_appimage.picture(self.output, icon), ('.png', png(b'large')))
        suffix, svg = linux_appimage.picture(self.output); self.assertEqual(suffix, '.svg'); self.assertIn(b'data:image/jpeg;base64,', svg)
        (self.output / 'assets/img/boxart.jpg').unlink()
        self.assertEqual(linux_appimage.picture(self.output), ('.svg', linux_appimage.PLAIN_SVG))


class RunScriptTests(unittest.TestCase):
    def test_the_self_extracting_script_leaves_the_library_path_alone(self):
        # A packaged readline stopped Arch's /bin/sh, and with it the whole package.
        self.assertNotIn('LD_LIBRARY_PATH', linux_run_package.HEADER)


class LibraryTests(Case):
    def check(self, names, extra=()):
        files = {path.relative_to(self.output).as_posix(): path for path in self.stage(extra)}
        with mock.patch.object(linux_appimage, 'needed', side_effect=lambda path: names.get(Path(path).name, [])):
            linux_appimage.check_libraries(files)

    def test_packaged_and_system_libraries_are_enough(self):
        self.check({'PSPLLR': ['libSDL3.so.0', 'libstdc++.so.6', 'libGL.so.1', 'libc.so.6'], 'libSDL3.so.0': ['libm.so.6']})

    def test_a_library_that_is_nowhere_is_named(self):
        with self.assertRaisesRegex(ValueError, r'native/PSPLLR needs libavcodec\.so\.60'):
            self.check({'PSPLLR': ['libavcodec.so.60']})

    def test_a_library_of_the_graphics_driver_is_not_packaged(self):
        for name in ('libstdc++.so.6', 'libdrm.so.2', 'libwayland-client.so.0', 'libexpat.so.1', 'libxcb-dri3.so.0'):
            shutil.rmtree(self.output, ignore_errors=True)
            with self.assertRaisesRegex(ValueError, 'packages the system library'):
                self.check({}, {'lib/' + name: ELF})

    def test_own_libraries_are_not_the_systems(self):
        for name in ('libSDL3.so.0', 'libSDL2-2.0.so.0', 'libSDL3_ttf.so.0', 'libfribidi.so.0', 'libzstd.so.1', 'libcrypto.so.3', 'libgcrypt.so.20'):
            self.assertIsNone(linux_package.HOST_LIBRARIES.fullmatch(name), name)


class FormatTests(unittest.TestCase):
    def test_a_package_name_says_its_kind(self):
        kinds = {'a.zip': 'zip'} if os.name == 'nt' else {'a.AppImage': 'AppImage', 'a.run': 'run'}
        for name, kind in kinds.items(): self.assertEqual(native_package.package_format(name), kind)
        for name in ('a.tar.gz', 'a', 'a.AppImage' if os.name == 'nt' else 'a.zip'):
            with self.assertRaisesRegex(ValueError, 'packages use'): native_package.package_format(name)


class HostTests(unittest.TestCase):
    def environment(self, **values):
        with mock.patch.dict(os.environ, values, clear=True):
            pspllr_launcher.host_library_path()
            return os.environ.get('LD_LIBRARY_PATH')

    def test_the_menu_and_the_game_get_the_players_library_path(self):
        self.assertEqual(self.environment(LD_LIBRARY_PATH='/mount/lib:/own', RECOMP_HOST_LD_LIBRARY_PATH='/own'), '/own')
        self.assertIsNone(self.environment(LD_LIBRARY_PATH='/mount/lib', RECOMP_HOST_LD_LIBRARY_PATH=''))
        self.assertEqual(self.environment(LD_LIBRARY_PATH='/own'), '/own')

    def test_the_host_stays_until_the_game_ends(self):
        game = subprocess.Popen([sys.executable, '-c', 'import time;time.sleep(0.5);raise SystemExit(7)'])
        self.assertEqual(pspllr_launcher.stay(game), 7)

    @unittest.skipIf(os.name == 'nt', 'POSIX signals')
    def test_ending_the_host_ends_the_game(self):
        code = ('import subprocess,sys;sys.path.insert(0,%r);import pspllr_launcher as l;'
                'p=subprocess.Popen(["sleep","60"]);print(p.pid,flush=True);l.stay(p)' % str(Path(__file__).parent))
        with subprocess.Popen([sys.executable, '-c', code], stdout=subprocess.PIPE, text=True) as host:
            game = int(host.stdout.readline()); time.sleep(0.3); host.terminate(); host.wait(10)
        with self.assertRaises(ProcessLookupError): os.kill(game, 0)


@unittest.skipUnless(sys.platform == 'linux' and shutil.which('mksquashfs') and shutil.which('gcc') and os.environ.get('PSPLLR_TEST_DOWNLOADS'),
                     'PSPLLR_TEST_DOWNLOADS names a folder for the pinned loader')
class WriteTests(Case):
    def test_a_written_package_starts_and_is_the_same_each_time(self):
        source = self.work / 'game.c'
        source.write_text('#include <stdio.h>\n#include <stdlib.h>\nint main(int n,char**v){FILE*f=fopen(getenv("RESULT"),"w");'
                          'fprintf(f,"%s %s",getenv("PSPLLR_STAY"),n>1?v[1]:"");return 0;}\n')
        subprocess.run(['gcc', str(source), '-o', str(self.work / 'Game')], check=True)
        program = (self.work / 'Game').read_bytes(); extra = {name: program for name in ('Game', 'native/PSPLLR', 'lib/libSDL3.so.0')}
        files = self.stage(extra); digests = []
        for name in ('one', 'two'):
            digests.append(linux_appimage.write(self.work / (name + '.AppImage'), self.output, files, 'Game', os.environ['PSPLLR_TEST_DOWNLOADS']))
        self.assertEqual(*digests)
        result = self.work / 'result'
        subprocess.run([str(self.work / 'one.AppImage'), 'a b'], check=True, timeout=30,
                       env=dict(os.environ, RESULT=str(result), APPIMAGE_EXTRACT_AND_RUN='1'))
        self.assertEqual(result.read_text(), '1 a b')
        with self.assertRaisesRegex(ValueError, 'overwrite'):
            linux_appimage.write(self.work / 'one.AppImage', self.output, files, 'Game', os.environ['PSPLLR_TEST_DOWNLOADS'])


if __name__ == '__main__':
    unittest.main()
