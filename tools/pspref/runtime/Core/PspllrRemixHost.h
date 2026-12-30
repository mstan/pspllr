// SPDX-License-Identifier: GPL-3.0-only
// Runtime side of the optional Visual Remix adapter (Core/PspllrRemix.h).
// Compiled only when the build sets PSPLLR_ENABLE_VISUAL_REMIX.
#pragma once

namespace Draw {
class DrawContext;
class Framebuffer;
class Texture;
} // namespace Draw

namespace PspllrRemixHost {
// The trusted mod hook "pspllr.visual_remix", registered by
// PspllrModPlan::Configure. Runs on the host frame thread once per guest
// frame while the plan that names it is applied.
void Hook();

// Present time, only when PspllrRemix::Active(). Reads the displayed part of
// the finished framebuffer back, hands it to the adapter and returns a new
// texture holding the remixed picture with its size, or null when this frame
// keeps the stock picture. The caller owns one reference. Nothing the guest
// can observe is changed.
Draw::Texture *Source(Draw::DrawContext *draw, Draw::Framebuffer *framebuffer,
                      int x, int y, int width, int height, int *outWidth,
                      int *outHeight);

// Renderer teardown: destroys the remix, then releases the adapter's buffers.
void Shutdown();
} // namespace PspllrRemixHost
