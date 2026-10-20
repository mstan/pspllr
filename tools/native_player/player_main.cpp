// Experimental native pilot player.
//
// This translation unit is deliberately linked against the already-built,
// guarded donor host objects.  It owns the SDL presentation/input/audio
// boundary; the guest, GE and service behavior remain in those donor objects.

#include "ge_gl.hpp"
#include "kernel.hpp"

#if defined(PSPRECOMP_NATIVE_RENDERER)
#include "renderer_bridge.hpp"
#endif

#include "psprecomp/elf32.hpp"
#include "psprecomp/interpreter.hpp"
#include "psprecomp/runtime.hpp"

#if defined(PSPRECOMP_NATIVE_MPEG)
#if !defined(PSPRECOMP_NATIVE_RENDERER)
#error "Native movie output requires the CPU framebuffer renderer bridge"
#endif
#include "native_mpeg.hpp"
#endif

#include <SDL.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <set>
#include <sstream>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace psprecomp {
void register_dynamic_code();
}

namespace {

constexpr std::uint32_t kWidth = 480u;
constexpr std::uint32_t kHeight = 272u;
// Match the donor's interactive runner. Its 50 ms batch-tool slice can keep
// scheduling after this frame's functional guest clock has reached its cap.
constexpr double kGuestSliceBudgetMs = 12.0;

// PSP sceCtrl button values.  SDL input is translated to these values before
// Kernel::set_pad, so the guest observes the same ABI as a PSP controller.
constexpr std::uint32_t kSelect = 0x000001u;
constexpr std::uint32_t kStart = 0x000008u;
constexpr std::uint32_t kUp = 0x000010u;
constexpr std::uint32_t kRight = 0x000020u;
constexpr std::uint32_t kDown = 0x000040u;
constexpr std::uint32_t kLeft = 0x000080u;
constexpr std::uint32_t kLTrigger = 0x000100u;
constexpr std::uint32_t kRTrigger = 0x000200u;
constexpr std::uint32_t kTriangle = 0x001000u;
constexpr std::uint32_t kCircle = 0x002000u;
constexpr std::uint32_t kCross = 0x004000u;
constexpr std::uint32_t kSquare = 0x008000u;

struct Press {
    int frame{};
    int length{};
    std::uint32_t buttons{};
};

struct Session {
    std::unique_ptr<psprecomp::Runtime> runtime;
    std::unique_ptr<pspweb::Kernel> kernel;
    std::unique_ptr<pspweb::GeGl> gl;
    GLuint out_fbo{};
    GLuint out_texture{};
    std::vector<std::uint8_t> rgba = std::vector<std::uint8_t>(kWidth * kHeight * 4u);
    std::atomic<int> scale{1};
    bool use_gl{};
    bool running{};
    bool hidden{};
    bool muted{};
    bool threaded_ge{};
    bool push_keytest{};
    std::string title;
    std::string ge_vendor;
    std::string ge_renderer;
    std::string ge_version;

    SDL_Window *window{};
    SDL_Renderer *renderer{};
    SDL_Texture *texture{};
    SDL_AudioDeviceID audio_device{};
    std::vector<SDL_GameController *> controllers;

