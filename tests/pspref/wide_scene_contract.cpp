// SPDX-License-Identifier: GPL-3.0-only
// The wide scene's arithmetic: the shape a projection shows, where 2D goes, and when a scene stays native.
#include "Core/PspllrWideScene.h"
#include <cstdio>
#include <cstdlib>
using namespace PspllrWideScene;
static void Check(bool ok, int line) { if (!ok) { std::printf("wide_scene_contract.cpp:%d\n", line); std::exit(1); } }
#define CHECK(x) Check(bool(x), __LINE__)
static bool Near(double a, double b, double by = 1e-3) { return std::fabs(a - b) <= by; }

constexpr int All[4] = {-4096, -4096, 4096, 4096};
#define ANY {All[0], All[1], All[2], All[3]}
const Rule rules[] = {
    {{-64, -64, 544, 336}, 0x907, ANY, false, Anchor::Native},
    {{-512, 0, 116, 272}, 0x808, ANY, true, Anchor::Left},
    {{376, -8, 486, 104}, 0x605, {0, 0, 32, 34}, false, Anchor::Right},
    {{-512, 46, 70, 75}, -1, ANY, false, Anchor::Left},
    {{376, -8, 486, 104}, -2, ANY, false, Anchor::Right, {390, 8, 472, 90}}};
constexpr int Count = 5;

struct Point { float x, y, u, v; };
static double image = Native, texture = Native;
static int marked = 0;
static void Mark(double aspect, bool) { image = aspect; ++marked; }
static double Current() { return image; }
static double At(std::uint32_t address) { return address == 0x04088000 ? texture : Native; }
static void Notice(const std::vector<Point> &points, std::vector<int> vertices, int texture, bool clear = false, bool visible = true, std::uint32_t address = 0) {
    DrawState state;
    state.clears = state.clearsColor = clear; state.allVisible = visible; state.texture = texture; state.textureAddress = address;
    NoticeDraw([&](auto &&vertex) { for (int v : vertices) vertex(v); },
        [&](int v, float &x, float &y, float &u, float &w) { x = points[v].x; y = points[v].y; u = points[v].u; w = points[v].v; }, state, rules, Count);
}
static Extent Box(float l, float t, float r, float b, float u0 = 0, float v0 = 0, float u1 = 8, float v1 = 8) {
    Extent e; e.Add(l, t, u0, v0); e.Add(r, b, u1, v1); return e;
}

