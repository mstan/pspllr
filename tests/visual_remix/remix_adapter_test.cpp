// SPDX-License-Identifier: GPL-3.0-only
// Visual Remix adapter (Core/PspllrRemix.cpp) against a real recomp-remix-api
// implementation.
//   RRMX_TEST_CORE=0  public stub (what a default opted-in build links)
//   RRMX_TEST_CORE=1  public sample core
//   RRMX_TEST_CORE=2  a core supplied through RECOMP_REMIX_CORE_DIR
#include "Core/PspllrRemix.h"

#include "recomp_remix_api.h"
#include "remix_test_support.h"

using namespace remix_test;

namespace {
const std::string Examples = RRMX_TEST_EXAMPLES_DIR;
const std::string SamplePack = Examples + "/sample-remix-pack";
constexpr char Game[] = "example-game-us";

// One guest frame as the host runs it: the trusted hook, then the present.
const uint32_t *Frame(const char *game, const std::string &root,
                      const std::vector<uint32_t> &picture, int width,
                      int height, int *outWidth, int *outHeight) {
  PspllrRemix::FrameHook(game, "Example Game", root.c_str(), false);
  if (!PspllrRemix::Active() || !PspllrRemix::WantsPicture(true, false))
    return nullptr;
  return PspllrRemix::Process(picture.data(), (size_t)width, width, height,
                              {}, outWidth, outHeight);
}
} // namespace

