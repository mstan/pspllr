// SPDX-License-Identifier: GPL-3.0-only
// Connects the debug server to the running session. Included once by Headless.cpp, after its
// presentation functions, in developer builds. No title is named here.
#pragma once
#include "headless/PspllrDebugServer.h"
#include "headless/PspllrReviewWindow.h"
#include "Core/PspllrWideScene.h"
#include "Core/HLE/sceDisplay.h"
#include "Core/HW/Display.h"
#include "Core/MemMap.h"
#include "Core/MIPS/MIPS.h"
#include "GPU/GPU.h"
#include "retro_presentation/png.h"
#include <cstdlib>
#include <cstring>
#include <map>

namespace PspllrReview {

// The build id, and the parts of the selection a saved state's memory depends on: mod plans and the
// title's own switches. The pad, the sound and the picture quality may differ. So may widescreen when it
// comes from a wide scene file: the title computes its camera from it again for every picture.
static PspllrDebug::Identity Identity() {
	const auto &mods = PspllrMods::Get();
	std::string selection = "plans=" + PspllrMods::runtimePlanIdentity + ";widescreen=" + (mods.widescreen && !PspllrWideScene::Active ? "1" : "0");
	for (const auto &toggle : mods.titleToggles) selection += ";" + toggle.first + "=" + (toggle.second ? "1" : "0");
	return {PSPLLR_BUILD_ID, PSPLLR_BUILD_PROFILE, PPSSPP_GIT_VERSION, PspllrMods::Target, PSPLLR_INPUT_SHA256, selection, PspllrCpuPolicy::name};
}

static void AddWords(uint64_t &hash, const void *data, size_t words) {
	const uint8_t *at = static_cast<const uint8_t *>(data);
	for (size_t i = 0; i < words; ++i, at += 4) {
		uint32_t word;
		std::memcpy(&word, at, 4);
		hash = (hash ^ word) * 1099511628211ull;
	}
}
static constexpr uint64_t kHashStart = 14695981039346656037ull;

static uint64_t CpuDigest() {
	uint64_t hash = kHashStart;
	const auto add = [&hash](const void *data, size_t words) { AddWords(hash, data, words); };
	const auto &cpu = *currentMIPS;
	add(cpu.r, 32);
	add(cpu.f, 32);
	add(cpu.v, 128);
	add(cpu.vfpuCtrl, 16);
	const u32 rest[] = {cpu.pc, cpu.hi, cpu.lo, cpu.fcr31, cpu.fpcond};
	add(rest, 5);
	return hash;
}

class Session {
	GraphicsContext *graphics_;
	Draw::DrawContext *&draw_;
	const std::vector<AutoTestOptions::Press> &presses_;
	const double &elapsed_;
	std::unique_ptr<PspllrDebug::Server> server_;
	bool released_ = false, broken_ = false;
	// Pictures shown straight from the title's memory since the last load: address, contents, last change.
	struct Contents { uint64_t digest = 0, at = 0; bool changed = false; };
	std::map<u32, Contents> memory_;
	uint64_t memoryShown_ = 0;

	// A load empties the renderer's list of framebuffers, so one that is there was drawn since. A picture
	// without one is read from the title's memory: a processor or a decoder draws it, or it is the old
	// contents of a buffer nobody has drawn to yet. It counts as drawn once that memory has changed.
	PspllrDebug::Shown Shown() {
		auto *buffers = gpu ? gpu->GetFramebufferManagerCommon() : nullptr;
		if (!buffers) return {};
		const uint64_t now = (uint64_t)gpuStats.totals.numFlips;
		const VirtualFramebuffer *picture = buffers->GetDisplayVFB();
		if (!picture) picture = buffers->GetVFBAt(buffers->CurrentDisplayFramebufAddr());  // Inside a larger one.
		if (picture) {
			const uint64_t drawn = (uint64_t)picture->last_frame_render;
			return {(uint64_t)picture->last_frame_displayed == now && drawn < now, drawn};
		}
		const u32 address = buffers->DisplayFramebufAddr();
		const u32 bytes = 272 * (u32)std::abs((int)buffers->DisplayFramebufStride()) * (buffers->DisplayFramebufFormat() == GE_FORMAT_8888 ? 4 : 2);
		if (!address || !bytes || !Memory::IsValidRange(address, bytes)) return {};
		const auto known = memory_.find(address);
		if (known != memory_.end() && memoryShown_ == now) return {known->second.changed, known->second.at};
		memoryShown_ = now;
		uint64_t digest = kHashStart;
		AddWords(digest, Memory::GetPointerUnchecked(address), bytes / 4);
		if (known == memory_.end()) {
			memory_[address].digest = digest;
			return {};
		}
		Contents &memory = known->second;
		if (memory.digest != digest) memory = {digest, now ? now - 1 : 0, true};
		return {memory.changed, memory.at};
	}

