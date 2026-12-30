// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// PSPLLR's save-data dialog: what each button does on each screen, and the picture. No emulator
// types, so dialog_test.py can compile it alone. Reading and writing the memory stick, results and
// timing stay in PSPSaveDialog.cpp. Facts and sources are in runtime/README.md.
#include "PspllrDialog.h"

namespace PspllrSave {
using namespace PspllrDialog;

// Numbered as PSPSaveDialog::DisplayState, which saved states hold.
enum class Screen {
	None,
	SaveList, SaveAsk, SaveOver, Saving, Saved,
	LoadList, LoadAsk, Loading, Loaded, LoadNothing,
	DeleteList, DeleteAsk, Deleting, Deleted, DeleteNothing,
	SaveFailed, LoadFailed, DeleteFailed,
	Count
};
// Numbered as SceUtilitySavedataType; only the modes that show something.
enum Mode { LOAD = 2, SAVE = 3, LIST_LOAD = 4, LIST_SAVE = 5, LIST_DELETE = 6, LIST_ALL_DELETE = 7, DELETE_ONE = 10 };

struct Buttons { bool enter = false, back = false, left = false, right = false; };
struct State {
	Screen screen = Screen::None;
	int selected = 0;
	// 1 is yes.
	int yes = 1;
};
struct Facts {
	int mode = 0, count = 0;
	// Whether the selected entry holds data.
	bool exists = false;
};
struct Outcome {
	// Start the reading, writing or deleting that the new screen stands for.
	bool start = false;
	// Close the dialog, giving the title `result` if there is one.
	bool finish = false, hasResult = false;
	uint32_t result = 0;
	// The title goes on using the selected entry.
	bool keep = false;
};
constexpr uint32_t kSuccess = 0, kCancelled = 1, kLoadNoData = 0x80110307, kDeleteNoData = 0x80110347;
// One frame's buttons. The caller has already moved the selection of a list. Screens that wait for
// the memory stick take no buttons.
Outcome Step(State &state, const Buttons &buttons, const Facts &facts);

// Why something failed, from the result code.
enum class Reason { Unknown, Damaged, NoStick, Full, Protected, NoData };
Reason ReasonFor(uint32_t code);
// Said on its own line; empty for Unknown.
const char16_t *ReasonText(Reason reason, int language);

struct Date { int year = 2000, month = 1, day = 1, hour = 0, minute = 0; };
// As the console's settings have them: 0 is year first, 1 month first, 2 day first.
Text DateText(const Date &date, int order, bool twelveHours);

struct Slot {
	// The title's icon, for Canvas::Picture, and its size.
	const void *picture = nullptr;
	int w = 0, h = 0;
	bool empty = false, damaged = false;
};
struct View {
	int language = JAPANESE;
	bool crossConfirms = false;
	uint32_t fade = 255, frame = 0;
	std::vector<Slot> slots;
	// About the selected entry.
	Text title, saveTitle, detail;
	Date date;
	int64_t kilobytes = 0;
	int dateOrder = 0;
	bool twelveHours = false;
	Reason reason = Reason::Unknown;
};
void Draw(Canvas &canvas, const Fonts &fonts, const State &state, const View &view);
// Every text of a language, for the tests.
Texts AllWords(int language);

}  // namespace PspllrSave
