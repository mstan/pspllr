# SPDX-License-Identifier: GPL-3.0-only
"""A cached host source tree must equal a fresh one after the patch set changes,
and the patch series must apply for games and for the menu.

Every source preparation applies both orders to the exported donor (materialize).
To run that here too, set PSPLLR_RUNTIME_SOURCE to an export, or PSPLLR_SHARED_CACHE
to a folder that holds one. The context check always runs."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
from unittest import mock

import native_source
from native_source import (GAME_ONLY, PATCHES, check_patch_order, check_patch_orders, install_files,
                           patched_files, prepared_patches)
from upstream_source import RUNTIME_REVISION

PATCH_FOLDER = Path(__file__).parent / 'runtime/patches'


def changes(data):
    """(file, marker, line) of every hunk line."""
    path = ''
    for line in data.decode('utf-8').splitlines():
        if line.startswith('--- '): continue
        if line.startswith('+++ '): path = line[6:]
        elif line[:1] in (' ', '-', '+'): yield path, line[0], line[1:]


def game_only_context(prepared):
    """Lines a later menu patch expects although only the game services patch adds them.
    A line that patch 0001 names, or that the game patch itself expects or removes, exists without it."""
    game = list(changes(prepared[GAME_ONLY]))
    present = {(path, line) for path, marker, line in changes(prepared[PATCHES[0]]) if marker != '-'}
    present |= {(path, line) for path, marker, line in game if marker != '+'}
    provided = {(path, line) for path, marker, line in game if marker == '+' and len(line.strip()) > 8} - present
    wrong = []
    for name in PATCHES[PATCHES.index(GAME_ONLY) + 1:]:
        for path, marker, line in changes(prepared[name]):
            if marker == '+': provided.discard((path, line))
            elif (path, line) in provided: wrong.append((name, path, line))
    return wrong


class PatchOrderTests(unittest.TestCase):
    def test_every_patch_file_is_part_of_the_series(self):
        self.assertEqual({path.name for path in PATCH_FOLDER.glob('*.patch')}, set(PATCHES))

    def test_the_synthesizer_never_mixes_on_a_host_thread(self):
        """The donor's default is a second thread wherever the PC has two cores. The setting must come after
        the caller's own settings are loaded, next to the others the product fixes."""
        prepared = prepared_patches(PATCH_FOLDER, game=True)
        lines = [(name, marker, line.strip()) for name in PATCHES for _, marker, line in changes(prepared[name])]
        set_here = [(name, line) for name, marker, line in lines if marker == '+' and 'bSeparateSASThread' in line]
        self.assertEqual(set_here, [('0018-synthesizer-in-guest-time.patch', 'g_Config.bSeparateSASThread = false;')])
        host = [line for name, marker, line in lines if name == PATCHES[0] and marker != '-']
        self.assertLess(host.index('cmdLineOptions.ApplyToConfig();'), host.index('g_Config.iForceEnableHLE = 0;'))

    def test_menu_patches_do_not_lean_on_the_game_services(self):
        self.assertEqual(game_only_context(prepared_patches(PATCH_FOLDER, game=False)), [])

    def test_context_check_catches_a_game_only_line(self):
        prepared = prepared_patches(PATCH_FOLDER, game=False)
        name = '0006-frame-wait-accounting.patch'
        prepared[name] = prepared[name].replace(b' #include "Core/Core.h"\n', b' #include "Core/Core.h"\n #include "Core/PspllrPlaytest.h"\n', 1)
        self.assertEqual(game_only_context(prepared), [(name, 'Core/HLE/sceDisplay.cpp', '#include "Core/PspllrPlaytest.h"')])

    def test_every_patch_applies_in_both_orders(self):
        cache = os.environ.get('PSPLLR_SHARED_CACHE')
        source = os.environ.get('PSPLLR_RUNTIME_SOURCE') or (cache and Path(cache) / 'upstream-exports' / RUNTIME_REVISION)
        if not source: self.skipTest('Set PSPLLR_RUNTIME_SOURCE or PSPLLR_SHARED_CACHE')
        with tempfile.TemporaryDirectory() as folder:
            check_patch_orders(source, PATCH_FOLDER, folder)

    def test_a_patch_that_needs_a_missing_one_is_refused(self):
        """The check every source preparation runs, on two small patches."""
        first = b'--- a/x.txt\n+++ b/x.txt\n@@ -1,3 +1,4 @@\n a\n+b\n c\n d\n'
        second = b'--- a/x.txt\n+++ b/x.txt\n@@ -1,4 +1,5 @@\n a\n b\n+e\n c\n d\n'
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / 'source').mkdir()
            (Path(folder) / 'source/x.txt').write_bytes(b'a\r\nc\r\nd\r\n')
            source, scratch = Path(folder) / 'source', Path(folder) / 'scratch'
            self.assertEqual(check_patch_order(source, [('1', first), ('2', second)], scratch), {'x.txt': b'a\nb\ne\nc\nd\n'})
            with self.assertRaisesRegex(ValueError, '2 does not apply'):
                check_patch_order(source, [('2', second)], scratch)
            self.assertEqual((source / 'x.txt').read_bytes(), b'a\r\nc\r\nd\r\n')

    def test_source_preparation_runs_the_check(self):
        """Once per patch set, for both orders, whichever one is built."""
        orders = dict(game={'x.txt': b'game'}, menu={'x.txt': b'menu', 'gone.txt': None})
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            with mock.patch.object(native_source, 'check_patch_orders', return_value=orders) as check:
                for _ in range(2):
                    self.assertEqual(patched_files(work, PATCH_FOLDER, work, game=False), orders['menu'])
                    self.assertEqual(check.call_count, 1)
                (work / 'patched/x.txt').write_bytes(b'damaged')
                self.assertEqual(patched_files(work, PATCH_FOLDER, work, game=False), orders['menu'])
                self.assertEqual(patched_files(work, PATCH_FOLDER, work, game=True), orders['game'])
                self.assertEqual(check.call_count, 3)


