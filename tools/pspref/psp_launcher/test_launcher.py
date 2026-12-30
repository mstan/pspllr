"""Finite host handoff controls. No UI, PSP executable or compiler is started."""
import copy
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest import mock
import zipfile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import pspllr_launcher as launcher
import pspllr_mods
from pspllr_mods import catalog,resolve_selection
from title_fixture import load as fixture_title, ADMISSIONS


def state():
    return dict(image='external/owned.iso',memstick='private/Memory Stick',nand_source='private/nand',
                audio_enabled=True,volume=73,input={'source':'gamepad','gamepad_index':2},mods={})


def result_text(target, action=1, mods=None):
    rows=['pspllr-launcher-result 1',f'action {action}','image '+launcher.hx('owned \u03a9.iso'),
          'paths '+launcher.hx('private/Memory Stick')+' '+launcher.hx('private/nand'),'audio 1 73','input 2 2']
    for feature in catalog(target)['features']:
        saved=(mods or {}).get(feature['id'],{})
        rows.append('feature '+launcher.hx(feature['id'])+' '+str(int(saved.get('enabled',feature['enabled_by_default']))))
        for option in feature['options']:
            value=saved.get('options',{}).get(option['id'],option['default'])
            rows.append('option '+' '.join(launcher.hx(str(x)) for x in (feature['id'],option['id'],value)))
    return '\n'.join(rows+['end',''])


