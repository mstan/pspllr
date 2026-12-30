// SPDX-License-Identifier: GPL-3.0-only
// Shows the pictures between a title's own in the wait before the next one is due. Included once by
// Headless.cpp, after its presentation functions.
#pragma once
#include <cstdlib>
#include <deque>
#include <fstream>
#include "Core/FrameTiming.h"
#include "Core/HLE/sceDisplay.h"
#include "GPU/Common/PspllrFrameMotion.h"
#include "retro_presentation/png.h"

namespace PspllrMotionHost {
inline int lastFlips = -1, repeats = 0;

// The title has shown a new picture since the last call.
inline bool NewPicture() {
#if PSPLLR_REVIEW
	static const bool redraws = std::getenv("PSPLLR_NO_REDRAW") == nullptr;
	PspllrFrameMotion::redraws = redraws;
#endif
	const int flips = gpuStats.totals.numFlips;
	const bool fresh = flips != lastFlips;
	lastFlips = flips;
	if (fresh) repeats = 0;
	return fresh;
}
// A repeated picture is left out only while the title keeps drawing new ones.
inline bool Repeats() { return PspllrFrameMotion::Engaged() && ++repeats <= 4; }

inline double Rate() {
	const int wanted = PspllrMods::Get().frameInterpolation;
	double rate = wanted > 0 ? wanted : PspllrWindow::RefreshRate();
#if PSPLLR_REVIEW
	// Developer builds: the rate of a display that is not here.
	static const double pretended = [] { const char *text = std::getenv("PSPLLR_DISPLAY_RATE"); return text ? std::atof(text) : 0.0; }();
	if (wanted < 0 && pretended > 0) rate = pretended;
#endif
	return rate > 0 ? rate : 60.0;
}

// Developer builds keep the last presented pictures when PSPLLR_PRESENTED_PICTURES names their number
// at the start. They are written when the debugger asks (pspllr.motion.pictures).
struct Kept { char kind; float phase; u32 vblank; double at; u32 width, height; std::vector<u32> pixels; retro_frame_motion_veil veil; };
inline std::deque<Kept> kept;
inline size_t Capacity() {
#if PSPLLR_REVIEW
	static const size_t capacity = [] {
		const char *text = std::getenv("PSPLLR_PRESENTED_PICTURES");
		return text ? (size_t)std::clamp(std::atoi(text), 0, 600) : 0;
	}();
	return capacity;
#else
	return 0;
#endif
}
inline int Save(const char *folder) {
	std::ofstream index(std::string(folder) + "/presented.csv", std::ios::binary);
	index << "file,kind,phase,vblank,at,red,green,blue,left\n";
	int n = 0;
	for (const auto &picture : kept) {
		char name[64];
		std::snprintf(name, sizeof(name), "%04d-%u-%c.png", n, picture.vblank, picture.kind);
		FILE *file = File::OpenCFile(Path(std::string(folder)) / name, "wb");
		if (!file) return n;
		const auto sink = [](void *user, const void *data, size_t bytes) { return int(std::fwrite(data, 1, bytes, (FILE *)user) == bytes); };
		const bool encoded = rp_png_write_pixels_sink(sink, file, picture.pixels.data(), (int)picture.width, (int)picture.height, picture.width, 0) == 0;
		if ((std::fclose(file) != 0) | !encoded) return n;
		char row[200];
		const auto &veil = picture.veil;  // Of the scene, for the picture after it.
		std::snprintf(row, sizeof(row), "%s,%c,%.4f,%u,%.6f,%.5f,%.5f,%.5f,%.5f\n", name, picture.kind, picture.phase, picture.vblank, picture.at,
			veil.color[0], veil.color[1], veil.color[2], veil.left);
		index << row;
		++n;
	}
	return n;
}
inline bool Read(Draw::DrawContext *draw, Draw::Framebuffer *image, int width, int height, bool flipped, char kind, float phase, u32 vblank = 0) {
	using namespace Draw;
	const bool bgra = draw->PreferredFramebufferReadbackFormat(image) == DataFormat::B8G8R8A8_UNORM;
	GPUDebugBuffer output;
	output.Allocate(width, height, bgra ? GPU_DBG_FORMAT_8888_BGRA : GPU_DBG_FORMAT_8888, flipped);
	if (!draw->CopyFramebufferToMemory(image, Aspect::COLOR_BIT, 0, 0, width, height, bgra ? DataFormat::B8G8R8A8_UNORM : DataFormat::R8G8B8A8_UNORM,
			output.GetData(), width, ReadbackMode::BLOCK, "presented picture")) return false;
	Kept picture{kind, phase, vblank ? vblank : (u32)__DisplayGetNumVblanks(), time_now_d(), (u32)width, (u32)height, {}, PspllrFrameMotion::Veil()};
	picture.pixels = TranslateDebugBufferToCompare(&output, picture.width, picture.height);
	if (picture.pixels.size() != size_t(width) * height) return false;
	if (kept.size() >= Capacity()) kept.pop_front();
	kept.push_back(std::move(picture));
	return true;
}
// kind: B between two of the title's, T the title's, R the title's again, S the scene of a T before its 2D,
// N a T drawn again as it is, O the title's own image where the two differ.
inline void Keep(Draw::DrawContext *draw, char kind, float phase, u32 vblank = 0) {
	if (!Capacity()) return;
	PspllrFrameMotion::savePresented = &Save;
	int width = 0, height = 0;
	draw->GetFramebufferDimensions(draw->GetPrimarySwapchain(), &width, &height);
	if (width <= 0 || height <= 0) return;
	if (!Read(draw, draw->GetPrimarySwapchain(), width, height, GetGPUBackend() == GPUBackend::OPENGL, kind, phase, vblank)) {
		// Vulkan gives nothing of its window back. What goes into it is the next best.
		const auto *display = gpu->GetFramebufferManagerCommon()->GetDisplayVFB();
		auto shown = PspllrFrameMotion::Shown();
		if (!shown.image && display) shown.image = display->fbo;
		if (shown.image && !shown.width) draw->GetFramebufferDimensions(shown.image, &shown.width, &shown.height);
		if (shown.image) Read(draw, shown.image, shown.width, shown.height, false, kind, phase, vblank);
	}
	draw->BindFramebufferAsRenderTarget(draw->GetPrimarySwapchain(), {Draw::RPAction::KEEP, Draw::RPAction::DONT_CARE, Draw::RPAction::DONT_CARE}, "PSPLLR window");
}
// The title's new picture: its scene, and the check that it can be drawn again to the last bit.
inline void KeepTitle(Draw::DrawContext *draw) {
	if (!Capacity()) return;
	if (const auto scene = PspllrFrameMotion::Scene(); scene.image) Read(draw, scene.image, scene.width, scene.height, false, 'S', 1.0f);
	const auto again = PspllrFrameMotion::Again();
	if (!again.image || !Read(draw, again.image, again.width, again.height, false, 'N', 1.0f)) return;
	const auto pixels = kept.back().pixels;
	const auto original = PspllrFrameMotion::Original();
	if (!original.image || original.width != again.width || original.height != again.height || !Read(draw, original.image, original.width, original.height, false, 'O', 1.0f)) return;
	int differ = 0;
	for (size_t i = 0; i < pixels.size(); ++i) differ += ((pixels[i] ^ kept.back().pixels[i]) & 0x00FFFFFF) != 0;
	if (!differ) kept.pop_back();
	PspllrFrameMotion::Compared(differ);
}

// Shows what the display copy takes at the moment, at its time. Within a host frame of the renderer, and leaves
// another one open: a picture that is drawn again needs its buffers.
inline void Put(Draw::DrawContext *draw, char kind, float phase, double at, u32 vblank) {
	using namespace Draw;
	const auto &layout = g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape);
	const bool dirty = gpu->CurFramebufferDirty();
	// The title may be drawing its next picture into what is on display. That one is still to be noticed.
	auto *display = gpu->GetFramebufferManagerCommon()->GetDisplayVFB();
	const bool drawn = display && display->dirtyAfterDisplay, reallyDrawn = display && display->reallyDirtyAfterDisplay;
	gpu->PrepareCopyDisplayToOutput(layout);
	if (display) { display->dirtyAfterDisplay = drawn; display->reallyDirtyAfterDisplay = reallyDrawn; }
	draw->BindFramebufferAsRenderTarget(draw->GetPrimarySwapchain(), {RPAction::CLEAR, RPAction::DONT_CARE, RPAction::DONT_CARE}, "PSPLLR between");
	gpu->CopyDisplayToOutput(layout);
	Keep(draw, kind, phase, vblank);
	g_frameTiming.ComputePresentMode(draw, false);
	gpu->EndHostFrame();
	draw->EndFrame();
	const double now = time_now_d();
	if (now < at) WaitUntil(now, at, "between");
	PspllrFrameMotion::Presented(time_now_d());
	{
		PspllrPathReport::Wait waiting(PspllrPathReport::frameRecord.present);
		draw->Present(g_frameTiming.PresentMode());
	}
	draw->BeginFrame(Draw::DebugFlags::NONE);
	gpu->BeginHostFrame(layout);
	gpu->SetCurFramebufferDirty(dirty);
}
inline void PutHeld(Draw::DrawContext *draw) {
	const auto held = *PspllrFrameMotion::Next();
	PspllrFrameMotion::ShowHeld();
	Put(draw, held.title ? 'T' : 'B', held.phase, held.at, held.vblank);
	PspllrFrameMotion::Release();
}
// Between two time slices of the title: shows the held picture whose time has come.
inline void Pump(Draw::DrawContext *draw) {
	const double now = time_now_d() + 0.0002;
	const auto *held = PspllrFrameMotion::Next();
	if (!held || held->at > now) return;
	// The list asks by itself where it leaves nothing to draw. That comes soon.
	if (PspllrFrameMotion::MidBatch() && held->at > now - 0.002) return;
	PspllrFrameMotion::Drain();
	gpu->FlushPendingDrawing();
	gpu->Flush();
	// It may have been shown in the middle of that.
	if (PspllrFrameMotion::Next() == held) PutHeld(draw);
}
inline Draw::DrawContext *showOn = nullptr;
// Runs the title in small steps while pictures wait for their time.
inline void RunWithHeld(Draw::DrawContext *draw) {
	while (PspllrFrameMotion::Next() && coreState == CORE_RUNNING_CPU) {
		PspllrPathReport::frameRecord.Stage(1);
		const int field = __DisplayGetNumVblanks(), flips = gpuStats.totals.numFlips;
		PspllrFrameMotion::stepping = true;
		PSP_RunLoopFor((int)usToCycles(250));
		PspllrFrameMotion::stepping = false;
		PspllrPathReport::frameRecord.Stage(0);
		if (coreState != CORE_RUNNING_CPU && coreState != CORE_NEXTFRAME) return;
		Pump(draw);
		// A step ends as a frame does. Only a field or a picture of the title's is one.
		if (field == __DisplayGetNumVblanks() && flips == gpuStats.totals.numFlips) coreState = CORE_RUNNING_CPU;
	}
}
// Shows the held pictures up to a time, each when it is due.
inline void Wait(Draw::DrawContext *draw, double until) {
	for (const auto *held = PspllrFrameMotion::Next(); held && held->at < until + 0.0005; held = PspllrFrameMotion::Next()) PutHeld(draw);
}

