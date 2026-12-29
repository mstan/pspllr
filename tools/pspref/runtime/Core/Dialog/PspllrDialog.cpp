// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// All shapes are computed here and all text comes from the packaged fonts. No firmware image,
// font or string is used.
#include "PspllrDialog.h"
#include <cstdio>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "ext/imgui/imstb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace PspllrDialog {

// ---- Fonts

struct Fonts::Face {
	std::vector<uint8_t> data;
	stbtt_fontinfo info{};
	int ascent = 0, descent = 0;
	bool Load(std::vector<uint8_t> bytes) {
		data = std::move(bytes);
		int gap;
		if (data.size() < 12 || !stbtt_InitFont(&info, data.data(), stbtt_GetFontOffsetForIndex(data.data(), 0))) return false;
		stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
		return true;
	}
	// Cyrillic comes on full-width cells in the main font; it is set by its ink instead. The
	// full-width forms come as narrow as ASCII; they get full cells, or nobody could tell them apart.
	float Metrics(char16_t c, float scale, float *shift) const {
		int advance, bearing, x0, y0, x1, y1;
		stbtt_GetCodepointHMetrics(&info, c, &advance, &bearing);
		*shift = 0;
		if (c >= 0xff01 && c <= 0xff5e) {
			const float cell = std::max((float)advance, 0.92f / stbtt_ScaleForMappingEmToPixels(&info, 1));
			*shift = (cell - advance) / 2 * scale;
			return cell * scale;
		}
		if (c < 0x400 || c > 0x45f || !stbtt_GetCodepointBox(&info, c, &x0, &y0, &x1, &y1)) return advance * scale;
		const float side = 0.055f * (ascent - descent);
		*shift = (side - x0) * scale;
		return (x1 - x0 + 2 * side) * scale;
	}
	float Scale(float size) const { return stbtt_ScaleForMappingEmToPixels(&info, size); }
};
Fonts::Fonts() = default;
Fonts::~Fonts() = default;
bool Fonts::Load(std::vector<uint8_t> main, std::vector<uint8_t> hangul) {
	auto a = std::make_unique<Face>(), b = std::make_unique<Face>();
	if (!a->Load(std::move(main)) || !b->Load(std::move(hangul))) return false;
	main_ = std::move(a);
	hangul_ = std::move(b);
	return true;
}
bool Fonts::Ready() const { return main_ && hangul_; }
const Fonts::Face &Fonts::For(char16_t c) const { return !stbtt_FindGlyphIndex(&main_->info, c) && stbtt_FindGlyphIndex(&hangul_->info, c) ? *hangul_ : *main_; }
bool Fonts::Has(char16_t c) const { return stbtt_FindGlyphIndex(&For(c).info, c) != 0; }
float Fonts::Advance(char16_t c, float size) const {
	const Face &face = For(c);
	float shift;
	return face.Metrics(c, face.Scale(size), &shift);
}
float Fonts::Width(const Text &text, float size) const {
	float width = 0;
	for (char16_t c : text) width += Advance(c, size);
	return width;
}
// Room for the tallest glyph of either face, and one frame unit on every side.
void Fonts::Box(const Text &text, float size, float stretch, float *w, float *h, float *baseline) const {
	*baseline = std::ceil(size * 1.02f) + 1;
	*h = *baseline + std::ceil(size * 0.32f) + 1;
	*w = std::ceil(Width(text, size) * stretch) + 3;
}
Mask Fonts::Render(const Text &text, float size, float stretch, float *baseline) const {
	Mask mask;
	float w, h;
	Box(text, size, stretch, &w, &h, baseline);
	mask.w = (int)(w * kDetail);
	mask.h = (int)(h * kDetail);
	mask.a.assign((size_t)mask.w * mask.h, 0);
	float pen = 1;
	std::vector<uint8_t> glyph;
	for (char16_t c : text) {
		const Face &face = For(c);
		const float scale = face.Scale(size * kDetail);
		float shift;
		const float advance = face.Metrics(c, scale * stretch, &shift) / kDetail, x = pen * kDetail + shift, sub = x - std::floor(x);
		int x0, y0, x1, y1;
		stbtt_GetCodepointBitmapBoxSubpixel(&face.info, c, scale * stretch, scale, sub, 0, &x0, &y0, &x1, &y1);
		const int gw = x1 - x0, gh = y1 - y0, left = (int)std::floor(x) + x0, top = (int)(*baseline * kDetail) + y0;
		if (gw > 0 && gh > 0) {
			glyph.assign((size_t)gw * gh, 0);
			stbtt_MakeCodepointBitmapSubpixel(&face.info, glyph.data(), gw, gh, gw, scale * stretch, scale, sub, 0, c);
			for (int gy = 0; gy < gh; ++gy) for (int gx = 0; gx < gw; ++gx) {
				const int mx = left + gx, my = top + gy;
				if (mx < 0 || my < 0 || mx >= mask.w || my >= mask.h) continue;
				uint8_t &a = mask.a[(size_t)my * mask.w + mx];
				a = std::max(a, glyph[(size_t)gy * gw + gx]);
			}
		}
		pen += advance;
	}
	return mask;
}

