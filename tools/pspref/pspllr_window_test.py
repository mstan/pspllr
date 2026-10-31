# SPDX-License-Identifier: GPL-3.0-only
"""Compile owned admission/input/presentation boundaries without a window/device."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX, definition
from pspllr_window import API, INPUT, WINDOW, apply, session_cpp
from xmb_build import executable_name

AUDIO_FAILURE_SPIES = r'''
#include <windows.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <mutex>
#include <memory>
#include <string>
#include <string_view>
#include <cstdio>
using Microsoft::WRL::ComPtr;
#define INFO_LOG(...) ((void)0)
#define WARN_LOG(...) ((void)0)
#define _dbg_assert_(...) ((void)0)
struct AudioDeviceDesc { std::string name,uniqueId; };
enum class LatencyMode { Safe };
bool GetDeviceDesc(IMMDevice *,AudioDeviceDesc *) { return false; }
std::wstring ConvertUTF8ToWString(std::string_view) { return {}; }
HRESULT SpyCoCreateInstance(REFCLSID,LPUNKNOWN,DWORD,REFIID,void **out) {
    *out=nullptr; return REGDB_E_CLASSNOTREG;
}
#define CoCreateInstance SpyCoCreateInstance
struct Notification : IMMNotificationClient {
    explicit Notification(void *) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void **) override { return E_NOINTERFACE; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow,ERole,LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR,DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR,const PROPERTYKEY) override { return S_OK; }
};
class WASAPIContext {
public:
    WASAPIContext();
    bool InitOutputDevice(std::string_view,LatencyMode,bool *);
    void Stop() {}
    void Start() {}
    void SetErrorString(const char *text,HRESULT) { error=text; }
    bool TryInitAudioClient3(IMMDevice *,LatencyMode) { return false; }
    bool TryInitAudioClient(IMMDevice *,LatencyMode) { return false; }
    ComPtr<IMMDeviceEnumerator> enumerator_;
    Notification notificationClient_;
    std::mutex deviceLock_;
    std::string curDeviceId_,curDeviceName_,error;
    std::unique_ptr<float[]> tempBuf_;
    HANDLE audioEvent_{};
    bool audioClient_=false,audioClient3_=false;
    LatencyMode latencyMode_=LatencyMode::Safe;
};
'''

class WindowSelectionTests(unittest.TestCase):
    def test_window_identity_cannot_enter_headless_automation(self):
        overlay = dict(runtime=dict(owned_entry='pspllr-session-v1', owned_window='pspllr-win32-session-v1'))
        self.assertEqual(executable_name('windowed', overlay), 'PSPLLR.exe')
        for frontend in ('headless', 'desktop'):
            with self.assertRaises(ValueError):
                executable_name(frontend, overlay)
        for overlay in (None, {}, dict(runtime=dict(owned_entry='pspllr-session-v1'))):
            with self.assertRaises(ValueError):
                executable_name('windowed', overlay)


class CompiledWindowTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        donor_path = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        base_path = os.environ.get('PSPLLR_WINDOW_BASE_ROOT')
        if not donor_path or not base_path:
            raise unittest.SkipTest('Set pinned PSPLLR_ENTRY_DONOR_ROOT and PSPLLR_WINDOW_BASE_ROOT')
        cls.donor = Path(donor_path)
        cls.tmp = tempfile.TemporaryDirectory(prefix='pspllr-window-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        (cls.folder/'headless').mkdir()
        (cls.folder/'headless/PspllrWindow.h').write_text(API, encoding='utf-8')
        (cls.folder/'headless/PspllrWindowInput.h').write_text(INPUT, encoding='utf-8')
        base = (Path(base_path)/'headless/Headless.cpp').read_bytes()
        files = apply({'headless/Headless.cpp': base}, cls.donor)
        cls.transformed = files['headless/Headless.cpp'].decode()
        cls.compile('entry', '#include <cstdio>\n#define PPSSPP_PLATFORM(x) 0\n'
            'namespace PspllrCpuPolicy { const char *const name="aot-with-residual"; }\n'
            '#include <cstdlib>\nnamespace PspllrWindow { void Shutdown() { std::puts("host-cleanup"); }\n'
            +definition(WINDOW, 'static const bool unattended =')+'();\n'
            +definition(WINDOW, 'bool Unattended()')+'\n}\n'
            'static int PspllrAdoptedHostMain(int argc,const char *argv[]) {\n'
            'std::puts("adopted-host-entered"); for(int i=0;i<argc;++i) std::puts(argv[i]); return 0; }\n'
            +session_cpp(), [cls.donor/'ext/gason/gason.cpp'])
        cls.compile('input', '#include <cassert>\n#include "headless/PspllrWindowInput.h"\n'
            'int main() { using PspllrWindow::Input; Input input; XINPUT_STATE pad{};\n'
            'pad.Gamepad.wButtons=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_START;\n'
            'pad.Gamepad.sThumbLX=-32768; pad.Gamepad.sThumbLY=32767;\n'
            'assert(input.Read(&pad).buttons==0);\n'
            'input.Focus(true); input.Key(VK_RIGHT,true,0); input.Key(\'Z\',true,0);\n'
            'auto a=input.Read(&pad); assert(a.buttons==(CTRL_CROSS|CTRL_START|CTRL_RIGHT|CTRL_SQUARE));\n'
            'assert(a.x==-1 && a.y==-1);\n'
            'input.Key(VK_RIGHT,false,0); assert(!(input.Read(&pad).buttons&CTRL_RIGHT));\n'
            'input.Key(VK_SHIFT,true,0x36); assert(input.Read(nullptr).buttons&CTRL_SELECT);\n'
            'input.Focus(false); auto b=input.Read(&pad); assert(!b.buttons && !b.x && !b.y);\n'
            'input.Focus(true); assert(input.Read(nullptr).buttons==0);\n'
            'input.Key(\'L\',true,0); input.Key(\'I\',true,0); auto c=input.Read(&pad); assert(c.x==1 && c.y==-1);\n'
            'assert(Input::Axis(0)==0 && Input::Axis(XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE)==0);\n'
            'assert(Input::PadButtons(0xffff)==(CTRL_MASK_DPAD|CTRL_MASK_ACTION|CTRL_MASK_TRIGGER|CTRL_START|CTRL_SELECT));\n'
            'input.Key(900,true,0); input.Key(\'L\',false,0); input.Key(\'I\',false,0);\n'
            'auto d=input.Read(nullptr); assert(!d.x && !d.y); return 0; }\n')
        # Execute the actual transformed per-frame copy + EndDrawFrame on ordered
        # GPU/draw spies. This detects a host that presents only at shutdown.
        start = cls.transformed.index('\t\t\t\tif (gpu) {\n\t\t\t\t\tgpu->PrepareCopyDisplayToOutput')
        end = cls.transformed.index('\n\t\t\t\tdraw->BeginFrame', start)
        per_frame = cls.transformed[start:end]
        cls.compile('present', r'''
#include <cassert>
int order=0;
enum class GPUBackend { DIRECT3D11,VULKAN,OPENGL,METAL };
GPUBackend GetGPUBackend() { return GPUBackend::DIRECT3D11; }
enum class DeviceOrientation { Landscape };
enum class RPAction { CLEAR,DONT_CARE };
struct Actions { RPAction a,b,c; };
struct Config { int GetDisplayLayoutConfig(DeviceOrientation) { return 0; } } g_Config;
struct GPU { void PrepareCopyDisplayToOutput(int) { assert(order++==0); }
void CopyDisplayToOutput(int) { assert(order++==2); } } gpuValue,*gpu=&gpuValue;
namespace Draw { enum class PresentMode { FIFO,IMMEDIATE }; struct DrawContext {
int GetPrimarySwapchain() { return 0; }
void BindFramebufferAsRenderTarget(int,Actions,const char *) { assert(order++==1); }
void EndFrame() { assert(order++==4); }
void Present(PresentMode mode) { assert(mode==PresentMode::IMMEDIATE && order++==6); } }; }
struct FrameTiming {
void ComputePresentMode(Draw::DrawContext *,bool fast) { assert(!fast && order++==3); }
void PostSubmit() { assert(order++==5); }
Draw::PresentMode PresentMode() const { return Draw::PresentMode::IMMEDIATE; }
} g_frameTiming;
'''+definition(cls.transformed, 'static void EndDrawFrame(')+
            '\nint main() { Draw::DrawContext value; auto *draw=&value;\n'+per_frame+
            '\nassert(order==7); return 0; }\n')
        cls.compile('audio', r'''
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>
using s16=int16_t;
struct StereoResampler {
int pushes=0,clears=0,resets=0,mixes=0;
void PushSamples(const int32_t *p,int n,float v) { assert(p[0]==123 && n==1 && v==0.5f); ++pushes; }
void Clear() { ++clears; }
void Mix(s16 *p,int n,bool limit,int rate) { ++mixes; assert(n==1 && !limit && rate==48000); p[0]=-32768; p[1]=32767; }
void GetAudioDebugStats(char *p,size_t n) { assert(n==8); p[0]='a'; }
void ResetStatCounters() { ++resets; }
};
static std::unique_ptr<StereoResampler> resampler;
static std::mutex audioMutex;
'''+definition(WINDOW, 'static const bool unattended =')+'();\n'+
            definition(WINDOW, 'static void Mix(')+'\n'+
            definition(WINDOW, 'void AudioSamples(')+'\n'+
            definition(WINDOW, 'void ClearAudio(')+'\n'+
            definition(WINDOW, 'void AudioStats(')+r'''
int main() {
AudioSamples(nullptr,0,0); resampler=std::make_unique<StereoResampler>();
int32_t samples[]={123,456}; AudioSamples(samples,1,0.5f);
assert(resampler->pushes==1); ClearAudio(); assert(resampler->clears==1);
float out[2]={}; Mix(out,1,48000,nullptr);
assert(resampler->mixes==1);
if (unattended) assert(out[0]==0 && out[1]==0);
else assert(out[0]==-1 && out[1]>0.999f && out[1]<1);
char stats[8]{}; AudioStats(stats,8); assert(stats[0]=='a');
AudioStats(nullptr,0); assert(resampler->resets==1); return 0;
}
''')
        cls.compile('events', '#include <cassert>\n#include "headless/PspllrWindowInput.h"\n'
            'using PspllrWindow::Input; static Input input; static bool closing=false;\n'
            'static LRESULT DefWindowProcSpy(HWND,UINT,WPARAM,LPARAM) { return 73; }\n'
            '#define DefWindowProc DefWindowProcSpy\n'+definition(WINDOW, 'static LRESULT CALLBACK WindowProc(')+r'''
int main() {
WindowProc(nullptr,WM_SETFOCUS,0,0); WindowProc(nullptr,WM_KEYDOWN,'X',0);
assert(input.Read(nullptr).buttons==CTRL_CROSS);
assert(WindowProc(nullptr,WM_SYSKEYUP,'X',0)==73); assert(!input.Read(nullptr).buttons);
WindowProc(nullptr,WM_KEYDOWN,VK_RIGHT,0); WindowProc(nullptr,WM_KILLFOCUS,0,0);
assert(!input.Read(nullptr).buttons); WindowProc(nullptr,WM_SETFOCUS,0,0);
assert(!input.Read(nullptr).buttons); WindowProc(nullptr,WM_CLOSE,0,0);
assert(closing && !input.focused); return 0;
}
''')
        graphics = files['Windows/GPU/D3D11Context.cpp'].decode()
        failure = definition(definition(graphics, 'bool D3D11Context::InitAPI('), '\tif (FAILED(hr))')
        cls.compile('graphics-error', '#include <string>\n#include <cassert>\n'
            '#define FAILED(value) ((value)<0)\n'
            'static bool Admit(int hr,std::string *errorMessage) {\n'+failure+
            '\nreturn true; }\nint main() { std::string error; assert(!Admit(-1,&error));\n'
            'assert(error.find("PSPLLR")!=std::string::npos); assert(!Admit(-7,nullptr));\n'
            'assert(Admit(0,nullptr)); return 0; }\n')
        start = cls.transformed.index('// PSPLLR fixes execution admission')
        last = 'g_Config.iCpuCore = (int)CPUCore::INTERPRETER;'
        config = cls.transformed[start:cls.transformed.index(last, start)+len(last)]
        cls.compile('config', '#include <cassert>\n'
            'constexpr int VOLUMEHI_FULL=100; enum class CPUCore { INTERPRETER=3 };\n'
            'struct Config { bool bFuncReplacements=true,bVertexDecoderJit=true,bEnableSound=false,bDumpAudio=true;\n'
            'int iDisableHLE=73,iForceEnableHLE=97,iCpuCore=99,iGameVolume=0,iReverbVolume=0; } g_Config;\n'
            'int main() {\n'+config+'\n'
            'assert(!g_Config.bFuncReplacements && !g_Config.bVertexDecoderJit);\n'
            'assert(!g_Config.iDisableHLE && !g_Config.iForceEnableHLE && g_Config.iCpuCore==3);\n'
            'assert(g_Config.bEnableSound && !g_Config.bDumpAudio);\n'
            'assert(g_Config.iGameVolume==100 && g_Config.iReverbVolume==100); return 0; }\n')
        audio = files['Windows/WASAPIContext.cpp'].decode()
        cls.compile('audio-failure', AUDIO_FAILURE_SPIES+
            definition(audio, 'WASAPIContext::WASAPIContext()')+'\n'+
            definition(audio, 'bool WASAPIContext::InitOutputDevice(')+r'''
DWORD Probe(WASAPIContext *context,const char *id) {
    __try {
        bool reverted=true;
        const bool success=context->InitOutputDevice(id,LatencyMode::Safe,&reverted);
        return success || reverted ? 71 : 0;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return GetExceptionCode(); }
}
int main() {
    WASAPIContext context;
    const DWORD first=Probe(&context,""),second=Probe(&context,"specific-endpoint");
    std::printf("nullEnumerator=%d; defaultFailure=0x%08lx; namedFailure=0x%08lx; error=%s\n",
        !context.enumerator_,first,second,context.error.c_str());
    return !context.enumerator_ && !first && !second && context.error.find("PSPLLR")!=std::string::npos ? 0 : 1;
}
''')

    @classmethod
    def compile(cls, name, text, extra=()):
        source = cls.folder/(name+'.cpp')
        source.write_text(text, encoding='utf-8')
        result = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc', '/Od',
            '/I'+str(cls.folder), '/I'+str(cls.donor), str(source), *map(str, extra),
            '/Fe:'+str(cls.folder/(name+'.exe')), '/link', '/INCREMENTAL:NO'],
            cwd=cls.folder, capture_output=True, text=True, timeout=60,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if result.returncode:
            raise AssertionError(result.stdout+result.stderr)

    def run_binary(self, name, *args, env=None):
        return subprocess.run([str(self.folder/(name+'.exe')), *args], cwd=self.folder,
            capture_output=True, text=True, timeout=10, env=env,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))

    def session(self):
        image = self.folder/'fixture.iso'
        image.write_bytes(b'isolated admission fixture, not a disc')
        config = self.folder/'config.ini'
        config.write_bytes(b'[Sound]\nGameVolume=0\n')
        return dict(schema='pspllr.session.v1', cpu_policy='aot-with-residual', image=str(image),
            config=str(config), memstick=str(self.folder/'memstick'), nand=str(self.folder/'nand'),
            cpu_report=str(self.folder/'cpu.json'), entry_report=str(self.folder/'entry.json'),
            graphics='d3d11', debugger_port=0, wall_seconds=0, guest_seconds=0)

    def run_session(self, data, env=None):
        path = self.folder/'session.json'
        path.write_text(json.dumps(data), encoding='utf-8')
        return self.run_binary('entry', '--session', str(path),
                               env=env if env is not None else {**os.environ, 'PSPLLR_UNATTENDED': '0'})

    def test_unattended_session_reuses_existing_bounded_input_script(self):
        result = self.run_session(dict(self.session(), press='3:0x2000:0.15'),
                                  env={**os.environ, 'PSPLLR_UNATTENDED': '1'})
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('--press=3:0x2000:0.15', result.stdout)

    def test_normal_session_runs_once_without_script_timeouts_or_debugger_stop(self):
        result = self.run_session(self.session())
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count('adopted-host-entered'), 1)
        self.assertEqual(result.stdout.count('host-cleanup'), 1)
        for value in ('--debugger', '--timeout', '--press'):
            self.assertNotIn(value, result.stdout)
        report = json.loads((self.folder/'entry.json').read_bytes())
        self.assertEqual(report['presentation'], 'windowed-no-application-navigation')
        self.assertEqual(report['domain'], 'adopted-single-domain-v1')

    def test_optional_debugger_starts_running_and_bounds_are_explicit(self):
        result = self.run_session(dict(self.session(), debugger_port=29119, wall_seconds=90, guest_seconds=111))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('--debugger-run=29119', result.stdout)
        self.assertIn('--timeout-wall=90', result.stdout)
        self.assertIn('--timeout-emulated=111', result.stdout)

    def test_conflicting_input_unsupported_selections_and_input_aliases_reject(self):
        for update in (dict(press='1:0x4000:1'), dict(graphics='software'), dict(services='lle'),
                       dict(cpu_policy='jit'), dict(wall_seconds=-1), dict(guest_seconds=-1),
                       dict(debugger_port=-1), dict(debugger_port=1.5)):
            result = self.run_session(dict(self.session(), **update))
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertNotIn('adopted-host-entered', result.stdout)
        for output in ('entry_report', 'cpu_report', 'screenshots', 'dump_audio'):
            data = self.session()
            before = Path(data['image']).read_bytes()
            data[output] = ('2:' if output == 'screenshots' else '')+data['image']
            result = self.run_session(data)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertEqual(Path(data['image']).read_bytes(), before)

    def test_describe_does_not_start_or_cleanup_host(self):
        result = self.run_binary('entry', '--describe')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)['presentation'], 'windowed-no-application-navigation')
        self.assertNotIn('host-cleanup', result.stdout)

    def test_focus_keyboard_pad_disconnect_and_analog_mapping_without_device(self):
        result = self.run_binary('input')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_d3d11_copies_and_presents_each_completed_frame(self):
        result = self.run_binary('present')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_audio_boundary_forwards_samples_volume_resampling_and_clear(self):
        result = self.run_binary('audio', env={**os.environ, 'PSPLLR_UNATTENDED': '0'})
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_unattended_output_is_silent_while_audio_mix_and_consumption_continue(self):
        result = self.run_binary('audio', env={**os.environ, 'PSPLLR_UNATTENDED': '1'})
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_actual_window_events_release_on_focus_loss_and_alt_key_release(self):
        result = self.run_binary('events')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_d3d11_failure_rejects_without_app_fallback_or_restart(self):
        result = self.run_binary('graphics-error')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_post_ini_policy_restores_normal_audio_and_fixed_execution_selection(self):
        result = self.run_binary('config')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_actual_wasapi_constructor_failure_rejects_before_endpoint_access(self):
        result = self.run_binary('audio-failure')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('nullEnumerator=1; defaultFailure=0x00000000; namedFailure=0x00000000', result.stdout)


if __name__ == '__main__':
    unittest.main()