	// Shows the display once more and turns the host frame over, as the main loop does after a guest
	// frame. No guest instruction runs. With a path, the finished picture is written before it goes out.
	bool Present(const std::string *path, PspllrDebug::Picture *size, std::string *error) {
		if (!gpu || !draw_) {
			if (error) *error = "there is no picture yet";
			return false;
		}
		const auto &layout = g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape);
		const bool dirty = gpu->CurFramebufferDirty();
		gpu->EndHostFrame();
		gpu->FlushPendingDrawing();
		gpu->Flush();
		gpu->SetCurFramebufferDirty(true);
		gpu->PrepareCopyDisplayToOutput(layout);
		draw_->BindFramebufferAsRenderTarget(draw_->GetPrimarySwapchain(), {Draw::RPAction::CLEAR, Draw::RPAction::DONT_CARE, Draw::RPAction::DONT_CARE}, "PSPLLR review");
		gpu->CopyDisplayToOutput(layout);
		const bool written = !path || Write(*path, *size, *error);
		EndDrawFrame(draw_);
		PspllrResizeSwapchain(graphics_);
		draw_->BeginFrame(Draw::DebugFlags::NONE);
		PspllrApplyFramePresentation(graphics_);
		gpu->BeginHostFrame(layout);
		gpu->SetCurFramebufferDirty(dirty);
		return written;
	}

	static bool Write(const std::string &path, PspllrDebug::Picture &size, std::string &error) {
		GPUDebugBuffer output;
		if (!gpu->GetOutputFramebuffer(output) || !output.GetStride() || !output.GetHeight()) {
			error = "the window's picture cannot be read";
			return false;
		}
		const u32 width = output.GetStride(), height = output.GetHeight();
		const std::vector<u32> pixels = TranslateDebugBufferToCompare(&output, width, height);
		if (pixels.size() != size_t(width) * height) {
			error = "the window's picture has an unknown format";
			return false;
		}
		FILE *file = File::OpenCFile(Path(path), "wb");
		if (!file) {
			error = "cannot write " + path;
			return false;
		}
		const auto sink = [](void *user, const void *data, size_t bytes) { return int(std::fwrite(data, 1, bytes, (FILE *)user) == bytes); };
		const bool encoded = rp_png_write_pixels_sink(sink, file, pixels.data(), (int)width, (int)height, width, 0) == 0;
		if ((std::fclose(file) != 0) | !encoded) {
			error = "cannot write " + path;
			return false;
		}
		size = {(int)width, (int)height};
		return true;
	}

	static SaveState::Callback Finished(PspllrDebug::Host::Done done) {
		return [done](SaveState::Status status, std::string_view message, std::string_view) {
			done(status != SaveState::Status::FAILURE, std::string(message));
		};
	}

public:
	Session(GraphicsContext *graphics, Draw::DrawContext *&draw, const std::vector<AutoTestOptions::Press> &presses, const double &elapsed)
		: graphics_(graphics), draw_(draw), presses_(presses), elapsed_(elapsed) {}

