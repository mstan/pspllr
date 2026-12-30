# SPDX-License-Identifier: GPL-3.0-only
"""Own the Windows session host; adopt the existing D3D11/core/audio components.

This is a build-selected host adapter, not the donor application. The portable
headless entry stays available. Other hosts reject this adapter before startup.
"""
from xmb_native_leaf import replace_once
import re
import subprocess

HOST = 'pspllr-win32-session-v1'
PRESENTATION = 'windowed-no-application-navigation'

UNHANDLED_CPU_STOP = r'''
		if (coreState == CORE_STEPPING_CPU && !opt.debugger) {
			const auto stop = Core_GetSteppingReason();
			std::fprintf(stderr, "PSPLLR: unhandled CPU stop: %s pc=%08x related=%08x\n",
				BreakReasonToString(stop.reason), currentMIPS->pc, stop.relatedAddress);
			passed = false;
			break;
		}'''

API = r'''
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstddef>
#include <cstdint>
namespace PspllrWindow {
#if defined(_WIN32)
inline bool Supported() { return true; }
bool Events();
bool Poll();
bool Unattended();
bool TakeResize(int &width, int &height);
bool RequestResize(int width, int height);
void Show();
void Shutdown();
void AudioSamples(const int32_t *samples, int frames, float volume);
void ClearAudio();
void AudioStats(char *buffer, size_t size);
int AudioRate();
int AudioPeriod();
#else
inline bool Supported() { return false; }
inline bool Events() { return false; }
inline bool Poll() { return false; }
inline bool Unattended() { return false; }
inline bool TakeResize(int &, int &) { return false; }
inline bool RequestResize(int, int) { return false; }
inline void Show() {}
inline void Shutdown() {}
inline void AudioSamples(const int32_t *, int, float) {}
inline void ClearAudio() {}
inline void AudioStats(char *buffer, size_t size) { if (buffer && size) buffer[0] = 0; }
inline int AudioRate() { return -1; }
inline int AudioPeriod() { return -1; }
#endif
}
'''

INPUT = r'''
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <Xinput.h>
#include "Core/HLE/sceCtrl.h"
namespace PspllrWindow {
struct Input {
    bool focused = false;
    bool keys[256]{};
    void Focus(bool value) {
        focused = value;
        if (!value) for (auto &key : keys) key = false;
    }
    void Key(unsigned key, bool down, unsigned scan) {
        if (key == VK_SHIFT) key = scan == 0x36 ? VK_RSHIFT : VK_LSHIFT;
        if (focused && key < 256) keys[key] = down;
    }
    static u32 PadButtons(WORD value) {
        u32 out = 0;
        const WORD masks[] = {XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN,
            XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT,
            XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
            XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER,
            XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK};
        const u32 bits[] = {CTRL_UP, CTRL_DOWN, CTRL_LEFT, CTRL_RIGHT,
            CTRL_CROSS, CTRL_CIRCLE, CTRL_SQUARE, CTRL_TRIANGLE,
            CTRL_LTRIGGER, CTRL_RTRIGGER, CTRL_START, CTRL_SELECT};
        for (unsigned i = 0; i < 12; ++i) if (value & masks[i]) out |= bits[i];
        return out;
    }
    static float Axis(SHORT value) {
        const int dead = XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
        const int v = value;
        if (v >= -dead && v <= dead) return 0;
        const float scaled = v > 0 ? float(v - dead) / (32767 - dead)
                                   : float(v + dead) / (32768 - dead);
        return scaled;
    }
    struct Sample { u32 buttons; float x, y; };  // Positive Y is up, as in __CtrlSetAnalogXY.
    static Sample GameController(const unsigned char *buttons, SHORT x, SHORT y) {
        Sample out{};
        // SDL2's standardized GameController buttons, including DualSense's
        // mapped Cross/Circle/Square/Triangle and Options/Create. No HID or
        // XInput emulation is involved in this path.
        const unsigned indices[] = {11,12,13,14,0,1,2,3,9,10,6,4};
        const u32 bits[] = {CTRL_UP,CTRL_DOWN,CTRL_LEFT,CTRL_RIGHT,
            CTRL_CROSS,CTRL_CIRCLE,CTRL_SQUARE,CTRL_TRIANGLE,
            CTRL_LTRIGGER,CTRL_RTRIGGER,CTRL_START,CTRL_SELECT};
        for (unsigned i=0;i<12;++i) if (buttons[indices[i]]) out.buttons |= bits[i];
        out.x=Axis(x); out.y=-Axis(y); // SDL: positive Y is down.
        return out;
    }
    Sample ReadMapped(const Sample *pad, bool keyboard = true) const {
        Sample out{};
        if (!focused) return out;
        const unsigned codes[] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT,
            'X', 'A', 'Z', 'S', 'Q', 'W', VK_RETURN, VK_RSHIFT};
        const u32 bits[] = {CTRL_UP, CTRL_DOWN, CTRL_LEFT, CTRL_RIGHT,
            CTRL_CROSS, CTRL_CIRCLE, CTRL_SQUARE, CTRL_TRIANGLE,
            CTRL_LTRIGGER, CTRL_RTRIGGER, CTRL_START, CTRL_SELECT};
        for (unsigned i = 0; i < 12; ++i) if (keyboard && keys[codes[i]]) out.buttons |= bits[i];
        if (pad) {
            out.buttons |= pad->buttons;
            out.x = pad->x;
            out.y = pad->y;
        }
        if (keyboard && (keys['J'] || keys['L'])) out.x = float(keys['L']) - float(keys['J']);
        if (keyboard && (keys['I'] || keys['K'])) out.y = float(keys['I']) - float(keys['K']);
        return out;
    }
    Sample Read(const XINPUT_STATE *pad, bool keyboard = true) const {
        Sample mapped{};
        if (pad) mapped={PadButtons(pad->Gamepad.wButtons),Axis(pad->Gamepad.sThumbLX),Axis(pad->Gamepad.sThumbLY)};
        return ReadMapped(pad ? &mapped : nullptr,keyboard);
    }
};
}
'''

SDL_INPUT = r'''
// SPDX-License-Identifier: GPL-3.0-only
// SDL2.32 GameController C ABI, loaded from the private bundled DLL. Opaque
// handles never cross this API. This header has no Windows/SDL SDK dependency.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#if defined(_WIN32)
#define PSPLLR_SDL_CALL __cdecl
#else
#define PSPLLR_SDL_CALL
#endif
namespace PspllrWindow {
struct SDLGuid { unsigned char data[16]; };
struct SDLApi {
    int (PSPLLR_SDL_CALL *init)(std::uint32_t)=nullptr;
    void (PSPLLR_SDL_CALL *quit)(std::uint32_t)=nullptr;
    int (PSPLLR_SDL_CALL *hint)(const char *,const char *,int)=nullptr;
    int (PSPLLR_SDL_CALL *controllerEvents)(int)=nullptr;
    int (PSPLLR_SDL_CALL *joystickEvents)(int)=nullptr;
    void (PSPLLR_SDL_CALL *pump)()=nullptr;
    void (PSPLLR_SDL_CALL *update)()=nullptr;
    int (PSPLLR_SDL_CALL *count)()=nullptr;
    int (PSPLLR_SDL_CALL *isController)(int)=nullptr;
    SDLGuid (PSPLLR_SDL_CALL *guid)(int)=nullptr;
    void (PSPLLR_SDL_CALL *guidText)(SDLGuid,char *,int)=nullptr;
    const char *(PSPLLR_SDL_CALL *path)(int)=nullptr;
    void *(PSPLLR_SDL_CALL *open)(int)=nullptr;
    int (PSPLLR_SDL_CALL *attached)(void *)=nullptr;
    void (PSPLLR_SDL_CALL *close)(void *)=nullptr;
    unsigned char (PSPLLR_SDL_CALL *button)(void *,int)=nullptr;
    std::int16_t (PSPLLR_SDL_CALL *axis)(void *,int)=nullptr;
    bool Complete() const {
        return init&&quit&&hint&&controllerEvents&&joystickEvents&&pump&&update&&count&&isController&&
            guid&&guidText&&path&&open&&attached&&close&&button&&axis;
    }
};
struct SDLState {
    std::array<unsigned char,15> buttons{};
    std::int16_t x=0,y=0;
    bool connected=false;
};
class SDLController {
    SDLApi api{};
    void *controller=nullptr;
    bool owned=false;
    std::string boundGuid,boundPath;
public:
    bool Init(const SDLApi &candidate) {
        Shutdown();
        if (!candidate.Complete()) return false;
        // The game owns a Win32 window, not an SDL video window. Keep SDL's
        // state current; the owned focus check alone gates guest input.
        if (!candidate.hint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS","1",2)) return false;
        constexpr std::uint32_t GameController=0x00002000u;
        if (candidate.init(GameController)!=0) { candidate.quit(GameController);return false; }
        api=candidate;owned=true;
        api.controllerEvents(0);api.joystickEvents(0);
        return true;
    }
    SDLState Read(const std::string &expectedGuid,const std::string &expectedPath) {
        SDLState state{};
        if (!owned || expectedGuid.size()!=32 || expectedPath.empty() || expectedPath.size()>1024) return state;
        for (char c:expectedGuid) if (!((c>='0'&&c<='9')||(c>='a'&&c<='f'))) return state;
        api.pump();api.update();
        if (controller && (!api.attached(controller) || boundGuid!=expectedGuid || boundPath!=expectedPath)) {
            api.close(controller);controller=nullptr;boundGuid.clear();boundPath.clear();
        }
        if (!controller) {
            const int count=api.count();
            if (count<0 || count>64) return state;
            for (int i=0;i<count;++i) {
                if (!api.isController(i)) continue;
                char guid[33]{};api.guidText(api.guid(i),guid,sizeof(guid));
                const char *path=api.path(i);
                if (expectedGuid==guid && path && expectedPath==path) {
                    controller=api.open(i);
                    if (controller) { boundGuid=expectedGuid;boundPath=expectedPath; }
                    break;
                }
            }
        }
        if (!controller || !api.attached(controller)) return state;
        for (int i=0;i<15;++i) state.buttons[i]=api.button(controller,i);
        state.x=api.axis(controller,0);state.y=api.axis(controller,1);state.connected=true;
        return state;
    }
    void Shutdown() {
        if (controller) { api.close(controller);controller=nullptr; }
        if (owned) { api.quit(0x00002000u);owned=false; }
        api={};boundGuid.clear();boundPath.clear();
    }
};
}
#undef PSPLLR_SDL_CALL
'''

