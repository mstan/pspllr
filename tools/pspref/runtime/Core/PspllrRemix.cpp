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
RrmxContext *context = nullptr;

namespace {
// A failed creation or a device loss is final: no retry and no second line.
bool spent = false;
bool networkNoticed = false;
// The core may keep frame as its output until the next frame, so every buffer
// is released only after the context is destroyed.
uint32_t *windowPixels = nullptr, *framePixels = nullptr, *outputPixels = nullptr,
         *scenePixels = nullptr;
size_t windowCap = 0, frameCap = 0, outputCap = 0, sceneCap = 0;
float *readDepth = nullptr;
size_t readDepthCap = 0;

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

void Drop() {
  RrmxContext *old = context;
  context = nullptr;
  if (old)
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
  for (int y = 0; y < height; ++y) {
    const uint32_t *now = rgba + (size_t)y * stride;
    const uint32_t *scene = facts.scene + (size_t)y * (size_t)width;
    uint32_t *out = mask + (size_t)y * (size_t)width;
    if (plain) {
      for (int x = 0; x < width; ++x)
        out[x] = ((now[x] ^ scene[x]) & 0x00FFFFFFu) ? 0xFFFFFFFFu : 0u;
      continue;
    }
    for (int x = 0; x < width; ++x) {
      bool own = false;
      for (int c = 0; c < 3; ++c) {
        const uint32_t n = now[x] >> (c * 8) & 255u, s = scene[x] >> (c * 8) & 255u;
        own |= n < least[c][s] || n > most[c][s];
      }
      out[x] = own ? 0xFFFFFFFFu : 0u;
    }
  }
}

// False when there is no memory for it.
bool Work(const uint32_t *rgba, size_t stride, int width, int height,
          const Facts &facts, Submitted &out) {
  out.width = out.height = 0;
  if (!Grow(out.depth, out.depthCap, width, height) ||
      (facts.scene && !Grow(out.mask, out.maskCap, width, height)))
    return false;
  const size_t count = (size_t)width * (size_t)height;
  if (facts.depth)
    for (size_t i = 0; i < count; ++i)
      out.depth[i] = Distance(facts.map, facts.depth[i]);
  else
    std::fill(out.depth, out.depth + count, 0.0f);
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
  return Grow(windowPixels, windowCap, width, height);
}

uint32_t *SceneBuffer(int width, int height) {
  if (!context)
    return nullptr;
  return Grow(scenePixels, sceneCap, width, height);
}

float *DepthBuffer(int width, int height) {
  if (!context)
    return nullptr;
  return Grow(readDepth, readDepthCap, width, height);
}

float Distance(const DepthMap &map, float value) {
  // Along the view, in front of the camera: clip w is the distance times |wz|.
  const auto away = [&](float device) {
    const float under = map.zz - device * map.wz;
    const float z = under != 0.0f ? -map.zw / under : 0.0f;
    return z * map.wz;
  };
  if (map.scale == 0.0f || map.zw == 0.0f || map.wz == 0.0f)
    return 0.0f;
  // Either end of the depth buffer may be the near one.
  float near = away(-1.0f), far = away(1.0f);
  if (!(near > 0.0f) || (far > 0.0f && far < near))
    std::swap(near, far);
  if (!(near > 0.0f))
    return 0.0f;
  // No far plane, or one that the console's 16 bits do not reach. Then it is
  // where they no longer tell two things apart that are as far from each other
  // as the near plane is from the camera: steps grow with the square of the
  // distance, and are that large at 256 times the near plane.
  if (!(far > near) || far > near * 65535.0f)
    far = near * 256.0f;
  const float at = away((value * 65535.0f - map.center) / map.scale);
  if (!(at > 0.0f))
    return 1.0f;
  return std::clamp((at - near) / (far - near), 0.0f, 1.0f);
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
  for (int y = 0; y < height; ++y) {
    const uint32_t *src = rgba + (size_t)y * stridePixels;
    uint32_t *dst = frame + (size_t)y * (size_t)width;
    for (int x = 0; x < width; ++x)
      dst[x] = SwapRedBlue(src[x]) | 0xFF000000u;
  }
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
  const size_t count = (size_t)w * (size_t)h;
  for (size_t i = 0; i < count; ++i)
    out[i] = SwapRedBlue(pixels[i]) | 0xFF000000u;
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
  std::free(windowPixels);
  std::free(framePixels);
  std::free(outputPixels);
  std::free(scenePixels);
  std::free(readDepth);
  windowPixels = framePixels = outputPixels = scenePixels = nullptr;
  windowCap = frameCap = outputCap = sceneCap = 0;
  readDepth = nullptr;
  readDepthCap = 0;
  for (Submitted *s : {&titles[0], &titles[1], &redrawn})
    Free(*s);
  // The host calls this once, when the session ends.
  spent = networkNoticed = false;
}
} // namespace PspllrRemix
