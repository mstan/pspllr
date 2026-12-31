// SPDX-License-Identifier: GPL-3.0-only
// Shows the pictures between a title's own in the wait before the next one is due. Included once by
// Headless.cpp, after its presentation functions.
#pragma once
#include <algorithm>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <mutex>
#include "Core/FrameTiming.h"
#include "Core/HLE/sceDisplay.h"
#include "GPU/Common/PspllrFrameMotion.h"
#include "retro_presentation/png.h"
#if PSPLLR_REVIEW && defined(_WIN32)
#include <d3d11.h>
#include <wrl/client.h>
#include "Common/GPU/OpenGL/GLCommon.h"
extern void (*PspllrBeforeSwap)();
#endif

namespace PspllrMotionHost {
inline int lastFlips = -1, repeats = 0;
#if PSPLLR_REVIEW
// Also without the feature, to have something to compare with. Off where time is measured.
inline const bool watched = PspllrFrameMotion::watching = std::getenv("PSPLLR_NO_STATE_WATCH") == nullptr;
#endif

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
	return rate > 0 ? std::min(rate, (double)PspllrMods::PresentationSelection::HighestRate) : 60.0;
}

// Developer builds keep the last presented pictures when PSPLLR_PRESENTED_PICTURES names their number
// at the start. They are written when the debugger asks (pspllr.motion.pictures).
struct Kept { char kind; float phase; u32 vblank; double at; u32 width, height; std::vector<u32> pixels; retro_frame_motion_veil veil; };
inline std::deque<Kept> kept;
// And of every presented picture its hash, to compare whole runs.
struct Digest { u32 vblank; char kind; u64 hash; u32 width, height; };
inline std::vector<Digest> digests;
inline std::mutex digestLock;  // OpenGL adds to them on the thread that shows the window.
inline void AddDigest(u32 vblank, char kind, const u32 *pixels, u32 width, u32 height) {
	u64 hash = u64(width) << 32 | height;
	for (size_t i = 0, n = size_t(width) * height; i < n; ++i) hash = (hash ^ (pixels[i] & 0x00FFFFFF)) * 0x100000001B3ull;
	std::lock_guard<std::mutex> guard(digestLock);
	digests.push_back({vblank, kind, hash, width, height});
}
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
inline bool Write(const char *folder, std::ofstream &index, int n, const Kept &picture) {
	char name[64];
	std::snprintf(name, sizeof(name), "%04d-%u-%c.png", n, picture.vblank, picture.kind);
	FILE *file = File::OpenCFile(Path(std::string(folder)) / name, "wb");
	if (!file) return false;
	const auto sink = [](void *user, const void *data, size_t bytes) { return int(std::fwrite(data, 1, bytes, (FILE *)user) == bytes); };
	const bool encoded = rp_png_write_pixels_sink(sink, file, picture.pixels.data(), (int)picture.width, (int)picture.height, picture.width, 0) == 0;
	if ((std::fclose(file) != 0) | !encoded) return false;
	char row[200];
	const auto &veil = picture.veil;  // Of the scene, for the picture after it.
	std::snprintf(row, sizeof(row), "%s,%c,%.4f,%u,%.6f,%.5f,%.5f,%.5f,%.5f\n", name, picture.kind, picture.phase, picture.vblank, picture.at,
		veil.color[0], veil.color[1], veil.color[2], veil.left);
	index << row;
	return true;
}
#if PSPLLR_REVIEW && defined(_WIN32)
// The same without waiting for the graphics card: with PSPLLR_PRESENTED_RING the window's last pictures stay on it,
// each copied right before it is shown, and are read only when they are saved. Direct3D 11.
struct Shown { Microsoft::WRL::ComPtr<ID3D11Texture2D> image; Kept picture; };
inline std::vector<Shown> ring;
inline size_t shownCount = 0;
inline const size_t ringSize = [] { const char *text = std::getenv("PSPLLR_PRESENTED_RING"); return text ? (size_t)std::clamp(std::atoi(text), 0, 2000) : 0; }();
inline ID3D11DeviceContext *ringContext = nullptr;
inline bool KeepShown(Draw::DrawContext *draw, char kind, float phase, u32 vblank) {
	if (!ringSize || GetGPUBackend() != GPUBackend::DIRECT3D11) return false;
	auto *window = (ID3D11Texture2D *)draw->GetNativeObject(Draw::NativeObject::BACKBUFFER_COLOR_TEX);
	auto *device = (ID3D11Device *)draw->GetNativeObject(Draw::NativeObject::DEVICE);
	ringContext = (ID3D11DeviceContext *)draw->GetNativeObject(Draw::NativeObject::CONTEXT);
	if (!window || !device || !ringContext) return false;
	if (ring.empty()) ring.resize(ringSize);
	auto &next = ring[shownCount % ringSize];
	D3D11_TEXTURE2D_DESC wanted, has{};
	window->GetDesc(&wanted);
	wanted.Usage = D3D11_USAGE_DEFAULT;
	wanted.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	wanted.CPUAccessFlags = wanted.MiscFlags = 0;
	if (next.image) next.image->GetDesc(&has);
	if ((has.Width != wanted.Width || has.Height != wanted.Height || has.Format != wanted.Format) &&
		FAILED(device->CreateTexture2D(&wanted, nullptr, next.image.ReleaseAndGetAddressOf()))) return false;
	ringContext->CopyResource(next.image.Get(), window);
	next.picture = {kind, phase, vblank ? vblank : (u32)__DisplayGetNumVblanks(), time_now_d(), wanted.Width, wanted.Height, {}, PspllrFrameMotion::Veil()};
	++shownCount;
	return true;
}
inline int SaveShown(const char *folder) {
	std::ofstream index(std::string(folder) + "/presented.csv", std::ios::binary);
	index << "file,kind,phase,vblank,at,red,green,blue,left\n";
	int n = 0;
	for (size_t i = shownCount > ringSize ? shownCount - ringSize : 0; i < shownCount; ++i) {
		auto &shown = ring[i % ringSize];
		D3D11_TEXTURE2D_DESC desc;
		shown.image->GetDesc(&desc);
		desc.Usage = D3D11_USAGE_STAGING;
		desc.BindFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		Microsoft::WRL::ComPtr<ID3D11Device> device;
		Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
		D3D11_MAPPED_SUBRESOURCE map;
		ringContext->GetDevice(device.GetAddressOf());
		if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.GetAddressOf()))) return n;
		ringContext->CopyResource(staging.Get(), shown.image.Get());
		if (FAILED(ringContext->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return n;
		Kept picture = shown.picture;
		const bool rgba = desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM;
		picture.pixels.resize(size_t(desc.Width) * desc.Height);
		for (u32 y = 0; y < desc.Height; ++y) {
			const u32 *from = (const u32 *)((const u8 *)map.pData + size_t(y) * map.RowPitch);
			for (u32 x = 0; x < desc.Width; ++x) {
				const u32 c = from[x];
				picture.pixels[size_t(y) * desc.Width + x] = 0xFF000000 | (rgba ? (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF) : c & 0xFFFFFF);
			}
		}
		ringContext->Unmap(staging.Get(), 0);
		if (!Write(folder, index, n, picture)) return n;
		++n;
	}
	return n;
}
#else
inline constexpr size_t ringSize = 0;
#endif
inline int Save(const char *folder) {
	std::ofstream index(std::string(folder) + "/presented.csv", std::ios::binary);
	index << "file,kind,phase,vblank,at,red,green,blue,left\n";
	std::ofstream all(std::string(folder) + "/digests.csv", std::ios::binary);
	std::lock_guard<std::mutex> guard(digestLock);
	for (const auto &d : digests) all << d.vblank << ',' << d.kind << ',' << d.hash << ',' << d.width << ',' << d.height << '\n';
	int n = 0;
	for (const auto &picture : kept) {
		if (!Write(folder, index, n, picture)) return n;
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
	AddDigest(picture.vblank, kind, picture.pixels.data(), picture.width, picture.height);
	if (!Capacity()) return true;
	if (kept.size() >= Capacity()) kept.pop_front();
	kept.push_back(std::move(picture));
	return true;
}
// The image that the display copy takes from.
inline void ReadSource(Draw::DrawContext *draw, char kind, float phase, u32 vblank) {
	const auto *display = gpu ? gpu->GetFramebufferManagerCommon()->GetDisplayVFB() : nullptr;
	auto shown = PspllrFrameMotion::Shown();
	if (!shown.image && display) shown.image = display->fbo;
	if (shown.image) draw->GetFramebufferDimensions(shown.image, &shown.width, &shown.height);
	if (shown.image) Read(draw, shown.image, shown.width, shown.height, false, kind, phase, vblank);
}
// Reading a picture back submits what is recorded so far, which can hide a fault. With PSPLLR_SHOWN_DIGESTS every
// picture is hashed without that: OpenGL's window by the thread that shows it, right before it does, and on the
// others the image that was shown, once it was, when nothing of the next frame is recorded.
#if PSPLLR_REVIEW
inline const bool tapped = std::getenv("PSPLLR_SHOWN_DIGESTS") != nullptr;
#else
inline constexpr bool tapped = false;
#endif
struct Label { char kind; u32 vblank; int width, height; };
inline std::deque<Label> labels;
inline void BeforePresent(Draw::DrawContext *draw, char kind, u32 vblank) {
	if (!tapped) return;
	PspllrFrameMotion::savePresented = &Save;
#if PSPLLR_REVIEW && defined(_WIN32)
	if (GetGPUBackend() != GPUBackend::OPENGL) return;
	Label label{kind, vblank};
	draw->GetFramebufferDimensions(draw->GetPrimarySwapchain(), &label.width, &label.height);
	std::lock_guard<std::mutex> guard(digestLock);
	labels.push_back(label);
	PspllrBeforeSwap = [] {
		Label next;
		{
			std::lock_guard<std::mutex> guard(digestLock);
			if (labels.empty()) return;
			next = labels.front();
			labels.pop_front();
		}
		if (next.width <= 0 || next.height <= 0) return;
		static std::vector<u32> pixels;
		pixels.resize(size_t(next.width) * next.height);
		GLint image = 0, buffer = 0, align = 4;
		glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &image);
		glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
		glGetIntegerv(GL_PACK_ALIGNMENT, &align);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
		glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
		glPixelStorei(GL_PACK_ALIGNMENT, 4);
		glReadPixels(0, 0, next.width, next.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
		glPixelStorei(GL_PACK_ALIGNMENT, align);
		glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, image);
		AddDigest(next.vblank, next.kind, pixels.data(), next.width, next.height);
	};
#endif
}
// In the device's next frame, before anything is recorded in it.
inline void AfterPresent(Draw::DrawContext *draw, char kind, u32 vblank) {
#if defined(_WIN32)
	if (GetGPUBackend() == GPUBackend::OPENGL) return;
#endif
	if (tapped) ReadSource(draw, kind, 1.0f, vblank);
}
// kind: B between two of the title's, T the title's, R the title's again, S the scene of a T before its 2D,
// N a T drawn again as it is, O the title's own image where the two differ.
inline void Keep(Draw::DrawContext *draw, char kind, float phase, u32 vblank = 0) {
#if PSPLLR_REVIEW && defined(_WIN32)
	if (KeepShown(draw, kind, phase, vblank)) {
		PspllrFrameMotion::savePresented = &SaveShown;
		PspllrFrameMotion::dropPresented = [] { ring = {}; };
		return;
	}
#endif
	if (!Capacity()) return;
	PspllrFrameMotion::savePresented = &Save;
	int width = 0, height = 0;
	draw->GetFramebufferDimensions(draw->GetPrimarySwapchain(), &width, &height);
	if (width <= 0 || height <= 0) return;
	// Vulkan gives nothing of its window back. What goes into it is the next best.
	if (!Read(draw, draw->GetPrimarySwapchain(), width, height, GetGPUBackend() == GPUBackend::OPENGL, kind, phase, vblank)) ReadSource(draw, kind, phase, vblank);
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

// A host frame of the renderer's has begun. Two in one frame of the device's: the second writes over what the first recorded.
inline void Began(Draw::DrawContext *draw) {
	static int last = -1;
	if (!draw || !PspllrFrameMotion::watching) return;
	PspllrFrameMotion::NoteHostFrame(draw->GetFrameCount() == last);
	last = draw->GetFrameCount();
}

// Shows what the display copy takes at the moment, at its time. Within a host frame of the renderer, and leaves
// another one open: a picture that is drawn again needs its buffers.
inline void Put(Draw::DrawContext *draw, char kind, float phase, double at, u32 vblank) {
	using namespace Draw;
	const auto &layout = g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape);
	const bool dirty = gpu->CurFramebufferDirty();
	gpu->PrepareCopyDisplayToOutput(layout);
	draw->BindFramebufferAsRenderTarget(draw->GetPrimarySwapchain(), {RPAction::CLEAR, RPAction::DONT_CARE, RPAction::DONT_CARE}, "PSPLLR between");
	gpu->CopyDisplayToOutput(layout);
	Keep(draw, kind, phase, vblank);
	BeforePresent(draw, kind, vblank);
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
	// While pictures are held every one goes out here, so a new window size has to be taken up here too.
	PspllrRenderers::Ready();
	PspllrResizeSwapchain(PSP_CoreParameter().graphicsContext);
	draw->BeginFrame(Draw::DebugFlags::NONE);
	AfterPresent(draw, kind, vblank);
	gpu->BeginHostFrame(layout);
	Began(draw);
	gpu->SetCurFramebufferDirty(dirty);
}
// The title may be anywhere in its picture. Its list may have stopped in the middle of a batch: where a batch ends
// decides how it is rounded, and that may not hang on the time here, so it is left as it is.
inline void PutHeld(Draw::DrawContext *draw) {
	PspllrFrameMotion::AroundBatch([](void *draw) {
		const auto held = *PspllrFrameMotion::Next();
		PspllrFrameMotion::ShowHeld();
		Put((Draw::DrawContext *)draw, held.title ? 'T' : 'B', held.phase, held.at, held.vblank);
		PspllrFrameMotion::Release();
	}, draw);
}
// Between two time slices of the title: shows the held picture whose time has come.
inline void Pump(Draw::DrawContext *draw) {
	const double now = time_now_d() + 0.0002;
	const auto *held = PspllrFrameMotion::Next();
	if (held && held->at <= now) PutHeld(draw);
}
inline Draw::DrawContext *showOn = nullptr;
// The next turn of the title's in small steps while pictures wait for their time. It ends where it would have: what
// the title drew is taken there. The host's own step after this one finds it ended.
inline void RunWithHeld(Draw::DrawContext *draw) {
	if (coreState != CORE_RUNNING_CPU) return;
	const u64 end = CoreTiming::GetTicks(currentMIPS) + usToCycles(1000000 / 60), step = usToCycles(250);
	PspllrPathReport::frameRecord.Stage(1);
	PspllrFrameMotion::stepUntil = end;
	while (true) {
		const u64 now = CoreTiming::GetTicks(currentMIPS);
		const int left = end > now ? (int)(end - now) : 0;
		if (!PspllrFrameMotion::Next() || (u64)left <= step) {
			PSP_RunLoopFor(left);
			break;
		}
		PspllrFrameMotion::stepping = true;
		PspllrFrameMotion::stepped = false;
		PSP_RunLoopFor((int)step);
		PspllrFrameMotion::stepping = false;
		// Anything else that ended it ends the whole.
		if (!PspllrFrameMotion::stepped || coreState != CORE_NEXTFRAME) break;
		coreState = CORE_RUNNING_CPU;
		PspllrPathReport::frameRecord.Stage(0);
		Pump(draw);
		PspllrPathReport::frameRecord.Stage(1);
	}
	PspllrPathReport::frameRecord.Stage(0);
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
	if (PspllrFrameMotion::Remixes()) {
		// One whose time comes meanwhile goes first.
		if (const auto *held = PspllrFrameMotion::Next(); held && held->at < time_now_d() + PspllrFrameMotion::Cost()) PutHeld(draw);
		PspllrFrameMotion::RemixTitle();
	}
	const int count = PspllrFrameMotion::NextPicture(due, Rate(), vblank);
	for (int i = 0; i < count; ++i) {
		// One whose time comes before the next is made goes first.
		if (const auto *held = PspllrFrameMotion::Next(); held && held->at < time_now_d() + PspllrFrameMotion::Cost()) PutHeld(draw);
		// The title has to go on. What there is no time for is left out.
		if (due > 0 && time_now_d() > due + PspllrFrameMotion::Slack()) break;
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
