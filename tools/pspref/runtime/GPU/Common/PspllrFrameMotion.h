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

namespace Draw { class DrawContext; class Framebuffer; class Texture; }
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
inline bool aside = false;      // One is being shown while the title is at something else: the same.

void Notice(const Batch &batch, int vertices);
// A draw of the title that is about to happen. Keeps what it draws over.
void BeforeDraw(const PspllrFrameReplay::Draw &draw);

// Visual Remix works on the title's new picture before those in between are planned, so its time counts as spent and
// the picture is ready when it is due.
bool Remixes();
void RemixTitle();
// The title shows a new picture. Returns how many go before it. `due` may have passed; 0 is no frame limit.
int NextPicture(double due, double rate, uint32_t vblank);
bool Make(int slot);
double Cost();                   // How long that takes here.
double Slack();                  // For so long after the title's is due they may still be made.
// How it is shown goes with it: its size, how much of that is on the screen, and its shape. By then the title may have
// begun another picture in the image it came from, which has the console's shape until wide 3D is drawn into it.
struct Image { Draw::Framebuffer *image = nullptr; int width = 0, height = 0; float right = 1, bottom = 1; double aspect = 0;
	Draw::Texture *remixed = nullptr; int remixedWidth = 0, remixedHeight = 0; };  // Visual Remix: shown in its place, whole.
Image Shown();                   // What the display copy takes instead of the title's, empty for its own.
void Presented(double at);       // That one was shown.
void PresentedTitle(double at);  // The title's own was shown when it was due.

// What is drawn for them, or copied, leaves the renderer's state to be set anew. The title may not notice: some of what
// is worked out when its next draw comes, the time that takes and whether it is clipped among it, is only worked out
// again when something is dirty, and would be at another moment without the feature. So the bits are owed, lent to the
// draw engine while it flushes, and what is left of them taken back.
extern uint64_t owed, lent;
void Disturbed(uint64_t title);  // Which bits were dirty before.
void Lend();
void TakeBack();
bool SameTexture();              // The title would not have looked at its texture again for this flush.

// The title runs in small steps for them. `stepped` when one has ended for no other reason and before stepUntil,
// in guest cycles, where the title would have been stopped without steps.
extern bool stepping, stepped;
extern uint64_t stepUntil;
// The host is about to take what is drawn so far. Which draws become one batch decides how they are rounded, so
// that has to be known when they are drawn again.
void Drain();
void TurnEnd();                  // GPUCommonHW::PspllrTurnEnd,
void Displayed();                // ::PspllrDisplayed,
void PaletteAgain();             // ::PspllrPaletteAgain
void AroundBatch(void (*run)(void *), void *with);  // and ::PspllrAroundBatch.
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

// Whatever is made, copied or shown for this feature has to leave everything the title's draws hang on as it was. Developer
// builds watch that: a fingerprint of it by field before and after, and one at the end of every turn of the title's, which
// can be laid beside that of a run without the feature. Other builds never set `watching`.
constexpr int StateFieldCount = 24;
extern const char *const StateFields[StateFieldCount];
using TitleState = std::array<uint32_t, StateFieldCount>;
enum Place { PlaceShow, PlaceSceneCopy, PlaceImageCopy, PlaceDecide, PlaceMake, PlaceHoldTitle, PlaceCheck, PlaceHostFrame, PlaceCount };
extern const char *const Places[PlaceCount];
inline bool watching = false;
class Watch {
public:
	explicit Watch(Place place) : place_(place), on_(watching) { if (on_) Look(before_); }
	~Watch() { if (on_) Compare(); }
	Watch(const Watch &) = delete;
	Watch &operator=(const Watch &) = delete;
private:
	static void Look(TitleState &out);
	void Compare();
	TitleState before_;
	Place place_;
	bool on_;
};
struct Leak { uint32_t vblank, fields; uint8_t place, first; };  // The fields that differ as bits, and the first.
struct Leaks { std::array<Leak, 1024> rows{}; uint64_t count = 0; std::array<uint64_t, PlaceCount> looked{}, differed{}; std::array<uint64_t, StateFieldCount> byField{}; };
inline Leaks leaks;
struct Turn { uint32_t vblank; TitleState state; };
inline std::vector<Turn> turns;  // 40960 of them once anything watches.
inline uint64_t turnCount = 0;
void NoteTurn();
inline void NoteHostFrame(bool twice) { ++leaks.looked[PlaceHostFrame]; leaks.differed[PlaceHostFrame] += twice; }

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
	uint8_t need = 0;        // And how many of those this one needed.
	uint32_t draws = 0, paired = 0, jumped = 0, matchNs = 0;
	uint32_t slid = 0;       // Of its 2D draws, those that are between two places too.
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
inline void (*dropPresented)() = nullptr;  // Lets go of them, while the device is there.
}  // namespace PspllrFrameMotion
