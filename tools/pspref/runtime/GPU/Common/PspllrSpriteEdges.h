// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// 2D pictures above the console's resolution. A sprite drawn texel for pixel reads only its own
// texels on the console, even with linear filtering. Rendered larger, the outer half texel of the
// same sprite would blend in whatever lies next to it in the texture. Here the outermost texel the
// console shows is held up to the sprite's edge, on the vertices, so every backend shows the same.
// Not for a letter that ends at its sprite's edge and has nothing beside it: that keeps the soft
// outline it has everywhere else. A side that is solid from end to end is one of a tile, whatever lies
// next to it, and would let the picture behind show between two of them.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace PspllrSpriteEdges {
constexpr float kNear = 1.0f / 64.0f;  // The GE keeps 2D positions in 1/16 pixel.
inline bool Near(float a, float b) { return std::fabs(a - b) <= kNear; }

enum class Seen : uint8_t { Nothing, Some, Solid };

struct Rect {
	float at[2][2];   // x or y: low, high
	float tex[2][2];  // u or v there, in texels
	uint8_t corner[6];  // of each index: bit 0 right, bit 1 bottom
	uint32_t color[4];
	int from;  // a vertex that carries everything else
	bool held[2][2];
};

// The pixel centres the console draws first and last between two positions.
inline float First(float low) { return std::ceil(low - 0.5f) + 0.5f; }
inline float Last(float high) { return std::ceil(high - 0.5f) - 0.5f; }

template <class Vertex>
bool Read(const Vertex *verts, const uint16_t *index, const float size[2], bool flatShaded, Rect &r) {
	const Vertex &first = verts[index[0]];
	for (int axis = 0; axis < 2; axis++) {
		auto pos = [&](int i) { return axis ? verts[index[i]].y : verts[index[i]].x; };
		auto tex = [&](int i) { return (axis ? verts[index[i]].v : verts[index[i]].u) * size[axis]; };
		float *at = r.at[axis];
		at[0] = at[1] = pos(0);
		for (int i = 1; i < 6; i++) {
			at[0] = std::min(at[0], pos(i));
			at[1] = std::max(at[1], pos(i));
		}
		if (!(at[1] > at[0])) return false;
		bool seen[2] = {};
		for (int i = 0; i < 6; i++) {
			const bool high = pos(i) == at[1];
			if (!high && pos(i) != at[0]) return false;
			if (seen[high] && !Near(tex(i), r.tex[axis][high])) return false;
			seen[high] = true;
			r.tex[axis][high] = tex(i);
			r.corner[i] = uint8_t((axis ? r.corner[i] : 0) | (high ? 1 << axis : 0));
		}
	}
	int corners[2] = {};
	for (int i = 0; i < 6; i++) {
		const Vertex &v = verts[index[i]];
		if (v.z != first.z || v.pos_w != first.pos_w || v.uv_w != first.uv_w) return false;
		corners[i / 3] |= 1 << r.corner[i];
		r.color[r.corner[i]] = v.color0_32;
	}
	// Two triangles over the same diagonal.
	const int missing[2] = {15 ^ corners[0], 15 ^ corners[1]};
	if (!((missing[0] == 1 && missing[1] == 8) || (missing[0] == 8 && missing[1] == 1) ||
			(missing[0] == 2 && missing[1] == 4) || (missing[0] == 4 && missing[1] == 2))) return false;
	for (int i = 0; i < 6; i++) if (verts[index[i]].color0_32 != r.color[r.corner[i]]) return false;
	if (r.color[0] != r.color[1] || r.color[0] != r.color[2] || r.color[0] != r.color[3]) {
		// A split only keeps a colour ramp that is one plane.
		if (flatShaded) return false;
		for (int shift = 0; shift < 32; shift += 8) {
			auto part = [&](int c) { return int(r.color[c] >> shift & 255); };
			if (part(0) + part(3) != part(1) + part(2)) return false;
		}
	}
	r.from = index[0];
	bool any = false;
	for (int axis = 0; axis < 2; axis++) {
		const float *at = r.at[axis], *tex = r.tex[axis];
		const float texel = tex[0] + (tex[1] > tex[0] ? 1 : -1) * (First(at[0]) - at[0]);
		const bool exact = Near(std::fabs(tex[1] - tex[0]), at[1] - at[0]) && First(at[0]) <= Last(at[1]) &&
			Near(texel - std::floor(texel), 0.5f);
		r.held[axis][0] = r.held[axis][1] = exact;
		any |= exact;
	}
	return any;
}

