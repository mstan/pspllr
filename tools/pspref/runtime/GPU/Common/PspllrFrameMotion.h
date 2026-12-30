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
namespace PspllrFrameReplay { class Recorder; struct Draw; }

namespace PspllrFrameMotion {
// The selection asks for it and this device can do it. False costs nothing anywhere.
bool Active(Draw::DrawContext *draw);
inline bool active = false;  // The last answer, for the draw engine.
inline GPUCommonHW *hardware = nullptr;  // The renderer, when it is one that draws with a graphics API.
inline PspllrFrameReplay::Recorder *recorder = nullptr;  // Set while pictures are kept to be drawn again.
inline bool redraws = true;     // Developer builds turn it off to look at the pictures that are worked out instead.
inline bool replaying = false;  // One is being drawn again: nothing of the title's may change.

void Notice(const Batch &batch);
// A draw of the title that is about to happen. Keeps what it draws over.
void BeforeDraw(const PspllrFrameReplay::Draw &draw);

// The title shows a new picture. Returns how many go before it. `due` may have passed; 0 is no frame limit.
int NextPicture(double due, double rate, uint32_t vblank);
bool Make(int slot);
double Cost();                   // How long that takes here.
struct Image { Draw::Framebuffer *image = nullptr; int width = 0, height = 0; };  // Without a size: like the title's image.
Image Shown();                   // What the display copy takes instead of the title's, empty for its own.
void Presented(double at);       // That one was shown.
void PresentedTitle(double at);  // The title's own was shown when it was due.

// The title runs in small steps for them.
extern bool stepping;
// The host is about to take what is drawn so far. Which draws become one batch decides how they are rounded, so
// that has to be known when they are drawn again.
void Drain();
bool MidBatch();                 // Better not now.
// Pictures wait here for their time, in order. Where the wait before the title's is due is too short for the ones
// before it, the title's own are held too and everything is shown a field or more later, up to one interval of the
// title's.
struct Held { double at = 0; float phase = 0; bool title = false; Image image; bool depth = false; int w = 0, h = 0; uint64_t row = 0; uint32_t vblank = 0; };
void Hold(int slot);             // The one that Make made.
bool HoldTitle();                // False when the title's own is to be shown when it is due.
const Held *Next();              // The earliest, null when there is none.
// When that is, or 0. A long list of the title's asks between two batches, where nothing of it is left to draw,
// and calls the host then.
extern double nextAt;
bool Due();
extern void (*showNext)();
void ShowHeld();                 // Until Release() the display copy takes that one.
void Release();
// The scene of the title's last picture without its 2D, when the two could be told apart.
Image Scene();
// The title's last picture drawn again as it is, to compare the two. Empty when it was not drawn again.
Image Again();
// That picture of the title's itself, and how many pixels the two differ in.
Image Original();
void Compared(int differ);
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
	uint8_t wanted = 0;      // How many there would be with time enough.
	uint8_t delay = 0;       // Fields that the title's own is shown after it was due.
	uint32_t draws = 0, paired = 0, jumped = 0, matchNs = 0;
	int32_t differ = -1;     // Developer builds: pixels of the title's picture drawn again as it is that are not the same.
	float step = 0;          // How far the scene moved, in screen widths.
};
struct Ring { std::array<Row, 8192> rows{}; uint64_t count = 0; };
inline Ring ring;
// And every picture that was shown.
struct Show { double at, wanted; float phase; uint32_t vblank; };  // phase 1 is the title's own.
struct Shows { std::array<Show, 16384> rows{}; uint64_t count = 0; };
inline Shows shows;
extern const char *const Reasons[];
extern const int ReasonCount;
extern std::vector<const char *> obstacles;  // The ones seen, by number. The first is none.
inline const char *unavailable = nullptr;  // Why this device cannot do it.
// Developer builds: writes the presented pictures that are kept to a folder. Returns their number.
inline int (*savePresented)(const char *folder) = nullptr;
}  // namespace PspllrFrameMotion
