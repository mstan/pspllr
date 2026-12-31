# SPDX-License-Identifier: MIT
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

import discover_coverage as discovery
import native_build
from xmb_aot import donor

DECODER = donor(Path(discovery.__file__).resolve().parent / 'third_party/allegrex-compiler')[0]
BASE = 0x08804000
NOP, JR_RA = 0, 0x03e00008


def module(folder, words, *, relocations=(), entry=BASE, exports=(), info=1, data=0):
    """A synthetic one-segment PRX: .text at zero, then `data` words of .data."""
    text = struct.pack('<%dI' % len(words), *words)
    names = b'\0.text\0.rel.text\0.shstrtab\0.data\0'
    records = b''.join(struct.pack('<II', offset, kind) for offset, kind in relocations)
    at_text = 52 + 32
    at_rel = at_text + len(text)
    at_names = at_rel + len(records)
    at_table = at_names + len(names)
    header = b'\x7fELF\x01\x01\x01' + bytes(9) + struct.pack('<HHIIIIIHHHHHH',
        0xffa0, 8, 1, 0, 52, at_table, 0, 52, 32, 1, 40, 5, 3)
    program = struct.pack('<8I', 1, at_text, 0, 0, len(text), len(text), 7, 16)
    row = lambda name, kind, flags, offset, size, target=0: struct.pack(
        '<10I', name, kind, flags, 0, offset, size, 0, target, 4, 0)
    code = len(text) - 4 * data
    table = (bytes(40) + row(1, 1, 6, at_text, code) +
             row(7, discovery.PSPREL, 0, at_rel, len(records), info) + row(17, 3, 0, at_names, len(names)) +
             struct.pack('<10I', 27, 1, 3, code, at_text + code, 4 * data, 0, 0, 4, 0))
    (folder / 'module.elf').write_bytes(header + program + text + records + names + table)
    (folder / 'module.bin').write_bytes(text)
    (folder / 'module.json').write_text(json.dumps(dict(name='synthetic', address=BASE, size=len(text), entry=entry,
        exports=[dict(name='library', functions=[[1, a] for a in exports])],
        segments=[dict(address=BASE, bytes=len(text), file_bytes=len(text), flags=7)])))