WINDOW = r'''
// SPDX-License-Identifier: GPL-3.0-only
// PSPLLR owns this host. PPSSPP/Dolphin StereoResampler and PPSSPP WASAPIContext
// are adopted with retained notices; WASAPI has an explicit startup-failure guard.
#include "ppsspp_config.h"
#include "headless/WindowsHeadlessHost.h"
#include "headless/PspllrWindow.h"
#include "headless/PspllrWindowInput.h"
#include "headless/PspllrWindowSDL.h"
#include "Core/PspllrMods.h"
#include "Core/Config.h"
#include "Common/GPU/GraphicsContext.h"
#include "Core/HW/StereoResampler.h"
#include "Windows/WASAPIContext.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>
#include <filesystem>
#include <iterator>

namespace PspllrWindow {
static HWND window = nullptr;
static bool closing = false, comOwned = false;
// Process-local launch policy for unattended QA; normal owner windows retain
// their normal presentation and audio. Audio emulation and mixing still run.
static const bool unattended = [] {
    const char *value = std::getenv("PSPLLR_UNATTENDED");
    return value && value[0] == '1' && value[1] == '\0';
}();
bool Unattended() { return unattended; }
static Input input;
static u32 previous = 0;
static HMODULE xinput = nullptr;
using GetPad = DWORD (WINAPI *)(DWORD, XINPUT_STATE *);
static GetPad getPad = nullptr;
static HMODULE sdlModule = nullptr;
static SDLController sdlController;
static int sdlConnected = -1;
static bool InitSDLController() {
    if (unattended || PspllrMods::Get().inputSource != PspllrMods::InputSource::SDL) return true;
    // Only the already bundled private UI SDL2 or an explicitly staged
    // standalone adjacent DLL. Never search the working directory or PATH.
    wchar_t executable[32768];
    const DWORD length=GetModuleFileNameW(nullptr,executable,DWORD(std::size(executable)));
    if (!length || length>=std::size(executable)) return false;
    const auto folder=std::filesystem::path(executable).parent_path();
    for (const auto &path : {folder/L"Launcher"/L"SDL2.dll",folder/L"SDL2.dll"}) {
        sdlModule=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (sdlModule) break;
    }
    SDLApi api;
    if (sdlModule) {
#define PSPLLR_SDL_BIND(member,symbol) api.member=reinterpret_cast<decltype(api.member)>(GetProcAddress(sdlModule,symbol))
        PSPLLR_SDL_BIND(init,"SDL_InitSubSystem");
        PSPLLR_SDL_BIND(quit,"SDL_QuitSubSystem");
        PSPLLR_SDL_BIND(hint,"SDL_SetHintWithPriority");
        PSPLLR_SDL_BIND(controllerEvents,"SDL_GameControllerEventState");
        PSPLLR_SDL_BIND(joystickEvents,"SDL_JoystickEventState");
        PSPLLR_SDL_BIND(pump,"SDL_PumpEvents");
        PSPLLR_SDL_BIND(update,"SDL_GameControllerUpdate");
        PSPLLR_SDL_BIND(count,"SDL_NumJoysticks");
        PSPLLR_SDL_BIND(isController,"SDL_IsGameController");
        PSPLLR_SDL_BIND(guid,"SDL_JoystickGetDeviceGUID");
        PSPLLR_SDL_BIND(guidText,"SDL_JoystickGetGUIDString");
        PSPLLR_SDL_BIND(path,"SDL_GameControllerPathForIndex");
        PSPLLR_SDL_BIND(open,"SDL_GameControllerOpen");
        PSPLLR_SDL_BIND(attached,"SDL_GameControllerGetAttached");
        PSPLLR_SDL_BIND(close,"SDL_GameControllerClose");
        PSPLLR_SDL_BIND(button,"SDL_GameControllerGetButton");
        PSPLLR_SDL_BIND(axis,"SDL_GameControllerGetAxis");
#undef PSPLLR_SDL_BIND
    }
    if (!sdlModule || !sdlController.Init(api)) {
        std::fprintf(stderr,"PSPLLR: selected SDL controller requires the bundled SDL2 runtime\n");
        if (sdlModule) { FreeLibrary(sdlModule);sdlModule=nullptr; }
        return false;
    }
    sdlConnected=-1;
    return true;
}
static std::unique_ptr<WASAPIContext> audio;
static std::unique_ptr<StereoResampler> resampler;
static std::mutex audioMutex;
// Messages only queue positive physical drawable sizes. GPU and game view
// changes are consumed together by the host at a frame boundary.
static bool resizePending = false, fullscreen = false;
static int drawableWidth = 960, drawableHeight = 544;
static WINDOWPLACEMENT windowedPlacement{sizeof(WINDOWPLACEMENT)};
static LONG_PTR windowedStyle = 0;
static std::mutex requestMutex;
static int requestedWidth = 0, requestedHeight = 0;

bool RequestResize(int width, int height) {
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return false;
    std::lock_guard<std::mutex> lock(requestMutex);
    requestedWidth = width; requestedHeight = height;
    return true; // Accepted request, not an assertion that a frame consumed it.
}
static void ApplyResizeRequest() {
    if (!window || IsIconic(window)) return; // Retain an accepted request until restore.
    int width = 0, height = 0;
    {
        std::lock_guard<std::mutex> lock(requestMutex);
        width = requestedWidth; height = requestedHeight;
        requestedWidth = requestedHeight = 0;
    }
    if (!width || !height) return;
    const DWORD style = DWORD(GetWindowLongPtr(window, GWL_STYLE));
    const DWORD extended = DWORD(GetWindowLongPtr(window, GWL_EXSTYLE));
    RECT rect{0, 0, width, height};
    using AdjustDpi = BOOL (WINAPI *)(LPRECT, DWORD, BOOL, DWORD, UINT);
    using GetDpi = UINT (WINAPI *)(HWND);
    const auto user = GetModuleHandleW(L"user32.dll");
    const auto adjust = reinterpret_cast<AdjustDpi>(GetProcAddress(user, "AdjustWindowRectExForDpi"));
    const auto dpi = reinterpret_cast<GetDpi>(GetProcAddress(user, "GetDpiForWindow"));
    const bool adjusted = adjust && dpi ? adjust(&rect, style, FALSE, extended, dpi(window)) != FALSE :
        AdjustWindowRectEx(&rect, style, FALSE, extended) != FALSE;
    if (adjusted) SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
        SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
    // Real WM_SIZE/GetClientRect, not this request, owns the GPU/frame snapshot.
}

bool TakeResize(int &width, int &height) {
    if (!resizePending || !window || IsIconic(window)) return false;
    // Resize consumes the physical client at this boundary, not an older
    // queued WM_SIZE. Never give the GPU a minimized/zero-sized client.
    RECT client{};
    if (!GetClientRect(window, &client) || client.right <= client.left || client.bottom <= client.top) return false;
    drawableWidth = client.right - client.left; drawableHeight = client.bottom - client.top;
    resizePending = false;
    width = drawableWidth; height = drawableHeight;
    return width > 0 && height > 0;
}
static void ToggleFullscreen() {
    if (!window) return;
    if (!fullscreen) {
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetWindowPlacement(window, &windowedPlacement) ||
            !GetMonitorInfo(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        windowedStyle = GetWindowLongPtr(window, GWL_STYLE);
        SetWindowLongPtr(window, GWL_STYLE, windowedStyle & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(window, nullptr, monitor.rcMonitor.left, monitor.rcMonitor.top,
            monitor.rcMonitor.right-monitor.rcMonitor.left,
            monitor.rcMonitor.bottom-monitor.rcMonitor.top,
            SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtr(window, GWL_STYLE, windowedStyle);
        SetWindowPlacement(window, &windowedPlacement);
        SetWindowPos(window, nullptr, 0, 0, 0, 0,
            SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
    }
    fullscreen = !fullscreen;
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED) { resizePending = false; return 0; }
        if (wparam != SIZE_MINIMIZED && LOWORD(lparam) > 0 && HIWORD(lparam) > 0) {
            drawableWidth = LOWORD(lparam); drawableHeight = HIWORD(lparam);
            resizePending = true;
        }
        return 0;
    case WM_DPICHANGED:
        if (!fullscreen) {
            const RECT *rect = reinterpret_cast<const RECT *>(lparam);
            SetWindowPos(hwnd, nullptr, rect->left, rect->top,
                rect->right-rect->left, rect->bottom-rect->top,
                SWP_NOACTIVATE | SWP_NOZORDER);
        }
        return 0;
    case WM_CLOSE: closing = true; input.Focus(false); return 0;
    case WM_SETFOCUS: input.Focus(true); return 0;
    case WM_KILLFOCUS: input.Focus(false); return 0;
    case WM_KEYDOWN: case WM_KEYUP:
        if (wparam == VK_F11 && message == WM_KEYDOWN && !(lparam & (1LL << 30))) {
            ToggleFullscreen(); return 0;
        }
        input.Key((unsigned)wparam, message == WM_KEYDOWN, (unsigned(lparam) >> 16) & 255);
        return 0;
    case WM_SYSKEYUP:
        input.Key((unsigned)wparam, false, (unsigned(lparam) >> 16) & 255);
        break;  // Preserve the normal Alt+F4 system path.
    case WM_SYSKEYDOWN:
        if (wparam == VK_RETURN && (lparam & (1LL << 29))) {
            if (!(lparam & (1LL << 30))) ToggleFullscreen();
            return 0;
        }
        break;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProc(hwnd, message, wparam, lparam);
}
static void Mix(float *dest, int frames, int rate, void *) {
    // This buffer belongs to the backend's single callback thread. No guest
    // kernel/memory state is touched by the presentation callback.
    static std::vector<s16> samples;
    samples.resize(size_t(frames) * 2);
    std::lock_guard<std::mutex> lock(audioMutex);
    resampler->Mix(samples.data(), frames, false, rate);
    for (size_t i = 0; i < samples.size(); ++i) dest[i] = unattended ? 0.0f : samples[i] * (1.0f / 32768.0f);
}
void AudioSamples(const int32_t *samples, int frames, float volume) {
    std::lock_guard<std::mutex> lock(audioMutex);
    if (!resampler) return;
    if (samples) resampler->PushSamples(samples, frames, volume);
    else resampler->Clear();
}
void ClearAudio() { AudioSamples(nullptr, 0, 0); }
void AudioStats(char *buffer, size_t size) {
    std::lock_guard<std::mutex> lock(audioMutex);
    if (buffer && size) {
        if (resampler) resampler->GetAudioDebugStats(buffer, size);
        else buffer[0] = 0;
    } else if (resampler) resampler->ResetStatCounters();
}
int AudioRate() { return audio ? audio->SampleRate() : -1; }
int AudioPeriod() { return audio ? audio->PeriodFrames() : -1; }
bool Events() {
    ApplyResizeRequest();
    MSG message;
    while (PeekMessage(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) closing = true;
        TranslateMessage(&message);
        DispatchMessage(&message);
    }
    return !closing;
}
bool Poll() {
    if (!Events()) return false;
    if (unattended) {
        input.Focus(false);
        if (audio) audio->FrameUpdate(true);
        return true; // Script/replay owns guest input; never poll physical devices.
    }
    input.Focus(GetForegroundWindow() == window && !IsIconic(window));
    XINPUT_STATE state{};
    const auto &selection = PspllrMods::Get();
    const bool keyboard = selection.inputSource == PspllrMods::InputSource::Auto ||
                          selection.inputSource == PspllrMods::InputSource::Keyboard;
    const bool gamepad = selection.inputSource == PspllrMods::InputSource::Auto ||
                         selection.inputSource == PspllrMods::InputSource::Gamepad;
    const bool connected = gamepad && input.focused && getPad &&
        getPad(DWORD(selection.gamepadIndex), &state) == ERROR_SUCCESS;
    Input::Sample value{};
    if (selection.inputSource == PspllrMods::InputSource::SDL) {
        const auto sampled=sdlController.Read(selection.controllerGuid,selection.controllerPath);
        if (sdlConnected!=int(sampled.connected)) {
            std::fprintf(stderr,"PSPLLR: selected SDL controller %s (GUID %s)\n",
                sampled.connected ? "connected" : "unavailable/disconnected",selection.controllerGuid.c_str());
            sdlConnected=int(sampled.connected);
        }
        const auto mapped=Input::GameController(sampled.buttons.data(),sampled.x,sampled.y);
        value=input.ReadMapped(sampled.connected ? &mapped : nullptr,false);
    } else value=input.Read(connected ? &state : nullptr,keyboard);
    __CtrlUpdateButtons(value.buttons, previous & ~value.buttons);
    __CtrlSetAnalogXY(CTRL_STICK_LEFT, value.x, value.y);
    previous = value.buttons;
    if (audio) audio->FrameUpdate(true);
    return true;
}
void Show() { if (window && !unattended) ShowWindow(window, SW_SHOWNORMAL); }
void Shutdown() {
    // Backend destruction joins the callback thread before resampler release.
    audio.reset();
    resampler.reset();
    getPad = nullptr;
    if (xinput) { FreeLibrary(xinput); xinput = nullptr; }
    sdlController.Shutdown();
    if (sdlModule) { FreeLibrary(sdlModule);sdlModule=nullptr; }
    sdlConnected=-1;
    if (window) { DestroyWindow(window); window = nullptr; }
    UnregisterClassW(L"PSPLLR.Session", GetModuleHandle(nullptr));
    if (comOwned) { CoUninitialize(); comOwned = false; }
}
}

void *CreateHiddenWindow(int, int, GPUBackend, WindowDesc *desc) {
    using namespace PspllrWindow;
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    cls.lpfnWndProc = WindowProc;
    cls.hInstance = GetModuleHandle(nullptr);
    cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
    cls.lpszClassName = L"PSPLLR.Session";
    if (!RegisterClassExW(&cls)) return nullptr;
    // A normal owned window always resizes. Native/fixed aspect letterboxes;
    // rendering quality and title widescreen remain independent opt-in choices.
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME | WS_MAXIMIZEBOX;
    {
        using SetDpi = BOOL (WINAPI *)(HANDLE);
        const auto setDpi = reinterpret_cast<SetDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"),
            "SetProcessDpiAwarenessContext"));
        if (setDpi) setDpi(reinterpret_cast<HANDLE>(-4)); // PER_MONITOR_AWARE_V2, process local.
    }
    RECT rect{0, 0, 960, 544};
    if (!AdjustWindowRectEx(&rect, style, FALSE, 0)) return nullptr;
    window = CreateWindowExW(0, cls.lpszClassName, L"PSPLLR", style,
        CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
        nullptr, nullptr, cls.hInstance, nullptr);
    if (!window) return nullptr;
    fullscreen = false;
    RECT client{};
    if (GetClientRect(window, &client) && client.right > 0 && client.bottom > 0) {
        drawableWidth = client.right; drawableHeight = client.bottom;
        resizePending = true;
    }
    closing = false;
    previous = 0;
    input.Focus(false);
    const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(result) && result != RPC_E_CHANGED_MODE) return nullptr;
    comOwned = SUCCEEDED(result);
    resampler = std::make_unique<StereoResampler>();
    audio = std::make_unique<WASAPIContext>();
    audio->SetRenderCallback(&Mix, nullptr);
    bool reverted = false;
    if (!audio->InitOutputDevice("", LatencyMode::Safe, &reverted)) {
        std::fprintf(stderr, "PSPLLR: normal audio output unavailable: %s\n", audio->GetErrorString().c_str());
        return nullptr;
    }
    // Load only from System32; optional XInput absence leaves keyboard usable.
    xinput = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (xinput) getPad = reinterpret_cast<GetPad>(GetProcAddress(xinput, "XInputGetState"));
    if (!InitSDLController()) return nullptr;
    desc->data1 = cls.hInstance;
    desc->data2 = window;
    desc->winsys = WindowSystem::WINDOWSYSTEM_WIN32;
    return window;
}
void DestroyHiddenWindow(void *, WindowDesc) { PspllrWindow::Shutdown(); }
'''