class InstallTests(unittest.TestCase):
    """The source tree always equals donor plus files, and an unchanged file keeps its time."""
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.pristine, self.runtime = Path(folder.name) / 'pristine', Path(folder.name) / 'runtime'
        for root in (self.pristine, self.runtime):
            for name in ('kept.cpp', 'sub/dropped.cpp', 'untouched.cpp', 'removed.cpp'):
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_bytes(b'original ' + name.encode())
        self.first = {'kept.cpp': b'patched', 'sub/dropped.cpp': b'patched', 'created.cpp': b'patched', 'removed.cpp': None}
        self.assertEqual(self.install(self.first, {}), ['created.cpp', 'kept.cpp', 'removed.cpp', 'sub/dropped.cpp'])
        for path in self.runtime.rglob('*.cpp'): os.utime(path, ns=(10**18, 10**18))

    def install(self, files, previous):
        return install_files(self.pristine, self.runtime, files, previous)

    def check(self, files, changed):
        expected = {path.relative_to(self.pristine).as_posix(): path.read_bytes() for path in self.pristine.rglob('*.cpp')}
        expected.update(files)
        self.assertEqual({path.relative_to(self.runtime).as_posix(): path.read_bytes() for path in self.runtime.rglob('*.cpp')},
                         {name: data for name, data in expected.items() if data is not None})
        self.assertEqual({path.relative_to(self.runtime).as_posix() for path in self.runtime.rglob('*.cpp')
                          if path.stat().st_mtime_ns != 10**18}, changed)

    def test_same_files_write_nothing(self):
        self.assertEqual(self.install(self.first, dict(files=list(self.first))), [])
        self.check(self.first, set())

    def test_only_the_changed_patch_is_written(self):
        files = {**self.first, 'kept.cpp': b'patched again'}
        self.assertEqual(self.install(files, dict(files=list(self.first))), ['kept.cpp'])
        self.check(files, {'kept.cpp'})

    def test_files_of_a_dropped_patch_go_back_to_the_donor(self):
        files = {'kept.cpp': b'patched'}
        for key in ('files', 'patched'):  # the second is the list of an older build folder
            self.install(files, {key: list(self.first)})
            self.check(files, {'sub/dropped.cpp', 'removed.cpp'})

    def test_marker_without_a_file_list_compares_the_whole_tree(self):
        files = {'kept.cpp': b'patched', 'created.cpp': b'patched'}
        (self.runtime / 'untouched.cpp').write_bytes(b'changed')
        self.install(files, dict(patch_key='old'))
        self.check(files, {'sub/dropped.cpp', 'removed.cpp', 'untouched.cpp'})

    def test_a_path_outside_the_tree_is_refused(self):
        with self.assertRaisesRegex(ValueError, 'Unsafe'):
            self.install({'../outside.cpp': b''}, {})


