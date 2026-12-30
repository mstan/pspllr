// SPDX-License-Identifier: GPL-3.0-only
// 2D pictures above the console's resolution keep to their own texels; at its own resolution nothing moves.
#include "GPU/Common/PspllrSpriteEdges.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
using namespace PspllrSpriteEdges;
static void Check(bool ok, int line) { if (!ok) { std::printf("sprite_edges_contract.cpp:%d\n", line); std::exit(1); } }
#define CHECK(x) Check(bool(x), __LINE__)

struct Vertex { float x, y, z, pos_w, u, v, uv_w, fog; uint32_t color0_32, color1_32; };
struct Draw { std::vector<Vertex> verts; std::vector<uint16_t> index; int count = 0; };
constexpr float Size = 512;

static void Sprite(Draw &d, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t color = ~0u, bool strip = true) {
    const uint16_t n = uint16_t(d.verts.size());
    auto put = [&](float x, float y, float u, float v) { d.verts.push_back({x, y, 7, 1, u / Size, v / Size, 1, 3, color, 5}); };
    put(x0, y0, u0, v0); put(x0, y1, u0, v1); put(x1, y0, u1, v0); put(x1, y1, u1, v1);
    if (strip) d.index.insert(d.index.end(), {n, uint16_t(n + 1), uint16_t(n + 2), uint16_t(n + 2), uint16_t(n + 1), uint16_t(n + 3)});
    else d.index.insert(d.index.end(), {uint16_t(n + 3), uint16_t(n + 2), n, uint16_t(n + 1), uint16_t(n + 3), n});
}
static Seen Everything(int, int) { return Seen::Solid; }
template <class Shown = Seen (*)(int, int)>
static bool Run(Draw &d, int maxVertices = 65536, int maxOut = 1 << 16, bool flat = false, Shown shown = &Everything) {
    int count = int(d.verts.size());
    d.verts.resize(65536);
    std::vector<uint16_t> out(maxOut + 1, 0xabcd);
    const int held = Hold(d.verts.data(), count, maxVertices, d.index.data(), int(d.index.size()), out.data(), maxOut, Size, Size, flat, shown);
    CHECK(held <= maxOut && count <= maxVertices && out[maxOut] == 0xabcd);
    d.verts.resize(count);
    for (int i = 0; i < held; i++) CHECK(out[i] < count);
    if (held) d.index.assign(out.begin(), out.begin() + held);
    return held > 0;
}
// Every covered sample at `scale`: where it reads the texture, how often it is covered, its colour.
struct Sample { float u, v; int times; float red; };
static std::map<std::pair<int, int>, Sample> Raster(const Draw &d, int scale) {
    std::map<std::pair<int, int>, Sample> shown;
    for (size_t t = 0; t + 3 <= d.index.size(); t += 3) {
        const Vertex &a = d.verts[d.index[t]], &b = d.verts[d.index[t + 1]], &c = d.verts[d.index[t + 2]];
        CHECK(a.z == 7 && a.fog == 3 && a.color1_32 == 5 && a.uv_w == 1 && a.pos_w == 1);
        const double area = (double(b.x) - a.x) * (double(c.y) - a.y) - (double(c.x) - a.x) * (double(b.y) - a.y);
        if (area == 0) continue;
        // A tiny shift off the sample settles shared edges, the way a fill rule does.
        const double sx = 1e-5, sy = 2.3e-5;
        const int x0 = int(std::floor(std::min({a.x, b.x, c.x}) * scale)) - 1, x1 = int(std::ceil(std::max({a.x, b.x, c.x}) * scale)) + 1;
        const int y0 = int(std::floor(std::min({a.y, b.y, c.y}) * scale)) - 1, y1 = int(std::ceil(std::max({a.y, b.y, c.y}) * scale)) + 1;
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
            const double px = (x + 0.5) / scale - sx, py = (y + 0.5) / scale - sy;
            const double wb = ((px - a.x) * (double(c.y) - a.y) - (double(c.x) - a.x) * (py - a.y)) / area;
            const double wc = ((double(b.x) - a.x) * (py - a.y) - (px - a.x) * (double(b.y) - a.y)) / area;
            const double wa = 1 - wb - wc;
            if (wa < 0 || wb < 0 || wc < 0) continue;
            auto &s = shown[{x, y}];
            s = {float((wa * a.u + wb * b.u + wc * c.u) * Size), float((wa * a.v + wb * b.v + wc * c.v) * Size), s.times + 1,
                 float(wa * (a.color0_32 & 255) + wb * (b.color0_32 & 255) + wc * (c.color0_32 & 255))};
        }
    }
    return shown;
}
static bool Close(float a, float b, float by = 0.002f) { return std::fabs(a - b) <= by; }
// The same samples as before; the console's own pictures read the same place, larger ones stay inside.
static void Compare(const Draw &before, const Draw &after, float u0, float v0, float u1, float v1) {
    for (int scale : {1, 2, 3, 4, 7}) {
        const auto old = Raster(before, scale), now = Raster(after, scale);
        CHECK(old.size() == now.size());
        for (const auto &[at, s] : now) {
            const auto was = old.at(at);
            CHECK(s.times == was.times && Close(s.red, was.red, 1.1f));
            CHECK(s.u >= std::min(u0, u1) + 0.498f && s.u <= std::max(u0, u1) - 0.498f);
            CHECK(s.v >= std::min(v0, v1) + 0.498f && s.v <= std::max(v0, v1) - 0.498f);
            CHECK(Close(s.u, std::clamp(was.u, std::min(u0, u1) + 0.5f, std::max(u0, u1) - 0.5f)));
            CHECK(Close(s.v, std::clamp(was.v, std::min(v0, v1) + 0.5f, std::max(v0, v1) - 0.5f)));
            if (scale == 1) CHECK(Close(s.u, was.u) && Close(s.v, was.v));
        }
    }
}

