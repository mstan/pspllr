# SPDX-License-Identifier: GPL-3.0-only
"""Compile the actual native entry/parser; only its adopted-host call is a spy."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX
from pspllr_entry import CPP, apply, validate_report
from pspllr_mods import apply as apply_mods, resolve_selection as _resolve_selection
from psp_launcher.title_fixture import load as fixture_title

def resolve_selection(target,*args,**kwargs):
    return _resolve_selection(target,*args,descriptor=fixture_title(target=target),**kwargs)
from xmb_build import executable_name


class EntryMetadataTests(unittest.TestCase):
    def test_owned_entry_never_selects_donor_desktop(self):
        overlay = dict(runtime=dict(owned_entry='pspllr-session-v1'))
        self.assertEqual(executable_name('headless', overlay), 'PSPLLR.exe')
        with self.assertRaises(ValueError):
            executable_name('desktop', overlay)
        self.assertEqual(executable_name('headless', {}), 'PPSSPPHeadless.exe')
        self.assertEqual(executable_name('desktop', None), 'PPSSPPWindows64.exe')

    def test_partial_or_foreign_domain_reports_reject(self):
        good = dict(schema='pspllr.entry-report.v1', owner='PSPLLR', entry='pspllr-session-v1',
            domain='adopted-single-domain-v1', services='native-adopted', hleOptOutAvailable=False,
            presentation='headless-no-application-navigation', status='completed', exitCode=0)
        self.assertEqual(validate_report(good, 0), good)
        for key, value in [('status', 'started'), ('domain', 'second-kernel'), ('exitCode', 1),
                           ('hleOptOutAvailable', True), ('owner', 'PPSSPP')]:
            bad = dict(good, **{key: value})
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate_report(bad, 0)


class CompiledEntryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        donor_path = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        if not donor_path:
            raise unittest.SkipTest('Set PSPLLR_ENTRY_DONOR_ROOT to the pinned donor checkout')
        donor = Path(donor_path).resolve(strict=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='pspllr-entry-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        cls.exe = cls.folder/'entry.exe'
        source = cls.folder/'entry.cpp'
        header = apply_mods({}, Path(__file__).resolve().parents[2],
                            target='test-title', widescreen_supported=True,
                            diagnostic_recording_supported=True)['Core/PspllrMods.h']
        (cls.folder/'Core').mkdir()
        (cls.folder/'Core/PspllrMods.h').write_bytes(header)
        frozen = Path(os.environ['PSPLLR_POLICY_DONOR_ROOT'])/'headless/Headless.cpp'
        transformed = apply({'headless/Headless.cpp': frozen.read_bytes()})['headless/Headless.cpp'].decode()
        start = transformed.index('// PSPLLR fixes execution admission')
        last = 'g_Config.iCpuCore = (int)CPUCore::INTERPRETER;'
        end = transformed.index(last, start) + len(last)
        # Execute the real transformed post-INI block with hostile preexisting
        # selectors. The spy checks its behavior, not a duplicated policy body.
        configuration = transformed[start:end]
        # Actual gason parser and entry C++; explicit lifecycle spy starts no CPU,
        # renderer, kernel or audio and reveals exactly when admission succeeded.
        source.write_text('#include <cstdio>\n#include <cstdlib>\n#include <cstring>\n'
            '#include <string>\n#include <vector>\n#include "Core/PspllrMods.h"\n#define PPSSPP_PLATFORM(x) 0\n'
            'namespace PspllrCpuPolicy { const char *const name="aot-with-residual"; }\n'
            'enum class CPUCore { INTERPRETER=3 };\n'
            'struct Config { bool bFuncReplacements=true,bVertexDecoderJit=true; '
            'int iCpuCore=99,iDisableHLE=73,iForceEnableHLE=97,iInternalResolution=1; } g_Config;\n'
            'static int PspllrAdoptedHostMain(int argc,const char *argv[]) {\n'
            +configuration+'\n'
            'if (g_Config.bFuncReplacements || g_Config.bVertexDecoderJit || '
            'g_Config.iCpuCore!=3 || g_Config.iDisableHLE || g_Config.iForceEnableHLE) return 71;\n'
            'std::puts("adopted-host-entered");\n'
            'std::printf("internal=%d wide=%d input=%s\\n",g_Config.iInternalResolution,PspllrMods::Get().widescreen,PspllrMods::InputName(PspllrMods::Get().inputSource));\n'
            'const auto canonical=PspllrMods::GetConfigJSON(); PspllrMods::Selection roundtrip;\n'
            'if(!PspllrMods::Parse(canonical,roundtrip)||!roundtrip.resizable) return 78;\n'
            'if(roundtrip.inputSource==PspllrMods::InputSource::SDL && (roundtrip.controllerGuid!=PspllrMods::Get().controllerGuid||roundtrip.controllerPath!=PspllrMods::Get().controllerPath)) return 79;\n'
            'std::printf("mods-json=%s\\n",canonical.c_str());\n'
            'std::printf("diagnostic-auto=%s replay=%s record=%s off=%s\\n",PspllrMods::DiagnosticMode("auto").c_str(),PspllrMods::DiagnosticMode("replay").c_str(),PspllrMods::DiagnosticMode("record").c_str(),PspllrMods::DiagnosticMode("off").c_str());\n'
            'PspllrMods::BeginFrame(3840,1080); auto view=PspllrMods::FrameView();\n'
            'if(std::abs(PspllrMods::SceneAspect()-480.0/272.0)>1e-9) return 74;\n'
            'if(PspllrMods::MarkWideScene()!=PspllrMods::Get().widescreen) return 75;\n'
            'if(PspllrMods::Get().widescreen && std::abs(PspllrMods::SceneAspect()-view.aspect)>1e-9) return 76;\n'
            'if(PspllrMods::SetSceneAspect(9.0)) return 77;\n'
            'std::printf("frame-aspect=%.9f\\n",view.aspect);\n'
            'PspllrMods::SetDrawableSize(270,960);\n'
            'if(PspllrMods::FrameView().width!=3840 || PspllrMods::Snapshot().width!=270) return 72;\n'
            'PspllrMods::BeginFrame(0,0); if(PspllrMods::FrameView().valid || PspllrMods::MarkWideScene()) return 73;\n'
            'for(int i=0;i<argc;++i) std::puts(argv[i]); return 0; }\n'+CPP, encoding='utf-8')
        result = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc', '/Od',
            '/I'+str(donor), str(source), str(donor/'ext/gason/gason.cpp'),
            '/Fe:'+str(cls.exe), '/link', '/INCREMENTAL:NO'], cwd=cls.folder,
            capture_output=True, text=True,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if result.returncode:
            raise AssertionError(result.stdout+result.stderr)

    def test_widescreen_rejects_without_compiled_title_hooks(self):
        folder = self.folder/'without-title'
        (folder/'Core').mkdir(parents=True)
        (folder/'Core/PspllrMods.h').write_bytes(apply_mods({}, folder,
            target='test-title')['Core/PspllrMods.h'])
        selected = resolve_selection('test-title', {
            'mhx.enhancement.widescreen': {'enabled': True}})
        selected['diagnostic_recording']=False
        native = resolve_selection('test-title')
        unsupported_recording = dict(native)
        native.pop('diagnostic_recording')
        source = folder/'admission.cpp'
        source.write_text('#include <cassert>\n#include "Core/PspllrMods.h"\n'
            'int main() { PspllrMods::Selection out;\n'
            'assert(PspllrMods::Parse(R"json('+json.dumps(native)+')json",out));\n'
            'assert(!PspllrMods::Parse(R"json('+json.dumps(unsupported_recording)+')json",out));\n'
            'assert(!PspllrMods::Parse(R"json('+json.dumps(selected)+')json",out)); }\n', encoding='utf-8')
        donor = Path(os.environ['PSPLLR_ENTRY_DONOR_ROOT'])
        exe = folder/'admission.exe'
        result = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc',
            '/I'+str(folder), '/I'+str(donor), str(source), str(donor/'ext/gason/gason.cpp'),
            '/Fe:'+str(exe), '/link', '/INCREMENTAL:NO'], cwd=folder,
            capture_output=True, text=True,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        result = subprocess.run([str(exe)], capture_output=True, text=True,
                                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def probe(self, args):
        return subprocess.run([str(self.exe), *args], capture_output=True, text=True,
            cwd=self.folder, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))

    def session(self):
        image = self.folder/'owned game.iso'
        image.write_bytes(b'isolated lifecycle-spy fixture; not a disc or game')
        config = self.folder/'config.ini'
        config.write_bytes(b'[General]\nDisableHLEFlags=73\nForceEnableHLEFlags=97\n')
        return dict(schema='pspllr.session.v1', cpu_policy='aot-with-residual',
            image=str(image), config=str(config), memstick='G:/isolated/memstick',
            nand='G:/isolated/nand', cpu_report=str(self.folder/'cpu.json'),
            entry_report=str(self.folder/'entry.json'), graphics='d3d11',
            debugger_port=29119, wall_seconds=90, guest_seconds=111,
            press='3:0x2000:0.15', screenshots='2:G:/isolated/screen.png')

    def run_session(self, data):
        path = self.folder/'session.json'
        path.write_text(data if isinstance(data, str) else json.dumps(data), encoding='utf-8')
        return self.probe(['--session', str(path)])

    def test_describe_is_owned_and_enters_no_adopted_lifecycle(self):
        result = self.probe(['--describe'])
        self.assertEqual(result.returncode, 0, result.stderr)
        description = json.loads(result.stdout)
        self.assertEqual(description['owner'], 'PSPLLR')
        self.assertFalse(description['hleOptOutAvailable'])
        for args in [[], ['--vsh'], ['--cpu=jit'], ['--describe', '--vsh']]:
            result = self.probe(args)
            self.assertEqual(result.returncode, 2)
            self.assertNotIn('adopted-host-entered', result.stdout)

    def test_session_selects_one_fixed_native_domain_and_records_completion(self):
        result = self.run_session(self.session())
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count('adopted-host-entered'), 1)
        self.assertIn('--cpu=interpreter', result.stdout)
        self.assertIn('--memstick=G:/isolated/memstick', result.stdout)
        self.assertIn('--press=3:0x2000:0.15', result.stdout)
        report = json.loads((self.folder/'entry.json').read_bytes())
        validate_report(report, 0)

    def test_long_existing_input_script_keeps_session_and_path_bounds(self):
        value = self.session()
        value['press'] = '3:0x20:0.1,' * 900
        self.assertGreater(len(value['press']), 8192)
        result = self.run_session(value)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count('adopted-host-entered'), 1)
        self.assertIn('--press=' + value['press'], result.stdout)
        value['config'] = 'G:/' + 'x' * 8192
        result = self.run_session(value)
        self.assertEqual(result.returncode, 2)
        self.assertNotIn('adopted-host-entered', result.stdout)
        value = self.session()
        value['press'] = 'x' * 65536
        result = self.run_session(value)
        self.assertEqual(result.returncode, 2)
        self.assertNotIn('adopted-host-entered', result.stdout)

    def test_actual_mod_config_consumption_and_rejection_before_lifecycle(self):
        selection = resolve_selection('test-title', {
            'psp.rendering.internal-resolution':dict(enabled=True,options=dict(scale=3)),
            'mhx.enhancement.widescreen':dict(enabled=True,options=dict(aspect='32:9'))},
            input=dict(source='keyboard',gamepad_index=0))
        mods = self.folder/'mods.json'
        mods.write_text(json.dumps(selection),encoding='utf-8')
        data = dict(self.session(),mod_config=str(mods))
        result = self.run_session(data)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('internal=3 wide=1 input=keyboard',result.stdout)
        self.assertIn('frame-aspect=3.555555556',result.stdout)
        for aspect, expected in [('adaptive','3.555555556'),('16:9','1.777777778'),('21:9','2.333333333')]:
            mods.write_text(json.dumps(dict(selection,aspect=aspect)),encoding='utf-8')
            result = self.run_session(data)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertIn('frame-aspect='+expected,result.stdout)
        for mutation in [dict(target='xmb'),dict(supersampling=2),dict(aspect='stretch'),
                         dict(internal_resolution=True),
                         dict(input=dict(source='unknown'))]:
            mods.write_text(json.dumps(dict(selection,**mutation)),encoding='utf-8')
            result = self.run_session(data)
            self.assertEqual(result.returncode,2,result.stderr)
            self.assertNotIn('adopted-host-entered',result.stdout)

        malformed = ['{}','[]','{',json.dumps(selection)+'{}',
                     json.dumps(dict(selection,unrecognized=True)),
                     json.dumps(dict(selection,target=selection['target']+'\0foreign')),
                     json.dumps(selection).replace('"schema":','"schema":"duplicate","schema":')]
        for raw in malformed:
            mods.write_text(raw,encoding='utf-8')
            result = self.run_session(data)
            self.assertEqual(result.returncode,2,result.stderr)
            self.assertNotIn('adopted-host-entered',result.stdout)
        mods.write_text(json.dumps(selection),encoding='utf-8')
        result = self.run_session(dict(data,graphics='software'))
        self.assertEqual(result.returncode,2,result.stderr)
        self.assertNotIn('adopted-host-entered',result.stdout)
        result = self.run_session(dict(data,cpu_report=str(mods)))
        self.assertEqual(result.returncode,2)
        self.assertEqual(json.loads(mods.read_text()),selection)
        for path in ['', 'relative.json']:
            result = self.run_session(dict(data,mod_config=path))
            self.assertEqual(result.returncode,2)
            self.assertNotIn('adopted-host-entered',result.stdout)

    def test_actual_sdl_config_roundtrip_and_legacy_resize_capability(self):
        selected=resolve_selection('test-title',input=dict(source='sdl',gamepad_index=2,
            controller_guid='0123456789abcdef'*2,controller_path='\\\\?\\hid#dualsense-\u03a9'))
        selected['input']['controller_name']='DualSense Wireless Controller'
        mods=self.folder/'sdl-mods.json';data=dict(self.session(),mod_config=str(mods))
        def run(value):
            mods.write_text(json.dumps(value),encoding='utf-8');return self.run_session(data)
        result=run(dict(selected,resizable=False))
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('input=sdl',result.stdout)
        effective=json.loads(next(x[len('mods-json='):] for x in result.stdout.splitlines() if x.startswith('mods-json=')))
        self.assertTrue(effective['resizable'])
        self.assertEqual(effective['input']['controller_path'],selected['input']['controller_path'])
        self.assertEqual(effective['input']['controller_guid'],selected['input']['controller_guid'])
        self.assertNotIn('controller_name',effective['input'])
        stale=dict(selected,input=dict(selected['input'],source='keyboard'))
        result=run(stale);self.assertEqual(result.returncode,0,result.stderr)
        effective=json.loads(next(x[len('mods-json='):] for x in result.stdout.splitlines() if x.startswith('mods-json=')))
        self.assertNotIn('controller_guid',effective['input']);self.assertNotIn('controller_path',effective['input'])
        for change in [dict(controller_guid='G'*32),dict(controller_guid=''),dict(controller_path=''),
                       dict(controller_path='bad\npath'),dict(controller_path='bad\x7fpath'),
                       dict(controller_path='x'*1025),dict(controller_name='x'*256)]:
            bad=dict(selected,input=dict(selected['input'],**change))
            with self.subTest(change=change):
                result=run(bad);self.assertEqual(result.returncode,2,result.stderr);self.assertNotIn('adopted-host-entered',result.stdout)
        invalid=dict(selected,input=dict(selected['input'],controller_path='PATH_TOKEN'))
        mods.write_bytes(json.dumps(invalid).encode('utf-8').replace(b'PATH_TOKEN',b'\xff'))
        result=self.run_session(data);self.assertEqual(result.returncode,2,result.stderr);self.assertNotIn('adopted-host-entered',result.stdout)
        native=self.run_session(dict(self.session(),graphics='software'))
        self.assertEqual(native.returncode,0,native.stderr)
        self.assertIn('adopted-host-entered',native.stdout)

    def test_actual_recording_choice_before_start_and_legacy_identity(self):
        selected=resolve_selection('test-title')
        mods=self.folder/'recording-mods.json';data=dict(self.session(),mod_config=str(mods))
        canonical=None
        for flag in (None,True,False):
            value=dict(selected)
            if flag is None:value.pop('diagnostic_recording')
            else:value['diagnostic_recording']=flag
            mods.write_text(json.dumps(value),encoding='utf-8');result=self.run_session(data)
            self.assertEqual(result.returncode,0,result.stderr)
            expected='off' if flag is False else 'record'
            self.assertIn('diagnostic-auto='+expected+' replay=replay record=record off=off',result.stdout)
            effective=next(x[len('mods-json='):] for x in result.stdout.splitlines() if x.startswith('mods-json='))
            if flag is None:canonical=effective
            elif flag is True:self.assertEqual(effective,canonical)
            else:self.assertFalse(json.loads(effective)['diagnostic_recording'])
        mods.write_text(json.dumps(dict(selected,diagnostic_recording=1)),encoding='utf-8')
        result=self.run_session(data);self.assertEqual(result.returncode,2,result.stderr)
        self.assertNotIn('adopted-host-entered',result.stdout)

    def test_unavailable_and_malformed_selections_reject_before_lifecycle(self):
        for key, value in [('services', 'lle'), ('cpu_policy', 'jit'), ('graphics', 'automatic'),
                           ('debugger_port', 0), ('debugger_port', 2.5), ('wall_seconds', 0),
                           ('guest_seconds', 900), ('image', '--vsh'), ('schema', 'other'),
                           ('unrecognized', 'option'), ('entry_report', str(self.folder/'absent/report.json'))]:
            bad = dict(self.session(), **{key: value})
            with self.subTest(key=key, value=value):
                result = self.run_session(bad)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn('adopted-host-entered', result.stdout)

    def test_vsh_uses_selected_nand_firmware_and_rejects_wrong_identity(self):
        data = self.session()
        nand = self.folder/'vsh-nand'
        vsh = nand/'flash0/vsh/module/vshmain.prx'
        vsh.parent.mkdir(parents=True, exist_ok=True)
        vsh.write_bytes(b'dummy firmware identity for lifecycle spy only')
        data.update(boot_target='vsh', image=str(vsh), nand=str(nand))
        result = self.run_session(data)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count('adopted-host-entered'), 1)
        self.assertIn('\n--vsh\n', result.stdout)
        self.assertNotIn('\n'+str(vsh)+'\n', result.stdout)
        self.assertEqual(json.loads((self.folder/'entry.json').read_bytes())['bootTarget'], 'vsh')
        before = (self.folder/'entry.json').read_bytes()
        for change in [dict(image=self.session()['image']), dict(boot_target='automatic'),
                       dict(boot_target=''), dict(nand=str(self.folder/'missing-nand'))]:
            with self.subTest(change=change):
                result = self.run_session(dict(data, **change))
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn('adopted-host-entered', result.stdout)
                self.assertEqual((self.folder/'entry.json').read_bytes(), before)

        other = nand/'flash0/vsh/module/other.prx'
        other.write_bytes(b'preserve all firmware, not only the boot module')
        alias = self.folder/'other-module-hardlink'
        os.link(other, alias)
        try:
            for output in (other, alias):
                result = self.run_session(dict(data, entry_report=str(output)))
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn('adopted-host-entered', result.stdout)
                self.assertEqual(other.read_bytes(), b'preserve all firmware, not only the boot module')
        finally:
            alias.unlink()

    @unittest.skipUnless(os.name == 'nt', 'Windows directory-junction contract')
    def test_vsh_rejects_directory_junction_before_lifecycle_or_output(self):
        import _winapi
        data = self.session()
        nand = self.folder/'junction-nand'
        vsh = nand/'flash0/vsh/module/vshmain.prx'
        vsh.parent.mkdir(parents=True, exist_ok=True)
        vsh.write_bytes(b'dummy VSH identity; lifecycle spy only')
        target = self.folder/'junction-target'
        target.mkdir()
        protected = target/'module.prx'
        protected.write_bytes(b'external target preserved')
        junction = nand/'linked-directory'
        _winapi.CreateJunction(str(target), str(junction))
        report = self.folder/'entry.json'
        report.write_bytes(b'entry output guard')
        try:
            self.assertTrue(os.path.isjunction(junction))
            result = self.run_session(dict(data, boot_target='vsh', image=str(vsh), nand=str(nand)))
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertNotIn('adopted-host-entered', result.stdout)
            self.assertEqual(report.read_bytes(), b'entry output guard')
            self.assertEqual(protected.read_bytes(), b'external target preserved')
        finally:
            # Remove only our junction itself, never recurse into its target.
            self.assertEqual(junction.parent, nand)
            self.assertTrue(os.path.isjunction(junction))
            os.rmdir(junction)

    def assert_alias_rejected(self, data):
        preserved = {Path(data[key]): Path(data[key]).read_bytes() for key in ('image', 'config')}
        result = self.run_session(data)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertNotIn('adopted-host-entered', result.stdout)
        for path, expected in preserved.items():
            self.assertEqual(path.read_bytes(), expected)
        self.assertEqual((self.folder/'session.json').read_text(encoding='utf-8'), json.dumps(data))

    def test_all_output_fields_preserve_input_config_and_session(self):
        for target in ('image', 'config', 'session'):
            for output in ('entry_report', 'cpu_report', 'dump_audio', 'screenshots'):
                with self.subTest(target=target, output=output):
                    data = self.session()
                    path = str(self.folder/'session.json') if target == 'session' else data[target]
                    data[output] = '2:'+path if output == 'screenshots' else path
                    self.assert_alias_rejected(data)

    def test_output_conflicts_and_existing_file_aliases_reject(self):
        (self.folder/'nested').mkdir(exist_ok=True)
        aliases = [str(self.folder/'nested/../owned game.iso'), './owned game.iso']
        if os.name == 'nt':
            aliases.append(str(self.folder/'OWNED GAME.ISO'))
        link = self.folder/'hardlink.iso'
        if link.exists():
            link.unlink()
        os.link(self.session()['image'], link)
        aliases.append(str(link))
        try:
            for alias in aliases:
                with self.subTest(alias=alias):
                    data = self.session()
                    data['entry_report'] = alias
                    self.assert_alias_rejected(data)
        finally:
            link.unlink()
        for output in ('cpu_report', 'dump_audio', 'screenshots'):
            with self.subTest(output=output):
                data = self.session()
                path = str(self.folder/'nested/../entry.json')
                data[output] = '2:'+path if output == 'screenshots' else path
                self.assert_alias_rejected(data)
        data = self.session()
        data['screenshots'] = '2:'+str(self.folder/'same.png')+',3:'+str(self.folder/'same.png')
        self.assert_alias_rejected(data)
        if os.name == 'nt':
            data = self.session()
            data['entry_report'] = str(self.folder/'not-created.json')
            data['cpu_report'] = str(self.folder/'NOT-CREATED.JSON')
            self.assert_alias_rejected(data)
            data['cpu_report'] = str(self.folder/'not-created.json.')
            self.assert_alias_rejected(data)

    def test_link_alias_preserves_input(self):
        data = self.session()
        link = self.folder/'symlink.iso'
        try:
            os.symlink(data['image'], link)
        except OSError as error:
            if os.name != 'nt' or error.winerror != 1314:
                raise
            # Windows file symlinks require a privilege this host lacks. A
            # native directory junction exercises a real parent-link alias
            # without that privilege; never change policy or launch a shell.
            import _winapi
            target = self.folder/'link-target'
            target.mkdir()
            image = target/'image.iso'
            image.write_bytes(b'isolated junction input')
            junction = self.folder/'junction-parent'
            _winapi.CreateJunction(str(target), str(junction))
            try:
                data['image'] = str(image)
                data['dump_audio'] = str(junction/'image.iso')
                self.assert_alias_rejected(data)
            finally:
                junction.rmdir()
            return
        try:
            data['dump_audio'] = str(link)
            self.assert_alias_rejected(data)
        finally:
            link.unlink()

    def test_nonconflicting_existing_output_remains_usable(self):
        data = self.session()
        Path(data['entry_report']).write_bytes(b'old disposable report')
        result = self.run_session(data)
        self.assertEqual(result.returncode, 0, result.stderr)
        validate_report(json.loads(Path(data['entry_report']).read_bytes()), 0)

    def test_batch_paths_and_nul_policy_strings_reject_before_lifecycle(self):
        cases = [('image', '@-'), ('image', 'E:/content/...'), ('image', str(self.folder)),
                 ('image', str(self.folder/'missing.iso')), ('image', 'relative.iso'),
                 ('services', 'native-adopted\0lle'), ('cpu_policy', 'aot-with-residual\0jit'),
                 ('schema', 'pspllr.session.v1\0foreign'), ('schema\0foreign', 'pspllr.session.v1')]
        for key, value in cases:
            with self.subTest(key=key, value=value):
                result = self.run_session(dict(self.session(), **{key: value}))
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn('adopted-host-entered', result.stdout)
        for raw in ['{}', '{', '[]', ' '*65537,
                    json.dumps(self.session())+'{}',
                    json.dumps(self.session()).replace('"schema":', '"cpu_policy":"aot-with-residual","schema":')]:
            with self.subTest(raw=raw[:40]):
                result = self.run_session(raw)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn('adopted-host-entered', result.stdout)


if __name__ == '__main__':
    unittest.main()
