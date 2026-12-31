# SPDX-License-Identifier: GPL-3.0-only
"""Finite catalog activation controls; native admission is in entry_test."""
import copy
import json
import unittest
import sys
from pathlib import Path
from unittest import mock
sys.path.insert(0,str(Path(__file__).parent/'psp_launcher'))
from title_fixture import load as fixture_title
import pspllr_mods

from pspllr_mods import catalog, resolve_selection, migrate_selection


class ModSelectionTests(unittest.TestCase):
    def setUp(self):
        patcher=mock.patch.object(pspllr_mods,'load_title',side_effect=fixture_title)
        patcher.start();self.addCleanup(patcher.stop)
        # Parser/session tests use authored input doubles; descriptor validation
        # has its own direct rejection coverage.
        for module in (pspllr_mods,):
            patcher=mock.patch.object(module,'validate_title',side_effect=copy.deepcopy)
            patcher.start();self.addCleanup(patcher.stop)

    def test_native_quality_defaults_and_fresh_fit_for_mhx(self):
        for target in ('xmb','test-title'):
            value = resolve_selection(target)
            self.assertEqual((value['resizable'],value['internal_resolution'],
                              value['supersampling'],value['widescreen']), (True,1,1,target=='test-title'))
            self.assertEqual(value['input'],dict(source='auto',gamepad_index=0))
            self.assertEqual(value['aspect'],'adaptive')
            self.assertTrue(all(x['enabled_by_default'] is False for x in catalog(target)['features']
                                if x['id'] not in ('psp.diagnostics.recording','test.widescreen')))
            self.assertIn('psp.rendering.supersampling',[x['id'] for x in catalog(target)['features']])
            selected={'psp.rendering.supersampling':dict(enabled=True)}
            quality=resolve_selection(target,selected)
            self.assertEqual((quality['supersampling'],quality['internal_resolution'],
                              quality['widescreen'],quality['resizable']),(2,1,target=='test-title',True))
            selected['psp.rendering.supersampling']['enabled']=False
            self.assertEqual(resolve_selection(target,selected)['supersampling'],1)

    def test_saved_widescreen_choices_override_fresh_fit_default(self):
        target='test-title'
        for enabled in (False,True):
            for aspect in ('adaptive','16:9','21:9','32:9'):
                with self.subTest(enabled=enabled,aspect=aspect):
                    state={'test.widescreen':dict(enabled=enabled,options=dict(aspect=aspect))}
                    before=copy.deepcopy(state)
                    value=resolve_selection(target,state)
                    self.assertEqual((value['widescreen'],value['aspect']),(enabled,aspect))
                    self.assertEqual(state,before)

    def test_a_title_sets_the_defaults_of_the_engines_own_switches(self):
        inner,smooth='psp.rendering.internal-resolution','psp.rendering.supersampling'
        plain=fixture_title(target='test-title');rows=lambda title:{f['id']:f for f in catalog('test-title',title)['features']}
        before=rows(plain)
        title=dict(plain,feature_defaults={inner:dict(enabled=True,options=dict(scale=3)),smooth:dict(enabled=True)})
        offered=rows(title)
        self.assertEqual((offered[inner]['enabled_by_default'],offered[inner]['options'][0]['default']),(True,3))
        self.assertEqual((offered[smooth]['enabled_by_default'],offered[smooth]['options'][0]['default']),(True,2))
        self.assertEqual({k:v for k,v in offered.items() if k not in (inner,smooth)},{k:v for k,v in before.items() if k not in (inner,smooth)})
        chosen=lambda state=None:tuple(resolve_selection('test-title',state,descriptor=title)[k] for k in ('internal_resolution','supersampling'))
        self.assertEqual(chosen(),(3,2))
        # A saved choice wins, on or off, also where the title's default is another value.
        self.assertEqual(chosen({inner:dict(enabled=False,options=dict(scale=2)),smooth:dict(enabled=False,options=dict(scale=2))}),(1,1))
        self.assertEqual(chosen({inner:dict(enabled=True,options=dict(scale=4))}),(4,2))
        # A title that declares nothing keeps the engine's list as it is.
        engine=json.loads((pspllr_mods.ROOT/'mods/catalog.json').read_text(encoding='utf-8'))['features']
        self.assertEqual([f for f in catalog('test-title',plain)['features'] if f['id'].startswith('psp.')],[f for f in engine if f['id']!='psp.presentation.frame-interpolation'])
        self.assertEqual(rows(plain),before)

    def test_frame_interpolation_follows_the_display_unless_a_rate_is_chosen(self):
        identity='psp.presentation.frame-interpolation'
        title=dict(fixture_title(target='test-title'),frame_interpolation=True)
        offered={f['id']:f for f in catalog('test-title',title)['features']}[identity]
        self.assertTrue(offered['enabled_by_default'])
        # The same setting as the GameCube framework's launcher.
        self.assertEqual([(c['value'],c['label']) for c in offered['options'][0]['choices']],[('display','Display refresh')]+[(x,x+' fps') for x in ('60','120','144','165','240')])
        def chosen(state=None):return resolve_selection('test-title',state,descriptor=title)
        self.assertEqual(chosen()['frame_interpolation'],'display')
        self.assertNotIn('frame_interpolation',chosen({identity:dict(enabled=False,options=dict(rate='60'))}))
        self.assertEqual(chosen({identity:dict(enabled=True,options=dict(rate='165'))})['frame_interpolation'],'165')
        with self.assertRaises(ValueError):chosen({identity:dict(enabled=True,options=dict(rate='30'))})

    def test_frame_interpolation_is_only_offered_by_a_title_that_declares_it(self):
        for target in ('xmb','test-title'):
            self.assertNotIn('interpolation',json.dumps(catalog(target)))
            self.assertNotIn('frame_interpolation',resolve_selection(target))
            with self.assertRaises(ValueError):resolve_selection(target,{'psp.presentation.frame-interpolation':dict(enabled=True)})

    def test_the_runtime_reads_the_same_selection(self):
        import os,shutil,subprocess,tempfile
        from pathlib import Path
        from dialog_harness import runtime_source
        import pspllr_mods
        compiler=os.environ.get('PSPLLR_OSK_CXX') or shutil.which('g++') or 'C:/msys64/mingw64/bin/g++.exe'
        environment=dict(os.environ,PATH=str(Path(compiler).parent)+os.pathsep+os.environ['PATH'])
        donor=runtime_source()
        with tempfile.TemporaryDirectory(prefix='pspllr-mods-') as folder:
            folder=Path(folder);(folder/'Core').mkdir()
            (folder/'Core/PspllrMods.h').write_bytes(pspllr_mods.apply({},None)['Core/PspllrMods.h'])
            (folder/'main.cpp').write_text('#include "Core/PspllrMods.h"\n#include <iostream>\n#include <iterator>\nint main(){std::string text((std::istreambuf_iterator<char>(std::cin)),{});PspllrMods::Selection s;if(!PspllrMods::Parse(text,s))return 3;PspllrMods::selection=s;std::cout<<s.frameInterpolation<<" "<<PspllrMods::Identity();}\n')
            subprocess.run([compiler,'-std=c++20','-w','-I',str(folder),'-I',str(donor),str(folder/'main.cpp'),str(donor/'ext/gason/gason.cpp'),'-o',str(folder/'mods.exe')],check=True,env=environment)
            def read(value):return subprocess.run([str(folder/'mods.exe')],input=json.dumps(value),capture_output=True,text=True,env=environment)
            plain=resolve_selection('xmb');self.assertTrue(read(plain).stdout.startswith('0 '));self.assertNotIn('frame_interpolation',read(plain).stdout)
            for rate,number in (('60','60'),('75','75'),('165','165'),('360','360'),('display','-1')):
                result=read(dict(plain,frame_interpolation=rate))
                self.assertTrue(result.stdout.startswith(number+' '));self.assertIn('"frame_interpolation":"'+rate+'"',result.stdout)
            for bad in ('off',60,True,'','0','-1','060','60.0','361','1000'):self.assertEqual(read(dict(plain,frame_interpolation=bad)).returncode,3)

    def test_diagnostic_recording_is_off_until_chosen(self):
        target='test-title';identity='psp.diagnostics.recording'
        feature=next(x for x in catalog(target)['features'] if x['id']==identity)
        self.assertFalse(feature['enabled_by_default'])
        self.assertFalse(resolve_selection(target)['diagnostic_recording'])
        legacy={'test.widescreen':dict(enabled=True,options=dict(aspect='32:9'))}
        before=copy.deepcopy(legacy)
        self.assertFalse(resolve_selection(target,legacy)['diagnostic_recording'])
        self.assertEqual(legacy,before)
        for enabled in (False,True):
            value=resolve_selection(target,dict(legacy,**{identity:dict(enabled=enabled)}))
            self.assertEqual(value['diagnostic_recording'],enabled)
            self.assertEqual(value['aspect'],'32:9')
        self.assertNotIn(identity,[x['id'] for x in catalog('xmb')['features']])
        with self.assertRaises(ValueError):resolve_selection('xmb',{identity:dict(enabled=True)})
        with self.assertRaises(ValueError):resolve_selection(target,{identity:dict(enabled=1)})

    def test_wide_dependency_and_explicit_choice_retained_without_quality(self):
        state = {'test.widescreen':dict(enabled=True,options=dict(aspect='21:9'))}
        before = copy.deepcopy(state)
        value = resolve_selection('test-title',state)
        self.assertEqual(state,before)
        self.assertTrue(value['resizable'])
        self.assertEqual((value['aspect'],value['internal_resolution'],value['supersampling']),('21:9',1,1))
        state['test.widescreen']['enabled']=False
        disabled = resolve_selection('test-title',state)
        self.assertFalse(disabled['widescreen'])
        self.assertTrue(disabled['resizable'])
        self.assertEqual(disabled['aspect'],'21:9')
        self.assertEqual(resolve_selection('test-title',{
            'test.widescreen':dict(enabled=True)})['aspect'],'adaptive')

    def test_typed_unknown_and_cross_target_selections_reject(self):
        cases = [ {'unknown':{}}, {'psp.presentation.resizable':dict(enabled=1)},
                  {'psp.presentation.resizable':dict(enabled=True,options=dict(aspect='adaptive'))},
                  {'psp.rendering.internal-resolution':dict(enabled=True,options=dict(scale=True))},
                  {'psp.rendering.internal-resolution':dict(enabled=True,options=dict(scale=2.0))},
                  {'psp.rendering.internal-resolution':dict(enabled=True,options=dict(scale=8))},
                  {'psp.rendering.supersampling':dict(enabled=True,options=dict(scale=4))} ]
        for state in cases:
            with self.subTest(state=state), self.assertRaises(ValueError):
                resolve_selection('test-title',state)
        with self.assertRaises(ValueError):
            resolve_selection('xmb',{'test.widescreen':dict(enabled=True)})
        for value in [dict(source='keyboard',gamepad_index=True),dict(source='unknown'),dict(gamepad_index=4),dict(remap=True)]:
            with self.subTest(input=value),self.assertRaises(ValueError):
                resolve_selection('xmb',input=value)

    def test_known_resize_row_migrates_without_losing_explicit_choices(self):
        saved={'psp.presentation.resizable':{'enabled':False,'options':{}},
               'psp.rendering.internal-resolution':{'enabled':False,'options':{'scale':4}},
               'psp.rendering.supersampling':{'enabled':True,'options':{'scale':2}},
               'test.widescreen':{'enabled':True,'options':{'aspect':'32:9'}}}
        before=copy.deepcopy(saved);migrated=migrate_selection(saved)
        self.assertEqual(saved,before)
        self.assertEqual(migrated,{k:v for k,v in before.items() if k!='psp.presentation.resizable'})
        self.assertNotIn('psp.presentation.resizable',[x['id'] for x in catalog('test-title')['features']])
        value=resolve_selection('test-title',saved)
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
