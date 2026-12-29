// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Draws PspllrOsk::Keyboard with the shared dialog layer.
#include "PspllrOsk.h"

namespace PspllrOsk {

constexpr float kFieldSize = 15;
struct View {
	Text title;
	bool crossConfirms = false;
	uint32_t fade = 255;
	// Counts displayed frames, for the cursor.
	uint32_t frame = 0;
};
void Draw(Canvas &canvas, const Fonts &fonts, const Keyboard &keyboard, const View &view);

}  // namespace PspllrOsk
