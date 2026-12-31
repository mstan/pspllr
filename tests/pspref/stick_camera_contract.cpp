// SPDX-License-Identifier: GPL-3.0-only
// The second stick and the mouse on a title's camera: the title's own step, limits, wrap and reverse options.
#include "Core/PspllrStickCamera.h"
#include <cstdio>
#include <cstdlib>
#include <map>
using namespace PspllrStickCamera;
static void Check(bool ok, int line) { if (!ok) { std::printf("stick_camera_contract.cpp:%d\n", line); std::exit(1); } }
#define CHECK(x) Check(bool(x), __LINE__)
static bool Near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

struct Guest {
    std::map<std::uint32_t, float> floats;
    std::map<std::uint32_t, int> bytes;
    int writes = 0;
    bool Valid(std::uint32_t address, std::uint32_t size) { return size == 4 ? floats.count(address) : bytes.count(address); }
    int Byte(std::uint32_t address) { return bytes.at(address); }
    float Float(std::uint32_t address) { return floats.at(address); }
    void Set(std::uint32_t address, float value) { floats.at(address) = value; ++writes; }
};
constexpr std::uint32_t Camera = 0x1000, Turned = 0x11e8, Tilted = 0x11e0, Busy = 0x1175;
constexpr Rule rule{0x175, {0x1e8, 0x20, 0x30, 1.0f}, {0x1e0, 0x24, 0x31, -1.0f}, 0x28, 0x2c};
static Guest New(float turn = 1.0f, float tilt = 0.12f) {
    return {{{Turned, turn}, {Tilted, tilt}, {0x20, -0.07f}, {0x24, 0.03f}, {0x28, -0.13f}, {0x2c, 0.38f}}, {{Busy, 0}, {0x30, 0}, {0x31, 0}}};
}
int main() {
    CHECK(!settings.on);
    CHECK(Deflection(0.0039f) == 0.0f && Deflection(-0.0039f) == 0.0f && Deflection(0.5f) == 0.5f);
    Guest g = New();
    CHECK(!Turn(g, Camera, rule, 0, 0) && !g.writes);
    // Full deflection is the title's step, half is half of it; one axis leaves the other alone.
    CHECK(Turn(g, Camera, rule, 1, 0) && Near(g.floats[Turned], 0.93f) && g.writes == 1);
    CHECK(Turn(g, Camera, rule, -0.5f, 0) && Near(g.floats[Turned], 0.965f));
    CHECK(Turn(g, Camera, rule, 0, 1) && Near(g.floats[Tilted], 0.09f));
    // The title's reverse options, each for its own axis.
    g = New(); g.bytes[0x30] = 1;
    CHECK(Turn(g, Camera, rule, 1, 1) && Near(g.floats[Turned], 1.07f) && Near(g.floats[Tilted], 0.09f));
    g = New(); g.bytes[0x31] = 1;
    CHECK(Turn(g, Camera, rule, 1, 1) && Near(g.floats[Turned], 0.93f) && Near(g.floats[Tilted], 0.15f));
    // The turn wraps at half a circle, the tilt stops exactly at a limit and still counts as moved.
    g = New(-3.12f);
    CHECK(Turn(g, Camera, rule, 1, 0) && Near(g.floats[Turned], -3.19f + 6.2831855f));
    g = New(3.12f);
    CHECK(Turn(g, Camera, rule, -1, 0) && Near(g.floats[Turned], 3.19f - 6.2831855f));
    g = New(0, -0.12f);
    CHECK(Turn(g, Camera, rule, 0, 1) && g.floats[Tilted] == -0.13f && Turn(g, Camera, rule, 0, 1) && g.floats[Tilted] == -0.13f && g.writes == 1);
    g = New(0, 0.37f);
    CHECK(Turn(g, Camera, rule, 0, -1) && g.floats[Tilted] == 0.38f);
    // While the title swings the camera round by itself the turn is its own.
    g = New(); g.bytes[Busy] = 1;
    CHECK(Turn(g, Camera, rule, 1, 1) && g.floats[Turned] == 1.0f && Near(g.floats[Tilted], 0.09f));
    // The mouse says how far: its angle is not the title's step, but turns the same way, with the stick or alone.
    g = New();
    CHECK(Turn(g, Camera, rule, 0, 0, 0.2f, 0.05f) && Near(g.floats[Turned], 0.8f) && Near(g.floats[Tilted], 0.07f));
    g = New();
    CHECK(Turn(g, Camera, rule, 1, 0, 0.2f, 0) && Near(g.floats[Turned], 0.73f) && Near(g.floats[Tilted], 0.12f));
    g = New(); g.bytes[0x30] = g.bytes[0x31] = 1;
    CHECK(Turn(g, Camera, rule, 0, 0, 0.2f, 0.05f) && Near(g.floats[Turned], 1.2f) && Near(g.floats[Tilted], 0.17f));
    g = New(); g.bytes[Busy] = 1;
    CHECK(Turn(g, Camera, rule, 0, 0, 0.2f, 0.05f) && g.floats[Turned] == 1.0f && Near(g.floats[Tilted], 0.07f));
    // More than a full circle in one update still ends inside it.
    g = New(0);
    CHECK(Turn(g, Camera, rule, 0, 0, 65.0f, 9.0f) && std::fabs(g.floats[Turned]) <= 3.1415927f && g.floats[Tilted] == -0.13f);
    // Nothing is written through a pointer or a step that is not there.
    g = New();
    CHECK(!Turn(g, Camera + 4, rule, 1, 1) && !Turn(g, Camera + 1, rule, 1, 1) && !g.writes);
    g.floats[0x20] = NAN;
    CHECK(!Turn(g, Camera, rule, 1, 1) && !g.writes);
    std::puts("ok");
}
