# SPDX-License-Identifier: GPL-3.0-only
"""Linux SDL3/OpenGL counterpart of the owned session window host.

Apply to the same frozen owned-window source map used by the Windows build.
The adopted graphics/core implementations keep their own notices. Host audio
delivery and controller policy use the shared recomp-audio-core and
recomp-input-core.
"""
from pathlib import Path

HOST = 'pspllr-sdl3-linux-session-v1'

WINDOW = r'''
// SPDX-License-Identifier: GPL-3.0-only
// Owned SDL3 platform boundary; the adopted core keeps its notices. Host audio
// delivery is recomp-audio-core; controller policy is recomp-input-core.
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "headless/PspllrWindow.h"
#include "headless/PspllrInput.h"
#include "Core/PspllrMods.h"
#include "Core/Config.h"
#include "Core/HLE/sceCtrl.h"
#include "Common/GPU/GraphicsContext.h"
#include "recomp_audio.h"

namespace PspllrWindow {
static SDL_Window *window = nullptr;
static std::map<SDL_JoystickID, SDL_Gamepad *> pads;
static PspllrInput::Profile profile;
static PspllrInput::ScriptedPad scriptedPad;
static SDL_AudioStream *audio = nullptr;
// Native 44.1 kHz stereo PCM into the shared clock bridge; the stream pulls 44.1 kHz.
static recomp_audio *bridge = nullptr;
static std::vector<int16_t> pushed;
static rab_stats statsBase{};  // counters at the last statistics reset
static std::mutex audioMutex, snapshotMutex;
static std::thread::id videoThread;
static std::atomic<bool> closing{false}, showPending{false}, audioFailed{false};
static std::atomic<int> periodFrames{0};
static bool resizePending = false, focused = false;
static int physicalWidth = 960, physicalHeight = 544, requestedWidth = 0, requestedHeight = 0;
static std::array<uint8_t, SDL_SCANCODE_COUNT> keys{};
// PSP keyboard profile in SDL scancodes, in PspllrInput::Action order.
static constexpr uint16_t kKeys[PspllrInput::ActionCount] = {SDL_SCANCODE_UP, SDL_SCANCODE_DOWN,
    SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_X, SDL_SCANCODE_A, SDL_SCANCODE_Z, SDL_SCANCODE_S,
    SDL_SCANCODE_Q, SDL_SCANCODE_W, SDL_SCANCODE_RETURN, SDL_SCANCODE_RSHIFT,
    SDL_SCANCODE_J, SDL_SCANCODE_L, SDL_SCANCODE_I, SDL_SCANCODE_K};
static u32 buttons = 0, previous = 0;
static float analogX = 0.0f, analogY = 0.0f;
static const bool unattended = [] {
    const char *value = std::getenv("PSPLLR_UNATTENDED");
    return value && value[0] == '1' && value[1] == '\0';
}();
bool Unattended() { return unattended; }
bool Failed() { return audioFailed.load(); }
// Selected-device identity shared with the Windows host: SDL GUID and path, or slot index.
static std::string SDLIdentity(SDL_JoystickID id) {
    char guid[33]{};SDL_GUIDToString(SDL_GetGamepadGUIDForID(id),guid,sizeof(guid));
    const char *path=SDL_GetGamepadPathForID(id);
    return std::string(guid)+"|"+(path?path:"");
}
static bool InitInput() {
    const auto &selection=PspllrMods::Get();
    if (unattended) return true;  // Script/replay owns guest input.
    const bool sdl=selection.inputSource==PspllrMods::InputSource::SDLController;
    const std::string physical=sdl ? selection.controllerGuid+"|"+selection.controllerPath
                                   : "index:"+std::to_string(selection.gamepadIndex);
    if (!profile.Init(kKeys,PspllrInput::KeyboardSource(selection.inputSource),
            PspllrInput::GamepadSource(selection.inputSource),sdl?selection.controllerGuid:"index",physical)) {
        std::fprintf(stderr,"PSPLLR: controller profile rejected\n");return false;
    }
    return true;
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
double RefreshRate() {
    const SDL_DisplayID display=window ? SDL_GetDisplayForWindow(window) : 0;
    const SDL_DisplayMode *mode=display ? SDL_GetCurrentDisplayMode(display) : nullptr;
    if (!mode) return 0.0;
    if (mode->refresh_rate_numerator>0 && mode->refresh_rate_denominator>0)
        return double(mode->refresh_rate_numerator)/mode->refresh_rate_denominator;
    return mode->refresh_rate>1.0f ? mode->refresh_rate : 0.0;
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
// Backend: open every attached standard gamepad and publish SDL-standard
// snapshots; recomp-input-core chooses the configured one.
static std::vector<ri_device> SnapshotDevices() {
    std::vector<ri_device> devices;
    const auto source=PspllrMods::Get().inputSource;
    if (unattended || !PspllrInput::GamepadSource(source)) return devices;
    for (auto it=pads.begin();it!=pads.end();) {
        if (!SDL_GamepadConnected(it->second)) { SDL_CloseGamepad(it->second);it=pads.erase(it); }
        else ++it;
    }
    int count=0;SDL_JoystickID *ids=SDL_GetGamepads(&count);
    for (int i=0;ids && i<count && devices.size()<RI_MAX_DEVICES;++i) {
        auto found=pads.find(ids[i]);
        if (found==pads.end()) {
            SDL_Gamepad *opened=SDL_OpenGamepad(ids[i]);
            if (!opened) continue;
            found=pads.emplace(ids[i],opened).first;
        }
        ri_device d{};d.id=uint32_t(ids[i]);
        for (int b=0;b<15;++b) if (SDL_GetGamepadButton(found->second,SDL_GamepadButton(b))) d.buttons|=1u<<b;
        for (int a=0;a<RI_MAX_AXES;++a) d.axes[a]=SDL_GetGamepadAxis(found->second,SDL_GamepadAxis(a));
        const std::string physical=source==PspllrMods::InputSource::SDLController ? SDLIdentity(ids[i]) : "index:"+std::to_string(i);
        char guid[33]{};SDL_GUIDToString(SDL_GetGamepadGUIDForID(ids[i]),guid,sizeof(guid));
        PspllrInput::Text(d.guid,sizeof(d.guid),guid);
        PspllrInput::Text(d.physical_key,sizeof(d.physical_key),physical);
        const char *name=SDL_GetGamepadNameForID(ids[i]);PspllrInput::Text(d.name,sizeof(d.name),name?name:"");
        devices.push_back(d);
    }
    SDL_free(ids);
    return devices;
}
static void SnapshotInput() {
    const auto devices=SnapshotDevices();
    const auto value=profile.Read(devices.data(),devices.size(),keys.data(),keys.size(),focused && !unattended);
    std::lock_guard<std::mutex> lock(snapshotMutex);buttons=value.buttons;analogX=value.x;analogY=value.y;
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
        else if (event.type==SDL_EVENT_WINDOW_FOCUS_LOST) { focused=false;keys.fill(0); }
        else if (event.type==SDL_EVENT_KEY_DOWN || event.type==SDL_EVENT_KEY_UP) {
            const bool down=event.type==SDL_EVENT_KEY_DOWN;
            if (event.key.scancode==SDL_SCANCODE_F11 && down && !event.key.repeat)
                SDL_SetWindowFullscreen(window,!(SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN));
            else if (event.key.scancode==SDL_SCANCODE_RETURN && down && !event.key.repeat && (event.key.mod&SDL_KMOD_ALT))
                SDL_SetWindowFullscreen(window,!(SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN));
            else if (focused && unsigned(event.key.scancode)<keys.size()) keys[event.key.scancode]=down?1:0;
        }
    }
    RefreshSize();SnapshotInput();return !closing.load() && !audioFailed.load();
}
static void Deliver(const PspllrInput::Sample &value) {
    __CtrlUpdateButtons(value.buttons,previous&~value.buttons);__CtrlSetAnalogXY(CTRL_STICK_LEFT,value.x,value.y);previous=value.buttons;
}
bool SendPad(uint32_t pad,int16_t x,int16_t y) {
    if (unattended) scriptedPad.Send(pad,x,y);
    return unattended;
}
bool Poll() {
    if (!Events()) return false;
    PspllrInput::Sample value;
    if (unattended) {  // Script/replay owns guest input.
        if (scriptedPad.Read(value)) Deliver(value);
        return true;
    }
    { std::lock_guard<std::mutex> lock(snapshotMutex);value.buttons=buttons;value.x=analogX;value.y=analogY; }
    Deliver(value);return true;
}
static void SDLCALL Mix(void *,SDL_AudioStream *stream,int additional,int) {
    if (additional<=0) return;
    const int frames=std::min(8192,(additional+int(sizeof(float)*2)-1)/int(sizeof(float)*2));
    // SDL serializes this stream's callbacks; retain bounded callback buffers.
    static std::vector<s16> samples;static std::vector<float> output;
    samples.resize(size_t(frames)*2);output.resize(samples.size());
    { std::lock_guard<std::mutex> lock(audioMutex);if (!bridge) return;recomp_audio_pull(bridge,samples.data(),frames); }
    for (size_t i=0;i<samples.size();++i) output[i]=unattended?0.0f:samples[i]*(1.0f/32768.0f);
    periodFrames=frames;
    if (!SDL_PutAudioStreamData(stream,output.data(),int(output.size()*sizeof(float))) && !audioFailed.exchange(true))
        std::fprintf(stderr,"PSPLLR: audio stream failed: %s\n",SDL_GetError());
}
void AudioSamples(const int32_t *samples,int frames,float volume) {
    std::lock_guard<std::mutex> lock(audioMutex);if (!bridge) return;
    if (!samples) { recomp_audio_reset(bridge);return; }
    if (frames<=0) return;
    // The emulator mixes in 32-bit; apply its volume and clamp to native S16.
    pushed.resize(size_t(frames)*2);
    for (size_t i=0;i<pushed.size();++i) pushed[i]=int16_t(std::clamp(int(samples[i]*volume),-32768,32767));
    recomp_audio_push(bridge,pushed.data(),frames);
}
void ClearAudio() { AudioSamples(nullptr,0,0); }
void AudioStats(char *buffer,size_t size) {
    std::lock_guard<std::mutex> lock(audioMutex);
    rab_stats stats{};recomp_audio_stats(bridge,&stats);
    if (!buffer || !size) { statsBase=stats;return; }  // Reset: report from here on.
    stats.pushed_frames-=statsBase.pushed_frames;stats.pulled_frames-=statsBase.pulled_frames;
    stats.underrun_events-=statsBase.underrun_events;stats.overflow_drops-=statsBase.overflow_drops;
    stats.stretch_frames-=statsBase.stretch_frames;stats.stretch_events-=statsBase.stretch_events;
    std::snprintf(buffer,size,"Audio bridge 44100 Hz: fill %.1f ms, correction %+.4f%%\n"
        "pushed %llu, pulled %llu, underruns %llu, overflow drops %llu, concealed %llu frames (%llu events)",
        recomp_audio_fill_ms(bridge),stats.last_correction*100.0,
        (unsigned long long)stats.pushed_frames,(unsigned long long)stats.pulled_frames,
        (unsigned long long)stats.underrun_events,(unsigned long long)stats.overflow_drops,
        (unsigned long long)stats.stretch_frames,(unsigned long long)stats.stretch_events);
}
int AudioRate() { return audio?44100:-1; }
int AudioPeriod() { return audio?periodFrames.load():-1; }
void Show() { showPending=true; }
void Shutdown() {
    // Destroying the stream stops its callback before the bridge is released.
    if (audio) { SDL_DestroyAudioStream(audio);audio=nullptr; }
    { std::lock_guard<std::mutex> lock(audioMutex);if (bridge) { recomp_audio_destroy(bridge);bridge=nullptr; } }
    for (auto &[id,opened]:pads) SDL_CloseGamepad(opened);
    pads.clear();profile.Shutdown();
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
    {
        // SDL converts the 44.1 kHz stream to the device; the bridge paces the guest clock to it.
        rab_config config;rab_config_defaults(&config);
        config.delivery_profile=RECOMP_AUDIO_GENESIS;config.channels=2;config.source_rate=44100.0;config.host_rate=44100.0;
        std::lock_guard<std::mutex> lock(audioMutex);bridge=recomp_audio_create(&config);
        if (!bridge) { std::fprintf(stderr,"PSPLLR: audio bridge unavailable\n");Shutdown();return nullptr; }
    }
    if (!InitInput()) { Shutdown();return nullptr; }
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
    closing=false;audioFailed=false;previous=0;focused=false;keys.fill(0);RefreshSize();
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
    # CMake configures this template again; its portable spelling must live in
    # the shared template, rather than only in a pre-configure generated copy.
    files[name] = source(name).encode()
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
    text = replace(text, 'if (graphics != "d3d11" || (!s.press.empty() && !PspllrWindow::Unattended())) return false;',
        'if (graphics != "opengl" || (!s.press.empty() && !PspllrWindow::Unattended())) return false;')
    text = replace(text, 'if (mods && s.graphics != "d3d11" && (', 'if (mods && s.graphics != "opengl" && (')
    text = replace(text,
        '(!developerRenderer && !NativeXmbFrame::software && g_Config.iGPUBackend != (int)GPUBackend::DIRECT3D11)',
        '(!developerRenderer && !NativeXmbFrame::software && g_Config.iGPUBackend != (int)GPUBackend::OPENGL)')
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
