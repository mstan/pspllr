// SPDX-License-Identifier: GPL-3.0-only
// Runtime side of the optional Visual Remix adapter: the trusted mod hook,
// what the renderer knows about a picture, and the readback and upload around
// the remix. See docs/VISUAL_REMIX.md.
#include "Core/PspllrRemixHost.h"

#include <algorithm>
#include <future>
#include <utility>
#include <vector>

#include "Common/GPU/thin3d.h"
#include "Common/Thread/ParallelLoop.h"
#include "Common/TimeUtil.h"
#include "Core/CoreTiming.h"
#include "Core/HLE/sceNet.h"
#include "Core/HLE/sceNetAdhoc.h"
#include "Core/HLE/sceNetAdhocMatching.h"
#include "Core/HLE/sceNetInet.h"
#include "Core/MIPS/MIPS.h"
#include "Core/PspllrModPlan.h"
#include "Core/PspllrMods.h"
#include "Core/PspllrRemix.h"
#include "GPU/Common/FramebufferManagerCommon.h"
#include "GPU/Common/PspllrFrameMotion.h"
#include "GPU/GPU.h"
#include "GPU/GPUCommon.h"
#include "GPU/GPUState.h"

namespace PspllrRemixHost {
namespace {
// Read-only: true from the moment the guest initializes any network library
// until it shuts them all down. A remix is never shown in that time.
bool NetworkActive() {
  return g_netInited || g_netApctlInited || netInetInited || netAdhocInited ||
         netAdhocctlInited || netAdhocMatchingInited;
}

// What one of the title's images holds.
struct Target {
  uint32_t address = 0;
  uint64_t used = 0;
  PspllrFrameMotion::Composition drawn;
  bool shown = false;     // The next draw begins another picture.
  bool own = false;       // It has 3D of its own: its depth is that of the scene.
  bool carried = false;   // The scene was drawn back from another image, and
                          // `scene` has the depth of that.
  struct Weight {
    PspllrRemix::DepthMap map;
    int64_t vertices;
  };
  std::vector<Weight> maps; // By how much of the scene was drawn with it.
  // The scene before its 2D with its depth, of the image's whole size.
  Draw::Framebuffer *scene = nullptr;
  int width = 0, height = 0;
};
// The title's images, and those that take their place in a picture that is
// drawn again.
Target targets[2][4];
int redrawing = 0;
uint64_t uses = 0;

Picture prepared;
const Draw::Framebuffer *preparedFrom = nullptr;
int preparedX = 0, preparedY = 0;
uint64_t preparedAt = 0;

FramebufferManagerCommon *Manager() {
  return gpu ? gpu->GetFramebufferManagerCommon() : nullptr;
}

Target *Find(int set, uint32_t address, bool add) {
  Target *oldest = &targets[set][0];
  for (Target &t : targets[set]) {
    if (t.address == address && t.used) {
      t.used = ++uses;
      return &t;
    }
    if (t.used < oldest->used)
      oldest = &t;
  }
  if (!add)
    return nullptr;
  oldest->address = address;
  oldest->used = ++uses;
  oldest->shown = true;
  return oldest;
}

void Fresh(Target &t) {
  t.drawn.Fresh();
  t.shown = t.own = t.carried = false;
  t.maps.clear();
}

const PspllrRemix::DepthMap *Map(const Target &t) {
  const auto most = std::max_element(
      t.maps.begin(), t.maps.end(),
      [](const auto &a, const auto &b) { return a.vertices < b.vertices; });
  return most == t.maps.end() ? nullptr : &most->map;
}

bool Room(Draw::DrawContext *draw, Target &t, const VirtualFramebuffer &image) {
  if (t.scene && t.width == image.renderWidth && t.height == image.renderHeight)
    return true;
  if (t.scene)
    t.scene->Release();
  t.width = image.renderWidth;
  t.height = image.renderHeight;
  t.scene = draw->CreateFramebuffer(
      {t.width, t.height, 1, 1, 0, true, "PSPLLR remix scene"});
  return t.scene != nullptr;
}

void CopyDepth(Draw::DrawContext *draw, Draw::Framebuffer *from,
               Draw::Framebuffer *to, int width, int height) {
  const Draw::DeviceCaps &caps = draw->GetDeviceCaps();
  if (!caps.framebufferSeparateDepthCopySupported &&
      caps.framebufferDepthBlitSupported)
    draw->BlitFramebuffer(from, 0, 0, width, height, to, 0, 0, width, height,
                          Draw::Aspect::DEPTH_BIT, Draw::FB_BLIT_NEAREST,
                          "PSPLLR remix scene");
  else
    draw->CopyFramebufferImage(from, 0, 0, 0, 0, to, 0, 0, 0, 0, width, height,
                               1, Draw::Aspect::DEPTH_BIT, "PSPLLR remix scene");
}

// The part of an image that is on the screen, in its own pixels.
struct Part {
  int x, y, width, height;
};
Part Visible(const VirtualFramebuffer &image, int offsetX, int offsetY) {
  const auto across = [&](int v) { return v * image.renderWidth / image.width; };
  const auto down = [&](int v) { return v * image.renderHeight / image.height; };
  return {across(offsetX), down(offsetY), across(480), down(272)};
}

bool Read(Draw::DrawContext *draw, Draw::Framebuffer *from, Draw::Aspect aspect,
          const Part &part, void *to) {
  return to && draw->CopyFramebufferToMemory(
                   from, aspect, part.x, part.y, part.width, part.height,
                   aspect == Draw::Aspect::DEPTH_BIT
                       ? Draw::DataFormat::D32F
                       : Draw::DataFormat::R8G8B8A8_UNORM,
                   to, part.width, Draw::ReadbackMode::BLOCK, "PSPLLR remix");
}

// A picture as it was read back.
struct Shot {
  const uint32_t *window = nullptr;
  int width = 0, height = 0;
  PspllrRemix::Facts facts;
};
// And remixed, until the next one is.
struct Pixels {
  const uint32_t *pixels = nullptr;
  int width = 0, height = 0;
  double took = 0;
};

bool Gather(Draw::DrawContext *draw, Draw::Framebuffer *finished, const Part &part,
            const Target *known, PspllrRemix::Facts facts, Shot *shot) {
  int bufferWidth = 0, bufferHeight = 0;
  draw->GetFramebufferDimensions(finished, &bufferWidth, &bufferHeight);
  if (part.x < 0 || part.y < 0 || part.width <= 0 || part.height <= 0 ||
      part.x + part.width > bufferWidth || part.y + part.height > bufferHeight)
    return false;
  uint32_t *window = PspllrRemix::WindowBuffer(part.width, part.height);
  if (!Read(draw, finished, Draw::Aspect::COLOR_BIT, part, window))
    return false;
  // An image that is multisampled gives no depth back.
  if (known && known->drawn.Scene() && finished->MultiSampleLevel() == 0) {
    const bool split = known->drawn.Split() && known->scene &&
                       known->width == bufferWidth && known->height == bufferHeight;
    if (split) {
      uint32_t *scene = PspllrRemix::SceneBuffer(part.width, part.height);
      if (Read(draw, known->scene, Draw::Aspect::COLOR_BIT, part, scene))
        facts.scene = scene;
      const auto &veil = known->drawn.Veil();
      std::copy(veil.color, veil.color + 3, facts.color);
      facts.left = veil.left;
      facts.slack = veil.slack;
    }
    // The 2D may have changed the depth since the scene was kept.
    Draw::Framebuffer *deep = known->carried || split ? known->scene
                              : known->own            ? finished
                                                      : nullptr;
    const PspllrRemix::DepthMap *map = Map(*known);
    if (deep && map && deep->HasDepthStencil()) {
      float *depth = PspllrRemix::DepthBuffer(part.width, part.height);
      if (Read(draw, deep, Draw::Aspect::DEPTH_BIT, part, depth)) {
        facts.depth = depth;
        facts.map = *map;
      }
    }
  }
  *shot = {window, part.width, part.height, facts};
  return true;
}

Pixels Remix(const Shot &shot) {
  const double begin = time_now_d();
  Pixels out;
  out.pixels = PspllrRemix::Process(shot.window, (size_t)shot.width, shot.width,
                                    shot.height, shot.facts, &out.width, &out.height);
  out.took = time_now_d() - begin;
  return out;
}

Picture Upload(Draw::DrawContext *draw, const Pixels &from) {
  if (!from.pixels)
    return {};
  Picture made;
  made.width = from.width;
  made.height = from.height;
  // A fresh texture per remixed picture: the previous one may still be in use
  // by the frame being presented, and the presenter keeps its own reference.
  Draw::TextureDesc desc{Draw::TextureType::LINEAR2D,
                         Draw::DataFormat::R8G8B8A8_UNORM,
                         made.width,
                         made.height,
                         1,
                         1,
                         false,
                         Draw::TextureSwizzle::DEFAULT,
                         "PSPLLR remix",
                         {(const uint8_t *)from.pixels},
                         nullptr};
  made.texture = draw->CreateTexture(desc);
  return made.texture ? made : Picture{};
}

Picture Make(Draw::DrawContext *draw, Draw::Framebuffer *finished,
             const Part &part, const Target *known, const PspllrRemix::Facts &facts) {
  Shot shot;
  return Gather(draw, finished, part, known, facts, &shot) ? Upload(draw, Remix(shot))
                                                           : Picture{};
}

// Large pictures can take longer than a title that goes on after every one can
// wait. Then they are remixed on a thread of their own while it runs, and each
// is shown where the next would have been.
struct {
  bool on = false;
  int width = 0, height = 0; // Another size may be quick enough again.
  int slow = 0;              // Pictures that took too long, less those that did not.
  int quick = 0;             // While on: those that could be waited for, less the others.
  double took = 0;           // By the last one, on its thread.
  uint64_t ticks = 0;        // Of the title's time, when the last one was made.
  std::future<Pixels> work;
  Picture first;             // The last one that was waited for, shown once more.
} beside;
constexpr int SlowEnough = 30;
constexpr double Share = 0.6; // Of the time from one picture to the next.
// Back again when that was only the host being busy. Each change is a hitch.
constexpr int QuickEnough = 600;
constexpr double QuickShare = 0.5;

// The end of the work that goes on, if any.
Picture Finish(Draw::DrawContext *draw) {
  if (beside.work.valid()) {
    const Pixels done = beside.work.get();
    beside.took = done.took;
    return Upload(draw, done);
  }
  return std::exchange(beside.first, {});
}

void StopBeside() {
  if (beside.work.valid())
    beside.work.get();
  if (beside.first.texture)
    beside.first.texture->Release();
  beside = {};
}

void DropPrepared() {
  if (prepared.texture)
    prepared.texture->Release();
  prepared = {};
  preparedFrom = nullptr;
}

void DropScenes() {
  for (auto &set : targets)
    for (Target &t : set) {
      if (t.scene)
        t.scene->Release();
      t = {};
    }
}

Picture Title(Draw::DrawContext *draw, const VirtualFramebuffer *image, int offsetX,
              int offsetY) {
  if (!Allowed())
    return {};
  Target *known = Find(0, image->fb_address, false);
  const Part part = Visible(*image, offsetX, offsetY);
  if (beside.width != part.width || beside.height != part.height ||
      beside.quick >= QuickEnough) {
    StopBeside();
    beside.width = part.width;
    beside.height = part.height;
  }
  const uint64_t ticks = CoreTiming::GetTicks(currentMIPS);
  const double begin = time_now_d(), ran = cyclesToUs(ticks - beside.ticks) / 1e6;
  const bool first = !beside.ticks || ticks <= beside.ticks;
  beside.ticks = ticks;
  // Drawn into since it was last shown, or shown once more: the same facts.
  Picture made;
  if (beside.on) {
    // Read back first: that needs no more than the title's renderer.
    Shot shot;
    PspllrRemix::NextBuffers();
    const bool good = Gather(draw, image->fbo, part, known, {}, &shot);
    const double read = time_now_d() - begin;
    made = Finish(draw);
    const bool quick = !first && read + beside.took < ran * QuickShare;
    beside.quick = std::max(beside.quick + (quick ? 1 : -1), 0);
    if (good && PspllrRemix::Active())
      beside.work = std::async(std::launch::async, Remix, shot);
  } else {
    made = Make(draw, image->fbo, part, known, {});
    const bool slow = !first && time_now_d() - begin > ran * Share;
    beside.slow = std::max(beside.slow + (slow ? 1 : -1), 0);
    if (beside.slow >= SlowEnough && made.texture) {
      beside.on = true;
      beside.first = made;
      made.texture->AddRef();
    }
  }
  if (known)
    known->shown = true;
  return made;
}
} // namespace

void Hook() {
  PspllrRemix::rows = [](const std::function<void(int, int)> &work, int height) {
    ParallelRangeLoop(&g_threadManager, work, 0, height, 64, 0);
  };
  const std::string &root =
      PspllrModPlan::HookPackageRoot(PspllrRemix::PluginId);
  PspllrRemix::FrameHook(PspllrMods::Target, PspllrMods::Target, root.c_str(),
                         NetworkActive());
}

bool Allowed() {
  const bool planned = !PspllrModPlan::HookPackageRoot(PspllrRemix::PluginId).empty();
  const bool network = NetworkActive();
  if (!planned || network || !PspllrRemix::Active())
    StopBeside();
  const bool wanted = PspllrRemix::WantsPicture(planned, network);
  if (!PspllrRemix::Active()) {
    DropPrepared();
    DropScenes();
  }
  return wanted;
}

bool Beside() { return beside.on; }

void Notice(const PspllrFrameMotion::Batch &batch, int vertices) {
  FramebufferManagerCommon *manager = Manager();
  VirtualFramebuffer *image = manager ? manager->GetCurrentRenderVFB() : nullptr;
  if (!image || !image->fbo || image->bufferWidth < 480 ||
      image->bufferHeight < 272)
    return;
  Target &t = *Find(redrawing, image->fb_address, true);
  if (t.shown)
    Fresh(t);
  using PspllrFrameMotion::Source;
  Source source = Source::Other;
  const VirtualFramebuffer *from = nullptr;
  const Target *other = nullptr;
  if (batch.covers && batch.texture &&
      (from = manager->GetVFBAt(batch.texture)) != nullptr) {
    if (from->fb_address == image->fb_address)
      source = Source::Itself;
    else if ((other = Find(redrawing, from->fb_address, false)) != nullptr &&
             other->drawn.Scene())
      source = Source::Scene;
  }
  if (batch.perspective) {
    if (!t.own) {
      t.own = true;
      t.carried = false;
      t.maps.clear();
    }
    if (gstate.isDepthTestEnabled() && gstate.isDepthWriteEnabled()) {
      const PspllrRemix::DepthMap map{
          gstate.projMatrix[10], gstate.projMatrix[14], gstate.projMatrix[11],
          gstate.getViewportZScale(), gstate.getViewportZCenter()};
      const auto same = std::find_if(t.maps.begin(), t.maps.end(),
                                     [&](const auto &m) { return m.map == map; });
      if (same != t.maps.end())
        same->vertices += vertices;
      else if (t.maps.size() < 32)
        t.maps.push_back({map, vertices});
    }
  }
  Draw::DrawContext *draw = gpu->GetDrawContext();
  // Over the whole picture and opaque: what was there before is gone.
  if (batch.clears || (batch.covers && batch.opaque && source != Source::Itself))
    Fresh(t);
  const bool begins = t.drawn.Notice(batch, source);
  // A scene that is drawn back whole brings its depth along.
  const bool carries = source == Source::Scene && !t.own && !t.carried &&
                       (other->own || other->carried) &&
                       from->renderWidth == image->renderWidth &&
                       from->renderHeight == image->renderHeight;
  if (!begins && !carries)
    return;
  if (image->fbo->MultiSampleLevel() > 0 || (carries && from->fbo && from->fbo->MultiSampleLevel() > 0) ||
      !Room(draw, t, *image)) {
    if (begins)
      t.drawn.Lost();
    return;
  }
  // In the middle of a flush, which needs the renderer's state at once
  // (docs/FRAME-MOTION.md, Disturbed).
  const PspllrFrameMotion::Watch watch(PspllrFrameMotion::PlaceSceneCopy);
  const uint64_t before = gstate_c.dirty;
  if (carries) {
    Draw::Framebuffer *deep = other->carried ? other->scene
                              : other->drawn.Split() ? other->scene
                                                     : from->fbo;
    if (deep && deep->HasDepthStencil()) {
      CopyDepth(draw, deep, t.scene, t.width, t.height);
      t.carried = true;
      t.maps = other->maps;
    }
  }
  if (begins) {
    draw->CopyFramebufferImage(image->fbo, 0, 0, 0, 0, t.scene, 0, 0, 0, 0,
                               t.width, t.height, 1, Draw::Aspect::COLOR_BIT,
                               "PSPLLR remix scene");
    if (t.own && image->fbo->HasDepthStencil())
      CopyDepth(draw, image->fbo, t.scene, t.width, t.height);
  }
  manager->RebindFramebuffer("after PSPLLR remix scene");
  PspllrFrameMotion::Disturbed(before & ~PspllrFrameMotion::lent);
  PspllrFrameMotion::Lend();
}

void BeginRedraw() {
  redrawing = 1;
  for (Target &t : targets[1])
    t.shown = true;
}
void EndRedraw() { redrawing = 0; }

void Prepare(Draw::DrawContext *draw, const VirtualFramebuffer *image, int offsetX,
             int offsetY) {
  DropPrepared();
  if (!draw || !image || !image->fbo)
    return;
  prepared = Title(draw, image, offsetX, offsetY);
  preparedFrom = image->fbo;
  preparedX = offsetX;
  preparedY = offsetY;
  preparedAt = CoreTiming::GetTicks(currentMIPS);
}

Picture Take(Draw::DrawContext *draw, const VirtualFramebuffer *image, int offsetX,
             int offsetY) {
  if (!draw || !image || !image->fbo)
    return {};
  // The title has not run since, so it is the same picture.
  const bool same = preparedFrom == image->fbo && preparedX == offsetX &&
                    preparedY == offsetY &&
                    preparedAt == CoreTiming::GetTicks(currentMIPS);
  if (!same) {
    DropPrepared();
    return Title(draw, image, offsetX, offsetY);
  }
  const Picture made = prepared;
  prepared = {};
  preparedFrom = nullptr;
  return made;
}

Picture Between(Draw::DrawContext *draw, Draw::Framebuffer *made,
                const VirtualFramebuffer *shown, int width, int height,
                bool drawnAgain, float phase) {
  if (!draw || !made || !shown || !Allowed() || beside.on)
    return {};
  PspllrRemix::Facts facts;
  facts.kind = drawnAgain ? PspllrRemix::Facts::Redrawn
                          : PspllrRemix::Facts::Worked;
  facts.phase = phase;
  return Make(draw, made, {0, 0, width, height},
              drawnAgain ? Find(1, shown->fb_address, false) : nullptr, facts);
}

void Shutdown() {
  StopBeside();
  DropPrepared();
  PspllrRemix::Shutdown();
  DropScenes();
}
} // namespace PspllrRemixHost
