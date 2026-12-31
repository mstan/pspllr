# SPDX-License-Identifier: GPL-3.0-only
"""The wide scene's data checks and the calls it adds to generated code; tests/pspref/wide_scene_contract.cpp holds the arithmetic."""
import copy
import json
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import aot_units
import pspllr_wide_scene as wide

ENGINE = Path(__file__).resolve().parents[2]
SCENE = dict(schema=wide.SCHEMA, aspect=[dict(pc='0x08801004', register=2)],
             screen_matrix=[dict(pc='0x0880100c', register=16, offset=256)],
             rules=[dict(anchor='left', box=[-8, 0, 130, 272], textures=['256x128', 'none']),
                    dict(anchor='right', box=[380, 0, 488, 94], uv=[0, 0, 32, 34], whole_pixels=True, note='Map.'),
                    dict(anchor='right', box=[376, -8, 486, 104], covers=[390, 8, 472, 90])])


def instruction(pc, word, effect, number):
    return (f' L_{pc:x}: {{\nconst u32 pc={pc}u, word={word}u;\nif (!Before(mips,pc,word,false,checks,result)) return result;\n'
            f'const bool wasDelay=mips->inDelaySlot;\n{effect}\nmips->pc+=4;\n'
            f'if (!Advance(mips,block,result,pc,word,wasDelay,cycleCache[{number}],linearCache[{number}])) return result;\n'
            'if (mips->pc!=pc+4) return result;\n}\n')


def unit(high='0x3FE10000u', low='0xE1E2u'):
    effects = [(0x08801000, f'mips->r[2] = {high};'), (0x08801004, f'mips->r[2] = mips->r[2] | {low};'),
               (0x08801008, 'mips->r[3] = 0x40000000u;'), (0x0880100c, 'mips->r[4] = mips->r[16] + 0x140u;'),
               (0x08801010, 'mips->r[5] = 0x1u;')]
    return ''.join(instruction(pc, 7 + n, effect, n) for n, (pc, effect) in enumerate(effects)).encode()


