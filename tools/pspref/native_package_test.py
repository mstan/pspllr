# SPDX-License-Identifier: MIT
"""What a build starts with and what a package gains from its title."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

import native_package

ENGINE = Path(__file__).resolve().parents[2]


class PackageTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(); self.addCleanup(folder.cleanup)
        self.work = Path(folder.name).resolve(); self.title = self.work / 'game/game.toml'
        self.title.parent.mkdir(); (self.work / 'app').mkdir()

    def test_the_player_readme_is_shipped(self):
        (self.title.parent / 'players.txt').write_bytes(b'Hello\r\n')
        self.title.write_text('[release]\nplayer_readme = "players.txt"\n')
        native_package.player_readme(self.title, self.work / 'app')
        self.assertEqual((self.work / 'app/README.txt').read_bytes(), b'Hello\r\n')

    def test_a_title_without_one_ships_none(self):
        for text in ('', '[release]\nversion = "1"\n'):
            self.title.write_text(text)
            self.assertIsNone(native_package.player_readme(self.title, self.work / 'app'))
        self.assertEqual(list((self.work / 'app').iterdir()), [])

    def test_only_a_text_file_of_the_title(self):
        (self.work / 'outside.txt').write_text('x'); (self.title.parent / 'data.bin').write_text('x')
        for name in ('"../outside.txt"', '"data.bin"', '"missing.txt"', '3'):
            self.title.write_text(f'[release]\nplayer_readme = {name}\n')
            with self.assertRaisesRegex(ValueError, 'text file inside the title'):
                native_package.player_readme(self.title, self.work / 'app')

    def test_the_donors_font_atlases_are_not_shipped(self):
        source, target = self.work / 'assets', self.work / 'app/assets'
        for folder, names in ((source, ('font_atlas.zim', 'ppge_atlas.meta', 'lang.ini')), (target, ('ppge_atlas.zim', 'own.ini'))):
            folder.mkdir()
            for name in names: (folder / name).write_text('x')
        (source / 'osk').mkdir(); (source / 'osk/font.ttf').write_text('x')
        native_package.copy_assets(source, target)
        self.assertEqual({path.relative_to(target).as_posix() for path in target.rglob('*') if path.is_file()},
                         {'lang.ini', 'own.ini', 'osk/font.ttf'})


@unittest.skipUnless(os.name == 'nt', 'build.ps1 is the Windows entry')
class PythonChoiceTests(unittest.TestCase):
    def start(self, path, *arguments):
        shell = Path(os.environ['SystemRoot']) / 'System32/WindowsPowerShell/v1.0/powershell.exe'
        env = dict(os.environ, PATH=os.pathsep.join([str(path), str(shell.parents[2])]), PYTHONDONTWRITEBYTECODE='1')
        with tempfile.TemporaryDirectory() as out:
            result = subprocess.run([str(shell), '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(ENGINE / 'build.ps1'), '-Title', 'no such title.toml',
                                     '-Output', out, '-SharedCache', str(Path(out) / 'cache'), *arguments], capture_output=True, text=True, errors='replace', env=env)
        self.assertNotEqual(result.returncode, 0)
        return ' '.join((result.stdout + result.stderr).split())

    def test_an_unsuitable_python_is_passed_over(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / 'python.cmd').write_text('@exit /b 1\n')
            self.assertIn('needs Python 3.11 or newer', self.start(folder))
            (Path(folder) / 'python3.cmd').write_text(f'@"{sys.executable}" %*\n')
            self.assertIn('Shared build cache:', self.start(folder))
            self.assertIn('Shared build cache:', self.start(Path(folder) / 'empty', '-Python', sys.executable))


if __name__ == '__main__':
    unittest.main()
