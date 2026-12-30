// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Core/Dialog/PspllrDialogGe.h"
#include <cstring>
#include "Common/Data/Encoding/Utf8.h"
#include "Common/File/VFS/VFS.h"
#include "Core/Reporting.h"
#include "Core/Util/PPGeDraw.h"

namespace PspllrDialog {

GeCanvas::~GeCanvas() { PPGeSetDefaultTexture(); }

void GeCanvas::Rect(float x, float y, float w, float h, uint32_t color) { PPGeDrawRect(x, y, x + w, y + h, color); }

void GeCanvas::Stamp(const std::string &key, const std::function<Mask()> &make, float x, float y, float w, float h, const uint32_t (&colors)[3]) {
	PPGeDrawMask("dialog/" + key, [&]() {
		const Mask mask = make();
		return PPGeMask{ mask.w, mask.h, mask.Stride(), mask.Pack() };
	}, x, y, w, h, colors);
}

void GeCanvas::Picture(const void *picture, float x, float y, float w, float h, uint32_t color) {
	PPGeImage *image = (PPGeImage *)picture;
	image->SetTexture();
	PPGeImageStyle style;
	style.color = color;
	PPGeDrawImage(x, y, w, h, 0, 0, 1, 1, image->Width(), image->Height(), style);
	// Masks need the usual texture format back.
	PPGeSetDefaultTexture();
}

const Fonts &DialogFonts() {
	static Fonts fonts;
	if (!fonts.Ready()) {
		std::vector<uint8_t> main, hangul;
		if (!g_VFS.ReadFileInto("osk/BIZUDPGothic-Bold.ttf", &main) || !g_VFS.ReadFileInto("osk/NanumGothic-Bold.ttf", &hangul) || !fonts.Load(std::move(main), std::move(hangul)))
			ERROR_LOG_REPORT_ONCE(dialogFonts, Log::sceUtility, "The system dialogs' fonts are missing from assets/osk");
	}
	return fonts;
}

Text FromTitle(const char *text, size_t size) { return ConvertUTF8ToUCS2(SanitizeUTF8(std::string(text, strnlen(text, size)))); }

}  // namespace PspllrDialog