int main() {
    // Off, invalid or native: the title's own bits come back.
    PspllrMods::ViewSnapshot view;
    const std::uint32_t native = 0x3fe1e1e2;
    view.aspect = 21.0 / 9.0;
    CHECK(AspectBits(native, view) == native && cameraAspect == Native);
    view.selection.widescreen = true;
    CHECK(AspectBits(native, view) == 0x40155555 && cameraAspect == view.aspect);
    view.valid = false;
    CHECK(AspectBits(native, view) == native && cameraAspect == Native);
    view.valid = true; view.aspect = Native;
    CHECK(AspectBits(native, view) == native && !Wide(view));

    // Only a perspective projection wider than the console's counts.
    float projection[16]{};
    projection[5] = 3.8667f; projection[10] = -1.0017f; projection[11] = -1; projection[14] = -340;
    projection[0] = projection[5] / float(Native);
    CHECK(ProjectionAspect(projection) == 0);
    projection[0] = projection[5] / float(21.0 / 9.0);
    CHECK(Near(ProjectionAspect(projection), 21.0 / 9.0));
    projection[0] = projection[5];           // A square light or shadow view.
    CHECK(ProjectionAspect(projection) == 0);
    projection[0] = projection[5] / 5;       // Wider than any view offered.
    CHECK(ProjectionAspect(projection) == 0);
    projection[0] = projection[5] / float(21.0 / 9.0); projection[11] = 0; projection[15] = 1;
    CHECK(ProjectionAspect(projection) == 0);

    // A marker over a 3D point: wide matrix, native columns, then placed about the middle, lands on the point.
    for (double aspect : {16.0 / 9.0, 21.0 / 9.0, 32.0 / 9.0}) for (float x : {-900.0f, -35.0f, 0.0f, 410.0f}) {
        const float depth = 700, wide = 3.8667f / float(aspect);
        float screen[16]{};
        screen[0] = Middle * wide; screen[8] = -Middle; screen[11] = -1;  // Column 240 + 240 * x * wide / depth.
        const float shown = (x * screen[0] - depth * screen[8]) / (-depth * screen[11]);
        KeepNativeColumns(screen, aspect);
        const float kept = (x * screen[0] - depth * screen[8]) / (-depth * screen[11]);
        CHECK(Near(kept, Middle + Middle * x * 3.8667 / Native / depth, 0.01));
        CHECK(Near(Place(kept, Anchor::Center, aspect), shown, 0.01));
        CHECK(screen[11] == -1);
    }

    // Edges stay edges, the middle stays the middle, sizes shrink alike everywhere.
    const double aspect = 32.0 / 9.0, scale = Native / aspect;
    CHECK(Place(0, Anchor::Left, aspect) == 0 && Place(480, Anchor::Right, aspect) == 480 && Place(240, Anchor::Center, aspect) == 240);
    for (auto anchor : {Anchor::Left, Anchor::Center, Anchor::Right})
        CHECK(Near(Place(110, anchor, aspect) - Place(100, anchor, aspect), 10 * scale));
    CHECK(Place(77, Anchor::Stretch, aspect) == 77 && Place(77, Anchor::Unset, aspect) == 77 && Place(77, Anchor::Native, aspect) == 77);

    // The first rule that fits in place, size code, texels and whole pixels; otherwise the middle, or the whole width.
    CHECK(Find(Box(0, 10, 116, 20), 0x808, rules, Count) == Anchor::Left);
    CHECK(Find(Box(0, 10, 117, 20), 0x808, rules, Count) == Anchor::Center);
    CHECK(Find(Box(0, 10, 116, 20), 0x504, rules, Count) == Anchor::Center);
    CHECK(Find(Box(20.25f, 10, 69.75f, 59.5f), 0x808, rules, Count) == Anchor::Center);  // A target ring there.
    CHECK(Find(Box(384.3f, 2.3f, 431, 49, 0, 1, 32, 33), 0x605, rules, Count) == Anchor::Right);
    CHECK(Find(Box(384, 2, 395, 23, 20, 20, 31, 41), 0x605, rules, Count) == Anchor::Center);  // A bubble there.
    CHECK(Find(Box(17, 48, 60.5f, 58), -1, rules, Count) == Anchor::Left);
    CHECK(Find(Box(384.3f, 2.3f, 477.7f, 95.7f, -80, -1, 146, 225), 0x706, rules, Count) == Anchor::Right);  // A map, whatever its sheet.
    CHECK(Find(Box(384.3f, 20, 477.7f, 60), 0x808, rules, Count) == Anchor::Center);  // Not one: a damage number there.
    CHECK(Find(Box(0, 0, 480, 272), -1, rules, Count) == Anchor::Stretch);
    CHECK(Find(Box(1, 1, 481, 273), 0x405, rules, Count) == Anchor::Stretch);  // One of a glow's four layers.
    CHECK(Find(Box(-7, 0, 473, 272), 0x405, rules, Count) == Anchor::Stretch);
    CHECK(Find(Box(20, 0, 500, 272), 0x405, rules, Count) == Anchor::Center);  // A picture that slides in.
    CHECK(Find(Box(1, 0, 479, 272), 0x405, rules, Count) == Anchor::Center);
    CHECK(Find(Box(0, 1, 480, 273), 0x405, rules, Count) == Anchor::Stretch);
    CHECK(Find(Box(-28, 0, 482, 39), 0x907, rules, Count) == Anchor::Native);

    // One batch, several draws: each has its own place, a shared vertex is placed once.
    PspllrMods::frameView = view; PspllrMods::frameView.aspect = aspect;
    PspllrMods::SetSceneAspectSink(&Mark);
    images = {&Current, &At};
    image = aspect;
    const std::vector<Point> points{{1, 39, 0, 0}, {19, 73, 8, 8}, {445, 239, 0, 0}, {460, 254, 8, 8}, {0, 0, 0, 0}, {480, 272, 32, 16}, {116, 50, 0, 0}};
    double taken = 0;
    BeginBatch(4, true);
    Notice(points, {0, 1}, 0x808);
    Notice(points, {2, 3}, 0x808);
    BeginBatch(7, false);                    // The rest of a batch decoded in two steps.
    Notice(points, {4, 5}, 0x405);
    Notice(points, {1, 3, 6}, 0x808);        // Shares two vertices with earlier draws.
    const auto *anchors = TakeAnchors(7, taken);
    CHECK(anchors && taken == aspect);
    const Anchor expected[] = {Anchor::Left, Anchor::Left, Anchor::Center, Anchor::Center, Anchor::Stretch, Anchor::Stretch, Anchor::Center};
    for (int i = 0; i < 7; ++i) CHECK(anchors[i] == std::uint8_t(expected[i]));
    CHECK(!TakeAnchors(7, taken));           // Good for one batch.
    BeginBatch(2, true);
    CHECK(!TakeAnchors(7, taken));           // Not for more vertices than were noticed.
    CHECK(nativeHold == 0 && marked == 0);

    // A clear of the whole picture starts in the console's shape; a part, or one behind a scissor, does not.
    BeginBatch(7, true); Notice(points, {0, 1}, -1, true); CHECK(image == aspect);
    BeginBatch(7, true); Notice(points, {4, 5}, -1, true, false); CHECK(image == aspect);
    BeginBatch(7, true); Notice(points, {4, 5}, -1, true); CHECK(image == Native && !TakeAnchors(7, taken));
    // Nothing is placed over a native picture, and wide 3D makes it wide again.
    BeginBatch(7, true); Notice(points, {0, 1}, 0x808); CHECK(!TakeAnchors(7, taken));
    projection[11] = -1; projection[15] = 0; projection[0] = projection[5] / float(aspect);
    NoticeProjection(projection); CHECK(Near(image, aspect));
    // A wide picture drawn back over the whole screen brings its shape; a native one brings none.
    image = Native; texture = aspect;
    BeginBatch(7, true); Notice(points, {4, 5}, 0x909, false, true, 0x04000000); CHECK(image == Native);
    BeginBatch(7, true); Notice(points, {4, 5}, 0x909, false, true, 0x04088000); CHECK(image == aspect);

    // A native scene holds the camera, for a few updates after its last picture.
    const std::vector<Point> frame{{-28, 0, 88, 1}, {482, 39, 127, 511}};
    // The picture it starts in may be wide already: it stays so, with the art about the middle.
    BeginBatch(2, true); Notice(frame, {0, 1}, 0x907);
    const auto *placed = TakeAnchors(2, taken);
    CHECK(image == aspect && nativeHold == HoldUpdates && placed && placed[0] == std::uint8_t(Anchor::Center));
    image = Native;
    BeginBatch(2, true); Notice(frame, {0, 1}, 0x907);
    CHECK(image == Native && nativeHold == HoldUpdates && !TakeAnchors(2, taken));
    view.aspect = aspect;
    for (int i = 0; i < HoldUpdates; ++i) CHECK(AspectBits(native, view) == native && cameraAspect == Native);
    CHECK(AspectBits(native, view) != native && cameraAspect == aspect);

    float left = 0, width = 480;
    PlaceScissor(left, width, 0, 272, aspect, rules, Count);
    CHECK(left == 0 && width == 480);
    left = 145; width = 190;
    PlaceScissor(left, width, 247, 20, aspect, rules, Count);
    CHECK(Near(left, 240 - 95 * scale) && Near(width, 190 * scale));
    left = 10; width = 90;
    PlaceScissor(left, width, 50, 20, aspect, rules, Count);
    CHECK(Near(left, 10 * scale) && Near(width, 90 * scale));
    std::puts("ok");
}
