// SPDX-License-Identifier: GPL-3.0-only
// Runtime side of the optional Visual Remix adapter (Core/PspllrRemix.h).
// Compiled only when the build sets PSPLLR_ENABLE_VISUAL_REMIX.
#pragma once

namespace Draw {
class DrawContext;
class Framebuffer;
class Texture;
} // namespace Draw
struct VirtualFramebuffer;
namespace PspllrFrameMotion {
struct Batch;
}

namespace PspllrRemixHost {
// The trusted mod hook "pspllr.visual_remix", registered by
// PspllrModPlan::Configure. Runs on the host frame thread once per guest
// frame while the plan that names it is applied.
void Hook();

// Everything below is called only when PspllrRemix::Active(). Nothing the
// guest can observe is changed.

// A batch of the title's that is about to be drawn, with the number of its
// vertices. Notes which image holds a 3D scene and what its depth means, and
// keeps the scene with its depth where the title's 2D begins.
void Notice(const PspllrFrameMotion::Batch &batch, int vertices);

// Around drawing one of the title's pictures again for frame interpolation:
// what is noticed meanwhile belongs to that picture.
void BeginRedraw();
void EndRedraw();

// A remixed picture. The holder owns one reference to the texture.
struct Picture {
  Draw::Texture *texture = nullptr;
  int width = 0, height = 0;
};

// Whether a picture that was remixed may be shown so: false once its plan is
// gone or the guest uses networking.
bool Allowed();

// Whether pictures are remixed beside the title and shown one later, because
// making it wait for them would slow it down. There is no time then for
// pictures in between.
bool Beside();

// The title's own picture ahead of its time, for Take(). The part on the
// screen begins at offsetX, offsetY of the image, in the console's pixels.
void Prepare(Draw::DrawContext *draw, const VirtualFramebuffer *image, int offsetX,
             int offsetY);
// The same picture where it is shown or held: the prepared one, or made now.
// No texture when it stays the stock one.
Picture Take(Draw::DrawContext *draw, const VirtualFramebuffer *image, int offsetX,
             int offsetY);

// A picture in between. drawnAgain: one that was drawn between BeginRedraw()
// and EndRedraw() in the place of the image shown. Otherwise it was worked out
// from finished pictures, at phase between the title's last two.
Picture Between(Draw::DrawContext *draw, Draw::Framebuffer *made,
                const VirtualFramebuffer *shown, int width, int height,
                bool drawnAgain, float phase);

// Renderer teardown: destroys the remix, then releases the adapter's buffers.
void Shutdown();
} // namespace PspllrRemixHost
