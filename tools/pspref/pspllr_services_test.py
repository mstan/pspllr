# SPDX-License-Identifier: GPL-3.0-only
"""Actual compiled group admission, input preservation and state-policy boundaries."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX, definition
from pspllr_services import BACKENDS, LIBRARY_SHA256, apply, owned_library, validate_report


class CompiledServiceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        donor = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        base = os.environ.get('PSPLLR_WINDOW_BASE_ROOT')
        library = os.environ.get('PSPLLR_ATRAC_LIBRARY')
        if not all((donor, base, library)):
            raise unittest.SkipTest('Set pinned donor/base and owned PSPLLR_ATRAC_LIBRARY')
        cls.donor = Path(donor)
        cls.library = owned_library(library, 'original-library')
        cls.tmp = tempfile.TemporaryDirectory(prefix='pspllr-services-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        cls.files = {}
        for backend in BACKENDS:
            folder = cls.folder/backend
            folder.mkdir()
            # The real entry and selected adopted HLE source; never a game/GUI.
            files = {name: (Path(base)/name).read_bytes() for name in
                     ('headless/Headless.cpp', 'Core/HLE/HLE.cpp')}
            files = apply(files, cls.donor, backend)
            cls.files[backend] = files
            header = folder/'Core/HLE/PspllrServices.h'
            header.parent.mkdir(parents=True)
            header.write_bytes(files['Core/HLE/PspllrServices.h'])
            text = files['headless/Headless.cpp'].decode()
            cpp = text[text.index('// PSPLLR session entry.'):]
            source = ('#include <cstdio>\n#define PPSSPP_PLATFORM(x) 0\n'
                'namespace PspllrCpuPolicy { const char *const name="aot-with-residual"; }\n'
                'static int PspllrAdoptedHostMain(int,const char *[]) '
                '{ std::puts("adopted-host-entered"); return 0; }\n'+cpp)
            cls.compile(folder, 'entry', source,
                        [cls.donor/'ext/gason/gason.cpp', cls.donor/'Common/Crypto/sha256.cpp'])
            from pspllr_window import apply as window_apply
            window = window_apply({'headless/Headless.cpp': (Path(base)/'headless/Headless.cpp').read_bytes()}, cls.donor)
            window = apply(window, cls.donor, backend, windowed=True)
            api = folder/'headless/PspllrWindow.h'
            api.parent.mkdir()
            api.write_bytes(window['headless/PspllrWindow.h'])
            text = window['headless/Headless.cpp'].decode()
            source = source[:source.index('// PSPLLR session entry.')] + \
                'namespace PspllrWindow { void Shutdown() {} bool Unattended() { return false; } }\n' + text[text.index('// PSPLLR session entry.'):]
            cls.compile(folder, 'window-entry', source,
                        [cls.donor/'ext/gason/gason.cpp', cls.donor/'Common/Crypto/sha256.cpp'])
            state = files['Core/SaveState.cpp'].decode()
            start = state.index('\t\tauto s = p.Section("SaveStart"')
            end = state.index('\t\t// Gotta do CoreTiming', start)
            prefix = state[start:end]
            section_type = definition((cls.donor/'Common/Serialize/Serializer.h').read_text(),
                                      'class PointerWrapSection\n{')+';'
            cls.compile(folder, 'state', r'''
#include <cassert>
#include <string>
#include "Core/HLE/PspllrServices.h"
struct Wrap;
using PointerWrap = Wrap;
''' + section_type + r'''
PointerWrapSection::~PointerWrapSection() {}
struct Wrap {
    enum { MODE_READ=1, MODE_WRITE=2, MODE_NOOP=5, ERROR_FAILURE=2 };
    int mode=MODE_READ, error=0, sectionVersion=6, stored=0, reads=0;
    bool truncated=false;
    bool Failed() const { return error==ERROR_FAILURE; }
    void SetError(int e) { error=e; mode=MODE_NOOP; }
    PointerWrapSection Section(const char *name,int,int) { return {*this,sectionVersion,name}; }
};
void Do(Wrap &p,int &v) {
    ++p.reads;
    if (p.reads>1) return;  // Only the first field carries the selected group.
    if (p.truncated) { p.SetError(p.ERROR_FAILURE); return; }
    if (p.mode==p.MODE_READ) v=p.stored;
    else if (p.mode==p.MODE_WRITE) p.stored=v;
}
void Do(Wrap &,std::string &) {}
int saveStateGeneration=0,saveDataGeneration=0,guestMutations=0;
bool countsAsSave=true;
std::string saveStateInitialGitVersion;
#define PPSSPP_GIT_VERSION "test"
void Restore(Wrap &p) {
''' + prefix + r'''
    ++guestMutations;
}
int main() {
    for (int flags=0;flags<1024;++flags) {
        int selected=PspllrServices::SelectFlags(flags);
        assert((selected & ~2)==(flags & ~2));
        assert(PspllrServices::AdmittedFlags(selected));
        assert(!PspllrServices::AdmittedFlags(selected ^ 2));
    }
    Wrap save; save.mode=save.MODE_WRITE;
    Restore(save); assert(!save.Failed() && guestMutations==1);
    assert(save.stored==(PspllrServices::original ? 1 : 0));
    Wrap same; same.stored=save.stored;
    Restore(same); assert(!same.Failed() && guestMutations==2);
    for (int version=1;version<=6;++version) {
        Wrap other; other.sectionVersion=version;
        other.stored=1-(PspllrServices::original ? 1 : 0);
        int before=saveStateGeneration;
        Restore(other);
        assert(other.Failed() && guestMutations==2 && saveStateGeneration==before);
        assert(other.reads==(version==6 ? 1 : 0));
    }
    Wrap truncated; truncated.truncated=true;
    Restore(truncated); assert(truncated.Failed() && guestMutations==2);
}
''')
            hle = files['Core/HLE/HLE.cpp'].decode()
            flags = definition(hle, 'static DisableHLEFlags ComputeDisableHLEFlags(')
            latch = definition(hle, 'static DisableHLEFlags GetDisableHLEFlags()')
            cls.compile(folder, 'flags', r'''
#include <cassert>
#include <initializer_list>
#include "Core/HLE/PspllrServices.h"
enum class DisableHLEFlags : int { sceFont=1,sceAtrac=2,scePsmf=4,scePsmfPlayer=8,sceMpeg=16 };
DisableHLEFlags operator|(DisableHLEFlags a,DisableHLEFlags b) { return (DisableHLEFlags)((int)a|(int)b); }
DisableHLEFlags operator&(DisableHLEFlags a,DisableHLEFlags b) { return (DisableHLEFlags)((int)a&(int)b); }
DisableHLEFlags operator~(DisableHLEFlags a) { return (DisableHLEFlags)~(int)a; }
DisableHLEFlags &operator|=(DisableHLEFlags &a,DisableHLEFlags b) { return a=a|b; }
DisableHLEFlags &operator&=(DisableHLEFlags &a,DisableHLEFlags b) { return a=a&b; }
bool operator!(DisableHLEFlags a) { return !(int)a; }
struct Config { int iDisableHLE=0,iForceEnableHLE=0; } g_Config;
struct Flags { bool DisableHLESceFont=false,ForceHLEPsmf=false; };
struct Compat { Flags state; Flags &flags() { return state; } };
struct Parameter { Compat compat; } parameter;
Parameter &PSP_CoreParameter() { return parameter; }
DisableHLEFlags g_unavailableDisableFlags=(DisableHLEFlags)0,g_effectiveDisableHLE;
bool g_disableHLELatched=false;
DisableHLEFlags AlwaysDisableHLEFlags() { return (DisableHLEFlags)128; }
''' + flags + '\n' + latch + r'''
int main() {
    for (int disable : {0,2,31,1023}) for (int force : {0,2,31,1023})
    for (int unavailable : {0,2,31,1023}) for (bool compat : {false,true}) {
        g_Config={disable,force}; g_unavailableDisableFlags=(DisableHLEFlags)unavailable;
        parameter.compat.state={compat,compat}; g_disableHLELatched=false;
        int first=(int)GetDisableHLEFlags();
        assert(PspllrServices::AdmittedFlags(first));
        g_Config={1023-disable,1023-force};
        assert(first==(int)GetDisableHLEFlags());
    }
}
''')

    @classmethod
    def compile(cls, folder, name, text, extra=()):
        source = folder/(name+'.cpp')
        source.write_text(text, encoding='utf-8')
        result = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc', '/Od',
            '/I'+str(folder), '/I'+str(cls.donor), str(source), *map(str, extra),
            '/Fe:'+str(folder/(name+'.exe')), '/link', '/INCREMENTAL:NO'], cwd=folder,
            capture_output=True, text=True, timeout=60,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if result.returncode:
            raise AssertionError(result.stdout+result.stderr)

    def session(self, backend):
        folder = self.folder/backend
        image = folder/'image.iso'
        image.write_bytes(b'admission fixture, not a game')
        config = folder/'fixture.ini'
        config.write_bytes(b'[General]\nDisableHLEFlags=1023\nForceEnableHLEFlags=1023\n')
        library = folder/'nand/flash0/kd/libatrac3plus.prx'
        library.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(self.library, library)
        return dict(schema='pspllr.session.v1', cpu_policy='aot-with-residual',
            image=str(image), config=str(config), memstick=str(folder/'memstick'),
            nand=str(folder/'nand'), cpu_report=str(folder/'cpu.json'),
            entry_report=str(folder/'entry.json'), graphics='d3d11',
            debugger_port=29119, wall_seconds=90, guest_seconds=37)

    def probe(self, backend, session=None, host='entry'):
        folder = self.folder/backend
        args = ['--describe']
        if session is not None:
            path = folder/'session.json'
            path.write_text(json.dumps(session), encoding='utf-8')
            args = ['--session', str(path)]
        return subprocess.run([str(folder/(host+'.exe')), *args], capture_output=True,
            text=True, timeout=10, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))

    def test_compiled_selection_is_reported_and_cannot_be_changed_by_session(self):
        for backend in BACKENDS:
            with self.subTest(backend=backend):
                describe = self.probe(backend)
                self.assertEqual(describe.returncode, 0, describe.stderr)
                self.assertEqual(json.loads(describe.stdout)['serviceGroups'], {'atrac-streaming': backend})
                data = self.session(backend)
                for selection in (None, backend):
                    good = dict(data)
                    if selection is not None:
                        good['atrac_backend'] = selection
                    result = self.probe(backend, good)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stdout.count('adopted-host-entered'), 1)
                    report = json.loads(Path(data['entry_report']).read_bytes())
                    validate_report(report, 0, dict(atrac_streaming_backend=backend))
                for selection in ('lle', '', 2, 'native' if backend != 'native' else 'original-library'):
                    result = self.probe(backend, dict(data, atrac_backend=selection))
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertNotIn('adopted-host-entered', result.stdout)

    def test_original_input_missing_corrupt_or_different_version_rejects_before_lifecycle(self):
        for damage in ('missing', 'truncated', 'same-size-corruption', 'relative-nand'):
            with self.subTest(damage=damage):
                data = self.session('original-library')
                path = Path(data['nand'])/'flash0/kd/libatrac3plus.prx'
                if damage == 'missing':
                    path.unlink()
                elif damage == 'truncated':
                    path.write_bytes(path.read_bytes()[:-1])
                elif damage == 'same-size-corruption':
                    content = bytearray(path.read_bytes())
                    content[-1] ^= 1
                    path.write_bytes(content)
                else:
                    data['nand'] = 'relative-nand'
                result = self.probe('original-library', data)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn('adopted-host-entered', result.stdout)
        # Native has no dependency on a firmware library.
        data = self.session('native')
        (Path(data['nand'])/'flash0/kd/libatrac3plus.prx').unlink()
        self.assertEqual(self.probe('native', data).returncode, 0)

    def test_window_entry_composes_the_same_group_without_window_or_device_startup(self):
        for backend in BACKENDS:
            data = self.session(backend)
            data.update(debugger_port=0, wall_seconds=0, guest_seconds=0, atrac_backend=backend)
            result = self.probe(backend, data, 'window-entry')
            self.assertEqual(result.returncode, 0, result.stderr)
            report = json.loads(Path(data['entry_report']).read_bytes())
            validate_report(report, 0, dict(atrac_streaming_backend=backend, owned_window='pspllr-win32-session-v1'))
            data['atrac_backend'] = 'native' if backend!='native' else 'original-library'
            result = self.probe(backend, data, 'window-entry')
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertNotIn('adopted-host-entered', result.stdout)

    def test_reports_audio_and_screenshots_preserve_original_library_including_hardlinks(self):
        for output in ('entry_report', 'cpu_report', 'dump_audio', 'screenshots'):
            for hardlink in (False, True):
                with self.subTest(output=output, hardlink=hardlink):
                    data = self.session('original-library')
                    library = Path(data['nand'])/'flash0/kd/libatrac3plus.prx'
                    preserved = library.read_bytes()
                    target = library
                    if hardlink:
                        target = self.folder/'report-link'
                        if target.exists():
                            target.unlink()
                        os.link(library, target)
                    data[output] = ('2:' if output == 'screenshots' else '')+str(target)
                    result = self.probe('original-library', data)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertNotIn('adopted-host-entered', result.stdout)
                    self.assertEqual(library.read_bytes(), preserved)
                    if hardlink:
                        target.unlink()

    def test_actual_state_prefix_rejects_other_and_old_profiles_before_guest_mutation(self):
        for backend in BACKENDS:
            result = subprocess.run([str(self.folder/backend/'state.exe')], capture_output=True,
                text=True, timeout=10, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            text = self.files[backend]['Core/HLE/HLE.cpp'].decode()
            self.assertIn('NativeXmbProfile::ServiceScope', text)  # preserve observation closure

    def test_actual_adopted_admission_ignores_hostile_ini_and_latches_the_group(self):
        for backend in BACKENDS:
            result = subprocess.run([str(self.folder/backend/'flags.exe')], capture_output=True,
                text=True, timeout=10, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)


class ServiceReportTests(unittest.TestCase):
    def test_missing_foreign_or_extra_group_identity_is_rejected(self):
        report = dict(schema='pspllr.entry-report.v1', owner='PSPLLR', entry='pspllr-session-v1',
            domain='adopted-single-domain-v1', services='native-adopted', hleOptOutAvailable=False,
            presentation='headless-no-application-navigation', status='completed', exitCode=0,
            serviceGroups={'atrac-streaming': 'native'})
        runtime = dict(atrac_streaming_backend='native')
        self.assertEqual(validate_report(report, 0, runtime), report)
        for value in (None, {}, {'atrac-streaming': 'original-library'},
                      {'atrac-streaming': 'native', 'kernel': 'original'}):
            with self.subTest(value=value), self.assertRaises(ValueError):
                validate_report(dict(report, serviceGroups=value), 0, runtime)


if __name__ == '__main__':
    unittest.main()
