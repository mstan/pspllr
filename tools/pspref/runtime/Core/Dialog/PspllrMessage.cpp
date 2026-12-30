// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// All shapes are computed, and all text comes from the title and the strings below and in the
// save dialog. No firmware image, font or string is used.
#include "PspllrMessage.h"
#include <cstdio>
#include "PspllrSave.h"

namespace PspllrMessage {

static constexpr float kWidth = 372;

int LastFirst(const Fonts &fonts, const Text &text) { return !fonts.Ready() ? 0 : std::max(0, (int)Wrap(fonts, text, kNoticeSize, kWidth).size() - kVisible); }

void Draw(Canvas &canvas, const Fonts &fonts, const View &v) {
	const Painter p{canvas, fonts, v.fade, Rgb(0, 0, 0)};
	p.Rect(0, 0, 480, 272, Rgb(172, 178, 200, 192));
	if (!fonts.Ready()) return;
	const Common &common = CommonWords(v.language);
	Notice notice;
	notice.left = 40;
	notice.right = 440;
	notice.lines = Wrap(fonts, v.text, kNoticeSize, kWidth);
	notice.block = true;
	notice.visible = kVisible;
	notice.first = v.first;
	if (v.yesNo) { notice.answers = {common.yes, common.no}; notice.chosen = v.yes ? 0 : 1; }
	else if (v.ok) notice.answers = {common.ok};
	if (v.shown) DrawNotice(p, notice);
	DrawPrompts(p, v.crossConfirms, !v.enter ? Text() : v.enterName.empty() ? Text(common.enter) : v.enterName, !v.back ? Text() : v.backName.empty() ? Text(common.back) : v.backName);
}

Text ErrorText(uint32_t code, int language) {
	static const char16_t *const words[LANGUAGES] = {u"エラーが起きました。", u"Something went wrong.", u"Un problème est survenu.", u"Ha ocurrido un error.", u"Es gab einen Fehler.",
		u"Qualcosa non ha funzionato.", u"Er ging iets mis.", u"Surgiu um problema.", u"Что-то пошло не так.", u"오류가 발생했습니다.", u"Something went wrong.", u"Something went wrong."};
	const PspllrSave::Reason reason = PspllrSave::ReasonFor(code);
	char number[16];
	snprintf(number, sizeof(number), "(%08X)", code);
	const std::string s = number;
	return (reason == PspllrSave::Reason::Unknown ? Text(InLanguage(words, language)) : Text(PspllrSave::ReasonText(reason, language))) + u"\n" + Text(s.begin(), s.end());
}

}  // namespace PspllrMessage
