// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Tells a title's 3D scene from the 2D it draws over it (docs/FRAME-MOTION.md). No graphics API here.
#pragma once
#include <algorithm>
#include <cstdint>
#include "retro_presentation/frame_motion.h"

namespace PspllrFrameMotion {
// One batch of the title's drawing into the current image, noticed before it is drawn.
struct Batch {
	bool clears = false;         // Clears the whole visible image.
	bool perspective = false;    // 3D.
	bool covers = false;         // 2D over the whole picture: a fade, a glow, a picture drawn back.
	bool opaque = false;
	uint32_t texture = 0;        // Its address, 0 for none.
	bool flat = false;           // It covers in one color: picture = picture * left + color.
	float color[3]{};
	float left = 1.0f;

	// What blending one color over everything does, in the console's terms: the equation, both factors and
	// their fixed colors. Unknown where the result depends on more than the picture itself.
	void Flat(uint32_t rgba, int equation, int source, int destination, uint32_t fixSource, uint32_t fixDestination) {
		const auto part = [](uint32_t value, int i) { return ((value >> (i * 8)) & 255) / 255.0f; };
		const float alpha = part(rgba, 3);
		float a[3], b[3];
		const auto factor = [&](int which, uint32_t fixed, float *out) {
			for (int i = 0; i < 3; ++i) switch (which) {
			case 2: out[i] = alpha; break;
			case 3: out[i] = 1.0f - alpha; break;
			case 6: out[i] = std::min(alpha * 2.0f, 1.0f); break;
			case 7: out[i] = 1.0f - std::min(alpha * 2.0f, 1.0f); break;
			case 10: out[i] = part(fixed, i); break;
			default: return false;
			}
			return true;
		};
		if (equation != 0 || !factor(source, fixSource, a) || !factor(destination, fixDestination, b)) return;
		if (b[0] != b[1] || b[1] != b[2]) return;
		for (int i = 0; i < 3; ++i) color[i] = part(rgba, i) * a[i];
		left = b[0];
		flat = true;
	}
};

// Where a batch's texture comes from.
enum class Source { Other, Itself, Scene };  // Scene: another image that holds one.

// What was drawn into one of the title's images since it was last shown or cleared.
class Composition {
public:
	Composition() { Fresh(); }
	static constexpr int MaxCopies = 6;  // Per picture; a title that alternates more often is taken whole.

	// True: the scene is to be kept as it is now, before this batch is drawn.
	bool Notice(const Batch &batch, Source source) {
		if (batch.clears) {
			Fresh();
			return false;
		}
		if (batch.perspective) {
			scene_ = open_ = true;
			return false;
		}
		if (batch.covers) {
			// A fade over the 2D: the scene below it is still the one that was kept.
			if (!batch.texture && !batch.opaque && Split()) {
				if (batch.flat) retro_frame_motion_veil_add(&veil_, batch.color, batch.left);
				return false;
			}
			if (batch.opaque && source != Source::Itself) Fresh();
			scene_ = scene_ || source == Source::Scene;
			open_ = scene_;
			return false;
		}
		// The first 2D over the scene.
		if (!scene_ || !open_ || copies_ > MaxCopies) return false;
		open_ = false;
		copied_ = ++copies_ <= MaxCopies;
		retro_frame_motion_veil_clear(&veil_);
		return copied_;
	}
	void Lost() { copied_ = false; }  // The copy could not be made.
	void Fresh() {
		scene_ = open_ = copied_ = false;
		copies_ = 0;
		retro_frame_motion_veil_clear(&veil_);
	}
	bool Scene() const { return scene_; }
	// The last copy is the picture without its 2D. Otherwise the finished picture has to stand for the scene.
	bool Split() const { return copied_ && !open_; }
	int Copies() const { return copies_; }
	// The flat fades over the scene since its last copy.
	const retro_frame_motion_veil &Veil() const { return veil_; }

private:
	bool scene_ = false;   // It has 3D,
	bool open_ = false;    // and more of the scene since the last copy.
	bool copied_ = false;
	int copies_ = 0;
	retro_frame_motion_veil veil_;
};
}  // namespace PspllrFrameMotion