QUALITY = r'''
// PSPLLR's shared bounded render-size rule. Existing donor Gauss performs resolve.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include "Core/PspllrMods.h"
namespace PspllrRenderQuality {
inline int BaseWidthFor(int width, int height) {
    const auto view = PspllrMods::ResolveSnapshot({width, height});
    return view.valid && view.selection.widescreen ? int(std::ceil(272.0 * view.aspect)) : 480;
}
inline int RasterWidth(int width, int scale, int baseWidth) {
    // Keep native integer arithmetic exact. A wide view adds horizontal samples,
    // not vertical supersampling or guest-addressable framebuffer columns.
    return int((std::uint64_t(width) * scale * baseWidth + 479) / 480);
}
inline bool ScaleFor(int width, int height, std::uint32_t maximum, int &scale) {
    if (width <= 0 || height <= 0 || !maximum) return false;
    const auto &selection = PspllrMods::Get();
    const int baseWidth = BaseWidthFor(width, height);
    std::uint64_t value = selection.internalResolution;
    if (selection.supersampling == 2) {
        const auto horizontal = (std::uint64_t(width) + baseWidth - 1) / baseWidth;
        const auto fit = std::max(horizontal, (std::uint64_t(height) + 271) / 272);
        value = std::max(value, fit * 2);
    }
    // PSP render buffers use 512-wide strides, not just the displayed 480.
    if (!value || value > std::uint64_t(std::numeric_limits<int>::max()) / 512 ||
        (value * 512 * baseWidth + 479) / 480 > maximum || value * 272 > maximum) return false;
    scale = int(value); return true;
}
}
'''

