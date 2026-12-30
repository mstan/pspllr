// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// The picture and wording of PSPLLR's message dialog. No emulator types; what the buttons do stays in
// PSPMsgDialog.cpp.
#include "PspllrDialog.h"

namespace PspllrMessage {
using namespace PspllrDialog;

constexpr int kVisible = 8;
struct View {
	int language = JAPANESE;
	bool crossConfirms = false;
	uint32_t fade = 255;
	Text text;
	// Whether there is a text; otherwise only the buttons are named.
	bool shown = true;
	bool yesNo = false, ok = false;
	// 1 is yes.
	int yes = 1;
	bool enter = false, back = false;
	// The title's own names for the two buttons, or empty.
	Text enterName, backName;
	// The first line shown.
	int first = 0;
};
// How far `first` can go.
int LastFirst(const Fonts &fonts, const Text &text);
void Draw(Canvas &canvas, const Fonts &fonts, const View &view);
// What a title shows for an error code instead of its own text.
Text ErrorText(uint32_t code, int language);

}  // namespace PspllrMessage
