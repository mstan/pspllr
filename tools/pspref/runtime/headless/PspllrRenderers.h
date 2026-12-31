// SPDX-License-Identifier: GPL-3.0-only
// The renderers a player can choose in this build, the default first, and word of whether the chosen one came up.
#pragma once
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include "Core/ConfigValues.h"
namespace PspllrRenderers {
struct Renderer { const char *id; GPUBackend backend; };
inline constexpr Renderer list[] = {
#if defined(_WIN32)
    {"d3d11", GPUBackend::DIRECT3D11}, {"vulkan", GPUBackend::VULKAN}, {"opengl", GPUBackend::OPENGL},
#else
    {"opengl", GPUBackend::OPENGL},
#endif
};
inline bool Has(const std::string &id) {
    for (const auto &renderer : list) if (id == renderer.id) return true;
    return false;
}
inline bool Has(int backend) {
    for (const auto &renderer : list) if (backend == (int)renderer.backend) return true;
    return false;
}
// ["d3d11","vulkan","opengl"], for --describe.
inline std::string Json() {
    std::string out;
    for (const auto &renderer : list) out += (out.empty() ? "[\"" : ",\"") + std::string(renderer.id) + "\"";
    return out + "]";
}
// A driver can fail by crashing. So a renderer other than the default says "starting" in a file beside the entry
// report before it is touched, and "ready" once a picture was shown or the run ended by itself. The launcher starts the
// default instead when a run ends with the first still there.
inline std::string file;
inline bool State(const char *state) {
    if (file.empty()) return true;
    std::ofstream out(std::filesystem::u8path(file), std::ios::binary | std::ios::trunc);
    out << state;
    out.close();
    return !out.fail();
}
inline void Choose(const std::string &id, const std::string &entryReport) {
    file = id == list[0].id ? std::string() : entryReport + ".renderer";
}
inline void Ready() {
    if (file.empty()) return;
    State("ready");
    file.clear();
}
}
