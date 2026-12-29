// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// The dialog layer inside the runtime: its canvas over the GE, and the packaged fonts.
#include "Core/Dialog/PspllrDialog.h"

namespace PspllrDialog {

// Use between PPGeBegin and PPGeEnd. Pictures are PPGeImage pointers.
class GeCanvas : public Canvas {
public:
	~GeCanvas() override;
	void Rect(float x, float y, float w, float h, uint32_t color) override;
	void Stamp(const std::string &key, const std::function<Mask()> &make, float x, float y, float w, float h, const uint32_t (&colors)[3]) override;
	void Picture(const void *picture, float x, float y, float w, float h, uint32_t color) override;
};

// Read on first use. Dialogs still work, without text, when the files are missing.
const Fonts &DialogFonts();
// From text a title wrote, which may not be valid UTF-8.
Text FromTitle(const char *text, size_t size);

}  // namespace PspllrDialog
