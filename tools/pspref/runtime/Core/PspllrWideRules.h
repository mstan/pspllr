// SPDX-License-Identifier: GPL-3.0-only
// A title's wide scene data (docs/WIDE-SCENE.md). The build writes this file from the title's own;
// as it stands here a title has none.
#pragma once
#include <cstdint>
namespace PspllrWideScene {
enum class Anchor : std::uint8_t { Center, Left, Right, Stretch, Native, Unset = 0xff };
// 2D whose corners lie inside `box` and whose texels lie inside `uv`. texture is the PSP's size code,
// -1 for untextured and -2 for any. whole: only when every corner is a whole pixel. covers: an area
// the 2D has to fill; as it stands here every draw does.
struct Rule { int box[4]; int texture; int uv[4]; bool whole; Anchor anchor; int covers[4] = {4096, 4096, -4096, -4096}; };
}
namespace PspllrWideScene {
inline constexpr bool Active = false;
inline constexpr Rule Rules[] = {{{0, 0, 0, 0}, -2, {0, 0, 0, 0}, false, Anchor::Center}};
inline constexpr int RuleCount = 0;
}
