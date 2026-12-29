// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Plays the button handling of one version of PSPSaveDialog.cpp and PSPMsgDialog.cpp, cut out of
// the source by dialog_test.py, and prints what a title could notice. The donor's version and ours
// have to print the same. Everything the handling touches is stood in for here.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include "PspllrMessage.h"
#include "PspllrSave.h"

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef int64_t s64;
typedef u32 u32_le;
typedef s32 s32_le;
#include "cut_types.inc"

// ---- What the dialogs call

template <class... A> void PPGeDrawRect(A &&...) {}
template <class... A> void PPGeDrawImage(A &&...) {}
template <class... A> void PPGeDrawText(A &&...) {}
template <class... A> void PPGeDrawTextWrapped(A &&...) {}
template <class... A> void PPGeScissor(A &&...) {}
template <class... A> void LogNothing(A &&...) {}
inline void PPGeScissorReset() {}
inline void PPGeSetDefaultTexture() {}
inline void PPGeBegin() {}
inline void PPGeEnd() {}
enum { PPGE_LINE_WRAP_WORD };
inline void PPGeMeasureText(float *w, float *h, std::string_view, float, int = 0, float = 0) { if (w) *w = 10; if (h) *h = 10; }
#define ERROR_LOG_REPORT(...)
enum class PPGeAlign { BOX_CENTER, BOX_HCENTER };
struct PPGeStyle { float scale = 1; u32 color = 0; bool hasShadow = false; };
struct PPGeImageStyle { u32 color = 0; };
struct Words {
	std::string_view T(std::string_view key, std::string_view = "") { return key; }
	const char *T_cstr(const char *key, const char *) { return key; }
};
enum class I18NCat { DIALOG };
inline Words *GetI18NCategory(I18NCat) { static Words words; return &words; }
inline int UTF8StringNonASCIICount(std::string_view) { return 0; }
inline std::string_view StringViewFromFixedSizeField(std::string_view text) { return text; }
template <size_t N> void truncate_cpy(char (&to)[N], const std::string &from) { snprintf(to, N, "%s", from.c_str()); }
struct ImageID { explicit ImageID(const char *) {} ImageID() {} };
struct { int iIOTimingMethod = 0, iDateFormat = 0, iTimeFormat = 0; } g_Config;
enum { IOTIMING_HOST = 2 };

static u32 g_held, g_pressed;
inline u32 __CtrlPeekButtons() { return g_held; }
inline u32 __CtrlReadLatch() { return g_pressed; }
// The title's memory: one request.
static u8 g_guest[2048];
static int g_written;
namespace Memory {
inline u32 ReadUnchecked_U32(u32) { u32 v; memcpy(&v, g_guest, 4); return v; }
inline const u8 *GetPointerRangeOrException(u32, u32) { return g_guest; }
inline bool IsValid4AlignedAddress(u32) { return true; }
inline void Memcpy(void *to, u32, u32 size) { memcpy(to, g_guest, size); }
inline void Memcpy(u32, const void *from, u32 size, const char *) { memcpy(g_guest, from, size); ++g_written; }
}
namespace PspllrDialog {
const Fonts &DialogFonts() { static Fonts fonts; return fonts; }
Text FromTitle(const char *text, size_t size) { return Text(text, text + strnlen(text, size)); }
}

struct pspUtilityDialogCommon { u32_le size, language, buttonSwap; s32_le result; };
enum class UtilityDialogType { SAVEDATA, MSG };

class PSPDialog {
public:
	enum DialogStatus { SCE_UTILITY_STATUS_NONE, SCE_UTILITY_STATUS_INITIALIZE, SCE_UTILITY_STATUS_RUNNING, SCE_UTILITY_STATUS_FINISHED, SCE_UTILITY_STATUS_SHUTDOWN };
	enum DialogStockButton { DS_BUTTON_NONE, DS_BUTTON_OK, DS_BUTTON_CANCEL };
	virtual ~PSPDialog() = default;
	virtual pspUtilityDialogCommon *GetCommonParam() = 0;
	DialogStatus GetStatus() { return status; }
	DialogStatus ReadStatus() const { return status; }
	void ChangeStatus(DialogStatus to, int) { status = pendingStatus = to; }
	void ChangeStatusInit(int) { ChangeStatus(SCE_UTILITY_STATUS_RUNNING, 0); }
	void ChangeStatusShutdown(int) { ChangeStatus(SCE_UTILITY_STATUS_SHUTDOWN, 0); }
	int CheckRequest(u32, std::initializer_list<u32>) { return 0; }
	void InitCommon() { UpdateCommon(); }
	void StartDraw() {}
	void EndDraw() {}
	template <class... A> void DisplayButtons(A &&...) {}
	PPGeStyle FadedStyle(PPGeAlign, float) { return {}; }
	PPGeImageStyle FadedImageStyle() { return {}; }
	u32 CalcFadedColor(u32 c) const { return c; }
	void UpdateCommon();
	void UpdateButtons();
	bool IsFadingOut() const;
	bool IsButtonPressed(int checkButton);
	bool IsButtonHeld(int checkButton, int &framesHeld, int framesHeldThreshold = 30, int framesHeldRepeatRate = 10);
	void StartFade(bool fadeIn_);
	void UpdateFade(int animSpeed);
	virtual void FinishFadeOut();