    std::vector<std::uint8_t> previous_rgba;
    std::set<std::uint64_t> frame_hashes;
    std::uint64_t fresh_presents{};
    std::uint64_t guest_step_captures{};
    std::uint64_t changed_pixel_frames{};
    std::uint64_t changed_pixels{};
    std::uint64_t renderer_readback_frames{};
    std::uint64_t renderer_readback_hash{};
    std::vector<std::uint8_t> renderer_readback;
    int renderer_readback_width{};
    int renderer_readback_height{};
    std::uint64_t audio_queue_calls{};
    std::uint64_t audio_frames{};
    std::uint64_t audio_bytes{};
    std::uint64_t audio_queue_errors{};
    std::uint64_t pad_calls{};
    std::uint64_t pad_changes{};
    std::uint64_t synthetic_events{};
    std::uint64_t sdl_pushed_events{};
    std::uint64_t sdl_polled_events{};
    std::uint64_t retained_redraws{};
    std::uint32_t last_buttons{};
    std::uint8_t last_lx{128u};
    std::uint8_t last_ly{128u};
    std::uint32_t physical_buttons{};
    std::uint8_t physical_lx{128u};
    std::uint8_t physical_ly{128u};
    bool quit_requested{};
    std::string status{"initializing"};
    std::string error;
};

Session *g_session = nullptr;

std::uint64_t fnv1a(const std::uint8_t *data, std::size_t size) {
    std::uint64_t hash = 1469598103934665603ull;
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string json_escape(const std::string &value) {
    std::string result;
    result.reserve(value.size() + 8u);
    for (const char ch : value) {
        switch (ch) {
        case '\\': result += "\\\\"; break;
        case '"': result += "\\\""; break;
        case '\n': result += "\\n"; break;
        case '\r': result += "\\r"; break;
        case '\t': result += "\\t"; break;
        default: result += ch; break;
        }
    }
    return result;
}

bool start_session(Session &s, const std::string &module_path, const std::string &disc_root,
                   const std::string &memstick_root, const std::string &guest_path) {
    s.runtime = std::make_unique<psprecomp::Runtime>();
    auto &runtime = *s.runtime;
    const auto elf = psprecomp::Elf32Image::from_file(module_path);
    const std::uint32_t load_base = psprecomp::kDefaultPspUserLoadBase;
    const auto relocations = elf.load_and_relocate(runtime.memory(), load_base);
    const auto module = elf.find_module_info(runtime.memory(), load_base);
    if (!module) {
        s.error = "module has no module info";
        return false;
    }
    const auto imports = elf.scan_imports(runtime.memory(), *module);
    std::uint32_t image_end = load_base;
    for (std::size_t i = 0; i < elf.segments().size(); ++i) {
        const auto &segment = elf.segments()[i];
        if (segment.type != 1u) continue;
        image_end = std::max(image_end, elf.segment_runtime_address(i, load_base) + segment.memory_size);
    }

    psprecomp::register_generated_functions(runtime);
    psprecomp::register_dynamic_code();
    psprecomp::set_runtime_missing_code_handler(&psprecomp::run_dynamic_code);
    s.kernel = std::make_unique<pspweb::Kernel>(runtime);
    s.kernel->reserve(load_base, image_end - load_base, "module:" + module->name);
    s.kernel->set_roots(disc_root, memstick_root);
    s.kernel->set_flash_root(std::filesystem::path(module_path).parent_path() / "flash0");
    s.kernel->add_main_module(*module, load_base, image_end - load_base);
    s.kernel->install(imports);
    s.kernel->boot(elf.runtime_entry(load_base), module->gp, guest_path);
    s.running = true;
    std::cout << "[native-player] module=" << module->name << " imports=" << imports.size()
              << " relocations=" << relocations.total << " generated=" << runtime.function_count() << '\n';
    return true;
}

bool create_headless_gl() {
    auto get_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay display = get_display != nullptr
        ? get_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr)
        : eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0;
    EGLint minor = 0;
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, &major, &minor)) return false;
    eglBindAPI(EGL_OPENGL_ES_API);
    const EGLint config_attributes[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    EGLConfig config = nullptr;
    EGLint count = 0;
    eglChooseConfig(display, config_attributes, &config, 1, &count);
    const EGLint context_attributes[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLContext context = eglCreateContext(display, count > 0 ? config : EGL_NO_CONFIG_KHR,
                                           EGL_NO_CONTEXT, context_attributes);
    return context != EGL_NO_CONTEXT &&
           eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context) == EGL_TRUE;
}

bool enable_gl(Session &s) {
    s.gl = std::make_unique<pspweb::GeGl>(s.runtime->memory());
    if (!s.gl->init()) {
        s.gl.reset();
        return false;
    }
    s.kernel->ge().set_gl(s.gl.get());
    return true;
}

void init_native_gl(Session &s) {
    if (!create_headless_gl() || !enable_gl(s)) return;
    const auto gl_string = [](GLenum name) {
        const auto *value = glGetString(name);
        return value != nullptr ? std::string(reinterpret_cast<const char *>(value)) : std::string{};
    };
    s.ge_vendor = gl_string(GL_VENDOR);
    s.ge_renderer = gl_string(GL_RENDERER);
    s.ge_version = gl_string(GL_VERSION);
    s.scale.store(s.gl->set_render_scale(s.scale.load()));
    glGenTextures(1, &s.out_texture);
    glBindTexture(GL_TEXTURE_2D, s.out_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kWidth * s.scale.load(), kHeight * s.scale.load(), 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &s.out_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s.out_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.out_texture, 0);
}

