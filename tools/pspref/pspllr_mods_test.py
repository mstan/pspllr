# SPDX-License-Identifier: GPL-3.0-only
"""Finite catalog activation controls; native admission is in entry_test."""
import copy
import unittest

from pspllr_mods import catalog, resolve_selection


class ModSelectionTests(unittest.TestCase):
    def test_native_defaults_and_opt_in_ssaa(self):
        for target in ('xmb','mhx-ulus10068-v1.01'):
            value = resolve_selection(target)
            self.assertEqual((value['resizable'],value['internal_resolution'],
                              value['supersampling'],value['widescreen']), (False,1,1,False))
            self.assertEqual(value['input'],dict(source='auto',gamepad_index=0))
            self.assertTrue(all(x['enabled_by_default'] is False for x in catalog(target)['features']))
            self.assertIn('psp.rendering.supersampling',[x['id'] for x in catalog(target)['features']])
            selected={'psp.rendering.supersampling':dict(enabled=True)}
            quality=resolve_selection(target,selected)
            self.assertEqual((quality['supersampling'],quality['internal_resolution'],
                              quality['widescreen'],quality['resizable']),(2,1,False,False))
            selected['psp.rendering.supersampling']['enabled']=False
            self.assertEqual(resolve_selection(target,selected)['supersampling'],1)

    def test_wide_dependency_and_explicit_choice_retained_without_quality(self):
        state = {'mhx.enhancement.widescreen':dict(enabled=True,options=dict(aspect='21:9'))}
        before = copy.deepcopy(state)
        value = resolve_selection('mhx-ulus10068-v1.01',state)
        self.assertEqual(state,before)
        self.assertTrue(value['resizable'])
        self.assertEqual((value['aspect'],value['internal_resolution'],value['supersampling']),('21:9',1,1))
        state['mhx.enhancement.widescreen']['enabled']=False
        disabled = resolve_selection('mhx-ulus10068-v1.01',state)
        self.assertFalse(disabled['widescreen'])
        self.assertFalse(disabled['resizable'])
        self.assertEqual(disabled['aspect'],'21:9')
        self.assertEqual(resolve_selection('mhx-ulus10068-v1.01',{
            'mhx.enhancement.widescreen':dict(enabled=True)})['aspect'],'adaptive')

    def test_typed_unknown_and_cross_target_selections_reject(self):
        cases = [ {'unknown':{}}, {'psp.presentation.resizable':dict(enabled=1)},
                  {'psp.presentation.resizable':dict(enabled=True,options=dict(aspect='adaptive'))},
                  {'psp.rendering.internal-resolution':dict(enabled=True,options=dict(scale=True))},
                  {'psp.rendering.internal-resolution':dict(enabled=True,options=dict(scale=2.0))},
                  {'psp.rendering.internal-resolution':dict(enabled=True,options=dict(scale=8))},
                  {'psp.rendering.supersampling':dict(enabled=True,options=dict(scale=4))} ]
        for state in cases:
            with self.subTest(state=state), self.assertRaises(ValueError):
                resolve_selection('mhx-ulus10068-v1.01',state)
        with self.assertRaises(ValueError):
            resolve_selection('xmb',{'mhx.enhancement.widescreen':dict(enabled=True)})
        for value in [dict(source='keyboard',gamepad_index=True),dict(source='unknown'),dict(gamepad_index=4),dict(remap=True)]:
            with self.subTest(input=value),self.assertRaises(ValueError):
                resolve_selection('xmb',input=value)


if __name__ == '__main__':
    unittest.main()