class DonorCopyTests(unittest.TestCase):
    def test_the_font_atlases_stay_out_of_the_source(self):
        """In a new work folder and in one that a build before that rule has filled."""
        from upstream_source import RUNTIME_REVISION
        atlases = ('ppge_atlas.zim', 'font_atlas.meta', 'asciifont_atlas.zim')
        for earlier in (False, True):
            with self.subTest(earlier_build=earlier), tempfile.TemporaryDirectory() as folder:
                donor, work = Path(folder) / 'donor', Path(folder) / 'work'
                assets = work / 'Source/runtime/assets'
                for root in (donor / 'assets', assets) if earlier else (donor / 'assets',):
                    root.mkdir(parents=True)
                    for name in (*atlases, 'compat.ini'): (root / name).write_text('x')
                if earlier: (work / 'base-export-revision.txt').write_text(RUNTIME_REVISION + '\n')
                work.mkdir(exist_ok=True)
                with mock.patch.object(native_source, 'host_files', return_value={}):
                    native_source.materialize(None, donor, None, work)
                self.assertEqual([path.name for path in assets.iterdir()], ['compat.ini'])


class SharedCacheTests(unittest.TestCase):
    def test_a_second_clone_can_use_the_cache(self):
        """CMake refuses a build folder made from another source path, so the CHD reader's is below the cache."""
        import native_build, native_package
        with tempfile.TemporaryDirectory() as folder:
            cache = Path(folder) / 'cache'; seen = []
            for clone in ('one', 'two'):
                source = Path(folder) / clone / 'tools/pspref/chd'; source.mkdir(parents=True)
                for name in ('CMakeLists.txt', 'pspllr_chd.c'): (source / name).write_text(clone)
                with mock.patch.object(native_build, 'run', lambda argv, **_: seen.append(list(map(str, argv)))), \
                     mock.patch.object(native_build, 'tool', lambda name, _: Path(name)):
                    native_package.build_chd_reader(Path(folder) / clone, cache, Path(folder), 'release', Path(folder) / 'libchdr')
                used = Path(seen[-2][seen[-2].index('-S') + 1])
                self.assertEqual((used / 'pspllr_chd.c').read_text(), clone)
                self.assertTrue(used.is_relative_to(cache))
            self.assertEqual(seen[0], seen[2])


class CheckoutTests(unittest.TestCase):
    def test_a_checkout_has_the_committed_bytes(self):
        """Git for Windows rewrites line endings unless a file is marked, and the generator compares sources byte for byte."""
        root = Path(__file__).resolve().parents[2]
        if not (root / '.git').exists(): self.skipTest('not a checkout')
        names = subprocess.run(['git', 'ls-files', '-z'], cwd=root, capture_output=True, check=True).stdout
        marks = subprocess.run(['git', 'check-attr', '-z', '--stdin', 'text'], cwd=root, input=names, capture_output=True, check=True).stdout.split(b'\0')
        self.assertGreater(len(marks) // 3, 1000)
        self.assertEqual([name.decode() for name, value in zip(marks[::3], marks[2::3]) if value != b'unset'], [])
        kinds = subprocess.run(['git', 'ls-files', '--eol'], cwd=root, capture_output=True, text=True, encoding='utf-8', check=True).stdout.splitlines()
        rows = [(line.split()[:2], line.split('\t')[1]) for line in kinds]
        self.assertEqual([name for (committed, here), name in rows if here != 'w/' and committed[2:] != here[2:]], [])

    def test_what_the_build_unpacks_ignores_the_players_git(self):
        from upstream_source import AS_COMMITTED
        with tempfile.TemporaryDirectory() as folder:
            git = lambda *a: subprocess.run(['git', '-C', folder, *a], capture_output=True, check=True).stdout
            git('init', '-q'); (Path(folder) / 'a.h').write_bytes(b'one\ntwo\n')
            git('config', 'core.autocrlf', 'true'); git('add', 'a.h')
            git('-c', 'user.name=t', '-c', 'user.email=t@example.com', 'commit', '-qm', 't')
            self.assertIn(b'one\r\n', git('archive', '--format=tar', 'HEAD'))
            self.assertIn(b'one\ntwo\n', git(*AS_COMMITTED, 'archive', '--format=tar', 'HEAD'))

    def test_line_endings_are_named(self):
        import pspllr_diagnostics
        from upstream_source import difference
        from xmb_native_leaf import replace_once
        self.assertIn('line endings', difference(b'a\r\nb', b'a\nb'))
        self.assertIn('content', difference(b'a\r\nc', b'a\nb'))
        with self.assertRaisesRegex(ValueError, 'line endings'): replace_once('a\r\nb', 'a\nb', '')
        with self.assertRaisesRegex(ValueError, 'anchor changed'): replace_once('a\r\nc', 'a\nb', '')
        profile = pspllr_diagnostics.PROFILE_GATE.replace('\n', '\r\n').encode()
        with self.assertRaisesRegex(ValueError, 'NativeXmbProfile.h: only its line endings'):
            pspllr_diagnostics.apply_instruction_calls({pspllr_diagnostics.AOT: b'', pspllr_diagnostics.PROFILE: profile}, 1)


if __name__ == '__main__':
    unittest.main()