int Mask::Stride() const { return (w + 32) / 32 * 16; }
std::vector<uint8_t> Mask::Pack() const {
	static const uint8_t bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
	std::vector<uint8_t> out(w > 0 && h > 0 ? (size_t)Stride() * (h + 1) : 0);
	if (out.empty()) return out;
	for (int y = 0; y <= h; ++y) for (int x = 0; x <= w; ++x) {
		const int threshold = dither ? bayer[(y & 3) * 4 + (x & 3)] + 1 : 8;
		out[(size_t)y * Stride() + x / 2] |= (uint8_t)std::min((a[(size_t)std::min(y, h - 1) * w + std::min(x, w - 1)] + threshold) / 17, 15) << (x & 1) * 4;
	}
	return out;
}

// ---- Shapes

float Rounded(float x, float y, float x0, float y0, float w, float h, float r) {
	const float dx = std::abs(x - x0 - w / 2) - w / 2 + r, dy = std::abs(y - y0 - h / 2) - h / 2 + r;
	return std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) + std::min(std::max(dx, dy), 0.0f) - r;
}

namespace {
float Segment2(float x, float y, float ax, float ay, float bx, float by) {
	const float vx = bx - ax, vy = by - ay, t = std::clamp(((x - ax) * vx + (y - ay) * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
	return std::hypot(x - ax - vx * t, y - ay - vy * t);
}
bool InTriangle(float x, float y, const float (&p)[6]) {
	auto side = [&](int a, int b) { return (p[b] - p[a]) * (y - p[a + 1]) - (p[b + 1] - p[a + 1]) * (x - p[a]); };
	const float a = side(0, 2), b = side(2, 4), c = side(4, 0);
	return (a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0);
}
float Outline(float x, float y, const float (&p)[6]) {
	return std::min({Segment2(x, y, p[0], p[1], p[2], p[3]), Segment2(x, y, p[2], p[3], p[4], p[5]), Segment2(x, y, p[4], p[5], p[0], p[1])});
}

// Every icon fills a box of its own size.
struct IconBox { float w, h; };
IconBox Size(Icon icon) {
	switch (icon) {
	case Icon::Left: case Icon::Right: return {8.5f, 10.5f};
	case Icon::Up: case Icon::Down: return {10.5f, 9};
	case Icon::Back: return {14, 11};
	case Icon::Return: return {17.5f, 10};
	case Icon::Tail: return {11, 15};
	case Icon::Alert: return {34, 31};
	case Icon::BoldCircle: case Icon::BoldCross: return {13, 13};
	default: return {11, 11};
	}
}
bool InIcon(Icon icon, float x, float y) {
	switch (icon) {
	case Icon::Triangle: return Outline(x, y, {5.5f, 1.2f, 1.2f, 9.2f, 9.8f, 9.2f}) < 0.75f;
	case Icon::Circle: return std::abs(std::hypot(x - 5.5f, y - 5.5f) - 4.2f) < 0.75f;
	case Icon::Cross: return std::min(Segment2(x, y, 2.1f, 2.1f, 8.9f, 8.9f), Segment2(x, y, 8.9f, 2.1f, 2.1f, 8.9f)) < 0.8f;
	case Icon::Square: return std::abs(Rounded(x, y, 1.6f, 1.6f, 7.8f, 7.8f, 0)) < 0.75f;
	case Icon::Left: return InTriangle(x, y, {0, 5.25f, 8.5f, 0, 8.5f, 10.5f});
	case Icon::Right: return InTriangle(x, y, {8.5f, 5.25f, 0, 0, 0, 10.5f});
	case Icon::Up: return InTriangle(x, y, {5.25f, 0, 0, 9, 10.5f, 9});
	case Icon::Down: return InTriangle(x, y, {5.25f, 9, 0, 0, 10.5f, 0});
	case Icon::Back: return x < 1.5f || InTriangle(x, y, {2, 5.5f, 8, 0.2f, 8, 10.8f}) || (x > 7.5f && std::abs(y - 5.5f) < 2.2f);
	case Icon::Return: return InTriangle(x, y, {0, 6.5f, 5.5f, 3, 5.5f, 10}) || (x > 5 && std::abs(y - 6.5f) < 0.95f) || (x > 15.6f && y < 7.4f);
	case Icon::Tail: return Outline(x, y, {1.6f, 7.5f, 10.1f, 1.5f, 10.1f, 13.5f}) < 0.8f;
	case Icon::BoldCircle: return std::abs(std::hypot(x - 6.5f, y - 6.5f) - 5.05f) < 1.05f;
	case Icon::BoldCross: return std::min(Segment2(x, y, 1.9f, 1.9f, 11.1f, 11.1f), Segment2(x, y, 11.1f, 1.9f, 1.9f, 11.1f)) < 1.05f;
	case Icon::Alert: return Outline(x, y, {17, 3, 3, 28, 31, 28}) < 1.4f || Segment2(x, y, 17, 12, 17, 19.5f) < 1.5f || std::hypot(x - 17, y - 23.7f) < 1.7f;
	}
	return false;
}
Mask IconMask(Icon icon) {
	const IconBox box = Size(icon);
	return Shape(box.w, box.h, [icon](float px, float py) { return InIcon(icon, px, py); });
}
}  // namespace

// ---- Drawing

void Painter::Write(const Text &text, float x, float y, float size, uint32_t color, At at, float room, float stretch, bool shadow) const {
	if (text.empty()) return;
	const float full = fonts.Width(text, size);
	if (room > 0 && full * stretch > room) stretch = room / full;
	float w, h, baseline;
	fonts.Box(text, size, stretch, &w, &h, &baseline);
	const float width = full * stretch, left = (at == At::Left ? x : at == At::Center ? x - width / 2 : x - width) - 1;
	char spec[48];
	snprintf(spec, sizeof(spec), "t%.2f/%.4f/", size, stretch);
	const auto make = [&]() { float unused; return fonts.Render(text, size, stretch, &unused); };
	const std::string key = spec + Utf8(text);
	if (shadow) for (float d : {1.0f, 1.6f}) Stamp(key, make, left + d, y - baseline + d, w, h, Shade(0x60));
	Stamp(key, make, left, y - baseline, w, h, color);
}
void Painter::Mark(Icon icon, float x, float y, uint32_t color, bool shadow, float scale) const {
	const IconBox box = Size(icon);
	const auto make = [&]() { return IconMask(icon); };
	const std::string key = "i" + std::to_string((int)icon);
	if (shadow) Stamp(key, make, x + 1, y + 1, box.w * scale, box.h * scale, Shade(0x70));
	Stamp(key, make, x, y, box.w * scale, box.h * scale, color);
}
std::string Painter::Name(const char *kind, float w, float h, float r) const {
	char key[64];
	snprintf(key, sizeof(key), "%s%.1f/%.1f/%.1f", kind, w, h, r);
	return key;
}
void Painter::Box(float x, float y, float w, float h, float r, const uint32_t (&colors)[3]) const {
	canvas.Stamp(Name("r", w, h, r), [&]() { return Shape(w, h, [&](float px, float py) { return Rounded(px, py, 0, 0, w, h, r) < 0; }); }, x, y, w, h, colors);
}
void Painter::Glow(float x, float y, float w, float h, float blur, uint32_t color) const {
	const float bw = w + 2 * blur, bh = h + 2 * blur;
	Stamp(Name("g", w, h, blur), [&]() { return Field(bw, bh, [&](float px, float py) { return Smooth(0.5f - Rounded(px, py, blur, blur, w, h, 2) / (2 * blur)); }); }, x - blur, y - blur, bw, bh, color);
}
void Painter::Edges(float x, float y, float w, float h, float thick, uint32_t color) const {
	Rect(x, y, w, thick, color);
	Rect(x, y + h - thick, w, thick, color);
	Rect(x, y + thick, thick, h - 2 * thick, color);
	Rect(x + w - thick, y + thick, thick, h - 2 * thick, color);
}
void Painter::Frame(float x, float y, float w, float h, float thick, uint32_t color, bool shadow) const {
	const auto make = [&]() { return Shape(w, h, [&](float px, float py) { const float d = Rounded(px, py, 0, 0, w, h, 1.2f); return d < 0 && d > -thick; }); };
	const std::string key = Name("f", w, h, thick);
	if (shadow) Stamp(key, make, x + 1, y + 1, w, h, Shade(0x70));
	Stamp(key, make, x, y, w, h, color);
}
void Painter::Label(const char16_t *name, float x, float y, float w) const {
	Frame(x, y, w, 11.4f, 0.9f, kLight, true);
	Write(name, x + w / 2, y + 8.8f, 8.8f, kLight, At::Center, w - 3);
}

// Wraps between words, or between characters where a word alone is too wide.
Texts Wrap(const Fonts &fonts, const Text &text, float size, float width) {
	Texts lines(1);
	size_t space = Text::npos;
	for (char16_t c : text) {
		if (c == u'\r') continue;
		if (c == u'\n') { lines.push_back(u""); space = Text::npos; continue; }
		lines.back() += c;
		if (c == u' ') space = lines.back().size() - 1;
		if (fonts.Width(lines.back(), size) <= width || lines.back().size() < 2) continue;
		const size_t cut = space != Text::npos ? space + 1 : lines.back().size() - 1;
		const Text rest = lines.back().substr(cut);
		lines.back().resize(cut);
		lines.push_back(rest);
		space = Text::npos;
	}
	while (!lines.empty() && lines.back().empty()) lines.pop_back();
	return lines;
}

// ---- Text and marks over the title's screen

namespace {
// At frame size, blurred two pixels out, and strong enough to carry white text.
Mask Soft(const Mask &sharp) {
	constexpr int kReach = 2;
	static const float weight[5] = {1 / 16.0f, 4 / 16.0f, 6 / 16.0f, 4 / 16.0f, 1 / 16.0f};
	const int w = sharp.w / kDetail, h = sharp.h / kDetail;
	std::vector<float> small((size_t)w * h);
	for (int y = 0; y < h * kDetail; ++y) for (int x = 0; x < w * kDetail; ++x) small[(size_t)(y / kDetail) * w + x / kDetail] += sharp.a[(size_t)y * sharp.w + x] / (float)(kDetail * kDetail);
	Mask out;
	out.dither = true;
	out.w = w + 2 * kReach;
	out.h = h + 2 * kReach;
	std::vector<float> across((size_t)out.w * h);
	for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) for (int i = 0; i < 5; ++i) across[(size_t)y * out.w + x + i] += small[(size_t)y * w + x] * weight[i];
	std::vector<float> sum((size_t)out.w * out.h);
	for (int y = 0; y < h; ++y) for (int x = 0; x < out.w; ++x) for (int i = 0; i < 5; ++i) sum[(size_t)(y + i) * out.w + x] += across[(size_t)y * out.w + x] * weight[i];
	for (float v : sum) out.a.push_back((uint8_t)std::lround(std::min(255.0f, v * 1.7f)));
	return out;
}
void Cast(const Painter &p, const std::string &key, const std::function<Mask()> &make, float x, float y, float w, float h) {
	p.Stamp("s" + key, [&]() { return Soft(make()); }, x - 0.5f, y - 0.5f, w + 4, h + 4, Rgb(0, 0, 0, 230));
}
}  // namespace

void Painter::Say(Text text, float x, float y, float size, At at, float room, uint32_t color) const {
	for (char16_t &c : text) if (c < u' ') c = u' ';
	float stretch = 1;
	if (room > 0 && fonts.Width(text, size) > room) {
		stretch = std::max(0.85f, room / fonts.Width(text, size));
		if (fonts.Width(text, size) * stretch > room) {
			while (!text.empty() && fonts.Width(text + u"…", size) * stretch > room) text.pop_back();
			text += u"…";
		}
	}
	if (text.empty()) return;
	float w, h, baseline;
	fonts.Box(text, size, stretch, &w, &h, &baseline);
	const float width = fonts.Width(text, size) * stretch, left = (at == At::Left ? x : at == At::Center ? x - width / 2 : x - width) - 1;
	char spec[48];
	snprintf(spec, sizeof(spec), "t%.2f/%.4f/", size, stretch);
	const auto make = [&]() { float unused; return fonts.Render(text, size, stretch, &unused); };
	const std::string key = spec + Utf8(text);
	Cast(*this, key, make, left, y - baseline, w, h);
	Stamp(key, make, left, y - baseline, w, h, color);
}
void Painter::Show(Icon icon, float x, float y) const {
	const IconBox box = Size(icon);
	const auto make = [&]() { return IconMask(icon); };
	const std::string key = "i" + std::to_string((int)icon);
	Cast(*this, key, make, x, y, box.w, box.h);
	Stamp(key, make, x, y, box.w, box.h, kLight);
}

// ---- The parts of a dialog

const Common &CommonWords(int language) {
	static const Common english = {u"Yes", u"No", u"OK", u"Enter", u"Back"};
	static const Common words[LANGUAGES] = {
		{u"はい", u"いいえ", u"OK", u"決定", u"戻る"},
		english,
		{u"Oui", u"Non", u"OK", u"Valider", u"Retour"},
		{u"Sí", u"No", u"Aceptar", u"Aceptar", u"Volver"},
		{u"Ja", u"Nein", u"OK", u"Wählen", u"Zurück"},
		{u"Sì", u"No", u"OK", u"Conferma", u"Indietro"},
		{u"Ja", u"Nee", u"OK", u"Kiezen", u"Terug"},
		{u"Sim", u"Não", u"OK", u"Confirmar", u"Voltar"},
		{u"Да", u"Нет", u"ОК", u"Выбрать", u"Назад"},
		{u"예", u"아니요", u"확인", u"선택", u"뒤로"},
		// The fonts lack simplified Chinese; both Chinese languages read English.
		english, english,
	};
	return InLanguage(words, language);
}

void DrawHeading(const Painter &p, const Text &text) {
	p.Rect(0, 0, 480, 22, Rgb(255, 255, 255, 34));
	p.Stamp("d11", []() { return Shape(11, 11, [](float x, float y) { return std::hypot(x - 5.5f, y - 5.5f) < 5.3f; }); }, 10, 5, 11, 11, kLight);
	p.Say(text, 30, 16.4f, 14.5f, At::Left, 440);
}

void DrawPrompts(const Painter &p, bool crossConfirms, const Text &enter, const Text &back) {
	const Text &cross = crossConfirms ? enter : back, &circle = crossConfirms ? back : enter;
	if (!cross.empty()) { p.Show(Icon::BoldCross, 182.5f, 254.5f); p.Say(cross, 198.5f, 265.6f, 12.4f, At::Left, circle.empty() ? 270 : 60); }
	if (!circle.empty()) { p.Show(Icon::BoldCircle, 260.5f, 254.5f); p.Say(circle, 276.3f, 265.6f, 12.4f, At::Left, 195); }
}

void DrawNotice(const Painter &p, const Notice &n) {
	const float centre = (n.left + n.right) / 2;
	const int shown = std::min((int)n.lines.size(), n.visible), first = std::clamp(n.first, 0, (int)n.lines.size() - shown);
	const float below = (n.answers.empty() ? 0.0f : 34.0f) + (n.busy ? 26.0f : 0.0f), height = 22 + kNoticePitch * std::max(shown - 1, 0) + below + 21;
	const float top = std::round(136 - height / 2) - 0.5f;
	p.Rect(n.left, top, n.right - n.left, 1, Rgb(255, 255, 255, 230));
	p.Rect(n.left, top + height, n.right - n.left, 1, Rgb(255, 255, 255, 230));
	float widest = 0;
	for (const Text &line : n.lines) widest = std::max(widest, p.fonts.Width(line, kNoticeSize));
	const float room = n.right - n.left - 8;
	for (int i = 0; i < shown; ++i) {
		const float y = top + 27.4f + kNoticePitch * i;
		if (n.block) p.Say(n.lines[first + i], centre - std::min(widest, room) / 2, y, kNoticeSize, At::Left, room);
		else p.Say(n.lines[first + i], centre, y, kNoticeSize, At::Center, room);
	}
	if ((int)n.lines.size() > shown) {
		const float track = kNoticePitch * shown, part = track * shown / n.lines.size();
		p.Rect(n.right - 5, top + 13, 4, track, Rgb(255, 255, 255, 50));
		p.Rect(n.right - 5, top + 13 + (track - part) * first / (n.lines.size() - shown), 4, part, Rgb(255, 255, 255, 210));
	}
	const float last = top + 22 + kNoticePitch * std::max(shown - 1, 0);
	for (int i = 0; i < (int)n.answers.size(); ++i) {
		// Two answers sit either side of the middle.
		const float x = centre + (n.answers.size() == 1 ? 0.0f : i == 0 ? -34.0f : 40.6f), y = last + 34;
		if (i == n.chosen) {
			const float w = std::ceil(p.fonts.Width(n.answers[i], kNoticeSize) + 12), h = 16;
			// Brighter towards its edge.
			p.Stamp(p.Name("c", w, h, 0), [&]() { return Field(w, h, [&](float px, float py) { return 0.44f + 0.24f * Smooth(1 + Rounded(px, py, 0, 0, w, h, 0) / 7); }); }, x - w / 2, y - h / 2, w, h, kLight);
		}
		p.Say(n.answers[i], x, y + 5, kNoticeSize, At::Center, 70);
	}
	if (n.busy) for (int i = 0; i < 8; ++i) {
		const float turn = i * 0.785398f, age = (float)((n.frame / 5 + 8 - i) % 8);
		p.Stamp("d4", []() { return Shape(4, 4, [](float x, float y) { return std::hypot(x - 2, y - 2) < 1.8f; }); }, centre + 8 * std::sin(turn) - 2, last + 25 - 8 * std::cos(turn) - 2, 4, 4, Rgb(255, 255, 255, (int)(255 - 28 * age)));
	}
}

}  // namespace PspllrDialog
