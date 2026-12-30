// SPDX-License-Identifier: GPL-3.0-only
// What the debug server of a developer build needs from the window host. Apart from PspllrWindow.h,
// which the emulator core includes too.
#pragma once
#include <string>
#include <utility>
#include <vector>
namespace PspllrWindow {
#if defined(_WIN32)
// The window has another size than its last picture.
bool ReviewResizePending();
// (id, name) of the keyboard and every connected pad; see PspllrDebug::ParseController.
std::vector<std::pair<std::string, std::string>> ReviewControllers();
#else
// Only the Windows host can tell. An empty list is refused by --review-controllers.
inline bool ReviewResizePending() { return false; }
inline std::vector<std::pair<std::string, std::string>> ReviewControllers() { return {}; }
#endif
}
