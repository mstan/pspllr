# SPDX-License-Identifier: GPL-3.0-only
"""Linux SDL3/OpenGL counterpart of the owned session window host.

Apply to the same frozen owned-window source map used by the Windows build.
The adopted graphics/core/resampler implementations keep their own notices.
"""
from pathlib import Path

HOST = 'pspllr-sdl3-linux-session-v1'

WINDOW = r'''
// SPDX-License-Identifier: GPL-3.0-only
// Owned SDL3 platform boundary; the adopted core and resampler keep their notices.
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include "headless/PspllrWindow.h"
#include "Core/PspllrMods.h"
#include "Core/Config.h"
#include "Core/HLE/sceCtrl.h"
#include "Core/HW/StereoResampler.h"
#include "Common/GPU/GraphicsContext.h"

namespace PspllrWindow {
static SDL_Window *window = nullptr;
static SDL_Gamepad *pad = nullptr;
static SDL_AudioStream *audio = nullptr;
static std::unique_ptr<StereoResampler> resampler;
static std::mutex audioMutex, snapshotMutex;
static std::thread::id videoThread;
static std::atomic<bool> closing{false}, showPending{false}, audioFailed{false};
static std::atomic<int> periodFrames{0};
static bool resizePending = false, focused = false;
static int physicalWidth = 960, physicalHeight = 544, requestedWidth = 0, requestedHeight = 0;
static std::array<bool, SDL_SCANCODE_COUNT> keys{};
static u32 buttons = 0, previous = 0;
static float analogX = 0.0f, analogY = 0.0f;
static const bool unattended = [] {
    const char *value = std::getenv("PSPLLR_UNATTENDED");
    return value && value[0] == '1' && value[1] == '\0';
}();
bool Unattended() { return unattended; }
bool Failed() { return audioFailed.load(); }
static float Axis(Sint16 value) {
    constexpr int dead = 7849;
    if (value >= -dead && value <= dead) return 0.0f;
    return value > 0 ? float(value-dead)/float(32767-dead) : float(value+dead)/float(32768-dead);
}
static void RefreshSize() {
    int width=0,height=0;
    if (window && !(SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED) &&
            SDL_GetWindowSizeInPixels(window,&width,&height) && width>0 && height>0) {
        std::lock_guard<std::mutex> lock(snapshotMutex);
        if (width!=physicalWidth || height!=physicalHeight) resizePending=true;
        physicalWidth=width;physicalHeight=height;
    }
}
bool RequestResize(int width,int height) {
    if (width<=0 || height<=0 || width>8192 || height>8192) return false;
    std::lock_guard<std::mutex> lock(snapshotMutex);
    requestedWidth=width;requestedHeight=height;return true;
}
bool TakeResize(int &width,int &height) {
    std::lock_guard<std::mutex> lock(snapshotMutex);
    if (!resizePending) return false;
    width=physicalWidth;height=physicalHeight;resizePending=false;return true;
}
static void SelectPad() {
    const auto &selection=PspllrMods::Get();
    const bool wanted=!unattended && selection.inputSource!=PspllrMods::InputSource::Disabled &&
        selection.inputSource!=PspllrMods::InputSource::Keyboard;
    if (pad && (!wanted || !SDL_GamepadConnected(pad))) { SDL_CloseGamepad(pad);pad=nullptr; }
    if (!wanted || pad) return;
    int count=0;SDL_JoystickID *ids=SDL_GetGamepads(&count);
    for (int i=0;ids && i<count;++i) {
        if (selection.inputSource==PspllrMods::InputSource::SDLController) {
            char guid[33]{};SDL_GUIDToString(SDL_GetGamepadGUIDForID(ids[i]),guid,sizeof(guid));
            const char *path=SDL_GetGamepadPathForID(ids[i]);
            if (selection.controllerGuid!=guid || (!selection.controllerPath.empty() &&
                    (!path || selection.controllerPath!=path))) continue;
        } else if (i!=selection.gamepadIndex) continue;
        pad=SDL_OpenGamepad(ids[i]);break;
    }
    SDL_free(ids);
}
static void SnapshotInput() {
    const auto &selection=PspllrMods::Get();
    u32 mapped=0;float x=0,y=0;
    const bool keyboard=selection.inputSource==PspllrMods::InputSource::Auto ||
        selection.inputSource==PspllrMods::InputSource::Keyboard;
    if (!unattended && focused && selection.inputSource!=PspllrMods::InputSource::Disabled) {
        const SDL_Scancode codes[]={SDL_SCANCODE_UP,SDL_SCANCODE_DOWN,SDL_SCANCODE_LEFT,SDL_SCANCODE_RIGHT,
            SDL_SCANCODE_X,SDL_SCANCODE_A,SDL_SCANCODE_Z,SDL_SCANCODE_S,SDL_SCANCODE_Q,SDL_SCANCODE_W,
            SDL_SCANCODE_RETURN,SDL_SCANCODE_RSHIFT};
        const u32 bits[]={CTRL_UP,CTRL_DOWN,CTRL_LEFT,CTRL_RIGHT,CTRL_CROSS,CTRL_CIRCLE,CTRL_SQUARE,
            CTRL_TRIANGLE,CTRL_LTRIGGER,CTRL_RTRIGGER,CTRL_START,CTRL_SELECT};
        for (unsigned i=0;i<12;++i) if (keyboard && keys[codes[i]]) mapped|=bits[i];
        if (keyboard) { x=float(keys[SDL_SCANCODE_L])-float(keys[SDL_SCANCODE_J]);y=float(keys[SDL_SCANCODE_K])-float(keys[SDL_SCANCODE_I]); }
        if (pad) {
            const SDL_GamepadButton codes[]={SDL_GAMEPAD_BUTTON_DPAD_UP,SDL_GAMEPAD_BUTTON_DPAD_DOWN,
                SDL_GAMEPAD_BUTTON_DPAD_LEFT,SDL_GAMEPAD_BUTTON_DPAD_RIGHT,SDL_GAMEPAD_BUTTON_SOUTH,
                SDL_GAMEPAD_BUTTON_EAST,SDL_GAMEPAD_BUTTON_WEST,SDL_GAMEPAD_BUTTON_NORTH,
                SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
                SDL_GAMEPAD_BUTTON_START,SDL_GAMEPAD_BUTTON_BACK};
            for (unsigned i=0;i<12;++i) if (SDL_GetGamepadButton(pad,codes[i])) mapped|=bits[i];
            if (x==0) x=Axis(SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_LEFTX));
            if (y==0) y=Axis(SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_LEFTY));
        }
    }
    std::lock_guard<std::mutex> lock(snapshotMutex);buttons=mapped;analogX=x;analogY=y;
}
bool Events() {
    // SDL event/window APIs stay on the thread which created its video subsystem.
    // The emulator consumes immutable input and drawable snapshots separately.
    if (std::this_thread::get_id()!=videoThread) return !closing.load() && !audioFailed.load();
    int width=0,height=0;
    { std::lock_guard<std::mutex> lock(snapshotMutex);width=requestedWidth;height=requestedHeight; }
    if (window && width>0 && height>0 && !(SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED)) {
        int logicalWidth=0,logicalHeight=0,currentWidth=0,currentHeight=0;
        if (SDL_GetWindowSize(window,&logicalWidth,&logicalHeight) &&
                SDL_GetWindowSizeInPixels(window,&currentWidth,&currentHeight) && currentWidth>0 && currentHeight>0 &&
                SDL_SetWindowSize(window,std::max(1,int((int64_t(width)*logicalWidth+currentWidth/2)/currentWidth)),
                    std::max(1,int((int64_t(height)*logicalHeight+currentHeight/2)/currentHeight)))) {
            std::lock_guard<std::mutex> lock(snapshotMutex);
            if (requestedWidth==width && requestedHeight==height) requestedWidth=requestedHeight=0;
        }
    }
    if (showPending.exchange(false) && window && !unattended) SDL_ShowWindow(window);
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type==SDL_EVENT_QUIT || event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED) closing=true;
        else if (event.type==SDL_EVENT_WINDOW_FOCUS_GAINED) focused=true;
        else if (event.type==SDL_EVENT_WINDOW_FOCUS_LOST) { focused=false;keys.fill(false); }
        else if (event.type==SDL_EVENT_KEY_DOWN || event.type==SDL_EVENT_KEY_UP) {
            const bool down=event.type==SDL_EVENT_KEY_DOWN;
            if (event.key.scancode==SDL_SCANCODE_F11 && down && !event.key.repeat)
                SDL_SetWindowFullscreen(window,!(SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN));
            else if (event.key.scancode==SDL_SCANCODE_RETURN && down && !event.key.repeat && (event.key.mod&SDL_KMOD_ALT))
                SDL_SetWindowFullscreen(window,!(SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN));
            else if (focused && unsigned(event.key.scancode)<keys.size()) keys[event.key.scancode]=down;
        }
    }
    RefreshSize();SelectPad();SnapshotInput();return !closing.load() && !audioFailed.load();
}
bool Poll() {
    if (!Events()) return false;
    if (unattended) return true;  // Script/replay owns guest input.
    u32 mapped;float x,y;
    { std::lock_guard<std::mutex> lock(snapshotMutex);mapped=buttons;x=analogX;y=analogY; }
    __CtrlUpdateButtons(mapped,previous&~mapped);__CtrlSetAnalogXY(CTRL_STICK_LEFT,x,y);previous=mapped;return true;
}
static void SDLCALL Mix(void *,SDL_AudioStream *stream,int additional,int) {
    if (additional<=0) return;
    const int frames=std::min(8192,(additional+int(sizeof(float)*2)-1)/int(sizeof(float)*2));
    // SDL serializes this stream's callbacks; retain bounded callback buffers.
    static std::vector<s16> samples;static std::vector<float> output;
    samples.resize(size_t(frames)*2);output.resize(samples.size());
    { std::lock_guard<std::mutex> lock(audioMutex);if (!resampler) return;resampler->Mix(samples.data(),frames,false,44100); }
    for (size_t i=0;i<samples.size();++i) output[i]=unattended?0.0f:samples[i]*(1.0f/32768.0f);
    periodFrames=frames;
    if (!SDL_PutAudioStreamData(stream,output.data(),int(output.size()*sizeof(float))) && !audioFailed.exchange(true))
        std::fprintf(stderr,"PSPLLR: audio stream failed: %s\n",SDL_GetError());
}
void AudioSamples(const int32_t *samples,int frames,float volume) {
    std::lock_guard<std::mutex> lock(audioMutex);if (!resampler) return;
    if (samples) resampler->PushSamples(samples,frames,volume);else resampler->Clear();
}
void ClearAudio() { AudioSamples(nullptr,0,0); }
void AudioStats(char *buffer,size_t size) {
    std::lock_guard<std::mutex> lock(audioMutex);
    if (buffer && size) { if (resampler) resampler->GetAudioDebugStats(buffer,size);else buffer[0]=0; }
    else if (resampler) resampler->ResetStatCounters();
}
int AudioRate() { return audio?44100:-1; }
int AudioPeriod() { return audio?periodFrames.load():-1; }
void Show() { showPending=true; }
void Shutdown() {
    // Destroying the stream stops its callback before the resampler is released.
    if (audio) { SDL_DestroyAudioStream(audio);audio=nullptr; }
    resampler.reset();if (pad) { SDL_CloseGamepad(pad);pad=nullptr; }
    if (window) { SDL_DestroyWindow(window);window=nullptr; }
    SDL_Quit();
}
}
void *CreateHiddenWindow(int,int,GPUBackend backend,WindowDesc *desc) {
    using namespace PspllrWindow;
    if (backend!=GPUBackend::OPENGL) return nullptr;
    videoThread=std::this_thread::get_id();
    const auto source=PspllrMods::Get().inputSource;
    SDL_InitFlags flags=SDL_INIT_VIDEO;
    if (g_Config.bEnableSound) flags|=SDL_INIT_AUDIO;
    if (!unattended && source!=PspllrMods::InputSource::Disabled && source!=PspllrMods::InputSource::Keyboard) flags|=SDL_INIT_GAMEPAD;
    if (!SDL_Init(flags)) { std::fprintf(stderr,"PSPLLR: SDL initialization failed: %s\n",SDL_GetError());return nullptr; }
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE,8);SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE,8);SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,24);SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE,8);SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    window=SDL_CreateWindow("PSPLLR",960,544,SDL_WINDOW_OPENGL|SDL_WINDOW_RESIZABLE|SDL_WINDOW_HIGH_PIXEL_DENSITY|SDL_WINDOW_HIDDEN);
    if (!window) { std::fprintf(stderr,"PSPLLR: window creation failed: %s\n",SDL_GetError());Shutdown();return nullptr; }
    resampler=std::make_unique<StereoResampler>();
    if (g_Config.bEnableSound) {
        SDL_AudioSpec spec{};spec.format=SDL_AUDIO_F32;spec.channels=2;spec.freq=44100;
        audio=SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&spec,&Mix,nullptr);
        SDL_AudioSpec deviceSpec{};int deviceFrames=0;
        if (!audio || !SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(audio),&deviceSpec,&deviceFrames) ||
                deviceSpec.freq<=0 || deviceFrames<=0) {
            std::fprintf(stderr,"PSPLLR: audio format unavailable: %s\n",SDL_GetError());Shutdown();return nullptr;
        }
        periodFrames=int((int64_t(deviceFrames)*44100+deviceSpec.freq-1)/deviceSpec.freq);
        if (!SDL_ResumeAudioStreamDevice(audio)) {
            std::fprintf(stderr,"PSPLLR: audio output failed: %s\n",SDL_GetError());Shutdown();return nullptr;
        }
    }
    closing=false;audioFailed=false;previous=0;focused=false;keys.fill(false);RefreshSize();
    { std::lock_guard<std::mutex> lock(snapshotMutex);resizePending=true; }
    desc->winsys=WindowSystem::WINDOWSYSTEM_SDL;desc->data2=window;return window;
}
void DestroyHiddenWindow(void *,WindowDesc) { PspllrWindow::Shutdown(); }
'''


