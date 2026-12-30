// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// What PSPLLR's own system dialogs are drawn with: fonts, shapes, and the parts the dialogs
// share. No emulator types: everything reaches the screen through Canvas, so the runtime's GE
// and the rendering tests' software canvas show the same picture.
// Colours are 0xAABBGGRR, as the GE takes them; positions are in the 480x272 frame.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace PspllrDialog {

typedef std::u16string Text;
typedef std::vector<Text> Texts;

// sceUtility language numbers.
enum Language { JAPANESE, ENGLISH, FRENCH, SPANISH, GERMAN, ITALIAN, DUTCH, PORTUGUESE, RUSSIAN, KOREAN, CHINESE_T, CHINESE_S, LANGUAGES };
// A language mod's choice for these dialogs, or -1. The title's request keeps the language it was
// written for, and the title is not told: only the dialogs' own wording and keyboard pages follow.
inline int shownLanguage = -1;
inline int Shown(int requested) { return shownLanguage < 0 ? requested : shownLanguage; }
// Languages without wording of their own, and unknown numbers, read English.
template <class T> const T &InLanguage(const T (&words)[LANGUAGES], int language) { return words[language >= 0 && language < LANGUAGES ? language : (int)ENGLISH]; }

inline std::string Utf8(const Text &text) {
	std::string out;
	for (char16_t c : text) {
		if (c < 0x80) out += (char)c;
		else if (c < 0x800) { out += (char)(0xc0 | c >> 6); out += (char)(0x80 | (c & 63)); }
		else { out += (char)(0xe0 | c >> 12); out += (char)(0x80 | (c >> 6 & 63)); out += (char)(0x80 | (c & 63)); }
	}
	return out;
}

// Text and outlines are drawn this many times larger than they are shown.
constexpr int kDetail = 2;
// Coverage, 0-255.
struct Mask {
	int w = 0, h = 0;
	std::vector<uint8_t> a;
	// Soft shades keep their steps invisible at the GE's 16 levels.
	bool dither = false;
	// As a 4-bit GE texture: bytes in a row, and the rows. The last column and row are there twice,
	// because a filtered sample at the edge also reads the texel after it.
	int Stride() const;
	std::vector<uint8_t> Pack() const;
};

class Canvas {
public:
	virtual ~Canvas() = default;
	virtual void Rect(float x, float y, float w, float h, uint32_t color) = 0;
	// Shows a mask in three colours blended from its top through its middle to its bottom.
	// `key` names the mask; `make` is only called when the canvas does not hold it yet.
	virtual void Stamp(const std::string &key, const std::function<Mask()> &make, float x, float y, float w, float h, const uint32_t (&colors)[3]) = 0;
	// Shows one of the title's own pictures, which only the canvas can read, multiplied by `color`.
	virtual void Picture(const void *picture, float x, float y, float w, float h, uint32_t color) = 0;
};

// The packaged fonts: the first covers Latin, Cyrillic, kana and kanji, the second Hangul.
class Fonts {
public:
	Fonts();
	~Fonts();
	bool Load(std::vector<uint8_t> main, std::vector<uint8_t> hangul);
	bool Ready() const;
	bool Has(char16_t c) const;
	float Advance(char16_t c, float size) const;
	float Width(const Text &text, float size) const;
	// `baseline` is measured from the mask's top, in frame units.
	Mask Render(const Text &text, float size, float stretch, float *baseline) const;
	// The mask's size and baseline without rendering it.
	void Box(const Text &text, float size, float stretch, float *w, float *h, float *baseline) const;

private:
	struct Face;
	const Face &For(char16_t c) const;
	std::unique_ptr<Face> main_, hangul_;
};

// ---- Shapes