void shutdown_native_gl(Session &s) {
    // GeWorker owns the current GL context.  Detach Ge::gl_ and release the
    // player-owned framebuffer objects before destroying GeGl on that thread;
    // queued present/next_frame work has already completed when call returns.
    s.kernel->ge().set_gl(nullptr);
    if (s.out_fbo != 0u) {
        glDeleteFramebuffers(1, &s.out_fbo);
        s.out_fbo = 0u;
    }
    if (s.out_texture != 0u) {
        glDeleteTextures(1, &s.out_texture);
        s.out_texture = 0u;
    }
    s.gl.reset();
}

void present_gl(Session &s) {
    const auto &display = s.kernel->display();
    auto &worker = s.kernel->ge_worker();
    worker.post([&s, &worker, fb = display.framebuffer, stride = display.stride,
                 format = display.format] {
        if (!s.gl) return;
        s.gl->present(fb, stride, format, s.out_fbo,
                      static_cast<int>(kWidth) * s.scale.load(),
                      static_cast<int>(kHeight) * s.scale.load());
        worker.mark_presented();
    });
}

bool capture_gl(Session &s) {
    if (!s.gl) return false;
    present_gl(s);
    s.kernel->ge_worker().call([&s] {
        const auto width = kWidth * static_cast<std::uint32_t>(s.scale.load());
        const auto height = kHeight * static_cast<std::uint32_t>(s.scale.load());
        std::vector<std::uint8_t> pixels(width * height * 4u);
        glBindFramebuffer(GL_FRAMEBUFFER, s.out_fbo);
        glReadPixels(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), GL_RGBA,
                     GL_UNSIGNED_BYTE, pixels.data());
        s.rgba.resize(width * height * 4u);
        for (std::uint32_t y = 0; y < height; ++y) {
            std::memcpy(&s.rgba[y * width * 4u],
                        &pixels[(height - 1u - y) * width * 4u], width * 4u);
        }
    });
    return true;
}

std::uint32_t key_button(SDL_Keycode key) {
    switch (key) {
    case SDLK_UP: return kUp;
    case SDLK_RIGHT: return kRight;
    case SDLK_DOWN: return kDown;
    case SDLK_LEFT: return kLeft;
    case SDLK_z: return kCross;
    case SDLK_x: return kCircle;
    case SDLK_a: return kSquare;
    case SDLK_s: return kTriangle;
    case SDLK_q: return kLTrigger;
    case SDLK_e: return kRTrigger;
    case SDLK_RETURN: return kStart;
    case SDLK_BACKSPACE: return kSelect;
    default: return 0u;
    }
}

std::uint32_t controller_button(SDL_GameControllerButton button) {
    switch (button) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return kUp;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return kRight;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return kDown;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return kLeft;
    case SDL_CONTROLLER_BUTTON_A: return kCross;
    case SDL_CONTROLLER_BUTTON_B: return kCircle;
    case SDL_CONTROLLER_BUTTON_X: return kSquare;
    case SDL_CONTROLLER_BUTTON_Y: return kTriangle;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return kLTrigger;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return kRTrigger;
    case SDL_CONTROLLER_BUTTON_START: return kStart;
    case SDL_CONTROLLER_BUTTON_BACK: return kSelect;
    default: return 0u;
    }
}

std::uint8_t axis_value(Sint16 value) {
    const int shifted = static_cast<int>(value) + 32768;
    return static_cast<std::uint8_t>(std::clamp(shifted * 255 / 65535, 0, 255));
}

void poll_input(Session &s, std::uint32_t &buttons, std::uint8_t &lx, std::uint8_t &ly) {
    SDL_Event event{};
    while (SDL_PollEvent(&event) != 0) {
        ++s.sdl_polled_events;
        switch (event.type) {
        case SDL_QUIT:
            s.quit_requested = true;
            break;
        case SDL_KEYDOWN:
            if (event.key.repeat == 0) buttons |= key_button(event.key.keysym.sym);
            break;
        case SDL_KEYUP:
            buttons &= ~key_button(event.key.keysym.sym);
            break;
        case SDL_CONTROLLERDEVICEADDED:
            if (SDL_IsGameController(event.cdevice.which) != SDL_FALSE) {
                if (auto *controller = SDL_GameControllerOpen(event.cdevice.which))
                    s.controllers.push_back(controller);
            }
            break;
        case SDL_CONTROLLERBUTTONDOWN:
            buttons |= controller_button(static_cast<SDL_GameControllerButton>(event.cbutton.button));
            break;
        case SDL_CONTROLLERBUTTONUP:
            buttons &= ~controller_button(static_cast<SDL_GameControllerButton>(event.cbutton.button));
            break;
        case SDL_CONTROLLERAXISMOTION:
            if (event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) lx = axis_value(event.caxis.value);
            if (event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) ly = axis_value(event.caxis.value);
            break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_EXPOSED && s.texture != nullptr) {
                SDL_RenderCopy(s.renderer, s.texture, nullptr, nullptr);
                SDL_RenderPresent(s.renderer);
                ++s.retained_redraws;
            }
            break;
        default:
            break;
        }
    }
}

