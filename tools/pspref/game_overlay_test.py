# SPDX-License-Identifier: GPL-3.0-only
"""Check CLI compatibility and explicit policy selection without a donor build."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

import game_overlay


class OverlayCliTests(unittest.TestCase):
    def invoke(self, aot, extra=(), title=False):
        with tempfile.TemporaryDirectory(prefix='pspllr-overlay-cli-') as tmp:
            root = Path(tmp)/'source'
            root.mkdir()
            base = Path(tmp)/'base.json'
            base.write_text('{}', encoding='utf-8')
            output = Path(tmp)/'overlay'
            args = ['game_overlay.py', '--source-root', str(root), '--base', str(base),
                    '--output', str(output)]
            summary = None
            if aot:
                profile = Path(tmp)/'profile.json'
                profile.write_text('{}', encoding='utf-8')
                args += ['--aot-profile', str(profile), '--compiler-donor', str(root)]
                summary = dict(functions=1, compiled_instructions=1, unsupported=[])
            args += list(extra)
            if title:
                producer=Path(tmp)/'title/tools/mods.py';producer.parent.mkdir(parents=True)
                producer.write_text("TARGET='fixture'\nHEADERS={'Core/Fixture.h':'fixture.h'}\n")
                header=producer.parents[1]/'src/mods/fixture.h';header.parent.mkdir(parents=True)
                header.write_text('// supplied title fixture\n')
                args += ['--title-mod-producer',str(producer)]
            # Exercise real parsing, selection, file/receipt publication and helper
            # freezing. Rendering is the external donor boundary, explicitly mocked.
            with patch.object(sys, 'argv', args), contextlib.redirect_stdout(io.StringIO()), \
                    patch.object(game_overlay, 'render', return_value=({'test.cpp': b'// fixture\n'}, summary)) as render, \
                    patch('xmb_aot.donor', return_value=(None, None, [])):
                game_overlay.main()
            receipt = json.loads((output/'receipt.json').read_bytes())
            runtime = render.call_args.args[-1]
            helpers = [Path(row['path']).name for row in receipt.get('runtime_generators', [])]
            self.assertEqual((root/'test.cpp').read_bytes(), b'// fixture\n')
            return receipt, runtime, helpers

    def test_base_only_preserves_legacy_overlay(self):
        receipt, runtime, helpers = self.invoke(False)
        self.assertIsNone(runtime)
        self.assertNotIn('runtime', receipt)
        self.assertNotIn('runtime_generators', receipt)
        self.assertEqual(helpers, [])

    def test_title_loading_counterpart_requires_explicit_title(self):
        with self.assertRaisesRegex(ValueError,'Loading counterpart requires an explicit title producer'):
            self.invoke(True,['--owned-window','--title-loading-backend','native'])
        for backend in ('native','reference'):
            receipt,runtime,_=self.invoke(True,['--owned-window','--title-loading-backend',backend],title=True)
            self.assertEqual(runtime['title_loading_backend'],backend)
            self.assertEqual(receipt['runtime']['title_loading_backend'],backend)
            self.assertEqual(receipt['title_mods']['headers'][0]['bytes'],27)

    def test_aot_defaults_to_explicit_accepted_residual(self):
        receipt, runtime, helpers = self.invoke(True)
        self.assertEqual(runtime['cpu_policy'], 'aot-with-residual')
        self.assertEqual(receipt['runtime'], runtime)
        self.assertFalse(runtime['data_guard_observations'])
        self.assertCountEqual(helpers, ['game_native_cpu.py', 'game_native_syscall.py', 'game_runtime_policy.py'])

    def test_owned_entry_defaults_native_and_freezes_selected_group_generator(self):
        for extra, expected in (([], 'native'), (['--atrac-backend', 'original-library'], 'original-library')):
            with self.subTest(expected=expected):
                receipt, runtime, helpers = self.invoke(True, ['--owned-entry', *extra])
                self.assertEqual(runtime['atrac_streaming_backend'], expected)
                self.assertEqual(runtime['movie_backend'], 'native')
                self.assertEqual(receipt['runtime'], runtime)
                self.assertIn('pspllr_services.py', helpers)
                self.assertIn('pspllr_movie.py', helpers)
                self.assertIn('pspllr_entry.py', helpers)
                self.assertIn('pspllr_references.py', helpers)
                self.assertIn('pspllr_diagnostics.py', helpers)
                from pspllr_diagnostics import POLICY
                self.assertEqual(runtime['production_diagnostics'], POLICY)
                from pspllr_diagnostics import INSTRUCTION_POLICY
                self.assertEqual(runtime['instruction_diagnostics'], INSTRUCTION_POLICY)
                self.assertIn('pspllr_transfers.py', helpers)
                from pspllr_transfers import POLICY as TRANSFER_POLICY
                self.assertEqual(runtime['transfer_uploads'], TRANSFER_POLICY)
                self.assertIn('pspllr_memory.py', helpers)
                from pspllr_memory import POLICY as MEMORY_POLICY
                self.assertEqual(runtime['ram_code_guard'], MEMORY_POLICY)
                from pspllr_references import selection
                self.assertEqual(runtime['reference_inventory'], selection(expected, 'native'))

    def test_movie_counterpart_is_explicit_and_requires_owned_entry(self):
        receipt, runtime, helpers = self.invoke(True,
            ['--owned-entry', '--movie-backend', 'original-library'])
        self.assertEqual(runtime['movie_backend'], 'original-library')
        self.assertIn('pspllr_movie.py', helpers)
        with self.assertRaisesRegex(ValueError, 'owned entry'):
            self.invoke(True, ['--movie-backend', 'native'])

    def test_service_selection_requires_owned_entry_before_output_publication(self):
        with self.assertRaisesRegex(ValueError, 'owned entry'):
            self.invoke(True, ['--atrac-backend', 'original-library'])

    def test_scalar_jobs_are_explicit_and_freeze_the_actual_compiler(self):
        _, default, helpers = self.invoke(True, ['--owned-entry'])
        self.assertNotIn('scalar_jobs', default)
        self.assertNotIn('pspllr_scalar_jobs.py', helpers)
        receipt, selected, helpers = self.invoke(True, ['--owned-entry', '--scalar-jobs'])
        self.assertEqual(selected['scalar_jobs'], 'pspllr-scalar-jobs-v1')
        self.assertEqual(receipt['runtime'], selected)
        self.assertIn('pspllr_scalar_jobs.py', helpers)
        self.assertIn('xmb_aot.py', helpers)
        with self.assertRaisesRegex(ValueError, 'owned entry'):
            self.invoke(True, ['--scalar-jobs'])
        with self.assertRaisesRegex(ValueError, 'static AOT profile'):
            self.invoke(False, ['--owned-entry', '--scalar-jobs'])


if __name__ == '__main__':
    unittest.main()
