// SPDX-License-Identifier: GPL-3.0-only
// Runtime side of the optional Visual Remix adapter: the trusted mod hook and
// the present-time readback and upload. See docs/VISUAL_REMIX.md.
#include "Core/PspllrRemixHost.h"

#include "Common/GPU/thin3d.h"
#include "Core/HLE/sceNet.h"
#include "Core/HLE/sceNetAdhoc.h"
#include "Core/HLE/sceNetAdhocMatching.h"
#include "Core/HLE/sceNetInet.h"
#include "Core/PspllrModPlan.h"
#include "Core/PspllrMods.h"
#include "Core/PspllrRemix.h"

namespace PspllrRemixHost {
namespace {
// Read-only: true from the moment the guest initializes any network library
// until it shuts them all down. A remix is never shown in that time.
bool NetworkActive() {
  return g_netInited || g_netApctlInited || netInetInited || netAdhocInited ||
         netAdhocctlInited || netAdhocMatchingInited;
}

} // namespace

void Hook() {
  const std::string &root =
      PspllrModPlan::HookPackageRoot(PspllrRemix::PluginId);
  PspllrRemix::FrameHook(PspllrMods::Target, PspllrMods::Target, root.c_str(),
                         NetworkActive());
}

Draw::Texture *Source(Draw::DrawContext *draw, Draw::Framebuffer *framebuffer,
                      int x, int y, int width, int height, int *outWidth,
                      int *outHeight) {
  if (!PspllrRemix::WantsFrame(NetworkActive()) || !draw || !framebuffer)
    return nullptr;
  int bufferWidth = 0, bufferHeight = 0;
  draw->GetFramebufferDimensions(framebuffer, &bufferWidth, &bufferHeight);
  if (x < 0 || y < 0 || width <= 0 || height <= 0 ||
      x + width > bufferWidth || y + height > bufferHeight)
    return nullptr;
  uint32_t *window = PspllrRemix::WindowBuffer(width, height);
  if (!window ||
      !draw->CopyFramebufferToMemory(framebuffer, Draw::Aspect::COLOR_BIT, x, y,
                                     width, height,
                                     Draw::DataFormat::R8G8B8A8_UNORM, window,
                                     width, Draw::ReadbackMode::BLOCK,
                                     "PSPLLR remix"))
    return nullptr;
  int w = 0, h = 0;
  const uint32_t *pixels =
      PspllrRemix::Process(window, (size_t)width, width, height, &w, &h);
  if (!pixels)
    return nullptr;
  // A fresh texture per remixed frame: the previous one may still be in use
  // by the frame being presented, and the presenter keeps its own reference.
  Draw::TextureDesc desc{Draw::TextureType::LINEAR2D,
                         Draw::DataFormat::R8G8B8A8_UNORM,
                         w,
                         h,
                         1,
                         1,
                         false,
                         Draw::TextureSwizzle::DEFAULT,
                         "PSPLLR remix",
                         {(const uint8_t *)pixels},
                         nullptr};
  Draw::Texture *texture = draw->CreateTexture(desc);
  if (!texture)
    return nullptr;
  *outWidth = w;
  *outHeight = h;
  return texture;
}

void Shutdown() { PspllrRemix::Shutdown(); }
} // namespace PspllrRemixHost
