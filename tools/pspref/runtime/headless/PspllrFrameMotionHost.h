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
	const double rate = wanted > 0 ? wanted : PspllrWindow::RefreshRate();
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
inline void Read(Draw::DrawContext *draw, Draw::Framebuffer *image, int width, int height, bool flipped, char kind, float phase) {
	using namespace Draw;
	const bool bgra = draw->PreferredFramebufferReadbackFormat(image) == DataFormat::B8G8R8A8_UNORM;
	GPUDebugBuffer output;
	output.Allocate(width, height, bgra ? GPU_DBG_FORMAT_8888_BGRA : GPU_DBG_FORMAT_8888, flipped);
	if (!draw->CopyFramebufferToMemory(image, Aspect::COLOR_BIT, 0, 0, width, height, bgra ? DataFormat::B8G8R8A8_UNORM : DataFormat::R8G8B8A8_UNORM,
			output.GetData(), width, ReadbackMode::BLOCK, "presented picture")) return;
	Kept picture{kind, phase, (u32)__DisplayGetNumVblanks(), time_now_d(), (u32)width, (u32)height, {}, PspllrFrameMotion::Veil()};
	picture.pixels = TranslateDebugBufferToCompare(&output, picture.width, picture.height);
	if (picture.pixels.size() != size_t(width) * height) return;
	if (kept.size() >= Capacity()) kept.pop_front();
	kept.push_back(std::move(picture));
}
// kind: B between two of the title's, T the title's, R the title's again, S the scene of a T before its 2D,
// N a T drawn again as it is.
inline void Keep(Draw::DrawContext *draw, char kind, float phase) {
	if (!Capacity()) return;
	PspllrFrameMotion::savePresented = &Save;
	int width = 0, height = 0;
	draw->GetFramebufferDimensions(draw->GetPrimarySwapchain(), &width, &height);
	if (width <= 0 || height <= 0) return;
	if (kind == 'T') {
		if (const auto scene = PspllrFrameMotion::Scene(); scene.image) Read(draw, scene.image, scene.width, scene.height, false, 'S', phase);
		if (const auto again = PspllrFrameMotion::Again(); again.image) Read(draw, again.image, again.width, again.height, false, 'N', phase);
	}
	Read(draw, draw->GetPrimarySwapchain(), width, height, GetGPUBackend() == GPUBackend::OPENGL, kind, phase);
	draw->BindFramebufferAsRenderTarget(draw->GetPrimarySwapchain(), {Draw::RPAction::KEEP, Draw::RPAction::DONT_CARE, Draw::RPAction::DONT_CARE}, "PSPLLR window");
}

// Within a host frame of the renderer: a picture that is drawn again needs its buffers.
inline void ShowBetween(Draw::DrawContext *draw) {
	using namespace Draw;
	const auto &layout = g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape);
	const bool dirty = gpu->CurFramebufferDirty();
	const int count = PspllrFrameMotion::NextPicture(g_frameTiming.Due(), Rate(), (u32)__DisplayGetNumVblanks());
	for (int i = 0; i < count && PspllrFrameMotion::Make(i); ++i) {
		const auto slot = PspllrFrameMotion::At(i);
		gpu->SetCurFramebufferDirty(dirty);
		gpu->PrepareCopyDisplayToOutput(layout);
		draw->BindFramebufferAsRenderTarget(draw->GetPrimarySwapchain(), {RPAction::CLEAR, RPAction::DONT_CARE, RPAction::DONT_CARE}, "PSPLLR between");
		gpu->CopyDisplayToOutput(layout);
		Keep(draw, 'B', slot.phase);
		g_frameTiming.ComputePresentMode(draw, false);
		gpu->EndHostFrame();
		draw->EndFrame();
		const double now = time_now_d();
		if (now < slot.at) WaitUntil(now, slot.at, "between");
		PspllrFrameMotion::Presented(i, time_now_d());
		{
			PspllrPathReport::Wait waiting(PspllrPathReport::frameRecord.present);
			draw->Present(g_frameTiming.PresentMode());
		}
		draw->BeginFrame(Draw::DebugFlags::NONE);
		gpu->BeginHostFrame(layout);
	}
	PspllrFrameMotion::ShowTitle();
	gpu->SetCurFramebufferDirty(dirty);
}
}  // namespace PspllrMotionHost
