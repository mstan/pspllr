// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Pictures between a title's own (docs/FRAME-MOTION.md). The title keeps its speed: once a picture is
// finished, the wait until it is due is used to show others on the way to it. The rules and the shader
// steps are the shared ones of recomp-presentation-core. Everything runs on the thread that runs the GE.
#pragma once
#include <array>
#include <cstdint>

namespace Draw { class DrawContext; class Framebuffer; }
struct VirtualFramebuffer;

namespace PspllrFrameMotion {
// The selection asks for it and this device can do it. False costs nothing anywhere.
bool Active(Draw::DrawContext *draw);
inline bool active = false;  // The last answer, for the draw engine.

// One batch of the title's drawing into the current image, noticed before it is drawn.
struct Batch {
	bool clears = false;         // Clears the whole visible image.
	bool perspective = false;    // 3D.
	bool covers = false;         // 2D over the whole picture: a fade, a glow, a picture drawn back.
	bool opaque = false;
	uint32_t texture = 0;        // Its address, 0 for none.
};
void Notice(const Batch &batch);

struct Slot { double at; float phase; };
// The title shows a new picture. Returns how many go before it. `due` is 0 when it is late already.
int NextPicture(double due, double rate, uint32_t vblank);
Slot At(int slot);
// Makes that picture. Until ShowTitle() the display copy takes it instead of the title's.
bool Make(int slot);
void ShowTitle();
struct Image { Draw::Framebuffer *image = nullptr; int width = 0, height = 0; };
Image Shown(const VirtualFramebuffer *display);
void Presented(int slot, double at);
// Pictures were added to the last one, so repeating it in the meantime would only take their place.
bool Engaged();
void Shutdown();

// What was decided for every new picture, always kept while the feature is on.
struct Row {
	double due = 0, now = 0;
	uint32_t vblank = 0, makeNs = 0;
	int32_t lateNs = 0;  // The worst of its slots against its time.
	uint8_t fields = 0, reason = 0, planned = 0, shown = 0, scenes = 0, split = 0;
};
struct Ring { std::array<Row, 8192> rows{}; uint64_t count = 0; };
inline Ring ring;
extern const char *const Reasons[];
extern const int ReasonCount;
inline const char *unavailable = nullptr;  // Why this device cannot do it.
// Developer builds: writes the presented pictures that are kept to a folder. Returns their number.
inline int (*savePresented)(const char *folder) = nullptr;
}  // namespace PspllrFrameMotion