class DiscoveryTests(unittest.TestCase):
    def analyse(self, words, **values):
        with tempfile.TemporaryDirectory(prefix='pspllr-discovery-') as directory:
            module(Path(directory), words, **values)
            _, groups, report = discovery.analyse(DECODER, dict(input='x.prx', address=BASE), Path(directory))
        covered = {(a - BASE) // 4 for g in groups for a in range(g['address'], g['address'] + g['size'], 4)}
        return covered, report

    def test_calls_both_branch_outcomes_and_delay_slots(self):
        words = [0x10800003, NOP, JR_RA, NOP,                      # beq a0,zero,+3
                 0x0c000000 | (BASE + 32) >> 2, NOP, JR_RA, NOP,   # jal 8
                 JR_RA, NOP, 0x24020001, 0x24020002]
        covered, report = self.analyse(words)
        self.assertEqual(covered, set(range(10)))
        self.assertEqual(report['uncovered_nonzero_words'], 2)

    def test_only_relocations_prove_register_indirect_targets(self):
        words = [0x00400008, NOP, 0x24020001, JR_RA, NOP, BASE + 8]
        self.assertEqual(self.analyse(words)[0], {0, 1})
        covered, report = self.analyse(words, relocations=[(20, 2)])
        self.assertEqual(covered, {0, 1, 2, 3, 4})
        self.assertEqual(report['relocation_roots'], 1)

    def test_materialized_address_pairs_carry_the_signed_low_half(self):
        target = BASE + 20
        words = [0x3c020000 | (target + 0x8000) >> 16, 0x24420000 | target & 0xffff, JR_RA, NOP, 0x24020007,
                 JR_RA, NOP]
        covered, _ = self.analyse(words, relocations=[(0, 5), (4, 6)])
        self.assertEqual(covered, {0, 1, 2, 3, 5, 6})

    def test_relocations_of_unallocated_sections_are_not_code_evidence(self):
        words = [JR_RA, NOP, 0x24020001, JR_RA, NOP, BASE + 8]
        self.assertEqual(self.analyse(words, relocations=[(20, 2)], info=3)[0], {0, 1})

    def test_exports_are_roots_and_no_entry_is_accepted(self):
        words = [0x24020001, JR_RA, NOP, JR_RA, NOP]
        self.assertEqual(self.analyse(words, entry=0xffffffff, exports=[BASE + 12])[0], {3, 4})

    def test_relocated_data_and_invalid_words_reject_only_their_path(self):
        words = [JR_RA, NOP, 0xfffffff0 & 0x47ffffff, BASE + 8, BASE + 12]
        covered, report = self.analyse(words, relocations=[(12, 2), (16, 2)])
        self.assertEqual(covered & {0, 1, 3, 4}, {0, 1})
        self.assertIn('relocated data', report['rejected'].values())

    def test_data_section_code_needs_an_instruction_relocation(self):
        words = [JR_RA, NOP, BASE + 12, 0x0c000000 | (BASE + 28) >> 2, NOP, JR_RA, NOP, JR_RA, NOP]
        pointer = (8, 2)
        self.assertEqual(self.analyse(words, relocations=[pointer], data=7)[0], {0, 1})
        covered, report = self.analyse(words, relocations=[pointer, (12, 4)], data=7)
        self.assertEqual(covered, {0, 1, 3, 4, 5, 6, 7, 8})
        self.assertEqual((report['data_section_roots'], report['data_section_bytes']), (1, 24))
        leaf = [JR_RA, NOP, BASE + 12, 0x3c020880, JR_RA, 0x24420000]
        self.assertEqual(self.analyse(leaf, relocations=[pointer, (12, 5), (20, 6)], data=4)[0], {0, 1, 3, 4, 5})

    def test_proven_code_is_followed_into_data_sections(self):
        words = [0x08000000 | (BASE + 12) >> 2, NOP, 5, JR_RA, NOP]
        self.assertEqual(self.analyse(words, data=3)[0], {0, 1, 3, 4})

    def test_cut_extents_keep_the_delay_word(self):
        reached = set(range(BASE, BASE + 2 * discovery.MAX_SPAN, 4))
        first, second = discovery.spans(reached)
        self.assertEqual(first, (BASE, discovery.MAX_SPAN + 4))
        self.assertEqual(second, (BASE + discovery.MAX_SPAN, discovery.MAX_SPAN))


class GuideTests(unittest.TestCase):
    def test_block_jobs_are_selected_only_on_request(self):
        plain, asked = discovery.guide([1], [2]), discovery.guide([1], [2], block_jobs=True)
        self.assertEqual((plain['scalar_jobs'], 'block_jobs' in plain), (True, False))
        self.assertEqual((asked['scalar_jobs'], asked['block_jobs']), (False, True))
        rest = lambda value: {k: v for k, v in value.items() if not k.endswith('_jobs')}
        self.assertEqual(rest(plain), rest(asked))


class TitleCommitTests(unittest.TestCase):
    def test_unborn_history_is_recorded_as_absent(self):
        with tempfile.TemporaryDirectory(prefix='pspllr-title-') as directory:
            title, git = Path(directory) / 'game.toml', ['git', '-C', directory]
            title.write_text('')
            subprocess.run([*git, 'init', '-q'], check=True)
            self.assertIsNone(native_build.title_commit(title))
            subprocess.run([*git, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', 'commit', '-q',
                            '--allow-empty', '--no-gpg-sign', '-m', 't'], check=True)
            self.assertRegex(native_build.title_commit(title), '^[0-9a-f]{40}$')
        self.assertIsNone(native_build.title_commit(None))

    def test_a_missing_repository_is_an_error(self):
        with tempfile.TemporaryDirectory(prefix='pspllr-title-') as directory:
            with self.assertRaises(ValueError):
                native_build.title_commit(Path(directory) / 'game.toml')


if __name__ == '__main__':
    unittest.main()