FRAME = r'''
#include "GPU/Common/FramebufferManagerCommon.h"
static void PspllrRecordImageSceneAspect(double aspect, bool fullScene) {
    auto *manager = gpu ? gpu->GetFramebufferManagerCommon() : nullptr;
    if (manager) manager->SetRenderSceneAspect(aspect, fullScene);
}
static bool PspllrValidateRenderSize(GraphicsContext *graphicsContext, int width, int height, int &scale) {
    auto *draw = graphicsContext ? graphicsContext->GetDrawContext() : nullptr;
    if (!draw || !PspllrRenderQuality::ScaleFor(width, height, draw->GetDeviceCaps().maxTextureSize, scale)) {
        std::fprintf(stderr, "PSPLLR: selected quality exceeds the drawable/device render-size contract (%dx%d)\n", width, height);
        g_configRefused = true;
        return false;
    }
    return true;
}
static bool PspllrApplyInitialQuality(GraphicsContext *graphicsContext, CoreParameter &core) {
    PspllrMods::SetSceneAspectSink(&PspllrRecordImageSceneAspect);
    int scale = 0;
    if (!PspllrValidateRenderSize(graphicsContext, core.pixelWidth, core.pixelHeight, scale)) return false;
    core.renderScaleFactor = scale;
    core.renderWidth = PspllrRenderQuality::RasterWidth(480, scale, PspllrRenderQuality::BaseWidthFor(core.pixelWidth, core.pixelHeight));
    core.renderHeight = 272 * scale;
    return true;
}
// Runs on the owned host/CPU frame thread between guest frames. WM_SIZE never
// touches GPU resources or the active game's view snapshot.
static void PspllrApplyFramePresentation(GraphicsContext *graphicsContext) {
    auto &core = PSP_CoreParameter();
    int width = core.pixelWidth, height = core.pixelHeight;
    const bool resized = PspllrWindow::TakeResize(width, height);
    int scale = 0;
    if (!PspllrValidateRenderSize(graphicsContext, width, height, scale)) { Core_Stop(); return; }
    if (resized) {
        graphicsContext->Resize();
        core.pixelWidth = width; core.pixelHeight = height;
        g_display.Recalculate(width, height, 1.0f, 1.0f, 1.0f);
        if (gpu) gpu->NotifyDisplayResized();
    }
    PspllrMods::BeginFrame(width, height);
    const int rasterWidth = PspllrRenderQuality::RasterWidth(480, scale,
        PspllrRenderQuality::BaseWidthFor(width, height));
    if (core.renderScaleFactor != scale || core.renderWidth != rasterWidth) {
        core.renderScaleFactor = scale;
        core.renderWidth = rasterWidth; core.renderHeight = 272 * scale;
        // Keep the player's independent IR as the minimum; the shared Gauss
        // calculation below uses exactly this same effective SSAA rule.
        g_Config.iInternalResolution = PspllrMods::Get().internalResolution;
        if (gpu) gpu->NotifyRenderResized(g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape));
    }
}

'''


def session_cpp():
    from pspllr_entry import CPP
    text = CPP.replace('headless-no-application-navigation', PRESENTATION)
    text = replace_once(text, '#include <cmath>', '#include "headless/PspllrWindow.h"\n#include <cmath>')
    text = replace_once(text, 'port < 1', 'port < 0')
    text = text.replace('s.wall < 1', 's.wall < 0').replace('s.guest < 1', 's.guest < 0')
    text = replace_once(text, 'if (s.graphics != "d3d11" && s.graphics != "software") return false;',
                        'if (s.graphics != "d3d11" || (!s.press.empty() && !PspllrWindow::Unattended())) return false;')
    text = replace_once(text, '    std::ifstream file(',
        '    if (!PspllrWindow::Supported()) {\n'
        '        std::fprintf(stderr, "PSPLLR: this window host requires Windows\\n"); return 2;\n'
        '    }\n    std::ifstream file(')
    text = replace_once(text,
        '        "--debugger=" + std::to_string(s.port), "--timeout-wall=" + std::to_string(s.wall),\n'
        '        "--timeout-emulated=" + std::to_string(s.guest)};',
        '        };\n'
        '    if (s.port) args.push_back("--debugger-run=" + std::to_string(s.port));\n'
        '    if (s.wall) args.push_back("--timeout-wall=" + std::to_string(s.wall));\n'
        '    if (s.guest) args.push_back("--timeout-emulated=" + std::to_string(s.guest));')
    text = replace_once(text, '    const int result = PspllrAdoptedHostMain(',
        '    struct HostGuard { ~HostGuard() { PspllrWindow::Shutdown(); } } guard;\n'
        '    const int result = PspllrAdoptedHostMain(')
    return text


