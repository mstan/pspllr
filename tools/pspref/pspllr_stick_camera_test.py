# SPDX-License-Identifier: GPL-3.0-only
"""The stick camera's data checks, the call it adds, the player's choice; tests/pspref/stick_camera_contract.cpp holds the turning."""
import copy
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

import pspllr_mods
import pspllr_stick_camera as stick
import pspllr_title
from pspllr_wide_scene_test import instruction

ENGINE = Path(__file__).resolve().parents[2]
CAMERA = dict(schema=stick.SCHEMA, pc='0x08801004', register=16, moved=18, busy=373,
              turn=dict(field=488, step='0x08a0000c', reverse='0x08b0000f', direction=1),
              tilt=dict(field=480, step='0x08a00010', reverse='0x08b00010', direction=-1, low='0x08a00014', high='0x08a00018'))


def feature():
    ways = [dict(value='normal', label='Normal'), dict(value='inverted', label='Inverted')]
    return dict(id='x.camera', title='Camera', description='Turns it.', enabled_by_default=True, options=[
        dict(id='speed', label='Speed', type='integer', default=100, choices=[dict(value=n, label=f'{n} %') for n in (50, 100, 200)]),
        dict(id='horizontal', label='Left and right', type='choice', default='normal', choices=ways),
        dict(id='vertical', label='Up and down', type='choice', default='normal', choices=copy.deepcopy(ways))])


def unit():
    return ''.join(instruction(0x08801000 + 4 * n, 7 + n, f'mips->r[{3 + n}] = 0x1u;', n) for n in range(3)).encode()


class StickCameraTests(unittest.TestCase):
    def test_one_call_stands_behind_the_named_instruction(self):
        before, after = unit().decode(), stick.apply(unit(), stick.validate(CAMERA)).decode()
        added = [line for line in after.splitlines() if line not in before.splitlines()]
        self.assertEqual(added, ['{ extern bool StickCamera(u32,u32,u32,u32,u32,int,u32,u32,u32,int,u32,u32); if (StickCamera(mips->r[16], 0x175u, '
            '0x1e8u,0x08a0000cu,0x08b0000fu,1, 0x1e0u,0x08a00010u,0x08b00010u,-1, 0x08a00014u,0x08a00018u)) mips->r[18]=1u; }'])
        self.assertEqual(after.replace(added[0] + '\n', ''), before)
        self.assertIn('mips->r[4] = 0x1u;\n' + added[0] + '\nmips->pc+=4;', after)

    def test_without_a_stick_camera_nothing_changes(self):
        self.assertIs(stick.apply(source := unit(), None), source)

    def test_another_program_is_refused(self):
        fused = b'if (ScalarJobReady(mips,block,checks,142610432u,scalarWords,6u,\n'
        for source in (unit().replace(b'L_8801004', b'L_8801104'), unit() + unit(), unit() + fused):
            with self.assertRaises(ValueError): stick.apply(source, stick.validate(CAMERA))

    def test_invalid_data_is_refused(self):
        turn, tilt = CAMERA['turn'], CAMERA['tilt']
        for change in (dict(schema='other'), dict(pc='0x08801002'), dict(register=0), dict(moved=16), dict(busy=-1), dict(extra=1),
                       dict(turn={**turn, 'direction': 2}), dict(turn={**turn, 'direction': True}), dict(turn={**turn, 'field': 489}),
                       dict(turn={**turn, 'step': '0x08a0000e'}), dict(turn=tilt), dict(tilt=turn), dict(tilt={**tilt, 'low': 1})):
            with self.subTest(change=change), self.assertRaises(ValueError): stick.validate({**copy.deepcopy(CAMERA), **change})

    def test_the_file_and_the_switch_belong_together(self):
        with tempfile.TemporaryDirectory() as folder:
            title = Path(folder) / 'game.toml'
            (Path(folder) / 'stick.json').write_text(json.dumps(CAMERA))
            title.write_text('[launcher]\nstick_camera_feature="x.camera"\nstick_camera="stick.json"\n')
            self.assertEqual(stick.load(title), stick.validate(CAMERA))
            for line in ('stick_camera="stick.json"', 'stick_camera_feature="x.camera"'):
                title.write_text('[launcher]\n' + line + '\n')
                with self.assertRaises(ValueError): stick.load(title)
            title.write_text('[launcher]\n')
            self.assertIsNone(stick.load(title))

    def test_the_choice_reaches_the_session(self):
        title = dict(schema=pspllr_title.SCHEMA, target='made-up', title='Made up', disc_id='TEST00000', disc_version='1.00', region='Test',
                     save_namespace='made-up', boot_target='image', input=dict(format='iso', byte_size=1, sha256='0' * 64), diagnostic_recording=False, frame_interpolation=False,
                     widescreen_feature='', stick_camera_feature='x.camera', mod_features=[feature()], player_plans=[], hook_producer=None, cover=None, system={})
        chosen = lambda state, value=title: pspllr_mods.stick_camera('made-up', state, descriptor=value)
        self.assertEqual(chosen({}), dict(speed=100, invert_x=False, invert_y=False))
        self.assertEqual(chosen({'x.camera': dict(enabled=True, options=dict(speed=200, vertical='inverted'))}), dict(speed=200, invert_x=False, invert_y=True))
        self.assertIsNone(chosen({'x.camera': dict(enabled=False)}))
        self.assertIsNone(chosen({}, {**title, 'stick_camera_feature': '', 'mod_features': []}))
        self.assertNotIn('title_toggles', pspllr_mods.resolve_selection('made-up', {}, descriptor=title))
        # The mouse is an option of its own; a title may leave it out, and off is the session it always was.
        mouse = feature(); mouse['options'].append(dict(id='mouse', label='Mouse look', type='choice', default='off',
                                                        choices=[dict(value='off', label='Off'), dict(value='on', label='On')]))
        titled = {**title, 'mod_features': [mouse]}
        self.assertEqual(chosen({}, titled), chosen({}))
        self.assertEqual(chosen({'x.camera': dict(enabled=True, options=dict(mouse='on'))}, titled), dict(speed=100, invert_x=False, invert_y=False, mouse=True))
        self.assertIsNone(chosen({'x.camera': dict(enabled=False, options=dict(mouse='on'))}, titled))
        odd = feature(); odd['options'][0]['choices'].append(dict(value=60, label='60 %'))
        for bad in ([odd], [{**feature(), 'options': []}], []):
            with self.assertRaises(ValueError): pspllr_title.validate({**title, 'mod_features': bad})

    def test_the_turning(self):
        compiler = shutil.which('g++')
        if not compiler: self.skipTest('no compiler')
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / 'contract.exe'
            subprocess.run([compiler, '-std=c++20', '-Wall', '-I', str(ENGINE / 'tools/pspref/runtime'),
                            str(ENGINE / 'tests/pspref/stick_camera_contract.cpp'), '-o', str(program)], check=True)
            self.assertEqual(subprocess.run([str(program)], check=True, capture_output=True, text=True).stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
