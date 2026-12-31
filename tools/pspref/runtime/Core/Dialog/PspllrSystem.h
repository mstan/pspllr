// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// The picture and wording of PSPLLR's network, sign-in, web page and data install dialogs. No emulator
// types; what they do, and what their buttons do, stays in the donor's dialogs.
#include "PspllrDialog.h"

namespace PspllrSystem {
using namespace PspllrDialog;

enum class Screen { WlanOff, Joining, Addressing, Adhoc, NetworkFailed, SigningIn, Waiting, WebPage, NoWebPage, Installing, Count };
constexpr int kVisible = 8;
struct View {
	Screen screen = Screen::Waiting;
	// Below 0: the one of the request.
	int language = -1;
	bool crossConfirms = false;
	uint32_t fade = 255;
	// Counts frames, for the turning mark.
	uint32_t frame = 0;
	// The connection being made.
	Text connection, ssid;
	// Ad hoc: the channel, or 0 where the console picks one, and whether the player may leave.
	int channel = 0;
	bool leave = false;
	// What the network failed with.
	uint32_t code = 0;
	// The page a title asks for, whether it can be opened, and the first line shown.
	Text page;
	bool opens = false;
	int first = 0;
	// How much is installed.
	int percent = 0;
};
// How far `first` can go.
int LastFirst(const Fonts &fonts, const View &view);
void Draw(Canvas &canvas, const Fonts &fonts, const View &view);
// Every text of a language, for the tests.
Texts AllWords(int language);

}  // namespace PspllrSystem
