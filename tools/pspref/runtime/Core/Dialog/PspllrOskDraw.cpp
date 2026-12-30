// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// All shapes are computed here and all text comes from the packaged fonts and the strings below.
// Where each colour, position and shape comes from is in runtime/README.md.
#include "PspllrOskDraw.h"

namespace PspllrOsk {

namespace {

// ---- Colours, fitted to Sony's printed captures of the keyboard (manuals, see runtime/README.md).

struct Paint { uint32_t top, fold, bottom; };
constexpr Paint kWhite{Rgb(237, 239, 243), Rgb(199, 206, 215), Rgb(250, 246, 251)};
constexpr Paint kGreen{Rgb(165, 204, 52), Rgb(137, 198, 65), Rgb(168, 206, 59)};
constexpr Paint kCyan{Rgb(175, 229, 235), Rgb(137, 201, 223), Rgb(182, 227, 236)};
constexpr Paint kBlue{Rgb(168, 208, 234), Rgb(149, 186, 229), Rgb(163, 201, 238)};
constexpr uint32_t kBackground = Rgb(149, 178, 175), kInk = Rgb(2, 75, 130), kArrow = Rgb(17, 107, 168), kPaperInk = Rgb(115, 115, 115);
constexpr uint32_t kShade = Rgb(38, 78, 78);

struct Words { const char16_t *space, *enter, *cancel, *ask, *yes, *no, *back, *help, *lines[9]; };
// Our own wording, in sceUtility language order. The fonts have no simplified Chinese, so
// the two Chinese languages read English. The lines follow DrawHelp's two columns.
#define PSPLLR_OSK_ENGLISH {u"Space", u"Enter", u"Cancel", u"Stop entering text?", u"Yes", u"No", u"Back", u"Keyboard controls", \
	{u"Go to a key", u"Use the key", u"Space", u"Delete", u"Other characters", u"Cursor back", u"Settle the text, then cursor on", u"Enter", u"Cancel"}}
const Words kWords[LANGUAGES] = {
	{u"空白", u"確定", u"中止", u"入力をやめますか？", u"はい", u"いいえ", u"戻る", u"キーボードの操作",
		{u"キーを選ぶ", u"キーを押す", u"空白／変換", u"1文字削除", u"文字の種類", u"カーソルを左へ", u"文字を決める／カーソルを右へ", u"確定", u"中止"}},
	PSPLLR_OSK_ENGLISH,
	{u"Espace", u"Entrer", u"Annuler", u"Arrêter la saisie ?", u"Oui", u"Non", u"Retour", u"Commandes du clavier",
		{u"Aller à une touche", u"Appuyer", u"Espace", u"Effacer", u"Autres caractères", u"Reculer le curseur", u"Fixer le texte, puis avancer", u"Entrer", u"Annuler"}},
	{u"Espacio", u"Entrar", u"Cancelar", u"¿Dejar de escribir?", u"Sí", u"No", u"Volver", u"Controles del teclado",
		{u"Ir a una tecla", u"Pulsar la tecla", u"Espacio", u"Borrar", u"Otros caracteres", u"Cursor hacia atrás", u"Fijar el texto y avanzar", u"Entrar", u"Cancelar"}},
	{u"Leerzeichen", u"Eingabe", u"Abbrechen", u"Eingabe beenden?", u"Ja", u"Nein", u"Zurück", u"Bedienung der Tastatur",
		{u"Zu einer Taste gehen", u"Taste drücken", u"Leerzeichen", u"Löschen", u"Andere Zeichen", u"Cursor zurück", u"Text festlegen, dann Cursor vor", u"Eingabe", u"Abbrechen"}},
	{u"Spazio", u"Invio", u"Annulla", u"Smettere di scrivere?", u"Sì", u"No", u"Indietro", u"Comandi della tastiera",
		{u"Vai a un tasto", u"Premi il tasto", u"Spazio", u"Cancella", u"Altri caratteri", u"Cursore indietro", u"Fissa il testo, poi avanza", u"Invio", u"Annulla"}},
	{u"Spatie", u"Enter", u"Annuleren", u"Stoppen met invoeren?", u"Ja", u"Nee", u"Terug", u"Toetsenbordbediening",
		{u"Naar een toets gaan", u"Toets indrukken", u"Spatie", u"Wissen", u"Andere tekens", u"Cursor terug", u"Tekst vastleggen, dan cursor vooruit", u"Enter", u"Annuleren"}},
	{u"Espaço", u"Entrar", u"Cancelar", u"Parar de escrever?", u"Sim", u"Não", u"Voltar", u"Controlos do teclado",
		{u"Ir para uma tecla", u"Premir a tecla", u"Espaço", u"Apagar", u"Outros caracteres", u"Recuar o cursor", u"Fixar o texto e avançar", u"Entrar", u"Cancelar"}},
	{u"Пробел", u"Ввод", u"Отмена", u"Прекратить ввод?", u"Да", u"Нет", u"Назад", u"Управление клавиатурой",
		{u"Перейти к клавише", u"Нажать клавишу", u"Пробел", u"Удалить", u"Другие символы", u"Курсор назад", u"Закрепить текст, затем курсор вперёд", u"Ввод", u"Отмена"}},
	{u"공백", u"확인", u"취소", u"입력을 그만둘까요?", u"예", u"아니요", u"뒤로", u"키보드 조작",
		{u"키로 가기", u"키 누르기", u"공백", u"지우기", u"다른 문자", u"커서 뒤로", u"글자 정하기, 그다음 커서 앞으로", u"확인", u"취소"}},
	PSPLLR_OSK_ENGLISH,
	PSPLLR_OSK_ENGLISH,
};
#undef PSPLLR_OSK_ENGLISH

// The focused key darkens and gains a pale halo.
void Cap(const Painter &p, const Key &key, const Paint &paint, bool focus) {
	const float x = key.x - key.w / 2.0f, y = key.y - key.h / 2.0f, w = (float)key.w, h = (float)key.h;
	p.Glow(x + 2.5f, y + 3.3f, w, h, 5, (kShade & 0xFFFFFF) | 0xA0000000);
	if (focus) { p.Glow(x - 1.5f, y - 1.5f, w + 3, h + 3, 4, Rgb(236, 244, 255, 120)); p.Glow(x - 1, y - 1, w + 2, h + 2, 2, Rgb(236, 244, 255, 120)); }
	const uint32_t edge = p.Tint(paint.bottom, 0.8f);
	p.Box(x, y, w, h, 1.6f, {edge, edge, edge});
	p.Box(x + 1, y + 1, w - 2, h - 2, 1, {p.Tint(paint.top), p.Tint(paint.top), p.Tint(paint.bottom)});
	// Wide keys have a soft fold across them, lower towards the right; small ones only a light rim.
	const bool wide = w > 40;
	const auto fold = [&]() { return Field(w - 2, h - 2, [&](float px, float py) {
		return Smooth(wide ? 1 - std::abs(py / (h - 2) - 0.29f - 0.48f * px / (w - 2)) / 0.52f : -Rounded(px, py, 0, 0, w - 2, h - 2, 1) / 5); }); };
	p.Stamp(p.Name("s", w, h, 0), fold, x + 1, y + 1, w - 2, h - 2, paint.fold);
	if (focus) p.Box(x + 1, y + 1, w - 2, h - 2, 1, {p.Tint(Rgb(60, 84, 150, 66)), p.Tint(Rgb(60, 84, 150, 66)), p.Tint(Rgb(60, 84, 150, 66))});
}

// Pads are named after what they type, as the manuals show for kana and plain letters.
const char16_t *PadLabel(Mode mode, int key) {
	static const char16_t *const table[][10] = {
		{u"あ", u"か", u"さ", u"た", u"な", u"は", u"ま", u"や", u"ら", u"。、わ"},
		{u"ア", u"カ", u"サ", u"タ", u"ナ", u"ハ", u"マ", u"ヤ", u"ラ", u"。、ワ"},
		{u"．＠１", u"ＡＢＣ２", u"ＤＥＦ３", u"ＧＨＩ４", u"ＪＫＬ５", u"ＭＮＯ６", u"ＰＱＲＳ７", u"ＴＵＶ８", u"ＷＸＹＺ９", u"／＝０"},
		{u"１", u"２", u"３", u"４", u"５", u"６", u"７", u"８", u"９", u"０"},
		{u".@1", u"ABC2", u"DEF3", u"GHI4", u"JKL5", u"MNO6", u"PQRS7", u"TUV8", u"WXYZ9", u"/=0"},
		{u".@1", u"abc áç", u"def éè", u"ghi íî", u"jkl", u"mno ñó", u"pqrs ß", u"tuv úü", u"wxyz ý", u"/=0"},
		{u"1", u"2", u"3", u"4", u"5", u"6", u"7", u"8", u"9", u"0"},
		{u".@1", u"АБВГ2", u"ДЕЁЖЗ3", u"ИЙКЛ4", u"МНОП5", u"РСТУ6", u"ФХЦЧ7", u"ШЩЪЫ8", u"ЬЭЮЯ9", u"/=0"},
		{u".com", u"https://", u".jp", u".uk", u".de", u".html", u".gif", u"/?=", u"-_~", u"@"},
	};
	return table[(int)mode][key];
}

void DrawKey(const Painter &p, const Keyboard &k, const Key &key, const Words &words, int index, bool crossConfirms) {
	const float left = key.x - key.w / 2.0f, top = key.y - key.h / 2.0f, right = left + key.w, bottom = top + key.h;
	const bool pad = key.shape == Shape::Pad;
	const Paint &paint = key.action == Do::Enter || key.action == Do::Cancel ? kGreen
		: (key.shape == Shape::Command || key.shape == Shape::Bottom || key.action == Do::Variant || key.action == Do::Erase || key.action == Do::Help || key.action == Do::NewLine) ? kCyan
		: key.shape == Shape::Small ? kBlue : kWhite;
	Cap(p, key, paint, k.selected == index && !k.asking && !k.Converting());
	auto caption = [&](const Text &text, uint32_t color, bool shadow, float size = 11.0f, float stretch = 1) { p.Write(text, right - 4, bottom - 4.8f, size, color, At::Right, key.w - 9.0f, stretch, shadow); };
	// Shift and Caps carry a lamp.
	auto lamp = [&](const char16_t *name, bool on) {
		p.Write(name, key.x + 5.0f, key.y + 4.4f, 11, kInk, At::Center, 54);
		p.Rect(left + 6, key.y - 4.0f, 3, 8, on ? kArrow : Rgb(255, 255, 255, 200));
	};
	switch (key.action) {
	case Do::Space:
		if (key.shape == Shape::Bottom) { p.Write(words.space, (float)key.x, key.y + 4.4f, 11, kInk, At::Center); break; }
		p.Mark(Icon::Triangle, left + 4, top + 2.4f, kLight, true);
		caption(k.Convertible() || k.Converting() ? u"変換" : words.space, kInk, false);
		break;
	case Do::Enter: p.Label(u"START", left + 3, top + 3, 31); caption(words.enter, kLight, true); break;
	case Do::Cancel: p.Mark(crossConfirms ? Icon::Circle : Icon::Cross, left + 3.4f, top + 2.2f, kLight, true); caption(words.cancel, kLight, true); break;
	case Do::CursorLeft: p.Label(u"L", left + 5, top + 4.4f, 11); p.Mark(Icon::Left, right - 12.4f, bottom - 15.4f, kArrow); break;
	case Do::CursorRight: p.Label(u"R", left + 5, top + 4.4f, 11); p.Mark(Icon::Right, right - 13.4f, bottom - 15.7f, kArrow); break;
	case Do::CursorUp: p.Mark(Icon::Up, right - 15.3f, bottom - 13.6f, kArrow); break;
	case Do::CursorDown: p.Mark(Icon::Down, right - 15.3f, bottom - 13.6f, kArrow); break;
	case Do::Erase: p.Mark(Icon::Square, left + 4, top + 3.1f, kLight, true); p.Mark(Icon::Back, right - 17.6f, bottom - 14.9f, kInk); break;
	case Do::Help: p.Write(u"?", right - 3, bottom - 4, 14, kInk, At::Right, 0, 0.88f); break;
	case Do::Variant: if (k.mode <= Mode::Katakana) { caption(u"小", kInk, false); p.Write(u"゛", right - 27.0f, bottom - 1.3f, 16, kInk, At::Right); p.Write(u"゜", right - 17.4f, bottom - 1.0f, 16, kInk, At::Right); } else caption(u"a/A", kInk, false, 13); break;
	case Do::NewLine: p.Mark(Icon::Return, pad ? right - 21.4f : key.x - 8.8f, pad ? bottom - 13.6f : key.y - 5.0f, k.lines > 1 ? kInk : (kInk & 0xFFFFFF) | 0x60000000); break;
	case Do::Shift: lamp(u"Shift", k.shift); break;
	case Do::Caps: lamp(u"Caps Lock", k.caps); break;
	case Do::Type: {
		if (key.cycle.empty()) break;
		if (key.shape == Shape::Full) { p.Write(key.cycle[0], (float)key.x, key.y + 5.0f, 13.5f, kInk, At::Center); break; }
		const bool kana = k.mode <= Mode::Katakana, narrow = k.mode == Mode::Latin || k.mode == Mode::Accent || k.mode == Mode::Russian;
		caption(PadLabel(k.mode, index - 9 > 9 ? 9 : index - 9), kInk, false, kana ? 12.4f : 11.6f, narrow ? 0.86f : 1);
		break;
	}
	}
}

// Consecutive characters of one line are drawn as one piece.
void DrawText(const Painter &p, const Keyboard &k, float x, float y, int visible, uint32_t frame) {
	constexpr float kLine = 18;
	const std::vector<Spot> spots = k.Spots();
	const int cursorLine = spots[k.cursor].line, first = std::max(0, cursorLine - visible + 1), size = (int)k.text.size();
	const int chosen = k.Converting() ? k.start + (int)k.phrases.front().Written().size() : k.start;
	auto baseline = [&](int line) { return y + (line - first) * kLine + 14; };
	for (int from = 0, to; from < size; from = to) {
		const int line = spots[from].line;
		for (to = from + 1; to < size && spots[to].line == line && to != k.start && to != k.cursor && to != chosen;) ++to;
		if (line < first || line >= first + visible) continue;
		Text run = k.text.substr(from, to - from);
		run.erase(std::remove(run.begin(), run.end(), u'\n'), run.end());
		const float width = p.fonts.Width(run, kFieldSize);
		if (from >= k.start && from < k.cursor) {
			if (k.Converting() && from < chosen) p.Rect(x + spots[from].x, baseline(line) - 13.5f, width, 16, Rgb(120, 180, 235, 120));
			p.Rect(x + spots[from].x + 0.5f, baseline(line) + 3, width - 1, 1, kArrow);
		}
		p.Write(run, x + spots[from].x, baseline(line), kFieldSize, kPaperInk);
	}
	const Spot &end = spots[k.cursor];
	if (frame % 60 < 36) p.Rect(x + end.x - 0.7f, baseline(end.line) - 12, 1.5f, 15, Rgb(72, 72, 120));
	if (k.cursor == size) p.Mark(Icon::Tail, x + end.x + 2.6f, baseline(end.line) - 12.6f, Rgb(140, 146, 150));
	if (first > 0) p.Mark(Icon::Up, x + 210, y, kPaperInk, false, 0.8f);
	if (spots.back().line >= first + visible) p.Mark(Icon::Down, x + 210, y + visible * kLine - 6, kPaperInk, false, 0.8f);
}

void DrawPanel(const Painter &p, const Keyboard &k, float height, uint32_t frame) {
	const float x = 240, y = 32;
	p.Glow(x + 3.5f, y + 5, 230, height, 5.5f, (kShade & 0xFFFFFF) | 0xA0000000);
	p.Rect(x, y, 230, height, kLight);
	p.Rect(x + 1, y + 1.5f, 228, height - 4, Rgb(249, 249, 249));
	// Shaded from the left.
	p.Stamp(p.Name("p", 228, height, 0), [&]() { return Field(228, height - 4, [](float px, float) { return std::pow(std::max(0.0f, 1 - px / 206), 1.5f); }); }, x + 1, y + 1.5f, 228, height - 4, Rgb(215, 222, 229));
	DrawText(p, k, x + 7, y + 6, (int)((height - 10) / 18), frame);
}

// The forms the phrase being converted can take, as many rows as fit.
void DrawChoices(const Painter &p, const Keyboard &k, float top, float bottom) {
	const Segment &phrase = k.phrases.front();
	constexpr float kSize = 14, kRow = 19, kLeft = 246, kRight = 466;
	std::vector<Spot> spots;
	float x = kLeft;
	int row = 0;
	for (const Text &form : phrase.choices) {
		const float w = std::min(p.fonts.Width(form, kSize), kRight - kLeft);
		if (x + w > kRight) { x = kLeft; ++row; }
		spots.push_back({x, row});
		x += w + 12;
	}
	const int rows = std::max(1, (int)((bottom - top) / kRow)), page = spots[phrase.choice].line / rows;
	for (int i = 0; i < (int)spots.size(); ++i) {
		if (spots[i].line / rows != page) continue;
		const float y = top + spots[i].line % rows * kRow, w = std::min(p.fonts.Width(phrase.choices[i], kSize), kRight - kLeft);
		if (i == phrase.choice) { p.Glow(spots[i].x - 2, y + 1, w + 4, 16, 2.5f, Rgb(255, 255, 255, 230)); }
		p.Write(phrase.choices[i], spots[i].x, y + 14, kSize, i == phrase.choice ? kInk : kLight, At::Left, w, 1, i != phrase.choice);
	}
	const std::string count = std::to_string(phrase.choice + 1) + " / " + std::to_string(phrase.choices.size());
	p.Write(Text(count.begin(), count.end()), 244, 266, 11, kLight, At::Left, 0, 1, true);
}

// The input mode: what the page types, and digits where the same pads give them.
void DrawStatus(const Painter &p, const Keyboard &k) {
	const bool upper = k.Shifted();
	struct Page { const char16_t *name, *digits; };
	const Page pages[] = {{u"あ", u""}, {u"ア", u""}, {u"ａ", u"０"}, {u"", u"０"}, {u"a", u"0"}, {u"à", u"0"}, {u"", u"0"}, {u"я", u"0"}, {u"URL", u"0"},
		{upper ? u"A" : u"a", u"0"}, {u"가", u"0"}, {upper ? u"Я" : u"я", u"0"}};
	const Page &page = pages[(int)k.mode];
	p.Rect(241, 243, 230, 1.5f, (kShade & 0xFFFFFF) | 0x60000000);
	p.Rect(240, 242, 230, 1.3f, kLight);
	p.Label(u"SELECT", 359, 256.5f, 37);
	p.Frame(405, 254, 31, 16.5f, 1, kLight, true);
	p.Rect(420, 255, 1, 14.5f, kLight);
	const bool web = k.mode == Mode::Web;
	p.Write(page.name, web ? 412.4f : 412.8f, web ? 265.0f : 266.0f, web ? 9.0f : 11.5f, kLight, At::Center, web ? 12 : 13, 1, true);
	// Full-width pages are marked with a bar under the character.
	if (k.mode == Mode::WideLatin || k.mode == Mode::WideDigit) p.Rect(k.mode == Mode::WideLatin ? 407.5f : 423, 267, 11, 1, kLight);
	p.Write(page.digits, 428.3f, 266, 11.5f, kLight, At::Center, 13, 1, true);
}

// What each button does: typing on the left, the text on the right.
void DrawHelp(const Painter &p, const Words &words, bool crossConfirms) {
	const Icon confirm = crossConfirms ? Icon::Cross : Icon::Circle, cancel = crossConfirms ? Icon::Circle : Icon::Cross;
	p.Write(words.help, 20, 34, 15, kLight, At::Left, 440, 1, true);
	for (float x : {16.0f, 246.0f}) { p.Rect(x, 48, 218, 192, Rgb(255, 255, 255, 40)); p.Rect(x, 48, 218, 1.2f, kLight); }
	for (int i = 0; i < 9; ++i) {
		// Five and four; `y` is the middle of a line.
		const float x = i < 5 ? 46.0f : 276.0f, y = i < 5 ? 69 + 37.5f * i : 74 + 46.0f * (i - 5);
		switch (i) {
		case 0: p.Mark(Icon::Left, x - 18, y - 5.3f, kLight, true); p.Mark(Icon::Right, x + 9.5f, y - 5.3f, kLight, true); p.Mark(Icon::Up, x - 5.3f, y - 13, kLight, true); p.Mark(Icon::Down, x - 5.3f, y + 4, kLight, true); break;
		case 1: p.Mark(confirm, x - 5.5f, y - 5.5f, kLight, true); break;
		case 2: p.Mark(Icon::Triangle, x - 5.5f, y - 5.5f, kLight, true); break;
		case 3: p.Mark(Icon::Square, x - 5.5f, y - 5.5f, kLight, true); break;
		case 4: p.Label(u"SELECT", x - 18.5f, y - 5.7f, 37); break;
		case 5: p.Label(u"L", x - 9, y - 5.7f, 18); break;
		case 6: p.Label(u"R", x - 9, y - 5.7f, 18); break;
		case 7: p.Label(u"START", x - 15.5f, y - 5.7f, 31); break;
		case 8: p.Mark(cancel, x - 5.5f, y - 5.5f, kLight, true); break;
		}
		const Texts lines = Wrap(p.fonts, words.lines[i], 12.5f, 150);
		for (int l = 0; l < (int)lines.size(); ++l) p.Write(lines[l], x + 32, y + 4.5f + 16 * (l - (lines.size() - 1) / 2.0f), 12.5f, kLight, At::Left, 154, 1, true);
	}
	p.Mark(cancel, 404, 252, kLight, true);
	p.Write(words.back, 420, 262, 12.5f, kLight, At::Left, 50, 1, true);
}

void DrawQuestion(const Painter &p, const Words &words, bool crossConfirms) {
	p.Rect(0, 0, 480, 272, Rgb(20, 36, 38, 130));
	p.Glow(93, 100, 300, 80, 5, Rgb(0, 0, 0, 120));
	p.Rect(90, 96, 300, 80, Rgb(116, 146, 150));
	p.Edges(90, 96, 300, 80, 1.2f, kLight);
	p.Write(words.ask, 240, 128, 14, kLight, At::Center, 280, 1, true);
	p.Mark(crossConfirms ? Icon::Cross : Icon::Circle, 150, 150, kLight, true);
	p.Write(words.yes, 166, 160, 13, kLight, At::Left, 90, 1, true);
	p.Mark(crossConfirms ? Icon::Circle : Icon::Cross, 270, 150, kLight, true);
	p.Write(words.no, 286, 160, 13, kLight, At::Left, 90, 1, true);
}
}  // namespace

