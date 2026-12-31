// SPDX-License-Identifier: GPL-3.0-only
// PSPLLR's finite presentation configuration. No title addresses or hooks.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include "ext/gason/gason.h"

namespace PspllrMods {
enum class Aspect { Adaptive, Ratio16_9, Ratio21_9, Ratio32_9 };
enum class InputSource { Auto, Keyboard, Gamepad, Disabled, SDLController
#if !defined(SDL)
    , SDL = SDLController
#endif
};
inline constexpr bool DiagnosticRecordingSupported = @DIAGNOSTICS@;
struct PresentationSelection {
    bool resizable = true;
    int internalResolution = 1, supersampling = 1;
    bool widescreen = false;
    Aspect aspect = Aspect::Adaptive;
    // Pictures shown between the title's own: 0 none, up to so many a second, or as many as the display can.
    static constexpr int DisplayRate = -1, HighestRate = 360;
    int frameInterpolation = 0;
};
struct Selection : PresentationSelection {
    std::map<std::string, bool, std::less<>> titleToggles = {@TITLE_TOGGLES@};
    bool diagnosticRecording = false;
    InputSource inputSource = InputSource::Auto;
    int gamepadIndex = 0;
    std::string controllerGuid, controllerPath;
};
struct DrawableSize { int width = 480, height = 272; };
struct ViewSnapshot {
    // Frame snapshots must not copy device-path strings on each title draw.
    PresentationSelection selection;
    int width = 480, height = 272;
    bool valid = true;
    double aspect = 480.0 / 272.0;
};
inline constexpr const char *Target = "@TARGET@";
inline constexpr bool SupersamplingSupported = @SSAA@;
inline constexpr bool WidescreenSupported = @WIDESCREEN@;
inline Selection selection;
inline std::string configPath;
inline std::string runtimePlanIdentity;
inline std::mutex drawableMutex;
inline DrawableSize drawable;
inline ViewSnapshot frameView;
inline double sceneAspect = 480.0 / 272.0;
inline bool sceneAspectConsumed = false;
// Read-only witness of the last owned copy-boundary layout application. This
// does not claim that swapchain presentation completed or change render policy.
inline std::atomic<double> appliedSceneAspect{480.0 / 272.0};
inline std::atomic<std::uint32_t> copySequence{0};
struct SceneAspectDecision {
    bool imageDirty = true, consumed = false;
    double aspect = 480.0 / 272.0;
};
inline SceneAspectDecision appliedSceneDecision; // Protected by drawableMutex.
using SceneAspectSink = void (*)(double, bool);
inline SceneAspectSink sceneAspectSink = nullptr;
inline void SetSceneAspectSink(SceneAspectSink sink) {
    std::lock_guard<std::mutex> lock(drawableMutex);
    sceneAspectSink = sink;
}
inline const Selection &Get() { return selection; } // Immutable after pre-core admission.
inline bool TitleEnabled(const char *id) {
    const auto &toggles = Get().titleToggles;
    auto it = toggles.find(id);
    return it != toggles.end() && it->second;
}
inline const std::string &GetConfigPath() { return configPath; }
inline void SetDrawableSize(int width, int height) {
    std::lock_guard<std::mutex> lock(drawableMutex);
    drawable = {width > 0 ? width : 0, height > 0 ? height : 0};
}
inline DrawableSize GetDrawableSize() {
    std::lock_guard<std::mutex> lock(drawableMutex);
    return drawable;
}
inline ViewSnapshot ResolveSnapshot(DrawableSize size) {
    ViewSnapshot result{Get(), size.width, size.height, size.width > 0 && size.height > 0};
    if (result.selection.widescreen) {
        switch (result.selection.aspect) {
        case Aspect::Ratio16_9: result.aspect = 16.0/9.0; break;
        case Aspect::Ratio21_9: result.aspect = 21.0/9.0; break;
        case Aspect::Ratio32_9: result.aspect = 32.0/9.0; break;
        default: if (result.valid) result.aspect = std::clamp(double(size.width)/size.height, 480.0/272.0, 32.0/9.0); break;
        }
    }
    return result;
}
inline ViewSnapshot Snapshot() { return ResolveSnapshot(GetDrawableSize()); }
// The owned host calls this at its frame boundary, never from WindowProc.
// Guest/title view consumers use FrameView(), so OS resize cannot split a frame.
inline void BeginFrame(int width, int height) {
    std::lock_guard<std::mutex> lock(drawableMutex);
    drawable = {width > 0 ? width : 0, height > 0 ? height : 0};
    frameView = ResolveSnapshot(drawable);
    sceneAspect = 480.0 / 272.0;
    sceneAspectConsumed = false;
}
inline ViewSnapshot FrameView() {
    std::lock_guard<std::mutex> lock(drawableMutex);
    return frameView;
}
// Validated title geometry publishes its actually consumed scene aspect. New
// unmarked content (menus/movies included) retains native presentation framing.
inline bool SetSceneAspect(double value, bool fullScene = false) {
    SceneAspectSink sink;
    {
        std::lock_guard<std::mutex> lock(drawableMutex);
        if (!frameView.selection.widescreen || !frameView.valid || !std::isfinite(value) ||
            value < 480.0/272.0 || value > 32.0/9.0) return false;
        sceneAspect = value;
        sceneAspectConsumed = true;
        sink = sceneAspectSink;
    }
    // No framebuffer pointer is retained here. The owned host resolves the
    // currently bound render image on the same GPU command/decoder thread.
    if (sink) sink(value, fullScene);
    return true;
}
inline bool MarkWideScene() {
    std::lock_guard<std::mutex> lock(drawableMutex);
    if (!frameView.selection.widescreen || !frameView.valid) return false;
    // A guest projection request cannot override geometry already consumed
    // by this output image (including a retained paused world).
    if (!sceneAspectConsumed) sceneAspect = frameView.aspect;
    return true;
}
inline double SceneAspect() {
    std::lock_guard<std::mutex> lock(drawableMutex);
    return sceneAspect;
}
inline SceneAspectDecision GetSceneAspectDecision(bool imageDirty) {
    std::lock_guard<std::mutex> lock(drawableMutex);
    return {imageDirty, sceneAspectConsumed, sceneAspect};
}
struct AppliedScene {
    double aspect;
    std::uint32_t sequence;
    bool imageDirty, sceneAspectConsumed;
    double sceneAspect;
};
inline void PublishAppliedSceneAspect(double aspect, const SceneAspectDecision &decision) {
    std::lock_guard<std::mutex> lock(drawableMutex);
    appliedSceneDecision = decision;
    appliedSceneAspect.store(aspect, std::memory_order_relaxed);
    copySequence.fetch_add(1, std::memory_order_relaxed);
}
inline AppliedScene GetAppliedScene() {
    // The frame mutex pairs the selected inputs with this layout application.
    std::lock_guard<std::mutex> lock(drawableMutex);
    return {appliedSceneAspect.load(std::memory_order_relaxed),
        copySequence.load(std::memory_order_relaxed),
        appliedSceneDecision.imageDirty, appliedSceneDecision.consumed,
        appliedSceneDecision.aspect};
}
inline const char *AspectName(Aspect aspect) {
    switch (aspect) {
    case Aspect::Ratio16_9: return "16:9";
    case Aspect::Ratio21_9: return "21:9";
    case Aspect::Ratio32_9: return "32:9";
    default: return "adaptive";
    }
}
inline const char *InputName(InputSource source) {
    switch (source) {
    case InputSource::Keyboard: return "keyboard";
    case InputSource::Gamepad: return "gamepad";
    case InputSource::Disabled: return "none";
    case InputSource::SDLController: return "sdl";
    default: return "auto";
    }
}
inline bool ControllerText(const std::string &text, size_t maximum) {
    if (text.size() > maximum) return false;
    for (size_t i = 0; i < text.size();) {
        unsigned value = static_cast<unsigned char>(text[i++]);
        if (value < 0x80) { if (value < 0x20 || value == 0x7f) return false; continue; }
        unsigned extra, minimum;
        if (value >= 0xc2 && value <= 0xdf) { value &= 0x1f; extra = 1; minimum = 0x80; }
        else if (value >= 0xe0 && value <= 0xef) { value &= 0x0f; extra = 2; minimum = 0x800; }
        else if (value >= 0xf0 && value <= 0xf4) { value &= 7; extra = 3; minimum = 0x10000; }
        else return false;
        if (extra > text.size() - i) return false;
        while (extra--) {
            unsigned next = static_cast<unsigned char>(text[i++]);
            if ((next & 0xc0) != 0x80) return false;
            value = (value << 6) | (next & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
    }
    return true;
}
inline bool ControllerGUID(const std::string &text) {
    return text.size() == 32 && std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}
inline std::string JSONString(const std::string &text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
        else if (c < 0x20) {
            out += "\\u00"; out += "0123456789abcdef"[c >> 4]; out += "0123456789abcdef"[c & 15];
        } else out += char(c);
    }
    return out + '"';
}
inline std::string GetConfigJSON() {
    const auto &s = Get();
    std::ostringstream out;
    out << "{\"schema\":\"pspllr.mod-selection.v1\",\"target\":\"" << Target
        << "\",\"resizable\":" << (s.resizable ? "true" : "false")
        << ",\"internal_resolution\":" << s.internalResolution << ",\"supersampling\":" << s.supersampling
        << ",\"widescreen\":" << (s.widescreen ? "true" : "false") << ",\"aspect\":\"" << AspectName(s.aspect)
        << "\",\"input\":{\"source\":\"" << InputName(s.inputSource) << "\",\"gamepad_index\":" << s.gamepadIndex;
    if (s.inputSource == InputSource::SDLController)
        out << ",\"controller_guid\":" << JSONString(s.controllerGuid)
            << ",\"controller_path\":" << JSONString(s.controllerPath);
    out << "}";
    if (!s.titleToggles.empty()) {
        out << ",\"title_toggles\":{";
        const char *separator = "";
        for (const auto &toggle : s.titleToggles) {
            out << separator << JSONString(toggle.first) << ":" << (toggle.second ? "true" : "false");
            separator = ",";
        }
        out << "}";
    }
    // Preserve the canonical legacy/default-on bytes used by existing tapes.
    if (DiagnosticRecordingSupported && !s.diagnosticRecording) out << ",\"diagnostic_recording\":false";
    if (s.frameInterpolation) out << ",\"frame_interpolation\":\"" << (s.frameInterpolation > 0 ? std::to_string(s.frameInterpolation) : "display") << "\"";
    if (!runtimePlanIdentity.empty()) out << ",\"runtime_plan\":" << JSONString(runtimePlanIdentity);
    out << "}";
    return out.str();
}
inline std::string Identity() {
    const auto &s = Get();
    if (s.titleToggles.empty() && s.internalResolution == 1 && s.supersampling == 1 && !s.widescreen && !s.frameInterpolation &&
        s.inputSource == InputSource::Auto && s.gamepadIndex == 0 &&
        (!DiagnosticRecordingSupported || s.diagnosticRecording) && runtimePlanIdentity.empty()) return "pspllr.mods.native.v1";
    return GetConfigJSON();
}
inline bool Parse(std::string input, Selection &out) {
    if (input.empty() || input.size() > 32768 || input.find('\0') != std::string::npos) return false;
    for (size_t i=0;i+1<input.size();++i) {
        if (input[i]!='\\') continue;
        if (input.compare(i,6,"\\u0000")==0) return false;
        ++i;
    }
    JsonValue root; JsonAllocator allocator; char *end=nullptr;
    if (jsonParse(&input[0],&end,&root,allocator)!=JSON_OK || root.getTag()!=JSON_OBJECT) return false;
    while (*end==' ' || *end=='\r' || *end=='\n' || *end=='\t') ++end;
    if (*end) return false;
    std::set<std::string> seen;
    Selection candidate;
    auto boolean=[](const JsonValue &v,bool &dest) {
        if (v.getTag()!=JSON_TRUE && v.getTag()!=JSON_FALSE) return false;
        dest=v.getTag()==JSON_TRUE; return true;
    };
    auto integer=[](const JsonValue &v,int &dest,int lo,int hi) {
        if (v.getTag()!=JSON_NUMBER) return false;
        const double x=v.toNumber();
        if (!std::isfinite(x) || std::floor(x)!=x || x<lo || x>hi) return false;
        dest=int(x); return true;
    };
    for (auto node:root) {
        const std::string key=node->key;
        const auto &v=node->value;
        if (!seen.insert(key).second) return false;
        if (key=="frame_interpolation") {
            if (v.getTag()!=JSON_STRING) return false;
            const std::string text=v.toString();
            // Any whole rate, not only those a menu offers.
            if (text=="display") candidate.frameInterpolation=PresentationSelection::DisplayRate;
            else if (text.empty() || text.size()>3 || text[0]=='0' || text.find_first_not_of("0123456789")!=std::string::npos) return false;
            else if ((candidate.frameInterpolation=std::stoi(text))>PresentationSelection::HighestRate) return false;
        } else if (key=="schema" || key=="target" || key=="aspect") {
            if (v.getTag()!=JSON_STRING) return false;
            const std::string text=v.toString();
            if (key=="schema" && text!="pspllr.mod-selection.v1") return false;
            if (key=="target" && text!=Target) return false;
            if (key=="aspect") {
                if (text=="adaptive") candidate.aspect=Aspect::Adaptive;
                else if (text=="16:9") candidate.aspect=Aspect::Ratio16_9;
                else if (text=="21:9") candidate.aspect=Aspect::Ratio21_9;
                else if (text=="32:9") candidate.aspect=Aspect::Ratio32_9;
                else return false;
            }
        } else if (key=="runtime_plan") { if (v.getTag()!=JSON_STRING || runtimePlanIdentity.empty() || v.toString()!=runtimePlanIdentity) return false;
        } else if (key=="title_toggles") {
            if (v.getTag()!=JSON_OBJECT || candidate.titleToggles.empty()) return false;
            std::set<std::string> names;
            for (auto item:v) {
                auto it=candidate.titleToggles.find(item->key);
                if (it==candidate.titleToggles.end() || !names.insert(item->key).second ||
                    !boolean(item->value,it->second)) return false;
            }
        } else if (key=="resizable") { if (!boolean(v,candidate.resizable)) return false;
        } else if (key=="widescreen") { if (!boolean(v,candidate.widescreen)) return false;
        } else if (key=="diagnostic_recording") { if (!boolean(v,candidate.diagnosticRecording) ||
                (candidate.diagnosticRecording && !DiagnosticRecordingSupported)) return false;
        } else if (key=="internal_resolution") { if (!integer(v,candidate.internalResolution,1,4)) return false;
        } else if (key=="supersampling") { if (!integer(v,candidate.supersampling,1,SupersamplingSupported?2:1)) return false;
        } else if (key=="input") {
            if (v.getTag()!=JSON_OBJECT) return false;
            std::set<std::string> inputSeen;
            for (auto item:v) {
                const std::string name=item->key;
                if (!inputSeen.insert(name).second) return false;
                if (name=="gamepad_index") { if (!integer(item->value,candidate.gamepadIndex,0,3)) return false; }
                else if (name=="source") {
                    if (item->value.getTag()!=JSON_STRING) return false;
                    const std::string source=item->value.toString();
                    if (source=="auto") candidate.inputSource=InputSource::Auto;
                    else if (source=="keyboard") candidate.inputSource=InputSource::Keyboard;
                    else if (source=="gamepad") candidate.inputSource=InputSource::Gamepad;
                    else if (source=="none") candidate.inputSource=InputSource::Disabled;
                    else if (source=="sdl") candidate.inputSource=InputSource::SDLController;
                    else return false;
                } else if (name=="controller_guid" || name=="controller_path" || name=="controller_name") {
                    if (item->value.getTag()!=JSON_STRING) return false;
                    const std::string text=item->value.toString();
                    if (name=="controller_guid") candidate.controllerGuid=text;
                    else if (name=="controller_path") candidate.controllerPath=text;
                    else if (!ControllerText(text,255)) return false; // Display metadata only.
                } else return false;
            }
            if (candidate.controllerGuid.empty()!=candidate.controllerPath.empty()) return false;
            if (!candidate.controllerGuid.empty() && (!ControllerGUID(candidate.controllerGuid) ||
                    !ControllerText(candidate.controllerPath,1024))) return false;
            if (candidate.inputSource==InputSource::SDLController && candidate.controllerGuid.empty()) return false;
        } else return false;
    }
    for (const char *required:{"schema","target","resizable","internal_resolution","supersampling","widescreen","aspect"})
        if (!seen.count(required)) return false;
    // Legacy profiles may still carry false; resizing is now an always-on host capability.
    candidate.resizable=true;
    if (candidate.widescreen && (!WidescreenSupported ||
            std::strcmp(Target,"@TARGET@"))) return false;
    out=candidate;
    return true;
}
inline std::string DiagnosticMode(const std::string &requested) {
    return requested == "auto" ? (Get().diagnosticRecording ? "record" : "off") : requested;
}
inline bool Load(const std::string &path, bool vsh) {
    selection=Selection{}; configPath.clear(); BeginFrame(480,272);
    if (path.empty()) return true;
    const auto name=std::filesystem::u8path(path);
    std::error_code error;
    if (!name.is_absolute() || !std::filesystem::is_regular_file(name,error) || error) return false;
    std::ifstream file(name,std::ios::binary|std::ios::ate);
    if (!file || file.tellg()<=0 || file.tellg()>32768) return false;
    std::string text(size_t(file.tellg()),'\0');file.seekg(0);
    if (!file.read(&text[0],text.size())) return false;
    Selection candidate;
    if (!Parse(text,candidate) || (vsh && candidate.widescreen)) return false;
    selection=candidate;configPath=path;BeginFrame(480,272);return true;
}
} // namespace PspllrMods
