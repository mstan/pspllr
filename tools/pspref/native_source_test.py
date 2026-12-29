# SPDX-License-Identifier: GPL-3.0-only
"""A cached host source tree must equal a fresh one after the patch set changes,
and the patch series must apply for games and for the menu.

Every source preparation applies both orders to the exported donor (materialize).
To run that here too, set PSPLLR_RUNTIME_SOURCE to an export, or PSPLLR_BUILD_CACHE
to a build cache that holds one. The context check always runs."""
from pathlib import Path
import os
import tempfile
import unittest

import native_source
from native_source import (GAME_ONLY, PATCHES, check_patch_order, check_patch_orders, prepared_patches,
                           restore_patched)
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
    def test_menu_patches_do_not_lean_on_the_game_services(self):
        self.assertEqual(game_only_context(prepared_patches(PATCH_FOLDER, game=False)), [])

    def test_context_check_catches_a_game_only_line(self):
        prepared = prepared_patches(PATCH_FOLDER, game=False)
        name = '0006-frame-wait-accounting.patch'
        prepared[name] = prepared[name].replace(b' #include "Core/Core.h"\n', b' #include "Core/Core.h"\n #include "Core/PspllrPlaytest.h"\n', 1)
        self.assertEqual(game_only_context(prepared), [(name, 'Core/HLE/sceDisplay.cpp', '#include "Core/PspllrPlaytest.h"')])

    def test_every_patch_applies_in_both_orders(self):
        cache = os.environ.get('PSPLLR_BUILD_CACHE')
        source = os.environ.get('PSPLLR_RUNTIME_SOURCE') or (cache and Path(cache) / 'upstream-exports' / RUNTIME_REVISION)
        if not source: self.skipTest('Set PSPLLR_RUNTIME_SOURCE or PSPLLR_BUILD_CACHE')
        self.assertEqual({path.name for path in PATCH_FOLDER.glob('*.patch')}, set(PATCHES))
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
            check_patch_order(source, [('1', first), ('2', second)], scratch)
            with self.assertRaisesRegex(ValueError, '2 does not apply'):
                check_patch_order(source, [('2', second)], scratch)
            self.assertEqual((source / 'x.txt').read_bytes(), b'a\r\nc\r\nd\r\n')

    def test_source_preparation_runs_the_check(self):
        text = Path(native_source.__file__).read_text(encoding='utf-8')
        body = text[text.index('def materialize('):]
        self.assertLess(body.index('check_patch_orders(pristine'), body.index("run(['git', 'apply'"))


class RestoreTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.pristine, self.runtime = Path(folder.name) / 'pristine', Path(folder.name) / 'runtime'
        for root in (self.pristine, self.runtime):
            for name in ('kept.cpp', 'sub/dropped.cpp', 'untouched.cpp'):
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_text('original ' + name)
        for name in ('kept.cpp', 'sub/dropped.cpp', 'created.cpp'):
            (self.runtime / name).write_text('patched')
        self.time = (self.runtime / 'untouched.cpp').stat().st_mtime_ns

    def check(self, created):
        for name in ('kept.cpp', 'sub/dropped.cpp', 'untouched.cpp'):
            self.assertEqual((self.runtime / name).read_text(), 'original ' + name)
        self.assertEqual((self.runtime / 'created.cpp').exists(), created)
        # Unchanged files keep their time, so incremental builds stay incremental.
        self.assertEqual((self.runtime / 'untouched.cpp').stat().st_mtime_ns, self.time)

    def test_files_of_a_dropped_patch_are_restored(self):
        restore_patched(self.pristine, self.runtime, {'kept.cpp'},
                        dict(patched=['created.cpp', 'kept.cpp', 'sub/dropped.cpp']))
        self.check(created=False)

    def test_marker_without_a_file_list_compares_the_whole_tree(self):
        restore_patched(self.pristine, self.runtime, {'kept.cpp', 'created.cpp'}, dict(patch_key='old'))
        self.check(created=False)


if __name__ == '__main__':
    unittest.main()