// Returns whether the title's own picture is held too, so that nothing is left to show now.
inline bool ShowBetween(Draw::DrawContext *draw) {
	const double due = g_frameTiming.Due();
	const u32 vblank = (u32)__DisplayGetNumVblanks();
	const bool dirty = gpu->CurFramebufferDirty();
	showOn = draw;
	PspllrFrameMotion::showNext = [] { PutHeld(showOn); };
	const int count = PspllrFrameMotion::NextPicture(due, Rate(), vblank);
	for (int i = 0; i < count; ++i) {
		// One whose time comes before the next is made goes first.
		if (const auto *held = PspllrFrameMotion::Next(); held && held->at < time_now_d() + PspllrFrameMotion::Cost()) PutHeld(draw);
		// The title has to go on. What there is no time for is left out.
		if (due > 0 && time_now_d() > due) break;
		if (!PspllrFrameMotion::Make(i)) break;
		gpu->SetCurFramebufferDirty(dirty);
		PspllrFrameMotion::Hold(i);
	}
	KeepTitle(draw);
	const bool held = PspllrFrameMotion::HoldTitle();
	Wait(draw, due);
	// Without a delay nothing goes behind the title's own.
	if (!held) while (PspllrFrameMotion::Next()) { PspllrFrameMotion::ShowHeld(); PspllrFrameMotion::Release(); }
	gpu->SetCurFramebufferDirty(dirty);
	return held;
}
}  // namespace PspllrMotionHost
