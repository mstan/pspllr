// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// 2D that is drawn again somewhere else (docs/FRAME-MOTION.md). It is moved after everything else was worked out from
// where the title has it, so it looks the same there, and it stays in its batch, so what does not move stays the same
// too. A batch is one of the draw engine's; nothing of this is used while the title draws.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "GPU/Common/PspllrFrameReplay.h"

namespace PspllrSlides {
using PspllrFrameReplay::Slide;
inline Slide next;                         // Of the draw that comes next.
inline std::vector<Slide> batch;           // The ones in this batch, after one that moves nothing. Empty for none.
inline std::vector<uint16_t> draws, vertices;  // Which one, by draw of the batch and by its decoded vertex.
inline bool Any() { return !batch.empty(); }

inline void Clear() { batch.clear(); draws.clear(); next = {}; }
// The next draw is number `draw` of its batch.
inline void Take(int draw) {
	if (!draw && Any()) { batch.clear(); draws.clear(); }
	if (next == Slide{} && !Any()) return;
	if (!Any()) batch.push_back({});
	draws.resize(draw + 1);
	if (next == Slide{}) return;
	if (!(batch.back() == next)) batch.push_back(next);
	draws[draw] = uint16_t(batch.size() - 1);
}
// It can share the vertices of number `draw`.
inline bool Shares(int draw) { return !Any() ? next == Slide{} : next == batch[draw < (int)draws.size() ? draws[draw] : 0]; }
inline void Decoded(int draw, int first, int count) {
	if (!Any()) return;
	if (vertices.size() < size_t(first + count)) vertices.resize(first + count);
	std::fill_n(vertices.begin() + first, count, draw < (int)draws.size() ? draws[draw] : uint16_t(0));
}
// To whole pixels of the image, which has `scale` of them for one of the console's.
inline float Whole(float distance, float scale) { return scale > 0 ? std::round(distance * scale) / scale : distance; }
}  // namespace PspllrSlides
