# SPDX-License-Identifier: MIT
"""The Save row's work: which folders are saves of the title, where they go, and that nothing is lost."""
from pathlib import Path
import struct
import tempfile
import unittest

from pspllr_saves import Saves


def sfo(**fields):
    keys, values, rows = b'', b'', b''
    for key, value in sorted(fields.items()):
        value = value.encode() + b'\0'; rows += struct.pack('<HHIII', len(keys), 0x0204, len(value), len(value), len(values))
        keys += key.encode() + b'\0'; values += value
    start = 20 + len(rows)
    return struct.pack('<4sIIII', b'\0PSF', 0x101, start, start + len(keys), len(fields)) + rows + keys + values


class SaveFolders(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='pspllr-saves-'); self.addCleanup(folder.cleanup)
        self.root = Path(folder.name); self.saves = Saves(self.root / 'memstick', ['TEST00001'])

    def save(self, place, name, data=b'one', category='MS', folder=None):
        path = self.root / place / (folder or name); path.mkdir(parents=True)
        (path / 'PARAM.SFO').write_bytes(sfo(CATEGORY=category, SAVEDATA_DIRECTORY=name, TITLE='Test')); (path / 'DATA.BIN').write_bytes(data)
        return path

    def data(self, name): return (self.saves.root / name / 'DATA.BIN').read_bytes()

    def test_one_save_and_a_folder_of_saves(self):
        self.assertEqual(self.saves.shown(), '')
        self.assertEqual(self.saves.take(self.save('one', 'TEST00001A', folder='renamed copy')), 'Imported TEST00001A.')
        self.assertEqual((self.saves.shown(), self.data('TEST00001A')), ('1 save', b'one'))
        many = self.save('stick/PSP/SAVEDATA', 'TEST00001A').parent; self.save('stick/PSP/SAVEDATA', 'TEST00001B', b'two'); self.save('stick/PSP/SAVEDATA', 'OTHER0002X')
        self.save('stick/PSP/SAVEDATA', 'TEST00001G', category='MG'); before = sorted((p, p.stat().st_mtime_ns) for p in many.rglob('*'))
        for place in ('stick', 'stick/PSP'): said = self.saves.take(self.root / place)
        self.assertIn('Already here: TEST00001A, TEST00001B.', said)
        self.assertIn('Left out: OTHER0002X (another game), TEST00001G (not a save).', said)
        self.assertEqual((self.saves.shown(), self.data('TEST00001B')), ('2 saves', b'two'))
        self.assertEqual(sorted((p, p.stat().st_mtime_ns) for p in many.rglob('*')), before)

    def test_replaced_and_cleared_saves_are_kept_by_date(self):
        self.saves.take(self.save('one', 'TEST00001A')); said = self.saves.take(self.save('two', 'TEST00001A', b'newer'))
        kept = self.saves.root.parent / 'SAVEDATA-backup'
        self.assertEqual((self.data('TEST00001A'), [p.read_bytes() for p in kept.rglob('DATA.BIN')]), (b'newer', [b'one']))
        self.assertIn('What was there before is in SAVEDATA-backup/' + next(kept.iterdir()).name, said)
        self.save('memstick/PSP/SAVEDATA', 'OTHER0002X'); self.saves.clear()
        self.assertEqual((self.saves.shown(), sorted(p.name for p in self.saves.root.iterdir())), ('', ['OTHER0002X']))
        self.assertEqual(sorted(p.read_bytes() for p in kept.rglob('DATA.BIN')), [b'newer', b'one'])
        self.assertEqual(sorted(p.name for p in self.saves.root.parent.iterdir()), ['SAVEDATA', 'SAVEDATA-backup'])

    def test_what_is_refused(self):
        other = self.save('other', 'OTHER0002X')
        with self.assertRaisesRegex(ValueError, r'^No save of this game \(TEST00001\) in this folder. Left out: OTHER0002X \(another game\).$'): self.saves.take(other)
        empty = self.root / 'empty'; empty.mkdir()
        with self.assertRaisesRegex(ValueError, 'no PSP save in this folder'): self.saves.take(empty)
        broken = self.save('broken', 'TEST00001A'); (broken / 'PARAM.SFO').write_bytes(b'\0PSF123')
        with self.assertRaisesRegex(ValueError, 'damaged PARAM.SFO'): self.saves.take(broken)
        with self.assertRaisesRegex(ValueError, 'no game id'): self.saves.take(self.save('away', '../TEST00001', folder='x'))
        self.saves.take(self.save('one', 'TEST00001A'))
        for inside in (self.saves.root, self.saves.root / 'TEST00001A'):
            with self.assertRaisesRegex(ValueError, 'already holds'): self.saves.take(inside)
        self.assertEqual(self.saves.take(self.save('two', 'TEST00001A', b'newer'), only_new=True), 'Already here: TEST00001A.')
        self.assertEqual(self.data('TEST00001A'), b'one')


if __name__ == '__main__': unittest.main()