	DialogStatus status = SCE_UTILITY_STATUS_NONE, pendingStatus = SCE_UTILITY_STATUS_NONE;
	unsigned int lastButtons = 0, buttons = 0;
	float fadeTimer = 0;
	bool isFading = false, fadeIn = false;
	u32 fadeValue = 0;
	ImageID okButtonImg, cancelButtonImg;
	int okButtonFlag = 0, cancelButtonFlag = 0, yesnoChoice = 0;
	float scrollPos_ = 0;
	int framesUpHeld_ = 0, framesDownHeld_ = 0;
};
#define FADE_TIME 0.2
#include "cut_base.inc"

// ---- The save-data dialog

struct Picture { bool IsValid() { return true; } void SetTexture() {} int Width() { return 144; } int Height() { return 80; } };
struct SaveFileInfo { s64 size = 0; int idx = 0; bool broken = false; Picture *texture = nullptr; };
struct SceUtilitySavedataParam { pspUtilityDialogCommon common; u32_le mode, dataSize; };
struct SavedataParam {
	std::vector<SaveFileInfo> entries;
	int counted = 0, selected = -1;
	SceUtilitySavedataParam *request = nullptr;
	int GetFilenameCount() { return counted; }
	const SaveFileInfo &GetFileInfo(int i) { return entries.at(i); }
	int GetFileInfoCount() const { return (int)entries.size(); }
	SceUtilitySavedataParam *GetPspParam() { return request; }
	int SetPspParam(SceUtilitySavedataParam *p) { request = p; return 0; }
	void SetSelectedSave(int i) { selected = i; }
	void ClearSFOCache() {}
};

class PSPSaveDialog : public PSPDialog {
public:
	int Update(int animSpeed);
	pspUtilityDialogCommon *GetCommonParam() override { return &request.common; }
#include "cut_save_members.inc"
	void StartIOThread() { ++started; ioThreadStatus = SAVEIO_PENDING; }
	bool FinishIO(bool wait) {
		if (ioThreadStatus == SAVEIO_PENDING && !wait && ioLeft-- > 0) return false;
		if (ioThreadStatus == SAVEIO_DONE) return true;
		ioThreadStatus = SAVEIO_DONE;
		if (display == DS_NONE) { request.common.result = ioFails ? 0x80110321 : 0; return true; }
		if (display == DS_LOAD_LOADING) { request.common.result = ioFails ? 0x80110306 : 0; display = ioFails ? DS_LOAD_FAILED : DS_LOAD_DONE; }
		else if (display == DS_SAVE_SAVING) {
			display = ioFails ? DS_SAVE_FAILED : DS_SAVE_DONE;
			if (!ioFails) param.entries.at(currentSelectedSave).size = 5000;
		} else {
			if (!ioFails) {
				request.common.result = 0;
				// A list without empty entries gets shorter; the entry of a single-save mode stays.
				if (param.counted > 0) --param.counted;
				if (request.mode != 10) param.entries.erase(param.entries.begin() + currentSelectedSave);
				else param.entries[0].size = 0;
			}
			display = ioFails ? DS_DELETE_FAILED : DS_DELETE_DONE;
		}
		return true;
	}
	enum SaveIOStatus { SAVEIO_NONE, SAVEIO_PENDING, SAVEIO_DONE };
	SaveIOStatus ioThreadStatus = SAVEIO_NONE;
	DisplayState display = DS_NONE;
	SavedataParam param;
	SceUtilitySavedataParam request{}, originalRequest{};
	u32 requestAddr = 0, frame_ = 0;
	int currentSelectedSave = 0, started = 0, ioLeft = 0;
	bool ioFails = false;
	std::mutex paramLock;
};
const static int SAVEDATA_SHUTDOWN_DELAY_US = 2000;
#include "cut_save.inc"

// ---- The message dialog

