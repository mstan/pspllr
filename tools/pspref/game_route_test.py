# SPDX-License-Identifier: MIT
"""Guard source identities and batched reached-code selection without a game."""
import json
from pathlib import Path
import struct
import tempfile
import unittest

from game_input import identity
from game_route import retained_build
from xmb_aot import selection
from xmb_foundation import REVISION


class GameRouteTests(unittest.TestCase):
    def test_retained_build_rejects_changed_executable_and_missing_sources(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            for leaf in ('source.cpp', 'program.exe', 'builder.py', 'overlay.json'):
                (root / leaf).write_text('fixture ' + leaf)
            build = dict(schema='psprecomp.xmb-source-build.v1', exit_code=0, revision=REVISION,
                         frontend='headless', source_root=str(root), injected_wrong_return=False,
                         injected_wrong_store=False, selected_source_pins=[identity(root / 'source.cpp')],
                         extra_sources=[], frozen_sources=[dict(relative='source.cpp', file=identity(root / 'source.cpp'))],
                         executable=identity(root / 'program.exe'), builder=identity(root / 'builder.py'),
                         overlay=identity(root / 'overlay.json'))
            path = root / 'build.json'
            path.write_text(json.dumps(build))
            self.assertEqual(retained_build(path)['exit_code'], 0)
            with self.assertRaises(ValueError):
                retained_build(path, 'desktop')
            (root / 'program.exe').write_text('altered')
            with self.assertRaises(ValueError):
                retained_build(path)
            (root / 'program.exe').write_text('fixture program.exe')
            build['frozen_sources'] = []
            path.write_text(json.dumps(build))
            with self.assertRaises(ValueError):
                retained_build(path)

    def profile(self, root):
        module = dict(name='fixture', address=0x08800000, size=16, isActive=True)
        code = root / 'code.bin'
        code.write_bytes(struct.pack('<4I', 0x24020001, 0x03e00008, 0, 0))
        counters = dict(enabled=True, saturated=0, droppedEdges=0, droppedServices=0,
                        visitedPcs=2, exportedPcs=2, pcs=[[module['address'], 5], [module['address'] + 4, 3]],
                        opcodes=[3] + [0] * 8 + [5] + [0] * 54, outsideRam=0, instructions=8)
        record = dict(schema='psprecomp.game-route.v1', status='captured', profiles=[counters],
                      module_captures=[dict(module=module, file=identity(code))])
        path = root / 'route.json'
        path.write_text(json.dumps(record))
        return path, record

    def test_game_batch_contains_actual_words_and_branch_delay(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            path, _ = self.profile(root)
            module, targets = selection(path, path, 1, scope='whole', reached_blocks=True)
            self.assertEqual(module['name'], 'fixture')
            self.assertEqual(len(targets), 1)
            self.assertEqual(targets[0]['words'][:3], [0x24020001, 0x03e00008, 0])
            self.assertEqual(targets[0]['instructions'], 8)
            self.assertLessEqual(targets[0]['address'] + targets[0]['size'], module['address'] + module['size'])

    def test_game_batch_rejects_altered_code_and_incomplete_counters(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            path, record = self.profile(root)
            (root / 'code.bin').write_bytes(b'changed')
            with self.assertRaises(ValueError):
                selection(path, path, 1, scope='whole', reached_blocks=True)
            path, record = self.profile(root)
            record['profiles'][0]['exportedPcs'] -= 1
            path.write_text(json.dumps(record))
            with self.assertRaises(ValueError):
                selection(path, path, 1, scope='whole', reached_blocks=True)

    def test_game_batch_rejects_failed_routes_and_missing_whole_scope(self):
        with tempfile.TemporaryDirectory() as name:
            path, record = self.profile(Path(name))
            with self.assertRaises(ValueError):
                selection(path, path, 1, reached_blocks=True)
            record['status'] = 'failed'
            path.write_text(json.dumps(record))
            with self.assertRaises(ValueError):
                selection(path, path, 1, scope='whole', reached_blocks=True)


if __name__ == '__main__':
    unittest.main()
