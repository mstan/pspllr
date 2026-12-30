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
// the picture size and an empty draw list). No draw list, depth or matrix is
// submitted: the runtime has no read-only place that describes them correctly
// for the displayed picture.
//
// Threads: every function here runs on the owned host frame thread, which
// runs the guest, the mod hooks and the present.
#pragma once
#include <cstddef>
#include <cstdint>

struct RrmxContext;

namespace PspllrRemix {
inline constexpr const char *PluginId = "pspllr.visual_remix";

// The live remix context, or null. Read it only through Active().
extern RrmxContext *context;

// The whole cost of the present-time hook while no remix is enabled.
inline bool Active() { return context != nullptr; }

// Body of the trusted hook. Called once per guest frame, before that frame is
// presented, while the package's plan is applied. The first call creates the
// remix from packageRoot and fails closed with one log line; a failure or a
// GPU device loss is final for the process. networkActive keeps a remix from
// being created while the guest uses networking.
void FrameHook(const char *gameId, const char *displayName,
               const char *packageRoot, bool networkActive);

// Once per presented frame, only when Active(). False means this frame keeps
// the stock picture: the guest uses networking, or the hook did not run for
// this frame (its plan is no longer applied), which also drops the remix.
bool WantsFrame(bool networkActive);

// A width*height scratch picture for the framebuffer readback. Null when
// inactive, out of memory or out of range.
uint32_t *WindowBuffer(int width, int height);

// Process one finished picture. Input and output are R8G8B8A8 bytes (the
// runtime's own texture format), top row first; the input is never modified.
// Returns the remixed picture with its size and a stride of exactly *outWidth
// pixels, or null when inactive or when the core produced nothing, so the
// stock picture is presented. The pointer stays valid until the next call or
// Shutdown().
const uint32_t *Process(const uint32_t *rgba, size_t stridePixels, int width,
                        int height, int *outWidth, int *outHeight);

// Build version text. With no core linked this returns base itself (the same
// pointer, null included) and leaves out untouched.
const char *FormatBuildVersion(const char *base, char *out, size_t cap);

// Destroys the remix context first, then releases every host buffer.
void Shutdown();
} // namespace PspllrRemix