// Samples `inside` at 4x4 points of every mask pixel; coordinates are in frame units.
template <class F> Mask Shape(float w, float h, F inside) {
	Mask mask;
	mask.w = (int)std::ceil(w * kDetail);
	mask.h = (int)std::ceil(h * kDetail);
	mask.a.resize((size_t)mask.w * mask.h);
	for (int y = 0; y < mask.h; ++y) for (int x = 0; x < mask.w; ++x) {
		int hits = 0;
		for (int s = 0; s < 16; ++s) hits += inside((x + (s % 4 + 0.5f) / 4) / kDetail, (y + (s / 4 + 0.5f) / 4) / kDetail) ? 1 : 0;
		mask.a[(size_t)y * mask.w + x] = (uint8_t)(hits * 255 / 16);
	}
	return mask;
}
// The same for a smooth value of 0-1, which needs no extra detail.
template <class F> Mask Field(float w, float h, F value) {
	Mask mask;
	mask.dither = true;
	mask.w = (int)std::ceil(w);
	mask.h = (int)std::ceil(h);
	mask.a.resize((size_t)mask.w * mask.h);
	for (int y = 0; y < mask.h; ++y) for (int x = 0; x < mask.w; ++x)
		mask.a[(size_t)y * mask.w + x] = (uint8_t)std::lround(255 * std::clamp(value((x + 0.5f) * w / mask.w, (y + 0.5f) * h / mask.h), 0.0f, 1.0f));
	return mask;
}
// Distance to a rounded rectangle's edge; negative inside.
float Rounded(float x, float y, float x0, float y0, float w, float h, float r);
inline float Smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3 - 2 * t); }

enum class Icon { Triangle, Circle, Cross, Square, Left, Right, Up, Down, Back, Return, Tail, Alert, BoldCircle, BoldCross };
constexpr uint32_t Rgb(int r, int g, int b, int a = 255) { return (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)g << 8 | (uint32_t)r; }
constexpr uint32_t kLight = Rgb(255, 255, 255);
enum class At { Left, Center, Right };

struct Painter {
	Canvas &canvas;
	const Fonts &fonts;
	uint32_t fade;
	// What hard shadows are tinted with.
	uint32_t shade;

	uint32_t Tint(uint32_t color, float alpha = 1) const { return (color & 0xFFFFFF) | ((uint32_t)std::lround((color >> 24) * alpha) * fade / 255 << 24); }
	uint32_t Shade(uint32_t alpha) const { return (shade & 0xFFFFFF) | alpha << 24; }
	std::string Name(const char *kind, float w, float h, float r) const;
	void Rect(float x, float y, float w, float h, uint32_t color) const { canvas.Rect(x, y, w, h, Tint(color)); }
	void Stamp(const std::string &key, const std::function<Mask()> &make, float x, float y, float w, float h, uint32_t color) const {
		canvas.Stamp(key, make, x, y, w, h, {Tint(color), Tint(color), Tint(color)});
	}
	// `y` is the baseline. Text wider than `room` is narrowed to it.
	void Write(const Text &text, float x, float y, float size, uint32_t color, At at = At::Left, float room = 0, float stretch = 1, bool shadow = false) const;
	void Mark(Icon icon, float x, float y, uint32_t color, bool shadow = false, float scale = 1) const;
	void Box(float x, float y, float w, float h, float r, const uint32_t (&colors)[3]) const;
	// A blurred rounded rectangle that reaches `blur` outside its own edge.
	void Glow(float x, float y, float w, float h, float blur, uint32_t color) const;
	void Edges(float x, float y, float w, float h, float thick, uint32_t color) const;
	void Frame(float x, float y, float w, float h, float thick, uint32_t color, bool shadow = false) const;
	// A button's name in a frame.
	void Label(const char16_t *name, float x, float y, float w) const;

	// White on a soft shadow, for text over the title's own screen. Text that does not fit `room`
	// is narrowed a little, then cut with an ellipsis.
	void Say(Text text, float x, float y, float size, At at = At::Left, float room = 0, uint32_t color = kLight) const;
	void Show(Icon icon, float x, float y) const;
};

// Wraps between words, or between characters where a word alone is too wide.
Texts Wrap(const Fonts &fonts, const Text &text, float size, float width);

// ---- The parts of a dialog that lies over the title's own screen

struct Common { const char16_t *yes, *no, *ok, *enter, *back; };
const Common &CommonWords(int language);

void DrawHeading(const Painter &p, const Text &text);
// Cross is always on the left and circle on the right, whichever of them decides. An empty text
// leaves its button out.
void DrawPrompts(const Painter &p, bool crossConfirms, const Text &enter, const Text &back);

// Lines of text between two rules, with answers to choose from or a turning mark below them.
constexpr float kNoticeSize = 13.6f, kNoticePitch = 18;
struct Notice {
	float left = 201, right = 465;
	Texts lines;
	Texts answers;
	int chosen = 0;
	bool busy = false;
	// Lines start together instead of being centred one by one.
	bool block = false;
	// More lines than `visible` scroll, by whole lines.
	int visible = 8, first = 0;
	uint32_t frame = 0;
};
void DrawNotice(const Painter &p, const Notice &notice);

}  // namespace PspllrDialog