class WideSceneTests(unittest.TestCase):
    def scene(self, **changes):
        return wide.validate({**copy.deepcopy(SCENE), **changes})

    def test_the_calls_stand_behind_the_named_instructions_only(self):
        before, after = unit().decode(), wide.apply(unit(), self.scene()).decode()
        added = [line for line in after.splitlines() if line not in before.splitlines()]
        self.assertEqual(added, ['{ extern u32 WideAspect(u32); mips->r[2]=WideAspect(mips->r[2]); }',
                                 '{ extern void WideScreenMatrix(u32); WideScreenMatrix(mips->r[16]+256u); }'])
        self.assertEqual(after.replace(added[0] + '\n', '').replace(added[1] + '\n', ''), before)
        self.assertIn('mips->r[2] = mips->r[2] | 0xE1E2u;\n' + added[0] + '\nmips->pc+=4;', after)
        self.assertIn('word=8u;\nif (!Before(mips,pc,word,', after)  # The guard keeps the game's own word.

    def test_without_a_wide_scene_nothing_changes(self):
        self.assertIs(wide.apply(source := unit(), None), source)

    def test_another_program_is_refused(self):
        for source in (unit(high='0x3FE00000u'), unit(low='0xE000u'), unit().replace(b'mips->r[2] |', b'mips->r[7] |'),
                       unit().replace(b'L_8801004', b'L_8801104'), unit() + unit()):
            with self.subTest(source=source[:40]), self.assertRaises(ValueError):
                wide.apply(source, self.scene())

    def test_an_instruction_inside_a_fused_stretch_is_refused(self):
        for entry, count in ((0x08801000, 6), (0x08801004, 6), (0x0880100c, 6)):
            job = f'if (ScalarJobReady(mips,block,checks,{entry}u,scalarWords,{count}u,\n'.encode()
            with self.assertRaisesRegex(ValueError, 'fused'): wide.apply(unit() + job, self.scene())
        wide.apply(unit() + b'if (ScalarJobReady(mips,block,checks,142610448u,scalarWords,6u,\n', self.scene())
        for entry in (0x08801000, 0x0880100c):
            with self.assertRaisesRegex(ValueError, 'fused'): wide.apply(unit() + b'if(SameCode<6>(mips,%du,jobWords)){\n' % entry, self.scene())

    def test_invalid_data_is_refused(self):
        bad = [dict(schema='other'), dict(aspect=[]), dict(aspect=[dict(pc='0x08801002', register=2)]),
               dict(aspect=[dict(pc='0x08801004', register=0)]), dict(aspect=[dict(pc='0x08801004', register=2, word=1)]),
               dict(aspect=[dict(pc='0x0880100c', register=2)]), dict(extra=1), dict(rules=[dict(anchor='middle', box=[0, 0, 1, 1])]),
               dict(rules=[dict(anchor='left', box=[5, 0, 5, 1])]), dict(rules=[dict(anchor='left', box=[0, 0, 1, 1], textures=['100x1'])]),
               dict(rules=[dict(anchor='left', box=[0, 0, 1, 1], textures=[])]),
               dict(rules=[dict(anchor='left', box=[0, 0, 1, 1], uv=[0, 0, 1])]), dict(rules=[dict(anchor='left', box=[0, 0, 1, 1], whole_pixels=1)]),
               dict(rules=[dict(anchor='left', box=[0, 0, 9, 9], covers=[0, 0, 10, 9])]), dict(rules=[dict(anchor='left', box=[0, 0, 9, 9], covers=[4, 4, 4, 5])]),
               dict(screen_matrix=[dict(pc='0x0880100c', register=16, offset=258)])]
        for change in bad:
            with self.subTest(change=change), self.assertRaises(ValueError): self.scene(**change)

    def test_rules_become_rows_with_the_psp_size_code(self):
        header = wide.rules_header(self.scene()).decode()
        for row in ('{{-8, 0, 130, 272}, 1800, {-4096, -4096, 4096, 4096}, false, Anchor::Left},',
                    '{{-8, 0, 130, 272}, -1, {-4096, -4096, 4096, 4096}, false, Anchor::Left},',
                    '{{380, 0, 488, 94}, -2, {0, 0, 32, 34}, true, Anchor::Right},', 'Active = true;', 'RuleCount = 4;',
                    '{{376, -8, 486, 104}, -2, {-4096, -4096, 4096, 4096}, false, Anchor::Right, {390, 8, 472, 90}},'):
            self.assertEqual(header.count(row), 1, row)
        self.assertEqual(header.count('Active'), 1)

    def test_the_switch_is_required(self):
        with tempfile.TemporaryDirectory() as folder:
            title = Path(folder) / 'game.toml'
            (Path(folder) / 'wide.json').write_text(json.dumps(SCENE))
            title.write_text('[launcher]\nwidescreen_feature="x.wide"\nwide_scene="wide.json"\n')
            self.assertEqual(wide.load(title), self.scene())
            title.write_text('[launcher]\nwide_scene="wide.json"\n')
            with self.assertRaisesRegex(ValueError, 'widescreen_feature'): wide.load(title)
            title.write_text('[launcher]\n')
            self.assertIsNone(wide.load(title))

    def test_the_arithmetic(self):
        compiler = shutil.which('g++')
        if not compiler: self.skipTest('no compiler')
        import pspllr_mods
        from dialog_harness import runtime_source
        # With the plain header, and with one written from a title's data.
        for rules in (None, wide.rules_header(self.scene())):
            with tempfile.TemporaryDirectory() as folder:
                program = Path(folder) / 'contract.exe'
                (Path(folder) / 'Core').mkdir()
                (Path(folder) / 'Core/PspllrMods.h').write_bytes(pspllr_mods.apply({}, None)['Core/PspllrMods.h'])
                (Path(folder) / 'Core/PspllrWideScene.h').write_bytes((ENGINE / 'tools/pspref/runtime/Core/PspllrWideScene.h').read_bytes())
                (Path(folder) / 'Core/PspllrWideRules.h').write_bytes(rules or (ENGINE / 'tools/pspref/runtime/Core/PspllrWideRules.h').read_bytes())
                subprocess.run([compiler, '-std=c++20', '-Wall', '-Wno-misleading-indentation', '-I', folder, '-I', str(runtime_source()),
                                str(ENGINE / 'tests/pspref/wide_scene_contract.cpp'), '-o', str(program)], check=True)
                self.assertEqual(subprocess.run([str(program)], check=True, capture_output=True, text=True).stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