void audio_sink(const std::int16_t *samples, std::uint32_t frames) {
    if (g_session == nullptr || g_session->audio_device == 0u || samples == nullptr || frames == 0u) return;
    const auto bytes = static_cast<std::uint32_t>(frames * 2u * sizeof(std::int16_t));
    if (SDL_QueueAudio(g_session->audio_device, samples, bytes) != 0) {
        ++g_session->audio_queue_errors;
        return;
    }
    ++g_session->audio_queue_calls;
    g_session->audio_frames += frames;
    g_session->audio_bytes += bytes;
}

bool init_sdl(Session &s) {
    if (s.muted) SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        s.error = SDL_GetError();
        return false;
    }
    const auto flags = s.hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN;
    s.window = SDL_CreateWindow(s.title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                static_cast<int>(kWidth) * 2, static_cast<int>(kHeight) * 2, flags);
    if (s.window == nullptr) {
        s.error = SDL_GetError();
        return false;
    }
    s.renderer = SDL_CreateRenderer(s.window, -1, SDL_RENDERER_SOFTWARE);
    if (s.renderer == nullptr) {
        s.error = SDL_GetError();
        return false;
    }
    s.texture = SDL_CreateTexture(s.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                  static_cast<int>(kWidth), static_cast<int>(kHeight));
    if (s.texture == nullptr) {
        s.error = SDL_GetError();
        return false;
    }
    SDL_AudioSpec want{};
    want.freq = 44100;
    want.format = AUDIO_S16LSB;
    want.channels = 2;
    want.samples = 1024;
    SDL_AudioSpec have{};
    s.audio_device = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (s.audio_device == 0u) {
        s.error = SDL_GetError();
        return false;
    }
    SDL_PauseAudioDevice(s.audio_device, 0);
    return true;
}

bool present_sdl(Session &s, bool guest_flip) {
    if (s.texture == nullptr || s.renderer == nullptr) return false;
    if (SDL_UpdateTexture(s.texture, nullptr, s.rgba.data(), static_cast<int>(kWidth) * 4) != 0)
        return false;
    if (SDL_RenderClear(s.renderer) != 0 || SDL_RenderCopy(s.renderer, s.texture, nullptr, nullptr) != 0)
        return false;
    int output_width = 0;
    int output_height = 0;
    if (SDL_GetRendererOutputSize(s.renderer, &output_width, &output_height) != 0 ||
        output_width <= 0 || output_height <= 0)
        return false;
    s.renderer_readback.resize(static_cast<std::size_t>(output_width) *
                                static_cast<std::size_t>(output_height) * 4u);
    if (SDL_RenderReadPixels(s.renderer, nullptr, SDL_PIXELFORMAT_RGBA32,
                             s.renderer_readback.data(),
                             output_width * 4) != 0)
        return false;
    s.renderer_readback_width = output_width;
    s.renderer_readback_height = output_height;
    s.renderer_readback_hash = fnv1a(s.renderer_readback.data(), s.renderer_readback.size());
    ++s.renderer_readback_frames;
    SDL_RenderPresent(s.renderer);
    const auto hash = fnv1a(s.rgba.data(), s.rgba.size());
    s.frame_hashes.insert(hash);
    if (!s.previous_rgba.empty()) {
        std::uint64_t changed = 0;
        for (std::size_t i = 0; i < s.rgba.size(); i += 4u) {
            if (std::memcmp(&s.rgba[i], &s.previous_rgba[i], 4u) != 0) ++changed;
        }
        if (changed != 0u) ++s.changed_pixel_frames;
        s.changed_pixels += changed;
    }
    s.previous_rgba = s.rgba;
    if (guest_flip) ++s.fresh_presents;
    return true;
}

