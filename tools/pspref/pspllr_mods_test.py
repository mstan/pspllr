# SPDX-License-Identifier: GPL-3.0-only
"""Finite catalog activation controls; native admission is in entry_test."""
import copy
import unittest

from pspllr_mods import catalog, resolve_selection, migrate_selection


class ModSelectionTests(unittest.TestCase):
    def test_native_quality_defaults_and_fresh_fit_for_mhx(self):
        for target in ('xmb','mhx-ulus10068-v1.01'):
            value = resolve_selection(target)
            self.assertEqual((value['resizable'],value['internal_resolution'],
                              value['supersampling'],value['widescreen']), (True,1,1,target=='mhx-ulus10068-v1.01'))
            self.assertEqual(value['input'],dict(source='auto',gamepad_index=0))
            self.assertEqual(value['aspect'],'adaptive')
            self.assertTrue(all(x['enabled_by_default'] is False for x in catalog(target)['features']
                                if x['id'] not in ('psp.diagnostics.recording','mhx.enhancement.widescreen')))
            self.assertIn('psp.rendering.supersampling',[x['id'] for x in catalog(target)['features']])
            selected={'psp.rendering.supersampling':dict(enabled=True)}
            quality=resolve_selection(target,selected)
            self.assertEqual((quality['supersampling'],quality['internal_resolution'],
                              quality['widescreen'],quality['resizable']),(2,1,target=='mhx-ulus10068-v1.01',True))
            selected['psp.rendering.supersampling']['enabled']=False
            self.assertEqual(resolve_selection(target,selected)['supersampling'],1)

    def test_saved_widescreen_choices_override_fresh_fit_default(self):
        target='mhx-ulus10068-v1.01'
        for enabled in (False,True):
            for aspect in ('adaptive','16:9','21:9','32:9'):
                with self.subTest(enabled=enabled,aspect=aspect):
                    state={'mhx.enhancement.widescreen':dict(enabled=enabled,options=dict(aspect=aspect))}
                    before=copy.deepcopy(state)
                    value=resolve_selection(target,state)
                    self.assertEqual((value['widescreen'],value['aspect']),(enabled,aspect))
                    self.assertEqual(state,before)

    def test_diagnostic_recording_default_legacy_and_saved_off(self):
        target='mhx-ulus10068-v1.01';identity='psp.diagnostics.recording'
        feature=next(x for x in catalog(target)['features'] if x['id']==identity)
        self.assertTrue(feature['enabled_by_default'])
        legacy={'mhx.enhancement.widescreen':dict(enabled=True,options=dict(aspect='32:9'))}
        before=copy.deepcopy(legacy)
        self.assertTrue(resolve_selection(target,legacy)['diagnostic_recording'])
        self.assertEqual(legacy,before)
        for enabled in (False,True):
            value=resolve_selection(target,dict(legacy,**{identity:dict(enabled=enabled)}))
            self.assertEqual(value['diagnostic_recording'],enabled)
            self.assertEqual(value['aspect'],'32:9')
        self.assertNotIn(identity,[x['id'] for x in catalog('xmb')['features']])
        with self.assertRaises(ValueError):resolve_selection('xmb',{identity:dict(enabled=True)})
        with self.assertRaises(ValueError):resolve_selection(target,{identity:dict(enabled=1)})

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
        self.assertTrue(disabled['resizable'])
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

    def test_known_resize_row_migrates_without_losing_explicit_choices(self):
        saved={'psp.presentation.resizable':{'enabled':False,'options':{}},
               'psp.rendering.internal-resolution':{'enabled':False,'options':{'scale':4}},
               'psp.rendering.supersampling':{'enabled':True,'options':{'scale':2}},
               'mhx.enhancement.widescreen':{'enabled':True,'options':{'aspect':'32:9'}}}
        before=copy.deepcopy(saved);migrated=migrate_selection(saved)
        self.assertEqual(saved,before)
        self.assertEqual(migrated,{k:v for k,v in before.items() if k!='psp.presentation.resizable'})
        self.assertNotIn('psp.presentation.resizable',[x['id'] for x in catalog('mhx-ulus10068-v1.01')['features']])
        value=resolve_selection('mhx-ulus10068-v1.01',saved)
        self.assertEqual((value['resizable'],value['aspect'],value['internal_resolution'],value['supersampling']),(True,'32:9',1,2))
        with self.assertRaises(ValueError):resolve_selection('xmb',{'unknown-resize':{}})

    def test_exact_sdl_device_and_stale_saved_choice_canonicalization(self):
        device=dict(source='sdl',gamepad_index=2,controller_guid='0123456789abcdef'*2,
                    controller_path='\\\\?\\hid#dualsense-\u03a9',controller_name='DualSense Wireless Controller')
        resolved=resolve_selection('xmb',input=device)['input']
        self.assertEqual(resolved,{k:v for k,v in device.items() if k!='controller_name'})
        remembered=dict(device,source='keyboard')
        self.assertEqual(resolve_selection('xmb',input=remembered)['input'],dict(source='keyboard',gamepad_index=2))
        for change in [dict(controller_guid='A'*32),dict(controller_guid=''),dict(controller_path=''),
                       dict(controller_path='x'*1025),dict(controller_path='bad\npath'),
                       dict(controller_path='bad\x7fpath'),dict(controller_name='x'*256),dict(controller_guid=3)]:
            with self.subTest(change=change),self.assertRaises(ValueError):resolve_selection('xmb',input=dict(device,**change))


if __name__ == '__main__':
    unittest.main()
