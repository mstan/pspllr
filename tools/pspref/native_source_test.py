# SPDX-License-Identifier: GPL-3.0-only
"""A cached host source tree must equal a fresh one after the patch set changes."""
from pathlib import Path
import tempfile
import unittest

from native_source import restore_patched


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