void write_readback_ppm(const Session &s, const std::string &path) {
    if (s.renderer_readback_width <= 0 || s.renderer_readback_height <= 0 ||
        s.renderer_readback.size() != static_cast<std::size_t>(s.renderer_readback_width) *
                                       static_cast<std::size_t>(s.renderer_readback_height) * 4u)
        throw std::runtime_error("no complete SDL renderer readback available for PPM");
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("unable to write renderer readback PPM: " + path);
    out << "P6\n" << s.renderer_readback_width << ' ' << s.renderer_readback_height << "\n255\n";
    for (std::size_t i = 0; i < s.renderer_readback.size(); i += 4u)
        out.write(reinterpret_cast<const char *>(&s.renderer_readback[i]), 3);
    if (!out) throw std::runtime_error("unable to finish renderer readback PPM: " + path);
}

void close_sdl(Session &s) {
#if defined(PSPRECOMP_NATIVE_MPEG)
    psp_native_mpeg::native_mpeg_set_output_write_observer({});
#endif
    if (s.kernel != nullptr) {
        s.kernel->set_audio_sink(nullptr);
        if (s.use_gl && s.gl != nullptr) {
            s.kernel->ge_worker().call([&s] { shutdown_native_gl(s); });
        }
        s.use_gl = false;
        // GeWorker's destructor stops and joins its thread.  Run it while all
        // Session-owned callbacks and GL objects are already detached.
        s.kernel.reset();
    } else {
        s.gl.reset();
    }
    for (auto *controller : s.controllers) SDL_GameControllerClose(controller);
    s.controllers.clear();
    if (s.audio_device != 0u) SDL_CloseAudioDevice(s.audio_device);
    if (s.texture != nullptr) SDL_DestroyTexture(s.texture);
    if (s.renderer != nullptr) SDL_DestroyRenderer(s.renderer);
    if (s.window != nullptr) SDL_DestroyWindow(s.window);
    SDL_Quit();
}

#if defined(PSPRECOMP_NATIVE_MPEG)
void write_avc_output(std::ostream &out, const psp_native_mpeg::FrontendOutputEvidence &sample) {
    out << "{\"output_index\": " << sample.output_index
        << ", \"pts_90khz\": " << sample.pts_90khz
        << ", \"output_address\": " << sample.output_address
        << ", \"stride_pixels\": " << sample.stride_pixels
        << ", \"output_mode\": " << sample.output_mode
        << ", \"width\": " << sample.width << ", \"height\": " << sample.height
        << ", \"packed_rows_fnv1a\": \"" << std::hex << sample.packed_rows_hash
        << "\", \"rgba_source_fnv1a\": \"" << sample.rgba_source_hash << std::dec
        << "\", \"nonblack_pixels\": " << sample.nonblack_pixels << '}';
}
#endif

