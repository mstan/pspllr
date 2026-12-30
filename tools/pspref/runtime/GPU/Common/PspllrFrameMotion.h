// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Pictures between a title's own (docs/FRAME-MOTION.md). The title keeps its speed: once a picture is
// finished, the wait until it is due is used to show others on the way to it. The rules and the shader
// steps are the shared ones of recomp-presentation-core. Everything runs on the thread that runs the GE.
#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include "GPU/Common/PspllrFrameMotionRules.h"

namespace Draw { class DrawContext; class Framebuffer; }
struct VirtualFramebuffer;
class GPUCommonHW;
namespace PspllrFrameReplay { class Recorder; }

namespace PspllrFrameMotion {
// The selection asks for it and this device can do it. False costs nothing anywhere.
bool Active(Draw::DrawContext *draw);
inline bool active = false;  // The last answer, for the draw engine.
inline GPUCommonHW *hardware = nullptr;  // The renderer, when it is one that draws with a graphics API.
inline PspllrFrameReplay::Recorder *recorder = nullptr;  // Set while pictures are kept to be drawn again.
inline bool redraws = true;     // Developer builds turn it off to look at the pictures that are worked out instead.
inline bool replaying = false;  // One is being drawn again: nothing of the title's may change.

void Notice(const Batch &batch);

struct Slot { double at; float phase; };
// The title shows a new picture. Returns how many go before it. `due` may have passed; 0 is no frame limit.
int NextPicture(double due, double rate, uint32_t vblank);
Slot At(int slot);
// Makes that picture. Until ShowTitle() the display copy takes it instead of the title's.
bool Make(int slot);
void ShowTitle();
struct Image { Draw::Framebuffer *image = nullptr; int width = 0, height = 0; };  // Without a size: like the title's image.
Image Shown(const VirtualFramebuffer *display);
void Presented(int slot, double at);
void PresentedTitle(double at);
// The scene of the title's last picture without its 2D, when the two could be told apart.
Image Scene();
// The title's last picture drawn again as it is, to compare the two. Empty when it was not drawn again.
Image Again();
const retro_frame_motion_veil &Veil();  // The flat fades over it.
// Pictures were added to the last one, so repeating it in the meantime would only take their place.
bool Engaged();
void Shutdown();

// What was decided for every new picture, always kept while the feature is on.
struct Row {
	double due = 0, now = 0;
	uint32_t vblank = 0, makeNs = 0;
	int32_t lateNs = 0;  // The worst of its slots against its time.
	int32_t titleLateNs = 0;  // The title's own picture against its time.
	uint8_t fields = 0, reason = 0, planned = 0, shown = 0, scenes = 0, split = 0;
	uint8_t drawn = 0;       // Its pictures in between are drawn again, not worked out from finished ones.
	uint8_t obstacle = 0;    // Why not: Obstacles.
	uint32_t draws = 0, paired = 0, jumped = 0, matchNs = 0;
	float step = 0;          // How far the scene moved, in screen widths.
};
struct Ring { std::array<Row, 8192> rows{}; uint64_t count = 0; };
inline Ring ring;
extern const char *const Reasons[];
extern const int ReasonCount;
extern std::vector<const char *> obstacles;  // The ones seen, by number. The first is none.
inline const char *unavailable = nullptr;  // Why this device cannot do it.
// Developer builds: writes the presented pictures that are kept to a folder. Returns their number.
inline int (*savePresented)(const char *folder) = nullptr;
}  // namespace PspllrFrameMotion