	bool Open() {
		PspllrDebug::Host host;
		host.identity = Identity();
		host.frame = [] { return (uint64_t)__DisplayGetNumVblanks(); };
		host.cycle = [] { return (uint64_t)CoreTiming::GetTicks(currentMIPS); };
		host.presented = [] { return (uint64_t)gpuStats.totals.numFlips; };
		host.shown = [this] { return Shown(); };
		host.cpuDigest = [] { return CpuDigest(); };
		host.scripted = [this] {
			if (!released_) for (const auto &press : presses_) if (elapsed_ < press.start + press.duration) return true;
			return false;
		};
		host.releaseInput = [this] {
			released_ = true;
			__CtrlUpdateButtons(0, CTRL_MASK_USER);
			__CtrlSetAnalogXY(CTRL_STICK_LEFT, 0.0f, 0.0f);
			__CtrlSetAnalogXY(CTRL_STICK_RIGHT, 0.0f, 0.0f);
		};
		host.hold = [](bool held) {
			if (held) PspllrWindow::ClearAudio();
			else __DisplaySetWasPaused();  // The time spent paused is not to be caught up.
		};
		host.capture = [this](const std::string &path, PspllrDebug::Picture &size, std::string &error) { return Present(&path, &size, &error); };
		host.saveState = [](const std::string &path, PspllrDebug::Host::Done done) { SaveState::Save(Path(path), -1, Finished(std::move(done))); };
		host.loadState = [this](const std::string &path, PspllrDebug::Host::Done done) {
			SaveState::Load(Path(path), -1, [this, done = Finished(std::move(done))](SaveState::Status status, std::string_view message, std::string_view metadata) {
				if (status != SaveState::Status::FAILURE) {
					broken_ = false;
					memory_.clear();
				} else if (SaveState::PollRestartNeeded()) {
					// Neither the state nor what was there before it is whole. Stay up, paused, and say so.
					broken_ = true;
					coreState = CORE_RUNNING_CPU;
				}
				done(status, message, metadata);
			});
		};
		host.broken = [this] { return broken_; };
		std::string error;
		server_ = PspllrDebug::Server::Open(std::move(host), error);
		if (!error.empty()) std::fprintf(stderr, "PSPLLR review: %s\n", error.c_str());
		return error.empty();
	}

	// The script of the session file no longer drives the pad.
	bool InputReleased() const { return released_; }

	// Between two guest slices, after the state queue.
	PspllrDebug::Next Poll() {
		if (!server_) return PspllrDebug::Next::Run;
		const auto next = server_->Poll();
		if (next == PspllrDebug::Next::Hold) {
			PspllrPathReport::frameRecord.start = 0;  // A pause is no frame's time.
			if (PspllrWindow::ReviewResizePending()) {
				Present(nullptr, nullptr, nullptr);  // Takes the new size,
				Present(nullptr, nullptr, nullptr);  // and fills it.
			}
			sleep_ms(4, "review-hold");
		}
		return next;
	}
};

// RECOMP_REVIEW_CONTROLLER replaces the saved choice for this process only.
static bool SelectController() {
	std::string id;
	const int found = PspllrDebug::Environment("RECOMP_REVIEW_CONTROLLER", id);
	if (!found) return true;
	PspllrDebug::Controller choice;
	if (found < 0 || !PspllrDebug::ParseController(id, choice)) return false;
	auto &selection = PspllrMods::selection;
	if (choice.kind == PspllrDebug::Controller::SDLDevice) {
		if (!PspllrMods::ControllerGUID(choice.guid) || !PspllrMods::ControllerText(choice.path, 1024)) return false;
		selection.inputSource = PspllrMods::InputSource::SDLController;
		selection.controllerGuid = choice.guid;
		selection.controllerPath = choice.path;
	} else if (choice.kind == PspllrDebug::Controller::XInput) {
		selection.inputSource = PspllrMods::InputSource::Gamepad;
		selection.gamepadIndex = choice.slot;
	} else {
		selection.inputSource = PspllrMods::InputSource::Keyboard;
	}
	return true;
}

static int ListControllers() {
	const auto devices = PspllrWindow::ReviewControllers();
	if (devices.empty()) {
		std::fprintf(stderr, "PSPLLR: this host cannot list its controllers\n");
		return 2;
	}
	std::printf("%s\n", PspllrDebug::ControllersJSON(devices).c_str());
	return 0;
}

}  // namespace PspllrReview
