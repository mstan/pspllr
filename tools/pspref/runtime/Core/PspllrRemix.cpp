// SPDX-License-Identifier: GPL-3.0-only
// Optional Visual Remix presentation adapter. Rules: docs/VISUAL_REMIX.md.
//   - No dlopen / LoadLibrary, no plugin search path, no environment variable.
//   - Activated only by the trusted mod hook "pspllr.visual_remix".
//   - Presentation only. Nothing here reads or writes guest memory, advances a
//     device or is part of a save state.
//   - Never shown while the guest uses networking.
#include "Core/PspllrRemix.h"

#include "recomp_remix_api.h"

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
// The hook ran for the frame that is about to be presented.
bool armed = false;
// A failed creation or a device loss is final: no retry and no second line.
bool spent = false;
bool networkNoticed = false;
// The core may keep frame as its output until the next frame, so every buffer
// is released only after the context is destroyed.
uint32_t *windowPixels = nullptr, *framePixels = nullptr, *outputPixels = nullptr;
size_t windowCap = 0, frameCap = 0, outputCap = 0;

uint32_t *Grow(uint32_t *&buffer, size_t &cap, int width, int height) {
  if (width <= 0 || height <= 0 || width > RECOMP_REMIX_MAX_OUTPUT_DIM ||
      height > RECOMP_REMIX_MAX_OUTPUT_DIM)
    return nullptr;
  const size_t count = (size_t)width * (size_t)height;
  if (count > cap) {
    auto *next = (uint32_t *)std::realloc(buffer, count * sizeof(uint32_t));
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
  armed = false;
  if (old)
    rrmx_api_destroy(old);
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
  armed = true;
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

bool WantsFrame(bool networkActive) {
  if (!context)
    return false;
  if (!armed) {
    // The plan that named the hook is no longer applied.
    Drop();
    return false;
  }
  armed = false;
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

const uint32_t *Process(const uint32_t *rgba, size_t stridePixels, int width,
                        int height, int *outWidth, int *outHeight) {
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
  // Frame only: the size and an empty draw list, so nothing stale is kept.
  RrmxFrame3D meta{};
  meta.width = width;
  meta.height = height;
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
  windowPixels = framePixels = outputPixels = nullptr;
  windowCap = frameCap = outputCap = 0;
  // The host calls this once, when the session ends.
  spent = networkNoticed = false;
}
} // namespace PspllrRemix