void write_receipt(const Session &s, const std::string &path, const std::string &module,
                   const std::string &disc, const std::string &memstick, int requested_frames,
                   int guest_frames, std::uint64_t wall_ms) {
    const std::string ppm_path = path + ".ppm";
    write_readback_ppm(s, ppm_path);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("unable to write receipt: " + path);
    const auto &display = s.kernel->display();
    const std::string vram_path = path + ".vram.raw";
    std::vector<std::uint8_t> vram_bytes;
    const std::uint64_t vram_size = static_cast<std::uint64_t>(display.stride) * kHeight *
                                   (display.format == 3u ? 4u : 2u);
    if (display.framebuffer != 0u && display.stride >= kWidth && display.format <= 3u &&
        vram_size <= std::numeric_limits<std::size_t>::max() &&
        s.runtime->memory().contains(display.framebuffer, static_cast<std::size_t>(vram_size))) {
        vram_bytes.resize(static_cast<std::size_t>(vram_size));
        s.runtime->memory().copy_out(display.framebuffer, std::span<std::uint8_t>(vram_bytes));
        std::ofstream raw(vram_path, std::ios::binary | std::ios::trunc);
        raw.write(reinterpret_cast<const char *>(vram_bytes.data()),
                  static_cast<std::streamsize>(vram_bytes.size()));
        if (!raw) throw std::runtime_error("unable to save displayed guest video memory");
    }
    SDL_RendererInfo renderer_info{};
    if (s.renderer != nullptr) SDL_GetRendererInfo(s.renderer, &renderer_info);
#if defined(PSPRECOMP_NATIVE_MPEG)
    const auto mpeg = psp_native_mpeg::native_mpeg_metrics_snapshot();
#endif
    const char *status = s.status.c_str();
    out << "{\n"
        << "  \"schema\": \"native-player-receipt.v1\",\n"
        << "  \"title\": \"" << json_escape(s.title) << "\",\n"
        << "  \"module\": \"" << json_escape(module) << "\",\n"
        << "  \"disc_root\": \"" << json_escape(disc) << "\",\n"
        << "  \"memstick_root\": \"" << json_escape(memstick) << "\",\n"
        << "  \"mode\": {\"hidden\": " << (s.hidden ? "true" : "false")
        << ", \"muted\": " << (s.muted ? "true" : "false")
        << ", \"threaded_ge\": " << (s.threaded_ge ? "true" : "false")
        << ", \"host_slice_budget_ms\": " << kGuestSliceBudgetMs << "},\n"
        << "  \"ge\": {\"vendor\": \"" << json_escape(s.ge_vendor)
        << "\", \"renderer\": \"" << json_escape(s.ge_renderer)
        << "\", \"version\": \"" << json_escape(s.ge_version)
        << "\", \"draw_calls\": " << (s.gl ? s.gl->draw_calls() : 0u)
        << ", \"downloads\": " << (s.gl ? s.gl->downloads() : 0u)
        << ", \"uploads\": " << (s.gl ? s.gl->uploads() : 0u)
        << ", \"upload_pixels\": " << (s.gl ? s.gl->upload_pixels() : 0u) << "},\n"
        << "  \"window\": {\"created\": " << (s.window != nullptr ? "true" : "false")
        << ", \"caption\": \"" << (s.window != nullptr ? json_escape(SDL_GetWindowTitle(s.window)) : "")
        << "\", \"video_driver\": \"" << json_escape(SDL_GetCurrentVideoDriver() != nullptr ? SDL_GetCurrentVideoDriver() : "")
        << "\", \"renderer\": \"" << json_escape(s.renderer != nullptr ? renderer_info.name : "")
        << "\", \"readback_frames\": " << s.renderer_readback_frames
        << ", \"last_readback_fnv1a\": \"" << std::hex << s.renderer_readback_hash << std::dec
        << "\", \"readback_ppm\": \"" << json_escape(ppm_path) << "\"},\n"
        << "  \"guest\": {\"requested_frames\": " << requested_frames
        << ", \"frames\": " << guest_frames << ", \"vblanks\": " << display.vcount
        << ", \"presents\": " << display.flips << ", \"halt_reason\": \""
        << json_escape(s.kernel->halt_reason()) << "\", \"framebuffer_address\": " << display.framebuffer
        << ", \"framebuffer_stride\": " << display.stride
        << ", \"framebuffer_format\": " << display.format
        << ", \"vram_raw\": \"" << (vram_bytes.empty() ? "" : json_escape(vram_path))
        << "\", \"vram_bytes\": " << vram_bytes.size() << "},\n"
        << "  \"presentation\": {\"guest_step_captures\": " << s.guest_step_captures
        << ", \"fresh_presents\": " << s.fresh_presents
        << ", \"retained_redraws\": " << s.retained_redraws
        << ", \"changed_pixel_frames\": " << s.changed_pixel_frames
        << ", \"changed_pixels\": " << s.changed_pixels
        << ", \"distinct_frame_hashes\": " << s.frame_hashes.size() << "},\n"
        << "  \"input\": {\"pad_calls\": " << s.pad_calls
        << ", \"pad_changes\": " << s.pad_changes
        << ", \"final_buttons\": " << s.last_buttons
        << ", \"synthetic_events\": " << s.synthetic_events
        << ", \"sdl_pushed_events\": " << s.sdl_pushed_events
        << ", \"sdl_polled_events\": " << s.sdl_polled_events << "},\n"
        << "  \"audio\": {\"driver\": \""
        << json_escape(SDL_GetCurrentAudioDriver() != nullptr ? SDL_GetCurrentAudioDriver() : "")
        << "\", \"queue_calls\": " << s.audio_queue_calls
        << ", \"frames\": " << s.audio_frames << ", \"bytes\": " << s.audio_bytes
        << ", \"queue_errors\": " << s.audio_queue_errors << "},\n";
#if defined(PSPRECOMP_NATIVE_MPEG)
    out << "  \"mpeg\": {\"ring_packets\": " << mpeg.ring_packets
        << ", \"avc_access_units\": " << mpeg.avc_access_units
        << ", \"avc_submissions\": " << mpeg.avc_submissions
        << ", \"avc_output_frames\": " << mpeg.avc_output_frames
        << ", \"audio_access_units\": " << mpeg.audio_access_units
        << ", \"audio_pcm_frames\": " << mpeg.audio_pcm_frames
        << ", \"flush_count\": " << mpeg.flush_count
        << ", \"error_count\": " << mpeg.error_count
        << ", \"first_avc_pts_90khz\": " << mpeg.first_avc_pts_90khz
        << ", \"last_avc_pts_90khz\": " << mpeg.last_avc_pts_90khz
        << ", \"first_audio_pts_90khz\": " << mpeg.first_audio_pts_90khz
        << ", \"last_audio_pts_90khz\": " << mpeg.last_audio_pts_90khz
        << ", \"last_avc_output\": ";
    if (mpeg.has_last_avc_output) write_avc_output(out, mpeg.last_avc_output);
    else out << "null";
    out << ", \"avc_output_samples\": [";
    for (std::size_t i = 0; i < std::min<std::size_t>(mpeg.avc_output_sample_count,
                                                   mpeg.avc_output_samples.size()); ++i) {
        if (i != 0u) out << ", ";
        write_avc_output(out, mpeg.avc_output_samples[i]);
    }
    out << "]},\n";
#endif
    out
        << "  \"status\": \"" << status << "\",\n"
        << "  \"error\": \"" << json_escape(s.error) << "\",\n"
        << "  \"wall_ms\": " << wall_ms << "\n"
        << "}\n";
}

