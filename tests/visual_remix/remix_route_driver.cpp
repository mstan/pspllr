// SPDX-License-Identifier: GPL-3.0-only
// Driver for remix_plans_test.py. It plays the runtime's part of the route:
// the trusted hook runs once per guest frame for the selected plan that names
// it, with the package folder the launcher resolved, then the frame is
// presented. Links the public sample core.
//   remix_route_driver <game-id> <package-root or "-" for no remix plan>
// Prints "active" or "inactive" and the size of the presented picture.
#include "Core/PspllrRemix.h"

#include "remix_test_support.h"

#include <cstring>

int main(int argc, char **argv) {
  if (argc != 3)
    return 2;
  const bool planned = std::strcmp(argv[2], "-") != 0;
  const int W = 480, H = 272;
  const auto picture = remix_test::Picture(W, H, W);
  int w = W, h = H;
  const uint32_t *out = nullptr;
  for (int frame = 0; frame < 3; ++frame) {
    if (planned)
      PspllrRemix::FrameHook(argv[1], argv[1], argv[2], false);
    out = nullptr;
    if (PspllrRemix::Active() && PspllrRemix::WantsPicture(planned, false))
      out = PspllrRemix::Process(picture.data(), W, W, H, {}, &w, &h);
  }
  std::printf("%s %dx%d\n", out ? "active" : "inactive", out ? w : W,
              out ? h : H);
  PspllrRemix::Shutdown();
  return 0;
}
