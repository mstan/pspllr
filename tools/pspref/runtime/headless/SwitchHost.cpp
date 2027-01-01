// SPDX-License-Identifier: GPL-3.0-only
#include "headless/PspllrWindow.h"
#include "headless/PspllrInput.h"
#include "Core/PspllrStickCamera.h"
#include "Common/GPU/GraphicsContext.h"
#include "Common/GPU/OpenGL/GLCommon.h"
#include "Common/GPU/OpenGL/GLFeatures.h"
#include "Common/GPU/OpenGL/GLRenderManager.h"
#include "Common/GPU/thin3d_create.h"
#include "Core/Config.h"
#include "Core/System.h"
#include "GPU/GPUState.h"
#include "recomp_audio.h"
#include "recomp_platform.h"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

namespace PspllrWindow {
static SDL_Window *window;
static RpHost host;
// A single physical slot includes handheld Joy-Cons and paired player one.
// The shared profile must match the same nonempty identity on reconnect.
static constexpr char playerOne[] = "switch:player1";
static PadState pad;
static ri_device device;
static PspllrInput::Profile profile;
static std::mutex inputMutex;
static PspllrInput::Sample snapshot;
static std::atomic<bool> running{false}, resized{false};
static SDL_AudioDeviceID audio;
static recomp_audio *bridge;
static std::vector<int16_t> pcm;
static u32 previous;

// SDL and the applet lifecycle belong to the display thread. Publish a
// snapshot to the PSP thread without polling devices from that thread.
static void Pump() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) rp_event(&host, &e);
    if (!rp_poll(&host)) running = false;
    padUpdate(&pad);
    const bool connected = padIsConnected(&pad);
    if (connected) {
        // Map by position: PSP Cross is the lower face button (Switch B).
        static constexpr uint64_t buttons[] = {
            HidNpadButton_B, HidNpadButton_A, HidNpadButton_Y, HidNpadButton_X,
            HidNpadButton_Minus, 0, HidNpadButton_Plus, HidNpadButton_StickL,
            HidNpadButton_StickR, HidNpadButton_L, HidNpadButton_R, HidNpadButton_Up,
            HidNpadButton_Down, HidNpadButton_Left, HidNpadButton_Right
        };
        const auto held = padGetButtons(&pad);
        device.buttons = 0;
        for (unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i)
            if (held & buttons[i]) device.buttons |= 1u << i;
        for (unsigned i = 0; i < 2; ++i) {
            const auto stick = padGetStickPos(&pad, i);
            device.axes[2*i] = int16_t(std::clamp<int>(stick.x, -32768, 32767));
            device.axes[2*i+1] = int16_t(std::clamp<int>(-stick.y, -32768, 32767));
        }
    }
    const auto sample = profile.Read(&device, connected ? 1 : 0, nullptr, 0, !host.suspended);
    std::lock_guard<std::mutex> lock(inputMutex);
    snapshot = sample;
}
bool Events() { return running; }
bool Poll() {
    PspllrInput::Sample value;
    { std::lock_guard<std::mutex> lock(inputMutex); value = snapshot; }
    __CtrlUpdateButtons(value.buttons, previous & ~value.buttons);
    __CtrlSetAnalogXY(CTRL_STICK_LEFT, value.x, value.y);
    if (PspllrStickCamera::settings.on) __CtrlSetAnalogXY(CTRL_STICK_RIGHT, value.secondX, value.secondY);
    previous = value.buttons;
    return running;
}
bool SendPad(uint32_t, int16_t, int16_t, int16_t, int16_t) { return false; }
bool Unattended() { return false; }
double RefreshRate() { return 60.0; }
bool TakeResize(int &w, int &h) {
    if (!resized.exchange(false)) return false;
    w = 1280; h = 720;
    return true;
}
void KeepResize() { resized = true; }
bool RequestResize(int w, int h) { return w == 1280 && h == 720; }
void Show() {}