int main() {
    struct { float x0, y0, x1, y1, u0, v0, u1, v1; } cases[] = {
        {10, 20, 34, 40, 1, 239, 25, 259}, {10, 20, 34, 40, 25, 239, 1, 259}, {10, 20, 34, 40, 25, 259, 1, 239},
        {0, 0, 1, 1, 8, 8, 9, 9}, {3, 4, 5, 6, 0, 0, 2, 2}, {-4, -6, 12, 12, 16, 16, 32, 34}};
    for (const auto &c : cases) for (bool strip : {true, false}) {
        Draw before, after;
        Sprite(before, c.x0, c.y0, c.x1, c.y1, c.u0, c.v0, c.u1, c.v1, 0x80402010, strip);
        after = before;
        CHECK(Run(after));
        Compare(before, after, c.u0, c.v0, c.u1, c.v1);
    }
    // The two halves of a background cut from one atlas: each keeps to itself although they touch.
    Draw before, after;
    Sprite(before, 0, 0, 24, 27, 1, 23, 25, 50);
    Sprite(before, 24, 0, 48, 27, 101, 23, 125, 50);
    after = before;
    CHECK(Run(after));
    for (const auto &[at, s] : Raster(after, 4)) CHECK((s.u >= 1.498f && s.u <= 24.502f) || (s.u >= 101.498f && s.u <= 124.502f));

    // One picture in strips goes on smoothly over the seams and is held at its outside.
    before = {};
    for (int i = 0; i < 3; i++) Sprite(before, 8.0f * i, 0, 8.0f * i + 8, 16, 64 + 8.0f * i, 32, 72 + 8.0f * i, 48);
    after = before;
    CHECK(Run(after));
    {
        const auto old = Raster(before, 4), now = Raster(after, 4);
        for (const auto &[at, s] : now) CHECK(Close(s.u, std::clamp(old.at(at).u, 64.5f, 87.5f)));
    }

    // A colour ramp survives; one that is not a plane, or flat shaded, is left alone.
    before = {};
    Sprite(before, 0, 0, 16, 16, 32, 32, 48, 48);
    before.verts[2].color0_32 = before.verts[3].color0_32 = 0xff202020; before.verts[0].color0_32 = before.verts[1].color0_32 = 0xffe0e0e0;
    after = before;
    CHECK(Run(after));
    Compare(before, after, 32, 32, 48, 48);
    after = before; CHECK(!Run(after, 65536, 1 << 16, true));
    before.verts[3].color0_32 = 0xffffffff;
    after = before; CHECK(!Run(after));

    // Not texel for pixel: enlarged, reduced, off the grid, slanted or turned.
    for (auto change : {0, 1, 2, 3, 4}) {
        before = {};
        if (change == 0) Sprite(before, 0, 0, 32, 32, 0, 0, 16, 16);
        if (change == 1) Sprite(before, 0, 0, 8, 8, 0, 0, 16, 16);
        if (change == 2) Sprite(before, 0, 0, 16, 16, 0.5f, 0.5f, 16.5f, 16.5f);
        if (change == 3) { Sprite(before, 0, 0, 16, 16, 0, 0, 16, 16); before.verts[3].x += 2; }
        if (change == 4) { Sprite(before, 0, 0, 16, 16, 0, 0, 16, 16); std::swap(before.verts[1].u, before.verts[2].u); std::swap(before.verts[1].v, before.verts[2].v); }
        after = before;
        CHECK(!Run(after));
    }
    // Enlarged one way only: the exact way is still held.
    before = {};
    Sprite(before, 0, 0, 16, 64, 32, 32, 48, 48);
    after = before;
    CHECK(Run(after));
    for (const auto &[at, s] : Raster(after, 4)) CHECK(s.u >= 32.498f && s.u <= 47.502f);

    // Other triangles in the same draw stay in order, whatever stands around them.
    before = {};
    before.verts = {{0, 0, 7, 1, 0, 0, 1, 3, 1, 5}, {9, 3, 7, 1, 0, 0, 1, 3, 1, 5}, {4, 8, 7, 1, 0, 0, 1, 3, 1, 5}};
    before.index = {0, 1, 2};
    Sprite(before, 0, 0, 16, 16, 32, 32, 48, 48);
    before.index.insert(before.index.end(), {2, 1, 0});
    after = before;
    CHECK(Run(after));
    CHECK(after.index[0] == 0 && after.index[2] == 2 && after.index[after.index.size() - 3] == 2 && after.index.back() == 0);

    // A side is held only where a texel just outside of it can be seen, whichever way the sprite is turned.
    for (const auto &c : cases) for (int side = 0; side < 4; side++) {
        const int u0 = int(std::min(c.u0, c.u1)), u1 = int(std::max(c.u0, c.u1)), v0 = int(std::min(c.v0, c.v1)), v1 = int(std::max(c.v0, c.v1));
        // One texel in the middle of that side, and one off each corner, which no side is responsible for.
        const int x = side == 0 ? u0 - 1 : side == 1 ? u1 : (u0 + u1) / 2, y = side == 2 ? v0 - 1 : side == 3 ? v1 : (v0 + v1) / 2;
        auto shown = [&](int u, int v) { return (u == x && v == y) || ((u == u0 - 1 || u == u1) && (v == v0 - 1 || v == v1)) ? Seen::Some : Seen::Nothing; };
        before = {};
        Sprite(before, c.x0, c.y0, c.x1, c.y1, c.u0, c.v0, c.u1, c.v1);
        after = before;
        CHECK(Run(after, 65536, 1 << 16, false, shown));
        const auto old = Raster(before, 4), now = Raster(after, 4);
        CHECK(old.size() == now.size());
        for (const auto &[at, s] : now) {
            const auto was = old.at(at);
            CHECK(s.times == 1);
            CHECK(Close(s.u, side == 0 ? std::max(was.u, u0 + 0.5f) : side == 1 ? std::min(was.u, u1 - 0.5f) : was.u));
            CHECK(Close(s.v, side == 2 ? std::max(was.v, v0 + 0.5f) : side == 3 ? std::min(was.v, v1 - 0.5f) : was.v));
        }
        after = before;
        if (u1 - u0 < 4) continue;  // Too small for a side unlike the others.
        // All of it can be seen, nothing around it, and no side is solid from end to end.
        CHECK(!Run(after, 65536, 1 << 16, false, [&](int u, int v) {
            if (u < u0 || u >= u1 || v < v0 || v >= v1) return Seen::Nothing;
            return u == u0 + 1 || u == u1 - 2 || v == v0 + 1 || v == v1 - 2 ? Seen::Some : Seen::Solid;
        }));
        // A tile: solid along that side, with nothing next to it. It must not let the picture behind through.
        const auto tile = [&](int u, int v) {
            if (u < u0 || u >= u1 || v < v0 || v >= v1) return Seen::Nothing;
            return (side == 0 ? u == u0 : side == 1 ? u == u1 - 1 : side == 2 ? v == v0 : v == v1 - 1) ? Seen::Solid : Seen::Some;
        };
        after = before;
        CHECK(Run(after, 65536, 1 << 16, false, tile));
        for (const auto &[at, s] : Raster(after, 4)) {
            const auto was = old.at(at);
            CHECK(Close(s.u, side == 0 ? std::max(was.u, u0 + 0.5f) : side == 1 ? std::min(was.u, u1 - 0.5f) : was.u));
            CHECK(Close(s.v, side == 2 ? std::max(was.v, v0 + 0.5f) : side == 3 ? std::min(was.v, v1 - 0.5f) : was.v));
        }
    }

    // Too little room: whatever fits is done, the rest is drawn as it was, nothing is lost.
    before = {};
    for (int i = 0; i < 6; i++) Sprite(before, 40.0f * i, 0, 40.0f * i + 16, 16, 32, 32.0f * i, 48, 32.0f * i + 16);
    for (int verts : {24, 39, 40, 60, 100}) for (int room : {0, 35, 36, 80, 84, 200}) {
        after = before;
        Run(after, verts, room);
        const auto old = Raster(before, 2), now = Raster(after, 2);
        CHECK(old.size() == now.size());
        for (const auto &[at, s] : now) CHECK(s.times == 1);
    }
    std::puts("ok");
}
