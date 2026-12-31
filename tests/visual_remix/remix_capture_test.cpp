// SPDX-License-Identifier: GPL-3.0-only
// Visual Remix adapter (Core/PspllrRemix.cpp) against a recording core that
// is defined here, so the test sees exactly what the adapter submits.
#include "Core/PspllrRemix.h"

#include "recomp_remix_api.h"
#include "remix_test_support.h"

#include <cstring>
#include <thread>

using namespace remix_test;

// ---- The recording core -----------------------------------------------------
struct RrmxContext {
  int unused;
};
namespace {
struct Spy {
  int creates = 0, destroys = 0, frames = 0, meta = 0, layers = 0, sprites = 0,
      liveContexts = 0;
  RrmxCreateDesc desc{};
  std::string engine, platform, game, display, root, entry;
  RrmxFrame3D lastMeta{};
  std::vector<float> depth;    // Copies: the pointers are only lent.
  std::vector<uint32_t> mask;
  bool metaBeforeFrame = false;
  std::vector<uint32_t> seen;
  size_t seenStride = 0;
  int seenWidth = 0, seenHeight = 0;
  uint32_t *borrowed = nullptr;
  // Behavior for the next calls.
  RrmxStatus createStatus = RRMX_STATUS_OK;
  const char *createError = "";
  bool frameResult = true;
  const char *backend = "spy";
  enum { InPlace, Larger, BadOutput } output = InPlace;
  std::vector<uint32_t> out;
  int outWidth = 0, outHeight = 0;
} spy;
RrmxContext theContext;
} // namespace

extern "C" {
uint32_t rrmx_api_version(void) { return RECOMP_REMIX_API_VERSION; }
void rrmx_api_get_build_info(RrmxBuildInfo *out) {
  std::memset(out, 0, sizeof(*out));
  out->api_version = RECOMP_REMIX_API_VERSION;
  out->core_present = true;
  out->platform_supported = true;
  out->core_version = "spy";
  out->version_tag = "spy-core-9";
  out->default_backend = "spy";
}
bool rrmx_api_core_present(void) { return true; }
bool rrmx_api_platform_supported(char *, size_t) { return true; }
RrmxStatus rrmx_api_create(const RrmxCreateDesc *desc, RrmxContext **out,
                           char *err, size_t cap) {
  ++spy.creates;
  spy.desc = *desc;
  spy.engine = desc->engine ? desc->engine : "";
  spy.platform = desc->platform ? desc->platform : "";
  spy.game = desc->game_id ? desc->game_id : "";
  spy.display = desc->display_name ? desc->display_name : "";
  spy.root = desc->package_root ? desc->package_root : "";
  spy.entry = desc->entry_file ? desc->entry_file : "";
  *out = nullptr;
  if (spy.createStatus != RRMX_STATUS_OK) {
    std::snprintf(err, cap, "%s", spy.createError);
    return spy.createStatus;
  }
  ++spy.liveContexts;
  *out = &theContext;
  return RRMX_STATUS_OK;
}
void rrmx_api_destroy(RrmxContext *ctx) {
  CHECK(ctx == &theContext);
  ++spy.destroys;
  --spy.liveContexts;
  // A core may still use the frame it was last given while it shuts down.
  if (spy.borrowed)
    spy.borrowed[0] ^= 1u;
  spy.borrowed = nullptr;
}
void rrmx_api_submit_layers_2d(RrmxContext *, const RrmxLayer2D *, size_t) {
  ++spy.layers;
}
void rrmx_api_submit_sprites_2d(RrmxContext *, const RrmxSprite2D *, size_t) {
  ++spy.sprites;
}
void rrmx_api_submit_frame_3d(RrmxContext *ctx, const RrmxFrame3D *frame) {
  CHECK(ctx == &theContext);
  ++spy.meta;
  spy.lastMeta = *frame;
  spy.depth.clear();
  spy.mask.clear();
  for (int y = 0; frame->depth_01 && y < frame->height; ++y)
    for (int x = 0; x < frame->width; ++x)
      spy.depth.push_back(
          frame->depth_01[(size_t)y * frame->depth_stride_floats + x]);
  if (frame->hud_mask_argb)
    spy.mask.assign(frame->hud_mask_argb,
                    frame->hud_mask_argb + (size_t)frame->width * frame->height);
  spy.metaBeforeFrame = true;
}
bool rrmx_api_on_frame_argb(RrmxContext *ctx, uint32_t *pixels, size_t stride,
                            int width, int height) {
  CHECK(ctx == &theContext);
  CHECK(spy.metaBeforeFrame);
  spy.metaBeforeFrame = false;
  ++spy.frames;
  spy.seenStride = stride;
  spy.seenWidth = width;
  spy.seenHeight = height;
  spy.seen.assign(pixels, pixels + stride * (size_t)height);
  spy.borrowed = pixels;
  if (!spy.frameResult)
    return false;
  if (spy.output == Spy::InPlace) {
    for (size_t i = 0; i < stride * (size_t)height; ++i)
      pixels[i] = (pixels[i] & 0xFF000000u) | (~pixels[i] & 0x00FFFFFFu);
  } else if (spy.output == Spy::Larger) {
    spy.outWidth = width * 2;
    spy.outHeight = height * 2;
    spy.out.assign((size_t)spy.outWidth * spy.outHeight, 0);
    for (size_t i = 0; i < spy.out.size(); ++i)
      spy.out[i] = 0x00112233u + (uint32_t)i; // alpha left clear on purpose
  }
  return true;
}
bool rrmx_api_get_output_frame_argb(const RrmxContext *, const uint32_t **pixels,
                                    int *width, int *height, int *scale) {
  if (spy.output == Spy::InPlace)
    return false;
  if (spy.output == Spy::BadOutput) {
    *pixels = spy.out.data();
    *width = RECOMP_REMIX_MAX_OUTPUT_DIM + 1;
    *height = 4;
    return true;
  }
  *pixels = spy.out.data();
  *width = spy.outWidth;
  *height = spy.outHeight;
  if (scale)
    *scale = 2;
  return true;
}
bool rrmx_api_has_active_overrides(const RrmxContext *) { return true; }
const char *rrmx_api_active_backend_name(const RrmxContext *) {
  return spy.backend;
}
const char *rrmx_api_status_message(RrmxStatus) { return "spy status"; }
}

