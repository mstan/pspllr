// SPDX-License-Identifier: GPL-3.0-only
// Built inside the shared launcher adapter. Switch has no child processes.
#include "Core/PspllrMods.h"
#include "Core/PspllrImage.h"
#include "Core/PspllrBuildConfig.h"
#include <glad/glad.h>
#include <unistd.h>

namespace PspllrEntry { int Main(int, const char **); extern const char *startupFailure; }

extern "C" SDL_GLContext __real_SDL_GL_CreateContext(SDL_Window *);
extern "C" SDL_GLContext __wrap_SDL_GL_CreateContext(SDL_Window *window) {
    SDL_GLContext gl = __real_SDL_GL_CreateContext(window);
    if (gl && !gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)) {
        SDL_GL_DeleteContext(gl);
        return nullptr;
    }
    return gl;
}

static void store_text(const std::string &name, const std::string &data) {
    std::ofstream out(name, std::ios::binary | std::ios::trunc);
    out << data;
    out.close();
    if (!out) throw std::runtime_error("Cannot save " + name);
}

static std::string cachePath, cachedKey;
static PspllrImage::Record verified;

static std::string iso_path(std::string path) {
    if (path.rfind("sdmc:", 0) == 0) path.erase(0, 5);
    return path;
}

// FAT timestamps can be coarse. In addition to the desktop identity fields,
// check a few sectors so ordinary replacements with preserved times miss.
static std::string image_key(const PspllrImage::Record &record) {
    struct stat info{};
    if (stat(record.path.c_str(), &info) || info.st_size < 6144) return {};
    std::ifstream file(record.path, std::ios::binary);
    rmod_sha256_state state;
    rmod_sha256_init(&state);
    std::array<uint8_t, 2048> sector;
    for (const auto offset : {int64_t(0), int64_t(info.st_size / 2), int64_t(info.st_size - 2048)}) {
        if (!file.seekg(offset).read(reinterpret_cast<char *>(sector.data()), sector.size())) return {};
        rmod_sha256_update(&state, sector.data(), sector.size());
    }
    uint8_t digest[32];
    rmod_sha256_final(&state, digest);
    return std::string("v1\n") + PSPLLR_INPUT_SHA256 + "\n" + record.size + "\n" + record.modified +
           "\n" + std::to_string(info.st_dev) + ":" + std::to_string(info.st_ino) + "\n" +
           psp_hex(digest) + "\n" + record.path;
}

static void load_cache(const std::string &base) {
    cachePath = base + "/verified-iso";
    std::ifstream file(cachePath, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() <= 0 || file.tellg() > 8192) return;
    std::string data(size_t(file.tellg()), '\0');
    if (file.seekg(0).read(data.data(), data.size())) cachedKey = data;
}

using Progress = int (*)(void *, float, const char *);

// Called during model initialization, before the first swap. Only check
// the candidate's shape here. Verdict 2 keeps Play enabled for admission.
static int preview_iso(const char *image, RecompLauncherCDiscVerify *out) {
    if (!image || !out) return 0;
    *out = {};
    out->verdict = 3;
    std::error_code error;
    auto path = std::filesystem::u8path(image);
    if (std::filesystem::file_size(path, error) != active->image_bytes || error) return 1;
    std::ifstream file(path, std::ios::binary);
    char magic[5];
    if (file.seekg(16 * 2048 + 1).read(magic, sizeof(magic)) && !memcmp(magic, "CD001", 5)) {
        out->verdict = 2;
        out->iso_ok = 1;
        if (!cachedKey.empty()) {
            PspllrImage::Record record{iso_path(image), {}, {}};
            if (PspllrImage::Look(record.path, record.size, record.modified) && image_key(record) == cachedKey) {
                out->verdict = 1;
                put(out->serial, active->serial);
                put(out->region, active->region);
            }
        }
    }
    return 1;
}
static int describe_iso(void *, const char *image, RecompLauncherCRomIdentity *out) {
    RecompLauncherCDiscVerify probe{};
    if (!preview_iso(image, &probe) || !probe.iso_ok) {
        put(out->headline, "Choose the matching PSP ISO");
        return 0;
    }
    put(out->headline, "PSP disc image");
    // The launcher uses a nonempty detail to allow Mods before the first check.
    if (probe.verdict == 2) put(out->detail, std::to_string(active->image_bytes / 1024 / 1024) + " MiB ISO");
    return 1;
}