def replace(text, old, new):
    if text.count(new)==1:return text
    if text.count(old) != 1:
        raise ValueError('Linux owned-host boundary changed: ' + old[:90])
    return text.replace(old, new, 1)


def apply(files, root):
    """Adapt an isolated frozen source map, preserving the Windows source map."""
    files = dict(files)
    root = Path(root)
    def source(name):
        return files[name].decode() if name in files else (root / name).read_text(encoding='utf-8')
    name = 'Core/PspllrMods.h'
    text = replace(source(name), 'enum class InputSource { Auto, Keyboard, Gamepad, Disabled, SDL };',
        'enum class InputSource { Auto, Keyboard, Gamepad, Disabled, SDLController\n'
        '#if !defined(SDL)\n'
        '    , SDL = SDLController  // Existing non-SDL-host source spelling.\n'
        '#endif\n'
        '};')
    if text.count('InputSource::SDL') != 4:
        raise ValueError('Changed SDL input selection boundaries')
    files[name] = text.replace('InputSource::SDL', 'InputSource::SDLController').encode()
    name = 'Core/HW/PspllrMovie.inl'
    if name in files or (root / name).is_file():
        text = replace(source(name), '  u64 video=0,audio=0;', '  std::uint64_t video=0,audio=0;')
        text = replace(text, 'prefix=std::min(prefix,active->source.begin);',
            'prefix=std::min<u64>(prefix,active->source.begin);')
        text = replace(text, 'prefix=std::min(prefix,activeAudio->source.begin);',
            'prefix=std::min<u64>(prefix,activeAudio->source.begin);')
        files[name] = text.encode()
    name = 'headless/PspllrWindow.h'
    text = replace(source(name), '#if defined(_WIN32)',
        '#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))')
    text = replace(text, 'namespace PspllrWindow {', 'namespace PspllrWindow {\n'
        '#if defined(__linux__) && !defined(__ANDROID__)\n'
        'bool Failed();\n'
        '#else\n'
        'inline bool Failed() { return false; }\n'
        '#endif')
    files[name] = text.encode()
    name = 'headless/Headless.cpp'
    text = source(name)
    text = replace(text, 'if (s.graphics != "d3d11" || (!s.press.empty() && !PspllrWindow::Unattended())) return false;',
        'if (s.graphics != "opengl" || (!s.press.empty() && !PspllrWindow::Unattended())) return false;')
    text = replace(text, 'if (s.graphics != "d3d11" && (', 'if (s.graphics != "opengl" && (')
    text = replace(text,
        '(!NativeXmbFrame::software && g_Config.iGPUBackend != (int)GPUBackend::DIRECT3D11)',
        '(!NativeXmbFrame::software && g_Config.iGPUBackend != (int)GPUBackend::OPENGL)')
    text = text.replace('this window host requires Windows', 'this window host requires Linux SDL3')
    text = text.replace('owned-win32-window', 'owned-sdl3-linux-window')
    text = text.replace('presentation mods require the supported D3D11 window',
        'presentation mods require the supported OpenGL window')
    text = replace(text, '    PspllrMods::BeginFrame(width, height);',
        '    // The owned host has no application ScreenManager to size the GL swapchain.\n'
        '    graphicsContext->GetDrawContext()->SetTargetSize(width, height);\n'
        '    PspllrMods::BeginFrame(width, height);')
    text = replace(text, '\tif (!PspllrWriteCpuReport()) retval=1;',
        '\tif (!PspllrWriteCpuReport() || PspllrWindow::Failed()) retval=1;')
    files[name] = text.encode()
    name = 'Core/MIPS/NativeXmbFrame.h'
    text = replace(source(name), 'inline constexpr const char *backend = "d3d11";',
        'inline constexpr const char *backend = "opengl";')
    text = replace(text, '    g_Config.iGPUBackend = (int)GPUBackend::DIRECT3D11;\n#endif',
        '    g_Config.iGPUBackend = (int)GPUBackend::DIRECT3D11;\n'
        '#elif PPSSPP_PLATFORM(LINUX) && !PPSSPP_PLATFORM(ANDROID)\n'
        '    g_Config.iGPUBackend = (int)GPUBackend::OPENGL;\n#endif')
    files[name] = text.encode()
    files['headless/PspllrLinuxHost.cpp'] = WINDOW.encode()
    name = 'headless/SDLHeadlessGLGraphicsContext.cpp'
    text = source(name)
    if 'const bool WINDOW_VISIBLE = false;' in text:
        start = text.index('const bool WINDOW_VISIBLE = false;')
        end = text.index('void SDLHeadlessGLGraphicsContext::ShutdownSurface()', start)
        text = text[:start] + text[end:]
    files[name] = text.encode()
    name = 'headless/SDLHeadlessGLGraphicsContext.h'
    text = replace(source(name), '#include "ppsspp_config.h"',
        '#include "ppsspp_config.h"\n#include "headless/PspllrWindow.h"')
    start = text.index('class SDLHeadlessGLGraphicsContext')
    end = text.index('\nvoid *CreateHiddenWindow', start)
    block = replace(text[start:end], '\t\treturn renderManager_->ThreadFrame();',
        '\t\t// CPU Poll consumes close/error and stops the guest; keep draining GL\n'
        '\t\t// until its normal emu-thread-exit signal releases queued resources.\n'
        '\t\tPspllrWindow::Events();\n\t\treturn renderManager_->ThreadFrame();')
    text = text[:start] + block + text[end:]
    files[name] = text.encode()
    name = 'GPU/GLES/DrawEngineGLES.cpp'
    text = source(name)
    anchor = '\t\t\trender_->Clear(clearColor, clearDepth, clearColor >> 24, target, rgbaMask, vpAndScissor_.scissorX, vpAndScissor_.scissorY, vpAndScissor_.scissorW, vpAndScissor_.scissorH);'
    text = replace(text, anchor, anchor + '''
            framebufferManager_->ResetRenderSceneAspectAfterClear(gstate.isClearModeColorMask(),
                gstate.isClearModeAlphaMask(), gstate.getScissorX1(), gstate.getScissorY1(),
                gstate.getScissorX2() + 1, gstate.getScissorY2() + 1);''')
    files[name] = text.encode()
    name = 'CMakeLists.txt'
    text = replace(source(name), 'project(PPSSPP)', 'project(PPSSPP)\n'
        'if(CMAKE_SYSTEM_NAME STREQUAL "Linux")\n'
        '  # The owned modern OpenGL host does not use the legacy GLU API.\n'
        '  add_compile_definitions(GLEW_NO_GLU)\n'
        'endif()')
    text = replace(text, 'add_subdirectory(Common)', 'add_subdirectory(Common)\n'
        'if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND SDL_TTF_LIB_TARGET)\n'
        '  # Common/draw_text.cpp includes the selected SDL3_ttf public headers.\n'
        '  target_link_libraries(Common ${SDL_TTF_LIB_TARGET})\n'
        'endif()')
    text = replace(text, '\tsetup_target_project(PPSSPPHeadless headless)',
        '\tsetup_target_project(PPSSPPHeadless headless)\n'
        '\tif(CMAKE_SYSTEM_NAME STREQUAL "Linux")\n'
        '\t\ttarget_sources(PPSSPPHeadless PRIVATE headless/PspllrLinuxHost.cpp)\n'
        '\t\tset_target_properties(PPSSPPHeadless PROPERTIES OUTPUT_NAME PSPLLR)\n'
        '\tendif()')
    files[name] = text.encode()
    return files
