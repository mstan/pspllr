// SPDX-License-Identifier: GPL-3.0-only
// Optional Visual Remix presentation adapter for recomp-remix-api.
//
// Compiled only when the build sets PSPLLR_ENABLE_VISUAL_REMIX; a build
// without it contains none of this code. See docs/VISUAL_REMIX.md.
//
// Presentation only, read-only inputs. The adapter is activated strictly by
// the trusted mod hook "pspllr.visual_remix", which runs once per guest frame
// while an enabled data-only plan package that names it is applied. There is
// no runtime library loading, no environment variable, no settings key and no
// startup probe. With no remix package enabled nothing is created, logged or
// allocated, and the present-time hook is one null check (Active()).
//
// The picture is handed over as a finished frame (RECOMP_REMIX_MODE_3D with
// the picture size and an empty draw list) together with its own depth and a
// mask of the 2D drawn over its scene, both worked out from what the renderer
// drew (Facts). A picture without 3D gets a flat depth of 0.
//
// Threads: the functions here run on the owned host frame thread, which runs
// the guest, the mod hooks and the present. Only Process() may run on another
// one. Until it is done the frame thread calls nothing but Active(), FrameHook()
// and, after NextBuffers(), the three that give a buffer.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>

struct RrmxContext;

namespace PspllrRemix {
inline constexpr const char *PluginId = "pspllr.visual_remix";

// The live remix context, or null. Read it only through Active().
extern std::atomic<RrmxContext *> context;

// Runs work(from, to) over all rows, in any order and on any threads, and
// returns when all are done. Null: here, in one go. The host sets it.
using Rows = void (*)(const std::function<void(int, int)> &work, int height);
extern Rows rows;

// The whole cost of the present-time hook while no remix is enabled.
inline bool Active() {
  return context.load(std::memory_order_acquire) != nullptr;
}

// Body of the trusted hook. Called once per guest frame, before that frame is
// presented, while the package's plan is applied. The first call creates the
// remix from packageRoot and fails closed with one log line; a failure or a
// GPU device loss is final for the process. networkActive keeps a remix from
// being created while the guest uses networking.
void FrameHook(const char *gameId, const char *displayName,
               const char *packageRoot, bool networkActive);

// Before every picture that is remixed or shown remixed, the title's own and
// those in between alike, only when Active(). planApplied is the plan's own
// state at this moment: false drops the remix. False means this picture stays
// the stock one: the plan is gone or the guest uses networking.
bool WantsPicture(bool planApplied, bool networkActive);

// How the depth buffer's values follow from the distance to the camera: the
// projection's third row and fourth row entries for z, and the console's
// viewport, in depth units of 0..65535.
struct DepthMap {
  float zz = 0, zw = 0, wz = 0;  // clip z = zz * z + zw, clip w = wz * z
  float scale = 0, center = 0;   // depth = clip z / clip w * scale + center
  bool operator==(const DepthMap &o) const {
    return zz == o.zz && zw == o.zw && wz == o.wz && scale == o.scale &&
           center == o.center;
  }
};
// 0 at the near plane, 1 at the far plane and beyond, even steps of distance
// in between. Without a far plane 256 times the near one stands for it. value
// is what the depth buffer holds, 0..1. Works with either direction of the
// depth buffer.
float Distance(const DepthMap &map, float value);

// What the renderer knows about one picture.
struct Facts {
  enum Kind {
    Title,   // The title's own.
    Redrawn, // In between, drawn again: it has facts of its own.
    Worked,  // In between, worked out from finished pictures: 2D as in the
             // title's newest, depth of the nearer of its last two.
  } kind = Title;
  float phase = 1.0f;              // Worked: 0 the older, 1 the newest.
  const float *depth = nullptr;    // width * height, null for no 3D or none known.
  DepthMap map;
  const uint32_t *scene = nullptr; // The picture before its 2D, R8G8B8A8.
  // Flat fades over the scene since: picture = scene * left + color.
  float color[3] = {0, 0, 0}, left = 1.0f, slack = 0.002f;
};

// width*height scratch pictures for the readbacks. Null when inactive, out of
// memory or out of range.
uint32_t *WindowBuffer(int width, int height);
uint32_t *SceneBuffer(int width, int height);
float *DepthBuffer(int width, int height);
// From now on those three give other memory than before, in turns of two: a
// picture can be read back while Process() still works on the one before.
void NextBuffers();

// Process one finished picture. Input and output are R8G8B8A8 bytes (the
// runtime's own texture format), top row first; the input is never modified.
// Returns the remixed picture with its size and a stride of exactly *outWidth
// pixels, or null when inactive or when the core produced nothing, so the
// stock picture is presented. The pointer stays valid until the next call or
// Shutdown().
const uint32_t *Process(const uint32_t *rgba, size_t stridePixels, int width,
                        int height, const Facts &facts, int *outWidth,
                        int *outHeight);

// Build version text. With no core linked this returns base itself (the same
// pointer, null included) and leaves out untouched.
const char *FormatBuildVersion(const char *base, char *out, size_t cap);

// Destroys the remix context first, then releases every host buffer.
void Shutdown();
} // namespace PspllrRemix