static int verify_iso(const char *image, RecompLauncherCDiscVerify *out,
                      Progress report = nullptr, void *context = nullptr) {
    if (!out || !image) return 0;
    *out = {};
    out->verdict = 3;
    try {
        PspllrImage::Record record{iso_path(image), {}, {}};
        if (!PspllrImage::Look(record.path, record.size, record.modified) ||
            record.size != std::to_string(active->image_bytes)) return 1;
        const auto key = image_key(record);
        const bool hit = !key.empty() && key == cachedKey;
        if (!hit) {
            if (report && !report(context, 0.f, "Verifying disc. This may take a few minutes.")) return 1;
            if (psp_file_sha256(std::filesystem::u8path(record.path), report, context) != active->identity)
                return 1;
            std::string size, modified;
            if (!PspllrImage::Look(record.path, size, modified) || size != record.size ||
                modified != record.modified || key != image_key(record)) return 1;
            if (report && !report(context, 1.f, "Disc verified")) return 1;
            if (!key.empty()) {
                cachedKey = key;
                // A missing or partially written cache is a miss, never a launch failure.
                std::ofstream(cachePath, std::ios::binary | std::ios::trunc) << key;
            }
        }
        verified = record;
        out->iso_ok = 1;
        out->verdict = 1;
        put(out->serial, active->serial);
        put(out->region, active->region);
    } catch (const std::exception &e) { active->error = e.what(); }
    return 1;
}

static int prepare_iso(void *data, const char *image, Progress report, void *context) {
    auto &catalog = *static_cast<Catalog *>(data);
    catalog.error.clear();
    RecompLauncherCDiscVerify check{};
    if (verify_iso(image, &check, report, context) && check.iso_ok) return 1;
    if (catalog.error.empty()) catalog.error = "Choose the matching original ISO for this game.";
    return 0;
}

static void set_mods(Catalog &c, bool load) {
    using namespace PspllrMods;
    auto &s = selection;
    for (auto &f : c.features) {
        auto flag = [&](bool &value) {
            if (load) f.enabled = value;
            else value = f.enabled;
        };
        auto scale = [&](int &value) {
            auto *option = find(&f, "scale");
            if (!option) throw std::runtime_error("Missing resolution scale");
            if (load) {
                f.enabled = value > 1;
                if (f.enabled) option->value = std::to_string(value);
            } else value = f.enabled ? std::stoi(option->value) : 1;
        };
        if (f.id == "psp.diagnostics.recording") flag(s.diagnosticRecording);
        else if (f.id == "psp.rendering.internal-resolution") scale(s.internalResolution);
        else if (f.id == "psp.rendering.supersampling") scale(s.supersampling);
        else if (f.id == "psp.presentation.frame-interpolation") {
            auto *rate = find(&f, "rate");
            if (!rate) throw std::runtime_error("Missing presentation rate");
            if (load) {
                f.enabled = s.frameInterpolation != 0;
                if (f.enabled) rate->value = s.frameInterpolation < 0 ? "display" : std::to_string(s.frameInterpolation);
            } else s.frameInterpolation = !f.enabled ? 0 : rate->value == "display" ? -1 : std::stoi(rate->value);
        } else if (auto *aspect = find(&f, "aspect")) {
            flag(s.widescreen);
            if (load) aspect->value = AspectName(s.aspect);
            else s.aspect = aspect->value == "16:9" ? Aspect::Ratio16_9 :
                            aspect->value == "21:9" ? Aspect::Ratio21_9 :
                            aspect->value == "32:9" ? Aspect::Ratio32_9 : Aspect::Adaptive;
        } else if (s.titleToggles.count(f.id)) flag(s.titleToggles.at(f.id));
        else throw std::runtime_error("Unsupported Switch feature " + f.id);
    }
}