def _apply_raster_extent(files, root, git):
    """Keep guest memory geometry while giving a wide view its raster columns."""
    def source(name):
        return files[name].decode() if name in files else git(root, 'show', 'HEAD:' + name) + '\n'

    def all_exact(text, old, new, count):
        if text.count(old) != count:
            raise ValueError('Changed raster extent anchor: ' + old)
        return text.replace(old, new)

    name = 'GPU/Common/FramebufferManagerCommon.h'
    text = source(name)
    text = replace_once(text, '#include "Core/Config.h"',
        '#include "Core/Config.h"\n#include "Core/PspllrMods.h"')
    text = replace_once(text, '\tu8 renderScaleFactor;', r'''\tu8 renderScaleFactor;

    // The scalar remains the selected vertical quality. Wide views have more
    // horizontal raster columns while all PSP memory sizes stay unchanged.
    float ScaleX() const { return PspllrMods::Get().widescreen && bufferWidth ? float(renderWidth) / bufferWidth : renderScaleFactor; }
    float ScaleY() const { return PspllrMods::Get().widescreen && bufferHeight ? float(renderHeight) / bufferHeight : renderScaleFactor; }
    int RenderX(int x, int bpp = 0, int nativeBpp = 1) const {
        if (PspllrMods::Get().widescreen && bufferWidth)
            return int(int64_t(x) * renderWidth * (bpp ? bpp : nativeBpp) / (int64_t(bufferWidth) * nativeBpp));
        return bpp ? int(x * ((float(renderScaleFactor) * bpp) / nativeBpp)) : x * renderScaleFactor;
    }
    int RenderY(int y) const { return PspllrMods::Get().widescreen && bufferHeight ? int(int64_t(y) * renderHeight / bufferHeight) : y * renderScaleFactor; }
    float RenderXf(float x) const { return x * ScaleX(); }
    float RenderYf(float y) const { return y * ScaleY(); }
    bool IsScaled() const { return renderScaleFactor != 1 || (PspllrMods::Get().widescreen && (renderWidth != bufferWidth || renderHeight != bufferHeight)); }
'''.replace('\\t', '\t'))
    text = replace_once(text, '// These are simply bufferWidth/Height * renderScaleFactor and are thus redundant.',
        '// X and Y may scale independently; renderScaleFactor retains the vertical quality.')
    text = replace_once(text, 'Draw2DPipeline *pipeline, const char *tag);',
        'Draw2DPipeline *pipeline, const char *tag, float scaleFactorX = 0.0f);')
    files[name] = text.encode()

    name = 'GPU/Common/FramebufferManagerCommon.cpp'
    text = source(name)
    text = replace_once(text, '#include "Core/Config.h"',
        '#include "Core/Config.h"\n#include "Core/PspllrRenderQuality.h"')
    text = replace_once(text, 'renderScaleFactor_ != 1 && vfb->renderScaleFactor == 1',
        '(renderWidth_ != 480 || renderHeight_ != 272) && !vfb->IsScaled()')
    text = replace_once(text, '_assert_(vfb->renderScaleFactor != 1);', '_assert_(vfb->IsScaled());')
    text = replace_once(text, '''if (gstate_c.curRTRenderWidth != vfb->renderWidth || gstate_c.curRTRenderHeight != vfb->renderHeight) {
		gstate_c.Dirty(DIRTY_PROJMATRIX);
		gstate_c.Dirty(DIRTY_FRAMEBUFFER_DIM);''', '''if (gstate_c.curRTRenderWidth != vfb->renderWidth || gstate_c.curRTRenderHeight != vfb->renderHeight) {
		gstate_c.Dirty(DIRTY_PROJMATRIX);
		gstate_c.Dirty(DIRTY_FRAMEBUFFER_DIM | DIRTY_VIEWPORTSCISSOR_STATE);''')
    # IR1 no longer implies a native raster: wide columns and SSAA can scale
    # it independently. A native-resolution/readback compatibility FBO must
    # honor force1x even when the player's configured IR minimum is one.
    text = replace_once(text, 'if (force1x && g_Config.iInternalResolution != 1) {',
        'if (force1x) {')
    text = replace_once(text, '(u16)(vfb->bufferWidth * renderScaleFactor_)',
        '(u16)PspllrRenderQuality::RasterWidth(vfb->bufferWidth, 1, int(renderWidth_))')
    text = replace_once(text, '(u16)(vfb->width * renderScaleFactor_)',
        '(u16)PspllrRenderQuality::RasterWidth(vfb->width, 1, int(renderWidth_))')
    # Integer rectangle edges share one mapping; copying adjacent rectangles
    # cannot lose a column through independently rounded widths.
    replacements = {
        'src->width * src->renderScaleFactor': 'src->RenderX(src->width)',
        'src->height * src->renderScaleFactor': 'src->RenderY(src->height)',
        'src->width * dst->renderScaleFactor': 'dst->RenderX(src->width)',
        'src->height * dst->renderScaleFactor': 'dst->RenderY(src->height)',
        '-source.xOffset * dst->renderScaleFactor': 'dst->RenderX(-source.xOffset)',
        '-source.yOffset * dst->renderScaleFactor': 'dst->RenderY(-source.yOffset)',
        'dstX1 + dstWidth': 'dst->RenderX(-source.xOffset + src->width)',
        'dstY1 + dstHeight': 'dst->RenderY(-source.yOffset + src->height)',
    }
    # The second block below also has dstX1+dstWidth, so restrict this first block.
    start = text.index('\tfor (const CopySource &source : sources) {')
    end = text.index('\nDraw2DPipeline *FramebufferManagerCommon::GetReinterpretPipeline', start)
    block = text[start:end]
    for old, new in replacements.items():
        block = replace_once(block, old, new)
    block = block.replace('\t\tint dstWidth = dst->RenderX(src->width);\n', '')
    block = block.replace('\t\tint dstHeight = dst->RenderY(src->height);\n', '')
    text = text[:start] + block + text[end:]
    text = replace_once(text, 'const int w = std::min(xOffset, (int)vfb->bufferWidth - xOffset) * scale;',
        'const int copyWidth = std::min(xOffset, (int)vfb->bufferWidth - xOffset);\n\tconst int w = vfb->RenderX(copyWidth);')
    text = replace_once(text, '''\tCopyDepthRect(vfb->fbo, 0, 0, temp, 0, 0, w, h, scale, "DepthShiftOut");
\tCopyDepthRect(temp, 0, 0, vfb->fbo, xOffset * scale, 0, w, h, scale, "DepthShiftIn");''', '''\tif (PspllrMods::Get().widescreen) {
\t\tVirtualFramebuffer tempVfb = *vfb;
\t\ttempVfb.fbo = temp;
\t\tBlitFramebuffer(&tempVfb, 0, 0, vfb, 0, 0, copyWidth, vfb->bufferHeight, 0, RASTER_DEPTH, "DepthShiftOut");
\t\tBlitFramebuffer(vfb, xOffset, 0, &tempVfb, 0, 0, copyWidth, vfb->bufferHeight, 0, RASTER_DEPTH, "DepthShiftIn");
\t} else {
\t\tCopyDepthRect(vfb->fbo, 0, 0, temp, 0, 0, w, h, scale, "DepthShiftOut");
\t\tCopyDepthRect(temp, 0, 0, vfb->fbo, xOffset * scale, 0, w, h, scale, "DepthShiftIn");
\t}''')
    block_start = text.index('\t\t\t\tint srcWidth = width * src->renderScaleFactor;')
    block_end = text.index('\n\t\t\t\tsrcX1 /= scaleFactorX;', block_start)
    text = text[:block_start] + r'''
                int srcX1 = src->RenderX(srcX);
                int srcY1 = src->RenderY(srcY);
                int srcX2 = src->RenderX(srcX + width);
                int srcY2 = src->RenderY(srcY + height);
                int dstX1 = dst->RenderX(dstX);
                int dstY1 = dst->RenderY(dstY);
                int dstX2 = dst->RenderX(dstX + width);
                int dstY2 = dst->RenderY(dstY + height);
''' + text[block_end:]
    for owner in ('src', 'dst'):
        for axis in ('X', 'Y'):
            text = replace_once(text, f'float {owner}{axis}Factor = {owner}->renderScaleFactor;',
                f'float {owner}{axis}Factor = {owner}->Scale{axis}();')
        for axis, coordinate, extent in (('X', owner + 'X', 'w'), ('Y', owner + 'Y', 'h')):
            for edge, value in ((1, coordinate), (2, f'({coordinate} + {extent})')):
                argument = value + (f', bpp, {owner}Bpp' if axis == 'X' else '')
                text = replace_once(text, f'int {owner}{axis}{edge} = {value} * {owner}{axis}Factor;',
                    f'int {owner}{axis}{edge} = PspllrMods::Get().widescreen ? {owner}->Render{axis}({argument}) : {value} * {owner}{axis}Factor;')
    # Shader scale describes its source texture, not its destination extent.
    text = all_exact(text, 'pipeline, pass_name);',
        'pipeline, pass_name, PspllrMods::Get().widescreen ? src->ScaleX() : 0.0f);', 2)
    text = replace_once(text, 'Get2DPipeline(shader), "565_to_depth");',
        'Get2DPipeline(shader), "565_to_depth", PspllrMods::Get().widescreen ? src->ScaleX() : 0.0f);')
    text = replace_once(text, 'Draw2DPipeline *pipeline, const char *tag) {',
        'Draw2DPipeline *pipeline, const char *tag, float scaleFactorX) {')
    text = replace_once(text, '(float)destH, linearFilter, scaleFactor);',
        '(float)destH, linearFilter, scaleFactor, scaleFactorX);')
    # Any horizontal-only scaling still requires a native-size color download.
    text = replace_once(text, 'if (vfb->renderScaleFactor == 1 || channel == RASTER_DEPTH)',
        'if (!vfb->IsScaled() || channel == RASTER_DEPTH)')
    text = replace_once(text, 'x * vfb->renderScaleFactor, y * vfb->renderScaleFactor,\n\t\t\tw * vfb->renderScaleFactor, h * vfb->renderScaleFactor,',
        'vfb->RenderX(x), vfb->RenderY(y),\n\t\t\tvfb->RenderX(x + w) - vfb->RenderX(x), vfb->RenderY(y + h) - vfb->RenderY(y),')
    # Debug crops use the selected FBO's actual axes, including after a limit.
    text = replace_once(text, 'int scale = vfb->renderScaleFactor;\n\n\tDraw::Framebuffer *bound',
        'int limitScale = 0;\n\n\tDraw::Framebuffer *bound')
    text = replace_once(text, 'maxScaleFactor > 0 && vfb->renderScaleFactor > maxScaleFactor',
        'maxScaleFactor > 0 && (vfb->ScaleX() > maxScaleFactor || vfb->ScaleY() > maxScaleFactor)')
    text = replace_once(text, '\t\t\tscale = maxScaleFactor;',
        '\t\t\tlimitScale = maxScaleFactor;')
    text = replace_once(text, 'x0 = std::min(x * scale, w);\n\t\ty0 = std::min(y * scale, h);\n\t\tw = std::min(cropW * scale, w - x0);\n\t\th = std::min(cropH * scale, h - y0);',
        'x0 = std::min(limitScale ? x * limitScale : vfb->RenderX(x), w);\n'
        '\t\ty0 = std::min(limitScale ? y * limitScale : vfb->RenderY(y), h);\n'
        '\t\tw = std::min((limitScale ? (x + cropW) * limitScale : vfb->RenderX(x + cropW)) - x0, w - x0);\n'
        '\t\th = std::min((limitScale ? (y + cropH) * limitScale : vfb->RenderY(y + cropH)) - y0, h - y0);')
    text = replace_once(text, 'const int scale = vfb->renderScaleFactor;\n\tconst int sw = w * scale;\n\tconst int sh = h * scale;',
        'const int sw = vfb->RenderX(w);\n\tconst int sh = vfb->RenderY(y + h) - vfb->RenderY(y);')
    text = all_exact(text, '0, y * scale, sw, sh,', '0, vfb->RenderY(y), sw, sh,', 2)
    text = replace_once(text, '&stencil[row * scale * sw]',
        '&stencil[(vfb->RenderY(y + row) - vfb->RenderY(y)) * sw]')
    text = replace_once(text, 'src[x * scale];', 'src[vfb->RenderX(x)];')
    files[name] = text.encode()

    name = 'GPU/Common/TextureCacheCommon.cpp'
    text = source(name)
    text = replace_once(text, r'''	u8 sf = vfb->renderScaleFactor;
	int x = gstate_c.curTextureXOffset * sf;
	int y = gstate_c.curTextureYOffset * sf;
	int desiredW = gstate.getTextureWidth(0) * sf;
	int desiredH = gstate.getTextureHeight(0) * sf;
	int w = std::min(desiredW, vfb->bufferWidth * sf - x);
	int h = std::min(desiredH, vfb->bufferHeight * sf - y);''', r'''	int x = vfb->RenderX(gstate_c.curTextureXOffset);
	int y = vfb->RenderY(gstate_c.curTextureYOffset);
	int desiredW = vfb->RenderX(gstate_c.curTextureXOffset + gstate.getTextureWidth(0)) - x;
	int desiredH = vfb->RenderY(gstate_c.curTextureYOffset + gstate.getTextureHeight(0)) - y;
	int w = std::min(desiredW, vfb->RenderX(vfb->bufferWidth) - x);
	int h = std::min(desiredH, vfb->RenderY(vfb->bufferHeight) - y);''')
    text = replace_once(text, 'clutXOffset * scale, clutYOffset * scale, (clutXOffset + 512.0f) * scale, (clutYOffset + 1.0f) * scale,',
        'chosenFramebuffer->RenderX(clutXOffset), chosenFramebuffer->RenderY(clutYOffset), chosenFramebuffer->RenderXf(clutXOffset + 512.0f), chosenFramebuffer->RenderYf(clutYOffset + 1.0f),')
    text = replace_once(text, '"copy_clut_to_temp");', '"copy_clut_to_temp", chosenFramebuffer->ScaleX());')
    text = replace_once(text, 'texWidth * framebuffer->renderScaleFactor;', 'framebuffer->RenderX(texWidth);')
    text = all_exact(text, ' / uDiv) * framebuffer->renderScaleFactor;', ' / uDiv) * framebuffer->ScaleX();', 2)
    text = all_exact(text, 'gstate_c.curTextureYOffset) * framebuffer->renderScaleFactor;',
        'gstate_c.curTextureYOffset) * framebuffer->ScaleY();', 2)
    text = replace_once(text, 'false, framebuffer->renderScaleFactor);',
        'false, framebuffer->renderScaleFactor, framebuffer->ScaleX());')
    files[name] = text.encode()

    # Retain the 24-byte uniform layout: offset 8 remains vertical/scalar,
    # offset 12 was unused zScale and now holds the optional horizontal scale.
    name = 'GPU/Common/Draw2D.cpp'
    text = source(name)
    text = replace_once(text, 'const UniformDef g_draw2Duniforms[2]', 'const UniformDef g_draw2Duniforms[3]')
    text = replace_once(text, '{ "float", "scaleFactor", 1},', '{ "float", "scaleFactor", 1},\n\t{ "float", "scaleFactorX", 2},')
    text = replace_once(text, '\tfloat zScale;', '\tfloat scaleFactorX;')
    text = replace_once(text, '{ "scaleFactor", -1, 1, UniformType::FLOAT1, 8 },',
        '{ "scaleFactor", -1, 1, UniformType::FLOAT1, 8 },\n\t{ "scaleFactorX", -1, 2, UniformType::FLOAT1, 12 },')
    text = replace_once(text, 'texSize / scaleFactor;', 'texSize / vec2(scaleFactorX, scaleFactor);')
    text = all_exact(text, 'int scaleFactor) {', 'int scaleFactor, float scaleFactorX) {', 2)
    text = replace_once(text, 'pipeline, srcWidth, srcHeight, scaleFactor);',
        'pipeline, srcWidth, srcHeight, scaleFactor, scaleFactorX);')
    text = replace_once(text, '\tub.scaleFactor = (float)scaleFactor;',
        '\tub.scaleFactor = (float)scaleFactor;\n\tub.scaleFactorX = scaleFactorX > 0.0f ? scaleFactorX : float(scaleFactor);')
    files[name] = text.encode()
    name = 'GPU/Common/Draw2D.h'
    text = source(name)
    text = replace_once(text, 'extern const UniformDef g_draw2Duniforms[2];',
        'extern const UniformDef g_draw2Duniforms[3];')
    text = replace_once(text, 'int scaleFactor = 0);', 'int scaleFactor = 0, float scaleFactorX = 0.0f);')
    text = replace_once(text, 'bool linear, int scaleFactor);', 'bool linear, int scaleFactor, float scaleFactorX = 0.0f);')
    files[name] = text.encode()
    # These existing feedback shaders group horizontal PSP pixels. Their
    # vertical paths continue using the unchanged scalar default.
    for name, count in (('GPU/Common/ReinterpretFramebuffer.cpp', 7),
                        ('GPU/Common/DepalettizeShaderCommon.cpp', 3)):
        text = all_exact(source(name), 'scaleFactor', 'scaleFactorX', count)
        files[name] = text.encode()


