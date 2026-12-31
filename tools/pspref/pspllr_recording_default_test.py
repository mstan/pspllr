# SPDX-License-Identifier: GPL-3.0-only
"""Diagnostic recording was on by default in early versions. Whole visits to the menu, with only the menu's window a double."""
import argparse
import copy
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import pspllr_launcher as launcher
from pspllr_title import SCHEMA

RECORDING = 'psp.diagnostics.recording'
TITLE = dict(schema=SCHEMA, target='made-up', title='Made up', disc_id='TEST00000', disc_version='1.00', region='Test', save_namespace='made-up',
             boot_target='image', input=dict(format='iso', byte_size=1, sha256='0' * 64), diagnostic_recording=True, frame_interpolation=False,
             widescreen_feature='', stick_camera_feature='', mod_features=[], player_plans=[], feature_defaults={}, hook_producer=None, cover=None, system={})


class RecordingDefaultTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='pspllr-recording-')
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name).resolve()
        self.profile = self.root / 'UserData'
        self.state = self.profile / 'launcher-state.json'

    def visit(self, tick=None, title=TITLE, fails=False):
        """Open the menu, set the switch to tick if given, close it. Returns (the switch as shown, what the menu said)."""
        seen = {}

        def menu(command, *, cwd, env, answer):
            if fails: return argparse.Namespace(returncode=1)
            hx = launcher.hx
            out = ['pspllr-launcher-result 1', 'action 1', f"image {hx('')}", f"paths {hx('')} {hx('')}", 'audio 1 100', 'input 1 0']
            for row in Path(command[1]).read_text(encoding='utf-8').splitlines():
                kind, *fields = row.split()
                if kind == 'feature':
                    if fields[0] == hx(RECORDING):
                        seen['on'] = fields[3] == '1'
                        if tick is not None: fields[3] = str(int(tick))
                    out.append(f'feature {fields[0]} {fields[3]}')
                elif kind == 'option': out.append(f'option {fields[0]} {fields[1]} {fields[3]}')
            Path(command[2]).write_text('\n'.join([*out, 'end']) + '\n', encoding='utf-8')
            seen['said'] = answer('saves', '', None)[0].partition('\n')[2]
            return argparse.Namespace(returncode=0)
        args = argparse.Namespace(target='made-up', descriptor=None, runtime=self.root / 'none', launcher=self.root / 'menu.exe',
                                  profile=self.profile, image=None, nand=None, local_inputs=None)
        with mock.patch.object(launcher, 'load_title', return_value=copy.deepcopy(title)), mock.patch.object(launcher, 'describe', return_value={}), \
                mock.patch.object(launcher, 'run_menu', menu):
            launcher.run(args)
        return seen.get('on'), seen.get('said')

    def saved(self):
        return json.loads(self.state.read_text(encoding='utf-8'))['mods'].get(RECORDING, {}).get('enabled')

    def older(self, change):
        """The profile as a version before the marker left it."""
        self.visit()
        state = json.loads(self.state.read_text(encoding='utf-8')); change(state['mods'])
        self.state.write_text(json.dumps(state), encoding='utf-8')
        (self.profile / 'recording-default-off.txt').unlink()

    def test_the_old_default_goes_off_once_and_is_said_once(self):
        self.older(lambda mods: mods[RECORDING].update(enabled=True))
        kept = self.profile / 'diagnostics/session/replay.bin'; kept.parent.mkdir(parents=True); kept.write_bytes(b'recording')
        on, said = self.visit()
        self.assertFalse(on); self.assertIn('Diagnostic recording is off now', said); self.assertIs(self.saved(), False)
        self.assertEqual(self.visit(), (False, '')); self.assertEqual(kept.read_bytes(), b'recording')

    def test_on_chosen_afterwards_stays_on(self):
        self.older(lambda mods: mods[RECORDING].update(enabled=True))
        self.visit(tick=True)
        for _ in range(3): self.assertEqual(self.visit(), (True, '')); self.assertIs(self.saved(), True)

    def test_a_new_profile_is_off_and_keeps_a_first_choice(self):
        self.assertEqual(self.visit(tick=True), (False, '')); self.assertEqual(self.visit(), (True, ''))

    def test_a_missing_or_switched_off_entry_stays_off(self):
        for change in (lambda mods: mods.pop(RECORDING), lambda mods: mods[RECORDING].update(enabled=False)):
            self.older(change); self.assertEqual(self.visit(), (False, '')); self.assertEqual(self.visit(), (False, ''))

    def test_a_menu_that_fails_changes_nothing(self):
        self.older(lambda mods: mods[RECORDING].update(enabled=True)); before = self.state.read_bytes()
        with self.assertRaises(ValueError): self.visit(fails=True)
        self.assertEqual(self.state.read_bytes(), before); self.assertIn('is off now', self.visit()[1])

    def test_a_title_without_recording_is_left_alone(self):
        self.assertEqual(self.visit(title={**TITLE, 'diagnostic_recording': False}), (None, ''))
        self.assertFalse((self.profile / 'recording-default-off.txt').exists())
        state = json.loads(self.state.read_text(encoding='utf-8')); state['mods'][RECORDING] = dict(enabled=True, options={})
        self.state.write_text(json.dumps(state), encoding='utf-8')
        self.assertEqual(self.visit(title={**TITLE, 'diagnostic_recording': False}), (None, ''))


if __name__ == '__main__':
    unittest.main()