#include "cut_message_types.inc"
const static int MSG_INIT_DELAY_US = 300000;
class PSPMsgDialog : public PSPDialog {
public:
	int Init(unsigned int paramAddr);
	int Update(int animSpeed);
	int Abort();
	pspUtilityDialogCommon *GetCommonParam() override { return &messageDialog.common; }
#include "cut_message_members.inc"
	u32 flag = 0;
	int framesRun_ = 0;
	pspMessageDialog messageDialog{};
	int messageDialogAddr = 0;
	char msgText[512]{};
};
#include "cut_message.inc"

// ---- The play

static u32 g_seed;
static u32 Next() { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 17; g_seed ^= g_seed << 5; return g_seed; }
static u32 Roll(u32 n) { return (Next() >> 8) % n; }
static uint64_t g_hash;
static bool g_dump;
static void Note(const std::string &text) {
	for (char c : text) g_hash = (g_hash ^ (u8)c) * 1099511628211ull;
	if (g_dump) puts(text.c_str());
}
static void Press() {
	static const u32 used[] = {CTRL_CIRCLE, CTRL_CROSS, CTRL_LEFT, CTRL_RIGHT, CTRL_UP, CTRL_DOWN, CTRL_UP, CTRL_DOWN};
	const u32 before = g_held;
	// Buttons stay down for a while, or up.
	if (Roll(6) == 0) {
		g_held = 0;
		for (int i = (int)Roll(5) - 2; i >= 0; --i) g_held |= used[Roll(8)];
	}
	g_pressed = g_held & ~before;
}
template <class... A> static std::string Format(const char *format, A... a) { char text[256]; snprintf(text, sizeof(text), format, a...); return text; }
static std::string Look(PSPSaveDialog &d) {
	return Format("%d %d %d | %d %d %d %u | %d %x %d %d", (int)d.display, d.currentSelectedSave, d.yesnoChoice, (int)d.status, d.isFading, d.fadeIn, d.fadeValue, d.started, d.request.common.result, d.param.selected, g_written);
}
static void Open(PSPSaveDialog &d, int mode, int entries, int counted, u32 full, bool cross) {
	d.request.common = {(u32)sizeof(d.request), 0, cross, 0};
	d.request.mode = mode;
	for (int i = 0; i < entries; ++i) { SaveFileInfo e; e.size = full >> i & 1 ? 4096 : 0; e.idx = i + 10; d.param.entries.push_back(e); }
	d.param.counted = counted;
	d.param.request = &d.request;
	d.originalRequest = d.request;
	memcpy(g_guest, &d.request, sizeof(d.request));
	d.status = d.pendingStatus = PSPDialog::SCE_UTILITY_STATUS_RUNNING;
	d.yesnoChoice = 1;
	d.UpdateCommon();
	d.StartFade(true);
	g_written = 0;
}
static int Shows(int mode) { return mode == 2 || mode == 4 ? 1 : mode == 3 || mode == 5 ? 0 : 2; }