def _apply_image_aspect(files, root, git):
    def source(name):
        return files[name].decode() if name in files else git(root, 'show', 'HEAD:' + name) + '\n'
    name = 'GPU/Common/FramebufferManagerCommon.h'
    text = source(name)
    text = replace_once(text, 'struct VirtualFramebuffer {', '''struct VirtualFramebuffer {
    // Framing belongs to the color image, including partial updates and reuse.
    double pspllrSceneAspect = 480.0 / 272.0;''')
    text = replace_once(text, '\tVirtualFramebuffer *GetCurrentRenderVFB() const {', '''    void SetRenderSceneAspect(double aspect, bool fullScene) {
        if (currentRenderVfb_ && (aspect > 480.0 / 272.0 || fullScene ||
                currentRenderVfb_->pspllrSceneAspect == 480.0 / 272.0))
            currentRenderVfb_->pspllrSceneAspect = aspect;
    }
    bool SceneWriteCoversImage(const VirtualFramebuffer *image, int x1, int y1, int x2, int y2) const {
        if (!image || x1 > 0 || y1 > 0 || x2 < image->width || y2 < image->height) return false;
        const int bpp = BufferFormatBytesPerPixel(image->fb_format);
        const int stride = image->FbStrideInBytes();
        if (bpp <= 0 || stride <= 0) return false;
        // Allocation/stride padding is not image content. However, a currently
        // displayed offset view must also be wholly replaced before reset.
        for (u32 address : {displayFramebufPtr_, prevDisplayFramebufPtr_}) {
            if (!address || address < image->fb_address) continue;
            const uint64_t delta = uint64_t(address) - image->fb_address;
            if (delta >= uint64_t(stride) * image->bufferHeight) continue;
            if (delta % bpp || uint64_t(x2) < (delta % stride) / bpp + 480 ||
                    uint64_t(y2) < delta / stride + 272) return false;
        }
        return true;
    }
    void ResetRenderSceneAspectAfterClear(bool color, bool alpha, int x1, int y1, int x2, int y2) {
        auto *image = currentRenderVfb_;
        if (image && color && (alpha || image->fb_format == GE_FORMAT_565) &&
                SceneWriteCoversImage(image, x1, y1, x2, y2))
            image->pspllrSceneAspect = 480.0 / 272.0;
    }
    double pspllrPreparedSceneAspect_ = 480.0 / 272.0;
\tVirtualFramebuffer *GetCurrentRenderVFB() const {''')
    files[name] = text.encode()
    name = 'GPU/Common/FramebufferManagerCommon.cpp'
    text = source(name)
    anchor = 'void FramebufferManagerCommon::CopyDisplayToOutput(const DisplayLayoutConfig &config) {'
    functions = '''// Use the actual selected image before postshader/output rectangle caching.
static DisplayLayoutConfig PspllrImageLayout(const DisplayLayoutConfig &config, double aspect) {
    DisplayLayoutConfig selected = config;
    selected.bDisplayStretch = false;
    selected.fDisplayAspectRatio = PspllrMods::Get().widescreen ? float(aspect / (480.0 / 272.0)) : 1.0f;
    return selected;
}
static void PspllrObserveImageLayout(const DisplayLayoutConfig &layout, bool dirty) {
    PspllrMods::PublishAppliedSceneAspect(double(layout.fDisplayAspectRatio) * (480.0 / 272.0),
        PspllrMods::GetSceneAspectDecision(dirty));
}
'''
    text = replace_once(text, anchor, functions + anchor)
    start = text.index(anchor); end = text.index('\n// The framebuffer the display shows', start)
    copy = replace_once(text[start:end], '\t\tpresentation_->CopyToOutput(config);',
        '\t\tpresentation_->CopyToOutput(PspllrImageLayout(config, pspllrPreparedSceneAspect_));')
    text = text[:start] + copy + text[end:]
    anchor = 'void FramebufferManagerCommon::PrepareCopyDisplayToOutput(const DisplayLayoutConfig &config, bool reallyDirty) {'
    text = replace_once(text, anchor, anchor + '''
    pspllrPreparedSceneAspect_ = 480.0 / 272.0;
    auto imageConfig = PspllrImageLayout(config, pspllrPreparedSceneAspect_);''')
    # Exactly one publication per Prepare: blank, RAM/video, or selected VFB.
    a = text.index(anchor); b = text.index('\nvoid FramebufferManagerCommon::DecimateFBOs()', a)
    prepare = text[a:b]
    prepare = replace_once(prepare, '\tif (displayFramebufPtr_ == 0) {',
        '\tif (displayFramebufPtr_ == 0) {\n        PspllrObserveImageLayout(imageConfig, reallyDirty);')
    find = '\tVirtualFramebuffer *vfb = FindDisplayVFB(fbaddr, &offsetX, &offsetY);'
    prepare = replace_once(prepare, find, find + '''
    if (vfb) pspllrPreparedSceneAspect_ = vfb->pspllrSceneAspect;
    imageConfig = PspllrImageLayout(config, pspllrPreparedSceneAspect_);
    PspllrObserveImageLayout(imageConfig, reallyDirty);''')
    prepare = prepare.replace('DrawFramebufferToOutput(config,', 'DrawFramebufferToOutput(imageConfig,')
    prepare = prepare.replace('config.iInternalScreenRotation', 'imageConfig.iInternalScreenRotation').replace('config.iDisplayFilter', 'imageConfig.iDisplayFilter')
    prepare = prepare.replace('RunPostshaderPasses(config,', 'RunPostshaderPasses(imageConfig,')
    text = text[:a] + prepare + text[b:]
    # Actual complete color copies carry image metadata; depth/partial copies do not.
    anchor = '\t\t\t\t\tdst->fbo, dstX1, dstY1, dstX2, dstY2, false, dst->renderScaleFactor, pipeline, pass_name, PspllrMods::Get().widescreen ? src->ScaleX() : 0.0f);'
    a = text.index('void FramebufferManagerCommon::CopyToColorFromOverlappingFramebuffers(')
    b = text.index('\nDraw2DPipeline *FramebufferManagerCommon::GetReinterpretPipeline', a)
    color = replace_once(text[a:b], anchor, anchor + '''
                if (dstX1 <= 0 && dstY1 <= 0 && dstX2 >= dst->RenderX(dst->width) && dstY2 >= dst->RenderY(dst->height))
                    dst->pspllrSceneAspect = src->pspllrSceneAspect;''')
    text = text[:a] + color + text[b:]
    anchor = '\tif (useCopy) {\n\t\t// glBlitFramebuffer can clip'
    text = replace_once(text, anchor, '''    if (channel == RASTER_COLOR && srcX1 <= 0 && srcY1 <= 0 &&
            srcX2 >= src->RenderX(src->width) && srcY2 >= src->RenderY(src->height) &&
            dstX1 <= 0 && dstY1 <= 0 && dstX2 >= dst->RenderX(dst->width) && dstY2 >= dst->RenderY(dst->height))
        dst->pspllrSceneAspect = src->pspllrSceneAspect;
\tif (useCopy) {
\t\t// glBlitFramebuffer can clip''')
    # Full native memory uploads overwrite the image; failed/partial uploads do not.
    native = '''            if (channel == RASTER_COLOR && SceneWriteCoversImage(vfb, dstX, dstY, dstX + width, dstY + height))
                vfb->pspllrSceneAspect = 480.0 / 272.0;
'''
    a = text.index('void FramebufferManagerCommon::DrawPixels('); b = text.index('\nbool FramebufferManagerCommon::BindFramebufferAsColorTexture', a)
    pixels = text[a:b]
    if '\t\t\tgpuStats.perFrame.numUploads++;' in pixels:
        pixels = replace_once(pixels, '\t\t\tgpuStats.perFrame.numUploads++;', native + '\t\t\tgpuStats.perFrame.numUploads++;')
    else:
        assert 'UpdateFramebuffer(vfb->fbo' not in pixels
    anchor = '\t\tdraw_->Invalidate(InvalidationFlags::CACHED_RENDER_STATE);\n\t}\n\tgstate_c.Dirty(DIRTY_ALL_RENDER_STATE);'
    pixels = replace_once(pixels, anchor, native + anchor)
    text = text[:a] + pixels + text[b:]
    files[name] = text.encode()
    name = 'GPU/D3D11/DrawEngineD3D11.cpp'
    text = source(name)
    anchor = '\t\t\tdraw_->Clear(clearFlag, clearColor, clearDepth, clearStencil);'
    text = replace_once(text, anchor, anchor + '''
            framebufferManager_->ResetRenderSceneAspectAfterClear(gstate.isClearModeColorMask(),
                gstate.isClearModeAlphaMask(), gstate.getScissorX1(), gstate.getScissorY1(),
                gstate.getScissorX2() + 1, gstate.getScissorY2() + 1);''')
    files[name] = text.encode()
    return files

