// SPDX-License-Identifier: GPL-3.0-only
// The shipped debug server and its host binding (runtime/headless/PspllrDebugServer.*, PspllrReview.h)
// around a small deterministic guest, for tools/pspref/debug_server_test.py. The turn of the main
// loop is cut out of the runtime patch (review_turn.inc). Only the emulator is stood in for.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;

static std::string Setting(const char *name) { const char *value = std::getenv(name); return value ? value : ""; }

// ---- The guest: registers that depend on every frame and on the pad

struct MIPSState {
	u32 r[32];
	float f[32], v[128];
	u32 vfpuCtrl[16], pc, lo, hi, fcr31, fpcond;
};
struct Guest {
	MIPSState cpu;
	u64 frame, cycle;
};
static Guest guest{};
static MIPSState *currentMIPS = &guest.cpu;
static u32 pad = 0;
struct GPUStatistics { struct { int numFlips = 0; } totals; } gpuStats;

static void RunGuest() {
	++guest.frame;
	guest.cycle += 3703700;
	guest.cpu.r[4] = guest.cpu.r[4] * 1664525u + 1013904223u + pad;
	guest.cpu.v[3] = float(guest.frame);
	guest.cpu.pc = 0x08804000u + (guest.cpu.r[4] & 0xFFC);
	if (guest.frame % 2 == 0) ++gpuStats.totals.numFlips;
	std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

namespace CoreTiming { static u64 GetTicks(MIPSState *) { return guest.cycle; } }
static int __DisplayGetNumVblanks() { return int(guest.frame); }
static void __DisplaySetWasPaused() {}

enum { CTRL_STICK_LEFT, CTRL_STICK_RIGHT };
#define CTRL_MASK_USER 0xFFFFFFu
static void __CtrlUpdateButtons(u32 set, u32 clear) { pad = (pad & ~clear) | set; }
static void __CtrlSetAnalogXY(int, float, float) {}

// ---- The emulator's host side

enum CoreState { CORE_RUNNING_CPU, CORE_NEXTFRAME, CORE_POWERDOWN };
static CoreState coreState = CORE_RUNNING_CPU;
static void Core_Stop() { coreState = CORE_POWERDOWN; }
static double time_now_d() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static void sleep_ms(int ms, const char *) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

struct Path {
	std::string text;
	explicit Path(std::string_view value) : text(value) {}
};
namespace File {
static FILE *OpenCFile(const Path &path, const char *) { return _wfopen(std::filesystem::u8path(path.text).c_str(), L"wb"); }
}

struct AutoTestOptions {
	struct Press { double start, duration; u32 buttons; };
};
struct DisplayLayoutConfig {};
enum class DeviceOrientation { Landscape };
struct { DisplayLayoutConfig layout; const DisplayLayoutConfig &GetDisplayLayoutConfig(DeviceOrientation) const { return layout; } } g_Config;
class GraphicsContext {};
namespace Draw {
enum class RPAction { CLEAR, DONT_CARE };
struct RenderPass { RPAction color, depth, stencil; };
enum class DebugFlags { NONE };
struct DrawContext {
	int GetPrimarySwapchain() { return 0; }
	void BindFramebufferAsRenderTarget(int, const RenderPass &, const char *) {}
	void BeginFrame(DebugFlags) {}
};
}
struct GPUDebugBuffer {
	std::vector<u32> pixels;
	u32 GetStride() const { return 8; }
	u32 GetHeight() const { return 4; }
};
// What a capture must leave as it was.
static struct FakeGPU {
	bool hostFrame = true, dirty = true, drawn = false;
	bool CurFramebufferDirty() const { return dirty; }
	void SetCurFramebufferDirty(bool value) { dirty = value; }
	void EndHostFrame() { hostFrame = false; }
	void BeginHostFrame(const DisplayLayoutConfig &) { hostFrame = true; }
	void FlushPendingDrawing() {}
	void Flush() {}
	void PrepareCopyDisplayToOutput(const DisplayLayoutConfig &) {}
	void CopyDisplayToOutput(const DisplayLayoutConfig &) { drawn = true; dirty = false; }
	bool GetOutputFramebuffer(GPUDebugBuffer &out) {
		out.pixels.assign(32, 0xFF000000u | u32(guest.frame & 0xFFFFFF));  // 0xAARRGGBB
		return drawn;
	}
} fakeGPU, *gpu = &fakeGPU;
static std::vector<u32> TranslateDebugBufferToCompare(const GPUDebugBuffer *buffer, u32, u32) { return buffer->pixels; }
static void EndDrawFrame(Draw::DrawContext *) { fakeGPU.drawn = false; }
static void PspllrApplyFramePresentation(GraphicsContext *) {}

namespace PspllrWindow {
static void ClearAudio() {}
bool ReviewResizePending() { return false; }
std::vector<std::pair<std::string, std::string>> ReviewControllers() {
	return {{"keyboard", "Keyboard"}, {"sdl:030000|\\\\?\\hid#pad", "Pad \"one\""}, {"sdl:030000|\\\\?\\hid#pad", "the same again"}, {"xinput:1", " "}, {"other", "x"}};
}
}
namespace PspllrPathReport { static struct { u64 start = 1; } frameRecord; }
namespace PspllrCpuPolicy { static const char *const name = "contract"; }
#define PSPLLR_BUILD_ID Setting("CONTRACT_BUILD")
#define PSPLLR_BUILD_PROFILE "release"
#define PSPLLR_INPUT_SHA256 "0123"
static const char *PPSSPP_GIT_VERSION = "contract";
namespace PspllrMods {
enum class InputSource { Auto, Keyboard, Gamepad, Disabled, SDLController };
struct Selection {
	InputSource inputSource = InputSource::Auto;
	int gamepadIndex = 0;
	std::string controllerGuid, controllerPath;
	bool widescreen = false;
	std::map<std::string, bool> titleToggles;
};
static Selection selection;
static std::string runtimePlanIdentity;
static const char *Target = "contract-title";
static const Selection &Get() { return selection; }
static bool ControllerGUID(const std::string &text) { return text == "030000"; }
static bool ControllerText(const std::string &text, size_t limit) { return text.size() <= limit; }
}

// Queued work runs at the top of the loop, a load after a few turns, as the real one may.
namespace SaveState {
enum class Status { FAILURE, WARNING, SUCCESS };
typedef std::function<void(Status, std::string_view, std::string_view)> Callback;
static std::function<bool()> queued;
static bool needsRestart = false;
static bool PollRestartNeeded() { const bool value = needsRestart; needsRestart = false; return value; }
static void Save(const Path &path, int, Callback done) {
	queued = [path, done] {
		std::ofstream file(std::filesystem::u8path(path.text), std::ios::binary);
		file.write((const char *)&guest, sizeof guest);
		file.close();
		done(file ? Status::SUCCESS : Status::FAILURE, file ? "saved" : "no file", "");
		return true;
	};
}
static void Load(const Path &path, int, Callback done) {
	queued = [path, done, turns = 5]() mutable {
		if (--turns) return false;
		Guest next{};
		std::ifstream file(std::filesystem::u8path(path.text), std::ios::binary);
		file.read((char *)&next, sizeof next);
		if (file.gcount() == sizeof next) {
			guest = next;
			done(Status::SUCCESS, "loaded", "");
		} else {
			needsRestart = true;
			coreState = CORE_NEXTFRAME;
			done(Status::FAILURE, "the state is damaged", "");
		}
		return true;
	};
}
static void Process() {
	if (!queued) return;
	auto work = std::move(queued);
	queued = nullptr;
	if (!work()) queued = std::move(work);
}
}

#include "headless/PspllrReview.h"

int main(int argc, char **argv) {
	if (argc == 2 && !std::strcmp(argv[1], "--review-controllers")) return PspllrReview::ListControllers();
	if (!PspllrReview::SelectController()) return 2;
	PspllrMods::runtimePlanIdentity = Setting("CONTRACT_PLANS");
	const u64 last = std::strtoull(Setting("CONTRACT_FRAMES").c_str(), nullptr, 10);
	const double wallDeadline = time_now_d() + 60;
	std::vector<AutoTestOptions::Press> presses;
	if (!Setting("CONTRACT_PRESS").empty()) presses = {{0.1, 1000, 0x4000}, {0.2, 1000, 0x10}};
	double elapsed = 0;
	bool passed = true;
	GraphicsContext graphics;
	Draw::DrawContext context, *draw = &context;
	{
		PspllrReview::Session review(&graphics, draw, presses, elapsed);
		if (!review.Open()) { passed = false; Core_Stop(); }
		while (coreState == CORE_RUNNING_CPU) {
			SaveState::Process();
			bool scriptedInput = !presses.empty();
#include "review_turn.inc"
			elapsed = double(guest.frame) / 60;
			if (scriptedInput) for (const auto &press : presses) if (elapsed >= press.start) __CtrlUpdateButtons(press.buttons, 0);
			RunGuest();
			if (last && guest.frame >= last) Core_Stop();
		}
	}
	std::printf("{\"frame\":%llu,\"r4\":%u,\"pad\":%u,\"host_frame\":%d,\"source\":%d,\"slot\":%d,\"path\":%s}\n", (unsigned long long)guest.frame, guest.cpu.r[4],
		pad, int(fakeGPU.hostFrame), int(PspllrMods::selection.inputSource), PspllrMods::selection.gamepadIndex, PspllrDebug::Quote(PspllrMods::selection.controllerPath).c_str());
	return passed ? 0 : 1;
}
