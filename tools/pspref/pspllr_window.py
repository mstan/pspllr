# SPDX-License-Identifier: GPL-3.0-only
"""Own the Windows session host; adopt the existing D3D11/core/audio components.

This is a build-selected host adapter, not the donor application. The portable
headless entry stays available. Other hosts reject this adapter before startup.
"""
from xmb_native_leaf import replace_once

HOST = 'pspllr-win32-session-v1'
PRESENTATION = 'windowed-no-application-navigation'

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
    struct Sample { u32 buttons; float x, y; };
    Sample Read(const XINPUT_STATE *pad) const {
        Sample out{};
        if (!focused) return out;
        const unsigned codes[] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT,
            'X', 'A', 'Z', 'S', 'Q', 'W', VK_RETURN, VK_RSHIFT};
        const u32 bits[] = {CTRL_UP, CTRL_DOWN, CTRL_LEFT, CTRL_RIGHT,
            CTRL_CROSS, CTRL_CIRCLE, CTRL_SQUARE, CTRL_TRIANGLE,
            CTRL_LTRIGGER, CTRL_RTRIGGER, CTRL_START, CTRL_SELECT};
        for (unsigned i = 0; i < 12; ++i) if (keys[codes[i]]) out.buttons |= bits[i];
        if (pad) {
            out.buttons |= PadButtons(pad->Gamepad.wButtons);
            out.x = Axis(pad->Gamepad.sThumbLX);
            out.y = -Axis(pad->Gamepad.sThumbLY);
        }
        if (keys['J'] || keys['L']) out.x = float(keys['L']) - float(keys['J']);
        if (keys['I'] || keys['K']) out.y = float(keys['K']) - float(keys['I']);
        return out;
    }
};
}
'''

WINDOW = r'''
// SPDX-License-Identifier: GPL-3.0-only
// PSPLLR owns this host. PPSSPP/Dolphin StereoResampler and PPSSPP WASAPIContext
// are adopted with retained notices; WASAPI has an explicit startup-failure guard.
#include "ppsspp_config.h"
#include "headless/WindowsHeadlessHost.h"
#include "headless/PspllrWindow.h"
#include "headless/PspllrWindowInput.h"
#include "Common/GPU/GraphicsContext.h"
#include "Core/HW/StereoResampler.h"
#include "Windows/WASAPIContext.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>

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
static std::unique_ptr<WASAPIContext> audio;
static std::unique_ptr<StereoResampler> resampler;
static std::mutex audioMutex;

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CLOSE: closing = true; input.Focus(false); return 0;
    case WM_SETFOCUS: input.Focus(true); return 0;
    case WM_KILLFOCUS: input.Focus(false); return 0;
    case WM_KEYDOWN: case WM_KEYUP:
        input.Key((unsigned)wparam, message == WM_KEYDOWN, (unsigned(lparam) >> 16) & 255);
        return 0;
    case WM_SYSKEYUP:
        input.Key((unsigned)wparam, false, (unsigned(lparam) >> 16) & 255);
        break;  // Preserve the normal Alt+F4 system path.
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
    input.Focus(GetForegroundWindow() == window && !IsIconic(window));
    XINPUT_STATE state{};
    const bool connected = input.focused && getPad && getPad(0, &state) == ERROR_SUCCESS;
    const auto value = input.Read(connected ? &state : nullptr);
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
    // Fixed client size for this bounded host; no inherited fullscreen/config
    // placement, donor menus, application screens, or desktop focus commands.
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rect{0, 0, 960, 544};
    if (!AdjustWindowRectEx(&rect, style, FALSE, 0)) return nullptr;
    window = CreateWindowExW(0, cls.lpszClassName, L"PSPLLR", style,
        CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
        nullptr, nullptr, cls.hInstance, nullptr);
    if (!window) return nullptr;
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
    desc->data1 = cls.hInstance;
    desc->data2 = window;
    desc->winsys = WindowSystem::WINDOWSYSTEM_WIN32;
    return window;
}
void DestroyHiddenWindow(void *, WindowDesc) { PspllrWindow::Shutdown(); }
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


def apply(files, root):
    from pspllr_entry import CPP
    from xmb_build import git
    files = dict(files)
    name = 'headless/Headless.cpp'
    text = files[name].decode()
    if not text.endswith(CPP):
        raise ValueError('Window host requires the exact owned session entry')
    text = text[:-len(CPP)] + session_cpp()
    # The same interface has explicit unsupported/no-op definitions off Windows.
    text = replace_once(text, '#include "Compare.h"', '#include "Core/FrameTiming.h"\n#include "headless/PspllrWindow.h"\n#include "Compare.h"')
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
        '\tg_Config.bEnableSound = true;\n'
        '\tg_Config.bDumpAudio = false;\n'
        '\tg_Config.iGameVolume = VOLUMEHI_FULL;\n'
        '\tg_Config.iReverbVolume = VOLUMEHI_FULL;')
    text = replace_once(text, 'coreParameter.enableSound = false;', 'coreParameter.enableSound = true;')
    text = replace_once(text, 'coreParameter.fastForward = true;', 'coreParameter.fastForward = false;')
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
    text = replace_once(text, '(opt.presses.empty() ? 10 : 60)', '60')
    text = replace_once(text, '\t\t\t\tEndDrawFrame(draw);\n\t\t\t\tdraw->BeginFrame',
        '\t\t\t\tif (gpu) {\n'
        '\t\t\t\t\tgpu->PrepareCopyDisplayToOutput(g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape));\n'
        '\t\t\t\t\tdraw->BindFramebufferAsRenderTarget(draw->GetPrimarySwapchain(), {RPAction::CLEAR, RPAction::DONT_CARE, RPAction::DONT_CARE}, "PSPLLR window");\n'
        '\t\t\t\t\tgpu->CopyDisplayToOutput(g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape));\n'
        '\t\t\t\t}\n\t\t\t\tEndDrawFrame(draw);\n\t\t\t\tdraw->BeginFrame')
    files[name] = text.encode()
    files['headless/PspllrWindow.h'] = API.encode()
    files['headless/PspllrWindowInput.h'] = INPUT.encode()
    original = git(root, 'show', 'HEAD:headless/WindowsHeadlessHost.cpp')
    files['headless/WindowsHeadlessHost.cpp'] = (original[:original.index('#include')] + WINDOW).encode()
    # Freeze the selected audio/input source boundary. These retain donor
    # identity; the audio startup guard below is an explicit adaptation.
    import subprocess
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
    return files
