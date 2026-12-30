# SPDX-License-Identifier: GPL-3.0-only
"""Compile owned admission/input/presentation boundaries without a window/device."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX, definition
from pspllr_window import API, INPUT, SDL_INPUT, WINDOW, QUALITY, FRAME, UNHANDLED_CPU_STOP, apply, session_cpp, _apply_raster_extent, _apply_image_dirty_accessor, _apply_image_aspect
from pspllr_mods import apply as apply_mods
from xmb_build import executable_name, git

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
        (cls.folder/'headless/PspllrWindowSDL.h').write_text(SDL_INPUT, encoding='utf-8')
        (cls.folder/'Core').mkdir()
        mod_header = apply_mods({}, cls.donor)['Core/PspllrMods.h']
        (cls.folder/'Core/PspllrMods.h').write_bytes(mod_header)
        (cls.folder/'Core/PspllrRenderQuality.h').write_text(QUALITY,encoding='utf-8')
        # Actual pure size rule; direct selection mutation is a calculation
        # driver, not a claim that an unsupported native parser admits SSAA.
        cls.compile('quality', '#include <cassert>\n#include "Core/PspllrRenderQuality.h"\n'+r'''
int main() {
    int scale=0;using PspllrRenderQuality::ScaleFor;
    assert(ScaleFor(960,544,16384,scale) && scale==1);
    PspllrMods::selection.internalResolution=4;
    assert(ScaleFor(960,544,16384,scale) && scale==4);
    PspllrMods::selection.internalResolution=1;PspllrMods::selection.supersampling=2;
    assert(ScaleFor(960,544,16384,scale) && scale==4);
    assert(ScaleFor(480,1088,16384,scale) && scale==8);
    assert(ScaleFor(5120,1440,16384,scale) && scale==22);
    assert(!ScaleFor(5120,1440,10800,scale)); // 480 fits, the actual 512 stride does not.
    assert(ScaleFor(7680,2160,16384,scale) && scale==32);
    assert(!ScaleFor(7681,2160,16384,scale));
    assert(!ScaleFor(0,272,16384,scale) && !ScaleFor(480,0,16384,scale));
    assert(!ScaleFor(2147483647,2147483647,16384,scale));
    PspllrMods::selection.supersampling=1;
    PspllrMods::selection.widescreen=true;
    PspllrMods::selection.aspect=PspllrMods::Aspect::Ratio32_9;
    const int base=PspllrRenderQuality::BaseWidthFor(1920,540);
    assert(base==968 && ScaleFor(1920,540,16384,scale) && scale==1);
    assert(PspllrRenderQuality::RasterWidth(480,scale,base)==968);
    assert(PspllrRenderQuality::RasterWidth(512,scale,base)==1033);
    assert(!ScaleFor(1920,540,1032,scale) && ScaleFor(1920,540,1033,scale));
    PspllrMods::selection.supersampling=2;
    assert(ScaleFor(1920,540,16384,scale) && scale==4);
    assert(PspllrRenderQuality::RasterWidth(480,scale,base)>=1920*2 && 272*scale>=540*2);
    // Resolve against the proposed frame size, not an old drawable snapshot.
    PspllrMods::selection.aspect=PspllrMods::Aspect::Adaptive;
    assert(PspllrRenderQuality::BaseWidthFor(960,544)==480);
    assert(PspllrRenderQuality::BaseWidthFor(1920,540)==968);
    assert(ScaleFor(480,1088,16384,scale) && scale==8);
    PspllrMods::selection.widescreen=false;
    assert(PspllrRenderQuality::BaseWidthFor(1920,540)==480);
    assert(ScaleFor(5120,1440,16384,scale) && scale==22);
    return 0;
}
''')
        # Exercise the emitted VFB methods and actual blit coordinate block,
        # not a second implementation of their mapping policy. GPU resources
        # and guest memory are deliberately absent from this finite control.
        from xmb_build import git
        raster = {}
        _apply_raster_extent(raster, cls.donor, git)
        vfb_header = raster['GPU/Common/FramebufferManagerCommon.h'].decode()
        methods = '\n'.join(definition(vfb_header, '    '+marker) for marker in (
            'float ScaleX()', 'float ScaleY()', 'int RenderX(int', 'int RenderY(int',
            'float RenderXf(float', 'float RenderYf(float', 'bool IsScaled()'))
        fb_cpp = raster['GPU/Common/FramebufferManagerCommon.cpp'].decode()
        begin = fb_cpp.index('\tif (force1x) {', fb_cpp.index('void FramebufferManagerCommon::ResizeFramebufFBO('))
        end = fb_cpp.index('\n\tbool creating =', begin)
        allocation = fb_cpp[begin:end]
        # Replay the removed predicate on the SAME actual emitted allocation
        # bodies. This is the old wrong IR1 guard, not a mirrored allocator.
        old_allocation = allocation.replace('\tif (force1x) {',
            '\tif (force1x && g_Config.iInternalResolution != 1) {', 1)
        if allocation == old_allocation:
            raise AssertionError('Missing native-allocation guard operand')
        begin = fb_cpp.index('\tfloat srcXFactor = src->ScaleX();')
        end = fb_cpp.index('\n\tif (src == dst && srcX == dstX', begin)
        mapping = fb_cpp[begin:end]
        draw_cpp = raster['GPU/Common/Draw2D.cpp'].decode()
        uniform = definition(draw_cpp, 'struct Draw2DUB')+';\n'
        begin = draw_cpp.index('\tDraw2DUB ub;')
        end = draw_cpp.index('\n\tdraw_->BindPipeline', begin)
        uniform_init = draw_cpp[begin:end]
        texture_cpp = raster['GPU/Common/TextureCacheCommon.cpp'].decode()
        begin = texture_cpp.index('\tint x = vfb->RenderX(gstate_c.curTextureXOffset);')
        end = texture_cpp.index('\n\n\tbool retval;', begin)
        texture_bounds = texture_cpp[begin:end]
        begin = fb_cpp.index('\tint x0 = 0;', fb_cpp.index('bool FramebufferManagerCommon::ReadFramebufferForDebug('))
        end = fb_cpp.index('\n\tbool flipY =', begin)
        debug_crop = fb_cpp[begin:end]
        cls.compile('raster', '#include <cassert>\n#include <cstddef>\n#include <cstdint>\n#include <array>\n#include "Core/PspllrMods.h"\n#include "Core/PspllrRenderQuality.h"\n'+r'''
using u16=uint16_t;
struct VFB {
    uint16_t bufferWidth=512,bufferHeight=272,renderWidth=512,renderHeight=272;
    uint8_t renderScaleFactor=1;
    int Format(int) const { return 4; }
'''+methods+r'''
};
struct { int iInternalResolution=1; } g_Config;
float renderWidth_=480,renderScaleFactor_=1;
void Allocate(VFB *vfb,bool force1x) {
'''+allocation+r'''
}
void OldGuardAllocate(VFB *vfb,bool force1x) {
'''+old_allocation+r'''
}
int BufferFormatBytesPerPixel(int format) { return format; }
struct TextureState {
    int width=2,height=2;
    int getTextureWidth(int) const { return width; }
    int getTextureHeight(int) const { return height; }
} gstate;
struct { int curTextureXOffset=0,curTextureYOffset=0; } gstate_c;
std::array<int,6> TextureBounds(VFB *vfb) {
'''+texture_bounds+r'''
    return {x,y,desiredW,desiredH,w,h};
}
bool DebugCrop(VFB *vfb,int x,int y,int cropW,int cropH,int limitScale,std::array<int,4> &out) {
    int w=limitScale?vfb->bufferWidth*limitScale:vfb->renderWidth;
    int h=limitScale?vfb->bufferHeight*limitScale:vfb->renderHeight;
    bool useBufferedRendering_=true;
'''+debug_crop+r'''
    out={x0,y0,w,h};return true;
}
std::array<int,8> Map(VFB *src,VFB *dst,int srcX,int srcY,int dstX,int dstY,int w,int h,int bpp=0) {
    int channel=0;
'''+mapping+r'''
    return {srcX1,srcY1,srcX2,srcY2,dstX1,dstY1,dstX2,dstY2};
}
'''+uniform+r'''
struct Tex { int Width() {return 1;} int Height() {return 1;} };
Draw2DUB Uniform(int scaleFactor,float scaleFactorX) {
    Tex *tex=nullptr;float texW=1033,texH=272;
'''+uniform_init+r'''
    return ub;
}
int main() {
    static_assert(sizeof(Draw2DUB)==24 && offsetof(Draw2DUB,scaleFactor)==8 && offsetof(Draw2DUB,scaleFactorX)==12);
    // Native/off IR1 remains identical for both force values. Non-forced
    // allocation also remains identical for horizontal-wide and SSAA rasters.
    for (const auto &sample : {std::array<int,4>{480,1,512,272},
                              std::array<int,4>{968,1,1033,272},
                              std::array<int,4>{1920,4,2048,1088}}) {
        renderWidth_=float(sample[0]);renderScaleFactor_=float(sample[1]);
        VFB current,old;
        Allocate(&current,false);OldGuardAllocate(&old,false);
        assert(current.renderWidth==sample[2] && current.renderHeight==sample[3]);
        assert(current.renderWidth==old.renderWidth && current.renderHeight==old.renderHeight &&
               current.renderScaleFactor==old.renderScaleFactor);
        current=VFB{};old=VFB{};
        Allocate(&current,true);OldGuardAllocate(&old,true);
        assert(current.renderWidth==512 && current.renderHeight==272 && current.renderScaleFactor==1);
        if(sample[1]==1 && sample[0]==480) {
            assert(current.renderWidth==old.renderWidth && current.renderHeight==old.renderHeight &&
                   current.renderScaleFactor==old.renderScaleFactor);
        } else {
            assert(old.renderWidth==sample[2] && old.renderHeight==sample[3]);
            assert(old.renderWidth!=512 || old.renderHeight!=272); // Reproduced old force1x bug.
        }
    }
    for(int scale=1;scale<=8;++scale) {
        VFB native;native.renderScaleFactor=scale;
        native.renderWidth=512*scale;native.renderHeight=272*scale;
        assert(native.IsScaled()==(scale!=1));
        for(int x=-7;x<512;++x) {
            assert(native.RenderX(x)==x*scale && native.RenderY(x)==x*scale);
            auto r=Map(&native,&native,x,3,x+1,4,7,9);
            assert((r==std::array<int,8>{x*scale,3*scale,(x+7)*scale,12*scale,(x+1)*scale,4*scale,(x+8)*scale,13*scale}));
        }
        const auto u=Uniform(scale,0);
        assert(u.scaleFactor==scale && u.scaleFactorX==scale);
    }
    // Native/off retains the scalar even for a format-alias clone with an
    // odd raster width, matching the donor's previous arithmetic exactly.
    VFB alias;alias.bufferWidth=128;alias.renderWidth=257;alias.renderScaleFactor=2;
    assert(alias.RenderX(100)==200 && alias.ScaleX()==2);
    // ReformatFramebuffer may halve an odd 257-column source to 128 logical
    // columns while its 2x raster becomes 257. Texture debug historically clips
    // at 128*2; framebuffer debug separately clips against the actual 257 FBO.
    alias.bufferHeight=64;alias.renderHeight=128;
    gstate_c.curTextureXOffset=127;gstate_c.curTextureYOffset=63;
    auto bounds=TextureBounds(&alias);
    assert((bounds==std::array<int,6>{254,126,4,4,2,2}));
    std::array<int,4> crop;
    assert(DebugCrop(&alias,127,63,2,2,0,crop));
    assert((crop==std::array<int,4>{254,126,3,2}));
    PspllrMods::selection.widescreen=true;
    VFB wide,native;wide.renderWidth=1033;
    assert(wide.IsScaled() && wide.ScaleY()==1 && wide.RenderX(512)==1033);
    for(int x=0;x<511;++x) {
        auto left=Map(&wide,&native,x,0,x,0,1,1);
        auto right=Map(&wide,&native,x+1,0,x+1,0,1,1);
        assert(left[0]==wide.RenderX(x) && left[2]==wide.RenderX(x+1));
        assert(left[2]==right[0] && left[4]==x && left[6]==x+1);
        assert(left[1]==0 && left[3]==1);
    }
    // A non-power-of-two logical width exposes float-to-int edge drift.
    wide.bufferWidth=480;wide.renderWidth=500;
    assert(DebugCrop(&wide,120,0,1,1,0,crop));
    assert((crop==std::array<int,4>{125,0,1,1}));
    assert(DebugCrop(&wide,120,0,1,1,1,crop));
    assert((crop==std::array<int,4>{120,0,1,1}));
    wide.renderWidth=635;
    for(int x=0;x<480;++x) {
        auto r=Map(&wide,&native,x,0,0,0,1,1);
        assert(r[0]==int(int64_t(x)*635/480) && r[2]==int(int64_t(x+1)*635/480));
        r=Map(&wide,&native,x,0,0,0,1,1,2);
        assert(r[0]==int(int64_t(x)*635*2/(480*4)));
    }
    wide.bufferWidth=512;wide.renderWidth=1033;
    const auto u=Uniform(1,wide.ScaleX());
    assert(u.scaleFactor==1 && u.scaleFactorX==wide.ScaleX());
    // The existing rect-to-linear shader must recover both logical axes.
    assert(u.texSizeX/u.scaleFactorX==512 && u.texSizeY/u.scaleFactor==272);
    return 0;
}
''')
        candidate = os.environ.get('PSPLLR_WINDOW_TRANSFORMED_ROOT')
        if candidate:
            selected = Path(candidate)
            files = {name:(selected/name).read_bytes() for name in (
                'headless/Headless.cpp', 'Windows/GPU/D3D11Context.cpp', 'Windows/WASAPIContext.cpp')}
        else:
            base = (Path(base_path)/'headless/Headless.cpp').read_bytes()
            files = apply({'headless/Headless.cpp': base}, cls.donor)
        cls.transformed = files['headless/Headless.cpp'].decode()
        stop = UNHANDLED_CPU_STOP
        cls.compile('cpu-stop', '#include <cassert>\n#include <cstdio>\n'
            'enum { CORE_RUNNING_CPU, CORE_STEPPING_CPU };\n'
            'struct Stop { int reason=1; unsigned relatedAddress=124; };\n'
            'static Stop Core_GetSteppingReason() { return {}; }\n'
            'static const char *BreakReasonToString(int) { return "memory.exception"; }\n'
            'struct CPU { unsigned pc=0x08960b04; } cpu; static CPU *currentMIPS=&cpu;\n'
            'static bool Evaluate(int coreState,bool debugger) {\n'
            'struct { bool debugger; } opt{debugger}; bool passed=true; do {\n'+stop+
            '\n} while(false); return passed; }\n'
            'int main() { assert(!Evaluate(CORE_STEPPING_CPU,false));\n'
            'assert(Evaluate(CORE_STEPPING_CPU,true)); assert(Evaluate(CORE_RUNNING_CPU,false)); }\n')
        assert cls.transformed.index('g_Config.bEnableSound = true; // Owned default;') < cls.transformed.index('g_Config.LoadAppendedConfig(false)')
        cls.compile('entry', '#include <cstdio>\n#include "Core/PspllrMods.h"\n#define PPSSPP_PLATFORM(x) 0\n'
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
            'auto padOnly=input.Read(&pad,false); assert(padOnly.buttons==(CTRL_CROSS|CTRL_START));\n'
            'auto disabled=input.Read(nullptr,false); assert(!disabled.buttons && !disabled.x && !disabled.y);\n'
            'assert(a.x==-1 && a.y==1);\n'
            'input.Key(VK_RIGHT,false,0); assert(!(input.Read(&pad).buttons&CTRL_RIGHT));\n'
            'input.Key(VK_SHIFT,true,0x36); assert(input.Read(nullptr).buttons&CTRL_SELECT);\n'
            'input.Focus(false); auto b=input.Read(&pad); assert(!b.buttons && !b.x && !b.y);\n'
            'input.Focus(true); assert(input.Read(nullptr).buttons==0);\n'
            'input.Key(\'L\',true,0); input.Key(\'I\',true,0); auto c=input.Read(&pad); assert(c.x==1 && c.y==1);\n'
            'assert(Input::Axis(0)==0 && Input::Axis(XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE)==0);\n'
            'assert(Input::PadButtons(0xffff)==(CTRL_MASK_DPAD|CTRL_MASK_ACTION|CTRL_MASK_TRIGGER|CTRL_START|CTRL_SELECT));\n'
            'input.Key(900,true,0); input.Key(\'L\',false,0); input.Key(\'I\',false,0);\n'
            'auto d=input.Read(nullptr); assert(!d.x && !d.y); return 0; }\n')
        # Execute the actual portable SDL owner and mapping against explicit
        # function-table doubles. No DLL, physical device or window is opened.
        cls.compile('sdl-input', '#include <cassert>\n#include <cstring>\n'
            '#include "headless/PspllrWindowInput.h"\n#include "headless/PspllrWindowSDL.h"\n'+r'''
using namespace PspllrWindow;
struct Device { const char *guid,*path; bool present=true,connected=true; };
Device devices[]={{"030000004c050000e60c000000007200","other-usb-path"},
                  {"030000004c050000e60c000000007200","selected-usb-path"}};
int initialized=0,quit=0,opened=0,closed=0,buttons=0,pumps=0,updates=0;
bool failInit=false,failHint=false;
int Init(uint32_t flags) {assert(flags==0x2000);++initialized;return failInit?-1:0;}
void Quit(uint32_t flags) {assert(flags==0x2000);++quit;}
int Hint(const char *name,const char *value,int priority) {
    assert(!strcmp(name,"SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS") && !strcmp(value,"1") && priority==2);
    return !failHint;
}
int Events(int state) {assert(state==0);return 0;}
void Pump() {++pumps;} void Update() {++updates;}
int Count() {return 2;} int IsController(int i) {return devices[i].present;}
SDLGuid Guid(int i) {SDLGuid g{};g.data[0]=(unsigned char)i;return g;}
void GuidText(SDLGuid g,char *p,int n) {assert(n==33);std::memcpy(p,devices[g.data[0]].guid,33);}
const char *Path(int i) {return devices[i].path;}
void *Open(int i) {assert(devices[i].present);++opened;return &devices[i];}
int Attached(void *p) {return static_cast<Device *>(p)->connected;}
void Close(void *) {++closed;}
unsigned char Button(void *p,int i) {
    assert(p==&devices[1]);++buttons;return i==0||i==2||i==14;
}
int16_t Axis(void *p,int i) {assert(p==&devices[1]);return i==0?32767:-32768;}
int main() {
    SDLApi api;api.init=Init;api.quit=Quit;api.hint=Hint;api.controllerEvents=Events;api.joystickEvents=Events;
    api.pump=Pump;api.update=Update;api.count=Count;api.isController=IsController;api.guid=Guid;api.guidText=GuidText;
    api.path=Path;api.open=Open;api.attached=Attached;api.close=Close;api.button=Button;api.axis=Axis;
    SDLController controller;
    auto missing=api;missing.path=nullptr;assert(!controller.Init(missing) && !initialized);
    failHint=true;assert(!controller.Init(api) && !initialized);failHint=false;
    failInit=true;assert(!controller.Init(api) && initialized==1 && quit==1);failInit=false;
    assert(controller.Init(api) && initialized==2);
    assert(!controller.Read(devices[1].guid,"").connected && !opened);
    assert(!controller.Read(devices[1].guid,"missing-path").connected && !opened);
    auto state=controller.Read(devices[1].guid,devices[1].path);
    assert(state.connected && opened==1 && buttons==15 && pumps==updates);
    auto mapped=Input::GameController(state.buttons.data(),state.x,state.y);
    assert(mapped.buttons==(CTRL_CROSS|CTRL_SQUARE|CTRL_RIGHT) && mapped.x==1 && mapped.y==1);
    Input input;input.Focus(true);auto sample=input.ReadMapped(&mapped,false);
    assert(sample.buttons==mapped.buttons);input.Focus(false);sample=input.ReadMapped(&mapped,false);
    assert(!sample.buttons && !sample.x && !sample.y);
    devices[1].connected=devices[1].present=false;
    state=controller.Read(devices[1].guid,devices[1].path);
    assert(!state.connected && closed==1 && opened==1); // Same GUID other path is NOT substituted.
    devices[1].connected=devices[1].present=true;
    assert(controller.Read(devices[1].guid,devices[1].path).connected && opened==2);
    controller.Shutdown();assert(closed==2 && quit==2);controller.Shutdown();assert(quit==2);
    assert(!controller.Read(devices[1].guid,devices[1].path).connected);
    return 0;
}
''')
        # Actual fixed-path loader body; OS loading and initialization are
        # explicit spies. No DLL is opened and no SDL subsystem starts here.
        cls.compile('sdl-loader', '#include <windows.h>\n#include <cassert>\n#include <cstdio>\n#include <cwchar>\n'
            '#include <filesystem>\n#include <iterator>\n#include <string>\n#include <vector>\n'
            '#include "headless/PspllrWindowSDL.h"\n'+r'''
using namespace PspllrWindow;
namespace PspllrMods {enum class InputSource { Gamepad,SDL };
    struct Selection {InputSource inputSource=InputSource::SDL;} selection;
    const Selection &Get(){return selection;}}
bool unattended=false,missingPath=false;int loads=0,frees=0,inits=0,sdlConnected=-1;
HMODULE sdlModule=nullptr;std::vector<std::wstring> paths;
struct Controller {bool Init(const SDLApi &api) {++inits;return api.Complete();}} sdlController;
DWORD Module(HMODULE,wchar_t *out,DWORD n) {
    const wchar_t *path=L"C:\\Owned\\PSPLLR.exe";assert(n>std::wcslen(path));
    std::wcscpy(out,path);return DWORD(std::wcslen(path));
}
HMODULE Load(const wchar_t *path,HANDLE,DWORD flags) {
    assert(flags==(LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32));
    ++loads;paths.emplace_back(path);return loads%2?nullptr:(HMODULE)1;
}
FARPROC Proc(HMODULE,const char *name) {
    return missingPath&&!std::strcmp(name,"SDL_GameControllerPathForIndex")?nullptr:reinterpret_cast<FARPROC>(1);
}
BOOL Free(HMODULE) {++frees;return TRUE;}
#define GetModuleFileNameW Module
#define LoadLibraryExW Load
#define GetProcAddress Proc
#define FreeLibrary Free
'''+definition(WINDOW,'static bool InitSDLController()')+r'''
int main() {
    unattended=true;assert(InitSDLController() && !loads && !inits);
    unattended=false;PspllrMods::selection.inputSource=PspllrMods::InputSource::Gamepad;
    assert(InitSDLController() && !loads && !inits);
    PspllrMods::selection.inputSource=PspllrMods::InputSource::SDL;
    assert(InitSDLController() && loads==2 && inits==1);
    assert(paths[0]==L"C:\\Owned\\Launcher\\SDL2.dll" && paths[1]==L"C:\\Owned\\SDL2.dll");
    missingPath=true;assert(!InitSDLController() && loads==4 && frees==1 && !sdlModule);
    return 0;
}
''')
        cls.compile('input-poll', '#include <cassert>\n#include <cmath>\n#include <cstdio>\n#include <mutex>\n#include <string>\n'
            '#include "headless/PspllrWindowInput.h"\n#include "headless/PspllrWindowSDL.h"\n'+r'''
using namespace PspllrWindow;
namespace PspllrMods {
enum class InputSource { Auto,Keyboard,Gamepad,Disabled,SDL };
struct Selection {InputSource inputSource=InputSource::SDL;int gamepadIndex=2;
    std::string controllerGuid="selected-guid",controllerPath="selected-path";} selection;
const Selection &Get() {return selection;}
}
Input input;u32 previous=0;bool unattended=false,focused=true,iconic=false;
HWND window=(HWND)1;
BOOL Iconic(HWND) {return iconic;} HWND Foreground() {return focused?window:nullptr;}
#define IsIconic Iconic
#define GetForegroundWindow Foreground
bool Events() {return true;}
int padCalls=0,sdlCalls=0,guestCalls=0,releases=0,audioFrames=0,sdlConnected=-1;
u32 guest=0;
DWORD WINAPI Pad(DWORD index,XINPUT_STATE *state) {
    assert(index==2);++padCalls;state->Gamepad.wButtons=XINPUT_GAMEPAD_A;
    state->Gamepad.sThumbLX=32767;state->Gamepad.sThumbLY=32767;return ERROR_SUCCESS;
}
auto getPad=&Pad;
struct SDLSpy {SDLState state;
    SDLState Read(const std::string &guid,const std::string &path) {
        assert(guid=="selected-guid"&&path=="selected-path");++sdlCalls;return state;
    }
} sdlController;
struct Audio {void FrameUpdate(bool x) {assert(x);++audioFrames;}} audioValue,*audio=&audioValue;
void __CtrlUpdateButtons(u32 buttons,u32 up) {++guestCalls;guest=buttons;releases=int(up);}
enum {CTRL_ANALOG_X,CTRL_ANALOG_Y};
struct {u8 analog[2][2];} ctrlCurrent;std::mutex ctrlMutex;
u8 clamp_u8(int i) {return i>255?255:i<0?0:(u8)i;}
'''+definition((cls.donor/'Core/HLE/sceCtrl.cpp').read_text(encoding='utf-8'),'void __CtrlSetAnalogXY(')+r'''
// What a title reads: 0 is up and left.
const u8 &guestX=ctrlCurrent.analog[0][0],&guestY=ctrlCurrent.analog[0][1];
'''+definition(WINDOW,'bool Poll()')+r'''
int main() {
    sdlController.state.connected=true;sdlController.state.buttons[0]=1;
    sdlController.state.x=32767;sdlController.state.y=-32768;
    assert(Poll() && guest==CTRL_CROSS && guestX==255 && guestY==0 && !padCalls);
    focused=false;assert(Poll() && !guest && releases==CTRL_CROSS && guestX==128 && guestY==128);
    focused=true;sdlController.state.connected=false;assert(Poll() && !guest);
    sdlController.state.connected=true;assert(Poll() && guest==CTRL_CROSS);
    unattended=true;const int calls=guestCalls,reads=sdlCalls;
    assert(Poll() && guestCalls==calls && sdlCalls==reads && !padCalls); // Script input untouched.
    unattended=false;PspllrMods::selection.inputSource=PspllrMods::InputSource::Gamepad;
    assert(Poll() && padCalls==1 && sdlCalls==reads && guest==CTRL_CROSS && guestY==0);
    PspllrMods::selection.inputSource=PspllrMods::InputSource::Auto;
    input.Key('Z',true,0);assert(Poll() && guest==(CTRL_CROSS|CTRL_SQUARE));
    PspllrMods::selection.inputSource=PspllrMods::InputSource::Keyboard;
    assert(Poll() && guest==CTRL_SQUARE && padCalls==2);
    PspllrMods::selection.inputSource=PspllrMods::InputSource::Disabled;
    assert(Poll() && !guest && guestX==128 && guestY==128 && padCalls==2);
    return 0;
}
''')
        # Actual image field/methods, selected-VFB preparation and color-copy
        # metadata branches. GPU allocation/draw/FindDisplayVFB are explicit
        # driver doubles; no pixel/hardware or whole-renderer proof is claimed.
        image_files = _apply_image_aspect(dict(raster), cls.donor, git)
        ih = image_files['GPU/Common/FramebufferManagerCommon.h'].decode()
        ic = image_files['GPU/Common/FramebufferManagerCommon.cpp'].decode()
        field = next(x.strip() for x in ih.splitlines() if x.strip().startswith('double pspllrSceneAspect ='))
        image_methods = '\n'.join(definition(ih, '    '+x) for x in (
            'void SetRenderSceneAspect(', 'bool SceneWriteCoversImage(', 'void ResetRenderSceneAspectAfterClear('))
        prep = definition(ic, 'void FramebufferManagerCommon::PrepareCopyDisplayToOutput(')
        start = prep.index('    pspllrPreparedSceneAspect_ =')
        initial = prep[start:prep.index('\n\tDownloadFramebufferOnSwitch', start)]
        start = prep.index('\tu32 fbaddr = reallyDirty ?')
        selected = prep[start:prep.index('\n\tif (!vfb)', start)]
        assert selected.count('if (vfb) pspllrPreparedSceneAspect_ = vfb->pspllrSceneAspect;') == 1
        omitted = selected.replace('if (vfb) pspllrPreparedSceneAspect_ = vfb->pspllrSceneAspect;', '')
        start = ic.index('    if (channel == RASTER_COLOR && srcX1 <= 0')
        copy_metadata = ic[start:ic.index('\n\tif (useCopy)', start)]
        upload = definition(ic, 'void FramebufferManagerCommon::DrawPixels(')
        start = upload.index('            if (channel == RASTER_COLOR && SceneWriteCoversImage(')
        native_write = upload[start:upload.index('vfb->pspllrSceneAspect = 480.0 / 272.0;',start)+len('vfb->pspllrSceneAspect = 480.0 / 272.0;')]
        cls.compile('scene-layout', '#include <cassert>\n#include <cstdint>\n#include "Core/PspllrMods.h"\n'+r'''
using u32=uint32_t;
constexpr int GE_FORMAT_565=0, RASTER_COLOR=0, RASTER_DEPTH=1;
int BufferFormatBytesPerPixel(int format){return format==GE_FORMAT_565?2:4;}
struct VirtualFramebuffer {
    u32 fb_address=0x1000;int fb_stride=512;
    int width=480,height=272,bufferWidth=512,bufferHeight=272,fb_format=3;
    int FbStrideInBytes() const {return fb_stride*BufferFormatBytesPerPixel(fb_format);}
    int renderWidth=512,renderHeight=272,renderScaleFactor=1;
'''+field+'\n'+methods+r'''
};
struct DisplayLayoutConfig {bool bDisplayStretch=true;float fDisplayAspectRatio=7;};
'''+definition(ic,'static DisplayLayoutConfig PspllrImageLayout(')+'\n'+
            definition(ic,'static void PspllrObserveImageLayout(')+r'''
struct Manager {
    VirtualFramebuffer a,b,*currentRenderVfb_=&a;
    double pspllrPreparedSceneAspect_=480.0/272.0;
    u32 displayFramebufPtr_=0x1000,prevDisplayFramebufPtr_=0x1000;
    Manager(){b.fb_address=0x200000;}
    VirtualFramebuffer *FindDisplayVFB(u32 id,u32 *x,u32 *y) {
        *x=*y=0;return id==a.fb_address?&a:id==b.fb_address?&b:nullptr;
    }
'''+image_methods+r'''
    void NativeUpload(bool success,int channel,int dstX,int dstY,int width,int height) {
        auto *vfb=currentRenderVfb_;
        if (success) {
'''+native_write+r'''
        }
    }
    DisplayLayoutConfig Prepare(bool reallyDirty) {
        DisplayLayoutConfig config;u32 offsetX=0,offsetY=0;
'''+initial+'\n'+selected+r'''
        return imageConfig;
    }
    DisplayLayoutConfig LostImageMetadata(bool reallyDirty) {
        DisplayLayoutConfig config;u32 offsetX=0,offsetY=0;
'''+initial+'\n'+omitted+r'''
        return imageConfig;
    }
};
Manager manager;
struct GPU {Manager *GetFramebufferManagerCommon(){return &manager;}} gpuValue,*gpu=&gpuValue;
'''+definition(FRAME,'static void PspllrRecordImageSceneAspect(')+r'''
void CopyImage(VirtualFramebuffer *src,VirtualFramebuffer *dst,int channel,
        int srcX1,int srcY1,int srcX2,int srcY2,int dstX1,int dstY1,int dstX2,int dstY2) {
'''+copy_metadata+r'''
}
constexpr double Native=480.0/272.0,Wide=1492.0/600.0;
int main() {
    PspllrMods::selection.widescreen=true;PspllrMods::BeginFrame(1492,600);
    PspllrMods::SetSceneAspectSink(&PspllrRecordImageSceneAspect);
    assert(manager.a.pspllrSceneAspect==Native && manager.b.pspllrSceneAspect==Native);
    assert(PspllrMods::SetSceneAspect(Wide,true));assert(manager.a.pspllrSceneAspect==Wide);
    // Partial THROUGH Native-looking metadata is not whole-image replacement.
    assert(PspllrMods::SetSceneAspect(Native,false));assert(manager.a.pspllrSceneAspect==Wide);
    PspllrMods::BeginFrame(960,544); // No new marker; same image remains Wide.
    auto layout=manager.Prepare(true);
    assert(!layout.bDisplayStretch && layout.fDisplayAspectRatio==float(Wide/Native));
    // Actual source-selection omission reproduces the previous Native result.
    assert(manager.LostImageMetadata(true).fDisplayAspectRatio==1);
    assert(manager.Prepare(true).fDisplayAspectRatio==float(Wide/Native));
    // Render target A may differ from selected display target B.
    manager.displayFramebufPtr_=manager.b.fb_address;assert(manager.Prepare(true).fDisplayAspectRatio==1);
    manager.displayFramebufPtr_=manager.a.fb_address;assert(manager.Prepare(true).fDisplayAspectRatio==float(Wide/Native));
    manager.displayFramebufPtr_=manager.b.fb_address;assert(manager.Prepare(false).fDisplayAspectRatio==float(Wide/Native));
    // Partial/depth/masked clears and resized images preserve existing color.
    manager.ResetRenderSceneAspectAfterClear(false,true,0,0,512,272);
    manager.ResetRenderSceneAspectAfterClear(true,false,0,0,512,272);
    manager.ResetRenderSceneAspectAfterClear(true,true,0,0,240,272);
    assert(manager.a.pspllrSceneAspect==Wide);
    manager.a.bufferWidth=640;manager.a.renderWidth=640; // Resize alone preserves color.
    assert(manager.a.pspllrSceneAspect==Wide);
    manager.ResetRenderSceneAspectAfterClear(true,true,0,0,480,272);
    assert(manager.a.pspllrSceneAspect==Native); // Logical image, not backing padding.
    assert(PspllrMods::SetSceneAspect(Wide,true));
    manager.NativeUpload(false,RASTER_COLOR,0,0,480,272);
    manager.NativeUpload(true,RASTER_DEPTH,0,0,480,272);
    manager.NativeUpload(true,RASTER_COLOR,0,0,240,272);
    assert(manager.a.pspllrSceneAspect==Wide);
    manager.NativeUpload(true,RASTER_COLOR,0,0,480,272);
    assert(manager.a.pspllrSceneAspect==Native);
    assert(PspllrMods::SetSceneAspect(Wide,true));
    // An active offset display also needs its complete visible subrectangle.
    manager.displayFramebufPtr_=manager.prevDisplayFramebufPtr_=manager.a.fb_address+32*4;
    manager.NativeUpload(true,RASTER_COLOR,0,0,480,272);
    manager.ResetRenderSceneAspectAfterClear(true,true,0,0,480,272);
    assert(manager.a.pspllrSceneAspect==Wide);
    manager.ResetRenderSceneAspectAfterClear(true,true,0,0,512,272);
    assert(manager.a.pspllrSceneAspect==Native);
    manager.displayFramebufPtr_=manager.prevDisplayFramebufPtr_=manager.a.fb_address;
    assert(PspllrMods::SetSceneAspect(Wide,true));
    // Logical size can describe a recent small draw, while a displayed offset
    // still lies inside the larger backing image (actual FindDisplayVFB rule).
    manager.a.height=51;manager.a.bufferHeight=400;
    manager.displayFramebufPtr_=manager.prevDisplayFramebufPtr_=manager.a.fb_address+100*manager.a.FbStrideInBytes();
    manager.NativeUpload(true,RASTER_COLOR,0,0,480,51);
    manager.ResetRenderSceneAspectAfterClear(true,true,0,0,480,51);
    assert(manager.a.pspllrSceneAspect==Wide);
    manager.ResetRenderSceneAspectAfterClear(true,true,0,0,480,372);
    assert(manager.a.pspllrSceneAspect==Native);
    manager.a.height=manager.a.bufferHeight=272;
    manager.displayFramebufPtr_=manager.prevDisplayFramebufPtr_=manager.a.fb_address;
    assert(PspllrMods::SetSceneAspect(Wide,true));assert(manager.a.pspllrSceneAspect==Wide);
    // Full color copying inherits source image; depth and partial color do not.
    CopyImage(&manager.b,&manager.a,RASTER_DEPTH,0,0,480,272,0,0,480,272);
    CopyImage(&manager.b,&manager.a,RASTER_COLOR,0,0,240,272,0,0,240,272);
    assert(manager.a.pspllrSceneAspect==Wide);
    CopyImage(&manager.b,&manager.a,RASTER_COLOR,0,0,manager.b.RenderX(480),272,0,0,manager.a.RenderX(480),272);
    assert(manager.a.pspllrSceneAspect==Native);
    assert(PspllrMods::SetSceneAspect(Wide,true));
    assert(PspllrMods::SetSceneAspect(Native,true));assert(manager.a.pspllrSceneAspect==Native);
    manager.displayFramebufPtr_=0;assert(manager.Prepare(true).fDisplayAspectRatio==1); // RAM/video.
    manager.a.pspllrSceneAspect=Wide;manager.displayFramebufPtr_=manager.a.fb_address;
    PspllrMods::selection.widescreen=false;assert(manager.Prepare(true).fDisplayAspectRatio==1);
    PspllrMods::SetSceneAspectSink(nullptr);
    return 0;
}
''')
        # The actual new accessor is non-destructive; conservative base
        # behavior keeps other/portable backends native for unmarked images.
        image_files = _apply_image_dirty_accessor({}, cls.donor)
        cls.compile('image-dirty', '#include <cassert>\nstruct Base {\n'+
            definition(image_files['GPU/GPUCommon.h'].decode(), 'virtual bool CurFramebufferDirty() const')+
            '\n};\nstruct Hardware : Base {bool curFramebufferDirty_=false;\n'+
            definition(image_files['GPU/GPUCommonHW.h'].decode(), 'bool CurFramebufferDirty() const override')+r'''
};
int main() {
    Base fallback;Hardware hardware;
    assert(fallback.CurFramebufferDirty());
    assert(!hardware.CurFramebufferDirty() && !hardware.CurFramebufferDirty());
    hardware.curFramebufferDirty_=true;
    assert(hardware.CurFramebufferDirty() && hardware.CurFramebufferDirty());
    return 0;
}
''')
        # Execute the actual transformed per-frame copy + EndDrawFrame on ordered
        # GPU/draw spies. This detects a host that presents only at shutdown.
        start = cls.transformed.index('\t\t\t\tif (gpu) {\n\t\t\t\t\tif (PspllrMods::Get().widescreen) {')
        end = cls.transformed.index('\n\t\t\t\tdraw->BeginFrame', start)
        per_frame = cls.transformed[start:end]
        legacy_scene = 'PspllrApplyScenePresentation();' in per_frame
        cls.compile('present', ('#define LEGACY_SCENE '+str(int(legacy_scene))+'\n')+r'''
#include <cassert>
int order=0;
namespace PspllrMods {
struct Selection { bool widescreen=false; } selection;
const Selection &Get() { return selection; }
}
int front() { return PspllrMods::Get().widescreen ? (LEGACY_SCENE ? 3 : 2) : 0; }
int consumedScene=0;
void PspllrApplyScenePresentation();
enum class GPUBackend { DIRECT3D11,VULKAN,OPENGL,METAL };
GPUBackend GetGPUBackend() { return GPUBackend::DIRECT3D11; }
enum class DeviceOrientation { Landscape };
enum class RPAction { CLEAR,DONT_CARE };
struct Actions { RPAction a,b,c; };
struct Config { int layout=0;int GetDisplayLayoutConfig(DeviceOrientation) { return layout; } } g_Config;
struct GPU {
void FlushPendingDrawing() { assert(PspllrMods::Get().widescreen && order++==0); }
void Flush() { assert(PspllrMods::Get().widescreen && order++==1);consumedScene=7; }
void PrepareCopyDisplayToOutput(int layout) {
    assert(order++==front());assert(layout==(PspllrMods::Get().widescreen && LEGACY_SCENE ? 7 : 0));
}
void CopyDisplayToOutput(int layout) { assert(order++==front()+2 && layout==g_Config.layout); }
} gpuValue,*gpu=&gpuValue;
void PspllrApplyScenePresentation() {
    if(PspllrMods::Get().widescreen) { assert(order++==2);g_Config.layout=consumedScene; }
}
namespace Draw { enum class PresentMode { FIFO,IMMEDIATE }; struct DrawContext {
int GetPrimarySwapchain() { return 0; }
void BindFramebufferAsRenderTarget(int,Actions,const char *) { assert(order++==front()+1); }
void EndFrame() { assert(order++==front()+4); }
void Present(PresentMode mode) { assert(mode==PresentMode::IMMEDIATE && order++==front()+6); } }; }
struct FrameTiming {
void ComputePresentMode(Draw::DrawContext *,bool fast) { assert(!fast && order++==front()+3); }
void PostSubmit() { assert(order++==front()+5); }
Draw::PresentMode PresentMode() const { return Draw::PresentMode::IMMEDIATE; }
} g_frameTiming;
'''+definition(cls.transformed, 'static void EndDrawFrame(')+
            '\nint main() { for(int wide=0;wide!=2;++wide) {\n'
            'PspllrMods::selection.widescreen=wide!=0;order=0;consumedScene=g_Config.layout=0;\n'
            'Draw::DrawContext value; auto *draw=&value;\n'+per_frame+
            '\nassert(order==(wide ? (LEGACY_SCENE ? 10 : 9) : 7)); } return 0; }\n')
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
        cls.compile('events', '#include <cassert>\n#include <mutex>\n#include "headless/PspllrWindowInput.h"\n'
            'using PspllrWindow::Input; static Input input; static bool closing=false;\n'
            'static bool resizePending=false,fullscreen=false; static int drawableWidth=960,drawableHeight=544,toggles=0;\n'
            'static HWND window=(HWND)1; static bool iconic=false; static int clientWidth=1920,clientHeight=540;\n'
            'static std::mutex requestMutex; static int requestedWidth=0,requestedHeight=0;\n'
            'static BOOL IconicSpy(HWND) {return iconic;}\n#define IsIconic IconicSpy\n'
            'static BOOL ClientSpy(HWND,RECT *r) {*r={0,0,clientWidth,clientHeight};return TRUE;}\n#define GetClientRect ClientSpy\n'
            'namespace PspllrMods { struct Selection { bool resizable=true; }; static Selection selection; const Selection &Get() {return selection;} }\n'
            'static void ToggleFullscreen() {++toggles;}\n'
            'static BOOL ResizeSpy(HWND,HWND,int,int,int,int,UINT) {return TRUE;}\n'
            '#define SetWindowPos ResizeSpy\n'
            'static LRESULT DefWindowProcSpy(HWND,UINT,WPARAM,LPARAM) { return 73; }\n'
            '#define DefWindowProc DefWindowProcSpy\n'+definition(WINDOW, 'bool TakeResize(')+'\n'+definition(WINDOW, 'bool RequestResize(')+'\n'+definition(WINDOW, 'static LRESULT CALLBACK WindowProc(')+r'''
int main() {
WindowProc(nullptr,WM_SETFOCUS,0,0); WindowProc(nullptr,WM_KEYDOWN,'X',0);
assert(input.Read(nullptr).buttons==CTRL_CROSS);
assert(WindowProc(nullptr,WM_SYSKEYUP,'X',0)==73); assert(!input.Read(nullptr).buttons);
WindowProc(nullptr,WM_KEYDOWN,VK_RIGHT,0); WindowProc(nullptr,WM_KILLFOCUS,0,0);
assert(!input.Read(nullptr).buttons); WindowProc(nullptr,WM_SETFOCUS,0,0);
WindowProc(nullptr,WM_SIZE,SIZE_RESTORED,MAKELPARAM(1920,540));
assert(resizePending && drawableWidth==1920 && drawableHeight==540);
WindowProc(nullptr,WM_SIZE,SIZE_MINIMIZED,0);
assert(!resizePending && drawableWidth==1920 && drawableHeight==540);
int width=0,height=0; resizePending=true; iconic=true;
assert(!TakeResize(width,height) && resizePending);
iconic=false; clientWidth=0; clientHeight=0;
assert(!TakeResize(width,height) && resizePending);
clientWidth=2560; clientHeight=720;
assert(TakeResize(width,height) && !resizePending && width==2560 && height==720);
assert(!RequestResize(0,540) && !RequestResize(1920,0) && !RequestResize(8193,540));
PspllrMods::selection.resizable=false; assert(RequestResize(1920,540)); // No resize mod gate remains.
resizePending=true;clientWidth=1280;clientHeight=720;
assert(TakeResize(width,height) && width==1280 && height==720);
PspllrMods::selection.resizable=true;
assert(RequestResize(1920,540) && requestedWidth==1920 && requestedHeight==540);
assert(!resizePending && drawableWidth==1280 && drawableHeight==720); // Queue cannot fake consumption.
WindowProc(nullptr,WM_KEYDOWN,VK_F11,0); assert(toggles==1);
WindowProc(nullptr,WM_KEYDOWN,VK_F11,1LL<<30); assert(toggles==1);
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
        cls.compile('config', '#include <cassert>\n#include <vector>\n'
            '#include "Core/PspllrMods.h"\n'
            'constexpr int VOLUMEHI_FULL=100; enum class CPUCore { INTERPRETER=3 };\n'
            'struct Config { bool bFuncReplacements=true,bVertexDecoderJit=true,bEnableSound=false,bDumpAudio=true;\n'
            'int iDisableHLE=73,iForceEnableHLE=97,iCpuCore=99,iGameVolume=17,iReverbVolume=23,iInternalResolution=1;\n'
            'std::vector<std::string> vPostShaderNames; } g_Config;\n'
            'int main() {\n'+config+'\n'
            'assert(!g_Config.bFuncReplacements && !g_Config.bVertexDecoderJit);\n'
            'assert(!g_Config.iDisableHLE && !g_Config.iForceEnableHLE && g_Config.iCpuCore==3);\n'
            'assert(!g_Config.bEnableSound && !g_Config.bDumpAudio);\n'
            'assert(g_Config.iGameVolume==17 && g_Config.iReverbVolume==23); return 0; }\n')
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

    def test_unhandled_guest_stop_is_failure_and_debugger_stop_is_retained(self):
        result = self.run_binary('cpu-stop')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('memory.exception pc=08960b04 related=0000007c', result.stderr)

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

    def test_actual_sdl_exact_device_mapping_disconnect_and_lifetime(self):
        result = self.run_binary('sdl-input')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_actual_sdl_loader_fixed_paths_and_unattended_skip(self):
        result = self.run_binary('sdl-loader')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_actual_poll_sdl_focus_unattended_and_legacy_xinput(self):
        result = self.run_binary('input-poll')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_non_destructive_pending_image_accessor_and_portable_default(self):
        result = self.run_binary('image-dirty')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_native_letterbox_clears_retained_stretch_after_wide(self):
        result = self.run_binary('scene-layout')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_d3d11_copies_and_presents_each_completed_frame(self):
        result = self.run_binary('present')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_actual_quality_rule_covers_tall_output_ir_minimum_and_stride_caps(self):
        result = self.run_binary('quality')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_actual_vfb_blit_axes_native_identity_and_feedback_uniform_layout(self):
        result = self.run_binary('raster')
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

    def test_post_ini_policy_preserves_explicit_audio_and_fixes_execution_selection(self):
        result = self.run_binary('config')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_actual_wasapi_constructor_failure_rejects_before_endpoint_access(self):
        result = self.run_binary('audio-failure')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('nullEnumerator=1; defaultFailure=0x00000000; namedFailure=0x00000000', result.stdout)


if __name__ == '__main__':
    unittest.main()