bool parse_press(const std::string &spec, Press &press) {
    const auto first = spec.find(':');
    const auto last = spec.rfind(':');
    if (first == std::string::npos || last == first) return false;
    press.frame = std::stoi(spec.substr(0, first));
    press.buttons = static_cast<std::uint32_t>(std::stoul(spec.substr(first + 1u, last - first - 1u), nullptr, 16));
    press.length = std::stoi(spec.substr(last + 1u));
    return press.frame >= 0 && press.length > 0;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::cerr << "usage: " << argv[0]
                  << " <module.elf> --title TITLE [--disc DIR] [--ms DIR] [--frames N] [--receipt FILE]"
                  << " [--hidden] [--mute] [--threads 0|1] [--scale N] [--press frame:buttons_hex:length]\n";
        return 2;
    }

    std::string module = argv[1];
    std::string title;
    std::string disc = ".";
    std::string memstick = ".";
    std::string guest_path = "ms0:/PSP/GAME/PSPWEB/EBOOT.PBP";
    std::string receipt = "native-player-receipt.json";
    int requested_frames = 0;
    bool hidden = false;
    bool muted = false;
    bool push_keytest = false;
    bool threaded = true;
    int scale = 1;
    std::vector<Press> presses;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&](const char *name) -> std::string {
            if (i + 1 >= argc) throw std::runtime_error(std::string("missing value for ") + name);
            return argv[++i];
        };
        if (arg == "--title") title = value("--title");
        else if (arg == "--disc") disc = value("--disc");
        else if (arg == "--ms") memstick = value("--ms");
        else if (arg == "--guest-path") guest_path = value("--guest-path");
        else if (arg == "--frames") requested_frames = std::stoi(value("--frames"));
        else if (arg == "--receipt") receipt = value("--receipt");
        else if (arg == "--hidden") hidden = true;
        else if (arg == "--mute") muted = true;
        else if (arg == "--push-keytest") push_keytest = true;
        else if (arg == "--threads") threaded = value("--threads") != "0";
        else if (arg == "--scale") scale = std::stoi(value("--scale"));
        else if (arg == "--press") {
            Press press{};
            if (!parse_press(value("--press"), press)) throw std::runtime_error("invalid --press specification");
            presses.push_back(press);
        } else {
            throw std::runtime_error("unknown argument: " + arg);
        }
    }
    if (title.empty() || requested_frames < 0 || scale <= 0)
        throw std::runtime_error("title must be set; frames must be zero (unlimited) or positive");

    Session session;
    session.hidden = hidden;
    session.muted = muted;
    session.threaded_ge = threaded;
    session.push_keytest = push_keytest;
    session.title = title;
    session.scale.store(scale);
    g_session = &session;
    const auto started = std::chrono::steady_clock::now();
    int guest_frames = 0;
    try {
        if (!init_sdl(session)) throw std::runtime_error("SDL initialization failed: " + session.error);
#if defined(PSPRECOMP_NATIVE_MPEG)
        psp_native_mpeg::native_mpeg_metrics_reset();
#endif
        if (!start_session(session, module, disc, memstick, guest_path))
            throw std::runtime_error("guest session failed: " + session.error);
        session.use_gl = true;
        if (threaded) session.kernel->ge_worker().start([&session] { init_native_gl(session); });
        else init_native_gl(session);
        if (!session.gl) throw std::runtime_error("donor GE OpenGL renderer failed to initialize");
#if defined(PSPRECOMP_NATIVE_MPEG)
        psp_native_mpeg::native_mpeg_set_output_write_observer(
            [&session](const psp_native_mpeg::FrontendOutputEvidence &output) {
                const std::uint32_t bpp = output.output_mode < 0 || output.output_mode == 3 ? 4u : 2u;
                const pspweb::TransferRect written{output.output_address, output.stride_pixels,
                                                  0u, 0u, output.width, output.height, bpp};
                session.kernel->ge_worker().post([&session, written] {
                    // Decoder writes update framebuffer surfaces before the
                    // next subtitle draw or present. Ordinary GE copies retain
                    // their original ownership path.
                    if (session.gl) pspweb::after_cpu_framebuffer_write(*session.gl, written);
                });
            });
#endif
        session.kernel->set_audio_sink(&audio_sink);
        auto next_present = std::chrono::steady_clock::now();

        while ((requested_frames == 0 || guest_frames < requested_frames) && !session.quit_requested) {
            if (session.push_keytest && (guest_frames == 1 || guest_frames == 2)) {
                SDL_Event key_event{};
                key_event.type = guest_frames == 1 ? SDL_KEYDOWN : SDL_KEYUP;
                key_event.key.state = guest_frames == 1 ? SDL_PRESSED : SDL_RELEASED;
                key_event.key.keysym.sym = SDLK_RETURN;
                if (SDL_PushEvent(&key_event) >= 0) ++session.sdl_pushed_events;
            }
            std::uint32_t physical_buttons = session.physical_buttons;
            std::uint8_t physical_lx = session.physical_lx;
            std::uint8_t physical_ly = session.physical_ly;
            poll_input(session, physical_buttons, physical_lx, physical_ly);
            session.physical_buttons = physical_buttons;
            session.physical_lx = physical_lx;
            session.physical_ly = physical_ly;
            std::uint32_t buttons = physical_buttons;
            std::uint8_t lx = physical_lx;
            std::uint8_t ly = physical_ly;
            for (const auto &press : presses) {
                if (guest_frames >= press.frame && guest_frames < press.frame + press.length) {
                    buttons |= press.buttons;
                    if (guest_frames == press.frame) ++session.synthetic_events;
                }
            }
            if (buttons != session.last_buttons || lx != session.last_lx || ly != session.last_ly)
                ++session.pad_changes;
            session.kernel->set_pad(buttons, lx, ly);
            ++session.pad_calls;
            session.last_buttons = buttons;
            session.last_lx = lx;
            session.last_ly = ly;
            const auto flips_before = session.kernel->display().flips;
            session.running = session.kernel->frame(kGuestSliceBudgetMs);
            if (session.use_gl) {
                session.kernel->ge_worker().post([&session] {
                    if (session.gl) session.gl->next_frame();
                });
            }
            if (!capture_gl(session)) throw std::runtime_error("guest frame had no GL capture");
            ++session.guest_step_captures;
            if (!present_sdl(session, session.kernel->display().flips > flips_before))
                throw std::runtime_error(std::string("SDL presentation/readback failed: ") + SDL_GetError());
            ++guest_frames;
            if (!(session.hidden && session.muted)) {
                next_present += std::chrono::microseconds(16683);
                std::this_thread::sleep_until(next_present);
            }
            if (!session.running) break;
        }
        // A stop on the last requested step is still a guest stop. Budget
        // completion must never hide an unsupported call at that boundary.
        if (session.kernel->halted()) session.status = "guest_stopped";
        else if (session.quit_requested) session.status = "quit_requested";
        else if (session.running && requested_frames > 0 && guest_frames >= requested_frames)
            session.status = "requested_frames";
        else session.status = "stopped";
    } catch (const std::exception &error) {
        session.error = error.what();
        session.status = "error";
        std::cerr << "[native-player] " << error.what() << '\n';
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started).count();
    try {
        if (session.kernel) write_receipt(session, receipt, module, disc, memstick,
                                          requested_frames, guest_frames,
                                          static_cast<std::uint64_t>(elapsed));
    } catch (const std::exception &error) {
        std::cerr << "[native-player] receipt: " << error.what() << '\n';
        if (session.status != "error") session.status = "error";
    }
    if (session.status == "error") {
        close_sdl(session);
        return 1;
    }
    std::cout << "[native-player] status=" << session.status << " frames=" << guest_frames
              << " fresh_presents=" << session.fresh_presents
              << " distinct_frames=" << session.frame_hashes.size() << '\n';
    close_sdl(session);
    return 0;
}
