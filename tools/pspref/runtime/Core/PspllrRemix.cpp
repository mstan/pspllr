// SPDX-License-Identifier: GPL-3.0-only
// Optional Visual Remix presentation adapter. Rules: docs/VISUAL_REMIX.md.
//   - No dlopen / LoadLibrary, no plugin search path, no environment variable.
//   - Activated only by the trusted mod hook "pspllr.visual_remix".
//   - Presentation only. Nothing here reads or writes guest memory, advances a
//     device or is part of a save state.
//   - Never shown while the guest uses networking.
#include "Core/PspllrRemix.h"

#include "recomp_remix_api.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// A mismatched API fails the build instead of misbehaving at run time.
static_assert(RECOMP_REMIX_API_VERSION_MAJOR == 1u &&
                  RECOMP_REMIX_API_VERSION_MINOR == 0u,
              "PspllrRemix is written against recomp-remix-api 1.0");

namespace PspllrRemix {
std::atomic<RrmxContext *> context{nullptr};
Rows rows = nullptr;

namespace {
// A failed creation or a device loss is final: no retry and no second line.
bool spent = false;
bool networkNoticed = false;
// The core may keep frame as its output until the next frame, so every buffer
// is released only after the context is destroyed.
uint32_t *framePixels = nullptr, *outputPixels = nullptr;
size_t frameCap = 0, outputCap = 0;

// What a picture is read back into. The second set stays empty without
// NextBuffers().
struct Readback {
  uint32_t *window = nullptr, *scene = nullptr;
  float *depth = nullptr;
  size_t windowCap = 0, sceneCap = 0, depthCap = 0;
} readbacks[2];
int reading = 0;

// What is submitted with a picture: its depth, and its 2D where it has any.
struct Submitted {
  float *depth = nullptr;
  uint32_t *mask = nullptr;
  size_t depthCap = 0, maskCap = 0;
  int width = 0, height = 0;  // 0 while there is none.
  bool masked = false;
};
// The title's last two pictures, and the one of a picture drawn again.
Submitted titles[2], redrawn;
int newest = 0;

template <class T> T *Grow(T *&buffer, size_t &cap, int width, int height) {
  if (width <= 0 || height <= 0 || width > RECOMP_REMIX_MAX_OUTPUT_DIM ||
      height > RECOMP_REMIX_MAX_OUTPUT_DIM)
    return nullptr;
  const size_t count = (size_t)width * (size_t)height;
  if (count > cap) {
    auto *next = (T *)std::realloc(buffer, count * sizeof(T));
    if (!next)
      return nullptr;
    buffer = next;
    cap = count;
  }
  return buffer;
}

// R8G8B8A8 bytes are 0xAABBGGRR words on the little-endian hosts this runtime
// supports; the core takes 0xAARRGGBB. The swap is its own inverse.
inline uint32_t SwapRedBlue(uint32_t pixel) {
  return (pixel & 0xFF00FF00u) | ((pixel & 0x00FF0000u) >> 16) |
         ((pixel & 0x000000FFu) << 16);
}

// A large picture is many pixels to go through before the core sees it.
template <class T> void EachRow(int height, const T &work) {
  if (rows)
    rows([&](int from, int to) {
      for (int y = from; y < to; ++y)
        work(y);
    }, height);
  else
    for (int y = 0; y < height; ++y)
      work(y);
}

// How far away a value of the depth buffer is, with one division:
// away = over / (add + times * value), and 0..1 between near and far.
struct Line {
  float over = 0, add = 0, times = 0, near = 0, scale = 0;
  bool known = false;  // Otherwise everything is flat.
  explicit Line(const DepthMap &map) {
    // Along the view, in front of the camera: clip w is the distance times |wz|.
    const auto away = [&](double device) {
      const double under = map.zz - device * map.wz;
      return under != 0.0 ? -(double)map.zw * map.wz / under : 0.0;
    };
    if (map.scale == 0.0f || map.zw == 0.0f || map.wz == 0.0f)
      return;
    // Either end of the depth buffer may be the near one.
    double first = away(-1.0), last = away(1.0);
    if (!(first > 0.0) || (last > 0.0 && last < first))
      std::swap(first, last);
    if (!(first > 0.0))
      return;
    // No far plane, or one that the console's 16 bits do not reach. Then it is
    // where they no longer tell two things apart that are as far from each
    // other as the near plane is from the camera: steps grow with the square
    // of the distance, and are that large at 256 times the near plane.
    if (!(last > first) || last > first * 65535.0)
      last = first * 256.0;
    const double step = (double)map.wz / map.scale;
    over = (float)(-(double)map.zw * map.wz);
    add = (float)(map.zz + map.center * step);
    times = (float)(-65535.0 * step);
    near = (float)first;
    scale = (float)(1.0 / (last - first));
    known = true;
  }
  float operator()(float value) const {
    const float at = over / (add + times * value);
    const float even = (at - near) * scale;
    // Behind the camera or without an end: as far as can be.
    return at > 0.0f && even < 1.0f ? (even > 0.0f ? even : 0.0f) : 1.0f;
  }
};

void Drop() {
  if (RrmxContext *old = context.exchange(nullptr))
    rrmx_api_destroy(old);
}

// Where the finished picture is not its scene under the fades, 2D was drawn.
void Mask(const uint32_t *rgba, size_t stride, int width, int height,
          const Facts &facts, uint32_t *mask) {
  const bool plain = facts.left == 1.0f && facts.color[0] == 0.0f &&
                     facts.color[1] == 0.0f && facts.color[2] == 0.0f;
  // The least and the most a value of the scene may have become.
  uint8_t least[3][256], most[3][256];
  for (int c = 0; c < 3 && !plain; ++c)
    for (int v = 0; v < 256; ++v) {
      const float at =
          std::min((float)v / 255.0f * facts.left + facts.color[c], 1.0f);
      least[c][v] = (uint8_t)std::clamp(std::ceil((at - facts.slack) * 255.0f), 0.0f, 255.0f);
      most[c][v] = (uint8_t)std::clamp(std::floor((at + facts.slack) * 255.0f), 0.0f, 255.0f);
    }
  EachRow(height, [&](int y) {
    const uint32_t *now = rgba + (size_t)y * stride;
    const uint32_t *scene = facts.scene + (size_t)y * (size_t)width;
    uint32_t *out = mask + (size_t)y * (size_t)width;
    if (plain) {
      for (int x = 0; x < width; ++x)
        out[x] = ((now[x] ^ scene[x]) & 0x00FFFFFFu) ? 0xFFFFFFFFu : 0u;
      return;
    }
    for (int x = 0; x < width; ++x) {
      bool own = false;
      for (int c = 0; c < 3; ++c) {
        const uint32_t n = now[x] >> (c * 8) & 255u, s = scene[x] >> (c * 8) & 255u;
        own |= n < least[c][s] || n > most[c][s];
      }
      out[x] = own ? 0xFFFFFFFFu : 0u;
    }
  });
}

// False when there is no memory for it.
bool Work(const uint32_t *rgba, size_t stride, int width, int height,
          const Facts &facts, Submitted &out) {
  out.width = out.height = 0;
  if (!Grow(out.depth, out.depthCap, width, height) ||
      (facts.scene && !Grow(out.mask, out.maskCap, width, height)))
    return false;
  const Line line(facts.map);
  EachRow(height, [&](int y) {
    float *to = out.depth + (size_t)y * (size_t)width;
    const float *from = facts.depth ? facts.depth + (size_t)y * (size_t)width : nullptr;
    if (facts.depth && line.known)
      for (int x = 0; x < width; ++x)
        to[x] = line(from[x]);
    else
      std::fill(to, to + width, 0.0f);
  });
  out.masked = facts.scene != nullptr;
  if (out.masked)
    Mask(rgba, stride, width, height, facts, out.mask);
  out.width = width;
  out.height = height;
  return true;
}

void Free(Submitted &s) {
  std::free(s.depth);
  std::free(s.mask);
  s = {};
}

void NoticeNetwork() {
  if (networkNoticed)
    return;
  networkNoticed = true;
  std::fprintf(stderr, "[pspllr_remix] Visual Remix is off while the game "
                       "uses networking. Running normally.\n");
}
} // namespace

void FrameHook(const char *gameId, const char *displayName,
               const char *packageRoot, bool networkActive) {
  if (context || spent)
    return;
  if (networkActive) {
    NoticeNetwork();
    return;
  }
  if (!packageRoot || !packageRoot[0]) {
    spent = true;
    std::fprintf(stderr,
                 "[pspllr_remix] package disabled: missing remix package root\n");
    return;
  }
  RrmxCreateDesc desc{};
  desc.api_version = RECOMP_REMIX_API_VERSION;
  desc.mode = RECOMP_REMIX_MODE_3D;
  desc.preferred_backend = RRMX_BACKEND_AUTO;
  desc.engine = "pspllr";
  desc.platform = "psp";
  desc.game_id = gameId ? gameId : "";
  desc.display_name =
      (displayName && displayName[0]) ? displayName : desc.game_id;
  desc.package_root = packageRoot;
  desc.entry_file = "remix.json";

  char local[256] = "";
  RrmxContext *created = nullptr;
  const RrmxStatus status =
      rrmx_api_create(&desc, &created, local, sizeof(local));
  if (status != RRMX_STATUS_OK || !created) {
    const char *message = local[0] ? local : rrmx_api_status_message(status);
    if (created)
      rrmx_api_destroy(created);
    spent = true;
    if (status == RRMX_STATUS_PLATFORM_UNSUPPORTED ||
        status == RRMX_STATUS_CORE_ABSENT)
      std::fprintf(stderr, "[pspllr_remix] %s Running normally.\n", message);
    else
      std::fprintf(stderr, "[pspllr_remix] package disabled: %s\n", message);
    return;
  }
  context = created;
}

bool WantsPicture(bool planApplied, bool networkActive) {
  if (!context)
    return false;
  if (!planApplied) {
    // The plan that named the hook is no longer applied.
    Drop();
    return false;
  }
  if (networkActive) {
    NoticeNetwork();
    return false;
  }
  return true;
}

uint32_t *WindowBuffer(int width, int height) {
  if (!context)
    return nullptr;
  return Grow(readbacks[reading].window, readbacks[reading].windowCap, width, height);
}

uint32_t *SceneBuffer(int width, int height) {
  if (!context)
    return nullptr;
  return Grow(readbacks[reading].scene, readbacks[reading].sceneCap, width, height);
}

float *DepthBuffer(int width, int height) {
  if (!context)
    return nullptr;
  return Grow(readbacks[reading].depth, readbacks[reading].depthCap, width, height);
}

void NextBuffers() { reading = 1 - reading; }

float Distance(const DepthMap &map, float value) {
  const Line line(map);
  return line.known ? line(value) : 0.0f;
}

const uint32_t *Process(const uint32_t *rgba, size_t stridePixels, int width,
                        int height, const Facts &facts, int *outWidth,
                        int *outHeight) {
  RrmxContext *ctx = context;
  if (!ctx)
    return nullptr;
  if (!rgba || !outWidth || !outHeight || width <= 0 ||
      stridePixels < (size_t)width)
    return nullptr;
  uint32_t *frame = Grow(framePixels, frameCap, width, height);
  if (!frame)
    return nullptr;
  // The finished picture is opaque; a framebuffer readback carries the
  // guest's stencil in its alpha byte.
  EachRow(height, [&](int y) {
    const uint32_t *src = rgba + (size_t)y * stridePixels;
    uint32_t *dst = frame + (size_t)y * (size_t)width;
    for (int x = 0; x < width; ++x)
      dst[x] = SwapRedBlue(src[x]) | 0xFF000000u;
  });
  // The title's own picture stays known for those in between around it.
  const Submitted *depth = nullptr, *mask = nullptr;
  if (facts.kind == Facts::Worked) {
    mask = &titles[newest];
    depth = facts.phase < 0.5f ? &titles[1 - newest] : mask;
    if (depth->width != width || depth->height != height)
      depth = mask;
  } else {
    if (facts.kind == Facts::Title)
      newest = 1 - newest;
    Submitted &own = facts.kind == Facts::Title ? titles[newest] : redrawn;
    if (!Work(rgba, stridePixels, width, height, facts, own))
      return nullptr;
    depth = mask = &own;
  }
  if (depth->width != width || depth->height != height) {
    // Nothing is known about it: flat, so the core makes nothing up.
    Facts none;
    if (!Work(rgba, stridePixels, width, height, none, redrawn))
      return nullptr;
    depth = mask = &redrawn;
  }
  // The size, the depth and the 2D with an empty draw list, so nothing stale
  // is kept.
  RrmxFrame3D meta{};
  meta.width = width;
  meta.height = height;
  meta.depth_01 = depth->depth;
  meta.depth_stride_floats = (size_t)width;
  meta.hud_mask_argb = mask->masked ? mask->mask : nullptr;
  rrmx_api_submit_frame_3d(ctx, &meta);
  if (!rrmx_api_on_frame_argb(ctx, frame, (size_t)width, width, height)) {
    const char *backend = rrmx_api_active_backend_name(ctx);
    if (backend && !std::strcmp(backend, "none")) {
      spent = true;
      Drop();
      std::fprintf(stderr, "[pspllr_remix] Visual Remix disabled after GPU "
                           "device loss. Running normally.\n");
    }
    return nullptr;
  }
  const uint32_t *pixels = nullptr;
  int w = 0, h = 0;
  if (!rrmx_api_get_output_frame_argb(ctx, &pixels, &w, &h, nullptr) ||
      !pixels || w <= 0 || h <= 0 || w > RECOMP_REMIX_MAX_OUTPUT_DIM ||
      h > RECOMP_REMIX_MAX_OUTPUT_DIM) {
    // The core changed the base frame in place.
    pixels = frame;
    w = width;
    h = height;
  }
  uint32_t *out = Grow(outputPixels, outputCap, w, h);
  if (!out)
    return nullptr;
  EachRow(h, [&](int y) {
    const uint32_t *src = pixels + (size_t)y * (size_t)w;
    uint32_t *dst = out + (size_t)y * (size_t)w;
    for (int x = 0; x < w; ++x)
      dst[x] = SwapRedBlue(src[x]) | 0xFF000000u;
  });
  *outWidth = w;
  *outHeight = h;
  return out;
}

const char *FormatBuildVersion(const char *base, char *out, size_t cap) {
  RrmxBuildInfo info{};
  rrmx_api_get_build_info(&info);
  if (!info.core_present || !info.version_tag || !info.version_tag[0] || !out ||
      cap == 0)
    return base;
  std::snprintf(out, cap, "%s+%s", (base && base[0]) ? base : "dev",
                info.version_tag);
  return out;
}

void Shutdown() {
  // Destroy the context BEFORE any host buffer it may still borrow.
  Drop();
  std::free(framePixels);
  std::free(outputPixels);
  framePixels = outputPixels = nullptr;
  frameCap = outputCap = 0;
  for (Readback &r : readbacks) {
    std::free(r.window);
    std::free(r.scene);
    std::free(r.depth);
    r = {};
  }
  reading = 0;
  for (Submitted *s : {&titles[0], &titles[1], &redrawn})
    Free(*s);
  // The host calls this once, when the session ends.
  spent = networkNoticed = false;
}
} // namespace PspllrRemix