void Draw(Canvas &canvas, const Fonts &fonts, const Keyboard &k, const View &view) {
	const Painter p{canvas, fonts, view.fade, kShade};
	const Words &words = InLanguage(kWords, k.system);
	p.Rect(0, 0, 480, 272, kBackground);
	if (!fonts.Ready()) return;
	if (k.help) { DrawHelp(p, words, view.crossConfirms); return; }
	const bool full = FullPage(k.mode);
	// The full page leaves room for two lines of text and one that says what they are for.
	const float panel = full ? 46.0f : 103.0f, below = 32 + panel + (full ? 3 : 8);
	DrawPanel(p, k, panel, view.frame);
	const auto keys = k.Keys();
	for (int i = 0; i < (int)keys.size(); ++i) if (i != k.selected) DrawKey(p, k, keys[i], words, i, view.crossConfirms);
	DrawKey(p, k, keys[k.selected], words, k.selected, view.crossConfirms);
	if (k.listing) DrawChoices(p, k, below, 238);
	else {
		const Texts lines = Wrap(fonts, view.title, 14, 222);
		for (int i = 0; i < (int)lines.size() && i < (full ? 1 : 5); ++i) p.Write(lines[i], 246, below + 13 + 18.0f * i, 14, kLight, At::Left, 0, 1, true);
	}
	DrawStatus(p, k);
	if (k.asking) DrawQuestion(p, words, view.crossConfirms);
}

}  // namespace PspllrOsk