int PspllrSwitchLaunch(const char *exe, const char *policy) try {
    using namespace PspllrMods;
    namespace fs = std::filesystem;
    // Use absolute POSIX paths on the default SD device for session admission.
    std::string path = exe;
    if (path.rfind("sdmc:", 0) == 0) path.erase(0, 5);
    const auto dir = fs::u8path(path).parent_path().u8string();
    if (dir.empty() || chdir(dir.c_str())) throw std::runtime_error("Cannot open the application directory");
    auto c = read_catalog("launcher.catalog");
    if (c.target != Target || c.identity != PSPLLR_INPUT_SHA256 || c.boot != "image")
        throw std::runtime_error("The launcher catalog does not match this application");
    active = &c;
    pspllr_launcher_host = &c.host;
    const auto base = dir + "/profiles/" + c.target;
    fs::create_directories(base + "/memstick");
    fs::create_directories(base + "/nand");
    load_cache(base);
    const auto mods = base + "/mods.json";
    std::ifstream sound(base + "/settings.ini");
    for (std::string line; std::getline(sound, line);) {
        if (line == "Enable = False") c.settings.enable_audio = 0;
        if (line.rfind("GameVolume = ", 0) == 0)
            c.settings.volume = std::clamp(std::atoi(line.c_str() + 13), 0, 100);
    }
    sound.close();
    if (fs::exists(mods)) {
        if (!Load(mods, false)) throw std::runtime_error("Cannot read saved mod settings");
        set_mods(c, true);
    } else {
        // Desktop SSAA follows the output size: at 720p it selects a 6x
        // PSP raster. Start at native resolution and keep both mods opt-in.
        for (auto &feature : c.features) {
            if (feature.id == "psp.rendering.internal-resolution" ||
                feature.id == "psp.rendering.supersampling")
                feature.enabled = false;
        }
    }
    std::ifstream last(base + "/image.txt");
    std::getline(last, c.image);
    last.close();
    RecompLauncherCModProvider provider{};
    provider.ctx = &c;
    provider.package_count = provider.feature_count = count;
    provider.package_get = package_get;
    provider.feature_get = feature_get;
    provider.feature_option_get = option_get;
    provider.feature_choice_get = choice_get;
    provider.set_enabled = package_enable;
    provider.feature_enable = enable;
    provider.feature_set_option = option_set;
    RecompLauncherCGameInfo game{};
    launcher_profile_apply("psp", &game);
    game.name = c.title.c_str();
    if (fs::exists("launcher-assets/img/boxart.jpg")) game.boxart_path = "launcher-assets/img/boxart.jpg";
    game.num_players = 1;
    game.hide_rebind = 1;
    game.host_persists_paths = 1;
    game.mods = &provider;
    game.rom_identify = describe_iso;
    game.disc_verify = preview_iso;
    provider.commit_worker_safe = 1;
    provider.commit_with_progress = prepare_iso;
    provider.commit = [](void *data, const char *image) { return prepare_iso(data, image, nullptr, nullptr); };
    provider.last_error = [](void *data) { return static_cast<Catalog *>(data)->error.c_str(); };
    static const char *const patterns[] = {"*.iso"};
    game.rom_patterns = patterns;
    game.num_rom_patterns = 1;
    game.rom_filter_desc = "PSP disc image (ISO)";
    game.rom_noun = "Game";
    char chosen[4096]{};
    int result = recomp_launcher_run_window(c.title.c_str(), &c.settings, &game,
                                            "launcher-assets", c.image.c_str(), chosen, sizeof(chosen));
    if (result != 0) return result == RECOMP_LAUNCHER_RESULT_UNAVAILABLE ? 2 : 0;
    std::string image = chosen[0] ? chosen : c.image;
    image = iso_path(image);
    if (image.empty() || image.front() != '/') throw std::runtime_error("Select an ISO on the SD card");
    RecompLauncherCDiscVerify check{};
    if (!verify_iso(image.c_str(), &check) || !check.iso_ok)
        throw std::runtime_error("The selected ISO does not match this build");
    set_mods(c, false);
    const auto json = GetConfigJSON();
    Selection checked;
    if (!Parse(json, checked)) throw std::runtime_error("Invalid mod selection");
    store_text(mods, json);
    if (image != c.image) store_text(base + "/image.txt", image);
    const auto config = base + "/settings.ini";
    store_text(config, "[Sound]\nEnable = " + std::string(c.settings.enable_audio ? "True" : "False") +
               "\nGameVolume = " + std::to_string(c.settings.volume) + "\n");
    const auto session = base + "/session.json";
    std::string data = R"({"schema":"pspllr.session.v1","graphics":"opengl","debugger_port":0,"wall_seconds":0,"guest_seconds":0)";
    auto item = [&](const char *name, const std::string &v) { data += "," + JSONString(name) + ":" + JSONString(v); };
    item("cpu_policy", policy);
    item("image", image);
    data += ",\"image_record\":{\"size\":" + JSONString(verified.size) +
            ",\"mtime_ns\":" + JSONString(verified.modified) + "}";
    item("config", config);
    item("mod_config", mods);
    item("memstick", base + "/memstick");
    item("nand", base + "/nand");
    item("entry_report", base + "/entry.json");
    item("cpu_report", base + "/cpu.json");
    if (DiagnosticRecordingSupported) item("diagnostic_record", base + "/diagnostics");
    store_text(session, data + "}");
    const char *args[] = {exe, "--session", session.c_str()};
    store_text("startup.txt", "Starting PSP session");
    const int code = PspllrEntry::Main(3, args);
    if (PspllrEntry::startupFailure)
        store_text("startup.txt", std::string("Session refused at ") + PspllrEntry::startupFailure);
    else
        store_text("startup.txt", "PSP session returned " + std::to_string(code));
    return code;
} catch (const std::exception &error) {
    std::ofstream("startup.txt", std::ios::trunc) << error.what();
    return 2;
}