class HostControls(unittest.TestCase):
    def setUp(self):
        library=tempfile.TemporaryDirectory();self.addCleanup(library.cleanup)
        patcher=mock.patch.dict(os.environ,PSPLLR_INPUT_LIBRARY=str(Path(library.name)/'images.json'));patcher.start();self.addCleanup(patcher.stop)
        patcher=mock.patch.object(launcher,'admit_image',side_effect=lambda path,descriptor:Path(path).resolve(strict=True))
        patcher.start();self.addCleanup(patcher.stop)
        patcher=mock.patch.object(launcher,'describe',return_value=dict(cpuPolicy='aot-only',renderers=['d3d11','vulkan','opengl']))
        self.describe=patcher.start();self.addCleanup(patcher.stop)
        for module in (launcher,pspllr_mods):
            patcher=mock.patch.object(module,'load_title',side_effect=fixture_title)
            patcher.start();self.addCleanup(patcher.stop)
        # Parser/session tests use authored input doubles; descriptor validation
        # has its own direct rejection coverage.
        for module in (launcher,pspllr_mods):
            patcher=mock.patch.object(module,'validate_title',side_effect=copy.deepcopy)
            patcher.start();self.addCleanup(patcher.stop)

    def test_recording_mod_is_visible_default_on_and_saved_off_survives(self):
        target='test-title';identity='psp.diagnostics.recording'
        value=state();line='feature '+launcher.hx(identity)+' '
        self.assertIn(line+launcher.hx('Diagnostic recording'),launcher.catalog_text(target,value))
        self.assertIn(' 1\n',next(x for x in launcher.catalog_text(target,value).splitlines(True) if x.startswith(line)))
        value['mods'][identity]={'enabled':False,'options':{}}
        self.assertTrue(next(x for x in launcher.catalog_text(target,value).splitlines() if x.startswith(line)).endswith(' 0'))
        with tempfile.TemporaryDirectory() as folder:
            p=Path(folder)/'result';p.write_text(result_text(target,mods=value['mods']),encoding='utf-8')
            returned=launcher.read_result(p,target)
            self.assertFalse(resolve_selection(target,returned['mods'])['diagnostic_recording'])

    def args(self, folder, **changes):
        values=dict(profile=Path(folder)/'profile',target='test-title',
                    local_inputs=None,nand=None,image=None,launcher=Path(folder)/'UI.exe',
                    runtime=Path(folder)/'PSPLLR.exe')
        values.update(changes)
        return SimpleNamespace(**values)

    def test_nand_descendant_rejected_before_input_or_profile_write(self):
        with tempfile.TemporaryDirectory() as folder:
            source=Path(folder)/'nand';module=source/'flash0/vsh/module/vshmain.prx'
            module.parent.mkdir(parents=True);module.write_bytes(b'owned input sentinel')
            profile=source/'flash0/launcher-profile'
            args=self.args(folder,profile=profile,target='xmb',image=module,nand=source)
            with mock.patch.object(launcher,'run_menu') as ui, mock.patch.object(launcher.subprocess,'Popen') as native:
                with self.assertRaisesRegex(ValueError,'outside the source NAND'):launcher.run(args)
                ui.assert_not_called();native.assert_not_called()
            self.assertEqual(module.read_bytes(),b'owned input sentinel')
            self.assertFalse(profile.exists())

    def test_config_hardlink_and_launches_junction_preserve_sentinel(self):
        # Actual filesystem aliases; only the UI and admitted-image check are
        # doubles. No PSP executable/compiler/game is started.
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);profile=root/'profile';profile.mkdir();image=root/'owned.iso';image.write_bytes(b'admitted input double')
            sentinel=root/'sentinel';sentinel.write_bytes(b'preserve external bytes')
            args=self.args(folder,profile=profile,image=image)
            def ui(argv,**kw):
                text=result_text(args.target,action=0).replace(launcher.hx('owned \u03a9.iso'),launcher.hx(str(image)))
                text=text.replace(launcher.hx('private/Memory Stick'),launcher.hx(str(profile/'memstick'))).replace(launcher.hx('private/nand'),launcher.hx(str(profile/'nand')))
                Path(argv[2]).write_text(text,encoding='utf-8');return SimpleNamespace(returncode=0)
            expected=(launcher.digest(image),image.stat().st_size,'explicit test input')
            alias=profile/'mod-selection.json';os.link(sentinel,alias)
            with mock.patch.object(launcher,'run_menu',side_effect=ui),mock.patch.dict(ADMISSIONS,{args.target:expected}),mock.patch.object(launcher.subprocess,'Popen') as native:
                with self.assertRaisesRegex(ValueError,'Linked private profile'):launcher.run(args)
                native.assert_not_called()
            self.assertEqual(sentinel.read_bytes(),b'preserve external bytes');alias.unlink()
            if os.name!='nt':return
            import _winapi
            target=root/'outside-launches';target.mkdir();(target/'sentinel').write_bytes(b'untouched launches')
            junction=profile/'Launches';_winapi.CreateJunction(str(target),str(junction))
            try:
                with mock.patch.object(launcher,'run_menu',side_effect=ui),mock.patch.dict(ADMISSIONS,{args.target:expected}),mock.patch.object(launcher.subprocess,'Popen') as native:
                    with self.assertRaisesRegex(ValueError,'Linked private profile'):launcher.run(args)
                    native.assert_not_called()
                self.assertEqual([x.name for x in target.iterdir()],['sentinel'])
                self.assertEqual((target/'sentinel').read_bytes(),b'untouched launches')
            finally:os.rmdir(junction) # Remove only our junction, never its target.

    def test_existing_audio_import_and_persisted_choices_are_not_reset(self):
        with tempfile.TemporaryDirectory() as folder:
            args=self.args(folder);args.profile.mkdir();settings=args.profile/'settings.ini'
            settings.write_text('[Sound]\nEnable=False\nGameVolume=17\n; player choice\n',encoding='utf-8')
            def ui(argv,**kw):
                text=Path(argv[1]).read_text(encoding='utf-8');self.assertIn('audio 0 17',text)
                Path(argv[2]).write_text(result_text(args.target).replace('audio 1 73','audio 0 17'),encoding='utf-8');return SimpleNamespace(returncode=0)
            before=settings.read_bytes()
            with mock.patch.object(launcher,'run_menu',side_effect=ui),mock.patch.object(launcher.subprocess,'Popen') as native:
                self.assertFalse(launcher.run(args)['launched']);self.assertFalse(launcher.run(args)['launched']);native.assert_not_called()
            self.assertEqual(settings.read_bytes(),before)
            saved=json.loads((args.profile/'launcher-state.json').read_text());self.assertFalse(saved['audio_enabled']);self.assertEqual(saved['volume'],17)

    def test_renderer_choice_is_offered_stored_and_gives_way_once_when_it_cannot_start(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);image=root/'owned.iso';image.write_bytes(b'explicit ISO input double')
            args=self.args(folder,image=image);expected=(launcher.digest(image),image.stat().st_size,'explicit admitted-input double')
            saved=lambda:json.loads((args.profile/'launcher-state.json').read_text()).get('renderer')
            def play(pick,marker=None,code=None):
                rows=[];started=[]
                def ui(argv,**kwargs):
                    rows.extend(x.split() for x in Path(argv[1]).read_text(encoding='utf-8').splitlines() if x.startswith('renderer '))
                    text=result_text(args.target,action=0)
                    for a,b in (('owned \u03a9.iso',image),('private/Memory Stick',args.profile/'memstick'),('private/nand',args.profile/'nand')):text=text.replace(launcher.hx(a),launcher.hx(str(b)))
                    chosen=pick or next((x[1] for x in rows if x[3]=='1'),None)
                    if chosen:text=text.replace('audio 1 73','audio 1 73\nrenderer '+(launcher.hx(pick) if pick else chosen))
                    Path(argv[2]).write_text(text,encoding='utf-8');return SimpleNamespace(returncode=0)
                def native(argv,**kwargs):
                    session=json.loads(Path(argv[2]).read_text());started.append(session['graphics'])
                    if marker and len(started)==1:Path(session['entry_report']+'.renderer').write_text(marker)
                    return SimpleNamespace(pid=len(started),poll=lambda:code)
                with mock.patch.dict(ADMISSIONS,{args.target:expected}),mock.patch.object(launcher,'run_menu',side_effect=ui),mock.patch.object(launcher.subprocess,'Popen',side_effect=native),mock.patch.object(launcher,'tell') as tell:
                    self.assertEqual(launcher.run(args)['pid'],len(started))
                return [(launcher.unhex(x[1]),launcher.unhex(x[2]),x[3]) for x in rows],started,[x.args[0] for x in tell.call_args_list]
            rows,started,told=play(None)
            self.assertEqual(rows,[('d3d11','Direct3D 11','1'),('vulkan','Vulkan','0'),('opengl','OpenGL','0')])
            self.assertEqual((started,told),(['d3d11'],[]));self.assertNotIn('renderer',json.loads((args.profile/'launcher-state.json').read_text()))
            self.assertEqual(play('vulkan','ready')[1:],(['vulkan'],[]));self.assertEqual(saved(),'vulkan')
            rows,started,told=play(None,'ready',1)  # It stays chosen, and a run that fails later is no fault of the renderer's.
            self.assertEqual(([x[2] for x in rows],started,told,saved()),(['0','1','0'],['vulkan'],[],'vulkan'))
            for code in (1,3221225477):
                _,started,told=play('opengl','starting',code)
                self.assertEqual((started,saved()),(['opengl','d3d11'],None));self.assertEqual(len(told),1)
                self.assertIn('OpenGL could not start on this PC. The game starts with Direct3D 11 instead',told[0])
            self.assertEqual(play('vulkan',None,2)[1:],(['vulkan'],[]))  # Refused before any renderer was touched.
            # A runtime with one renderer has nothing to choose, and a choice from another build is not used.
            self.describe.return_value=dict(cpuPolicy='aot-only',renderers=['opengl'])
            self.assertEqual(play(None),([],['opengl'],[]))
            with self.assertRaisesRegex(ValueError,'renderer'):play('d3d11')

    def test_unattended_play_is_finite_and_owner_play_stays_unbounded(self):
        # Explicit UI, native-process and admitted-image doubles. Exercise the
        # real persisted state/profile/session handoff, without launching apps.
        for target in ('xmb','test-title'):
            for unattended in (False,True):
                with self.subTest(target=target,unattended=unattended),tempfile.TemporaryDirectory() as folder:
                    root=Path(folder);source=root/'source-nand';module=source/'flash0/vsh/module/vshmain.prx'
                    module.parent.mkdir(parents=True);module.write_bytes(b'explicit VSH input double')
                    registry=source/'flash1/registry';registry.mkdir(parents=True)
                    for name in ('system.ireg','system.dreg'):(registry/name).write_bytes(b'explicit registry double')
                    image=module if target=='xmb' else root/'owned.iso'
                    if target!='xmb':image.write_bytes(b'explicit ISO input double')
                    args=self.args(folder,target=target,image=image,nand=source if target=='xmb' else None,unattended=unattended)
                    progress=args.profile/'memstick/PSP/SAVEDATA/progress.bin';progress.parent.mkdir(parents=True);progress.write_bytes(b'preserve progress')
                    def ui(argv,**kwargs):
                        for name in ('LNG_SCRIPT','LNG_TEST_HIDDEN','LNG_SMOKE_FRAMES',
                                     'LNG_FORCE_USABLE_BOUNDS','LNG_FORCE_SCALE','LNG_NAV_ALWAYS'):
                            if unattended:self.assertIn(name,kwargs['env'])
                            else:self.assertFalse(name in kwargs['env'],name)
                        text=result_text(target,action=0).replace(launcher.hx('owned \u03a9.iso'),launcher.hx(str(image)))
                        text=text.replace(launcher.hx('private/Memory Stick'),launcher.hx(str(args.profile/'memstick'))).replace(launcher.hx('private/nand'),launcher.hx(str(source)))
                        Path(argv[2]).write_text(text,encoding='utf-8');return SimpleNamespace(returncode=0)
                    expected=(launcher.digest(image),image.stat().st_size,'explicit admitted-input double')
                    with mock.patch.dict(os.environ,{'LNG_SCRIPT':'explicit UI driver double','LNG_TEST_HIDDEN':'1','LNG_SMOKE_FRAMES':'2','LNG_FORCE_USABLE_BOUNDS':'0,0,1024,768','LNG_FORCE_SCALE':'2','LNG_NAV_ALWAYS':'1','SDL_AUDIODRIVER':'inherited-override'}),mock.patch.dict(ADMISSIONS,{target:expected}),mock.patch.object(launcher,'run_menu',side_effect=ui),mock.patch.object(launcher.subprocess,'check_output',return_value='{"cpuPolicy":"aot-with-residual"}'),mock.patch.object(launcher.subprocess,'Popen',return_value=SimpleNamespace(pid=1234)) as native:
                        result=launcher.run(args)
                    self.assertTrue(result['launched']);native.assert_called_once()
                    session_path=Path(result['session']);session=json.loads(session_path.read_text())
                    self.assertEqual((session['wall_seconds'],session['guest_seconds']),(0,0))
                    look=image.stat();self.assertEqual(session.get('image_record'),None if target=='xmb' else dict(size=str(look.st_size),mtime_ns=str(look.st_mtime_ns)))
                    self.assertEqual(session['boot_target'],'vsh' if target=='xmb' else 'image')
                    self.assertEqual(session_path.parent.parent,args.profile/'Launches')
                    if unattended:
                        self.assertEqual(native.call_args.kwargs['env']['PSPLLR_UNATTENDED'],'1')
                        self.assertEqual(native.call_args.kwargs['env']['SDL_AUDIODRIVER'],'dummy')
                    else:
                        for name in ('LNG_SCRIPT','LNG_TEST_HIDDEN','LNG_SMOKE_FRAMES',
                                     'LNG_FORCE_USABLE_BOUNDS','LNG_FORCE_SCALE','LNG_NAV_ALWAYS'):
                            self.assertFalse(name in native.call_args.kwargs['env'],name)
                        self.assertNotIn('PSPLLR_UNATTENDED',native.call_args.kwargs['env'])
                        self.assertNotIn('SDL_AUDIODRIVER',native.call_args.kwargs['env'])
                    saved=json.loads((args.profile/'launcher-state.json').read_text())
                    self.assertTrue(saved['audio_enabled']);self.assertEqual(saved['volume'],73)
                    self.assertEqual(progress.read_bytes(),b'preserve progress')
                    if target!='xmb':  # the menu above answered with an existing NAND folder; a game takes nothing from it
                        self.assertEqual((Path(session['nand']).name,list(Path(session['nand']).iterdir())),('flash',[]));self.assertFalse((args.profile/'nand').exists())
                        with self.assertRaisesRegex(ValueError,'only its disc image'):launcher.run(self.args(folder,image=image,nand=source))
                    self.assertEqual(module.read_bytes(),b'explicit VSH input double')

    def test_catalog_fresh_fit_defaults_and_mod_owned_choices(self):
        text=launcher.catalog_text('test-title',state())
        self.assertIn(launcher.hx('psp.rendering.supersampling'),text)
        self.assertTrue(all(not row['enabled_by_default'] for row in catalog('test-title')['features']
                            if row['id'] not in ('psp.diagnostics.recording','test.widescreen')))
        self.assertIn(launcher.hx('Fit to screen'),text)
        self.assertNotIn(launcher.hx('test.widescreen'),launcher.catalog_text('xmb',state()))
        self.assertIn('cover '+launcher.hx('assets/img/boxart.jpg'),launcher.catalog_text('test-title',state(),'assets/img/boxart.jpg'))
        with self.assertRaises(ValueError):launcher.catalog_text('xmb',state(),'assets/img/boxart.jpg')
        resolved=resolve_selection('test-title')
        self.assertEqual((resolved['resizable'],resolved['widescreen'],resolved['internal_resolution'],resolved['supersampling']),(True,True,1,1))
        self.assertEqual(resolved['aspect'],'adaptive')
        wide_line=next(x for x in text.splitlines() if x.startswith('feature '+launcher.hx('test.widescreen')+' '))
        self.assertTrue(wide_line.endswith(' 1'))
        self.assertNotIn(launcher.hx('psp.presentation.resizable'),text)

    def test_saved_widescreen_off_and_aspect_survive_ui_roundtrip(self):
        target='test-title';identity='test.widescreen'
        for enabled in (False,True):
            for aspect in ('adaptive','16:9','21:9','32:9'):
                with self.subTest(enabled=enabled,aspect=aspect),tempfile.TemporaryDirectory() as folder:
                    selected={identity:dict(enabled=enabled,options=dict(aspect=aspect))}
                    value=state();value['mods']=copy.deepcopy(selected)
                    line=next(x for x in launcher.catalog_text(target,value).splitlines() if x.startswith('feature '+launcher.hx(identity)+' '))
                    self.assertTrue(line.endswith(' '+str(int(enabled))))
                    path=Path(folder)/'result';path.write_text(result_text(target,mods=selected),encoding='utf-8')
                    returned=launcher.read_result(path,target)
                    self.assertEqual(returned['mods'][identity],selected[identity])
                    self.assertEqual(value['mods'],selected)

    def test_real_typed_choices_roundtrip_and_missing_rows_reject(self):
        selected={'test.widescreen':{'enabled':True,'options':{'aspect':'32:9'}},
                  'psp.rendering.internal-resolution':{'enabled':False,'options':{'scale':4}}}
        with tempfile.TemporaryDirectory() as folder:
            path=Path(folder)/'result';text=result_text('test-title',mods=selected);path.write_text(text,encoding='utf-8')
            parsed=launcher.read_result(path,'test-title')
            self.assertEqual(parsed['mods']['psp.rendering.internal-resolution']['options']['scale'],4)
            resolved=resolve_selection('test-title',parsed['mods'],input=parsed['input'])
            self.assertEqual((resolved['resizable'],resolved['aspect'],resolved['internal_resolution']),(True,'32:9',1))
            for bad in (text.replace('audio 1 73','audio 1 73\naudio 0 0'),
                        '\n'.join(x for x in text.splitlines() if not x.startswith('option '))+'\n',
                        text.replace('input 2 2','input 2 4')):
                path.write_text(bad,encoding='utf-8')
                with self.assertRaises(ValueError):launcher.read_result(path,'test-title')

    def test_quit_persists_choices_without_native_launch_driver_double(self):
        # Explicit UI-process double: proves host persistence, not rendering/input.
        with tempfile.TemporaryDirectory() as folder:
            profile=Path(folder)/'profile'
            args=SimpleNamespace(profile=profile,target='test-title',local_inputs=None,nand=None,image=None,launcher=Path(folder)/'UI.exe',runtime=Path(folder)/'PSPLLR.exe')
            selected={'test.widescreen':{'enabled':True,'options':{'aspect':'32:9'}},
                      'psp.rendering.internal-resolution':{'enabled':False,'options':{'scale':4}}}
            calls=0
            def ui(argv,**kw):
                nonlocal calls
                catalog_input=Path(argv[1]).read_text(encoding='utf-8')
                if calls:
                    self.assertIn('feature '+launcher.hx('test.widescreen')+' '+launcher.hx('Widescreen'),catalog_input)
                    self.assertIn(' '+launcher.hx('32:9')+' '+launcher.hx('adaptive'),catalog_input)
                    self.assertIn(' '+launcher.hx('4')+' '+launcher.hx('2'),catalog_input)
                else:
                    self.assertIn(' '+launcher.hx('adaptive')+' '+launcher.hx('adaptive'),catalog_input)
                calls+=1
                Path(argv[2]).write_text(result_text(args.target,mods=selected),encoding='utf-8');return SimpleNamespace(returncode=0)
            with mock.patch.object(launcher,'run_menu',side_effect=ui),mock.patch.object(launcher.subprocess,'Popen') as native:
                self.assertFalse(launcher.run(args)['launched']);self.assertFalse(launcher.run(args)['launched']);native.assert_not_called()
            saved=json.loads((profile/'launcher-state.json').read_bytes());self.assertEqual(saved['volume'],73);self.assertEqual(saved['input']['gamepad_index'],2)
            self.assertEqual(saved['mods']['test.widescreen'],selected['test.widescreen'])
            self.assertEqual(saved['mods']['psp.rendering.internal-resolution'],selected['psp.rendering.internal-resolution'])
            self.assertFalse((profile/'nand').exists());self.assertFalse((profile/'memstick').exists())

    def test_saved_profile_accepts_new_default_ssaa_row(self):
        # Temporary provider availability only: no release flag or native/UI
        # execution. Old saved JSON is consumed by the real launcher loader.
        import pspllr_mods
        with tempfile.TemporaryDirectory() as folder:
            args=self.args(folder);path=args.profile/'launcher-state.json'
            selected={'psp.presentation.resizable':{'enabled':True,'options':{}},
                      'test.widescreen':{'enabled':True,'options':{'aspect':'32:9'}},
                      'psp.rendering.internal-resolution':{'enabled':False,'options':{'scale':4}}}
            prior=None
            def ui(argv,**kwargs):
                text=Path(argv[1]).read_text(encoding='utf-8')
                if pspllr_mods.SUPER_SAMPLING_AVAILABLE:
                    self.assertEqual(json.loads(path.read_text()),prior)
                    feature=next(x for x in catalog(args.target)['features'] if x['id']=='psp.rendering.supersampling')
                    row='feature '+' '.join([launcher.hx(feature['id']),launcher.hx(feature['title']),launcher.hx(feature['description']),'0'])
                    self.assertIn(row+'\n',text)
                    self.assertIn('option '+' '.join(launcher.hx(x) for x in (feature['id'],'scale','Scale','2','2'))+'\n',text)
                Path(argv[2]).write_text(result_text(args.target,mods=selected),encoding='utf-8')
                return SimpleNamespace(returncode=0)
            with mock.patch.object(launcher,'run_menu',side_effect=ui),mock.patch.object(launcher.subprocess,'Popen') as native:
                with mock.patch.object(pspllr_mods,'SUPER_SAMPLING_AVAILABLE',False):
                    self.assertFalse(launcher.run(args)['launched'])
                    prior=json.loads(path.read_text());self.assertEqual(len(prior['mods']),3)
                with mock.patch.object(pspllr_mods,'SUPER_SAMPLING_AVAILABLE',True):
                    self.assertFalse(launcher.run(args)['launched'])
                    saved=json.loads(path.read_text());self.assertEqual(len(saved['mods']),4)
                    for identity,item in prior['mods'].items():self.assertEqual(saved['mods'][identity],item)
                    self.assertEqual(saved['mods']['psp.rendering.supersampling'],{'enabled':False,'options':{'scale':2}})
                    self.assertEqual(resolve_selection(args.target,saved['mods'])['supersampling'],1)
                    for bad in ('unknown-feature','unknown-option','invalid-option'):
                        value=copy.deepcopy(saved)
                        if bad=='unknown-feature':value['mods']['unknown-feature']={'enabled':False,'options':{}}
                        elif bad=='unknown-option':value['mods']['psp.rendering.supersampling']['options']['unknown-option']=2
                        else:value['mods']['psp.rendering.supersampling']['options']['scale']=4
                        with self.subTest(bad=bad),self.assertRaises(ValueError):launcher.catalog_text(args.target,value)
                native.assert_not_called()

    def test_saves_in_a_folder_an_older_menu_was_set_to_are_copied_once(self):
        from pspllr_saves_test import sfo
        with tempfile.TemporaryDirectory() as folder:
            args=self.args(folder);args.profile.mkdir();old=Path(folder)/'stick';made=old/'PSP/SAVEDATA/TEST00001A';made.mkdir(parents=True)
            (made/'PARAM.SFO').write_bytes(sfo(CATEGORY='MS',SAVEDATA_DIRECTORY='TEST00001A'));(made/'DATA.BIN').write_bytes(b'progress')
            saved=state();saved.update(memstick=str(old),nand_source=str(Path(folder)/'firmware'));rows=[]
            (args.profile/'launcher-state.json').write_text(json.dumps(dict(schema='pspllr.launcher-state.v1',target=args.target,**saved)),encoding='utf-8')
            def ui(argv,answer,**kwargs):
                rows.append(answer('saves','',None)[0]);text=Path(argv[1]).read_text(encoding='utf-8')
                self.assertIn(launcher.hx(str(args.profile/'memstick')),text);self.assertNotIn(launcher.hx(str(Path(folder)/'firmware')),text)
                Path(argv[2]).write_text(result_text(args.target),encoding='utf-8');return SimpleNamespace(returncode=0)
            with mock.patch.object(launcher,'run_menu',side_effect=ui):launcher.run(args);launcher.run(args)
            self.assertEqual(rows,[f'1 save\nImported TEST00001A. Copied from {old}, which stays as it is.','1 save\n'])
            self.assertEqual((args.profile/'memstick/PSP/SAVEDATA/TEST00001A/DATA.BIN').read_bytes(),b'progress');self.assertTrue((made/'DATA.BIN').is_file())
    def test_saved_resize_retirement_and_sdl_device_survive_quit(self):
        selected={'psp.presentation.resizable':{'enabled':False,'options':{}},
                  'test.widescreen':{'enabled':True,'options':{'aspect':'32:9'}},
                  'psp.rendering.internal-resolution':{'enabled':False,'options':{'scale':4}}}
        device=dict(source='sdl',gamepad_index=2,controller_guid='0123456789abcdef'*2,
                    controller_path='\\\\?\\hid#dualsense-\u03a9',controller_name='DualSense Wireless Controller')
        with tempfile.TemporaryDirectory() as folder:
            args=self.args(folder);args.profile.mkdir();saved=state();saved.update(mods=selected,input=device)
            (args.profile/'launcher-state.json').write_text(json.dumps(dict(schema='pspllr.launcher-state.v1',target=args.target,**saved)),encoding='utf-8')
            def ui(argv,**kwargs):
                text=Path(argv[1]).read_text(encoding='utf-8');self.assertNotIn(launcher.hx('psp.presentation.resizable'),text)
                self.assertIn(launcher.hx(device['controller_path']),text)
                answer=result_text(args.target,mods=selected).replace('input 2 2','input 4 2\ncontroller '+' '.join(launcher.hx(device[k]) for k in ('controller_guid','controller_path','controller_name')))
                Path(argv[2]).write_text(answer,encoding='utf-8');return SimpleNamespace(returncode=0)
            with mock.patch.object(launcher,'run_menu',side_effect=ui),mock.patch.object(launcher.subprocess,'Popen') as native:
                self.assertFalse(launcher.run(args)['launched']);self.assertFalse(launcher.run(args)['launched']);native.assert_not_called()
            after=json.loads((args.profile/'launcher-state.json').read_text());self.assertEqual(after['input'],device)
            self.assertNotIn('psp.presentation.resizable',after['mods'])
            for k in ('test.widescreen','psp.rendering.internal-resolution'):self.assertEqual(after['mods'][k],selected[k])

    def test_settings_and_profile_boundaries(self):
        text='; owner comment\n[Graphics]\nInternalResolution=4\n[Sound]\nEnable=False\nGameVolume=17\n'
        changed=launcher.ini_value(text,'Sound','GameVolume','73')
        self.assertIn('; owner comment\n[Graphics]\nInternalResolution=4',changed)
        self.assertIn('Enable=False',changed);self.assertIn('GameVolume=73',changed)
        with self.assertRaises(ValueError):launcher.private_path(launcher.REPO/'UserData')
        with self.assertRaises(ValueError):launcher.hx('bad\0path')

    def test_portable_package_profile_is_allowed_but_git_checkout_is_not(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)
            with mock.patch.object(launcher,'REPO',root):
                self.assertEqual(launcher.private_path(root/'UserData'),root/'UserData')
                (root/'.git').write_text('gitdir: elsewhere\n')
                with self.assertRaisesRegex(ValueError,'outside Git'):
                    launcher.private_path(root/'UserData')

    def test_exact_shared_source_constructor_preserves_other_profiles(self):
        value=os.environ.get('PSPLLR_TEST_UI_SOURCE')
        if not value:self.skipTest('set PSPLLR_TEST_UI_SOURCE to the pinned shared checkout')
        source=Path(value)
        if not (source/'.git').exists():self.skipTest('set PSPLLR_TEST_UI_SOURCE to the pinned shared checkout')
        archive=subprocess.check_output(['C:/Program Files/Git/mingw64/bin/git.exe','-C',str(source),'archive','--format=zip',launcher.REVISION])
        with zipfile.ZipFile(io.BytesIO(archive)) as z:files={x.filename:z.read(x) for x in z.infolist() if not x.is_dir()}
        output=files
        self.assertIn(b'kSystemProfilePsp',output['src/consoles/psp/psp_profile.h'])
        self.assertIn(b'recomp_launcher_set_host_controls',output['src/recomp_launcher.h'])
        self.assertIn(b'SDL_GameControllerPath',output['src/common/backends/imgui/launcher_host_input.inc'])
        backend=output['src/common/backends/imgui/launcher_imgui.cpp'].decode()
        self.assertTrue('const bool can_install = !is_ps2_host(m) && mods->install_archive;' in backend)
        self.assertEqual(backend.count('if (can_install && ImGui::Button(install_label))'),2)
        self.assertNotIn('##desk_icon',backend)
        debug=output['src/common/launcher_debug.c'].decode()
        self.assertIn('e.key.windowID',debug);self.assertIn('e.text.windowID',debug)
        with tempfile.TemporaryDirectory(prefix='pspllr-ui-source-control-') as folder:
            prepared=Path(folder)/'prepared'
            record=launcher.prepare(source,prepared,'C:/Program Files/Git/mingw64/bin/git.exe')
            self.assertEqual(launcher.verify(prepared),record)
            expected={name:data for name,data in output.items() if not name.startswith('test_data/')}
            self.assertEqual(set(record['files']),set(expected))
            self.assertFalse((prepared/'test_data').exists())
            for name,data in expected.items():self.assertEqual((prepared/name).read_bytes(),data,name)
            # Optionally bind the previously built private source. This is a
            # source identity check, not another UI build or launch.
            prior=Path(os.environ.get('PSPLLR_TEST_UI_PREPARED',''))/'pspllr-ui.json'
            if prior.is_file():
                old=json.loads(prior.read_text())['files']
                compiled=lambda name:name.startswith('assets/') or Path(name).suffix.lower() in ('.c','.cpp','.h','.inc')
                old_code={name:sha for name,sha in old.items() if compiled(name)}
                new_code={name:sha for name,sha in record['files'].items() if compiled(name)}
                self.assertEqual(new_code,old_code)
            changed=prepared/'src/consoles/psp/psp_profile.h'
            changed.write_bytes(changed.read_bytes()+b'\n// changed-source rejection control\n')
            with self.assertRaisesRegex(ValueError,'Changed prepared UI file'):launcher.verify(prepared)

            # Authored JPEG-marker/provenance fixture: this tests transport and
            # identity, not image decoding or the root-owned real cover artwork.
            art=Path(folder)/'title-assets';art.mkdir();image=art/'boxart.jpg'
            image.write_bytes(b'\xff\xd8explicit cover transport fixture\xff\xd9')
            (art/'README.md').write_text('Authored transport fixture notice\n',encoding='utf-8')
            covered=Path(folder)/'prepared-cover'
            record=launcher.prepare(source,covered,'C:/Program Files/Git/mingw64/bin/git.exe',image)
            self.assertEqual((covered/'assets/consoles/psp/img/boxart.jpg').read_bytes(),image.read_bytes())
            self.assertEqual((covered/'assets/consoles/psp/img/BOXART-NOTICE.md').read_bytes(),(art/'README.md').read_bytes())
            self.assertEqual(launcher.verify(covered),record)
            (covered/'assets/consoles/psp/img/boxart.jpg').write_bytes(b'changed cover')
            with self.assertRaisesRegex(ValueError,'Changed prepared UI file'):launcher.verify(covered)

    def test_sound_enable_transport_preserves_volume(self):
        # Actual result parser boundary, not an assertion that a UI click ran.
        with tempfile.TemporaryDirectory() as folder:
            path=Path(folder)/'result'
            for enabled in (0,1):
                path.write_text(result_text('test-title').replace('audio 1 73',f'audio {enabled} 17'),encoding='utf-8')
                value=launcher.read_result(path,'test-title')
                self.assertIs(value['audio_enabled'],bool(enabled));self.assertEqual(value['volume'],17)

    def test_stage_supplement_uses_exact_source_and_keeps_userdata_outside_host(self):
        # Tiny runtime/SDK/notice doubles, not a built or delivered package.
        # Source copying and the existing package identity update are real.
        for target in ('xmb','test-title'):
            with self.subTest(target=target),tempfile.TemporaryDirectory() as folder:
                root=Path(folder);prepared=root/'prepared';build=root/'ui-build';package=root/'native-stage'
                prepared.mkdir();build.mkdir();(package/'Source').mkdir(parents=True)
                (package/'PSPLLR.exe').write_bytes(b'explicit native binary double')
                identity=package/'Source/build-identity.json';identity.write_text('{"native":"preserve identity"}')
                names={'src/owned.h':b'// explicit source double\n','assets/owned.txt':b'owned asset double'}
                for name,data in names.items():
                    path=prepared/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)
                record=dict(schema='pspllr.shared-ui.v1',revision=launcher.REVISION,adapter='pspllr-psp-v1',
                            files={name:launcher.digest(prepared/name) for name in names},
                            hash_provider=dict(revision=launcher.HASH_REVISION,
                                files={name:launcher.digest(launcher.HASH_ROOT/name) for name in launcher.HASH_FILES}),
                            image_provider=dict(revision=launcher.IMAGE_REVISION,
                                files={name:launcher.digest(launcher.IMAGE_ROOT/name) for name in launcher.IMAGE_FILES}),
                            host_files={name:launcher.digest(launcher.HERE/name) for name in launcher.HOST_INPUTS})
                manifest=prepared/'pspllr-ui.json';manifest.write_text(json.dumps(record))
                for name in ('pspllr_launcher.exe','SDL2.dll','libwinpthread-1.dll','SDL2-LICENSE.txt','PSPLLR-LAUNCHER-NOTICE.md','assets/owned.txt',
                             'third_party/mingw/libwinpthread/COPYING','third_party/mingw/winpthreads/COPYING',
                             'third_party/mingw/gcc-libs/COPYING.RUNTIME','third_party/mingw/gcc-libs/COPYING3','third_party/mingw/gcc-libs/COPYING.LIB','third_party/mingw/gcc-libs/README'):
                    path=build/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(b'explicit runtime/notice double')
                built_manifest=build/'third_party/recomp-ui/pspllr-ui.json';built_manifest.parent.mkdir(parents=True);built_manifest.write_bytes(manifest.read_bytes())
                before=identity.read_bytes();built_manifest.write_bytes(b'mismatched build manifest')
                with self.assertRaisesRegex(ValueError,'manifest differ'):launcher.stage(build,prepared,package,target,fixture_title(target=target))
                self.assertFalse((package/'Launcher').exists());self.assertEqual(identity.read_bytes(),before)
                self.assertFalse((package/'Source/Build.cmd').exists())
                built_manifest.write_bytes(manifest.read_bytes())
                result=launcher.stage(build,prepared,package,target,fixture_title(target=target))
                self.assertEqual(result['status'],'staged-sdk-source-pins-missing')
                self.assertIn('--nand' if target=='xmb' else '--image',result['command'])
                self.assertFalse((package/'UserData').exists())
                self.assertFalse((package/'UserData').is_relative_to(package/'Source/launcher'))
                saved=json.loads(identity.read_text());self.assertEqual(saved['native'],'preserve identity')
                self.assertEqual(saved['launcher']['external_sdk_source_status'],'MISSING_CORRESPONDING_SOURCE_PINS')
                self.assertEqual((package/'Launcher/libwinpthread-1.dll').read_bytes(),b'explicit runtime/notice double')
                for name,sha in record['host_files'].items():self.assertEqual(launcher.digest(package/'Source/launcher/tools/pspref'/name),sha)
                for name,sha in record['hash_provider']['files'].items():
                    self.assertEqual(launcher.digest(package/'Source/launcher/external/recomp-mod-core'/name),sha)
                for name,sha in record['image_provider']['files'].items():
                    self.assertEqual(launcher.digest(package/'Source/launcher/external/recomp-image-core'/name),sha)
                self.assertEqual(launcher.digest(package/'Source/Build.cmd'),
                                 '9d7881829a75f2c151c9e6812fabd7f3df6302ffec5d6ce36f3a0ac1b0e09bb9')
                with self.assertRaisesRegex(ValueError,'already has a launcher'):launcher.stage(build,prepared,package,target,fixture_title(target=target))

    def test_hash_source_identity_rejects_incomplete_or_changed_dependency(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);prepared=root/'prepared';provider=root/'hash';prepared.mkdir()
            for name in launcher.HASH_FILES:
                path=provider/name;path.parent.mkdir(parents=True,exist_ok=True)
                path.write_bytes(('explicit source double: '+name).encode())
            record=dict(schema='pspllr.shared-ui.v1',revision=launcher.REVISION,
                        adapter='pspllr-psp-v1',files={})
            manifest=prepared/'pspllr-ui.json';manifest.write_text(json.dumps(record))
            record['image_provider']=dict(revision=launcher.IMAGE_REVISION,
                files={name:launcher.digest(launcher.IMAGE_ROOT/name) for name in launcher.IMAGE_FILES})
            with mock.patch.object(launcher,'HASH_ROOT',provider):
                with self.assertRaisesRegex(ValueError,'Incomplete portable hash'):launcher.verify(prepared)
                record['hash_provider']=dict(revision=launcher.HASH_REVISION,
                    files={name:launcher.digest(provider/name) for name in launcher.HASH_FILES})
                manifest.write_text(json.dumps(record))
                self.assertEqual(launcher.verify(prepared),record)
                (provider/'include/recomp_mod/sha256.h').write_bytes(b'changed dependency')
                with self.assertRaisesRegex(ValueError,'Changed portable hash source'):launcher.verify(prepared)

    def test_image_source_identity_rejects_incomplete_or_changed_dependency(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);prepared=root/'prepared';provider=root/'image';prepared.mkdir()
            for name in launcher.IMAGE_FILES:
                path=provider/name;path.parent.mkdir(parents=True,exist_ok=True)
                path.write_bytes(('explicit source double: '+name).encode())
            record=dict(schema='pspllr.shared-ui.v1',revision=launcher.REVISION,adapter='pspllr-psp-v1',files={},
                        hash_provider=dict(revision=launcher.HASH_REVISION,
                            files={name:launcher.digest(launcher.HASH_ROOT/name) for name in launcher.HASH_FILES}))
            manifest=prepared/'pspllr-ui.json';manifest.write_text(json.dumps(record))
            with mock.patch.object(launcher,'IMAGE_ROOT',provider):
                with self.assertRaisesRegex(ValueError,'Incomplete image core'):launcher.verify(prepared)
                record['image_provider']=dict(revision=launcher.IMAGE_REVISION,
                    files={name:launcher.digest(provider/name) for name in launcher.IMAGE_FILES})
                manifest.write_text(json.dumps(record))
                self.assertEqual(launcher.verify(prepared),record)
                (provider/'python/recomp_image/compressed_iso.py').write_bytes(b'changed dependency')
                with self.assertRaisesRegex(ValueError,'Changed image core source'):launcher.verify(prepared)


if __name__=='__main__':unittest.main()