int main() {
  if (!CaptureStderr("pspllr_visual_remix_adapter_stderr_" RRMX_TEST_CORE_NAME
                     ".txt"))
    return 2;
  const int W = 480, H = 272;
  const auto picture = Picture(W, H, W);
  const auto original = picture;
  int w = 9, h = 9;

  // Nothing enabled: one null check, no output, no log line.
  CHECK(!PspllrRemix::Active());
  CHECK(!PspllrRemix::WantsPicture(true, false));
  CHECK(PspllrRemix::Process(picture.data(), W, W, H, {}, &w, &h) == nullptr);
  CHECK(w == 9 && h == 9);
  PspllrRemix::Shutdown();
  CHECK(StderrText().empty());

  char version[64] = "untouched";
#if RRMX_TEST_CORE == 0
  // No core: the caller's version string comes back as the same pointer.
  const char *base = "1.2.3";
  CHECK(PspllrRemix::FormatBuildVersion(base, version, sizeof(version)) == base);
  CHECK(PspllrRemix::FormatBuildVersion(nullptr, version, sizeof(version)) ==
        nullptr);
  CHECK(std::string(version) == "untouched");

  // A player enabled a remix package on a build without a core: one plain
  // notice, then the game runs normally.
  for (int i = 0; i < 4; ++i)
    CHECK(Frame(Game, SamplePack, picture, W, H, &w, &h) == nullptr);
  CHECK(!PspllrRemix::Active());
  CHECK(PspllrRemix::WindowBuffer(W, H) == nullptr);
  const std::string log = StderrText();
  CHECK(CountOf(log, "[pspllr_remix] ") == 1 && CountOf(log, "\n") == 1);
  CHECK(CountOf(log, "Running normally.") == 1);
  CHECK(picture == original);
#else
  RrmxBuildInfo info{};
  rrmx_api_get_build_info(&info);
  CHECK(info.core_present && info.version_tag && info.version_tag[0]);
  CHECK(std::string(PspllrRemix::FormatBuildVersion("1.2.3", version,
                                                    sizeof(version))) ==
        std::string("1.2.3+") + info.version_tag);

  // Packages that must fail closed, each with exactly one log line, however
  // many frames the hook then runs for.
  struct Bad {
    const char *game;
    std::string root;
  };
  const Bad bad[] = {
      {Game, Examples + "/malformed-remix-pack/bad_json"},
      {Game, Examples + "/malformed-remix-pack/bad_path"},
      {Game, Examples + "/malformed-remix-pack/bad_version"},
      {Game, Examples + "/no-such-pack"},
      {"another-game", SamplePack},
  };
  size_t expectedLines = 0;
  for (const Bad &item : bad) {
    for (int i = 0; i < 3; ++i)
      CHECK(Frame(item.game, item.root, picture, W, H, &w, &h) == nullptr);
    CHECK(!PspllrRemix::Active());
    ++expectedLines;
    const std::string log = StderrText();
    CHECK(CountOf(log, "\n") == expectedLines);
    CHECK(CountOf(log, "[pspllr_remix] package disabled: ") == expectedLines);
    PspllrRemix::Shutdown(); // the next session
  }

  // The sample pack for the right game.
  PspllrRemix::FrameHook(Game, "Example Game", SamplePack.c_str(), false);
  char notice[256] = "";
  if (!PspllrRemix::Active() && !rrmx_api_platform_supported(notice, sizeof(notice))) {
    // A GPU core on a machine without a usable device: one notice, play goes on.
    const std::string log = StderrText();
    CHECK(CountOf(log, "\n") == expectedLines + 1);
    CHECK(CountOf(log, "Running normally.") == 1);
    std::cout << "platform not supported here: " << notice << std::endl;
    PspllrRemix::Shutdown();
    return Finish("visual_remix_adapter_test (" RRMX_TEST_CORE_NAME ")");
  }
  CHECK(PspllrRemix::Active());
  CHECK(PspllrRemix::WantsPicture(true, false));
  const uint32_t *out = PspllrRemix::Process(picture.data(), W, W, H, {}, &w, &h);
  CHECK(out != nullptr);
  CHECK(w >= W && h >= H && w <= RECOMP_REMIX_MAX_OUTPUT_DIM &&
        h <= RECOMP_REMIX_MAX_OUTPUT_DIM);
  CHECK(picture == original);
  bool opaque = out != nullptr;
  for (size_t i = 0; opaque && i < (size_t)w * h; ++i)
    if ((out[i] >> 24) != 0xFFu)
      opaque = false;
  CHECK(opaque);
#if RRMX_TEST_CORE == 1
  // The sample pack asks for a 2x picture.
  CHECK(w == W * 2 && h == H * 2);
#endif
  // A second size, then the next frames of the first.
  const auto small = Picture(64, 32, 64);
  CHECK(Frame(Game, SamplePack, small, 64, 32, &w, &h) != nullptr);
  CHECK(w >= 64 && h >= 32);
  for (int i = 0; i < 3; ++i)
    CHECK(Frame(Game, SamplePack, picture, W, H, &w, &h) != nullptr);
  // With a depth and 2D over the scene, and two pictures in between.
  PspllrRemix::Facts facts;
  std::vector<float> depth((size_t)W * H);
  for (size_t i = 0; i < depth.size(); ++i)
    depth[i] = (float)(i % W) / (float)W;
  auto scene = picture;
  for (size_t i = 0; i < scene.size() / 8; ++i)
    scene[i] ^= 0x00404040u;
  facts.depth = depth.data();
  facts.map = {-1.02f, -2.02f, -1.0f, 32767.5f, 32767.5f};
  facts.scene = scene.data();
  CHECK(PspllrRemix::Process(picture.data(), W, W, H, facts, &w, &h) != nullptr);
  facts.kind = PspllrRemix::Facts::Redrawn;
  CHECK(PspllrRemix::Process(picture.data(), W, W, H, facts, &w, &h) != nullptr);
  facts = {};
  facts.kind = PspllrRemix::Facts::Worked;
  facts.phase = 0.5f;
  CHECK(PspllrRemix::Process(picture.data(), W, W, H, facts, &w, &h) != nullptr);
  CHECK(CountOf(StderrText(), "\n") == expectedLines);
  PspllrRemix::Shutdown();
  CHECK(!PspllrRemix::Active());
  CHECK(Frame(Game, SamplePack, picture, W, H, &w, &h) != nullptr);
  PspllrRemix::Shutdown();
  CHECK(CountOf(StderrText(), "\n") == expectedLines);
#endif
  return Finish("visual_remix_adapter_test (" RRMX_TEST_CORE_NAME ")");
}