int main(int argc, char **argv) {
	const std::string what = argc > 1 ? argv[1] : "";
	const int only = argc > 2 ? atoi(argv[2]) : -1;
	static const int modes[] = {2, 3, 4, 5, 6, 7, 10};
	if (what == "steps") {
		// One update from every screen with every combination of buttons.
		for (int screen = 1; screen <= 18; ++screen) for (int mode : modes) {
			g_hash = 14695981039346656037ull;
			int cases = 0, moved = 0;
			for (int entries = 1; entries <= 3; ++entries) for (int counted = entries == 1 ? 0 : entries; counted <= entries; ++counted) for (int selected = 0; selected < entries; ++selected)
			for (u32 full = 0; full < 1u << entries; ++full) for (int yes = 0; yes < 2; ++yes) for (int fade = 0; fade < 3; ++fade) for (int cross = 0; cross < 2; ++cross) for (u32 b = 0; b < 64; ++b) {
				PSPSaveDialog d;
				Open(d, mode, entries, counted, full, cross);
				d.display = (PSPSaveDialog::DisplayState)screen;
				d.currentSelectedSave = selected;
				d.yesnoChoice = yes;
				d.ioThreadStatus = PSPSaveDialog::SAVEIO_PENDING;
				d.ioLeft = 1;
				if (fade) d.StartFade(fade == 1);
				d.fadeTimer = fade == 2 && b % 7 == 0 ? 0.19f : 0.05f;
				g_held = g_pressed = (b & 1 ? CTRL_CIRCLE : 0) | (b & 2 ? CTRL_CROSS : 0) | (b & 4 ? CTRL_LEFT : 0) | (b & 8 ? CTRL_RIGHT : 0) | (b & 16 ? CTRL_UP : 0) | (b & 32 ? CTRL_DOWN : 0);
				d.Update(1);
				const std::string look = Look(d);
				Note(look);
				++cases;
				moved += (int)d.display != screen;
			}
			printf("%d %d %d %d %016llx\n", screen, mode, cases, moved, (unsigned long long)g_hash);
		}
		return 0;
	}
	int visited[19] = {}, results[4] = {};
	for (int n = 0; n < 4000; ++n) {
		if (only >= 0 && n != only && what == "save") g_dump = false; else g_dump = only >= 0;
		g_seed = 0x9E3779B9u * (n + 1) | 1;
		g_hash = 14695981039346656037ull;
		g_held = g_pressed = 0;
		int updates = 0;
		if (what == "save") {
			PSPSaveDialog d;
			const int mode = modes[Roll(7)], listed = mode >= 4 && mode <= 7;
			const int entries = listed ? 1 + Roll(12) : 1;
			const u32 full = mode == 5 || !listed ? Next() : ~0u;
			Open(d, mode, entries, listed ? entries : full & 1, full, Roll(2));
			const bool any = d.param.entries[0].size != 0, fails = Roll(4) == 0;
			typedef PSPSaveDialog D;
			d.display = mode == 2 ? any ? D::DS_LOAD_CONFIRM : D::DS_LOAD_NODATA : mode == 3 ? any ? D::DS_SAVE_CONFIRM_OVERWRITE : D::DS_SAVE_CONFIRM : mode == 4 ? D::DS_LOAD_LIST_CHOICE : mode == 5 ? D::DS_SAVE_LIST_CHOICE
				: mode == 10 ? any ? D::DS_DELETE_CONFIRM : D::DS_DELETE_NODATA : D::DS_DELETE_LIST_CHOICE;
			if (d.display == D::DS_SAVE_CONFIRM_OVERWRITE || d.display == D::DS_DELETE_CONFIRM) d.yesnoChoice = 0;
			d.currentSelectedSave = Roll(entries);
			for (; updates < 2000 && d.status == PSPDialog::SCE_UTILITY_STATUS_RUNNING; ++updates) {
				Press();
				const int before = d.started;
				const auto shown = d.display;
				d.Update(1 + Roll(2));
				if (d.started != before) { d.ioLeft = Roll(20); d.ioFails = fails && Roll(2); }
				Note(Look(d));
				++visited[shown];
			}
			const u32 result = d.request.common.result;
			++results[result == 0 ? 0 : result == 1 ? 1 : 2];
			printf("%d %d %d %s %016llx\n", n, mode, updates, Look(d).c_str(), (unsigned long long)g_hash);
		} else {
			PSPMsgDialog d;
			static const u32 sizes[] = {SCE_UTILITY_MSGDIALOG_SIZE_V1, SCE_UTILITY_MSGDIALOG_SIZE_V2, SCE_UTILITY_MSGDIALOG_SIZE_V3};
			pspMessageDialog m{};
			m.common = {sizes[Roll(3)], 0, Roll(2), 0};
			m.type = Roll(5) == 0 ? 0 : 1;
			m.errorNum = Roll(3) ? 0x80110306 : 5;
			snprintf(m.string, sizeof(m.string), "text");
			static const u32 bits[] = {1, 2, 0x10, 0x20, 0x80, 0x100, 0x10, 0x200};
			for (u32 i = Roll(5); i > 0; --i) m.options |= bits[Roll(Roll(8) ? 7 : 8)];
			memcpy(g_guest, &m, sizeof(m));
			g_written = 0;
			d.Init(0);
			const int abort = Roll(4) == 0 ? Roll(40) : -1;
			for (; updates < 600 && d.status == PSPDialog::SCE_UTILITY_STATUS_RUNNING; ++updates) {
				Press();
				if (updates == abort) d.Abort();
				d.Update(1);
				memcpy(&m, g_guest, sizeof(m));
				Note(Format("%d %x %d | %d %d %d %u | %x %x %d", (int)d.status, d.flag, d.yesnoChoice, d.framesRun_, d.isFading, d.fadeIn, d.fadeValue, m.result, m.buttonPressed, g_written));
			}
			++results[m.buttonPressed & 3];
			printf("%d %d %x %x %x %016llx\n", n, updates, d.flag, m.result, m.buttonPressed, (unsigned long long)g_hash);
		}
	}
	printf("results %d %d %d %d screens", results[0], results[1], results[2], results[3]);
	for (int v : visited) printf(" %d", v);
	printf("\n");
}