// ---- The tests ----------------------------------------------------------------
namespace {
constexpr char Game[] = "test-title";
constexpr char Root[] = "/packages/test-remix";

// One guest frame as the host runs it: the trusted hook, then the present.
const uint32_t *Frame(const std::vector<uint32_t> &picture, size_t stride,
                      int width, int height, int *outWidth, int *outHeight,
                      bool network = false,
                      const PspllrRemix::Facts &facts = {}) {
  PspllrRemix::FrameHook(Game, "Test Title", Root, network);
  if (!PspllrRemix::Active() || !PspllrRemix::WantsPicture(true, network))
    return nullptr;
  CHECK(PspllrRemix::WindowBuffer(width, height) != nullptr);
  return PspllrRemix::Process(picture.data(), stride, width, height, facts,
                              outWidth, outHeight);
}

void Inactive() {
  const auto picture = Picture(16, 8, 16);
  int w = 9, h = 9;
  CHECK(!PspllrRemix::Active());
  CHECK(!PspllrRemix::WantsPicture(true, false));
  CHECK(!PspllrRemix::WantsPicture(false, false));
  CHECK(PspllrRemix::WindowBuffer(16, 8) == nullptr);
  CHECK(PspllrRemix::SceneBuffer(16, 8) == nullptr);
  CHECK(PspllrRemix::DepthBuffer(16, 8) == nullptr);
  CHECK(PspllrRemix::Process(picture.data(), 16, 16, 8, {}, &w, &h) == nullptr);
  CHECK(w == 9 && h == 9);
  PspllrRemix::Shutdown(); // harmless when idle
  CHECK(spy.creates == 0 && spy.destroys == 0 && spy.frames == 0 &&
        spy.meta == 0);
  CHECK(StderrText().empty());
}

void ActiveFrames() {
  const int W = 480, H = 272;
  const size_t stride = 512;
  const auto picture = Picture(W, H, stride);
  const auto original = picture;
  int w = 0, h = 0;
  const uint32_t *out = Frame(picture, stride, W, H, &w, &h);
  CHECK(spy.creates == 1 && PspllrRemix::Active());
  CHECK(spy.desc.api_version == RECOMP_REMIX_API_VERSION);
  CHECK(spy.desc.mode == RECOMP_REMIX_MODE_3D);
  CHECK(spy.desc.preferred_backend == RRMX_BACKEND_AUTO);
  CHECK(spy.engine == "pspllr" && spy.platform == "psp");
  CHECK(spy.game == Game && spy.display == "Test Title");
  CHECK(spy.root == Root && spy.entry == "remix.json");
  // A picture nothing is known about: the size, an empty draw list, a flat
  // depth of 0 and no 2D.
  CHECK(spy.meta == 1 && spy.frames == 1);
  CHECK(spy.lastMeta.width == W && spy.lastMeta.height == H);
  CHECK(spy.lastMeta.draw_count == 0 && spy.lastMeta.draws == nullptr);
  CHECK(spy.lastMeta.depth_01 && spy.lastMeta.depth_stride_floats == (size_t)W);
  CHECK(spy.depth == std::vector<float>((size_t)W * H, 0.0f));
  CHECK(spy.lastMeta.view_matrix_4x4 == nullptr &&
        spy.lastMeta.proj_matrix_4x4 == nullptr &&
        spy.lastMeta.hud_mask_argb == nullptr);
  CHECK(spy.layers == 0 && spy.sprites == 0);
  // The core saw the picture as opaque ARGB, tightly packed.
  CHECK(spy.seenWidth == W && spy.seenHeight == H && spy.seenStride == (size_t)W);
  bool converted = spy.seen.size() == (size_t)W * H;
  for (int y = 0; converted && y < H; ++y)
    for (int x = 0; x < W; ++x)
      if (spy.seen[(size_t)y * W + x] !=
          ToArgbOpaque(picture[(size_t)y * stride + x]))
        converted = false;
  CHECK(converted);
  // The input picture is never modified, padding included.
  CHECK(picture == original);
  // The core changed its frame in place: same size, back in the runtime's
  // byte order and opaque.
  CHECK(out != nullptr && w == W && h == H);
  bool inPlace = out != nullptr;
  for (int y = 0; inPlace && y < H; ++y)
    for (int x = 0; x < W; ++x) {
      const uint32_t rgba = picture[(size_t)y * stride + x];
      if (out[(size_t)y * W + x] != (0xFF000000u | (~rgba & 0x00FFFFFFu)))
        inPlace = false;
    }
  CHECK(inPlace);
  CHECK(out != picture.data());

  // The hook does not create a second remix.
  Frame(picture, stride, W, H, &w, &h);
  CHECK(spy.creates == 1 && spy.frames == 2 && spy.meta == 2);

  // A larger picture from the core's own buffer.
  spy.output = Spy::Larger;
  out = Frame(picture, stride, W, H, &w, &h);
  CHECK(out != nullptr && w == W * 2 && h == H * 2);
  bool larger = out != nullptr;
  for (size_t i = 0; larger && i < (size_t)w * h; ++i)
    if (out[i] != ToArgbOpaque(spy.out[i]))
      larger = false; // the swap is its own inverse
  CHECK(larger);

  // An out of range output size falls back to the base frame.
  spy.output = Spy::BadOutput;
  out = Frame(picture, stride, W, H, &w, &h);
  CHECK(out != nullptr && w == W && h == H);
  spy.output = Spy::InPlace;

  // Another picture size: its own size and again an empty list.
  const auto small = Picture(64, 32, 64);
  out = Frame(small, 64, 64, 32, &w, &h);
  CHECK(out != nullptr && w == 64 && h == 32);
  CHECK(spy.lastMeta.width == 64 && spy.lastMeta.height == 32);
  CHECK(spy.lastMeta.draw_count == 0 && spy.lastMeta.draws == nullptr);
  CHECK(spy.seenWidth == 64 && spy.seenHeight == 32);
  const auto wide = Picture(960, 544, 960);
  out = Frame(wide, 960, 960, 544, &w, &h);
  CHECK(out != nullptr && w == 960 && h == 544);
  CHECK(spy.lastMeta.width == 960 && spy.lastMeta.height == 544);

  // Bad pictures are refused before the core sees them.
  const int framesBefore = spy.frames;
  PspllrRemix::FrameHook(Game, "Test Title", Root, false);
  CHECK(PspllrRemix::WantsPicture(true, false));
  CHECK(PspllrRemix::Process(nullptr, 64, 64, 32, {}, &w, &h) == nullptr);
  CHECK(PspllrRemix::Process(small.data(), 32, 64, 32, {}, &w, &h) == nullptr);
  CHECK(PspllrRemix::Process(small.data(), 64, 0, 32, {}, &w, &h) == nullptr);
  CHECK(PspllrRemix::Process(small.data(), 64, 64, 32, {}, nullptr, &h) == nullptr);
  CHECK(PspllrRemix::WindowBuffer(RECOMP_REMIX_MAX_OUTPUT_DIM + 1, 4) == nullptr);
  CHECK(spy.frames == framesBefore);

  // The core produced nothing this frame (not a device loss): stock picture,
  // the remix stays, nothing is logged.
  spy.frameResult = false;
  out = Frame(small, 64, 64, 32, &w, &h);
  CHECK(out == nullptr && PspllrRemix::Active() && spy.destroys == 0);
  spy.frameResult = true;
  CHECK(StderrText().empty());
  CHECK(spy.layers == 0 && spy.sprites == 0);
}

bool Near(float a, float b) { return a - b < 0.002f && b - a < 0.002f; }

// The console's perspective projection for these planes, looking along -z, and
// the depth value (0..1) of something at a distance.
PspllrRemix::DepthMap Lens(float near, float far, float scale) {
  return {-(far + near) / (far - near), -2.0f * far * near / (far - near),
          -1.0f, scale, 32767.5f};
}
float Stored(const PspllrRemix::DepthMap &m, float distance) {
  const float z = m.zz * -distance + m.zw, w = m.wz * -distance;
  return (z / w * m.scale + m.center) / 65535.0f;
}

void Distances() {
  // Both directions of the depth buffer, the usual one of the console first.
  for (const float scale : {-32767.5f, 32767.5f}) {
    const auto m = Lens(2.0f, 1002.0f, scale);
    CHECK(Near(PspllrRemix::Distance(m, Stored(m, 2.0f)), 0.0f));
    CHECK(Near(PspllrRemix::Distance(m, Stored(m, 102.0f)), 0.1f));
    CHECK(Near(PspllrRemix::Distance(m, Stored(m, 502.0f)), 0.5f));
    CHECK(Near(PspllrRemix::Distance(m, Stored(m, 1002.0f)), 1.0f));
    // What was never drawn has the far end of the buffer.
    CHECK(PspllrRemix::Distance(m, scale < 0 ? 0.0f : 1.0f) > 0.998f);
  }
  // Only a part of the buffer in use: beyond the far plane is far.
  const PspllrRemix::DepthMap part{-1.002002f, -2.002002f, -1.0f, -20000.0f, 40000.0f};
  CHECK(PspllrRemix::Distance(part, 0.0f) == 1.0f);
  CHECK(PspllrRemix::Distance(part, 1.0f) == 0.0f);
  // No far plane at all, in either direction.
  for (const float scale : {-32767.5f, 32767.5f}) {
    const PspllrRemix::DepthMap open{-1.0f, -2.0f, -1.0f, scale, 32767.5f};
    CHECK(Near(PspllrRemix::Distance(open, Stored(open, 1.0f)), 0.0f));
    CHECK(Near(PspllrRemix::Distance(open, Stored(open, 52.0f)), 0.2f));
    CHECK(Near(PspllrRemix::Distance(open, Stored(open, 256.0f)), 1.0f));
    CHECK(PspllrRemix::Distance(open, Stored(open, 1000.0f)) == 1.0f);
    CHECK(PspllrRemix::Distance(open, scale < 0 ? 0.0f : 1.0f) == 1.0f);
  }
  // Nothing sensible: flat.
  CHECK(PspllrRemix::Distance({}, 0.3f) == 0.0f);
}

// The host's threads: three uneven parts at once.
int split = 0;
void Threads(const std::function<void(int, int)> &work, int height) {
  ++split;
  const int a = height / 5, b = height / 2;
  std::thread first([&] { work(0, a); }), last([&] { work(b, height); });
  work(a, b);
  first.join();
  last.join();
}

void Scenes() {
  using PspllrRemix::Facts;
  const int W = 64, H = 32;
  const size_t N = (size_t)W * H;
  int w = 0, h = 0;
  const auto map = Lens(1.0f, 101.0f, -32767.5f);
  // Two pictures of the title: a wall at 21 and one at 51, with a box of 2D.
  const auto scene = Picture(W, H, W);
  auto picture = scene;
  const auto box = [](size_t i) { return i % W < 9 && i / W < 5; };
  for (size_t i = 0; i < N; ++i)
    if (box(i))
      picture[i] ^= 0x00800000u;
  // Only the alpha byte, the guest's stencil, differs here: no 2D.
  picture[N - 1] ^= 0x55000000u;
  std::vector<float> first(N, Stored(map, 21.0f)), second(N, Stored(map, 51.0f));
  second[7 * W + 3] = Stored(map, 1.0f);
  Facts facts;
  facts.map = map;
  facts.scene = scene.data();
  const auto submits = [&](float depth, bool masked) {
    CHECK(spy.depth.size() == N && spy.mask.size() == (masked ? N : 0));
    CHECK(spy.lastMeta.width == W && spy.lastMeta.height == H);
    if (spy.depth.size() != N)
      return;
    CHECK(Near(spy.depth[0], depth) && Near(spy.depth[N - 1], depth));
    bool right = true;
    for (size_t i = 0; masked && spy.mask.size() == N && i < N; ++i)
      right = right && (spy.mask[i] >> 24 != 0) == box(i);
    CHECK(right);
  };
  facts.depth = first.data();
  CHECK(Frame(picture, W, W, H, &w, &h, false, facts) != nullptr);
  submits(0.2f, true);
  facts.depth = second.data();
  CHECK(Frame(picture, W, W, H, &w, &h, false, facts) != nullptr);
  submits(0.5f, true);
  CHECK(Near(spy.depth[7 * W + 3], 0.0f));

  // In between, worked out from the two: the 2D of the newer one, the depth of
  // the nearer. No hook runs for these, the plan is still applied.
  const auto between = [&](const Facts &f) {
    CHECK(PspllrRemix::WantsPicture(true, false));
    return PspllrRemix::Process(picture.data(), W, W, H, f, &w, &h);
  };
  Facts worked;
  worked.kind = Facts::Worked;
  worked.phase = 0.25f;
  CHECK(between(worked) != nullptr);
  submits(0.2f, true);
  worked.phase = 0.75f;
  CHECK(between(worked) != nullptr);
  submits(0.5f, true);
  // Drawn again: its own, and the title's two stay as they are.
  std::vector<float> third(N, Stored(map, 81.0f));
  Facts again = facts;
  again.kind = Facts::Redrawn;
  again.depth = third.data();
  again.scene = nullptr;
  CHECK(between(again) != nullptr);
  submits(0.8f, false);
  worked.phase = 0.25f;
  CHECK(between(worked) != nullptr);
  submits(0.2f, true);
  worked.phase = 0.75f;
  CHECK(between(worked) != nullptr);
  submits(0.5f, true);
  // Of another size than the title's: nothing is known.
  const auto small = Picture(32, 16, 32);
  CHECK(PspllrRemix::Process(small.data(), 32, 32, 16, worked, &w, &h) != nullptr);
  CHECK(spy.depth == std::vector<float>(32 * 16, 0.0f) && spy.mask.empty());

  // A fade over the scene and its 2D is not 2D.
  Facts faded = facts;
  faded.left = 0.5f;
  faded.color[0] = 0.25f;
  faded.slack = 0.006f;
  auto dark = scene;
  for (size_t i = 0; i < N; ++i) {
    uint32_t out = 0;
    for (int c = 0; c < 3; ++c) {
      const float v = (float)(scene[i] >> (c * 8) & 255u) / 255.0f * 0.5f +
                      (c == 0 ? 0.25f : 0.0f);
      out |= (uint32_t)(v * 255.0f + 0.5f) << (c * 8);
    }
    dark[i] = out ^ (box(i) ? 0x00800000u : 0u);
  }
  CHECK(Frame(dark, W, W, H, &w, &h, false, faded) != nullptr);
  submits(0.5f, true);

  // A menu after it: flat, no 2D marked, nothing left of the scene before.
  CHECK(Frame(picture, W, W, H, &w, &h) != nullptr);
  submits(0.0f, false);
  CHECK(spy.depth == std::vector<float>(N, 0.0f));
  worked.phase = 0.75f;
  CHECK(between(worked) != nullptr);
  submits(0.0f, false);

  // The plan is gone in the middle of a run of pictures in between.
  const int frames = spy.frames;
  CHECK(!PspllrRemix::WantsPicture(false, false));
  CHECK(!PspllrRemix::Active());
  CHECK(PspllrRemix::Process(picture.data(), W, W, H, worked, &w, &h) == nullptr);
  CHECK(spy.frames == frames);
  CHECK(Frame(picture, W, W, H, &w, &h) != nullptr);
  CHECK(StderrText().empty());
}

// A picture is read back while another thread works on the one before.
void Overlapped() {
  const int W = 960, H = 544;
  int w = 0, h = 0;
  const auto picture = Picture(W, H, W);
  CHECK(Frame(picture, W, W, H, &w, &h) != nullptr);
  uint32_t *window = PspllrRemix::WindowBuffer(W, H);
  uint32_t *scene = PspllrRemix::SceneBuffer(W, H);
  float *depth = PspllrRemix::DepthBuffer(W, H);
  CHECK(window && scene && depth);
  for (int round = 0; round < 4; ++round) {
    std::copy(picture.begin(), picture.end(), window);
    std::copy(picture.begin(), picture.end(), scene);
    scene[round] ^= 1u;
    std::fill(depth, depth + (size_t)W * H, 0.5f);
    PspllrRemix::Facts facts;
    facts.scene = scene;
    facts.depth = depth;
    facts.map = {-1.002002f, -2.002002f, -1.0f, 32767.5f, 32767.5f};
    const uint32_t *out = nullptr;
    std::thread beside([&, window, facts] {
      out = PspllrRemix::Process(window, W, W, H, facts, &w, &h);
    });
    PspllrRemix::NextBuffers();
    uint32_t *nextWindow = PspllrRemix::WindowBuffer(W, H);
    uint32_t *nextScene = PspllrRemix::SceneBuffer(W, H);
    float *nextDepth = PspllrRemix::DepthBuffer(W, H);
    CHECK(nextWindow && nextWindow != window);
    CHECK(nextScene && nextScene != scene);
    CHECK(nextDepth && nextDepth != depth);
    std::fill(nextWindow, nextWindow + (size_t)W * H, 0u);
    std::fill(nextScene, nextScene + (size_t)W * H, 0u);
    std::fill(nextDepth, nextDepth + (size_t)W * H, 0.0f);
    beside.join();
    CHECK(out != nullptr && w == W && h == H);
    const uint32_t p = picture[1];
    CHECK(spy.seenWidth == W && spy.seenHeight == H);
    CHECK(spy.seen[1] == (0xFF000000u | (p & 0xFF00u) | (p & 0xFFu) << 16 |
                          (p >> 16 & 0xFFu)));
    CHECK(spy.mask[round] == 0xFFFFFFFFu && spy.mask[4] == 0u);
    CHECK(spy.depth[0] == PspllrRemix::Distance(facts.map, 0.5f));
    window = nextWindow;
    scene = nextScene;
    depth = nextDepth;
  }
  // In turns of two.
  PspllrRemix::NextBuffers();
  PspllrRemix::NextBuffers();
  CHECK(PspllrRemix::WindowBuffer(W, H) == window);
}

void HookLapse() {
  // The plan that names the hook is no longer applied (state load, reboot):
  // the next present drops the remix and shows the stock picture.
  const auto picture = Picture(64, 32, 64);
  int w = 0, h = 0;
  const int destroys = spy.destroys, creates = spy.creates, frames = spy.frames;
  CHECK(PspllrRemix::Active());
  CHECK(!PspllrRemix::WantsPicture(false, false));
  CHECK(!PspllrRemix::Active());
  CHECK(spy.destroys == destroys + 1 && spy.liveContexts == 0);
  CHECK(PspllrRemix::Process(picture.data(), 64, 64, 32, {}, &w, &h) == nullptr);
  CHECK(spy.frames == frames);
  // Applied again: the hook brings it back.
  CHECK(Frame(picture, 64, 64, 32, &w, &h) != nullptr);
  CHECK(spy.creates == creates + 1 && spy.liveContexts == 1);
  CHECK(StderrText().empty());
}

void Network() {
  const auto picture = Picture(64, 32, 64);
  const auto original = picture;
  int w = 0, h = 0;
  const int frames = spy.frames, destroys = spy.destroys;
  for (int i = 0; i < 5; ++i)
    CHECK(Frame(picture, 64, 64, 32, &w, &h, true) == nullptr);
  CHECK(spy.frames == frames && spy.meta == frames);
  CHECK(PspllrRemix::Active() && spy.destroys == destroys);
  CHECK(picture == original);
  std::string log = StderrText();
  CHECK(CountOf(log, "\n") == 1);
  CHECK(CountOf(log, "[pspllr_remix] Visual Remix is off while the game uses "
                     "networking. Running normally.\n") == 1);
  // Networking ended: the remix shows again.
  CHECK(Frame(picture, 64, 64, 32, &w, &h) != nullptr);
  CHECK(spy.frames == frames + 1);
  // No remix is created while the guest uses networking.
  PspllrRemix::Shutdown();
  const int creates = spy.creates;
  for (int i = 0; i < 3; ++i)
    CHECK(Frame(picture, 64, 64, 32, &w, &h, true) == nullptr);
  CHECK(spy.creates == creates && !PspllrRemix::Active());
  CHECK(Frame(picture, 64, 64, 32, &w, &h) != nullptr);
  CHECK(spy.creates == creates + 1);
  log = StderrText();
  CHECK(CountOf(log, "\n") == 2 && CountOf(log, "uses networking") == 2);
}

void DeviceLoss() {
  const auto picture = Picture(64, 32, 64);
  const auto original = picture;
  int w = 0, h = 0;
  const std::string before = StderrText();
  const int destroys = spy.destroys, creates = spy.creates;
  spy.frameResult = false;
  spy.backend = "none";
  CHECK(Frame(picture, 64, 64, 32, &w, &h) == nullptr);
  CHECK(!PspllrRemix::Active());
  CHECK(spy.destroys == destroys + 1 && spy.liveContexts == 0);
  // Play continues: later frames keep the stock picture and nothing is
  // created or logged again.
  spy.frameResult = true;
  spy.backend = "spy";
  const int frames = spy.frames;
  for (int i = 0; i < 4; ++i)
    CHECK(Frame(picture, 64, 64, 32, &w, &h) == nullptr);
  CHECK(spy.creates == creates && spy.frames == frames);
  CHECK(picture == original);
  const std::string log = StderrText().substr(before.size());
  CHECK(log == "[pspllr_remix] Visual Remix disabled after GPU device loss. "
               "Running normally.\n");
}

void FailClosed() {
  const auto picture = Picture(64, 32, 64);
  int w = 0, h = 0;
  PspllrRemix::Shutdown();
  std::string before = StderrText();
  int creates = spy.creates;
  spy.createStatus = RRMX_STATUS_PACKAGE_INVALID;
  spy.createError = "spy says no";
  for (int i = 0; i < 3; ++i)
    CHECK(Frame(picture, 64, 64, 32, &w, &h) == nullptr);
  CHECK(spy.creates == creates + 1 && !PspllrRemix::Active());
  CHECK(StderrText().substr(before.size()) ==
        "[pspllr_remix] package disabled: spy says no\n");

  PspllrRemix::Shutdown();
  before = StderrText();
  creates = spy.creates;
  spy.createStatus = RRMX_STATUS_PLATFORM_UNSUPPORTED;
  spy.createError = "Not here yet.";
  for (int i = 0; i < 3; ++i)
    CHECK(Frame(picture, 64, 64, 32, &w, &h) == nullptr);
  CHECK(spy.creates == creates + 1);
  CHECK(StderrText().substr(before.size()) ==
        "[pspllr_remix] Not here yet. Running normally.\n");
  spy.createStatus = RRMX_STATUS_OK;

  // No package folder reached the hook: nothing is created.
  PspllrRemix::Shutdown();
  before = StderrText();
  creates = spy.creates;
  for (int i = 0; i < 3; ++i) {
    PspllrRemix::FrameHook(Game, "Test Title", "", false);
    PspllrRemix::FrameHook(Game, "Test Title", nullptr, false);
  }
  CHECK(spy.creates == creates && !PspllrRemix::Active());
  CHECK(StderrText().substr(before.size()) ==
        "[pspllr_remix] package disabled: missing remix package root\n");
  PspllrRemix::Shutdown();
}

void ShutdownOrder() {
  // The recording core writes to the frame it borrowed while it is destroyed,
  // so a sanitizer build fails if a buffer went first.
  const auto picture = Picture(64, 32, 64);
  int w = 0, h = 0;
  CHECK(Frame(picture, 64, 64, 32, &w, &h) != nullptr);
  CHECK(spy.borrowed != nullptr);
  const int destroys = spy.destroys;
  PspllrRemix::Shutdown();
  CHECK(spy.destroys == destroys + 1 && spy.liveContexts == 0);
  CHECK(!PspllrRemix::Active());
  CHECK(PspllrRemix::WindowBuffer(64, 32) == nullptr);
  // The display name falls back to the game id.
  PspllrRemix::FrameHook(Game, nullptr, Root, false);
  CHECK(spy.display == Game);
  PspllrRemix::Shutdown();
  CHECK(spy.liveContexts == 0);
}

void Version() {
  char text[64] = "untouched";
  CHECK(std::string(PspllrRemix::FormatBuildVersion("1.2.3", text, sizeof(text))) ==
        "1.2.3+spy-core-9");
  CHECK(std::string(PspllrRemix::FormatBuildVersion(nullptr, text, sizeof(text))) ==
        "dev+spy-core-9");
  const char *base = "1.2.3";
  CHECK(PspllrRemix::FormatBuildVersion(base, nullptr, 0) == base);
}
} // namespace

int main() {
  if (!CaptureStderr("pspllr_visual_remix_capture_stderr.txt"))
    return 2;
  Inactive();
  ActiveFrames();
  Distances();
  Scenes();
  // The same to the last bit when the rows are shared out.
  PspllrRemix::rows = Threads;
  Scenes();
  CHECK(split > 0);
  Overlapped();
  PspllrRemix::rows = nullptr;
  HookLapse();
  Network();
  DeviceLoss();
  FailClosed();
  ShutdownOrder();
  Version();
  return Finish("visual_remix_capture_test");
}
