// SPDX-License-Identifier: GPL-3.0-only
// Shared helpers for the Visual Remix adapter tests.
#pragma once
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace remix_test {
inline int failures = 0;
#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      ++remix_test::failures;                                                  \
      std::cout << "FAIL " << __FILE__ << ":" << __LINE__ << ": " #cond        \
                << std::endl;                                                  \
    }                                                                          \
  } while (0)

inline std::string stderrFile;
// The adapter reports on stderr; the tests read it back from a file.
inline bool CaptureStderr(const char *name) {
  stderrFile = (std::filesystem::temp_directory_path() / name).string();
  return std::freopen(stderrFile.c_str(), "w", stderr) != nullptr;
}
inline std::string StderrText() {
  std::fflush(stderr);
  std::ifstream in(stderrFile, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}
inline size_t CountOf(const std::string &text, const std::string &what) {
  size_t n = 0;
  for (size_t at = text.find(what); at != std::string::npos;
       at = text.find(what, at + 1))
    ++n;
  return n;
}
// R8G8B8A8 bytes as the runtime reads them back: 0xAABBGGRR words whose alpha
// byte is not opaque (the guest's stencil).
inline std::vector<uint32_t> Picture(int width, int height, size_t stride) {
  std::vector<uint32_t> p(stride * (size_t)height, 0xDEADBEEFu);
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x)
      p[(size_t)y * stride + (size_t)x] =
          ((uint32_t)(x * 7 + y * 13) & 0xFFu) |
          (((uint32_t)(x * 3 + y * 5) & 0xFFu) << 8) |
          (((uint32_t)(x + y * 11) & 0xFFu) << 16) |
          (((uint32_t)(x ^ y) & 0x7Fu) << 24);
  return p;
}
inline uint32_t ToArgbOpaque(uint32_t rgba) {
  return 0xFF000000u | ((rgba & 0xFFu) << 16) | (rgba & 0xFF00u) |
         ((rgba >> 16) & 0xFFu);
}
inline int Finish(const char *name) {
  if (failures) {
    std::cout << name << ": " << failures << " check(s) failed" << std::endl;
    return 1;
  }
  std::cout << name << ": ok" << std::endl;
  return 0;
}
} // namespace remix_test