// A side with nothing to be seen just outside of it needs no holding, unless it is solid itself.
// shown(x, y) tells of one texel.
template <class Shown>
void SpareClearSides(Rect &r, Shown &&shown) {
	for (int axis = 0; axis < 2; axis++) for (int high = 0; high < 2; high++) {
		if (!r.held[axis][high]) continue;
		const float *at = r.at[axis], *tex = r.tex[axis], *along = r.tex[1 - axis];
		const int sign = tex[1] > tex[0] ? 1 : -1;
		const float own = tex[0] + sign * ((high ? Last(at[1]) : First(at[0])) - at[0]);
		const int inside = int(std::floor(own)), outside = inside + (high ? sign : -sign);
		const int from = int(std::floor(std::min(along[0], along[1]) + kNear)), to = int(std::ceil(std::max(along[0], along[1]) - kNear));
		auto level = [&](int line, int n) { return axis ? shown(n, line) : shown(line, n); };
		bool seen = false, solid = to > from;
		for (int n = from; n < to && !seen; n++) seen = level(outside, n) != Seen::Nothing;
		for (int n = from; n < to && !seen && solid; n++) solid = level(inside, n) == Seen::Solid;
		r.held[axis][high] = seen || solid;
	}
}

// A side where another sprite goes on with the same texture is no edge of the picture.
inline void JoinNeighbours(std::vector<Rect> &rects) {
	struct Side { float key[6]; int rect; uint8_t axis, high; };
	std::vector<Side> sides;
	sides.reserve(rects.size() * 4);
	for (size_t i = 0; i < rects.size(); i++) for (uint8_t axis = 0; axis < 2; axis++) for (uint8_t high = 0; high < 2; high++) {
		const Rect &r = rects[i];
		const int other = 1 - axis;
		sides.push_back({{r.at[axis][high], r.tex[axis][high], r.at[other][0], r.at[other][1], r.tex[other][0], r.tex[other][1]}, (int)i, axis, high});
	}
	auto before = [](const Side &a, const Side &b) {
		if (a.axis != b.axis) return a.axis < b.axis;
		return std::lexicographical_compare(a.key, a.key + 6, b.key, b.key + 6);
	};
	std::sort(sides.begin(), sides.end(), before);
	for (size_t i = 0; i < sides.size();) {
		size_t end = i + 1;
		bool both[2] = {sides[i].high == 0, sides[i].high == 1};
		while (end < sides.size() && !before(sides[i], sides[end])) both[sides[end++].high] = true;
		if (both[0] && both[1]) for (size_t n = i; n < end; n++) {
			Rect &r = rects[sides[n].rect];
			const bool forward = r.tex[sides[n].axis][1] > r.tex[sides[n].axis][0];
			// The other one must go on in the same direction, not mirror.
			for (size_t m = i; m < end; m++) {
				const Rect &o = rects[sides[m].rect];
				if (sides[m].high != sides[n].high && (o.tex[sides[m].axis][1] > o.tex[sides[m].axis][0]) == forward)
					r.held[sides[n].axis][sides[n].high] = false;
			}
		}
		i = end;
	}
}

