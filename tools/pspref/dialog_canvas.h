// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// What the dialog tests draw on. It stands in for the GE: 4-bit alpha masks, bilinear
// sampling, colours blended between vertices.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include "PspllrDialog.h"
using namespace PspllrDialog;

inline Text Wide(const std::string &s) {
	Text out;
	for (size_t i = 0; i < s.size();) {
		const uint8_t b = s[i];
		if (b < 0x80) { out += (char16_t)b; i += 1; }
		else if (b < 0xe0) { out += (char16_t)((b & 31) << 6 | (s[i + 1] & 63)); i += 2; }
		else { out += (char16_t)((b & 15) << 12 | (s[i + 1] & 63) << 6 | (s[i + 2] & 63)); i += 3; }
	}
	for (char16_t &c : out) if (c == u'|') c = u'\n';
	return out;
}
inline std::string Show(Text text) {
	for (char16_t &c : text) if (c == u'\n') c = u'|';
	return Utf8(text);
}

struct Software : Canvas {
	int scale = 1, vertices = 0, stamps = 0;
	float after = 1;  // what memory after a mask reads as
	size_t bytes = 0;
	// What the GE is given: 4-bit texels, their size and row length.
	struct Texture { int w, h, stride; std::vector<uint8_t> data; };
	std::map<std::string, Texture> masks;
	std::vector<float> rgb;
	void Clear(int s) { scale = s; vertices = stamps = 0; rgb.assign((size_t)480 * 272 * s * s * 3, 0); }
	void Put(int x, int y, uint32_t color, float alpha) {
		float *p = &rgb[((size_t)y * 480 * scale + x) * 3];
		for (int i = 0; i < 3; ++i) p[i] += ((float)(color >> 8 * i & 255) - p[i]) * alpha * (color >> 24) / 255;
	}
	template <class F> void Cover(float x, float y, float w, float h, F f) {
		for (int py = std::max(0, (int)std::ceil(y * scale - 0.5f)); py < std::min(272 * scale, (int)std::ceil((y + h) * scale - 0.5f)); ++py)
			for (int px = std::max(0, (int)std::ceil(x * scale - 0.5f)); px < std::min(480 * scale, (int)std::ceil((x + w) * scale - 0.5f)); ++px)
				f(px, py, ((px + 0.5f) / scale - x) / w, ((py + 0.5f) / scale - y) / h);
	}
	void Rect(float x, float y, float w, float h, uint32_t color) override {
		vertices += 2;
		Cover(x, y, w, h, [&](int px, int py, float, float) { Put(px, py, color, 1); });
	}
	void Stamp(const std::string &key, const std::function<Mask()> &make, float x, float y, float w, float h, const uint32_t (&c)[3]) override {
		auto at = masks.find(key);
		if (at == masks.end()) {
			const Mask made = make();
			at = masks.emplace(key, Texture{made.w, made.h, made.Stride(), made.Pack()}).first;
			bytes += at->second.data.size();
		}
		const Texture &m = at->second;
		++stamps;
		vertices += (c[0] == c[1] && c[1] == c[2] ? 2 : 12) * ((m.w + 511) / 512);
		// As PPGeDrawMask and the GE do it: slices of 512 texels, each clamped at the next power of
		// two and not at the mask's edge. Past the mask is other memory.
		auto power = [](int n) { int p = 1; while (p < n) p *= 2; return p; };
		const int th = power(m.h);
		Cover(x, y, w, h, [&](int px, int py, float u, float v) {
			const int slice = (int)(u * m.w) / 512 * 512, tw = power(std::min(512, m.w - slice));
			auto texel = [&](int tx, int ty) {
				const int column = slice + std::clamp(tx, 0, tw - 1);
				const size_t byte = (size_t)std::clamp(ty, 0, th - 1) * m.stride + column / 2;
				return byte < m.data.size() ? (m.data[byte] >> (column & 1) * 4 & 15) / 15.0f : after;
			};
			const float tx = u * m.w - slice - 0.5f, ty = v * m.h - 0.5f, fx = tx - std::floor(tx), fy = ty - std::floor(ty);
			const int ix = (int)std::floor(tx), iy = (int)std::floor(ty);
			const float a = (texel(ix, iy) * (1 - fx) + texel(ix + 1, iy) * fx) * (1 - fy) + (texel(ix, iy + 1) * (1 - fx) + texel(ix + 1, iy + 1) * fx) * fy;
			const uint32_t from = v < 0.5f ? c[0] : c[1], to = v < 0.5f ? c[1] : c[2];
			const float t = v < 0.5f ? v * 2 : v * 2 - 1;
			uint32_t color = 0;
			for (int i = 0; i < 32; i += 8) color |= (uint32_t)std::lround((float)(from >> i & 255) * (1 - t) + (float)(to >> i & 255) * t) << i;
			Put(px, py, color, a);
		});
	}
	// A title's picture, sampled the same way.
	struct Painting { int w = 0, h = 0; std::vector<uint8_t> rgb; };
	void Picture(const void *picture, float x, float y, float w, float h, uint32_t color) override {
		const Painting &m = *(const Painting *)picture;
		vertices += 2;
		Cover(x, y, w, h, [&](int px, int py, float u, float v) {
			const float tx = u * m.w - 0.5f, ty = v * m.h - 0.5f, fx = tx - std::floor(tx), fy = ty - std::floor(ty);
			const int ix = (int)std::floor(tx), iy = (int)std::floor(ty);
			uint32_t out = color & 0xFF000000;
			for (int i = 0; i < 3; ++i) {
				auto texel = [&](int a, int b) { return (float)m.rgb[((size_t)std::clamp(b, 0, m.h - 1) * m.w + std::clamp(a, 0, m.w - 1)) * 3 + i]; };
				const float value = (texel(ix, iy) * (1 - fx) + texel(ix + 1, iy) * fx) * (1 - fy) + (texel(ix, iy + 1) * (1 - fx) + texel(ix + 1, iy + 1) * fx) * fy;
				out |= (uint32_t)std::lround(value * (color >> 8 * i & 255) / 255) << 8 * i;
			}
			Put(px, py, out, 1);
		});
	}
	void Save(const std::string &path) const {
		std::ofstream out(path, std::ios::binary);
		out << "P6\n" << 480 * scale << " " << 272 * scale << "\n255\n";
		for (float v : rgb) out.put((char)(uint8_t)std::lround(std::clamp(v, 0.0f, 255.0f)));
	}
};

template <class T> T Read(const std::string &path) {
	std::ifstream file(path, std::ios::binary);
	return T(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}