static void Pull(void *, Uint8 *out, int bytes) {
    recomp_audio_pull(bridge, reinterpret_cast<int16_t *>(out), bytes / 4);
}
int AudioRate() { return 48000; }
int AudioPeriod() { return 1024; }
void AudioSamples(const int32_t *data, int frames, float volume) {
    if (!audio || frames <= 0 || !data) return;
    pcm.resize(size_t(frames) * 2);
    for (size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = int16_t(std::clamp(data[i] * volume, -32768.f, 32767.f));
    SDL_LockAudioDevice(audio);
    recomp_audio_push(bridge, pcm.data(), frames);
    SDL_UnlockAudioDevice(audio);
}
void ClearAudio() {
    if (!audio) return;
    SDL_LockAudioDevice(audio);
    recomp_audio_reset(bridge);
    SDL_UnlockAudioDevice(audio);
}
void AudioStats(char *out, size_t n) {
    if (!out || !n || !audio) return;
    SDL_LockAudioDevice(audio);
    const double ms = recomp_audio_fill_ms(bridge);
    SDL_UnlockAudioDevice(audio);
    snprintf(out, n, "Audio bridge 48000 Hz, %.1f ms", ms);
}
void Shutdown() {
    running = false;
    if (audio) SDL_CloseAudioDevice(audio);
    audio = 0;
    if (bridge) recomp_audio_destroy(bridge);
    bridge = nullptr;
    profile.Shutdown();
    if (window) SDL_DestroyWindow(window);
    window = nullptr;
    SDL_Quit();
}

class SwitchGL final : public GraphicsContext {
    SDL_GLContext gl = nullptr;
    Draw::DrawContext *draw = nullptr;
    GLRenderManager *manager = nullptr;
public:
    bool InitAPI(void *, std::string *, std::string *error) override {
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) < 0) {
            *error = SDL_GetError(); return false;
        }
        rp_init(&host, {});
        rp_gameplay(&host, true);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
        window = SDL_CreateWindow("PSPLLR", 0, 0, 1280, 720, rp_window_flags(SDL_WINDOW_OPENGL));
        if (!window || !(gl = SDL_GL_CreateContext(window))) {
            *error = SDL_GetError(); return false;
        }
        SDL_GL_SetSwapInterval(1);
        gl_extensions.IsCoreContext = true;
        glewExperimental = GL_TRUE;
        if (glewInit() != GLEW_OK) { *error = "OpenGL initialization failed"; return false; }
        glGetError();
        CheckGLExtensions();
        SetGPUBackend(GPUBackend::OPENGL);
        draw = Draw::T3DCreateGLContext(false);
        if (!draw || !draw->CreatePresets()) { *error = "OpenGL shaders failed"; return false; }
        manager = reinterpret_cast<GLRenderManager *>(draw->GetNativeObject(Draw::NativeObject::RENDER_MANAGER));
        // Let display timing drop one draw only when late. Never turn this
        // into fixed frame skipping when buffer effects are disabled.
        if (!g_Config.bSkipBufferEffects) {
            g_Config.bAutoFrameSkip = true;
            g_Config.iFrameSkip = 1;
        }
        manager->SetInflightFrames(g_Config.iInflightFrames);
        manager->SetSwapFunction([] { SDL_GL_SwapWindow(window); });
        uint16_t keys[PspllrInput::ActionCount]{};
        padInitializeDefault(&pad);
        device.id = 1;
        PspllrInput::Text(device.physical_key, sizeof(device.physical_key), playerOne);
        if (!profile.Init(keys, false, true, "", playerOne)) { *error = "Controller setup failed"; return false; }
        rab_config config;
        rab_config_defaults(&config);
        config.channels = 2;
        config.source_rate = 44100;
        config.host_rate = AudioRate();
        bridge = recomp_audio_create(&config);
        if (!bridge) { *error = "Audio bridge setup failed"; return false; }
        SDL_AudioSpec spec{};
        spec.freq = AudioRate(); spec.samples = AudioPeriod();
        spec.format = AUDIO_S16SYS; spec.channels = 2; spec.callback = Pull;
        audio = SDL_OpenAudioDevice(nullptr, 0, &spec, nullptr, 0);
        if (!audio) { *error = SDL_GetError(); return false; }
        SDL_PauseAudioDevice(audio, 0);
        running = resized = true;
        Pump();
        return true;
    }
    void ShutdownSurface() override { delete draw; draw = nullptr; }
    void ShutdownAPI() override { if (gl) SDL_GL_DeleteContext(gl); gl = nullptr; }
    bool NeedsSeparateEmuThread() const override { return true; }
    Draw::DrawContext *GetDrawContext() override { return draw; }
    void ThreadStart() override { manager->ThreadStart(draw); }
    bool ThreadFrame() override { Pump(); return manager->ThreadFrame(); }
    void ThreadEnd() override { manager->ThreadEnd(); }
    void NotifyEmuThreadExit() override { manager->NotifyEmuThreadExit(); }
    void Resize() override {}
};
GraphicsContext *CreateSwitchGL() { return new SwitchGL(); }
}