def _apply_image_dirty_accessor(files, root):
    from xmb_build import git
    # Inspect the same pending-image decision that the normal HLE display
    # path passes to PrepareCopyDisplayToOutput. FramebufferReallyDirty()
    # consumes state and must never be used as an observer here.
    for source, anchor, getter in (
        ('GPU/GPUCommon.h', '\tvirtual void SetCurFramebufferDirty(bool dirty) = 0;',
         '\tvirtual bool CurFramebufferDirty() const { return true; }'),
        ('GPU/GPUCommonHW.h', '\tvoid SetCurFramebufferDirty(bool dirty) override { curFramebufferDirty_ = dirty; }',
         '\tbool CurFramebufferDirty() const override { return curFramebufferDirty_; }'),
    ):
        body = files[source].decode() if source in files else git(root, 'show', 'HEAD:' + source) + '\n'
        files[source] = replace_once(body, anchor, anchor + '\n' + getter).encode()
    return files


def apply(files, root):
    from pspllr_entry import CPP
    from xmb_build import git, GIT
    files = dict(files)
    name = 'headless/Headless.cpp'
    text = files[name].decode()
    if not text.endswith(CPP):
        raise ValueError('Window host requires the exact owned session entry')
    text = text[:-len(CPP)] + session_cpp()
    # The same interface has explicit unsupported/no-op definitions off Windows.
    text = replace_once(text, '#include "Compare.h"', '#include "Core/FrameTiming.h"\n#include "Core/PspllrRenderQuality.h"\n#include "Common/System/Display.h"\n#include "headless/PspllrWindow.h"\n#include "Compare.h"')
    # The core defers the normal-speed wait until submission. The owned host
    # must perform it just as NativeApp does between EndFrame and Present.
    text = replace_once(text, '\tdraw->EndFrame();',
                        '\tg_frameTiming.ComputePresentMode(draw, false);\n'
                        '\tdraw->EndFrame();\n\tg_frameTiming.PostSubmit();')
    text = replace_once(text, 'draw->Present(Draw::PresentMode::FIFO);',
                        'draw->Present(g_frameTiming.PresentMode());')
    text = replace_once(text, 'void System_AudioGetDebugStats(char *buf, size_t bufSize) { if (buf) buf[0] = \'\\0\'; }',
                        'void System_AudioGetDebugStats(char *buf, size_t bufSize) { PspllrWindow::AudioStats(buf, bufSize); }')
    text = replace_once(text, 'void System_AudioClear() {}', 'void System_AudioClear() { PspllrWindow::ClearAudio(); }')
    text = replace_once(text, 'void System_AudioPushSamples(const s32 *audio, int numSamples, float volume) {}',
                        'void System_AudioPushSamples(const s32 *audio, int numSamples, float volume) { PspllrWindow::AudioSamples(audio, numSamples, volume); }')
    text = replace_once(text, '\tif (prop == SYSPROP_SYSTEMVERSION)',
        '\tif (prop == SYSPROP_AUDIO_SAMPLE_RATE) return PspllrWindow::AudioRate();\n'
        '\tif (prop == SYSPROP_AUDIO_FRAMES_PER_BUFFER) return PspllrWindow::AudioPeriod();\n'
        '\tif (prop == SYSPROP_SYSTEMVERSION)')
    text = replace_once(text, 'case SYSPROP_IS_HEADLESS: return true;', 'case SYSPROP_IS_HEADLESS: return false;')
    text = replace_once(text, '\tg_Config.iForceEnableHLE = 0;',
        '\tg_Config.iForceEnableHLE = 0;\n'
        '\t// Fresh profiles default to normal audio; explicit player choices survive.\n'
        '\tg_Config.bDumpAudio = false;\n'
        '\tg_Config.iInternalResolution = PspllrMods::Get().internalResolution;\n'
        '\tif (PspllrMods::Get().supersampling == 2) g_Config.vPostShaderNames = {"SSAA(Gauss)"};')
    text = replace_once(text, 'coreParameter.enableSound = false;', 'coreParameter.enableSound = g_Config.bEnableSound;')
    # Set the default before appended settings, preserving explicit False.
    text = replace_once(text, '\tg_Config.bEnableSound = false;', '\tg_Config.bEnableSound = true; // Owned default; appended config can override.')
    text = replace_once(text, 'coreParameter.fastForward = true;', 'coreParameter.fastForward = false;')
    text = replace_once(text, 'g_Config.iInternalResolution = cmdLineOptions.resolutionScale.value_or(1);',
                        'g_Config.iInternalResolution = PspllrMods::Get().internalResolution;')
    text = replace_once(text, 'coreParameter.renderScaleFactor = cmdLineOptions.resolutionScale.value_or(1);',
                        'coreParameter.renderScaleFactor = PspllrMods::Get().internalResolution;')
    text = replace_once(text, 'coreParameter.pixelWidth = 480 * coreParameter.renderScaleFactor;', 'coreParameter.pixelWidth = 960;')
    text = replace_once(text, 'coreParameter.pixelHeight = 272 * coreParameter.renderScaleFactor;', 'coreParameter.pixelHeight = 544;')
    text = replace_once(text, 'if (GetGPUBackend() == GPUBackend::VULKAN ||',
                        'if (GetGPUBackend() == GPUBackend::DIRECT3D11 || GetGPUBackend() == GPUBackend::VULKAN ||')
    text = replace_once(text, '\n\tSystem_Notify(SystemNotification::BOOT_DONE);',
                        '\n\tSystem_Notify(SystemNotification::BOOT_DONE);\n\tPspllrWindow::Show();')
    text = replace_once(text, '\n\t\tsleep_ms(1, "auto-test");',
        '\n\t\tif (!PspllrWindow::Events()) { PSP_Shutdown(true); return false; }\n'
        '\t\tsleep_ms(1, "auto-test");')
    text = replace_once(text, '\n\t\t\t\tsleep_ms(1, "auto-test");',
        '\n\t\t\t\tif (!PspllrWindow::Events()) { PSP_Shutdown(true); return false; }\n'
        '\t\t\t\tsleep_ms(1, "auto-test");')
    text = replace_once(text, '\t\tSaveState::Process();',
        '\t\tif (!PspllrWindow::Poll()) { Core_Stop(); break; }\n\t\tSaveState::Process();')
    # An unattended/normal play session has no debugger to resume a guest
    # exception. Preserve the stop, but never report it as a healthy exit or
    # a complete healthy diagnostic recording.
    text = replace_once(text,
        '\t\tif (coreState == CORE_STEPPING_CPU && !opt.debugger) {\n\t\t\tbreak;\n\t\t}',
        UNHANDLED_CPU_STOP.strip('\n'))
    text = replace_once(text, '(opt.presses.empty() ? 10 : 60)', '60')
    text = replace_once(text, '\t\t\t\tEndDrawFrame(draw);\n\t\t\t\tdraw->BeginFrame',
        '\t\t\t\tif (gpu) {\n'
        '\t\t\t\t\tif (PspllrMods::Get().widescreen) {\n'
        '\t\t\t\t\t\t// The title publishes its consumed GE scene aspect while decoding.\n'
        '\t\t\t\t\t\t// Drain before layout: preparation caches the output/postshader rect.\n'
        '\t\t\t\t\t\tgpu->FlushPendingDrawing();\n'
        '\t\t\t\t\t\tgpu->Flush();\n'
        '\t\t\t\t\t}\n'
        '\t\t\t\t\tgpu->PrepareCopyDisplayToOutput(g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape));\n'
        '\t\t\t\t\tdraw->BindFramebufferAsRenderTarget(draw->GetPrimarySwapchain(), {RPAction::CLEAR, RPAction::DONT_CARE, RPAction::DONT_CARE}, "PSPLLR window");\n'
        '\t\t\t\t\tgpu->CopyDisplayToOutput(g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape));\n'
        '\t\t\t\t}\n\t\t\t\tEndDrawFrame(draw);\n\t\t\t\tdraw->BeginFrame')
    marker = 'static bool RunAutoTest('
    if text.count(marker) != 1:
        raise ValueError('Missing owned host frame insertion')
    text = text.replace(marker, FRAME + '\n' + marker, 1)
    text = replace_once(text, 'static bool RunAutoTest(GraphicsContext *graphicsContext, CoreParameter &coreParameter, const AutoTestOptions &opt) {',
        'static bool RunAutoTest(GraphicsContext *graphicsContext, CoreParameter &coreParameter, const AutoTestOptions &opt) {\n'
        '\tif (!PspllrApplyInitialQuality(graphicsContext, coreParameter)) return false;')
    text, count = re.subn(r'(?m)^([ \t]*)gpu->BeginHostFrame\(',
        r'\1PspllrApplyFramePresentation(graphicsContext);\n\1gpu->BeginHostFrame(', text)
    if count != 3:
        raise ValueError('Changed owned host frame boundaries')
    files[name] = text.encode()
    _apply_image_dirty_accessor(files, root)
    files['headless/PspllrWindow.h'] = API.encode()
    files['headless/PspllrWindowInput.h'] = INPUT.encode()
    files['headless/PspllrWindowSDL.h'] = SDL_INPUT.encode()
    files['Core/PspllrRenderQuality.h'] = QUALITY.encode()
    presentation_name = 'GPU/Common/PresentationCommon.cpp'
    presentation = files.get(presentation_name, git(root, 'show', 'HEAD:' + presentation_name).encode()).decode()
    presentation = replace_once(presentation, '#include "Core/Config.h"',
        '#include "Core/Config.h"\n#include "Core/PspllrRenderQuality.h"')
    anchor = '\tif (zoom <= 1 || firstIsUpscalingFilter)\n\t\tzoom = 1;'
    presentation = replace_once(presentation, anchor, anchor + r'''
    if (PspllrMods::Get().supersampling == 2) {
        // The owned host admits this exact scale against real device caps
        // before core startup and before each resize. Never fight its size
        // with the donor's width-only SSAA auto mode.
        int selected = 0;
        const bool valid = PspllrRenderQuality::ScaleFor(PSP_CoreParameter().pixelWidth,
            PSP_CoreParameter().pixelHeight, std::numeric_limits<std::uint32_t>::max(), selected);
        _assert_(valid);
        zoom = selected;
    }
''')
    presentation = replace_once(presentation, '\t\t*width = 480 * zoom;\n\t\t*height = 272 * zoom;',
        '\t\t*width = PspllrRenderQuality::RasterWidth(480, zoom, PspllrRenderQuality::BaseWidthFor(\n'
        '\t\t\tPSP_CoreParameter().pixelWidth, PSP_CoreParameter().pixelHeight));\n\t\t*height = 272 * zoom;')
    files[presentation_name] = presentation.encode()
    # Device creation requests FL12 too. The donor's omitted cases otherwise
    # report a false 2048 texture limit on those devices, rejecting valid SSAA.
    caps_name = 'Common/GPU/D3D11/thin3d_d3d11.cpp'
    caps = files[caps_name].decode() if caps_name in files else git(root, 'show', 'HEAD:' + caps_name) + '\n'
    caps = replace_once(caps, '\tswitch (featureLevel_) {\n\tcase D3D_FEATURE_LEVEL_11_1:',
        '\tswitch (featureLevel_) {\n\tcase D3D_FEATURE_LEVEL_12_1:\n\tcase D3D_FEATURE_LEVEL_12_0:\n\tcase D3D_FEATURE_LEVEL_11_1:')
    files[caps_name] = caps.encode()
    for asset in ('assets/shaders/defaultshaders.ini', 'assets/shaders/fxaa.vsh', 'assets/shaders/GaussianDownscale.fsh'):
        files[asset] = subprocess.check_output([str(GIT), '-C', str(root), 'show', 'HEAD:' + asset])
    original = git(root, 'show', 'HEAD:headless/WindowsHeadlessHost.cpp')
    files['headless/WindowsHeadlessHost.cpp'] = (original[:original.index('#include')] + WINDOW).encode()
    # Freeze the selected audio/input source boundary. These retain donor
    # identity; the audio startup guard below is an explicit adaptation.
    from xmb_build import GIT
    for source in ('Windows/WASAPIContext.cpp', 'Windows/WASAPIContext.h',
                   'Core/HW/StereoResampler.cpp', 'Core/HW/StereoResampler.h',
                   'Common/Audio/AudioBackend.h', 'Core/HLE/sceCtrl.h'):
        files[source] = subprocess.check_output([str(GIT), '-C', str(root), 'show', 'HEAD:' + source])
    project = git(root, 'show', 'HEAD:headless/Headless.vcxproj') + '\n'
    project = replace_once(project, '<ClCompile Include="WindowsHeadlessHost.cpp" />',
        '<ClCompile Include="WindowsHeadlessHost.cpp" />\n'
        '    <ClCompile Include="..\\Windows\\WASAPIContext.cpp" />')
    # WASAPIContext's endpoint thread uses MMCSS. Default Windows COM libs are
    # retained; no app/NativeApp/screen manager is linked into the host.
    project = project.replace('<AdditionalDependencies>', '<AdditionalDependencies>avrt.lib;ole32.lib;')
    # This host owns a normal game window. Keep the existing main/argv entry,
    # but do not allocate a second console when the packaged game is launched.
    if '<SubSystem>Console</SubSystem>' not in project:
        raise ValueError('Missing owned window subsystem selection')
    project = project.replace('<SubSystem>Console</SubSystem>',
        '<SubSystem>Windows</SubSystem><EntryPointSymbol>mainCRTStartup</EntryPointSymbol>')
    files['headless/Headless.vcxproj'] = project.encode()
    # The renderer's original app error path offers a different backend and
    # restarts the donor app. This session has a fixed backend and no app UI.
    graphics = git(root, 'show', 'HEAD:Windows/GPU/D3D11Context.cpp') + '\n'
    start = graphics.index('\tif (hr == E_FAIL) {', graphics.index('bool D3D11Context::InitAPI('))
    end = graphics.index('\n\t// Success, update the device name.', start)
    graphics = graphics[:start] + (
        '\tif (FAILED(hr)) {\n'
        '\t\tif (errorMessage) *errorMessage = "PSPLLR: selected D3D11 initialization failed";\n'
        '\t\treturn false;\n\t}\n') + graphics[end:]
    files['Windows/GPU/D3D11Context.cpp'] = graphics.encode()
    audio_name = 'Windows/WASAPIContext.cpp'
    audio = files[audio_name].decode()
    audio = replace_once(audio, '\t*revertedToDefault = false;',
        '\t*revertedToDefault = false;\n'
        '\t// Construction can fail before an endpoint enumerator exists.\n'
        '\tif (!enumerator_) {\n'
        '\t\tSetErrorString("PSPLLR: Windows audio device enumeration unavailable", E_UNEXPECTED);\n'
        '\t\treturn false;\n\t}\n')
    files[audio_name] = audio.encode()
    _apply_raster_extent(files, root, git)
    _apply_image_aspect(files, root, git)
    return files