inline uint32_t Mix(const uint32_t color[4], float x, float y) {
	if (color[0] == color[1] && color[0] == color[2] && color[0] == color[3]) return color[0];
	uint32_t out = 0;
	for (int shift = 0; shift < 32; shift += 8) {
		auto part = [&](int c) { return float(color[c] >> shift & 255); };
		const float value = part(0) + (part(1) - part(0)) * x + (part(2) - part(0)) * y;
		out |= uint32_t(std::clamp(value + 0.5f, 0.0f, 255.0f)) << shift;
	}
	return out;
}

// Reads `count` indices of 2D triangles and writes the replacement list to `out`. New vertices go
// behind the old ones. Returns the new number of indices, or 0 when the draw stays as it is.
template <class Vertex, class Shown>
int Hold(Vertex *verts, int &vertexCount, int maxVertices, const uint16_t *index, int count, uint16_t *out, int maxOut,
		float texWidth, float texHeight, bool flatShaded, Shown &&shown) {
	const float size[2] = {texWidth, texHeight};
	std::vector<Rect> rects;
	std::vector<int> start;
	for (int i = 0; i + 6 <= count;) {
		Rect r;
		if (Read(verts, index + i, size, flatShaded, r)) {
			rects.push_back(r);
			start.push_back(i);
			i += 6;
		} else {
			i += 3;
		}
	}
	if (rects.empty()) return 0;
	JoinNeighbours(rects);
	for (Rect &r : rects) SpareClearSides(r, shown);
	maxVertices = std::min(maxVertices, 65536);
	int written = 0, read = 0;
	bool changed = false;
	auto copy = [&](int until) {
		if (written + until - read > maxOut) return false;
		std::copy(index + read, index + until, out + written);
		written += until - read;
		read = until;
		return true;
	};
	for (size_t n = 0; n < rects.size(); n++) {
		const Rect &r = rects[n];
		if (!copy(start[n])) return 0;
		float at[2][4], tex[2][4];
		int lines[2];
		for (int axis = 0; axis < 2; axis++) {
			const float low = r.at[axis][0], high = r.at[axis][1], sign = r.tex[axis][1] > r.tex[axis][0] ? 1.0f : -1.0f;
			int k = 0;
			auto add = [&](float a, float t) { at[axis][k] = a; tex[axis][k++] = t / size[axis]; };
			const float first = r.tex[axis][0] + sign * (First(low) - low), last = r.tex[axis][0] + sign * (Last(high) - low);
			add(low, r.held[axis][0] ? first : r.tex[axis][0]);
			if (r.held[axis][0] && First(low) > low) add(First(low), first);
			if (r.held[axis][1] && Last(high) > at[axis][k - 1]) add(Last(high), last);
			add(high, r.held[axis][1] ? last : r.tex[axis][1]);
			lines[axis] = k;
		}
		const int cells = (lines[0] - 1) * (lines[1] - 1), points = lines[0] * lines[1];
		const bool held = r.held[0][0] || r.held[0][1] || r.held[1][0] || r.held[1][1];
		// Leaves room for everything that follows unchanged.
		if (!held || vertexCount + points > maxVertices || written + cells * 6 + count - start[n] > maxOut) continue;
		const int base = vertexCount;
		for (int y = 0; y < lines[1]; y++) for (int x = 0; x < lines[0]; x++) {
			Vertex v = verts[r.from];
			v.x = at[0][x];
			v.y = at[1][y];
			v.u = tex[0][x];
			v.v = tex[1][y];
			v.color0_32 = Mix(r.color, (v.x - r.at[0][0]) / (r.at[0][1] - r.at[0][0]), (v.y - r.at[1][0]) / (r.at[1][1] - r.at[1][0]));
			verts[vertexCount++] = v;
		}
		for (int y = 0; y + 1 < lines[1]; y++) for (int x = 0; x + 1 < lines[0]; x++) for (int i = 0; i < 6; i++)
			out[written++] = uint16_t(base + (y + (r.corner[i] >> 1)) * lines[0] + x + (r.corner[i] & 1));
		read = start[n] + 6;
		changed = true;
	}
	return copy(count) && changed ? written : 0;
}
}  // namespace PspllrSpriteEdges
