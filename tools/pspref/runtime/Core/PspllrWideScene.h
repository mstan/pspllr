// SPDX-License-Identifier: GPL-3.0-only
// A wider view of a title's 3D with its 2D kept in shape (docs/WIDE-SCENE.md). Guest coordinates stay
// 480 columns wide: a wide image shows them stretched over its whole width, so 2D is narrowed about the
// place it belongs to. The title's data is in PspllrWideRules.h. Everything here runs on the thread
// that runs the GE, which is also the one that runs the title.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <vector>
#include "Core/PspllrMods.h"
#include "Core/PspllrWideRules.h"
namespace PspllrWideScene {
inline constexpr double Native = 480.0 / 272.0, Widest = 32.0 / 9.0, Tolerance = 1e-4;
inline constexpr float Columns = 480.0f, Rows = 272.0f, Middle = 240.0f, Shift = 8.0f;
// The shape of the image being drawn into, and of the rendered one at an address, which may be a
// texture. The owned host answers from its framebuffers.
struct Images {
    double (*current)() = nullptr;
    double (*at)(std::uint32_t address) = nullptr;
};
inline Images images;
inline double CurrentAspect() { return images.current ? images.current() : Native; }
inline bool Wider(double aspect) { return aspect > Native + Tolerance; }

inline bool Wide(const PspllrMods::ViewSnapshot &view) {
    return view.selection.widescreen && view.valid && Wider(view.aspect) && view.aspect <= Widest;
}

// The title's camera. A scene drawn for the console's own shape keeps it: 2D that a rule names
// `native` is noticed while it is drawn and holds the next camera updates.
inline constexpr int HoldUpdates = 4;
inline int nativeHold = 0;
inline double cameraAspect = Native;
inline std::uint32_t AspectBits(std::uint32_t native, const PspllrMods::ViewSnapshot &view) {
    const bool held = nativeHold > 0;
    if (held) --nativeHold;
    cameraAspect = Wide(view) && !held ? view.aspect : Native;
    if (cameraAspect == Native) return native;
    const float aspect = float(cameraAspect);
    std::uint32_t bits;
    std::memcpy(&bits, &aspect, sizeof(bits));
    return bits;
}
// A guest matrix from the world to 480 screen columns, row vectors, built on the
// wide projection. Afterwards it gives the columns the native view would, so 2D
// that follows a 3D point lands on it again when drawn about the middle.
inline void KeepNativeColumns(float (&matrix)[16], double aspect) {
    const float scale = float(aspect / Native);
    for (int row = 0; row < 16; row += 4)
        matrix[row] = (matrix[row] - Middle * matrix[row + 3]) * scale + Middle * matrix[row + 3];
}
// The shape a perspective projection shows, or 0 when it is not a wide one.
inline double ProjectionAspect(const float (&projection)[16]) {
    if (projection[11] != -1.0f || projection[15] != 0.0f || !(projection[0] > 0.0f)) return 0;
    const double aspect = double(projection[5]) / projection[0];
    return std::isfinite(aspect) && Wider(aspect) && aspect <= Widest + Tolerance ? std::min(aspect, Widest) : 0;
}
inline void NoticeProjection(const float (&projection)[16]) {
    const double aspect = ProjectionAspect(projection);
    if (aspect > 0) PspllrMods::SetSceneAspect(aspect, true);
}

// What one 2D draw covers on the screen and in its texture.
struct Extent {
    float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    float u0 = INFINITY, v0 = INFINITY, u1 = -INFINITY, v1 = -INFINITY;
    bool whole = true;
    void Add(float x, float y, float u, float v) {
        left = std::fmin(left, x); right = std::fmax(right, x);
        top = std::fmin(top, y); bottom = std::fmax(bottom, y);
        u0 = std::fmin(u0, u); u1 = std::fmax(u1, u);
        v0 = std::fmin(v0, v); v1 = std::fmax(v1, v);
        whole = whole && x == std::floor(x) && y == std::floor(y);
    }
    bool Across() const { return left <= 0 && right >= Columns; }
    // The whole width, or as wide as that and moved a little: the layers of a glow, a shaken picture.
    bool FullWidth() const { return Across() || (right - left >= Columns && std::fabs(left) <= Shift && std::fabs(right - Columns) <= Shift); }
    bool Covers() const { return Across() && top <= 0 && bottom >= Rows; }
};
inline Anchor Find(const Extent &draw, int texture, const Rule *rules, int count) {
    for (int i = 0; i < count; ++i) {
        const auto &r = rules[i];
        if ((r.texture == -2 || r.texture == texture) && (draw.whole || !r.whole) &&
                draw.left >= r.box[0] && draw.top >= r.box[1] && draw.right <= r.box[2] && draw.bottom <= r.box[3] &&
                draw.left <= r.covers[0] && draw.top <= r.covers[1] && draw.right >= r.covers[2] && draw.bottom >= r.covers[3] &&
                (texture < 0 || (draw.u0 >= r.uv[0] && draw.v0 >= r.uv[1] && draw.u1 <= r.uv[2] && draw.v1 <= r.uv[3]))) return r.anchor;
    }
    // Fades, flashes, glows and bars over the whole width fill the wide picture too.
    return draw.FullWidth() ? Anchor::Stretch : Anchor::Center;
}
inline float Place(float column, Anchor anchor, double aspect) {
    const float scale = float(Native / aspect);
    switch (anchor) {
    case Anchor::Left: return column * scale;
    case Anchor::Right: return Columns - (Columns - column) * scale;
    case Anchor::Center: return Middle + (column - Middle) * scale;
    default: return column;
    }
}

// Where the decoded 2D vertices of the current batch belong. The draw engine batches several of the
// title's draws, so each draw is looked at on its own; a vertex that two of them share is placed once.
struct Batch {
    std::vector<std::uint8_t> anchors;
    double aspect = Native;
};
inline Batch batch;
inline void BeginBatch(int vertices, bool first) {
    if (first) { batch.anchors.clear(); batch.aspect = CurrentAspect(); }
    batch.anchors.resize(std::size_t(vertices), std::uint8_t(Anchor::Unset));
}
struct DrawState {
    bool clearsColor = false, clears = false;
    bool allVisible = true;           // The scissor cuts nothing.
    int texture = -1;                 // Size code, -1 untextured.
    std::uint32_t textureAddress = 0;
};
// visit(f) calls f(vertex) for every vertex of the draw; read(vertex, x, y, u, v) gives its place.
template <class Visit, class Read>
void NoticeDraw(Visit &&visit, Read &&read, const DrawState &state,
        const Rule *rules = Rules, int count = RuleCount) {
    Extent draw;
    visit([&](int vertex) {
        float x, y, u = 0, v = 0;
        read(vertex, x, y, u, v);
        draw.Add(x, y, u, v);
    });
    if (!(draw.right >= draw.left)) return;
    if (state.clears) {
        // A new picture starts in the console's shape until wide 3D is drawn into it.
        if (state.clearsColor && state.allVisible && draw.Covers()) {
            PspllrMods::SetSceneAspect(Native, true);
            batch.aspect = CurrentAspect();
        }
        return;
    }
    if (state.texture >= 0 && draw.Covers() && images.at) {
        // The title draws back a picture it rendered before.
        const double aspect = images.at(state.textureAddress);
        if (Wider(aspect)) {
            PspllrMods::SetSceneAspect(aspect, true);
            batch.aspect = CurrentAspect();
        }
    }
    Anchor anchor = Find(draw, state.texture, rules, count);
    if (anchor == Anchor::Native) {
        nativeHold = HoldUpdates;
        // The first picture of such a scene may have wide 3D in it already, and keeps its shape.
        if (Wider(batch.aspect)) anchor = Anchor::Center;
    }
    visit([&](int vertex) {
        auto &place = batch.anchors[std::size_t(vertex)];
        if (place == std::uint8_t(Anchor::Unset)) place = std::uint8_t(anchor);
    });
}
// The anchors of a batch about to be drawn, or null when it stays where it is. Good for one use.
inline const std::uint8_t *TakeAnchors(int vertices, double &aspect) {
    aspect = batch.aspect;
    batch.aspect = Native;
    return Wider(aspect) && std::size_t(vertices) <= batch.anchors.size() ? batch.anchors.data() : nullptr;
}
// The scissor of 2D follows the 2D it cuts; the whole width stays the whole width.
inline void PlaceScissor(float &left, float &width, float top, float height, double aspect,
        const Rule *rules = Rules, int count = RuleCount) {
    if (left <= 0 && left + width >= Columns) return;
    Anchor anchor = Anchor::Center;
    for (int i = 0; i < count; ++i) {
        const auto &r = rules[i];
        if (r.anchor != Anchor::Native && left >= r.box[0] && top >= r.box[1] && left + width <= r.box[2] && top + height <= r.box[3]) {
            anchor = r.anchor;
            break;
        }
    }
    const float right = Place(left + width, anchor, aspect);
    left = Place(left, anchor, aspect);
    width = right - left;
}
}
